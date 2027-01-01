/* The GPU's drawing: the rasterizer, the GP0 commands and their table, and
 * the access to VRAM they share, compiled once (gpu.c). While a Patch
 * Manager picture is drawn (ov_view) VRAM writes go to the picture overlay
 * and reads see it where it was written ("The picture overlay" below,
 * gpu_common.h's texel_fetch). */

#include "psx.h"
#include "gpu.h"
#include "gpu_dots.h"
#include "../page_pool.h"
#include "irq.h"
#include "timer.h"
#include "FastFIFO.h"
#include "psx_mem.h"

#include <retro_endianness.h>
#include <compat/intrinsics.h>
#include <retro_miscellaneous.h>
#include <features/features_cpu.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

/* SSSE3 has a byte shuffle, which looks up sixteen colours at once. A build
 * for less has it in functions of their own, chosen at run time. */
#if defined(__SSSE3__)
#include <tmmintrin.h>
#define GPU_TABLE_WALK
#define GPU_TABLE_TARGET
#elif defined(__SSE2__) && defined(__has_attribute) && defined(__has_include)
#if __has_attribute(target) && __has_include(<tmmintrin.h>)
#include <tmmintrin.h>
#define GPU_TABLE_WALK
#define GPU_TABLE_RUNTIME
#define GPU_TABLE_TARGET __attribute__((target("ssse3")))
#endif
#endif

/* AVX2 has sixteen pixels in a register. It is in functions of its own too:
 * MSVC has the intrinsics in any build. GCC for 64 bit Windows may put such a
 * register on the stack as if that were aligned to 32 bytes, which it is not:
 * there the assembler has to make those moves unaligned ones (Makefile). */
#if defined(__SSE2__) && defined(_MSC_VER) && !defined(__clang__)
#include <immintrin.h>
#define GPU_WIDE_SPANS
#define GPU_WIDE_TARGET
#elif defined(_WIN64) && !defined(__clang__) && !defined(HAVE_UNALIGNED_VECTOR_MOVES)
#elif defined(__SSE2__) && defined(__has_attribute) && defined(__has_include)
#if __has_attribute(target) && __has_include(<immintrin.h>)
#include <immintrin.h>
#define GPU_WIDE_SPANS
#define GPU_WIDE_TARGET __attribute__((target("avx2")))
#endif
#endif

/* NEON counterpart to the SSE2 GPU fast paths.  __ARM_NEON is defined
 * by both AArch64 (-march=armv8-a, NEON is mandatory) and 32-bit ARM
 * built with -mfpu=neon; __ARM_NEON__ is the older spelling some
 * toolchains use.  arm_neon.h provides the same vdupq/vst1q/vld1q
 * intrinsics on both, so a single GPU_HAVE_NEON guard covers 32- and
 * 64-bit.  Only used when __SSE2__ is absent (no target has both). */
#if !defined(__SSE2__) && \
    (defined(GPU_HAVE_NEON) || defined(__ARM_NEON) || defined(__ARM_NEON__))
#include <arm_neon.h>
#ifndef GPU_HAVE_NEON
#define GPU_HAVE_NEON 1
#endif
#ifndef MSB_FIRST
#define GPU_TABLE_WALK
#define GPU_TABLE_TARGET
#endif
#endif

#include "../math_ops.h"
#include "../state_helpers.h"
#include "../../rhi/rhi_intf.h"
#include "../../rhi/tt_trace.h"
#ifdef PSX_MEASURE_MODULATE
#include "../../include/debug.h"   /* log_cb */
#endif

#include "../pgxp/pgxp_main.h"
#include "../pgxp/pgxp_gpu.h"
#include "../pgxp/pgxp_mem.h"

extern PS_GPU GPU;

/* The drawing routines of each drawing mode (DrawTriangle_*, DrawSprite_*)
 * are compiled in four files besides gpu.c, so that a build compiles them
 * at once: gpu_draw_<n>.c defines GPU_DRAW_PART and its GPU_DRAW_SLICE_<n>
 * as its argument and gets the routines of that slice; gpu.c gets their
 * declarations and everything else. The commands reach the routines
 * through pointers, so where they are compiled changes nothing. */
/* (the routines and what they share are the core's own: never taken from
 * another module, so the compiler need not allow for it) */
#if defined(__GNUC__) && !defined(_WIN32) && !defined(__CYGWIN__)
#define GPU_DRAW_LOCAL __attribute__((visibility("hidden")))
#else
#define GPU_DRAW_LOCAL
#endif
#ifdef GPU_DRAW_PART
#ifndef GPU_DRAW_SLICE_0
#define GPU_DRAW_SLICE_0(x)
#endif
#ifndef GPU_DRAW_SLICE_1
#define GPU_DRAW_SLICE_1(x)
#endif
#ifndef GPU_DRAW_SLICE_2
#define GPU_DRAW_SLICE_2(x)
#endif
#ifndef GPU_DRAW_SLICE_3
#define GPU_DRAW_SLICE_3(x)
#endif
#else
#define GPU_DRAW_SLICE_0(x) x
#define GPU_DRAW_SLICE_1(x) x
#define GPU_DRAW_SLICE_2(x) x
#define GPU_DRAW_SLICE_3(x) x
#endif

/* One GP0 opcode: the routines it can reach (gpu_common.h, "The command
 * table", for the index), the words it takes, and how its routine is picked */
struct CTEntry
{
   void (*const *fn)(PS_GPU* g, const uint32_t *cb);
   uint8_t len;
   uint8_t fifo_fb_len;
   bool ss_cmd;
   uint8_t abr_mask;
   uint8_t tm_mask;
   uint8_t me_mask;
   uint8_t tm_count;
};
typedef struct CTEntry CTEntry;

/* Forward decl: gpu_common.h's PlotNativePixel template calls
 * texel_put. The actual definition is below at file scope (static)
 * because it's used only inside this translation unit. */
static void texel_put(PS_GPU *g, uint32_t x, uint32_t y, uint16_t v);

/* A polygon's PGXP vertex.  The emulation thread resolves it and, with
 * the GPU thread running, keeps a copy in the command's ring record,
 * which is what the GPU thread reads (gpu_thread.c). */
static INLINE void gpu_pgxp_vertex(PS_GPU *g, uint32_t idx,
      const uint32_t *cb, OGLVertex *vert)
{
   uint32_t *side;
   if (g->role == GPU_ROLE_BACK)
   {
      side = g->pgxp_side + 4 * g->pgxp_side_n++;
      memcpy(&vert->x, &side[0], sizeof(float));
      memcpy(&vert->y, &side[1], sizeof(float));
      memcpy(&vert->w, &side[2], sizeof(float));
      vert->z       = 0.0f;
      vert->valid_w = (uint8_t)side[3];
      return;
   }
   PGXP_GetVertex(idx, cb, vert, 0, 0);
   if (g->role == GPU_ROLE_FRONT)
   {
      side = g->pgxp_side + 4 * g->pgxp_side_n++;
      memcpy(&side[0], &vert->x, sizeof(float));
      memcpy(&side[1], &vert->y, sizeof(float));
      memcpy(&side[2], &vert->w, sizeof(float));
      side[3] = vert->valid_w;
   }
}

/* The picture overlay's access, out of the drawing's way (below) */
static uint16_t ov_fetch(const PS_GPU *g, uint32_t x, uint32_t y);
static void ov_fetch_line(const PS_GPU *g, uint32_t x, uint32_t y,
      uint16_t *data);
static uint16_t *ov_span_row(const PS_GPU *g, int32_t wy, int32_t x,
      int32_t w);
