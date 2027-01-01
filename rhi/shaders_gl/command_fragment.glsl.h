#include "shaders_common.h"

#undef command_fragment_name_

#ifdef FILTER_SABR
#define command_fragment_name_ command_fragment_sabr
#elif defined(FILTER_XBR)
#define command_fragment_name_ command_fragment_xbr
#elif defined(FILTER_BILINEAR)
#define command_fragment_name_ command_fragment_bilinear
#elif defined(FILTER_3POINT)
#define command_fragment_name_ command_fragment_3point
#elif defined(FILTER_JINC2)
#define command_fragment_name_ command_fragment_jinc2
#else
#define command_fragment_name_ command_fragment
#endif

static const char * command_fragment_name_ = GLSL_FRAGMENT(precision highp int;) GLSL_COPY_SAMPLER STRINGIZE(
uniform highp sampler2D fb_texture;
uniform highp sampler2D palette_texture;
)
#ifdef HAVE_OPENGLES3
STRINGIZE(
uniform highp sampler2D fb_feedback_texture;
)
#else
STRINGIZE(
uniform sampler2D fb_feedback_texture;
)
#endif
STRINGIZE(
uniform uint feedback_upscaling;

// Dither block size; zero disables the pattern for the whole program.
uniform uint dither_scaling;
// Ordinary drawing uses native RGB5 channels. Quantize explicitly
// so OpenGL's normalized conversion cannot round a feedback value to itself.
uniform uint native_rgb5;
// SDR byte storage: full-range 32bpp or enhanced 16bpp with q*8 encoding.
uniform uint byte_color_storage;
uniform highp COPY_SAMPLER blend_texture;
// 0: fixed-function; 1: average; 2: add; 3: subtract; 4: quarter-add.
uniform uint color_blend;
// 1: compensate native averaging; 2: truncate quarter source.
uniform uint native_blend;
// Reproduce the GPU's fixed-point texture modulation when precise PGXP
// colour is disabled.
uniform uint fixed_point_modulation;
// HDR fp16 target only. 0: saturate the modulated texture source to 1.0
// before blending (hardware behaviour; the UNORM targets do this at the
// write stage for free). 1: leave it hot for over-white single-layer
// additive glow ("HDR Additive Overbright"; the renderer sets this for
// plain additive draws only).
uniform uint hdr_hot;

// When 1, emit vec4(0.0) unconditionally: used by the zero-floor pass
// that follows each subtractive batch on the fp16 target (blend
// equation MAX against zero restores the hardware floor).
uniform uint force_zero;

// Positive values select a ceiling-only draw after the normal coverage
// discards. HDR subtraction clamps its destination to1; enhanced 16 additive
// batches clamp at248/255. Alpha and stencil are preserved by the host.
uniform float force_ceiling;

// 0: Only draw opaque pixels, 1: only draw semi-transparent pixels
uniform uint draw_semi_transparent;

// ---- HD texture replacement (shared rhi_tt texture tracker) ----
// Per-batch state set by gl_renderer_draw. hd_texture lives on unit 1.
uniform highp sampler2D hd_texture;
// 0: no replacement bound for this batch
uniform uint hd_enabled;
// The area of vram this hd texture covers (x, y, w, h)
uniform ivec4 hd_vram_rect;
// The area of this hd texture's own texels that may currently be used (x, y, w, h)
uniform ivec4 hd_texel_rect;

// GP0(E6h) bit 0, "Set mask while drawing". 0: the mask bit written to
// VRAM is bit 15 of the texture color (and zero for untextured
// primitives), 1: bit 15 is forced to one. GP0(E6h) bit 1 ("Check mask
// before draw") is handled outside the shader, by the stencil buffer.
uniform uint force_mask_bit;

in vec3 frag_shading_color;
flat in uint frag_native_flags;
)
#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
flat in uvec3 frag_color_origin;
flat in uvec3 frag_color_dx;
flat in uvec3 frag_color_dy;
flat in uvec4 frag_native_uv;
)
#endif
STRINGIZE(

// gpu_polygon.c supplies the finished PGXP depth-cued color.
// Only native fixed-point interpolation remains to be selected here.
vec3 pgxp_shading() {
)
#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
   if ((frag_native_flags & 1u) != 0u) {
      // Primitive passes use a zero-origin, full-VRAM viewport. Scissors
      // clip drawing without changing these integer VRAM coordinates.
      uvec2 coord = uvec2(gl_FragCoord.xy);
      uvec3 accum = frag_color_origin + coord.x * frag_color_dx +
            coord.y * frag_color_dy;
      return vec3((accum >> 12u) & 255u) / 255.0;
   }
)
#endif
STRINGIZE(
   // (rounded to a byte, as the console does; HDR keeps what is between)
   if (native_rgb5 == 0u && byte_color_storage == 0u)
      return frag_shading_color;
   return floor(max(frag_shading_color, vec3(0.0)) * 255.0 + vec3(0.501)) / 255.0;
}
// Texture page: base offset for texture lookup.
flat in uvec2 frag_texture_page;
// Texel coordinates within the page. Interpolated by OpenGL.
in vec2 smooth_texture_coord;
vec2 frag_texture_coord;
// Clut coordinates in VRAM
flat in uvec2 frag_clut;
// 0: no texture, 1: raw-texture, 2: blended
flat in uint frag_texture_blend_mode;
// 0: 16bpp (no clut), 1: 8bpp, 2: 4bpp
flat in uint frag_depth_shift;
// 0: No dithering, 1: dithering enabled
flat in uint frag_dither;
// 0: Opaque primitive, 1: semi-transparent primitive
flat in uint frag_semi_transparent;
// Texture window: [ X mask, X or, Y mask, Y or ]
flat in uvec4 frag_texture_window;
// Texture limits: [Umin, Vmin, Umax, Vmax]
flat in uvec4 frag_texture_limits;
// The sampled texture or palette contains GPU-rendered VRAM data.
flat in uint frag_framebuffer_feedback;
flat in uint frag_palette_cached;

out vec4 frag_color;

const uint BLEND_MODE_NO_TEXTURE    = 0U;
const uint BLEND_MODE_RAW_TEXTURE   = 1U;
const uint BLEND_MODE_TEXTURE_BLEND = 2U;

const uint FILTER_MODE_NEAREST      = 0U;
const uint FILTER_MODE_SABR         = 1U;

vec3 expand_color5(vec3 color5) {
   return floor(color5 * (255.0 / 31.0) + vec3(0.5)) / 255.0;
}

/* The snapshot retains byte colors for direct raw 32-bpp reads. Indexed
 * words and modulated feedback still use their authoritative RGB5 codes. */
bool raw_byte_feedback() {
   return native_rgb5 == 0u && byte_color_storage != 0u &&
         frag_depth_shift == 0u && frag_framebuffer_feedback != 0u &&
         feedback_upscaling != 0u &&
         frag_texture_blend_mode == BLEND_MODE_RAW_TEXTURE;
}

// Read a pixel in VRAM
vec4 vram_get_pixel(uint x, uint y) {
  x = (x & 0x3ffU);
  y = (y & 0x1ffU);

  if (frag_framebuffer_feedback != 0U && feedback_upscaling != 0U) {
     vec4 color = texelFetch(fb_feedback_texture,
           ivec2(x, y) * int(feedback_upscaling), 0);
     if (byte_color_storage != 0u)
        color.rgb = clamp(floor(color.rgb * (255.0 / 8.0) +
              vec3(0.001)), vec3(0.0), vec3(31.0)) / 31.0;
     else if (native_rgb5 == 0u)
        color.rgb *= 255.0 / 248.0;
     return color;
  }

  return texelFetch(fb_texture, ivec2(x, y), 0);
}

// Take a normalized color and convert it into a 16bit 1555 ABGR
// integer in the format used internally by the Playstation GPU.
uint rebuild_psx_color(vec4 color) {
  uint a = uint(floor(color.a + 0.5));
  uint r = uint(floor(color.r * 31. + 0.5));
  uint g = uint(floor(color.g * 31. + 0.5));
  uint b = uint(floor(color.b * 31. + 0.5));

)
STRINGIZE(
  return (a << 15) | (b << 10) | (g << 5) | r;
)
STRINGIZE(
}

// Texture color 0x0000 is special in the Playstation GPU, it denotes
// a fully transparent texel (even for opaque draw commands). If you
// want black you have to use an opaque draw command and use `0x8000`
// instead.
bool is_transparent(vec4 texel) {
  // SDR samples are exact RGB5 or byte codes. Test zero directly without
  // rounding small 32-bpp colors away; retain the existing HDR word policy.
  if (native_rgb5 != 0u || byte_color_storage != 0u)
     return all(equal(texel, vec4(0.0)));
  return rebuild_psx_color(texel) == 0U;
}

