#ifndef RHI_BLOCKS_H__
#define RHI_BLOCKS_H__

/* Bitsets of the 8x8 blocks of VRAM, one bit a block, rows of 128 blocks
 * in 4 words. Header-only so tools/rhi_coherence can test the shipping
 * code. */

#include <stdint.h>
#include <boolean.h>

#define RHI_BLOCKS_X     128u   /* 1024 / 8 */
#define RHI_BLOCKS_Y     64u    /*  512 / 8 */
#define RHI_BLOCK_SHIFT  3u
#define RHI_BLOCKS_WORDS (RHI_BLOCKS_X * RHI_BLOCKS_Y / 32u)

/* The blocks of a pixel rect, VRAM-wrapped, a word of a row at a time:
 * set them (mark) or report whether any is set. */
static bool rhi_blocks_op(uint32_t *blocks, unsigned x, unsigned y,
      unsigned width, unsigned height, bool mark)
{
   uint32_t m[RHI_BLOCKS_X / 32];
   unsigned bx, nx, by, ny, w0, w1, k, w;

   if (!width || !height)
      return false;
   bx = x >> RHI_BLOCK_SHIFT;
   nx = ((x + width - 1) >> RHI_BLOCK_SHIFT) - bx + 1;
   by = y >> RHI_BLOCK_SHIFT;
   ny = ((y + height - 1) >> RHI_BLOCK_SHIFT) - by + 1;
   if (ny > RHI_BLOCKS_Y)
      ny = RHI_BLOCKS_Y;

   /* Most rects fit one word of a row: one mask, one word a row. */
   if (nx < 32)
   {
      unsigned first = bx & (RHI_BLOCKS_X - 1);
      if ((first & 31) + nx <= 32)
      {
         uint32_t mask = (0xffffffffu >> (32 - nx)) << (first & 31);
         uint32_t *col = blocks + first / 32;
         for (k = 0; k < ny; k++)
         {
            uint32_t *word = col + ((by + k) & (RHI_BLOCKS_Y - 1)) * (RHI_BLOCKS_X / 32);
            if (mark)
               *word |= mask;
            else if (*word & mask)
               return true;
         }
         return false;
      }
   }

   /* Otherwise one row's mask, the columns wrapped, applied to every row. */
   if (nx >= RHI_BLOCKS_X)
   {
      m[0] = m[1] = m[2] = m[3] = 0xffffffffu;
      w0 = 0;
      w1 = 3;
   }
   else
   {
      unsigned first = bx & (RHI_BLOCKS_X - 1);
      unsigned last  = (bx + nx - 1) & (RHI_BLOCKS_X - 1);
      m[0] = m[1] = m[2] = m[3] = 0;
      if (first <= last)
      {
         w0 = first / 32;
         w1 = last / 32;
         for (w = w0; w <= w1; w++)
            m[w] = 0xffffffffu;
         m[w0] &= 0xffffffffu << (first & 31);
         m[w1] &= 0xffffffffu >> (31 - (last & 31));
      }
      else
      {
         /* Wrapped: [first, 127] and [0, last]. */
         for (w = first / 32 + 1; w < RHI_BLOCKS_X / 32; w++)
            m[w] = 0xffffffffu;
         m[first / 32] |= 0xffffffffu << (first & 31);
         for (w = 0; w < last / 32; w++)
            m[w] = 0xffffffffu;
         m[last / 32] |= 0xffffffffu >> (31 - (last & 31));
         w0 = 0;
         w1 = 3;
      }
   }

   for (k = 0; k < ny; k++)
   {
      uint32_t *row = blocks + ((by + k) & (RHI_BLOCKS_Y - 1)) * (RHI_BLOCKS_X / 32);
      for (w = w0; w <= w1; w++)
      {
         if (mark)
            row[w] |= m[w];
         else if (row[w] & m[w])
            return true;
      }
   }
   return false;
}

#endif
