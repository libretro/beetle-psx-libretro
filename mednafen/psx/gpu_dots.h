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

#endif