// reinterpret 5551 color for GLES (doesn't support 1555 REV)
)
#ifdef HAVE_OPENGLES3
STRINGIZE(
vec4 reinterpret_color(vec4 color) {
  return color;
}
)
#else
STRINGIZE(
vec4 reinterpret_color(vec4 color) {
  // rebuild as 5551
  uint pre_bits = rebuild_psx_color(color);

  // interpret as 1555
  float a = float((pre_bits & 0x8000U) >> 15);
  float b = float((pre_bits & 0x7C00U) >> 10) / 31.;
  float g = float((pre_bits & 0x3E0U) >> 5) / 31.;
  float r = float(pre_bits & 0x1FU) / 31.;

  return vec4(r, g, b, a);
}
)
#endif
STRINGIZE(

// ---- HD texture replacement sampling ----
// Port of rhi/shaders_vulkan/hdtextures.h onto this shader's varyings:
// vUV -> frag_texture_coord, vBaseUV -> frag_texture_page,
// vParam.z & 3 -> frag_depth_shift, vTexLimits -> frag_texture_limits,
// vWindow (mask.xy, or.zw) -> frag_texture_window (x_mask, x_or, y_mask,
// y_or - note the interleaved component order), push constants ->
// hd_vram_rect / hd_texel_rect uniforms. All int->float conversions are
// explicit for GLES3 (no implicit conversions in ES GLSL).
//
// Three spaces: local (page texels), vram, and hd_texture. local->vram
// via the depth shift; vram->hd via hd_vram_rect + hd_texel_rect.

struct HdLevelInfo {
   vec4 clamp_rect;        // clamp window in level texels
   vec4 level_texel_rect;  // (left, top, right-exclusive, bottom-exclusive)
   vec2 local_to_level;    // hd texels per local texel at this level
   vec2 level_texel_offset;
   int level;
};

void hd_make_level(int l, out HdLevelInfo level) {
   ivec2 v2l_i = (hd_texel_rect.zw / hd_vram_rect.zw) >> l;
   vec2 vram_to_level = vec2(v2l_i);
   ivec4 texel_rect = hd_texel_rect >> l;
   level.level = l;
   level.local_to_level = vec2(1.0 / float(1 << int(frag_depth_shift)), 1.0) * vram_to_level;
   level.clamp_rect = vec4(vec2(frag_texture_limits.xy) * level.local_to_level,
         (vec2(frag_texture_limits.zw) + vec2(1.0)) * level.local_to_level - vec2(1.0));
   level.level_texel_rect = vec4(vec2(texel_rect.xy), vec2(texel_rect.xy + texel_rect.zw));
   level.level_texel_offset = (vec2(frag_texture_page) - vec2(hd_vram_rect.xy)) * vram_to_level
         + vec2(texel_rect.xy);
}

vec2 hd_limit_coord(vec2 hd_uv, in HdLevelInfo level) {
   vec2 hd_clamped = clamp(hd_uv, level.clamp_rect.xy, level.clamp_rect.zw);
   vec2 local_clamped = hd_clamped / level.local_to_level;
   // Texture window: frag_texture_window = (x_mask, x_or, y_mask, y_or)
   vec2 local_limited = vec2((ivec2(local_clamped) & ivec2(frag_texture_window.xz))
         | ivec2(frag_texture_window.yw)) + fract(local_clamped);
   return local_limited * level.local_to_level;
}

bool hd_texel_valid(ivec2 texel, in HdLevelInfo level) {
   return !any(bvec4(lessThan(vec2(texel), level.level_texel_rect.xy),
         greaterThanEqual(vec2(texel), level.level_texel_rect.zw)));
}

ivec2 hd_texel_at(vec2 hd_uv, in HdLevelInfo level) {
   return ivec2(level.level_texel_offset + hd_limit_coord(hd_uv, level));
}

vec4 hd_sample_nearest(vec2 hd_uv, in HdLevelInfo level, inout bool valid) {
   ivec2 texel = hd_texel_at(hd_uv, level);
   vec4 color = texelFetch(hd_texture, texel, level.level);
   // (0,0,0,1) is the fall-through-to-SD sentinel (see the fused page clear)
   valid = valid && hd_texel_valid(texel, level) && color != vec4(0.0, 0.0, 0.0, 1.0);
   return color;
}

// modified from the Vulkan port of vram.h
vec4 hd_sample_bilinear(vec2 uv /* hd */, in HdLevelInfo level, inout bool valid) {
   // interpolate from centre of texel
   vec2 uv_frac = fract(uv) - vec2(0.5, 0.5);
   vec2 uv_offs = sign(uv_frac);
   uv_frac = abs(uv_frac);

   // sample 4 nearest texels
   vec4 texel_00 = hd_sample_nearest(vec2(uv.x, uv.y), level, valid);
   vec4 texel_10 = hd_sample_nearest(vec2(uv.x + uv_offs.x, uv.y), level, valid);
   vec4 texel_01 = hd_sample_nearest(vec2(uv.x, uv.y + uv_offs.y), level, valid);
   vec4 texel_11 = hd_sample_nearest(vec2(uv.x + uv_offs.x, uv.y + uv_offs.y), level, valid);

   // test for fully transparent texel; .w becomes a weight for true transparency
   texel_00.w = (texel_00 != vec4(0.0)) ? 1.0 : 0.0;
   texel_10.w = (texel_10 != vec4(0.0)) ? 1.0 : 0.0;
   texel_01.w = (texel_01 != vec4(0.0)) ? 1.0 : 0.0;
   texel_11.w = (texel_11 != vec4(0.0)) ? 1.0 : 0.0;

   // average samples
   return texel_00 * (1. - uv_frac.x) * (1. - uv_frac.y)
        + texel_10 * uv_frac.x * (1. - uv_frac.y)
        + texel_01 * (1. - uv_frac.x) * uv_frac.y
        + texel_11 * uv_frac.x * uv_frac.y;
}

// Nearest lookup in SD (local) coords; replaces the NN texel when it hits
// real replacement content (mirrors sample_hd_texture_nearest_hack).
bool hd_sample_nearest_sd(vec2 uv /* local */, out vec4 color) {
   HdLevelInfo level;
   bool valid = true;
   hd_make_level(0, level);
   color = hd_sample_nearest(uv * level.local_to_level, level, valid);
   return valid;
}

vec4 hd_sample_trilinear(vec2 uv /* local */, out bool valid) {
   ivec2 vram_to_local = ivec2(1 << int(frag_depth_shift), 1);
   vec2 hd_uv = uv / vec2(vram_to_local)
         * (vec2(hd_texel_rect.zw) / vec2(hd_vram_rect.zw));
   // GL 3.3 / GLES3 have no textureQueryLod in the fragment stage; derive
   // the LOD from screen-space derivatives of the HD texel coordinate.
   vec2 duvdx = dFdx(hd_uv);
   vec2 duvdy = dFdy(hd_uv);
   float lod = max(0.5 * log2(max(max(dot(duvdx, duvdx), dot(duvdy, duvdy)), 1e-12)), 0.0);
   int lod_low = int(lod);
   int lod_high = lod_low + 1;
   float t = fract(lod);

   // Do not sample a mipmap level that is below native resolution.
   vec2 axis_lod = log2(vec2(hd_texel_rect.zw)
         / (vec2(hd_vram_rect.zw) * vec2(vram_to_local)));
   int max_lod = max(0, int(min(axis_lod.x, axis_lod.y)));
   HdLevelInfo level;
   vec4 color_high;
   vec4 color;

   lod_low = clamp(lod_low, 0, max_lod);
   lod_high = clamp(lod_high, 0, max_lod);

   hd_make_level(lod_high, level);
   valid = true;
   color_high = hd_sample_bilinear(uv * level.local_to_level, level, valid);

   if (lod_low != lod_high) {
      vec4 color_low;
      hd_make_level(lod_low, level);
      color_low = hd_sample_bilinear(uv * level.local_to_level, level, valid);
      color = mix(color_low, color_high, t);
   } else {
      color = color_high;
   }
   // Remove the influence of transparent samples on the color (they are
   // vec4(0.0), so they pull the color towards black).
   if (color.a > 1e-6) {
      color.rgb /= color.a;
   }
   return color;
}

// PlayStation dithering pattern. The offset is selected based on the
// pixel position in VRAM, by blocks of 4x4 pixels. The value is added
// to the 8bit color components before they're truncated to 5 bits.
//// TODO: r5 - There might be extra line breaks in here
const int dither_pattern[16] =
  int[16](-4,  0, -3,  1,
           2, -2,  3, -1,
          -3,  1, -4,  0,
           3, -1,  2, -2);

vec4 sample_texel(vec2 coords) {
		
   // Number of texel per VRAM 16bit "pixel" for the current depth
   uint pix_per_hw = 1U << frag_depth_shift;
   
   //coords += vec2(0.001, 0.001);
   
   // Texture pages are limited to 256x256 pixels
   // and a rectangle that runs over the edge comes in again at the other
   uint tex_last = (frag_native_flags & 32u) != 0u ? 0xffffU : 0xffU;
   uint tex_x = uint(clamp(coords.x, 0.0, float(tex_last)));
   uint tex_y = uint(clamp(coords.y, 0.0, float(tex_last)));

)
#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
   // Wrapped native byte UVs already reproduce DrawTriangle. Vertex
   // limits only constrain the floating interpolation used by enhancements.
   if ((frag_native_flags & 2u) == 0u)
)
#endif
STRINGIZE(
   {
      tex_x = clamp(tex_x, frag_texture_limits[0], frag_texture_limits[2]);
      tex_y = clamp(tex_y, frag_texture_limits[1], frag_texture_limits[3]);
   }

   tex_x &= 0xffU;
   tex_y &= 0xffU;

   // Texture window adjustments
   tex_x = (tex_x & frag_texture_window[0]) | frag_texture_window[1];
   tex_y = (tex_y & frag_texture_window[2]) | frag_texture_window[3];

   // Adjust x coordinate based on the texel color depth.
   uint tex_x_pix = tex_x / pix_per_hw;

   tex_x_pix += frag_texture_page.x;
   tex_y += frag_texture_page.y;

   vec4 texel;
   if (frag_depth_shift == 0U && frag_framebuffer_feedback != 0U &&
       feedback_upscaling != 0U)
   {
      vec2 feedback_phase = clamp(coords, vec2(0.0),
            vec2(float(tex_last)));
      feedback_phase = clamp(feedback_phase, vec2(frag_texture_limits.xy),
            vec2(frag_texture_limits.zw));
      vec2 feedback_coord = vec2(tex_x_pix & 0x3ffU, tex_y & 0x1ffU) +
            fract(feedback_phase);
      texel = texelFetch(fb_feedback_texture,
            ivec2(feedback_coord * float(feedback_upscaling)), 0);
      if (byte_color_storage != 0u &&
          !raw_byte_feedback())
         texel.rgb = clamp(floor(texel.rgb * (255.0 / 8.0) +
               vec3(0.001)), vec3(0.0), vec3(31.0)) / 31.0;
      else if (native_rgb5 == 0u && byte_color_storage == 0u)
         texel.rgb *= 255.0 / 248.0;
   }
   else
      texel = vram_get_pixel(tex_x_pix, tex_y);

   if (frag_depth_shift > 0U) {
      // 8 and 4bpp textures are paletted so we need to lookup the
      // real color in the CLUT

      // 8 and 4bpp textures contain several texels per 16bit VRAM
      // "pixel"
      float tex_x_float = coords.x / float(pix_per_hw);

      // An HDR picture has colors between the console's: they are cut to
      // its 5 bits, not rounded, to be read as a word.
      if (native_rgb5 == 0u && byte_color_storage == 0u &&
          frag_framebuffer_feedback != 0U && feedback_upscaling != 0U)
         texel.rgb = clamp(floor(texel.rgb * 31.0 + vec3(0.06)),
               vec3(0.0), vec3(31.0)) / 31.0;
      uint icolor = rebuild_psx_color(texel);

      // A little bitwise magic to get the index in the CLUT. 4bpp
      // textures have 4 texels per VRAM "pixel", 8bpp have 2. We need
      // to shift the current color to find the proper part of the
      // halfword and then mask away the rest.

      // Bits per pixel (4 or 8)
      uint bpp = 16U >> frag_depth_shift;

      // 0xf for 4bpp, 0xff for 8bpp
      uint mask = ((1U << bpp) - 1U);

      // 0...3 for 4bpp, 0...1 for 8bpp
      uint align = tex_x & ((1U << frag_depth_shift) - 1U);

      // 0, 4, 8 or 12 for 4bpp, 0 or 8 for 8bpp
      uint shift = (align * bpp);

      // Finally we have the index in the CLUT
      uint index = (icolor >> shift) & mask;

      if (frag_palette_cached != 0U)
         texel = texelFetch(palette_texture, ivec2(index, 0), 0);
      else
         texel = vram_get_pixel(frag_clut.x + index, frag_clut.y);
   }

   // RGB5 texture sampling may use bit replication. Recover the exact
   // normalized level before filtering or modulation, rather than letting
   // that conversion error choose the neighboring source code.
   if (native_rgb5 != 0u)
      texel.rgb = floor(texel.rgb * 31.0 + vec3(0.5)) / 31.0;
   /* Choose the expanded byte before modulation: shade 128 must copy the
    * same color as a raw draw. Snapshot byte colors already have that code. */
   else if (byte_color_storage != 0u && !raw_byte_feedback())
      texel.rgb = expand_color5(floor(texel.rgb * 31.0 + vec3(0.5)));
)
#ifdef HAVE_OPENGLES3
STRINGIZE(
   return reinterpret_color(texel);
)
#else
STRINGIZE(
   return texel;
)
#endif
STRINGIZE(
}
)

