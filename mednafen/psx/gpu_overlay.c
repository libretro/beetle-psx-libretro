/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/* The drawing of a picture a patch has the core present (gpu.c, "Pictures
 * a patch has the core present"), with the software renderer: the GPU's
 * drawing (gpu_raster.h) compiled once more, writing into an overlay
 * instead of VRAM. A tile of the overlay is taken from VRAM the first
 * time the picture writes in it, unless a fill covers all of it; reads
 * see the overlay where the picture has written and VRAM elsewhere, so a
 * picture can texture from what it drew. VRAM is never written, so there
 * is nothing to put back, and the picture is the overlay's rectangle,
 * taken once into its slot. gpu.c's own drawing is not this code and
 * pays nothing for it. */

#define GPU_OVERLAY 1

#include "psx.h"
#include "gpu.h"
#include "../page_pool.h"
#include "irq.h"
#include "timer.h"
#include "FastFIFO.h"
#include "psx_mem.h"

#include <string.h>
#include <retro_endianness.h>
#include <retro_miscellaneous.h>
#include <features/features_cpu.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#if !defined(__SSE2__) && \
    (defined(GPU_HAVE_NEON) || defined(__ARM_NEON) || defined(__ARM_NEON__))
#include <arm_neon.h>
#ifndef GPU_HAVE_NEON
#define GPU_HAVE_NEON 1
#endif
#endif

#include "../math_ops.h"
#include "../state_helpers.h"
#include "../../rhi/rhi_intf.h"
#include "../../rhi/tt_trace.h"

#include "../pgxp/pgxp_main.h"
#include "../pgxp/pgxp_gpu.h"
#include "../pgxp/pgxp_mem.h"

gpu_overlay_t gpu_ov;

/* Tile (tx, ty) from VRAM into the overlay, at the internal resolution */
static void ov_take(const PS_GPU *g, unsigned tx, unsigned ty)
{
   const unsigned up    = g->upscale_factor;
   const unsigned pitch = g->vram_pitch;
   const size_t   off   = (size_t)ty * GPU_OV_TILE_H * up * pitch
      + (size_t)tx * GPU_OV_TILE_W * up;
   const uint16_t *src  = g->vram + off;
   uint16_t       *dst  = gpu_ov.plane + off;
   unsigned rows        = GPU_OV_TILE_H * up;

   while (rows--)
   {
      memcpy(dst, src, (size_t)GPU_OV_TILE_W * up * sizeof(uint16_t));
      dst += pitch;
      src += pitch;
   }
   gpu_ov.own[ty][tx] = 1;
}

/* The tiles of native row y from x0 to x1 (inclusive), the drawing's */
static INLINE void ov_take_row(const PS_GPU *g, unsigned y, unsigned x0,
      unsigned x1)
{
   const unsigned ty = (y & 511) / GPU_OV_TILE_H;
   unsigned tx;

   for (tx = x0 / GPU_OV_TILE_W; tx <= x1 / GPU_OV_TILE_W; tx++)
      if (!gpu_ov.own[ty][tx])
         ov_take(g, tx, ty);
}

static INLINE uint16_t ov_fetch(const PS_GPU *g, uint32_t x, uint32_t y)
{
   const size_t off = (size_t)y * g->native_row_stride
      + (size_t)x * g->upscale_factor;
   /* (the emulation thread's instance, with the GPU thread drawing, only
    * keeps the time: the overlay is the GPU thread's) */
   if (g->role == GPU_ROLE_FRONT)
      return g->vram[off];
   return gpu_ov.own[(y & 511) / GPU_OV_TILE_H][(x & 1023) / GPU_OV_TILE_W]
      ? gpu_ov.plane[off] : g->vram[off];
}

static INLINE uint16_t *ov_span_row(const PS_GPU *g, int32_t wy, int32_t x,
      int32_t w)
{
   const unsigned up = g->upscale_factor;
   if (w > 0)
      ov_take_row(g, (unsigned)wy / up, (unsigned)x / up,
            (unsigned)(x + w - 1) / up);
   return gpu_ov.plane + (uint32_t)wy * g->vram_pitch;
}

static INLINE uint16_t *ov_native_row(const PS_GPU *g, int32_t y, int32_t x,
      int32_t w)
{
   if (w > 0)
      ov_take_row(g, (unsigned)y & 511, (unsigned)x,
            (unsigned)(x + w - 1));
   return &gpu_ov.plane[(uint32_t)(y & 511) << 10];
}

static uint16_t *ov_fill_row(PS_GPU *g, unsigned y, unsigned x,
      unsigned w, unsigned y0, unsigned h);

