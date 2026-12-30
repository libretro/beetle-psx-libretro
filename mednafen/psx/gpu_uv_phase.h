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

/* n / d, rounded towards 0, for an n of 52 bits at most and the sign and a d
 * of 32. A double holds both, and the quotient is off by less than a 2^52nd
 * of itself: less than 1 / d, the least that it can be short of the next
 * whole number. x86-64 divides doubles in a third to a tenth of the time it
 * takes for integers. */
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(__FAST_MATH__) \
      && !defined(_M_FP_FAST)
#define GPU_DIV(type, n, d) ((type)((double)(n) / (double)(d)))
#else
#define GPU_DIV(type, n, d) ((type)((n) / (d)))
#endif

/* Gouraud slope of a CALCIS cross product over the triangle area. Large
 * scaled triangles exceed the 32-bit fixed-point numerator; the common
 * multiply and divide stay narrow when the product fits. */
static INLINE uint32_t gpu_color_delta(int32_t cross, int32_t area)
{
   const int32_t unit = 1 << COORD_FBS;
   if (cross <= INT32_MIN / unit || cross > INT32_MAX / unit)
      return (uint32_t)GPU_DIV(int64_t, (int64_t)cross * unit, area) << COORD_POST_PADDING;
   return (uint32_t)GPU_DIV(int32_t, cross * unit, area) << COORD_POST_PADDING;
}

/* Slope of a CALCIS cross product over the triangle area. Above 1x the
 * native-sized numerator is over an upscaled area. Quantize the slope
 * in native units first, then distribute it over the scaled pixels. */
static INLINE uint32_t gpu_uv_delta(int32_t cis, int32_t denom,
      unsigned scale)
{
   int64_t native_delta;
   if (scale == 1)
      return (uint32_t)GPU_DIV(int32_t, cis * (1 << COORD_FBS), denom) << COORD_POST_PADDING;
   native_delta = GPU_DIV(int64_t,
         (int64_t)cis * ((1 << COORD_FBS) * scale), denom);
   native_delta *= 1 << COORD_POST_PADDING;
   /* Round toward the higher texel at an exact boundary. */
   if (native_delta > 0)
      native_delta += scale - 1;
   return (uint32_t)(native_delta / scale);
}

/* A triangle's edge: what x steps a row, 32.32, rounded away from 0 */
static INLINE int64_t gpu_edge_step(int32_t dx, int32_t dy)
{
   int64_t dx_ex = (int64_t)((uint64_t)(int64_t)dx << 32);

   if (dx_ex < 0)
      dx_ex -= dy - 1;
   if (dx_ex > 0)
      dx_ex += dy - 1;
   return GPU_DIV(int64_t, dx_ex, dy);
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