#if defined(FILTER_SABR) || defined(FILTER_XBR)
STRINGIZE(
in vec2 tc;
in vec4 xyp_1_2_3;
in vec4 xyp_6_7_8;
in vec4 xyp_11_12_13;
in vec4 xyp_16_17_18;
in vec4 xyp_21_22_23;
in vec4 xyp_5_10_15;
in vec4 xyp_9_14_9;

float c_df(vec3 c1, vec3 c2) {
	vec3 df = abs(c1 - c2);
	return df.r + df.g + df.b;
}

const float coef = 2.0;
)
#endif

#ifdef FILTER_SABR
STRINGIZE(
// constants and functions for sabr
const  vec4 Ai  = vec4( 1.0, -1.0, -1.0,  1.0);
const  vec4 B45 = vec4( 1.0,  1.0, -1.0, -1.0);
const  vec4 C45 = vec4( 1.5,  0.5, -0.5,  0.5);
const  vec4 B30 = vec4( 0.5,  2.0, -0.5, -2.0);
const  vec4 C30 = vec4( 1.0,  1.0, -0.5,  0.0);
const  vec4 B60 = vec4( 2.0,  0.5, -2.0, -0.5);
const  vec4 C60 = vec4( 2.0,  0.0, -1.0,  0.5);

const  vec4 M45 = vec4(0.4, 0.4, 0.4, 0.4);
const  vec4 M30 = vec4(0.2, 0.4, 0.2, 0.4);
const  vec4 M60 = M30.yxwz;
const  vec4 Mshift = vec4(0.2, 0.2, 0.2, 0.2);

const  vec4 threshold = vec4(0.32, 0.32, 0.32, 0.32);

const  vec3 lum = vec3(0.21, 0.72, 0.07);

vec4 lum_to(vec3 v0, vec3 v1, vec3 v2, vec3 v3) {
	return vec4(dot(lum, v0), dot(lum, v1), dot(lum, v2), dot(lum, v3));
}

vec4 lum_df(vec4 A, vec4 B) {
	return abs(A - B);
}

bvec4 lum_eq(vec4 A, vec4 B) {
	return lessThan(lum_df(A, B) , vec4(threshold));
}

vec4 lum_wd(vec4 a, vec4 b, vec4 c, vec4 d, vec4 e, vec4 f, vec4 g, vec4 h) {
	return lum_df(a, b) + lum_df(a, c) + lum_df(d, e) + lum_df(d, f) + 4.0 * lum_df(g, h);
}

//sabr
vec4 get_texel_sabr(inout float opacity)
{
	// Store mask values
	vec3 P1  = sample_texel(xyp_1_2_3.xw   ).rgb;
	vec3 P2  = sample_texel(xyp_1_2_3.yw   ).rgb;
	vec3 P3  = sample_texel(xyp_1_2_3.zw   ).rgb;

	vec3 P6  = sample_texel(xyp_6_7_8.xw   ).rgb;
	vec4 S7 = sample_texel(xyp_6_7_8.yw);
	vec3 P7 = S7.rgb;
	S7.a = 1. - float(is_transparent(S7));
	vec3 P8  = sample_texel(xyp_6_7_8.zw   ).rgb;

	vec4 S11 = sample_texel(xyp_11_12_13.xw);
	vec3 P11 = S11.rgb;
	S11.a = 1. - float(is_transparent(S11));
	vec4 S12 = sample_texel(xyp_11_12_13.yw);
	vec3 P12 = S12.rgb;
	S12.a = 1. - float(is_transparent(S12));
	vec4 S13 = sample_texel(xyp_11_12_13.zw);
	vec3 P13 = S13.rgb;
	S13.a = 1. - float(is_transparent(S13));

	vec3 P16 = sample_texel(xyp_16_17_18.xw).rgb;
	vec4 S17 = sample_texel(xyp_16_17_18.yw);
	vec3 P17 = S17.rgb;
	S17.a = 1. - float(is_transparent(S17));
	vec3 P18 = sample_texel(xyp_16_17_18.zw).rgb;

	vec3 P21 = sample_texel(xyp_21_22_23.xw).rgb;
	vec3 P22 = sample_texel(xyp_21_22_23.yw).rgb;
	vec3 P23 = sample_texel(xyp_21_22_23.zw).rgb;

	vec3 P5  = sample_texel(xyp_5_10_15.xy ).rgb;
	vec3 P10 = sample_texel(xyp_5_10_15.xz ).rgb;
	vec3 P15 = sample_texel(xyp_5_10_15.xw ).rgb;

	vec3 P9  = sample_texel(xyp_9_14_9.xy  ).rgb;
	vec3 P14 = sample_texel(xyp_9_14_9.xz  ).rgb;
	vec3 P19 = sample_texel(xyp_9_14_9.xw  ).rgb;

// Store luminance values of each point
	vec4 p7  = lum_to(P7,  P11, P17, P13);
	vec4 p8  = lum_to(P8,  P6,  P16, P18);
	vec4 p11 = p7.yzwx;                      // P11, P17, P13, P7
	vec4 p12 = lum_to(P12, P12, P12, P12);
	vec4 p13 = p7.wxyz;                      // P13, P7,  P11, P17
	vec4 p14 = lum_to(P14, P2,  P10, P22);
	vec4 p16 = p8.zwxy;                      // P16, P18, P8,  P6
	vec4 p17 = p7.zwxy;                      // P11, P17, P13, P7
	vec4 p18 = p8.wxyz;                      // P18, P8,  P6,  P16
	vec4 p19 = lum_to(P19, P3,  P5,  P21);
	vec4 p22 = p14.wxyz;                     // P22, P14, P2,  P10
	vec4 p23 = lum_to(P23, P9,  P1,  P15);

	vec2 fp = fract(tc);

	vec4 ma45 = smoothstep(C45 - M45, C45 + M45, Ai * fp.y + B45 * fp.x);
	vec4 ma30 = smoothstep(C30 - M30, C30 + M30, Ai * fp.y + B30 * fp.x);
	vec4 ma60 = smoothstep(C60 - M60, C60 + M60, Ai * fp.y + B60 * fp.x);
	vec4 marn = smoothstep(C45 - M45 + Mshift, C45 + M45 + Mshift, Ai * fp.y + B45 * fp.x);

	vec4 e45   = lum_wd(p12, p8, p16, p18, p22, p14, p17, p13);
	vec4 econt = lum_wd(p17, p11, p23, p13, p7, p19, p12, p18);
	vec4 e30   = lum_df(p13, p16);
	vec4 e60   = lum_df(p8, p17);

    vec4 final45 = vec4(1.0);
	vec4 final30 = vec4(0.0);
	vec4 final60 = vec4(0.0);
	vec4 final36 = vec4(0.0);
	vec4 finalrn = vec4(0.0);

	vec4 px = step(lum_df(p12, p17), lum_df(p12, p13));

	vec4 mac = final36 * max(ma30, ma60) + final30 * ma30 + final60 * ma60 + final45 * ma45 + finalrn * marn;

	vec4 res1 = S12;
	res1 = mix(res1, mix(S13, S17, px.x), mac.x);
	res1 = mix(res1, mix(S7, S13, px.y), mac.y);
	res1 = mix(res1, mix(S11, S7, px.z), mac.z);
	res1 = mix(res1, mix(S17, S11, px.w), mac.w);

	vec4 res2 = S12;
	res2 = mix(res2, mix(S17, S11, px.w), mac.w);
	res2 = mix(res2, mix(S11, S7, px.z), mac.z);
	res2 = mix(res2, mix(S7, S13, px.y), mac.y);
	res2 = mix(res2, mix(S13, S17, px.x), mac.x);

	float texel_alpha = sample_texel(vec2(frag_texture_coord.x, frag_texture_coord.y)).w;

   vec4 mixed = mix(res1, res2, step(c_df(P12, res1.rgb), c_df(P12, res2.rgb)));

   // without the black of the transparent ones, as the others
   opacity = mixed.a;
   vec4 texel = vec4(mixed.rgb * (1./max(opacity, 0.001)), texel_alpha);

   return texel;
}
)
#endif