static uint16_t *ov_native_row(const PS_GPU *g, int32_t y, int32_t x,
      int32_t w);
static uint16_t *ov_fill_row(PS_GPU *g, unsigned y, unsigned x,
      unsigned w, unsigned y0, unsigned h);
static void ov_texel_put(PS_GPU *g, uint32_t x, uint32_t y, uint16_t v);

#include "rhi/rhi_resolution.h"
#include "gpu_common.h"

/* Column phases shared by the raster lanes, rebuilt after they settle
 * (defined in gpu.c) */
extern GPU_DRAW_LOCAL uint8_t gpu_dither_columns[1024 * PSX_MAX_RESOLUTION_SCALE];
/* dither_table's rows at the dither scale, for sixteen pixels from any place
 * in the pattern, which repeats every four native ones */
extern GPU_DRAW_LOCAL int16_t gpu_dither_wide[4][4 * PSX_MAX_RESOLUTION_SCALE + 16];

/* Whether the processor has what GPU_TABLE_WALK's functions are made of */
#ifdef GPU_TABLE_RUNTIME
extern GPU_DRAW_LOCAL bool gpu_has_table;
#else
#define gpu_has_table true
#endif

/* Whether it has AVX2 */
#ifdef GPU_WIDE_SPANS
extern GPU_DRAW_LOCAL bool gpu_has_wide;
#endif

static const int8_t dither_table[4][4] =
{
   { -4,  0, -3,  1 },
   {  2, -2,  3, -1 },
   { -3,  1, -4,  0 },
   {  3, -1,  2, -2 },
};

#include "gpu_polygon.c"
#include "gpu_sprite.c"

static INLINE void InvalidateTexCache(PS_GPU *gpu)
{
   unsigned i;
   gpu->tc_invalidated = true;
   for (i = 0; i < 256; i++)
   {
      gpu->TexCache[i].Tag     = ~0U;
      gpu->TexCacheTimingTag[i] = ~0U;
   }
   /* The same-cache-line shortcut caches a resolved TexCache pointer across
    * consecutive pixels; drop it whenever the cache is invalidated so it can
    * never serve a stale line. */
   gpu->last_tex_line = ~0U;
   gpu->last_tex_c    = NULL;
   gpu->last_timing_line = ~0U;
}

static INLINE void InvalidateCache(PS_GPU *gpu)
{
   gpu->CLUT_Cache_VB = ~0U;
   InvalidateTexCache(gpu);
}

/* Replicate a native VRAM texel across its scaled pixel block. */
static void texel_put(PS_GPU *g, uint32_t x, uint32_t y, uint16_t v)
{
   const unsigned scale = g->upscale_factor;
   uint16_t *row = g->vram + y * g->native_row_stride + x * scale;
   unsigned dy, dx;

   if (MDFN_UNLIKELY(g->ov_view))
   {
      ov_texel_put(g, x, y, v);
      return;
   }
   if (scale == 1)
   {
      *row = v;
      return;
   }
   if (scale == 2)
   {
      const uint32_t two = v * 0x10001u;
      memcpy(row, &two, sizeof(two));
      memcpy(row + g->vram_pitch, &two, sizeof(two));
      return;
   }
   {
      const uint64_t four = v * UINT64_C(0x0001000100010001);
      for (dy = 0; dy < scale; dy++, row += g->vram_pitch)
         for (dx = 0; dx < scale; dx += 4)
            memcpy(row + dx, &four, sizeof(four));
   }
}

/* A transfer's pixels are written so many at a time at most */
#define GPU_MOVE_PIXELS 128

/* n native pixels to VRAM from (x, y) on, no further than the row's end, as
 * transfers write them: with MaskSetOR, and not where eval, MaskEvalAND or
 * 0, finds its bit */
static INLINE void gpu_move_pixels_to(PS_GPU *g, const uint32_t x,
      const uint32_t y, const uint16_t *pix, const uint32_t n,
      const uint16_t eval)
{
   const unsigned scale = g->upscale_factor;
   const uint16_t set   = g->MaskSetOR;
   uint16_t *row        = g->vram + y * g->native_row_stride + x * scale;
   uint32_t  i;

   if (MDFN_UNLIKELY(g->ov_view))
   {
      for (i = 0; i < n; i++)
         if (!(texel_fetch(g, x + i, y) & eval))
            ov_texel_put(g, x + i, y, pix[i] | set);
   }
   else if (scale > 1)
   {
      uint16_t out[GPU_MOVE_PIXELS];
      uint8_t  wrote[GPU_MOVE_PIXELS];
      for (i = 0; i < n; i++)
         out[i] = pix[i] | set;
      if (eval)
         for (i = 0; i < n; i++)
            wrote[i] = !(row[i * scale] & eval);
      else
         memset(wrote, 1, n);
      gpu_native_row_put(g, row, out, wrote, (int)n);
   }
   else if (eval)
   {
      for (i = 0; i < n; i++)
         row[i] = (row[i] & eval) ? row[i] : (uint16_t)(pix[i] | set);
   }
   else
      for (i = 0; i < n; i++)
         row[i] = pix[i] | set;
}

/* The same number of them out of VRAM */
static INLINE void gpu_move_pixels_from(PS_GPU *g, const uint32_t x,
      const uint32_t y, uint16_t *pix, const uint32_t n)
{
   const unsigned scale = g->upscale_factor;
   const uint16_t *row  = g->vram + y * g->native_row_stride + x * scale;
   uint32_t i;

   if (MDFN_UNLIKELY(g->ov_view))
      for (i = 0; i < n; i++)
         pix[i] = texel_fetch(g, x + i, y);
   else if (scale == 1)
      memcpy(pix, row, n * sizeof(*pix));
   else
      for (i = 0; i < n; i++)
         pix[i] = row[i * scale];
}

#ifndef GPU_DRAW_PART
#include "gpu_line.c"

/* HW polygon-subdivision (textured/Phong tessellation) is not present in this
 * tree -- only the texpage-change flush call site (added alongside the feature
 * upstream) landed here, without the buffer it would drain.  Provide a no-op so
 * the call resolves; there is no pending subdivision buffer to flush, so the
 * empty body is the correct behaviour for this build.  Replace with the real
 * drain if/when the subdivision emitter is merged. */
static INLINE void gpu_polygon_subdiv_flush(PS_GPU *gpu)
{
   (void)gpu;
}

static void SetTPage(PS_GPU *gpu, const uint32_t cmdw)
{
   const unsigned NewTexPageX = (cmdw & 0xF) * 64;
   const unsigned NewTexPageY = (cmdw & 0x10) * 16;
   const unsigned NewTexMode  = (cmdw >> 7) & 0x3;

   gpu->abr = (cmdw >> 5) & 0x3;

   if(!NewTexMode != !gpu->TexMode || NewTexPageX != gpu->TexPageX || NewTexPageY != gpu->TexPageY)
   {
      /* Flush any pending subdivision buffer BEFORE mutating
       * TexPageX/Y/TexMode -- the HW subdivision emit callback
       * reads these from gpu state at flush time on the assumption
       * that texpage changes trigger flushes (the same convention
       * FBFill / FBCopy / Clip0 / DrawingOffset etc. follow).
       * SetTPage is called from two paths: the explicit GP0(E1)
       * DrawMode command and the in-band per-polygon texpage
       * update at the top of GP0 polygon-command dispatch.  The
       * latter fires once per textured polygon command, but the
       * NewTexPageX/Y comparison above means we only flush when
       * the texpage actually changes -- consecutive textured polys
       * sharing a page (the common case within a character mesh)
       * stay batched. */
      gpu_polygon_subdiv_flush(gpu);
      InvalidateTexCache(gpu);
   }

   /* Bit 11 reaches GPUSTAT bit 15 through "allow texture disable"
    * (GP1 09h): with it off, any texpage write (E1h or a textured
    * polygon's) clears the bit rather than leaving it as it was */
   {
      bool NewTexDisable = gpu->TexDisableAllowChange && ((cmdw >> 11) & 1);

      if (NewTexDisable != gpu->TexDisable)
         InvalidateTexCache(gpu);

      gpu->TexDisable = NewTexDisable;
   }

   gpu->TexPageX = NewTexPageX;
   gpu->TexPageY = NewTexPageY;
   gpu->TexMode  = NewTexMode;

   RecalcTexWindowStuff(gpu);
}

