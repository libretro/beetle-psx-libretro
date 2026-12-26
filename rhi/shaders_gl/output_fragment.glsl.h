#include "shaders_common.h"

static const char *output_fragment = GLSL_FRAGMENT(
   // We're sampling from the internal framebuffer texture
   uniform highp sampler2D fb;
   // Framebuffer sampling: 0: Normal 16bpp mode, 1: Use 24bpp mode
   uniform int depth_24bpp;
   uniform uint color_mode;
   uniform uint byte_color_storage;
   // Internal resolution upscaling factor. Necessary for proper 24bpp
   // display since we need to know how the pixels are laid out in RAM.
   uniform uint internal_upscaling;
   // Coordinates of the top-left displayed pixel in VRAM (1x resolution)
   uniform uvec2 offset;
   // Normalized relative offset in the displayed area in VRAM. Absolute
   // coordinates must take `offset` into account.
   in vec2 frag_fb_coord;

   out vec4 frag_color;

   // Take a normalized color and convert it into a 16bit 1555 ABGR
   // integer in the format used internally by the Playstation GPU.
   uint rebuild_color(vec4 color) {
      if (byte_color_storage != 0u)
         color.rgb = clamp(floor(color.rgb * (255.0 / 8.0) + vec3(0.06)),
               vec3(0.0), vec3(31.0)) / 31.0;
      uint a = uint(floor(color.a + 0.5));
      uint r = uint(floor(color.r * 31. + 0.5));
      uint g = uint(floor(color.g * 31. + 0.5));
      uint b = uint(floor(color.b * 31. + 0.5));

      return (a << 15) | (b << 10) | (g << 5) | r;
   }

   // ---- HDR output: HDR10 (PQ Rec.2020) or scRGB (linear FP16) --------
   // Ported from shaders_vulkan/hdr.h; same math as the Vulkan display
   // shaders so HDR output matches across renderers. hdr_active follows
   // the negotiated pixel format: once the frontend accepted HDR10_2101010
   // or SCRGB_RGBA16F the presented image must be in that format.
   uniform int hdr_active;
   uniform float hdr_paper_white;
   uniform float hdr_max_nits;
   // 0 Accurate (709->2020), 1 Expanded, 2 Wide (P3), 3 Super (709)
   uniform int hdr_expand_gamut;
   // highlight roll-off: 0 Reinhard, 1 filmic
   uniform int hdr_shoulder;
   // reference SDR transfer: 0 pure 2.4, 1 pure 2.2, 2 sRGB piecewise
   uniform int hdr_sdr_eotf;
   // 0 Rec.709, 1 SMPTE-C, 2 EBU, 3 NTSC 1953
   uniform int hdr_src_primaries;
   // PQ(panel black) for the toe; zero when the frontend does not say
   uniform float hdr_black_pq;
   // linear Rec.2020 -> panel RGB; all zero when the panel is unknown
   uniform mat3 hdr_to_panel;
   // output format: 0 HDR10 PQ Rec.2020, 1 linear scRGB (1.0 = 80 nits)
   uniform int hdr_scrgb;
   // 1: write scene-linear light (1.0 = paper white) to the post
   // effects' half-float scene instead of encoding; they encode after.
   uniform int hdr_linear_out;
   // MDEC YUV Chroma Filter: 1 smooths the colour of a 24bpp picture.
   uniform int mdec_yuv;
   // fb is RGB5, whose codes stand for q*8 (1) or q*255/31 (2) on the
   // screen, and is made of those here: 0 leaves it to color_mode.
   uniform int fb_expand;
   // Supersampling or Adaptive Smoothing made the picture: its shades lie
   // between those of 8 bits, and need no grain to.
   uniform int fb_averaged;
   // The part of fb that has a picture (Supersampling's is VRAM's size
   // whatever it holds).
   uniform vec2 fb_part;
   // Adaptive Smoothing: how many times the picture was halved down to
   // native size (0: off), the halves, how flat it is where, its size and
   // the part shown (x0 y0 x1 y1), both in native pixels.
   uniform int smooth_levels;
   uniform highp sampler2D smooth_halves;
   uniform highp sampler2D smooth_bias;
   uniform vec2 smooth_size;
   uniform vec4 smooth_rect;

   vec3 pq_encode(vec3 nits) {
      float pq_m1 = 2610.0 / 16384.0;
      float pq_m2 = (2523.0 / 4096.0) * 128.0;
      float pq_c1 = 3424.0 / 4096.0;
      float pq_c2 = (2413.0 / 4096.0) * 32.0;
      float pq_c3 = (2392.0 / 4096.0) * 32.0;
      vec3 y = clamp(nits / 10000.0, vec3(0.0), vec3(1.0));
      vec3 ym = pow(y, vec3(pq_m1));
      return pow((pq_c1 + pq_c2 * ym) / (1.0 + pq_c3 * ym), vec3(pq_m2));
   }

   vec3 pq_decode(vec3 e) {
      float pq_m1 = 2610.0 / 16384.0;
      float pq_m2 = (2523.0 / 4096.0) * 128.0;
      float pq_c1 = 3424.0 / 4096.0;
      float pq_c2 = (2413.0 / 4096.0) * 32.0;
      float pq_c3 = (2392.0 / 4096.0) * 32.0;
      vec3 p = pow(clamp(e, vec3(0.0), vec3(1.0)), vec3(1.0 / pq_m2));
      return 10000.0 * pow(max(p - vec3(pq_c1), vec3(0.0)) / (vec3(pq_c2) - pq_c3 * p),
                           vec3(1.0 / pq_m1));
   }

   vec3 rec2020_to_709(vec3 c) {
      return vec3(
          1.6604903 * c.r + -0.5876391 * c.g + -0.0728516 * c.b,
         -0.1245500 * c.r +  1.1328999 * c.g + -0.0083480 * c.b,
         -0.0181511 * c.r + -0.1005787 * c.g +  1.1187299 * c.b);
   }

   vec3 sdr_to_linear(vec3 c) {
      if (hdr_sdr_eotf == 1)
         return pow(c, vec3(2.2));
      if (hdr_sdr_eotf == 2)
         return mix(pow((c + vec3(0.055)) / 1.055, vec3(2.4)),
                    c / 12.92,
                    vec3(lessThanEqual(c, vec3(0.04045))));
      return pow(c, vec3(2.4));
   }

   vec3 linear_to_sdr(vec3 c) {
      c = max(c, vec3(0.0));
      if (hdr_sdr_eotf == 1)
         return pow(c, vec3(1.0 / 2.2));
      if (hdr_sdr_eotf == 2)
         return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - vec3(0.055),
                    c * 12.92,
                    vec3(lessThanEqual(c, vec3(0.0031308))));
      return pow(c, vec3(1.0 / 2.4));
   }

   vec3 src_primaries_to_709(vec3 c) {
      if (hdr_src_primaries == 1)          /* SMPTE-C */
         return vec3(
             0.939542064 * c.r +  0.050181357 * c.g +  0.010276579 * c.b,
             0.017772223 * c.r +  0.965792862 * c.g +  0.016434914 * c.b,
            -0.001621600 * c.r + -0.004369750 * c.g +  1.005991350 * c.b);
      else if (hdr_src_primaries == 2)     /* EBU */
         return vec3(
             1.044043209 * c.r + -0.044043209 * c.g,
                                   c.g,
                                   0.011793378 * c.g +  0.988206622 * c.b);
      else if (hdr_src_primaries == 3)     /* NTSC 1953 */
         return vec3(
             1.486156846 * c.r + -0.403554906 * c.g + -0.082601940 * c.b,
            -0.025101109 * c.r +  0.954024686 * c.g +  0.071076423 * c.b,
            -0.027224002 * c.r + -0.044095233 * c.g +  1.071319235 * c.b);
      return c;
   }

   vec3 rec709_to_target(vec3 c) {
      if (hdr_expand_gamut == 1)           /* Expanded */
         return vec3(
             0.6274040 * c.r +  0.3292820 * c.g +  0.0433136 * c.b,
             0.0457456 * c.r +  0.9417770 * c.g +  0.0124772 * c.b,
            -0.0012106 * c.r +  0.0176041 * c.g +  0.9836070 * c.b);
      else if (hdr_expand_gamut == 2)      /* Wide (DCI-P3) */
         return vec3(
             0.8215873 * c.r +  0.1763479 * c.g +  0.0020641 * c.b,
             0.0328261 * c.r +  0.9695096 * c.g + -0.0023367 * c.b,
             0.0188038 * c.r +  0.0725063 * c.g +  0.9086907 * c.b);
      else if (hdr_expand_gamut == 3)      /* Super (stay Rec.709) */
         return c;
      return vec3(                         /* Accurate: 709 -> 2020 */
          0.6274040 * c.r + 0.3292820 * c.g + 0.0433136 * c.b,
          0.0690970 * c.r + 0.9195400 * c.g + 0.0113612 * c.b,
          0.0163916 * c.r + 0.0880132 * c.g + 0.8955950 * c.b);
   }

   // Panel gamut compression and the BT.2390 black-floor toe; see
   // panel_gamut_compress and pq_black_floor in hdr.h for the derivation.
   vec3 panel_gamut_compress(vec3 lin2020) {
      if (hdr_to_panel[0][0] == 0.0)
         return lin2020;
      vec3 p = hdr_to_panel * lin2020;
      float ach = max(p.r, max(p.g, p.b));
      if (ach <= 0.0)
         return lin2020;
      vec3 d = (vec3(ach) - p) / ach;
      if (max(d.r, max(d.g, d.b)) <= 0.9)
         return lin2020;
      vec3 x = max(d - vec3(0.9), vec3(0.0));
      d = mix(d, vec3(0.9) + x / (vec3(1.0) + x / 0.1), greaterThan(d, vec3(0.9)));
      return inverse(hdr_to_panel) * (vec3(ach) - d * ach);
   }

   vec3 pq_black_floor(vec3 e) {
      if (hdr_black_pq <= 0.0)
         return e;
      vec3 t = vec3(1.0) - e;
      t = t * t;
      return e + hdr_black_pq * (t * t);
   }

   vec3 encode_hdr_output(vec3 rgb) {
      // One transfer function across the whole range, then compress the
      // overshoot above paper white with a C1-continuous knee driven by
      // the peak channel (chromaticity-preserving). See hdr.h for the
      // full derivation; the small-o series avoids the catastrophic
      // cancellation of (1-exp(-o))/o right at reference white.
      float headroom = max(hdr_max_nits - hdr_paper_white, 0.0);
      vec3 lin = src_primaries_to_709(sdr_to_linear(max(rgb, vec3(0.0)))) * hdr_paper_white;
      // The Display Transform (hdr_transform.glsl.h, spliced in at program
      // build) replaces the knee when a curve is selected.
      if (dt.mode.x > 0.5) {
         bool absolute;
         lin = dt_apply(lin / hdr_paper_white, hdr_paper_white, absolute);
         if (!absolute)
            lin = panel_gamut_compress(rec709_to_target(lin * hdr_paper_white));
      } else {
         vec3 over = (headroom > 0.0)
                        ? max(lin - vec3(hdr_paper_white), vec3(0.0))
                        : vec3(0.0);
         float omax = max(over.r, max(over.g, over.b));
         float o = (omax > 0.0) ? (omax / headroom) : 0.0;
         float knee = 0.0;
         if (o > 0.0) {
            if (hdr_shoulder == 1)
               knee = (o < 1e-2)
                         ? (1.0 - o * (0.5 - o * (1.0 / 6.0)))
                         : ((1.0 - exp(-o)) / o);
            else
               knee = 1.0 / (o + 1.0);
         }
         lin = min(lin, vec3(hdr_paper_white)) + over * knee;
         lin = rec709_to_target(lin);
         lin = panel_gamut_compress(lin);
      }
      // Same graded light in either format; see encode_hdr_output in hdr.h.
      if (hdr_scrgb == 0)
         return pq_black_floor(pq_encode(lin));
      if (hdr_black_pq > 0.0)
         lin = pq_decode(pq_black_floor(pq_encode(lin)));
      return rec2020_to_709(lin) * (1.0 / 80.0);
   }

   // Debanding dither for the genuinely quantised paths (see hdr.h):
   // ~1 8-bit-LSB of triangular-PDF noise via interleaved gradient
   // noise, three decorrelated per-channel fields so the grain carries
   // no chroma tint. Applied in gamma space before the PQ encode.
   float hdr_ign(vec2 p, vec2 k) {
      return fract(52.9829189 * fract(dot(p, k)));
   }

   float hdr_tri(float u) {
      return u < 0.5 ? sqrt(2.0 * u) - 1.0 : 1.0 - sqrt(2.0 - 2.0 * u);
   }

   vec3 hdr_deband(vec3 rgb, vec2 fragcoord) {
      vec3 t = vec3(
         hdr_tri(hdr_ign(fragcoord, vec2( 0.06711056,  0.00583715))),
         hdr_tri(hdr_ign(fragcoord, vec2( 0.00583715,  0.06711056))),
         hdr_tri(hdr_ign(fragcoord, vec2( 0.06711056, -0.00583715))));
      return rgb + t * (1.0 / 255.0);
   }

   // The chroma of a filtered movie is finer than 8 bits already: only its
   // luma is dithered, by the same on every channel.
   vec3 hdr_deband_luma(vec3 rgb, vec2 fragcoord) {
      return rgb + vec3(hdr_tri(hdr_ign(fragcoord,
            vec2(0.06711056, 0.00583715)))) * (1.0 / 255.0);
   }

   // 24bpp pixel (x, y) of the display, in native pixels: three bytes a
   // pixel, laid over VRAM's 16-bit words. A picture may run over the
   // edges of VRAM: it goes on at the other side, as the console's does.
   vec3 sample_bpp24(ivec2 at) {
      int  s  = int(internal_upscaling);
      int  x  = int(offset.x) + ((at.x * 3) >> 1);
      int  y  = ((int(offset.y) + at.y) & 511) * s;
      uint c0 = rebuild_color(texelFetch(fb, ivec2((x & 1023) * s, y), 0));
      uint c1 = rebuild_color(texelFetch(fb, ivec2(((x + 1) & 1023) * s, y), 0));
      // An odd pixel starts in the middle of a word
      uint c  = ((c1 << 16U) | c0) >> (8U * uint(at.x & 1));
      return vec3(float(c & 0xffU), float((c >> 8U) & 0xffU),
            float((c >> 16U) & 0xffU)) / 255.0;
   }

   vec3 sample_bpp24_quad(ivec2 at) {
      return 0.25 * (sample_bpp24(at) + sample_bpp24(at + ivec2(1, 0))
            + sample_bpp24(at + ivec2(0, 1)) + sample_bpp24(at + ivec2(1, 1)));
   }

   // The MDEC decodes a movie's chroma at half its size and repeats it:
   // here it is interpolated instead, with the luma left as it is. As
   // sample_bpp24_yuv in shaders_vulkan/quad.frag.
   vec3 sample_bpp24_yuv(ivec2 at) {
      mat3 rgb_to_yuv = mat3(0.299, -0.14713, 0.615, 0.587, -0.28886, -0.51499,
            0.114, 0.436, -0.10001);
      mat3 yuv_to_rgb = mat3(1.0, 1.0, 1.0, 0.0, -0.39465, 2.03211,
            1.13983, -0.58060, 0.0);
      ivec2 base   = at - ivec2(1);
      ivec2 low    = base & ivec2(~1);
      ivec2 high   = low + ivec2(2);
      vec2  weight = vec2(base & ivec2(1)) * 0.5 + vec2(0.25);
      low          = max(low, ivec2(0));
      high         = max(high, ivec2(0));
      vec3 top     = mix(sample_bpp24_quad(low),
            sample_bpp24_quad(ivec2(high.x, low.y)), weight.x);
      vec3 bottom  = mix(sample_bpp24_quad(ivec2(low.x, high.y)),
            sample_bpp24_quad(high), weight.x);
      vec3 yuv     = rgb_to_yuv * mix(top, bottom, weight.y);
      yuv.x        = (rgb_to_yuv * sample_bpp24(at)).x;
      return yuv_to_rgb * yuv;
   }

   vec3 fb_color(vec2 uv) {
      vec3 c = texture(fb, uv).rgb;
      if (fb_expand != 0) {
         vec3 q = floor(c * 31.0 + vec3(0.5));
         c = (fb_expand == 1 ? q * 8.0
               : floor(q * (255.0 / 31.0) + vec3(0.5))) / 255.0;
      }
      return c;
   }

   // The picture halved @level times, at native pixel @at
   vec3 smooth_level(int level, vec2 at) {
      vec2 half_texel = vec2(0.5 * exp2(float(level - smooth_levels)));
      vec2 inside = clamp(at, smooth_rect.xy + half_texel,
            smooth_rect.zw - half_texel);
      return textureLod(smooth_halves, inside / vec2(1024.0, 512.0),
            float(level - 1)).rgb;
   }

   // As shaders_vulkan/mipmap_resolve.frag: the flatter, the coarser
   vec3 smooth_color(vec2 uv) {
      vec2  at    = uv * smooth_size;
      vec2  inner = clamp(at, smooth_rect.xy + vec2(0.5),
            smooth_rect.zw - vec2(0.5));
      float lod   = float(smooth_levels) * textureLod(smooth_bias,
            inner / vec2(1024.0, 512.0), 0.0).r;
      int   level = min(int(lod), smooth_levels - 1);
      vec3  fine  = level == 0 ? fb_color(uv) : smooth_level(level, at);
      if (lod <= 0.0)
         return fine;
      return mix(fine, smooth_level(level + 1, at), lod - float(level));
   }

   void main() {
      vec3 color;

      if (depth_24bpp == 0) {
         // Use the regular 16bpp mode, fetch directly from the framebuffer
         // texture. The alpha/mask bit is ignored here.
	vec2 off = vec2(offset) / vec2(1024., 512.);

	color = smooth_levels != 0 ? smooth_color(frag_fb_coord + off)
	      : fb_color((frag_fb_coord + off) * fb_part);
      } else {
         // In this mode we have to interpret the framebuffer as containing
         // 24bit RGB values instead of the usual 16bits 1555.
         ivec2 at = ivec2(frag_fb_coord * vec2(1024.0, 512.0));

         color = mdec_yuv != 0 ? sample_bpp24_yuv(at) : sample_bpp24(at);
      }

      /* Recover the logical code from RGB5 normalized storage. Texture
       * conversion may use bit replication, so use its nearest code rather
       * than truncating the sampled float. Choose the displayed byte here:
       * q/31 alone still relies on driver-dependent UNORM rounding. Actual
       * PS1 24-bit content bypasses this display policy. */
      if (depth_24bpp == 0 && color_mode == 3u)
         color = floor(clamp(color * (255.0 / 248.0), 0.0, 1.0) *
               255.0 + vec3(0.5)) / 255.0;
      else if (depth_24bpp == 0 && color_mode != 2u) {
         vec3 q5 = clamp(floor(color * 31.0 + vec3(0.5)),
                         vec3(0.0), vec3(31.0));
         vec3 display8 = color_mode == 0u ? q5 * 8.0 :
               floor(q5 * (255.0 / 31.0) + vec3(0.5));
         color = display8 / 255.0;
      }

      if (hdr_active != 0) {
         // Both display paths carry quantised content (5-bit VRAM or
         // 8-bit FMV) that would band at 10-bit; deband, then encode.
         if (fb_averaged == 0)
            color = (depth_24bpp != 0 && mdec_yuv != 0)
                  ? hdr_deband_luma(color, gl_FragCoord.xy)
                  : hdr_deband(color, gl_FragCoord.xy);
         if (hdr_linear_out != 0)
            frag_color = vec4(sdr_to_linear(max(color, vec3(0.0))), 1.0);
         else
            frag_color = vec4(encode_hdr_output(color), 1.0);
         return;
      }

      // The primaries the game was made on, where nothing after this has
      // them to apply (the HDR encode above, the cable's resolve)
      if (hdr_src_primaries != 0)
         color = linear_to_sdr(src_primaries_to_709(
                  sdr_to_linear(max(color, vec3(0.0)))));
      frag_color = vec4(color, 1.0);
   }
);