#ifdef FILTER_XBR
STRINGIZE(
const int BLEND_NONE = 0;
const int BLEND_NORMAL = 1;
const int BLEND_DOMINANT = 2;
const float LUMINANCE_WEIGHT = 1.0;
const float EQUAL_COLOR_TOLERANCE = 0.1176470588235294;
const float STEEP_DIRECTION_THRESHOLD = 2.2;
const float DOMINANT_DIRECTION_THRESHOLD = 3.6;
const vec4 w = vec4(0.2627, 0.6780, 0.0593, 0.5);

float DistYCbCr(vec4 pixA, vec4 pixB)
{
  const float scaleB = 0.5 / (1.0 - w.b);
  const float scaleR = 0.5 / (1.0 - w.r);
  vec4 diff = pixA - pixB;
  float Y = dot(diff, w);
  float Cb = scaleB * (diff.b - Y);
  float Cr = scaleR * (diff.r - Y);

  return sqrt(((LUMINANCE_WEIGHT * Y) * (LUMINANCE_WEIGHT * Y)) + (Cb * Cb) + (Cr * Cr));
}

bool IsPixEqual(const vec4 pixA, const vec4 pixB)
{
  return (DistYCbCr(pixA, pixB) < EQUAL_COLOR_TOLERANCE);
}

float get_left_ratio(vec2 center, vec2 origin, vec2 direction, vec2 scale)
{
  vec2 P0 = center - origin;
  vec2 proj = direction * (dot(P0, direction) / dot(direction, direction));
  vec2 distv = P0 - proj;
  vec2 orth = vec2(-direction.y, direction.x);
  float side = sign(dot(P0, orth));
  float v = side * length(distv * scale);

//  return step(0, v);
  return smoothstep(-sqrt(2.0)/2.0, sqrt(2.0)/2.0, v);
}

bool eq(vec4 a, vec4 b){
   return (a == b);
}

bool neq(vec4 a, vec4 b){
   return (a != b);
}

vec4 P(vec2 coord, int x, int y){
   return sample_texel(coord + vec2(x, y));
}

vec4 get_texel_xbr(out float opacity)
{
  //---------------------------------------
  // Input Pixel Mapping:  -|x|x|x|-
  //                       x|A|B|C|x
  //                       x|D|E|F|x
  //                       x|G|H|I|x
  //                       -|x|x|x|-

  vec2 scale = vec2(8.0);
  vec2 pos = fract(frag_texture_coord.xy) - vec2(0.5, 0.5);
  vec2 coord = frag_texture_coord.xy - pos;

  vec4 A = P(coord, -1,-1);
  A.w = 1. - float(is_transparent(A));
  vec4 B = P(coord,  0,-1);
  B.w = 1. - float(is_transparent(B));
  vec4 C = P(coord,  1,-1);
  C.w = 1. - float(is_transparent(C));
  vec4 D = P(coord, -1, 0);
  D.w = 1. - float(is_transparent(D));
  vec4 E = P(coord,  0, 0);
  E.w = 1. - float(is_transparent(E));
  vec4 F = P(coord,  1, 0);
  F.w = 1. - float(is_transparent(F));
  vec4 G = P(coord, -1, 1);
  G.w = 1. - float(is_transparent(G));
  vec4 H = P(coord,  0, 1);
  H.w = 1. - float(is_transparent(H));
  vec4 I = P(coord,  1, 1);
  I.w = 1. - float(is_transparent(I));

  // blendResult Mapping: x|y|
  //                      w|z|
  ivec4 blendResult = ivec4(BLEND_NONE,BLEND_NONE,BLEND_NONE,BLEND_NONE);

  // Preprocess corners
  // Pixel Tap Mapping: -|-|-|-|-
  //                    -|-|B|C|-
  //                    -|D|E|F|x
  //                    -|G|H|I|x
  //                    -|-|x|x|-
  if (!((eq(E,F) && eq(H,I)) || (eq(E,H) && eq(F,I))))
  {
    float dist_H_F = DistYCbCr(G, E) + DistYCbCr(E, C) + DistYCbCr(P(coord, 0,2), I) + DistYCbCr(I, P(coord, 2,0)) + (4.0 * DistYCbCr(H, F));
    float dist_E_I = DistYCbCr(D, H) + DistYCbCr(H, P(coord, 1,2)) + DistYCbCr(B, F) + DistYCbCr(F, P(coord, 2,1)) + (4.0 * DistYCbCr(E, I));
    bool dominantGradient = (DOMINANT_DIRECTION_THRESHOLD * dist_H_F) < dist_E_I;
    blendResult.z = ((dist_H_F < dist_E_I) && neq(E,F) && neq(E,H)) ? ((dominantGradient) ? BLEND_DOMINANT : BLEND_NORMAL) : BLEND_NONE;
  }


  // Pixel Tap Mapping: -|-|-|-|-
  //                    -|A|B|-|-
  //                    x|D|E|F|-
  //                    x|G|H|I|-
  //                    -|x|x|-|-
  if (!((eq(D,E) && eq(G,H)) || (eq(D,G) && eq(E,H))))
  {
    float dist_G_E = DistYCbCr(P(coord, -2,1)  , D) + DistYCbCr(D, B) + DistYCbCr(P(coord, -1,2), H) + DistYCbCr(H, F) + (4.0 * DistYCbCr(G, E));
    float dist_D_H = DistYCbCr(P(coord, -2,0)  , G) + DistYCbCr(G, P(coord, 0,2)) + DistYCbCr(A, E) + DistYCbCr(E, I) + (4.0 * DistYCbCr(D, H));
    bool dominantGradient = (DOMINANT_DIRECTION_THRESHOLD * dist_D_H) < dist_G_E;
    blendResult.w = ((dist_G_E > dist_D_H) && neq(E,D) && neq(E,H)) ? ((dominantGradient) ? BLEND_DOMINANT : BLEND_NORMAL) : BLEND_NONE;
  }

  // Pixel Tap Mapping: -|-|x|x|-
  //                    -|A|B|C|x
  //                    -|D|E|F|x
  //                    -|-|H|I|-
  //                    -|-|-|-|-
  if (!((eq(B,C) && eq(E,F)) || (eq(B,E) && eq(C,F))))
  {
    float dist_E_C = DistYCbCr(D, B) + DistYCbCr(B, P(coord, 1,-2)) + DistYCbCr(H, F) + DistYCbCr(F, P(coord, 2,-1)) + (4.0 * DistYCbCr(E, C));
    float dist_B_F = DistYCbCr(A, E) + DistYCbCr(E, I) + DistYCbCr(P(coord, 0,-2), C) + DistYCbCr(C, P(coord, 2,0)) + (4.0 * DistYCbCr(B, F));
    bool dominantGradient = (DOMINANT_DIRECTION_THRESHOLD * dist_B_F) < dist_E_C;
    blendResult.y = ((dist_E_C > dist_B_F) && neq(E,B) && neq(E,F)) ? ((dominantGradient) ? BLEND_DOMINANT : BLEND_NORMAL) : BLEND_NONE;
  }

  // Pixel Tap Mapping: -|x|x|-|-
  //                    x|A|B|C|-
  //                    x|D|E|F|-
  //                    -|G|H|-|-
  //                    -|-|-|-|-
  if (!((eq(A,B) && eq(D,E)) || (eq(A,D) && eq(B,E))))
  {
    float dist_D_B = DistYCbCr(P(coord, -2,0), A) + DistYCbCr(A, P(coord, 0,-2)) + DistYCbCr(G, E) + DistYCbCr(E, C) + (4.0 * DistYCbCr(D, B));
    float dist_A_E = DistYCbCr(P(coord, -2,-1), D) + DistYCbCr(D, H) + DistYCbCr(P(coord, -1,-2), B) + DistYCbCr(B, F) + (4.0 * DistYCbCr(A, E));
    bool dominantGradient = (DOMINANT_DIRECTION_THRESHOLD * dist_D_B) < dist_A_E;
    blendResult.x = ((dist_D_B < dist_A_E) && neq(E,D) && neq(E,B)) ? ((dominantGradient) ? BLEND_DOMINANT : BLEND_NORMAL) : BLEND_NONE;
  }

  vec4 res = E;

  // Pixel Tap Mapping: -|-|-|-|-
  //                    -|-|B|C|-
  //                    -|D|E|F|x
  //                    -|G|H|I|x
  //                    -|-|x|x|-
  if(blendResult.z != BLEND_NONE)
  {
    float dist_F_G = DistYCbCr(F, G);
    float dist_H_C = DistYCbCr(H, C);
    bool doLineBlend = (blendResult.z == BLEND_DOMINANT ||
                !((blendResult.y != BLEND_NONE && !IsPixEqual(E, G)) || (blendResult.w != BLEND_NONE && !IsPixEqual(E, C)) ||
                  (IsPixEqual(G, H) && IsPixEqual(H, I) && IsPixEqual(I, F) && IsPixEqual(F, C) && !IsPixEqual(E, I))));

    vec2 origin = vec2(0.0, 1.0 / sqrt(2.0));
    vec2 direction = vec2(1.0, -1.0);
    if(doLineBlend)
    {
      bool haveShallowLine = (STEEP_DIRECTION_THRESHOLD * dist_F_G <= dist_H_C) && neq(E,G) && neq(D,G);
      bool haveSteepLine = (STEEP_DIRECTION_THRESHOLD * dist_H_C <= dist_F_G) && neq(E,C) && neq(B,C);
      origin = haveShallowLine? vec2(0.0, 0.25) : vec2(0.0, 0.5);
      direction.x += haveShallowLine? 1.0: 0.0;
      direction.y -= haveSteepLine? 1.0: 0.0;
    }

    vec4 blendPix = mix(H,F, step(DistYCbCr(E, F), DistYCbCr(E, H)));
    res = mix(res, blendPix, get_left_ratio(pos, origin, direction, scale));
  }

  // Pixel Tap Mapping: -|-|-|-|-
  //                    -|A|B|-|-
  //                    x|D|E|F|-
  //                    x|G|H|I|-
  //                    -|x|x|-|-
  if(blendResult.w != BLEND_NONE)
  {
    float dist_H_A = DistYCbCr(H, A);
    float dist_D_I = DistYCbCr(D, I);
    bool doLineBlend = (blendResult.w == BLEND_DOMINANT ||
                !((blendResult.z != BLEND_NONE && !IsPixEqual(E, A)) || (blendResult.x != BLEND_NONE && !IsPixEqual(E, I)) ||
                  (IsPixEqual(A, D) && IsPixEqual(D, G) && IsPixEqual(G, H) && IsPixEqual(H, I) && !IsPixEqual(E, G))));

    vec2 origin = vec2(-1.0 / sqrt(2.0), 0.0);
    vec2 direction = vec2(1.0, 1.0);
    if(doLineBlend)
    {
      bool haveShallowLine = (STEEP_DIRECTION_THRESHOLD * dist_H_A <= dist_D_I) && neq(E,A) && neq(B,A);
      bool haveSteepLine  = (STEEP_DIRECTION_THRESHOLD * dist_D_I <= dist_H_A) && neq(E,I) && neq(F,I);
      origin = haveShallowLine? vec2(-0.25, 0.0) : vec2(-0.5, 0.0);
      direction.y += haveShallowLine? 1.0: 0.0;
      direction.x += haveSteepLine? 1.0: 0.0;
    }
    origin = origin;
    direction = direction;

    vec4 blendPix = mix(H,D, step(DistYCbCr(E, D), DistYCbCr(E, H)));
    res = mix(res, blendPix, get_left_ratio(pos, origin, direction, scale));
  }

  // Pixel Tap Mapping: -|-|x|x|-
  //                    -|A|B|C|x
  //                    -|D|E|F|x
  //                    -|-|H|I|-
  //                    -|-|-|-|-
  if(blendResult.y != BLEND_NONE)
  {
    float dist_B_I = DistYCbCr(B, I);
    float dist_F_A = DistYCbCr(F, A);
    bool doLineBlend = (blendResult.y == BLEND_DOMINANT ||
                !((blendResult.x != BLEND_NONE && !IsPixEqual(E, I)) || (blendResult.z != BLEND_NONE && !IsPixEqual(E, A)) ||
                  (IsPixEqual(I, F) && IsPixEqual(F, C) && IsPixEqual(C, B) && IsPixEqual(B, A) && !IsPixEqual(E, C))));

    vec2 origin = vec2(1.0 / sqrt(2.0), 0.0);
    vec2 direction = vec2(-1.0, -1.0);

    if(doLineBlend)
    {
      bool haveShallowLine = (STEEP_DIRECTION_THRESHOLD * dist_B_I <= dist_F_A) && neq(E,I) && neq(H,I);
      bool haveSteepLine  = (STEEP_DIRECTION_THRESHOLD * dist_F_A <= dist_B_I) && neq(E,A) && neq(D,A);
      origin = haveShallowLine? vec2(0.25, 0.0) : vec2(0.5, 0.0);
      direction.y -= haveShallowLine? 1.0: 0.0;
      direction.x -= haveSteepLine? 1.0: 0.0;
    }

    vec4 blendPix = mix(F,B, step(DistYCbCr(E, B), DistYCbCr(E, F)));
    res = mix(res, blendPix, get_left_ratio(pos, origin, direction, scale));
  }

  // Pixel Tap Mapping: -|x|x|-|-
  //                    x|A|B|C|-
  //                    x|D|E|F|-
  //                    -|G|H|-|-
  //                    -|-|-|-|-
  if(blendResult.x != BLEND_NONE)
  {
    float dist_D_C = DistYCbCr(D, C);
    float dist_B_G = DistYCbCr(B, G);
    bool doLineBlend = (blendResult.x == BLEND_DOMINANT ||
                !((blendResult.w != BLEND_NONE && !IsPixEqual(E, C)) || (blendResult.y != BLEND_NONE && !IsPixEqual(E, G)) ||
                  (IsPixEqual(C, B) && IsPixEqual(B, A) && IsPixEqual(A, D) && IsPixEqual(D, G) && !IsPixEqual(E, A))));

    vec2 origin = vec2(0.0, -1.0 / sqrt(2.0));
    vec2 direction = vec2(-1.0, 1.0);
    if(doLineBlend)
    {
      bool haveShallowLine = (STEEP_DIRECTION_THRESHOLD * dist_D_C <= dist_B_G) && neq(E,C) && neq(F,C);
      bool haveSteepLine  = (STEEP_DIRECTION_THRESHOLD * dist_B_G <= dist_D_C) && neq(E,G) && neq(H,G);
      origin = haveShallowLine? vec2(0.0, -0.25) : vec2(0.0, -0.5);
      direction.x -= haveShallowLine? 1.0: 0.0;
      direction.y += haveSteepLine? 1.0: 0.0;
    }

    vec4 blendPix = mix(D,B, step(DistYCbCr(E, B), DistYCbCr(E, D)));
    res = mix(res, blendPix, get_left_ratio(pos, origin, direction, scale));
  }
     
    opacity = res.w;
    res.xyz = res.xyz * (1./opacity);
    return vec4(res);
}
)
#endif