/*
 * G_Command_DrawPolygon - the polygon dispatch wrapper. Sits one
 * layer above Command_DrawPolygon in the call chain so the
 * command table can hold one pointer per (numvertices,
 * shaded, textured, BlendMode, TexMult, TexMode_TA, MaskEval_TA)
 * combination without also multiplying out by the PGXP-on/off
 * dimension.
 *
 * PGXP (Parallel/Geometry eXtended Precision) is the
 * subpixel-precision projection patch; whether it's enabled is
 * a runtime user setting (PGXP_enabled() reads a global config
 * flag) and toggling it must not require rebuilding the table.
 * The runtime check is cheap enough vs. the rasteriser cost that
 * we accept it; both branches are themselves fully-specialised
 * Command_DrawPolygon instantiations so the inner loop stays
 * branch-free on the seven static template parameters.
 *
 * The "ginormous (in memory usage)" comment alludes to what would
 * happen if the table held both PGXP variants in parallel: ~280
 * specialisations * 2 = ~560, instead of 280, plus the binary
 * cost of every Command_DrawPolygon body twice over. The wrapper
 * lets us pay one extra branch per polygon command for half the
 * code size.
 *
 * The macro DEFINE_G_Command_DrawPolygon emits one specialisation
 * per (NV, G, T, BM_VAL, BM_TAG, TM, MO, ME) tuple; each calls the
 * matching Command_DrawPolygon_<...>_PG0 / _PG1 mangled name based
 * on the runtime PGXP_enabled() check.  The gpu_polygon.cpp side
 * defines the underlying Command_DrawPolygon specs that this
 * wrapper dispatches to.
 */
#define DEFINE_G_Command_DrawPolygon(SUFFIX, NV_LIT, G_LIT, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
static void G_Command_DrawPolygon_##SUFFIX(PS_GPU *g, const uint32_t *cb) \
{ \
   if (PGXP_enabled()) \
      Command_DrawPolygon_NV##NV_LIT##_G##G_LIT##_T##T_LIT##_##BM_TAG##_TM##TM_LIT##_MO##MO_LIT##_ME##ME_LIT##_PG1(g, cb); \
   else \
      Command_DrawPolygon_NV##NV_LIT##_G##G_LIT##_T##T_LIT##_##BM_TAG##_TM##TM_LIT##_MO##MO_LIT##_ME##ME_LIT##_PG0(g, cb); \
}

/* GCMD_DRAWPOLY_T0_BMGROUP / GCMD_DRAWPOLY_T1_BMGROUP - emit the
 * 10 (BlendMode * MaskEval) G_ specs for given outer parameters. */

#define GCMD_DRAWPOLY_T0_BMGROUP(RAWNV, RAWG) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMopaque_TM0_MO0_ME0, RAWNV, RAWG, 0, -1, BMopaque, 0, 0, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMopaque_TM0_MO0_ME1, RAWNV, RAWG, 0, -1, BMopaque, 0, 0, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMavg_TM0_MO0_ME0, RAWNV, RAWG, 0,  0, BMavg,    0, 0, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMavg_TM0_MO0_ME1, RAWNV, RAWG, 0,  0, BMavg,    0, 0, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMadd_TM0_MO0_ME0, RAWNV, RAWG, 0,  1, BMadd,    0, 0, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMadd_TM0_MO0_ME1, RAWNV, RAWG, 0,  1, BMadd,    0, 0, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMsub_TM0_MO0_ME0, RAWNV, RAWG, 0,  2, BMsub,    0, 0, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMsub_TM0_MO0_ME1, RAWNV, RAWG, 0,  2, BMsub,    0, 0, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMaddq_TM0_MO0_ME0, RAWNV, RAWG, 0,  3, BMaddq,   0, 0, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMaddq_TM0_MO0_ME1, RAWNV, RAWG, 0,  3, BMaddq,   0, 0, 1)

#define GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, TM, MO) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMopaque_TM##TM##_MO##MO##_ME0, RAWNV, RAWG, 1, -1, BMopaque, TM, MO, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMopaque_TM##TM##_MO##MO##_ME1, RAWNV, RAWG, 1, -1, BMopaque, TM, MO, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMavg_TM##TM##_MO##MO##_ME0, RAWNV, RAWG, 1,  0, BMavg,    TM, MO, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMavg_TM##TM##_MO##MO##_ME1, RAWNV, RAWG, 1,  0, BMavg,    TM, MO, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMadd_TM##TM##_MO##MO##_ME0, RAWNV, RAWG, 1,  1, BMadd,    TM, MO, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMadd_TM##TM##_MO##MO##_ME1, RAWNV, RAWG, 1,  1, BMadd,    TM, MO, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMsub_TM##TM##_MO##MO##_ME0, RAWNV, RAWG, 1,  2, BMsub,    TM, MO, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMsub_TM##TM##_MO##MO##_ME1, RAWNV, RAWG, 1,  2, BMsub,    TM, MO, 1) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMaddq_TM##TM##_MO##MO##_ME0, RAWNV, RAWG, 1,  3, BMaddq,   TM, MO, 0) \
   DEFINE_G_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMaddq_TM##TM##_MO##MO##_ME1, RAWNV, RAWG, 1,  3, BMaddq,   TM, MO, 1)

#define GCMD_DRAWPOLY_BMGROUP_ALL(RAWNV, RAWG) \
   GCMD_DRAWPOLY_T0_BMGROUP(RAWNV, RAWG) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 0) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 1) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 2) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 0) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 1) \
   GCMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 2)

/* Emit all 280 G_Command_DrawPolygon specialisations:
 *   2 NV * 2 G * 70 (BM cross) = 280 */
GCMD_DRAWPOLY_BMGROUP_ALL(3, 0)
GCMD_DRAWPOLY_BMGROUP_ALL(3, 1)
GCMD_DRAWPOLY_BMGROUP_ALL(4, 0)
GCMD_DRAWPOLY_BMGROUP_ALL(4, 1)


static void Command_ClearCache(PS_GPU* g, const uint32_t *cb)
{
   InvalidateCache(g);
   if (GPU_ON_EMU_THREAD(g))
      rhi_intf_invalidate_clut_cache();
}

static void Command_IRQ(PS_GPU* g, const uint32_t *cb)
{
   if (!GPU_ON_EMU_THREAD(g))
      return;
   g->IRQPending = true;
   IRQ_Assert(IRQ_GPU, g->IRQPending);
}

