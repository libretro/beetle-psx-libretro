#include "shaders_common.h"

/* Supersampling and Adaptive Smoothing: pictures made of the scaled target
 * for the screen, drawn with image_load_vertex. Each source is put together
 * with GLSL_SAMPLES_ONE or, for a multisampled target, GLSL_SAMPLES_EACH.
 * expand as in msaa_resolve.glsl.h: the source is RGB5, whose codes stand
 * for q*8 (1) or q*255/31 (2) on the screen. */
#define GLSL_SAMPLES_ONE  "#define SRC_SAMPLER sampler2D\n"
#define GLSL_SAMPLES_EACH "#define SRC_SAMPLER sampler2DMS\n"

/* shaders_vulkan/resolve.comp with its filter: a native pixel is what its
 * scale * scale pixels and their samples give off together, averaged as
 * light. Where they are all alike it is that colour, to the bit. */
static const char *supersample_fragment = GLSL_FRAGMENT(
      uniform highp SRC_SAMPLER src;
      uniform int scale;
      uniform int samples;
      uniform int sdr_eotf;
      uniform int expand;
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

      vec3 one(ivec2 at, int i) {
         vec3 c = max(texelFetch(src, at, i).rgb, vec3(0.0));
         if (expand != 0) {
            vec3 q = floor(c * 31.0 + vec3(0.5));
            c = (expand == 1 ? q * 8.0
                  : floor(q * (255.0 / 31.0) + vec3(0.5))) / 255.0;
         }
         return c;
      }

      void main() {
         ivec2 base  = ivec2(gl_FragCoord.xy) * scale;
         vec3  first = one(base, 0);
         vec3  acc   = vec3(0.0);
         bool  alike = true;
         for (int y = 0; y < scale; y++)
            for (int x = 0; x < scale; x++)
               for (int i = 0; i < samples; i++) {
                  vec3 s = one(base + ivec2(x, y), i);
                  alike  = alike && s == first;
                  acc   += to_linear(s);
               }
         frag_color = vec4(alike ? first
               : from_linear(acc / float(scale * scale * samples)), 1.0);
      }
);

/* shaders_vulkan/mipmap_energy.frag: the level below at half its size, and
 * how flat it is there (alpha): 1 for one colour, 0 for an edge. */
static const char *smooth_energy_fragment = GLSL_FRAGMENT(
      uniform highp SRC_SAMPLER src;
      uniform int first;
      uniform int expand;
      out vec4 frag_color;

      vec4 one(ivec2 offset) {
         vec4 c = texelFetch(src, ivec2(gl_FragCoord.xy) * 2 + offset, 0);
         if (first != 0)
            c.a = 1.0;
         if (expand != 0) {
            vec3 q = floor(c.rgb * 31.0 + vec3(0.5));
            c.rgb = (expand == 1 ? q * 8.0
                  : floor(q * (255.0 / 31.0) + vec3(0.5))) / 255.0;
         }
         return c;
      }

      void main() {
         vec4 c00 = one(ivec2(0, 0));
         vec4 c01 = one(ivec2(0, 1));
         vec4 c10 = one(ivec2(1, 0));
         vec4 c11 = one(ivec2(1, 1));
         vec4 avg = 0.25 * (c00 + c01 + c10 + c11);
         vec3 d00 = c00.rgb - avg.rgb;
         vec3 d01 = c01.rgb - avg.rgb;
         vec3 d10 = c10.rgb - avg.rgb;
         vec3 d11 = c11.rgb - avg.rgb;
         float s = dot(d00, d00) + dot(d01, d01) + dot(d10, d10) + dot(d11, d11);
         frag_color = vec4(avg.rgb,
               clamp(1.0 - log2(1000.0 * s + 1.0), 0.0, 1.0) * avg.a);
      }
);

/* shaders_vulkan/mipmap_blur.frag: the native level's alpha, blurred within
 * the picture (bounds: its first and last pixel). */
static const char *smooth_blur_fragment = GLSL_FRAGMENT(
      uniform highp SRC_SAMPLER src;
      uniform ivec4 bounds;
      out vec4 frag_color;

      void main() {
         ivec2 at = ivec2(gl_FragCoord.xy);
         float bias = 0.0;
         for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++)
               bias += texelFetch(src, clamp(at + ivec2(x, y),
                     bounds.xy, bounds.zw), 0).a
                     * float((2 - abs(x)) * (2 - abs(y))) / 16.0;
         frag_color = vec4(bias);
      }
);
