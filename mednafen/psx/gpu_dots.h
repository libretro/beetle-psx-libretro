#ifndef __MDFN_PSX_GPU_DOTS_H
#define __MDFN_PSX_GPU_DOTS_H

#include <stdint.h>
#include <retro_inline.h>

/* The GPU's clocks a dot takes, by the width of the picture: DisplayMode's
 * two bits, or 4 for 368 (gpu_update.h) */
#define GPU_DOT_WIDTHS 5
static const uint32_t gpu_dot_ratios[GPU_DOT_WIDTHS] = { 10, 8, 5, 4, 7 };

/* 2800 clocks of a line, in dots */
static const uint32_t gpu_dot_line[GPU_DOT_WIDTHS] =
   { 280, 350, 560, 700, 400 };

/* The whole dots in clocks, which are a line's at most unless a state says
 * otherwise: there 2^16 / ratio, rounded up, is exact */
static INLINE uint32_t gpu_dots(uint32_t clocks, unsigned width)
{
   static const uint32_t inverse[GPU_DOT_WIDTHS] =
      { 6554, 8192, 13108, 16384, 9363 };
   if (clocks < 4096)
      return (clocks * inverse[width]) >> 16;
   return clocks / gpu_dot_ratios[width];
}

/* The dot clock itself (NTSC's, PAL's), by the same */
static const uint32_t gpu_dot_clock[2][GPU_DOT_WIDTHS] = {
   { 5369318, 6711647, 10738636, 13423295, 7670454 },
   { 5320342, 6650428, 10640685, 13300856, 7600489 }
};

/* x / by for a by that seldom changes: 2^32 / by, rounded down, is kept with
 * it, and is at most one short */
typedef struct gpu_divide
{
   uint32_t by, inverse;
} gpu_divide_t;

static INLINE uint32_t gpu_divided(gpu_divide_t *d, uint32_t x, uint32_t by)
{
   uint32_t q;
   if (d->by != by)
   {
      d->by      = by;
      d->inverse = 0xFFFFFFFFu / by;
   }
   q = (uint32_t)(((uint64_t)x * d->inverse) >> 32);
   return q + (x - q * by >= by);
}

#endif