/* Special RAM write mode(16 pixels at a time), */
/* does *not* appear to use mask drawing environment settings. */
/* True if a VRAM rectangle (in 16-bit cells) overlaps the region the GPU
 * is currently scanning out for display. A direct VRAM write into the
 * displayed area (FBFill / FBCopy / FBWrite - used for FMVs, loading
 * screens, effects like FF7's battle swirl) changes what's on screen
 * without the game re-issuing GP1(05h), so the internal-FPS / frame-dupe
 * machinery must treat it as a display update or it will wrongly dupe
 * the previous frame (e.g. the Twisted Metal 4 loading bar). The test is
 * deliberately conservative: a generous display height is used so the
 * answer never misses a real on-screen change (a false positive only
 * costs a dupe we skip; a false negative drops a real frame). Renderer-
 * agnostic - it reads only GPU display state, so SW, GL and Vulkan all
 * go through the same flag. */
static bool RectOverlapsDisplay(int32_t x, int32_t y, int32_t w, int32_t h)
{
   const uint32_t dmc = (GPU.DisplayMode & 0x40) ? 4 : (GPU.DisplayMode & 0x3);
   /* Display width in VRAM cells (matches the scanout dmw; <= 768). */
   const int32_t  disp_w = (int32_t)gpu_dot_line[dmc];
   /* Generous height bound: a 480i field reads up to 512 lines. Using
    * the maximum keeps the test from ever under-covering the visible
    * region regardless of the current vertical timing. */
   const int32_t  disp_h = 512;
   const int32_t  dx = (int32_t)GPU.DisplayFB_XStart;
   const int32_t  dy = (int32_t)GPU.DisplayFB_YStart;

   if (w <= 0 || h <= 0)
      return false;

   /* Axis-aligned bounding-box overlap, no VRAM wrap handling (a
    * transfer that wraps the 1024x512 VRAM edge is rare and would only
    * ever make this return true more often). */
   if (x >= dx + disp_w || dx >= x + w)
      return false;
   if (y >= dy + disp_h || dy >= y + h)
      return false;

   return true;
}

static void Command_FBFill(PS_GPU* gpu, const uint32_t *cb)
{
   unsigned y;
   int32_t r                 = cb[0] & 0xFF;
   int32_t g                 = (cb[0] >> 8) & 0xFF;
   int32_t b                 = (cb[0] >> 16) & 0xFF;
   const uint16_t fill_value = ((r >> 3) << 0) | ((g >> 3) << 5) | ((b >> 3) << 10);
   int32_t destX             = (cb[1] >>  0) & 0x3F0;
   int32_t destY             = (cb[1] >> 16) & 0x3FF;
   int32_t width             = (((cb[2] >> 0) & 0x3FF) + 0xF) & ~0xF;
   int32_t height            = (cb[2] >> 16) & 0x1FF;
   const bool sw             = GPU_HAS_SW(gpu)
                               && GPU_TOUCHES_VRAM(gpu);

   gpu->DrawTimeAvail       -= 46; /* Approximate */

   if (GPU_FP(gpu) && width && height)
   {
      gpu->fp_write[0] = (uint32_t)destX | ((uint32_t)destY << 16);
      gpu->fp_write[1] = (uint32_t)width | ((uint32_t)height << 16);
   }

   for(y = 0; y < height; y++)
   {
      const int32_t d_y = (y + destY) & 511;

      if(LineSkipTest(gpu, d_y))
         continue;

      if (!DfeWouldSkip(gpu, d_y))
         gpu->DrawTimeAvail -= (width >> 3) + 9;

      /* Only execute the per-pixel software writes when a software
       * renderer is actually consuming GPU.vram - the trailing
       * rhi_intf_fill_rect handles the work for hardware backends
       * directly, so dirtying VRAM here would just be a wasted
       * width-many texel_puts (each splatting UPSCALE^2 subpixels)
       * that nothing reads. */
      if (sw && GPU_ROW_MINE(gpu, d_y))
      {
         const unsigned scale = gpu->upscale_factor;
         const unsigned first = MIN(width, 1024 - destX);
         const unsigned second = width - first;
         uint16_t *row = GPU_FILL_ROW(gpu, d_y, destX, width, destY,
               height);
         unsigned subrow;

         for (subrow = 0; subrow < scale; subrow++, row += gpu->vram_pitch)
         {
            gpu_fill_span(row + destX * scale, first * scale, fill_value);
            if (second)
               gpu_fill_span(row, second * scale, fill_value);
         }
      }
   }

   if (!GPU_ON_EMU_THREAD(gpu))
      return;

   rhi_intf_fill_rect(cb[0], destX, destY, width, height);

   if (RectOverlapsDisplay(destX, destY, width, height))
      GPU.display_possibly_dirty = true;
}

static void Command_FBCopy(PS_GPU* g, const uint32_t *cb)
{
   int32_t sourceX = (cb[1] >> 0) & 0x3FF;
   int32_t sourceY = (cb[1] >> 16) & 0x3FF;
   int32_t destX   = (cb[2] >> 0) & 0x3FF;
   int32_t destY   = (cb[2] >> 16) & 0x3FF;
   int32_t width   = (cb[3] >> 0) & 0x3FF;
   int32_t height  = (cb[3] >> 16) & 0x1FF;

   if(!width)
      width = 0x400;

   if(!height)
      height = 0x200;

   tt_log("gpu Command_FBCopy src=(%d,%d) dst=(%d,%d) %dx%d sw=%d mask_eval=%d mask_set=%d\n",
         (int)sourceX, (int)sourceY, (int)destX, (int)destY,
         (int)width, (int)height,
         (int)GPU_HAS_SW(g),
         (int)(g->MaskEvalAND != 0),
         (int)(g->MaskSetOR != 0));

   InvalidateTexCache(g);

   g->DrawTimeAvail -= (width * height) * 2;

   /* Run the in-VRAM copy only when something will actually read
    * back from GPU.vram.  Hardware backends do the copy themselves
    * via rhi_intf_copy_rect below, so the per-pixel software loop
    * would just dirty VRAM that nothing consumes. */
   /* A copy reads anywhere, so one instance draws all of it */
   if (GPU_HAS_SW(g) && GPU_TOUCHES_VRAM(g) && !g->band_lanes)
   {
      unsigned y;
      for(y = 0; y < (unsigned)height; y++)
      {
         const uint32_t s_y = (y + sourceY) & 511;
         const uint32_t d_y = (y + destY) & 511;
         unsigned x;

         /* Each so many are read before they are written, which counts where
          * the one rectangle is over the other.
          * TODO: Check and see if the GPU is actually (ab)using the CLUT or
          * texture cache. */
         for (x = 0; x < (unsigned)width; x += GPU_MOVE_PIXELS)
         {
            const uint32_t n   = MIN((unsigned)width - x, GPU_MOVE_PIXELS);
            const uint32_t s_x = (x + sourceX) & 1023;
            const uint32_t d_x = (x + destX) & 1023;
            const uint32_t s_n = MIN(n, 1024 - s_x); /* to the row's end */
            const uint32_t d_n = MIN(n, 1024 - d_x);
            uint16_t pix[GPU_MOVE_PIXELS];

            /* XXX make upscaling-friendly, as it is we copy at 1x */
            gpu_move_pixels_from(g, s_x, s_y, pix, s_n);
            if (s_n < n)
               gpu_move_pixels_from(g, 0, s_y, pix + s_n, n - s_n);
            gpu_move_pixels_to(g, d_x, d_y, pix, d_n, g->MaskEvalAND);
            if (d_n < n)
               gpu_move_pixels_to(g, 0, d_y, pix + d_n, n - d_n, g->MaskEvalAND);
         }
      }
   }

   if (!GPU_ON_EMU_THREAD(g))
      return;

   rhi_intf_copy_rect(sourceX, sourceY, destX, destY, width, height, g->MaskEvalAND != 0, g->MaskSetOR != 0);

   if (RectOverlapsDisplay(destX, destY, width, height))
      GPU.display_possibly_dirty = true;
}