#ifdef FILTER_3POINT
STRINGIZE(
// Three of the four texels whose middles are around the place: those of the
// half of the square between them it is in, cut from the top right to the
// bottom left. As draw.ps.asm has it for Direct3D 9.
vec4 get_texel_3point(out float opacity)
{
  // the first of the four, in its middle, and how far it is from there
  vec2 uv_frac = fract(frag_texture_coord - vec2(0.5));
  vec2 first = frag_texture_coord - uv_frac;
  vec2 last = first + vec2(1.0);
  bool lower = uv_frac.x + uv_frac.y > 1.0;

  vec4 texel_00 = sample_texel(lower ? last : first);
  vec4 texel_10 = sample_texel(vec2(last.x, first.y));
  vec4 texel_01 = sample_texel(vec2(first.x, last.y));

  // how much of the two at the ends of the cut
  vec2 part = lower ? vec2(1.0) - uv_frac.yx : uv_frac;

   float opacity_00 = 1. - float(is_transparent(texel_00));
   float opacity_10 = 1. - float(is_transparent(texel_10));
   float opacity_01 = 1. - float(is_transparent(texel_01));

   vec4 texel = texel_00
     + part.x * (texel_10 - texel_00)
     + part.y * (texel_01 - texel_00);

   opacity = opacity_00
     + part.x * (opacity_10 - opacity_00)
     + part.y * (opacity_01 - opacity_00);

   // adjust colour to account for black transparent samples (assume rgb would be average of other pixels)
   texel.rgb = texel.rgb * (1./opacity);

   return texel;
}
)
#endif

