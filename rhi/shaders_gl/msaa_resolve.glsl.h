#include "shaders_common.h"

/* The multisampled target as single-sample pictures, drawn with
 * image_load_vertex over the VRAM rect to bring up to date.
 *
 * msaa_resolve_fragment is shaders_vulkan/msaa_resolve_weighted.comp: the
 * samples are averaged as light, and on a float target each is weighted by
 * its brightness so that one far over white does not carry the pixel.
 * expand: the target is RGB5, whose codes stand for q*8 (1) or q*255/31 (2)
 * on the screen; the average is of those, and written as bytes. A pixel
 * whose samples are all alike is that sample, to the bit.
 * texels: it is for a texture, whose colour 0 is no colour but a hole.
 * There is none of it in the average, which had a dark rim round what was
 * cut out; a pixel is a hole where most of its samples are. */
static const char *msaa_resolve_fragment = GLSL_FRAGMENT(
      uniform highp sampler2DMS src;
      uniform int samples;
      uniform int sdr_eotf;
      uniform int weighted;
      uniform int expand;
      uniform int texels;
      out vec4 frag_color;

      vec3 to_linear(vec3 c) {
         if (sdr_eotf == 1)
            return pow(c, vec3(2.2));
         if (sdr_eotf == 2)
            return mix(pow((c + vec3(0.055)) / 1.055, vec3(2.4)), c / 12.92,
                  lessThanEqual(c, vec3(0.04045)));
         return pow(c, vec3(2.4));
      }

      vec3 from_linear(vec3 c) {
         if (sdr_eotf == 1)
            return pow(c, vec3(1.0 / 2.2));
         if (sdr_eotf == 2)
            return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92,
                  lessThanEqual(c, vec3(0.0031308)));
         return pow(c, vec3(1.0 / 2.4));
      }

      vec4 one(ivec2 at, int i) {
         vec4 c = texelFetch(src, at, i);
         if (expand != 0) {
            vec3 q = floor(c.rgb * 31.0 + vec3(0.5));
            c.rgb = (expand == 1 ? q * 8.0
                  : floor(q * (255.0 / 31.0) + vec3(0.5))) / 255.0;
         }
         return c;
      }

      void main() {
         ivec2 at = ivec2(gl_FragCoord.xy);
         vec4  first = one(at, 0);
         vec3  acc = vec3(0.0);
         float wsum = 0.0;
         float a = 0.0;
         int   holes = 0;
         bool  alike = true;
         for (int i = 0; i < samples; i++) {
            vec4  s = one(at, i);
            vec3  lin = to_linear(max(s.rgb, vec3(0.0)));
            float w = weighted != 0
                  ? 1.0 / (1.0 + dot(lin, vec3(0.2126, 0.7152, 0.0722))) : 1.0;
            alike = alike && s == first;
            if (texels != 0 && s == vec4(0.0)) {
               holes++;
               continue;
            }
            acc  += lin * w;
            wsum += w;
            a    += s.a;
         }
         if (alike)
            frag_color = first;
         else if (holes * 2 > samples)
            frag_color = vec4(0.0);
         else
            frag_color = vec4(from_linear(acc / wsum),
                  a / float(samples - holes));
      }
);

/* What the rest of the console reads of a pixel: its first sample at the
 * first of the native pixel's own, as shaders_vulkan/resolve.comp takes it.
 * An average would make colours, and mask bits, that were never drawn. */
static const char *msaa_native_fragment = GLSL_FRAGMENT(
      uniform highp sampler2DMS src;
      uniform int scale;
      out vec4 frag_color;

      void main() {
         frag_color = texelFetch(src, ivec2(gl_FragCoord.xy) * scale, 0);
      }
);