static void Command_FBWrite(PS_GPU* g, const uint32_t *cb)
{
   /*assert(InCmd == INCMD_NONE); */

   g->FBRW_X = (cb[1] >>  0) & 0x3FF;
   g->FBRW_Y = (cb[1] >> 16) & 0x3FF;

   g->FBRW_W = (cb[2] >>  0) & 0x3FF;
   g->FBRW_H = (cb[2] >> 16) & 0x1FF;

   if(!g->FBRW_W)
      g->FBRW_W = 0x400;

   if(!g->FBRW_H)
      g->FBRW_H = 0x200;

   g->FBRW_CurX = g->FBRW_X;
   g->FBRW_CurY = g->FBRW_Y;

   tt_log("gpu Command_FBWrite rect=(%u,%u %ux%u) sw=%d mask_eval=%d mask_set=%d\n",
         (unsigned)g->FBRW_X, (unsigned)g->FBRW_Y,
         (unsigned)g->FBRW_W, (unsigned)g->FBRW_H,
         (int)GPU_HAS_SW(g),
         (int)(g->MaskEvalAND != 0),
         (int)(g->MaskSetOR != 0));

   InvalidateTexCache(g);

   if(g->FBRW_W != 0 && g->FBRW_H != 0)
      g->InCmd = INCMD_FBWRITE;

   if (GPU_FP(g))
   {
      g->fp_write[0] = g->FBRW_X | (g->FBRW_Y << 16);
      g->fp_write[1] = g->FBRW_W | (g->FBRW_H << 16);
   }

   if (GPU_ON_EMU_THREAD(g)
         && RectOverlapsDisplay((int32_t)g->FBRW_X, (int32_t)g->FBRW_Y,
            (int32_t)g->FBRW_W, (int32_t)g->FBRW_H))
      GPU.display_possibly_dirty = true;
}

/* FBRead: PS1 GPU in SCPH-5501 gives odd, inconsistent results when
 * raw_height == 0, or raw_height != 0x200 && (raw_height & 0x1FF) == 0
 */

static void Command_FBRead(PS_GPU* g, const uint32_t *cb)
{
   /*assert(g->InCmd == INCMD_NONE); */

   /* The emulation thread reads the transfer out of VRAM itself, after
    * waiting for the GPU thread (gpu_thread_drain); the GPU thread only
    * drops its texture cache, as the read does. */
   if (!GPU_ON_EMU_THREAD(g))
   {
      InvalidateTexCache(g);
      return;
   }

   g->FBRW_X = (cb[1] >>  0) & 0x3FF;
   g->FBRW_Y = (cb[1] >> 16) & 0x3FF;

   g->FBRW_W = (cb[2] >>  0) & 0x3FF;
   g->FBRW_H = (cb[2] >> 16) & 0x3FF;

   if(!g->FBRW_W)
      g->FBRW_W = 0x400;

   if(g->FBRW_H > 0x200)
      g->FBRW_H &= 0x1FF;

   g->FBRW_CurX = g->FBRW_X;
   g->FBRW_CurY = g->FBRW_Y;

   tt_log("gpu Command_FBRead rect=(%u,%u %ux%u) sw=%d\n",
         (unsigned)g->FBRW_X, (unsigned)g->FBRW_Y,
         (unsigned)g->FBRW_W, (unsigned)g->FBRW_H,
         (int)rhi_intf_has_software_renderer());

   InvalidateTexCache(g);

   if(g->FBRW_W != 0 && g->FBRW_H != 0)
      g->InCmd = INCMD_FBREAD;

   if (!rhi_intf_has_software_renderer())
   {
       /* Need a hard readback from GPU renderer.  Return value
        * is intentionally discarded here - on Vulkan-renderer
        * failure or non-Vulkan hardware the call is a no-op and
        * g->vram keeps its prior contents. */
       (void)rhi_intf_read_vram(
               g->FBRW_X, g->FBRW_Y,
               g->FBRW_W, g->FBRW_H,
               g->vram);
   }
}

static void Command_DrawMode(PS_GPU* g, const uint32_t *cb)
{
   const uint32_t cmdw = *cb;

   SetTPage(g, cmdw);

   g->SpriteFlip = (cmdw & 0x3000);
   g->dtd =        (cmdw >> 9) & 1;
   g->dfe =        (cmdw >> 10) & 1;

   if (g->dfe && GPU_ON_EMU_THREAD(g))
      GPU.display_possibly_dirty = true;
}

static void Command_TexWindow(PS_GPU* g, const uint32_t *cb)
{
   g->tww = (*cb & 0x1F);
   g->twh = ((*cb >> 5) & 0x1F);
   g->twx = ((*cb >> 10) & 0x1F);
   g->twy = ((*cb >> 15) & 0x1F);

   RecalcTexWindowStuff(g);
   if (GPU_ON_EMU_THREAD(g))
      rhi_intf_set_tex_window(g->tww, g->twh, g->twx, g->twy);
}

static void Command_Clip0(PS_GPU* g, const uint32_t *cb)
{
   g->ClipX0 = *cb & 1023;
   g->ClipY0 = (*cb >> 10) & 1023;
   if (GPU_ON_EMU_THREAD(g))
      rhi_intf_set_draw_area(g->ClipX0, g->ClipY0,
           g->ClipX1, g->ClipY1);
}

static void Command_Clip1(PS_GPU* g, const uint32_t *cb)
{
   g->ClipX1 = *cb & 1023;
   g->ClipY1 = (*cb >> 10) & 1023;
   if (GPU_ON_EMU_THREAD(g))
      rhi_intf_set_draw_area(g->ClipX0, g->ClipY0,
         g->ClipX1, g->ClipY1);
}

static void Command_DrawingOffset(PS_GPU* g, const uint32_t *cb)
{
   g->OffsX = sign_x_to_s32(11, (*cb & 2047));
   g->OffsY = sign_x_to_s32(11, ((*cb >> 11) & 2047));
   /* (a patch's picture only: PATCH_MANAGER_PICTURE_PART) */
   if (rhi_slot_layers && GPU_ON_EMU_THREAD(g))
      rhi_intf_slot_layer((*cb >> 22) & 3);
}

static void Command_MaskSetting(PS_GPU* g, const uint32_t *cb)
{
   g->MaskSetOR   = (*cb & 1) ? 0x8000 : 0x0000;
   g->MaskEvalAND = (*cb & 2) ? 0x8000 : 0x0000;
}


/*
 * Commands[256] - the GP0 command table, indexed by the command word's
 * top byte.
 *
 *   0x00              No-op
 *   0x01              ClearCache
 *   0x02              FBFill (rectangle clear in VRAM)
 *   0x03..0x1E        unused
 *   0x1F              IRQ assert
 *   0x20..0x3F        Polygons
 *   0x40..0x5F        Lines and polylines
 *   0x60..0x7F        Sprites
 *   0x80..0x9F        FBCopy (VRAM-to-VRAM rectangle copy)
 *   0xA0..0xBF        FBWrite (CPU-to-VRAM transfer)
 *   0xC0..0xDF        FBRead  (VRAM-to-CPU transfer)
 *   0xE1..0xE6        DrawMode, TexWindow, Clip0, Clip1, DrawingOffset,
 *                     MaskSetting
 *   0xE0, 0xE7..0xFF  unused
 *
 * Each drawing opcode has its own array of the routines it can reach
 * (gpu_common.h, "The command table"); the table is read-only.
 */