#ifdef FILTER_BILINEAR
STRINGIZE(
// Bilinear filtering
vec4 get_texel_bilinear(out float opacity)
{
  float x = frag_texture_coord.x;
  float y = frag_texture_coord.y;

  // interpolate from centre of texel
  vec2 uv_frac = fract(vec2(x, y)) - vec2(0.5, 0.5);
  vec2 uv_offs = sign(uv_frac);
  uv_frac = abs(uv_frac);

  // sample 4 nearest texels
  vec4 texel_00 = sample_texel(vec2(x, y));
  vec4 texel_10 = sample_texel(vec2(x + uv_offs.x, y));
  vec4 texel_01 = sample_texel(vec2(x, y + uv_offs.y));
  vec4 texel_11 = sample_texel(vec2(x + uv_offs.x, y + uv_offs.y));
  
  // test for fully transparent texel
  float opacity00 = 1. - float(is_transparent(texel_00));
  float opacity10 = 1. - float(is_transparent(texel_10));
  float opacity01 = 1. - float(is_transparent(texel_01));
  float opacity11 = 1. - float(is_transparent(texel_11));
  
  // average opacity of texels
  opacity = opacity00 * (1. - uv_frac.x) * (1. - uv_frac.y)
     + opacity10 * uv_frac.x * (1. - uv_frac.y)
     + opacity01 * (1. - uv_frac.x) * uv_frac.y
     + opacity11 * uv_frac.x * uv_frac.y; 
	 
   // average samples
   vec4 texel = texel_00 * (1. - uv_frac.x) * (1. - uv_frac.y)
     + texel_10 * uv_frac.x * (1. - uv_frac.y)
     + texel_01 * (1. - uv_frac.x) * uv_frac.y
     + texel_11 * uv_frac.x * uv_frac.y;
	
   // adjust colour to account for black transparent samples (assume rgb would be average of other pixels)
   texel.rgb = texel.rgb * (1./opacity);

   return texel;
}
)
#endif

