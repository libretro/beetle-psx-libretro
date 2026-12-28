/* The dots counted in a line's clocks (mednafen/psx/gpu_dots.h) against
 * the division they stand for: every number of clocks to past the end of
 * the quick way, and the ends of the 32 bits. */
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

int main(void)
{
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
   printf("[gpu_dots] OK\n");
   return 0;
}