GPU_CMD_FNS(POLY, 0x20);
GPU_CMD_FNS(POLY, 0x21);
GPU_CMD_FNS(POLY, 0x22);
GPU_CMD_FNS(POLY, 0x23);
GPU_CMD_FNS(POLY, 0x24);
GPU_CMD_FNS(POLY, 0x25);
GPU_CMD_FNS(POLY, 0x26);
GPU_CMD_FNS(POLY, 0x27);
GPU_CMD_FNS(POLY, 0x28);
GPU_CMD_FNS(POLY, 0x29);
GPU_CMD_FNS(POLY, 0x2a);
GPU_CMD_FNS(POLY, 0x2b);
GPU_CMD_FNS(POLY, 0x2c);
GPU_CMD_FNS(POLY, 0x2d);
GPU_CMD_FNS(POLY, 0x2e);
GPU_CMD_FNS(POLY, 0x2f);
GPU_CMD_FNS(POLY, 0x30);
GPU_CMD_FNS(POLY, 0x31);
GPU_CMD_FNS(POLY, 0x32);
GPU_CMD_FNS(POLY, 0x33);
GPU_CMD_FNS(POLY, 0x34);
GPU_CMD_FNS(POLY, 0x35);
GPU_CMD_FNS(POLY, 0x36);
GPU_CMD_FNS(POLY, 0x37);
GPU_CMD_FNS(POLY, 0x38);
GPU_CMD_FNS(POLY, 0x39);
GPU_CMD_FNS(POLY, 0x3a);
GPU_CMD_FNS(POLY, 0x3b);
GPU_CMD_FNS(POLY, 0x3c);
GPU_CMD_FNS(POLY, 0x3d);
GPU_CMD_FNS(POLY, 0x3e);
GPU_CMD_FNS(POLY, 0x3f);

GPU_CMD_FNS(LINE, 0x40);
GPU_CMD_FNS(LINE, 0x41);
GPU_CMD_FNS(LINE, 0x42);
GPU_CMD_FNS(LINE, 0x43);
GPU_CMD_FNS(LINE, 0x44);
GPU_CMD_FNS(LINE, 0x45);
GPU_CMD_FNS(LINE, 0x46);
GPU_CMD_FNS(LINE, 0x47);
GPU_CMD_FNS(LINE, 0x48);
GPU_CMD_FNS(LINE, 0x49);
GPU_CMD_FNS(LINE, 0x4a);
GPU_CMD_FNS(LINE, 0x4b);
GPU_CMD_FNS(LINE, 0x4c);
GPU_CMD_FNS(LINE, 0x4d);
GPU_CMD_FNS(LINE, 0x4e);
GPU_CMD_FNS(LINE, 0x4f);
GPU_CMD_FNS(LINE, 0x50);
GPU_CMD_FNS(LINE, 0x51);
GPU_CMD_FNS(LINE, 0x52);
GPU_CMD_FNS(LINE, 0x53);
GPU_CMD_FNS(LINE, 0x54);
GPU_CMD_FNS(LINE, 0x55);
GPU_CMD_FNS(LINE, 0x56);
GPU_CMD_FNS(LINE, 0x57);
GPU_CMD_FNS(LINE, 0x58);
GPU_CMD_FNS(LINE, 0x59);
GPU_CMD_FNS(LINE, 0x5a);
GPU_CMD_FNS(LINE, 0x5b);
GPU_CMD_FNS(LINE, 0x5c);
GPU_CMD_FNS(LINE, 0x5d);
GPU_CMD_FNS(LINE, 0x5e);
GPU_CMD_FNS(LINE, 0x5f);

GPU_CMD_FNS(SPR, 0x60);
GPU_CMD_FNS(SPR, 0x61);
GPU_CMD_FNS(SPR, 0x62);
GPU_CMD_FNS(SPR, 0x63);
GPU_CMD_FNS(SPR, 0x64);
GPU_CMD_FNS(SPR, 0x65);
GPU_CMD_FNS(SPR, 0x66);
GPU_CMD_FNS(SPR, 0x67);
GPU_CMD_FNS(SPR, 0x68);
GPU_CMD_FNS(SPR, 0x69);
GPU_CMD_FNS(SPR, 0x6a);
GPU_CMD_FNS(SPR, 0x6b);
GPU_CMD_FNS(SPR, 0x6c);
GPU_CMD_FNS(SPR, 0x6d);
GPU_CMD_FNS(SPR, 0x6e);
GPU_CMD_FNS(SPR, 0x6f);
GPU_CMD_FNS(SPR, 0x70);
GPU_CMD_FNS(SPR, 0x71);
GPU_CMD_FNS(SPR, 0x72);
GPU_CMD_FNS(SPR, 0x73);
GPU_CMD_FNS(SPR, 0x74);
GPU_CMD_FNS(SPR, 0x75);
GPU_CMD_FNS(SPR, 0x76);
GPU_CMD_FNS(SPR, 0x77);
GPU_CMD_FNS(SPR, 0x78);
GPU_CMD_FNS(SPR, 0x79);
GPU_CMD_FNS(SPR, 0x7a);
GPU_CMD_FNS(SPR, 0x7b);
GPU_CMD_FNS(SPR, 0x7c);
GPU_CMD_FNS(SPR, 0x7d);
GPU_CMD_FNS(SPR, 0x7e);
GPU_CMD_FNS(SPR, 0x7f);

GPU_CMD_ONE(Command_ClearCache);
GPU_CMD_ONE(Command_FBFill);
GPU_CMD_ONE(Command_IRQ);
GPU_CMD_ONE(Command_FBCopy);
GPU_CMD_ONE(Command_FBWrite);
GPU_CMD_ONE(Command_FBRead);
GPU_CMD_ONE(Command_DrawMode);
GPU_CMD_ONE(Command_TexWindow);
GPU_CMD_ONE(Command_Clip0);
GPU_CMD_ONE(Command_Clip1);
GPU_CMD_ONE(Command_DrawingOffset);
GPU_CMD_ONE(Command_MaskSetting);

