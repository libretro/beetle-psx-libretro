#ifndef BEETLE_PSX_GPU_UV_PHASE_H__
#define BEETLE_PSX_GPU_UV_PHASE_H__

/* Software rasteriser U/V fixed point: seed phase and per-pixel slope.
 * Shared with tools/uv_phase, which checks it against native sampling. */

#include <stdint.h>
#include <boolean.h>
#include <retro_inline.h>

#define COORD_FBS 12
#define COORD_MF_INT(n) ((n) << COORD_FBS)
#define COORD_POST_PADDING 12

/* Gouraud slope of a CALCIS cross product over the triangle area. Large
 * scaled triangles exceed the 32-bit fixed-point numerator; the common
 * multiply and divide stay narrow when the product fits. */
static INLINE uint32_t gpu_color_delta(int32_t cross, int32_t area)
{
   const int32_t unit = 1 << COORD_FBS;
   if (cross <= INT32_MIN / unit || cross > INT32_MAX / unit)
      return (uint32_t)((int64_t)cross * unit / area) << COORD_POST_PADDING;
   return (uint32_t)(cross * unit / area) << COORD_POST_PADDING;
}

/* Slope of a CALCIS cross product over the triangle area. Above 1x the
 * native-sized numerator is over an upscaled area. Quantize the slope
 * in native units first, then distribute it over the scaled pixels. */
static INLINE uint32_t gpu_uv_delta(int32_t cis, int32_t denom,
      unsigned scale)
{
   int64_t native_delta;
   if (scale == 1)
      return (uint32_t)(cis * (1 << COORD_FBS) / denom) << COORD_POST_PADDING;
   native_delta = (int64_t)cis * ((1 << COORD_FBS) * scale) / denom;
   native_delta *= 1 << COORD_POST_PADDING;
   /* Round toward the higher texel at an exact boundary. */
   if (native_delta > 0)
      native_delta += scale - 1;
   return (uint32_t)(native_delta / scale);
}

/* Sub-pixels sample at their top-left corner. 2D keeps every sub-pixel of
 * a native pixel on that pixel's texel: half an upscaled texel, plus a
 * near-texel advance for flipped axes. 3D keeps the native half-texel
 * rounding at every scale, so magnified texels stay in native phase. */
static INLINE uint32_t gpu_uv_seed(int32_t uv, unsigned scale,
      bool sprite_phase, bool flipped)
{
   uint32_t seed;
   if (scale == 1 || !sprite_phase)
      return (uint32_t)(COORD_MF_INT(uv) + (1 << (COORD_FBS - 1)))
            << COORD_POST_PADDING;
   seed = (uint32_t)(COORD_MF_INT(uv) + ((1 << (COORD_FBS - 1)) / scale));
   if (flipped)
      seed += (uint32_t)(COORD_MF_INT(1) - ((1 << COORD_FBS) / scale));
   return seed << COORD_POST_PADDING;
}

/* Perspective-correct counterpart of the seed bias, in texels. */
static INLINE float gpu_uv_pct_bias(unsigned scale, bool sprite_phase)
{
   return sprite_phase ? 0.5f / (float)scale : 0.5f;
}

#endif