#ifdef FILTER_JINC2
STRINGIZE(
const float JINC2_WINDOW_SINC = 0.44;
const float JINC2_SINC = 0.82;
const float JINC2_AR_STRENGTH = 0.8;

const   float halfpi            = 1.5707963267948966192313216916398;
const   float pi                = 3.1415926535897932384626433832795;
const   float wa                = 1.382300768;
const   float wb                = 2.576105976;

// Calculates the distance between two points
float d(vec2 pt1, vec2 pt2)
{
  vec2 v = pt2 - pt1;
  return sqrt(dot(v,v));
}

vec4 min4(vec4 a, vec4 b, vec4 c, vec4 d)
{
    return min(a, min(b, min(c, d)));
}

vec4 max4(vec4 a, vec4 b, vec4 c, vec4 d)
{
    return max(a, max(b, max(c, d)));
}

vec4 resampler(vec4 x)
{
   vec4 res;

   // res = (x==vec4(0.0, 0.0, 0.0, 0.0)) ?  vec4(wa*wb)  :  sin(x*wa)*sin(x*wb)/(x*x);
   // Need to use mix(.., equal(..)) since we want zero check to be component wise
   res = mix(sin(x*wa)*sin(x*wb)/(x*x), vec4(wa*wb), equal(x,vec4(0.0, 0.0, 0.0, 0.0)));

   return res;
}

vec4 get_texel_jinc2(out float opacity)
{
    vec4 color;
    vec4 weights[4];

    vec2 dx = vec2(1.0, 0.0);
    vec2 dy = vec2(0.0, 1.0);

    vec2 pc = frag_texture_coord.xy;

    vec2 tc = (floor(pc-vec2(0.5,0.5))+vec2(0.5,0.5));

    weights[0] = resampler(vec4(d(pc, tc    -dx    -dy), d(pc, tc           -dy), d(pc, tc    +dx    -dy), d(pc, tc+2.0*dx    -dy)));
    weights[1] = resampler(vec4(d(pc, tc    -dx       ), d(pc, tc              ), d(pc, tc    +dx       ), d(pc, tc+2.0*dx       )));
    weights[2] = resampler(vec4(d(pc, tc    -dx    +dy), d(pc, tc           +dy), d(pc, tc    +dx    +dy), d(pc, tc+2.0*dx    +dy)));
    weights[3] = resampler(vec4(d(pc, tc    -dx+2.0*dy), d(pc, tc       +2.0*dy), d(pc, tc    +dx+2.0*dy), d(pc, tc+2.0*dx+2.0*dy)));

    dx = dx;
    dy = dy;
    tc = tc;

    vec4 c00 = sample_texel(tc    -dx    -dy);
    c00.w = 1. - float(is_transparent(c00));
    vec4 c10 = sample_texel(tc           -dy);
    c10.w = 1. - float(is_transparent(c10));
    vec4 c20 = sample_texel(tc    +dx    -dy);
    c20.w = 1. - float(is_transparent(c20));
    vec4 c30 = sample_texel(tc+2.0*dx    -dy);
    c30.w = 1. - float(is_transparent(c30));
    vec4 c01 = sample_texel(tc    -dx       );
    c01.w = 1. - float(is_transparent(c01));
    vec4 c11 = sample_texel(tc              );
    c11.w = 1. - float(is_transparent(c11));
    vec4 c21 = sample_texel(tc    +dx       );
    c21.w = 1. - float(is_transparent(c21));
    vec4 c31 = sample_texel(tc+2.0*dx       );
    c31.w = 1. - float(is_transparent(c31));
    vec4 c02 = sample_texel(tc    -dx    +dy);
    c02.w = 1. - float(is_transparent(c02));
    vec4 c12 = sample_texel(tc           +dy);
    c12.w = 1. - float(is_transparent(c12));
    vec4 c22 = sample_texel(tc    +dx    +dy);
    c22.w = 1. - float(is_transparent(c22));
    vec4 c32 = sample_texel(tc+2.0*dx    +dy);
    c32.w = 1. - float(is_transparent(c32));
    vec4 c03 = sample_texel(tc    -dx+2.0*dy);
    c03.w = 1. - float(is_transparent(c03));
    vec4 c13 = sample_texel(tc       +2.0*dy);
    c13.w = 1. - float(is_transparent(c13));
    vec4 c23 = sample_texel(tc    +dx+2.0*dy);
    c23.w = 1. - float(is_transparent(c23));
    vec4 c33 = sample_texel(tc+2.0*dx+2.0*dy);
    c33.w = 1. - float(is_transparent(c33));

    color = sample_texel(frag_texture_coord.xy);

    //  Get min/max samples
    vec4 min_sample = min4(c11, c21, c12, c22);
    vec4 max_sample = max4(c11, c21, c12, c22);

    color = vec4(dot(weights[0], vec4(c00.x, c10.x, c20.x, c30.x)), dot(weights[0], vec4(c00.y, c10.y, c20.y, c30.y)), dot(weights[0], vec4(c00.z, c10.z, c20.z, c30.z)), dot(weights[0], vec4(c00.w, c10.w, c20.w, c30.w)));
    color+= vec4(dot(weights[1], vec4(c01.x, c11.x, c21.x, c31.x)), dot(weights[1], vec4(c01.y, c11.y, c21.y, c31.y)), dot(weights[1], vec4(c01.z, c11.z, c21.z, c31.z)), dot(weights[1], vec4(c01.w, c11.w, c21.w, c31.w)));
    color+= vec4(dot(weights[2], vec4(c02.x, c12.x, c22.x, c32.x)), dot(weights[2], vec4(c02.y, c12.y, c22.y, c32.y)), dot(weights[2], vec4(c02.z, c12.z, c22.z, c32.z)), dot(weights[2], vec4(c02.w, c12.w, c22.w, c32.w)));
    color+= vec4(dot(weights[3], vec4(c03.x, c13.x, c23.x, c33.x)), dot(weights[3], vec4(c03.y, c13.y, c23.y, c33.y)), dot(weights[3], vec4(c03.z, c13.z, c23.z, c33.z)), dot(weights[3], vec4(c03.w, c13.w, c23.w, c33.w)));
    color = color/(dot(weights[0], vec4(1,1,1,1)) + dot(weights[1], vec4(1,1,1,1)) + dot(weights[2], vec4(1,1,1,1)) + dot(weights[3], vec4(1,1,1,1)));

    // Anti-ringing
    vec4 aux = color;
    color = clamp(color, min_sample, max_sample);
    color = mix(aux, color, JINC2_AR_STRENGTH);

    // final sum and weight normalization
    vec4 texel = vec4(color);
    opacity = texel.w;
    texel.rgb = texel.rgb * (1./opacity);
    return texel;
}
)
#endif
#if defined(FILTER_SABR) || defined(FILTER_XBR) || defined(FILTER_BILINEAR) || defined(FILTER_3POINT) || defined(FILTER_JINC2)
STRINGIZE(
// The mask bit for a pixel a filter covers although its own texel is the
// fully transparent one, whose 0 is no answer: that of the visible texels
// beside it, by their bilinear weights. As sample_vram_filtered_mask in
// shaders_vulkan/vram.h.
float filtered_mask() {
   vec2 uv_frac = fract(frag_texture_coord) - vec2(0.5);
   vec2 uv_offs = sign(uv_frac);
   uv_frac = abs(uv_frac);
   vec4 texel_10 = sample_texel(vec2(frag_texture_coord.x + uv_offs.x,
            frag_texture_coord.y));
   vec4 texel_01 = sample_texel(vec2(frag_texture_coord.x,
            frag_texture_coord.y + uv_offs.y));
   vec4 texel_11 = sample_texel(frag_texture_coord + uv_offs);
   vec3 visible = vec3(
         is_transparent(texel_10) ? 0.0 : uv_frac.x * (1.0 - uv_frac.y),
         is_transparent(texel_01) ? 0.0 : (1.0 - uv_frac.x) * uv_frac.y,
         is_transparent(texel_11) ? 0.0 : uv_frac.x * uv_frac.y);
   float masked = dot(visible, vec3(texel_10.a, texel_01.a, texel_11.a));
   return masked > 0.0 && 2.0 * masked >= visible.x + visible.y + visible.z ?
         1.0 : 0.0;
}
)
#endif
STRINGIZE(
int primitive_dither_offset() {
   // Raw textures skip DTD. Avoid coordinate division when DTD is off.
   if (dither_scaling == 0u)
      return 0;
   if (frag_dither == 0u ||
       frag_texture_blend_mode == BLEND_MODE_RAW_TEXTURE)
      return 0;
   uint x = (uint(gl_FragCoord.x) / dither_scaling) & 3u;
   uint y = (uint(gl_FragCoord.y) / dither_scaling) & 3u;
   return dither_pattern[y * 4u + x];
}

void main() {
   frag_texture_coord = smooth_texture_coord;
   if ((frag_native_flags & 4u) != 0u) {
      // Untextured lines pack their start/delta into frag_texture_limits.xy.
      ivec2 first = ivec2(int(frag_texture_limits.x << 16u) >> 16,
            int(frag_texture_limits.x) >> 16);
      ivec2 delta = ivec2(int(frag_texture_limits.y << 16u) >> 16,
            int(frag_texture_limits.y) >> 16);
      ivec2 coord = ivec2(gl_FragCoord.xy);
      int steps = max(abs(delta.x), abs(delta.y));
      bool horizontal = abs(delta.x) > abs(delta.y);
      int major = horizontal ? coord.x - first.x : coord.y - first.y;
      int direction = horizontal ? delta.x : delta.y;
      int k = direction < 0 ? -major : major;
      if (k < 0 || k > steps)
         discard;
      int minor = horizontal ? first.y : first.x;
      if (steps != 0) {
         int d = horizontal ? delta.y : delta.x;
         // DrawLine biases X, and descending Y, by -1024 / 2^32.
         // Legal lines have fewer than 1024 steps, so ceil-step error
         // cannot cancel that bias: X ties down, Y ties down if descending.
         int n = 2 * d * k + steps - ((!horizontal || d < 0) ? 1 : 0);
         int divisor = 2 * steps;
         minor += (n - (n < 0 ? divisor - 1 : 0)) / divisor;
      }
      if ((horizontal ? coord.y : coord.x) != minor)
         discard;
   }
)
#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
   if ((frag_native_flags & 2u) != 0u) {
      uvec2 low = frag_native_uv.xz;
      uvec2 high = frag_native_uv.yw;
      uvec2 origin = low & 0xfffffu;
      uvec2 dx = (low >> 20u) | ((high & 0xffu) << 12u);
      uvec2 dy = high >> 8u;
      uvec2 coord = uvec2(gl_FragCoord.xy);
      frag_texture_coord = vec2(((origin + coord.x * dx +
            coord.y * dy) >> 12u) & 255u);
   }
)
#endif
STRINGIZE(
   if (force_zero != 0u) {
      frag_color = vec4(0.);
      return;
   }

   vec4 color;
   bool modulation_quantized = false;
   bool enhanced_texel = false;
   bool hd_texel = false;
   float opacity=1.;
   
      if (frag_texture_blend_mode == BLEND_MODE_NO_TEXTURE)
      {
         // Untextured primitives write a zero mask bit unless GP0(E6h)
         // bit 0 forces it to one.
         color = vec4(pgxp_shading(), float(force_mask_bit));
      }
      else
      {
         vec4 texel;
         bool native_modulation = false;
         bool hd_on = hd_enabled != 0U;
         vec4 texel0 = sample_texel(vec2(frag_texture_coord.x,
                  frag_texture_coord.y));
				  
		 opacity = float(!is_transparent(texel0));

         // HD replacement: the nearest HD sample replaces the NN texel for
         // the transparency/mask decisions below (primitive.frag's NNColor).
         if (hd_on) {
            vec4 hd_nn;
            if (hd_sample_nearest_sd(frag_texture_coord.xy, hd_nn)) {
               texel0 = hd_nn;
               hd_texel = true;
               opacity = (hd_nn != vec4(0.0)) ? 1.0 : 0.0;
            }
         }
)
#if defined(FILTER_SABR) || defined(FILTER_XBR) || defined(FILTER_BILINEAR) || defined(FILTER_3POINT) || defined(FILTER_JINC2)
STRINGIZE(
         // What is kept from the filter: the texels without bit 15 (64), or
         // with it too (128).
         bool unfiltered = (frag_native_flags & 128u) != 0u ||
            ((frag_native_flags & 64u) != 0u && draw_semi_transparent == 0u);
         if (unfiltered) {
            texel = texel0;
            native_modulation = native_rgb5 != 0u && !hd_on;
         } else {
            hd_texel = false;
)
#endif
#if defined(FILTER_SABR)
STRINGIZE(
		texel = get_texel_sabr(opacity);
)
#elif defined(FILTER_XBR)
STRINGIZE(
         texel = get_texel_xbr(opacity);
)
#elif defined(FILTER_BILINEAR)
STRINGIZE(
         texel = get_texel_bilinear(opacity);
)
#elif defined(FILTER_3POINT)
STRINGIZE(
         texel = get_texel_3point(opacity);
)
#elif defined(FILTER_JINC2)
STRINGIZE(
         texel = get_texel_jinc2(opacity);
)
#else
STRINGIZE(
         texel = texel0; //use nearest if nothing else is chosen
         native_modulation = native_rgb5 != 0u && !hd_on;
)
#endif
#if defined(FILTER_SABR) || defined(FILTER_XBR) || defined(FILTER_BILINEAR) || defined(FILTER_3POINT) || defined(FILTER_JINC2)
STRINGIZE(
         }
)
#endif
STRINGIZE(
         // HD replacement filtering overrides the SD (filtered) color when
         // the trilinear sample lands on real replacement content; the mask
         // bit stays with texel0 (the NN sample), matching primitive.frag.
         if (hd_on) {
            bool hd_valid = true;
            vec4 hd_color = hd_sample_trilinear(frag_texture_coord.xy, hd_valid);
            if (hd_valid) {
               texel.rgb = hd_color.rgb;
               texel.a = texel0.a;
               opacity = hd_color.a;
               hd_texel = true;
            }
         }

         enhanced_texel = hd_texel;
)
#if defined(FILTER_SABR) || defined(FILTER_XBR) || defined(FILTER_BILINEAR) || defined(FILTER_3POINT) || defined(FILTER_JINC2)
STRINGIZE(
         if (!unfiltered) {
            enhanced_texel = true;
            if (!hd_texel && is_transparent(texel0) && opacity >= 0.5)
               texel0.a = filtered_mask();
         }
)
#endif
STRINGIZE(
	 // texel color 0x0000 is always fully transparent (even for opaque
         // draw commands)
      //   if (is_transparent(texel0)) {
		  if(opacity < 0.5) {
	   // Fully transparent texel, discard
	   discard;
         }

         // Bit 15 (stored in the alpha) is used as a flag for
         // semi-transparency, but only if this is a semi-transparent draw
         // command
         uint transparency_flag = uint(floor(texel0.a + 0.5));

         uint is_texel_semi_transparent = transparency_flag & frag_semi_transparent;

         if (is_texel_semi_transparent != draw_semi_transparent) {
            // We're not drawing those texels in this pass, discard
            discard;
         }

         // The mask bit written to VRAM is bit 15 of the texture color,
         // OR'd with GP0(E6h) bit 0. Matches primitive.frag's
         // `NNColor.a + vColor.a` on the Vulkan renderer: a filter's alpha is
         // how opaque it came out.
         float mask_bit = max(texel0.a, float(force_mask_bit));

         if (frag_texture_blend_mode == BLEND_MODE_RAW_TEXTURE) {
            color = vec4(texel.rgb, mask_bit);
            if (native_rgb5 != 0u) {
               if (!enhanced_texel) {
                  vec3 q5 = floor(texel.rgb * 31.0 + vec3(0.5));
                  color.rgb = byte_color_storage != 0u ?
                        q5 * (8.0 / 255.0) : q5 / 31.0;
                  modulation_quantized = true;
               } else if (!hd_texel || byte_color_storage != 0u)
                  color.rgb *= 248.0 / 255.0;
            } else if (byte_color_storage == 0u && !hd_texel)
               color.rgb *= 248.0 / 255.0;
         } else /* BLEND_MODE_TEXTURE_BLEND */ {
            /* Native nearest texels use the same integer colour levels as
             * framebuffer feedback. Keep filtered and HD samples on their
             * existing path so their additional precision is preserved. */
            vec3 shade8 = floor(clamp(pgxp_shading(), vec3(0.),
                                      vec3(1.)) * 255. + vec3(0.001));
            /* So does what was drawn and is read as 16-bit colours where
             * colours are kept finer: a picture drawn over itself a little
             * darker each time only gets to black by what each step cuts
             * off, and a little lighter only stops at white by it. At a
             * shade of 128 it stays as it is. */
            bool fine_feedback = fixed_point_modulation == 0u &&
                  frag_framebuffer_feedback != 0u && frag_depth_shift == 0u &&
                  !hd_texel && shade8 != vec3(128.);
            if (fine_feedback || (fixed_point_modulation != 0u &&
                (frag_framebuffer_feedback != 0u || native_modulation)))
            {
               float mod_dither = float(primitive_dither_offset());
               /* (a filter often comes out just between two levels: over
                * the half, so that it is the upper one everywhere) */
               vec3 texel5 = floor(texel.rgb * 31. +
                     vec3(fine_feedback ? 0.06 : 0.53));
               texel5 = min(texel5, vec3(31.));
               vec3 modulated = floor(texel5 * shade8 / 16.);

               /* ModTexel first truncates the 5-bit texel times the 8-bit
                * shading colour to an intermediate fixed-point value.  Its
                * DitherLUT then adds the 4x4 offset, divides by eight with
                * truncation, and clamps the result to a 5-bit channel. */
               vec3 q5 = clamp(floor((modulated + mod_dither) / 8.),
                                  vec3(0.), vec3(31.));
               vec3 quantized = fine_feedback ||
                     (native_rgb5 != 0u && byte_color_storage != 0u) ?
                     q5 * (8.0 / 255.0) : q5 / 31.0;
               if (native_rgb5 == 0u && byte_color_storage != 0u)
                  quantized = expand_color5(q5);
               color = vec4(quantized, mask_bit);
               modulation_quantized = true;
            }
            else
            {
               // GP0 shade 128 is neutral. Low-color SDR and HDR use q*8,
               // as an untextured color of that level has; 32 bpp keeps the
               // cache's full-range expansion before blending. HD images
               // retain their byte colors.
               vec3 source = texel.rgb;
               bool full_range = native_rgb5 == 0u && byte_color_storage != 0u;
               if (!full_range && (!hd_texel || byte_color_storage != 0u))
                  source *= 248.0 / 255.0;
               color = vec4(pgxp_shading() * (255.0 / 128.0) * source, mask_bit);
            }
         }

         // Clamp ordinary HDR modulation explicitly: an FP16 target does
         // not saturate at its write stage. hdr_hot permits over-white
         // additive sources. SDR saturation follows source dithering below;
         // clamping first would darken saturated pixels at negative taps.
         if (hdr_hot == 0u && native_rgb5 == 0u && byte_color_storage == 0u)
            color.rgb = min(color.rgb, vec3(1.));
      }

   if (force_ceiling > 0.0) {
      frag_color = vec4(vec3(force_ceiling), 1.0);
      return;
   }

   if (modulation_quantized)
      frag_color = color;
   else
   {
      int dither_offset = primitive_dither_offset();
      float dither = float(dither_offset) / 255.;
      vec3 output_rgb = color.rgb + vec3(dither);

      /* RGB5 attachments convert normalized values by rounding. The GPU
       * truncates instead; make that conversion explicit. This also keeps
       * filtered framebuffer feedback moving toward zero without reducing
       * the sampling precision used to produce output_rgb. */
      /* A raw texel is already an exact PS1 RGB5 value. Re-quantizing it
       * here makes the copy depend on the driver's normalized-float
       * conversion and can turn a channel into n - 1. Let the RGB5
       * attachment round it back to the same hardware value instead. */
      if (native_rgb5 != 0u &&
          (!enhanced_texel || byte_color_storage == 0u))
      {
         vec3 q5 = clamp(floor((color.rgb * 255.0 +
               vec3(float(dither_offset)) + vec3(0.001)) / 8.0),
               vec3(0.0), vec3(31.0));
         output_rgb = byte_color_storage != 0u ?
               q5 * (8.0 / 255.0) : q5 / 31.0;
      }
      else if (byte_color_storage != 0u) {
         if (native_rgb5 != 0u)
            output_rgb = clamp(output_rgb, vec3(0.0), vec3(248.0 / 255.0));
         if (frag_texture_blend_mode != BLEND_MODE_RAW_TEXTURE)
            output_rgb = clamp(floor(max(output_rgb, vec3(0.0)) *
                  255.0 + vec3(0.001)), vec3(0.0), vec3(255.0)) / 255.0;
      }

      frag_color = vec4(output_rgb, color.a);
   }
   // Match the byte source presented to fixed and explicit blends. Native
   // RGB5 and HDR keep their existing source rules.
   if (byte_color_storage != 0u && enhanced_texel &&
       frag_texture_blend_mode == BLEND_MODE_RAW_TEXTURE)
      frag_color.rgb = floor(max(frag_color.rgb, vec3(0.0)) *
            255.0 + vec3(0.5)) / 255.0;

   if (color_blend != 0u) {
      vec3 destination = texelFetch(blend_texture,
            ivec2(gl_FragCoord.xy), COPY_SAMPLE).rgb;
      if (!enhanced_texel)
         destination = clamp(floor(destination * (255.0 / 8.0) +
               vec3(0.001)), vec3(0.0), vec3(31.0)) * (8.0 / 255.0);
      vec3 source = frag_color.rgb;
      vec3 result;
      if (color_blend == 1u) result = (destination + source) * 0.5;
      if (color_blend == 2u) result = destination + source;
      if (color_blend == 3u) result = max(destination - source, vec3(0.0));
      if (color_blend == 4u) result = destination + source * 0.25;
      if (!enhanced_texel)
         result = clamp(floor(result * (255.0 / 8.0) + vec3(0.001)),
               vec3(0.0), vec3(31.0)) * (8.0 / 255.0);
      else
         result = floor(max(result, vec3(0.0)) * 255.0 + vec3(0.5)) / 255.0;
      frag_color.rgb = min(result, vec3(248.0 / 255.0));
   }
   if (native_blend != 0u) {
      uvec3 source = uvec3(floor(clamp(frag_color.rgb, vec3(0.0),
            vec3(1.0)) * 31.0 + vec3(0.5)));
      if (native_blend == 1u) {
)
#ifdef HAVE_OPENGLES3
STRINGIZE(
         // Scale before blending to avoid rounding the source twice.
         // 5/992 is a normalized 5/32 RGB5-code bias. Together with the
         // 251/512 destination blend weight, the unclamped RGB5 result is
         // (S+D)/2 - 5/32 - 5*D/512. Its downward bias stays below half a
         // code: odd sums round down, even sums retain their integer value.
         // S=0 clamps to zero; the destination bias still truncates odd D.
         frag_color.rgb = vec3(source) / 62.0 - vec3(5.0 / 992.0);
)
#else
STRINGIZE(
         frag_color.rgb = vec3(source) / 31.0;
)
#endif
STRINGIZE(
         return;
      }
      source >>= 2u;
      frag_color.rgb = vec3(source) / 31.0;
   }
}
);

#undef command_fragment_name_