static const CTEntry Commands[256] =
{
   /* 0x00 */
   GPU_CMD_NULL(),
   GPU_CMD_OTHER(1, 2, false, Command_ClearCache),
   GPU_CMD_OTHER(3, 3, false, Command_FBFill),

   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),
   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),

   /* 0x10 */
   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),
   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),

   GPU_CMD_OTHER(1, 1, false, Command_IRQ),

   /* 0x20 polygons */
   GPU_CMD_DRAW(POLY, 0x20),
   GPU_CMD_DRAW(POLY, 0x21),
   GPU_CMD_DRAW(POLY, 0x22),
   GPU_CMD_DRAW(POLY, 0x23),
   GPU_CMD_DRAW(POLY, 0x24),
   GPU_CMD_DRAW(POLY, 0x25),
   GPU_CMD_DRAW(POLY, 0x26),
   GPU_CMD_DRAW(POLY, 0x27),
   GPU_CMD_DRAW(POLY, 0x28),
   GPU_CMD_DRAW(POLY, 0x29),
   GPU_CMD_DRAW(POLY, 0x2a),
   GPU_CMD_DRAW(POLY, 0x2b),
   GPU_CMD_DRAW(POLY, 0x2c),
   GPU_CMD_DRAW(POLY, 0x2d),
   GPU_CMD_DRAW(POLY, 0x2e),
   GPU_CMD_DRAW(POLY, 0x2f),
   GPU_CMD_DRAW(POLY, 0x30),
   GPU_CMD_DRAW(POLY, 0x31),
   GPU_CMD_DRAW(POLY, 0x32),
   GPU_CMD_DRAW(POLY, 0x33),
   GPU_CMD_DRAW(POLY, 0x34),
   GPU_CMD_DRAW(POLY, 0x35),
   GPU_CMD_DRAW(POLY, 0x36),
   GPU_CMD_DRAW(POLY, 0x37),
   GPU_CMD_DRAW(POLY, 0x38),
   GPU_CMD_DRAW(POLY, 0x39),
   GPU_CMD_DRAW(POLY, 0x3a),
   GPU_CMD_DRAW(POLY, 0x3b),
   GPU_CMD_DRAW(POLY, 0x3c),
   GPU_CMD_DRAW(POLY, 0x3d),
   GPU_CMD_DRAW(POLY, 0x3e),
   GPU_CMD_DRAW(POLY, 0x3f),

   /* 0x40 lines */
   GPU_CMD_DRAW(LINE, 0x40),
   GPU_CMD_DRAW(LINE, 0x41),
   GPU_CMD_DRAW(LINE, 0x42),
   GPU_CMD_DRAW(LINE, 0x43),
   GPU_CMD_DRAW(LINE, 0x44),
   GPU_CMD_DRAW(LINE, 0x45),
   GPU_CMD_DRAW(LINE, 0x46),
   GPU_CMD_DRAW(LINE, 0x47),
   GPU_CMD_DRAW(LINE, 0x48),
   GPU_CMD_DRAW(LINE, 0x49),
   GPU_CMD_DRAW(LINE, 0x4a),
   GPU_CMD_DRAW(LINE, 0x4b),
   GPU_CMD_DRAW(LINE, 0x4c),
   GPU_CMD_DRAW(LINE, 0x4d),
   GPU_CMD_DRAW(LINE, 0x4e),
   GPU_CMD_DRAW(LINE, 0x4f),
   GPU_CMD_DRAW(LINE, 0x50),
   GPU_CMD_DRAW(LINE, 0x51),
   GPU_CMD_DRAW(LINE, 0x52),
   GPU_CMD_DRAW(LINE, 0x53),
   GPU_CMD_DRAW(LINE, 0x54),
   GPU_CMD_DRAW(LINE, 0x55),
   GPU_CMD_DRAW(LINE, 0x56),
   GPU_CMD_DRAW(LINE, 0x57),
   GPU_CMD_DRAW(LINE, 0x58),
   GPU_CMD_DRAW(LINE, 0x59),
   GPU_CMD_DRAW(LINE, 0x5a),
   GPU_CMD_DRAW(LINE, 0x5b),
   GPU_CMD_DRAW(LINE, 0x5c),
   GPU_CMD_DRAW(LINE, 0x5d),
   GPU_CMD_DRAW(LINE, 0x5e),
   GPU_CMD_DRAW(LINE, 0x5f),

   /* 0x60 sprites */
   GPU_CMD_DRAW(SPR, 0x60),
   GPU_CMD_DRAW(SPR, 0x61),
   GPU_CMD_DRAW(SPR, 0x62),
   GPU_CMD_DRAW(SPR, 0x63),
   GPU_CMD_DRAW(SPR, 0x64),
   GPU_CMD_DRAW(SPR, 0x65),
   GPU_CMD_DRAW(SPR, 0x66),
   GPU_CMD_DRAW(SPR, 0x67),
   GPU_CMD_DRAW(SPR, 0x68),
   GPU_CMD_DRAW(SPR, 0x69),
   GPU_CMD_DRAW(SPR, 0x6a),
   GPU_CMD_DRAW(SPR, 0x6b),
   GPU_CMD_DRAW(SPR, 0x6c),
   GPU_CMD_DRAW(SPR, 0x6d),
   GPU_CMD_DRAW(SPR, 0x6e),
   GPU_CMD_DRAW(SPR, 0x6f),
   GPU_CMD_DRAW(SPR, 0x70),
   GPU_CMD_DRAW(SPR, 0x71),
   GPU_CMD_DRAW(SPR, 0x72),
   GPU_CMD_DRAW(SPR, 0x73),
   GPU_CMD_DRAW(SPR, 0x74),
   GPU_CMD_DRAW(SPR, 0x75),
   GPU_CMD_DRAW(SPR, 0x76),
   GPU_CMD_DRAW(SPR, 0x77),
   GPU_CMD_DRAW(SPR, 0x78),
   GPU_CMD_DRAW(SPR, 0x79),
   GPU_CMD_DRAW(SPR, 0x7a),
   GPU_CMD_DRAW(SPR, 0x7b),
   GPU_CMD_DRAW(SPR, 0x7c),
   GPU_CMD_DRAW(SPR, 0x7d),
   GPU_CMD_DRAW(SPR, 0x7e),
   GPU_CMD_DRAW(SPR, 0x7f),

   /* 0x80 ... 0x9F */
   GPU_CMD_OTHER_X32(4, 2, false, Command_FBCopy),

   /* 0xA0 ... 0xBF */
   GPU_CMD_OTHER_X32(3, 2, false, Command_FBWrite),

   /* 0xC0 ... 0xDF */
   GPU_CMD_OTHER_X32(3, 2, false, Command_FBRead),

   /* 0xE0 */
   GPU_CMD_NULL(),
   GPU_CMD_OTHER(1, 2, false, Command_DrawMode),
   GPU_CMD_OTHER(1, 2, false, Command_TexWindow),
   GPU_CMD_OTHER(1, 1, true,  Command_Clip0),
   GPU_CMD_OTHER(1, 1, true,  Command_Clip1),
   GPU_CMD_OTHER(1, 1, true,  Command_DrawingOffset),
   GPU_CMD_OTHER(1, 2, false, Command_MaskSetting),

   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),

   /* 0xF0 */
   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(),
   GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL(), GPU_CMD_NULL()
};

/* One word of a CPU-to-VRAM transfer into instance g: two pixels, the
 * mask test applied where a software renderer keeps VRAM.  True when the
 * transfer is complete. */
static INLINE bool gpu_fbwrite_word(PS_GPU *g, uint32_t InData)
{
   unsigned i;
   /* Cannot rely on mask bit if we don't have SW renderer, HW renderer will
    * perform masking. */
   const bool sw = GPU_HAS_SW(g);

   for(i = 0; i < 2; i++)
   {
      if (GPU_TOUCHES_VRAM(g) && GPU_ROW_MINE(g, g->FBRW_CurY))
      {
         bool fetch = false;
         if (sw)
            fetch = texel_fetch(g, g->FBRW_CurX & 1023, g->FBRW_CurY & 511) & g->MaskEvalAND;

         if (!fetch)
            texel_put(g, g->FBRW_CurX & 1023, g->FBRW_CurY & 511, InData | g->MaskSetOR);
      }

      g->FBRW_CurX++;
      if(g->FBRW_CurX == (g->FBRW_X + g->FBRW_W))
      {
         g->FBRW_CurX = g->FBRW_X;
         g->FBRW_CurY++;
         if(g->FBRW_CurY == (g->FBRW_Y + g->FBRW_H))
         {
            g->InCmd = INCMD_NONE;
            return true;
         }
      }
      InData >>= 16;
   }
   return false;
}