#define texel_fetch(gpu, x, y) ov_fetch((gpu), (x), (y))
#define GPU_SPAN_ROW(gpu, wy, x, w) ov_span_row((gpu), (wy), (x), (w))
#define GPU_NATIVE_ROW(gpu, y, x, w) ov_native_row((gpu), (y), (x), (w))
#define GPU_FILL_ROW(gpu, y, x, w, y0, h) \
   ov_fill_row((gpu), (y), (x), (w), (y0), (h))

#include "gpu_raster.h"

/* A fill's row: a tile it covers whole is the drawing's without taking
 * it from VRAM */
static uint16_t *ov_fill_row(PS_GPU *g, unsigned y, unsigned x,
      unsigned w, unsigned y0, unsigned h)
{
   const unsigned ty   = y / GPU_OV_TILE_H;
   const unsigned top  = ty * GPU_OV_TILE_H;
   bool     tall       = ((top - y0) & 511) + GPU_OV_TILE_H <= h;
   unsigned i;

   /* (and the fill writes all the tile's rows) */
   for (i = 0; tall && i < GPU_OV_TILE_H; i++)
      if (LineSkipTest(g, top + i))
         tall = false;

   /* every tile the row's span from x to x + w - 1 touches, wrapping at
    * VRAM's width */
   for (i = x / GPU_OV_TILE_W * GPU_OV_TILE_W; i < x + w;
         i += GPU_OV_TILE_W)
   {
      const unsigned tx = (i & 1023) / GPU_OV_TILE_W;
      if (gpu_ov.own[ty][tx])
         continue;
      /* a tile the fill covers whole needs nothing of VRAM's */
      if (tall && i >= x && i + GPU_OV_TILE_W <= x + w)
         gpu_ov.own[ty][tx] = 1;
      else
         ov_take(g, tx, ty);
   }
   return gpu_ov.plane + y * g->native_row_stride;
}

/* A native texel, all its scaled pixels, into the overlay */
static void texel_put(PS_GPU *g, uint32_t x, uint32_t y, uint16_t v)
{
   const unsigned scale = g->upscale_factor;
   uint16_t *row;
   unsigned dy, dx;

   if (!gpu_ov.own[(y & 511) / GPU_OV_TILE_H][(x & 1023) / GPU_OV_TILE_W])
      ov_take(g, (x & 1023) / GPU_OV_TILE_W, (y & 511) / GPU_OV_TILE_H);
   row = gpu_ov.plane + y * g->native_row_stride + x * scale;
   if (scale == 1)
   {
      *row = v;
      return;
   }
   for (dy = 0; dy < scale; dy++)
   {
      uint16_t *dest = row + dy * g->vram_pitch;
      for (dx = 0; dx < scale; dx++)
         dest[dx] = v;
   }
}

void gpu_ov_run_command(PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *cb)
{
   gpu_dispatch_command(g, cc, cont, cb);
}

bool gpu_ov_fbwrite_word(PS_GPU *g, uint32_t word)
{
   return gpu_fbwrite_word(g, word);
}

uint16_t gpu_ov_fetch(PS_GPU *g, uint32_t x, uint32_t y)
{
   return ov_fetch(g, x & 1023, y & 511);
}

void gpu_ov_capture(PS_GPU *g, uint16_t *dst, unsigned dpitch, unsigned x,
      unsigned y, unsigned w, unsigned h)
{
   const unsigned up    = g->upscale_factor;
   const unsigned pitch = g->vram_pitch;
   unsigned yy;

   for (yy = y; yy < y + h; yy++)
   {
      const unsigned ty = yy / GPU_OV_TILE_H;
      unsigned xx = x;
      while (xx < x + w)
      {
         const unsigned tx  = xx / GPU_OV_TILE_W;
         const unsigned end = MIN(x + w, (tx + 1) * GPU_OV_TILE_W);
         const size_t   off = (size_t)yy * up * pitch + (size_t)xx * up;
         const uint16_t *src = (gpu_ov.own[ty][tx] ? gpu_ov.plane : g->vram)
            + off;
         uint16_t *d = dst + (size_t)(yy - y) * up * dpitch
            + (size_t)(xx - x) * up;
         unsigned i;
         for (i = 0; i < up; i++)
            memcpy(d + (size_t)i * dpitch, src + (size_t)i * pitch,
                  (size_t)(end - xx) * up * sizeof(uint16_t));
         xx = end;
      }
   }
}

void gpu_ov_dither(unsigned factor)
{
   unsigned x;
   for (x = 0; x < sizeof(gpu_dither_columns); x++)
      gpu_dither_columns[x] = (x / factor) & 3;
}
