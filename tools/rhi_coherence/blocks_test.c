/* rhi/rhi_blocks.h against a block-by-block model: random rects, wrapped
 * and past VRAM's edges, marked and tested. */
#include <stdio.h>
#include <string.h>
#include "rhi/rhi_blocks.h"

static void model_mark(uint32_t *b, unsigned x, unsigned y, unsigned w, unsigned h)
{
   unsigned xb, xe, yb, ye, bx, by;
   if (!w || !h)
      return;
   xb = x / 8; xe = (x + w - 1) / 8; yb = y / 8; ye = (y + h - 1) / 8;
   for (by = yb; by <= ye; by++)
      for (bx = xb; bx <= xe; bx++)
      {
         unsigned i = RHI_BLOCKS_X * (by & (RHI_BLOCKS_Y - 1)) + (bx & (RHI_BLOCKS_X - 1));
         b[i / 32] |= 1u << (i & 31);
      }
}

static bool model_any(const uint32_t *b, unsigned x, unsigned y, unsigned w, unsigned h)
{
   unsigned xb, xe, yb, ye, bx, by;
   if (!w || !h)
      return false;
   xb = x / 8; xe = (x + w - 1) / 8; yb = y / 8; ye = (y + h - 1) / 8;
   for (by = yb; by <= ye; by++)
      for (bx = xb; bx <= xe; bx++)
      {
         unsigned i = RHI_BLOCKS_X * (by & (RHI_BLOCKS_Y - 1)) + (bx & (RHI_BLOCKS_X - 1));
         if (b[i / 32] & (1u << (i & 31)))
            return true;
      }
   return false;
}

static unsigned rng_state = 7;
static unsigned rng(unsigned n)
{
   rng_state = rng_state * 1103515245u + 12345u;
   return (rng_state >> 8) % n;
}

int main(void)
{
   static uint32_t got[RHI_BLOCKS_WORDS], want[RHI_BLOCKS_WORDS];
   long i;
   for (i = 0; i < 1000000; i++)
   {
      unsigned x = rng(2100), y = rng(1100);
      unsigned w = rng((i & 3) ? 40 : 1500), h = rng((i & 4) ? 30 : 700);
      if (i % 4000 == 0)
      {
         memset(got, 0, sizeof(got));
         memset(want, 0, sizeof(want));
      }
      if (rng(2))
      {
         model_mark(want, x, y, w, h);
         rhi_blocks_op(got, x, y, w, h, true);
         if (memcmp(got, want, sizeof(got)))
         {
            printf("blocks_test: mark (%u,%u %ux%u) differs from the model\n", x, y, w, h);
            return 1;
         }
      }
      else if (rhi_blocks_op(got, x, y, w, h, false) != model_any(want, x, y, w, h))
      {
         printf("blocks_test: test (%u,%u %ux%u) differs from the model\n", x, y, w, h);
         return 1;
      }
   }
   printf("blocks_test: 1000000 marks and tests match the model\n");
   return 0;
}