/* n words of one, as many as there are left: true when it is complete */
static INLINE bool gpu_fbwrite_words(PS_GPU *g, const uint32_t *src, uint32_t n)
{
   const bool     store = GPU_TOUCHES_VRAM(g);
   const uint16_t eval  = GPU_HAS_SW(g) ? g->MaskEvalAND : 0;
   /* Native pixels in a row, with no test of the ones there: copied */
   const bool     plain = g->upscale_factor == 1 && !g->ov_view && !eval;

   while (n)
   {
      const uint32_t left = g->FBRW_X + g->FBRW_W - g->FBRW_CurX;
      const uint32_t x    = g->FBRW_CurX & 1023;
      uint32_t       run  = left < 1024 - x ? left / 2 : (1024 - x) / 2;

      if (run > n)
         run = n;
      if (!run)
      {
         if (gpu_fbwrite_word(g, *src++))
            return true;
         n--;
         continue;
      }

      if (store && !plain && GPU_ROW_MINE(g, g->FBRW_CurY))
      {
         uint32_t at, i;
         for (at = 0; at < run; at += GPU_MOVE_PIXELS / 2)
         {
            const uint32_t k = MIN(run - at, GPU_MOVE_PIXELS / 2);
            uint16_t pix[GPU_MOVE_PIXELS];
            for (i = 0; i < k; i++)
            {
               pix[i * 2 + 0] = (uint16_t)src[at + i];
               pix[i * 2 + 1] = (uint16_t)(src[at + i] >> 16);
            }
            gpu_move_pixels_to(g, x + at * 2, g->FBRW_CurY & 511, pix, k * 2, eval);
         }
      }
      else if (store && GPU_ROW_MINE(g, g->FBRW_CurY))
      {
         uint16_t *dst       = &g->vram[(g->FBRW_CurY & 511) * 1024 + x];
         const uint32_t mask = (uint32_t)g->MaskSetOR * 0x10001u;
         uint32_t i;
         for (i = 0; i < run; i++)
         {
            const uint32_t v = src[i] | mask;
            dst[i * 2 + 0]   = (uint16_t)v;
            dst[i * 2 + 1]   = (uint16_t)(v >> 16);
         }
      }

      src          += run;
      n            -= run;
      g->FBRW_CurX += run * 2;
      if (run * 2 == left)
      {
         g->FBRW_CurX = g->FBRW_X;
         g->FBRW_CurY++;
         if (g->FBRW_CurY == g->FBRW_Y + g->FBRW_H)
         {
            g->InCmd = INCMD_NONE;
            return true;
         }
      }
   }
   return false;
}

/* A command, its words at CB, run on instance g */
static INLINE void gpu_dispatch_command(PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *CB)
{
   const CTEntry *command = &Commands[cc];

   /* A very very ugly kludge to support */
   /* texture mode specialization. */
   /* fixme/cleanup/SOMETHING in the future. */

   /* Don't alter SpriteFlip here. */
   if (!cont && cc >= 0x20 && cc <= 0x3F && (cc & 0x4))
      SetTPage(g, CB[4 + ((cc >> 4) & 0x1)] >> 16);

   if ((cc >= 0x80) && (cc <= 0x9F))
      Command_FBCopy(g, CB);
   else if ((cc >= 0xA0) && (cc <= 0xBF))
      Command_FBWrite(g, CB);
   else if ((cc >= 0xC0) && (cc <= 0xDF))
      Command_FBRead(g, CB);
   else
   {
      /* TexMode 3 draws as 15-bit, like 2 */
      static const uint8_t gpu_cmd_tm_slot[4] = { 0, 1, 2, 2 };

      if (command->fn)
         command->fn[(((g->abr & command->abr_mask) * command->tm_count
                  + gpu_cmd_tm_slot[g->TexMode & command->tm_mask]) << 1)
               + ((g->MaskEvalAND ? 1 : 0) & command->me_mask)](g, CB);
   }
}

#endif /* GPU_DRAW_PART */

/*
 ********************************
 * The picture overlay
 ********************************
 *
 * A picture a patch has the core present (gpu.c, "Pictures a patch has the
 * core present"), with the software renderer, is drawn by the drawing above
 * with ov_view set, writing into an overlay instead of VRAM. A tile of the
 * overlay is taken from VRAM the first time the picture writes in it, unless
 * a fill covers all of it; reads see the overlay where the picture has
 * written and VRAM elsewhere, so a picture can texture from what it drew.
 * VRAM is never written, so there is nothing to put back, and the picture
 * is the overlay's rectangle, taken once into its slot.
 */

#ifndef GPU_DRAW_PART
gpu_overlay_t gpu_ov;
GPU_DRAW_LOCAL uint8_t gpu_dither_columns[1024 * PSX_MAX_RESOLUTION_SCALE];
GPU_DRAW_LOCAL int16_t gpu_dither_wide[4][4 * PSX_MAX_RESOLUTION_SCALE + 16];
#ifdef GPU_TABLE_RUNTIME
GPU_DRAW_LOCAL bool gpu_has_table;
#endif
#ifdef GPU_WIDE_SPANS
GPU_DRAW_LOCAL bool gpu_has_wide;
#endif
#endif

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
static void ov_take_row(const PS_GPU *g, unsigned y, unsigned x0,
      unsigned x1)
{
   const unsigned ty = (y & 511) / GPU_OV_TILE_H;
   unsigned tx;

   for (tx = x0 / GPU_OV_TILE_W; tx <= x1 / GPU_OV_TILE_W; tx++)
      if (!gpu_ov.own[ty][tx])
         ov_take(g, tx, ty);
}

static NO_INLINE uint16_t ov_fetch(const PS_GPU *g, uint32_t x, uint32_t y)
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

/* A texture cache line's four texels from x (a multiple of four, so in
 * one tile) */
static NO_INLINE void ov_fetch_line(const PS_GPU *g, uint32_t x, uint32_t y,
      uint16_t *data)
{
   const unsigned up  = g->upscale_factor;
   const size_t   off = (size_t)y * g->native_row_stride + (size_t)x * up;
   const uint16_t *src = (g->role != GPU_ROLE_FRONT
         && gpu_ov.own[(y & 511) / GPU_OV_TILE_H][(x & 1023) / GPU_OV_TILE_W])
      ? gpu_ov.plane + off : g->vram + off;
   data[0] = src[0];
   data[1] = src[up];
   data[2] = src[2 * up];
   data[3] = src[3 * up];
}

static NO_INLINE uint16_t *ov_span_row(const PS_GPU *g, int32_t wy, int32_t x,
      int32_t w)
{
   const unsigned up = g->upscale_factor;
   if (w > 0)
      ov_take_row(g, (unsigned)wy / up, (unsigned)x / up,
            (unsigned)(x + w - 1) / up);
   return gpu_ov.plane + (uint32_t)wy * g->vram_pitch;
}

static NO_INLINE uint16_t *ov_native_row(const PS_GPU *g, int32_t y, int32_t x,
      int32_t w)
{
   if (w > 0)
      ov_take_row(g, (unsigned)y & 511, (unsigned)x,
            (unsigned)(x + w - 1));
   return &gpu_ov.plane[(uint32_t)(y & 511) << 10];
}

/* A fill's row: a tile it covers whole is the drawing's without taking
 * it from VRAM */
static NO_INLINE uint16_t *ov_fill_row(PS_GPU *g, unsigned y, unsigned x,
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
static NO_INLINE void ov_texel_put(PS_GPU *g, uint32_t x, uint32_t y, uint16_t v)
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

#ifndef GPU_DRAW_PART
void gpu_ov_run_command(PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *cb)
{
   g->ov_view = 1;
   gpu_dispatch_command(g, cc, cont, cb);
   g->ov_view = 0;
}

bool gpu_ov_fbwrite_word(PS_GPU *g, uint32_t word)
{
   bool done;
   g->ov_view = 1;
   done = gpu_fbwrite_word(g, word);
   g->ov_view = 0;
   return done;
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
#endif /* GPU_DRAW_PART */
