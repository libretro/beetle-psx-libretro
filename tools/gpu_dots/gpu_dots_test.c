/* The dots counted in a line's clocks (mednafen/psx/gpu_dots.h) against
 * the division they stand for: every number of clocks to past the end of
 * the quick way, and the ends of the 32 bits. And gpu_divided() against
 * its own, by the GPU's clock ratios and others: about every multiple of
 * them there is, and numbers of every size. */
#include <stdio.h>
#include "../../mednafen/psx/gpu_dots.h"

static int check(uint32_t clocks)
{
   unsigned w;
   for (w = 0; w < GPU_DOT_WIDTHS; w++)
      if (gpu_dots(clocks, w) != clocks / gpu_dot_ratios[w])
      {
         printf("[gpu_dots] %lu clocks, width %u: %lu dots, not %lu: FAIL\n",
               (unsigned long)clocks, w, (unsigned long)gpu_dots(clocks, w),
               (unsigned long)(clocks / gpu_dot_ratios[w]));
         return 0;
      }
   return 1;
}

static int check_divided(uint32_t by, uint32_t step)
{
   static gpu_divide_t d;
   uint32_t q = 0, k, seed = by;
   for (;;)
   {
      for (k = 0; k < 3; k++)
      {
         const uint32_t x = q * by + k - 1;
         if (gpu_divided(&d, x, by) != x / by)
         {
            printf("[gpu_dots] %lu / %lu is %lu: FAIL\n", (unsigned long)x,
                  (unsigned long)by, (unsigned long)gpu_divided(&d, x, by));
            return 0;
         }
      }
      if (q > 0xFFFFFFFFu / by - step)
         break;
      q += step;
   }
   for (k = 0; k < 200000; k++)
   {
      seed = seed * 1664525u + 1013904223u;
      q    = seed >> (k & 31);
      if (gpu_divided(&d, q, by) != q / by)
      {
         printf("[gpu_dots] %lu / %lu: FAIL\n", (unsigned long)q,
               (unsigned long)by);
         return 0;
      }
   }
   return 1;
}

int main(void)
{
   static const uint32_t by[] = { 103896, 102948, 51948, 207792, 1, 2, 3, 7,
      65536, 65535, 0x7FFFFFFFu, 0x80000000u, 0x80000001u, 0xFFFFFFFFu };
   uint32_t i;
   unsigned w;
   for (i = 0; i < 0x20000; i++)
      if (!check(i) || !check(0xFFFFFFFFu - i))
         return 1;
   for (w = 0; w < GPU_DOT_WIDTHS; w++)
      if (gpu_dot_line[w] != 2800 / gpu_dot_ratios[w])
      {
         printf("[gpu_dots] width %u: a line's dots: FAIL\n", w);
         return 1;
      }
   for (w = 0; w < GPU_DOT_WIDTHS; w++)
      if (     gpu_dot_clock[0][w] != 53693182 / gpu_dot_ratios[w]
            || gpu_dot_clock[1][w] != 53203425 / gpu_dot_ratios[w])
      {
         printf("[gpu_dots] width %u: the dot clock: FAIL\n", w);
         return 1;
      }
   for (i = 0; i < sizeof(by) / sizeof(by[0]); i++)
      if (!check_divided(by[i], by[i] < 1000 ? 997 : 1))
         return 1;
   printf("[gpu_dots] OK\n");
   return 0;
}
