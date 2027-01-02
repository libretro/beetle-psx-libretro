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

#include "gpu_raster.h"

#include "../../beetle_psx_globals.h"
#include "frontio.h"
#include "../../patch_manager/patch_manager.h"

/*
   GPU display timing master clock is nominally 53.693182 MHz for NTSC PlayStations, and 53.203425 MHz for PAL PlayStations.

   Non-interlaced NTSC mode line timing notes(real-world times calculated via PS1 timer and math with nominal CPU clock value):

   263 lines per frame

   ~16714.85 us per frame, average.
   ~63.55456 us per line, average.

   Multiplying the results of counter 0 in pixel clock mode by the clock divider of the current dot clock mode/width gives a result that's slightly less
   than expected; the dot clock divider is probably being reset each scanline.

   Non-interlaced PAL mode(but with an NTSC source clock in an NTSC PS1; calculated same way as NTSC values):

   314 lines per frame

   ~19912.27 us per frame, average.
   ~63.41486 us per line, average.

   FB X and Y display positions can be changed during active display; and Y display position appears to be treated as an offset to the current Y readout
   position that gets reset around vblank time.

*/

extern bool fast_pal;

/*
   November 29, 2012 notes:

   PAL mode can be turned on, and then off again, mid-frame(creates a neat effect).

   Pixel clock can be changed mid-frame with effect(the effect is either instantaneous, or cached at some point in the scanline, not tested to see which);
   interestingly, alignment is off on a PS1 when going 5MHz->10MHz>5MHz with a grid image.

   Vertical start and end can be changed during active display, with effect(though it needs to be vs0->ve0->vs1->ve1->..., vs0->vs1->ve0 doesn't apparently do anything
   different from vs0->ve0.
   */
extern int32_t EventCycles;

static FastFIFO GPU_BlitterFIFO; /* 0x10 on an actual PS1 GPU, 0x20 here (see comment at top of gpu.h) */
/* The free lane (see "Free GPU work" below) */
static void gpu_lane_reset(void);
/* (cold: only with a disc that has patches; kept out of the hot paths
 * that call it) */
#if defined(__GNUC__)
static void gpu_lane_turn(bool free) __attribute__((noinline));
#else
static void gpu_lane_turn(bool free);
#endif
/* The free lane is in */
static bool gpu_lane_free;

/* The lane wanted, which nearly always is the one in */
static INLINE void gpu_lane_set(bool free)
{
   if (MDFN_UNLIKELY(free != gpu_lane_free))
      gpu_lane_turn(free);
}

/* The GPU thread's side of the emulation thread (gpu_thread.c). */
/* (into each of the FIFO's two entries, as into its one before) */
#if defined(__GNUC__)
#define GPU_REC_INLINE inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define GPU_REC_INLINE __forceinline
#else
#define GPU_REC_INLINE INLINE
#endif
static GPU_REC_INLINE uint32_t *gpu_thread_cmd_begin(unsigned len);
static GPU_REC_INLINE void gpu_thread_cmd_end(uint32_t *rec, uint32_t cc, bool cont,
      unsigned len, bool ov);
static GPU_REC_INLINE void gpu_thread_fbwrite(uint32_t word);
static void      gpu_thread_fbwrite_begin(uint32_t words);
static const uint16_t *gpu_thread_fbwrite_lend(void);
static void      gpu_thread_fbwrite_end(void);
static void      gpu_thread_gp1(uint32_t v);
static void      gpu_thread_lane(bool free, bool dropped);
static void      gpu_thread_scanout(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, bool rgb24, bool skip_margin,
      int32_t udx_start, int32_t udx_end, uint32_t udmw, int32_t ufb_x);
static void      gpu_thread_copy(void *dst, const void *src, size_t bytes);
static size_t    gpu_thread_rect(uint16_t *dst, unsigned dpitch,
      const uint16_t *src, unsigned spitch, unsigned words, unsigned rows);
static void      gpu_thread_picture(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, const uint16_t *src, unsigned spitch,
      bool skip_margin, int32_t udx_start, int32_t udx_end, uint32_t udmw,
      int32_t ufb_x, size_t source);
static void      gpu_thread_clear(MDFN_Surface *surface, int32_t rows,
      int32_t cols);
static void      gpu_thread_fbwrite_ov(uint32_t word);
static void      gpu_thread_ov_begin(void);
static size_t    gpu_thread_ov_capture(uint16_t *dst, unsigned dpitch,
      unsigned x, unsigned y, unsigned w, unsigned h);
static void      gpu_thread_drain(void);
static void      gpu_thread_settle(void);
static void      gpu_thread_settle_drop(void);
static void      gpu_thread_stop(void);


/* 64-byte alignment anchors the struct-relative layout to host cache
 * lines: CLUT_Cache spans exactly 8 lines and each padded 16-byte
 * TexCache entry sits inside a single line (see gpu.h). */
MDFN_ALIGN(64) PS_GPU GPU;

/* Scratch handles for PS1-state save/load and resolution rescale.
 * Used as a swap buffer between the GPU.vram (which is at the current
 * upscaled resolution) and the savestate format (which is always
 * stored at 1x for compatibility). Not part of the GPU state itself
 * - merely shared across the multi-stage RestoreStateP1/P2/P3 flow
 * and the GPU_Rescale path. File-scope, no external use. */
static uint32_t  TexCache_Tag[256];
static uint16_t  TexCache_Data[256][4];
static uint32_t  TexCache_TimingTag[256];
/* Not a tag the cache can hold (tags are 4-aligned or ~0): marks timing
 * tags a state did not carry */
#define TIMING_TAG_ABSENT 0xFFFFFFFEu
static uint16_t *vram_new = NULL;
/* 1x savestate staging for upscaled VRAM; kept across states so runahead
 * and rewind do not allocate 1 MiB per frame. */
static uint16_t *state_vram_1x = NULL;

/* The 1x copy a savestate takes of upscaled VRAM, made with it so a save
 * or load in play allocates nothing. */
static void state_vram_1x_fit(void)
{
   if (GPU.upscale_factor > 1 && !state_vram_1x)
      state_vram_1x = (uint16_t *)malloc(1024 * 512 * sizeof(uint16_t));
   else if (GPU.upscale_factor == 1 && state_vram_1x)
   {
      free(state_vram_1x);
      state_vram_1x = NULL;
   }
}
/* Rows of VRAM a savestate load changed (MDFNSS_SetDiffMap entries). */
static uint16_t  state_vram_rows[512];
static bool      state_vram_diffed;    /* it is of the load being done */

/*
 * Deferred SW-renderer scanout records.
 *
 * The per-scanline path that writes VRAM to the SW surface
 * (rhi_intf_is_type() == RHI_SOFTWARE) interleaves with polygon
 * rasterisation; if the rasteriser writes to the same VRAM rows
 * that the scanout is reading - which it does in 480i double-
 * buffered titles when dfe-based field gating is bypassed
 * (psx_gpu_rasterize_both_fields) - the surface ends up with mid-
 * frame torn content where polygons drawn for the new frame
 * appear beneath polygons that were already scanned out from the
 * old frame.
 *
 * The fix is to capture the scanout parameters per visible
 * scanline as the GPU emulation runs, but defer the actual VRAM
 * read until after the rasteriser is fully done for the frame.
 * Once flushed, the SW surface mirrors the VRAM contents that the
 * frame settled on; on the next frame the rasteriser overwrites
 * VRAM and the cycle repeats with no torn intermediates.
 *
 * Sized to MEDNAFEN_CORE_GEOMETRY_MAX_H (576) records so PAL 480i
 * fits without bounds checking.  Written by the per-scanline
 * block in Update(); read and cleared by GPU_FlushDeferredScanout
 * which libretro.c calls right after CPU_Run returns and before
 * the deinterlacer / surface presentation runs.
 *
 * Only used when both psx_gpu_rasterize_both_fields and the SW
 * renderer are active; other paths keep the original immediate
 * scanout to avoid introducing latency or memory traffic.
 */
typedef struct
{
   int32_t  dest_line;
   int32_t  dest_line_other; /* opposite-field surface row to also write */
   int32_t  vram_y_native;   /* native VRAM row to read into dest_line */
   int32_t  vram_y_other;    /* native VRAM row to read into dest_line_other */
   int32_t  dx_start;
   int32_t  dx_end;
   int32_t  fb_x;
   int32_t  dmw;
   uint32_t start;           /* PM_PIC_START then */
   bool     rgb24;
} GPU_DeferredScanline;

/* Upper bound on the SW surface dest_line index, both for the
 * deferred-scanout records below and the per-dest_line scanout
 * cache further down.  Equals MEDNAFEN_CORE_GEOMETRY_MAX_H (576
 * - PAL 480i), which is the largest dest_line the surface
 * geometry permits.  Hardcoded here (rather than #include'd from
 * libretro_options.h) to keep the GPU TU self-contained for the
 * non-libretro Mednafen build. */
#define GPU_DEST_LINE_MAX 576

/* Legacy alias kept so historical comments / external readers
 * referring to DEFERRED_SCANOUT_MAX still resolve.  New code
 * should use GPU_DEST_LINE_MAX. */
#define DEFERRED_SCANOUT_MAX GPU_DEST_LINE_MAX

static GPU_DeferredScanline deferred_scanouts[GPU_DEST_LINE_MAX];
static unsigned              deferred_scanout_count = 0;

/*
 * Per-dest_line cache for the SW renderer's margin zero-fill skip.
 *
 * The per-scanline scanout path zeros the surface row outside the
 * active region every frame:
 *
 *    memset(dest, 0, udx_start * 4);             // left margin
 *    ReorderRGB_Var(..., udx_start, udx_end);    // VRAM -> XRGB8888
 *    for (x = udx_end; x < udmw; x++) dest[x]=0; // right margin
 *
 * For the steady-state case where (dx_start, dx_end, dmw) is the
 * same as the previous frame for a given dest_line, those zero
 * pixels are unchanged from what the previous frame already wrote -
 * re-zeroing them is wasted memory traffic.  We cache the triple
 * per dest_line; when it matches, skip both memsets.
 *
 * Cache validity (one entry == one "we know that row's margins are
 * already zero" assertion):
 *
 *   - alloc_surface() resets the cache.  The surface is a fresh
 *     calloc, so every byte is zero; cache entries start invalid
 *     and the first frame populates them.
 *   - GPU_Rescale() reallocates the surface (also a fresh calloc)
 *     and resets the cache.
 *   - Deinterlace modes that may overwrite margin pixels invalidate
 *     the cache from libretro.c after Deinterlacer_Process runs.
 *     DEINT_WEAVE's XReposition shift can shuffle active pixels
 *     into the margin region; that's the only mode we need to
 *     guard against in practice (BOB / BOB_OFFSET copy whole rows
 *     whose source rows already have zero margins, and FASTMAD's
 *     motion blend on (0,0,0) inputs is 0).  libretro.c uses
 *     Deinterlacer_DidDisturbMargins() rather than the deint
 *     mode itself, so steady-state WEAVE (where the XReposition
 *     memmove doesn't run) keeps the cache hot.
 *
 * Sized to GPU_DEST_LINE_MAX so any valid dest_line can index
 * directly without bounds-arithmetic in the hot path.
 */
typedef struct
{
   int32_t  dx_start;
   int32_t  dx_end;
   uint32_t dmw;
   bool     valid;
} GPU_ScanoutCacheEntry;

static GPU_ScanoutCacheEntry scanout_cache[GPU_DEST_LINE_MAX];

void GPU_InvalidateScanoutCache(void)
{
   unsigned i;
   for (i = 0; i < GPU_DEST_LINE_MAX; i++)
      scanout_cache[i].valid = false;
}

/* The surface the scanout cache describes. */
static const MDFN_Surface *scanout_cache_surface;

static INLINE void ScanoutCacheTarget(const MDFN_Surface *surface)
{
   if (surface != scanout_cache_surface)
   {
      GPU_InvalidateScanoutCache();
      scanout_cache_surface = surface;
   }
}

/* Where each line of this frame has been scanned out to so far. */
enum
{
   ROW_NONE = 0,
   ROW_OWN,
   ROW_LOAN
};
static uint8_t row_written[GPU_DEST_LINE_MAX];
/* A line on the loan left some of its columns unwritten, as a line
 * narrower than the one the loan was sized for does. */
static bool    loan_short;

/* ---- Pictures a patch has the core present ---------------------------
 *
 * A patch that leaves the game the console's own time shows more pictures
 * than the game draws: in a free section it has the game's own routines
 * draw a picture between two of the game's, and the core presents it at
 * the present the patch names (PATCH_MANAGER_PICTURE_PORT). The picture
 * is drawn where the game draws, through the normal path, so textures,
 * the mask bit, blending, PGXP, the internal resolution and the GPU
 * thread are as for any drawing. With the software renderer the free lane
 * draws into an overlay (gpu_raster.h) that has VRAM's tiles where it
 * writes, and SHOW takes the rectangle from it into a slot at the internal
 * resolution and schedules the slot: VRAM is never written. With a
 * hardware renderer SAVE keeps the rectangle aside in the renderer (and
 * in the core's VRAM with the Software Framebuffer), the free lane draws,
 * SHOW copies the rectangle into a slot and puts it back; what the free
 * lane writes outside the rectangle meanwhile (a fill, an upload, a copy,
 * the drawing area of a primitive drawn while it leaves the rectangle) is
 * kept aside as it is decoded and put back with it.
 *
 * The scan then takes a line from the slot scheduled for the present
 * being scanned out instead of from VRAM, the slot's first pixel at the
 * display's (GPU_UpdateIntStock; a line the slot does not cover, or a
 * 24-bit one, is VRAM's). Slot pictures stay where they are until their
 * room is needed again, each under a number of its own, so a state loaded
 * in the same run finds the pictures it had scheduled; one that does not
 * (another run, another resolution) has them from its own pixels at the
 * console's resolution, or repeats the picture shown last.
 *
 * All of it is reached only from the paths a disc with patches runs. */
#define PM_PIC_SLOTS     16
/* the slots' pictures, the one on show, one being drawn and two more: as
 * many images as a hardware renderer keeps (by this index, below
 * RHI_SLOT_PICTURES) */
#define PM_PIC_POOL      20
/* VRAM planes the pool has at the internal resolution: 20 pictures of
 * 320x240 */
#define PM_PIC_PLANES    3
#define PM_PIC_RECTS     17
/* (sixteen pictures of 320x240 at the console's resolution) */
#define PM_PIC_DATA_MAX  0x258000u

typedef struct pm_pic_rect
{
   uint16_t x, y, w, h;
} pm_pic_rect_t;

/* A picture in the pool */
typedef struct pm_pic_entry
{
   uint64_t gen;        /* 0: none */
   size_t   off;        /* words into the pool */
   size_t   drawn;      /* the GPU thread's record that has it there */
   uint16_t w, h;       /* the console's pixels */
} pm_pic_entry_t;

typedef struct pm_pic_slot
{
   uint64_t gen;
   uint32_t present;
   uint16_t w, h;
   uint8_t  valid;
   uint8_t  lost;
   uint8_t  hold;       /* presents after its own it is shown at too, where
                         * none is scheduled */
} pm_pic_slot_t;

/* A line scanned out in the frame so far */
typedef struct pm_pic_line
{
   int16_t  dest_line;
   uint16_t y;
   int16_t  dx_start, dx_end;
   uint16_t dmw;
   int16_t  fb_x;
   uint32_t start;      /* PM_PIC_START then */
   uint8_t  rgb24;
   uint8_t  slot;       /* taken from a slot */
} pm_pic_line_t;

static struct
{
   uint64_t        gen_next;
   uint64_t        shown;      /* the picture of the present before: 0, VRAM */
   uint16_t       *mem;        /* the stash, VRAM's shape; then the pool */
   uint16_t       *pool;
   uint16_t       *stage;      /* a state's pixels */
   const pm_pic_entry_t *cur;  /* the picture of the present being scanned */
   size_t          pool_words;
   size_t          pool_head;
   uint64_t        check_hash;
   uint32_t        counter;    /* the present the frame being run is */
   uint32_t        mismatches;
   uint32_t        refused;
   uint32_t        lost;
   unsigned        nrects;
   unsigned        nlines;
   pm_pic_entry_t  pool_e[PM_PIC_POOL];
   pm_pic_slot_t   slot[PM_PIC_SLOTS];
   /* rect[0] is the picture's, the rest what else was written */
   pm_pic_rect_t   rect[PM_PIC_RECTS];
   pm_pic_line_t   line[GPU_DEST_LINE_MAX];
   uint8_t         scale;      /* what mem was made for */
   uint8_t         rec_slot;
   bool            rec;        /* between SAVE and SHOW */
   bool            used;       /* the port has been used: saved in states */
   bool            open;       /* the frame's lines are being scanned */
   bool            late;       /* the picture changed after lines of it */
   bool            check;
   bool            clip_open;  /* the drawing area, not kept yet */
} pm_pic;

/* The numbers of the pictures the states saved here without them had in
 * their slots, newest last: a state of this run loaded back finds them by
 * the slot's place in the run, and one from elsewhere finds none */
#define PM_PIC_KEPT       2048
#define PM_PIC_KEPT_SHOWN 0xFFu
typedef struct pm_pic_kept
{
   uint64_t gen;
   uint32_t counter;
   uint32_t present;
   uint32_t wh;
   uint32_t slot;
} pm_pic_kept_t;

static struct
{
   pm_pic_kept_t rec[PM_PIC_KEPT];
   unsigned      head;
   unsigned      count;
} pm_pic_kept;

/* Where the display starts in VRAM: x, and y << 16 */
#define PM_PIC_START \
   ((uint32_t)GPU.DisplayFB_XStart | (uint32_t)GPU.DisplayFB_YStart << 16)

/* A picture is being drawn in the overlay (gpu_raster.h) */
static bool gpu_ov_on;

#if defined(__GNUC__)
static void pm_pic_note(uint32_t V) __attribute__((noinline));
static void pm_pic_end(void) __attribute__((noinline));
static bool pm_pic_scan(const MDFN_Surface *surface, int32_t dest_line,
      uint32_t y, bool skip_margin, int32_t dx_start, int32_t dx_end,
      uint32_t dmw, int32_t fb_x, uint32_t start) __attribute__((noinline));
static void pm_pic_frame_end(void) __attribute__((noinline));
static void pm_pic_fit(bool on) __attribute__((noinline));
#else
static void pm_pic_note(uint32_t V);
static void pm_pic_end(void);
static bool pm_pic_scan(const MDFN_Surface *surface, int32_t dest_line,
      uint32_t y, bool skip_margin, int32_t dx_start, int32_t dx_end,
      uint32_t dmw, int32_t fb_x, uint32_t start);
static void pm_pic_frame_end(void);
static void pm_pic_fit(bool on);
#endif



/* Update the software VRAM layout and raster timing at allocation or resize. */
static void GPU_set_upscale_factor(uint8_t factor)
{
   GPU.upscale_factor = factor;
   GPU.vram_pitch = 1024u * factor;
   GPU.native_row_stride = GPU.vram_pitch * factor;
   GPU.span_scale_reciprocal = ((1u << GPU_SPAN_SCALE_BITS) + factor - 1) / factor;
   gpu_set_role(&GPU, GPU.role);
}

/* Who charges timing, after the renderer, PGXP, the deinterlacer or the
 * display mode changed */
void GPU_RefreshTiming(void)
{
   const bool walked = GPU.timing == GPU_TIMING_WALK;
   unsigned   i;

   gpu_set_role(&GPU, GPU.role);
   if (!walked || GPU.timing != GPU_TIMING_RASTER)
      return;
   /* The rasterizer goes on from the lines the walk has in the cache, not
    * from those it has drawn from itself */
   for (i = 0; i < 256; i++)
   {
      const uint32_t line = GPU.TexCacheTimingTag[i];
      if (GPU.TexCache[i].Tag == line)
         continue;
      GPU.TexCache[i].Tag = line;
      if (line != ~0U)
         memcpy(GPU.TexCache[i].Data, &GPU.vram[line & 0x7FFFC],
               sizeof(GPU.TexCache[i].Data));
   }
   GPU.last_tex_line = ~0U;
   GPU.last_tex_c    = NULL;
}


static INLINE bool CalcFIFOReadyBit(void)
{
   uint32_t ctcommand = (FastFIFO_Peek(&GPU_BlitterFIFO) >> 24);

   if(GPU.InCmd & (INCMD_PLINE | INCMD_QUAD))
      return(false);

   if(GPU_BlitterFIFO.in_count == 0)
      return(true);

   if(GPU.InCmd & (INCMD_FBREAD | INCMD_FBWRITE))
      return(false);

   /* Some titles need one additional FIFO word before framebuffer writes. */
   if(GPU_BlitterFIFO.in_count >= Commands[FastFIFO_Peek(&GPU_BlitterFIFO) >> 24].fifo_fb_len + ((ctcommand >= 0xA0) && (ctcommand <= 0xBF) && gpu_fbwrite_fifo_delay ? 1 : 0))
      return(false);

   return(true);
}

static void RHI_UpdateDisplayMode(void)
{
   bool is_480i_mode;
   enum width_modes curr_width_mode;
   bool depth_24bpp = !!(GPU.DisplayMode & 0x10);

   /*uint16_t yres = GPU.VertEnd - GPU.VertStart; */

   bool is_pal_mode = false;
   if((GPU.DisplayMode & DISP_PAL) == DISP_PAL)
      is_pal_mode = true;

   /* Both 2nd bit and 5th bit have to be enabled to use interlacing properly. */
   is_480i_mode = false;
   if((GPU.DisplayMode & (DISP_INTERLACED | DISP_VERT480)) == (DISP_INTERLACED | DISP_VERT480))
   {
      /*yres *= 2; */
      is_480i_mode = true;
   }

   /*unsigned pixelclock_divider; */


   if ((GPU.DisplayMode >> 6) & 1)
   {
      /* HRes ~ 368pixels */
      /*pixelclock_divider = 7; */
      curr_width_mode = WIDTH_MODE_368;
   }
   else
   {
      switch (GPU.DisplayMode & 3)
      {
         case 0:
            /* Hres ~ 256pixels */
            /*pixelclock_divider = 10; */
            curr_width_mode = WIDTH_MODE_256;
            break;
         case 1:
            /* Hres ~ 320pixels */
            /*pixelclock_divider = 8; */
            curr_width_mode = WIDTH_MODE_320;
            break;
         case 2:
            /* Hres ~ 512pixels */
            /*pixelclock_divider = 5; */
            curr_width_mode = WIDTH_MODE_512;
            break;
         default:
            /* Hres ~ 640pixels */
            /*pixelclock_divider = 4; */
            curr_width_mode = WIDTH_MODE_640;
            break;
      }
   }

   rhi_intf_set_display_mode(
         depth_24bpp,
         is_pal_mode, 
         is_480i_mode,
         curr_width_mode);
}

#ifdef PSX_MEASURE_MODULATE
/* See ModTexel in gpu_common.h. Counts how often texture modulation drives a
 * channel past the point the DitherLUT clamps at, which is the headroom an
 * HDR path could keep instead of discarding.
 *
 * The LUT's input is 8-bit scale and its output is clamped to 0x1F after
 * value >>= 3, so an index above 255 is exactly a saturating channel. The
 * largest index the modulation can produce is 0x1F * 0xFF >> 4 = 494, so the
 * biggest possible overshoot is 494/255 -- a little under 2x, which is the
 * modulation headroom arriving where you would expect it. */
static uint64_t mod_pixels;
static uint64_t mod_sat_pixels;   /* pixels with any channel clamped */
static uint64_t mod_sat_channels; /* channels clamped, 0..3 per pixel */
static uint32_t mod_peak;         /* largest index seen, 8-bit scale */

void GPU_NoteModulate(int idx_r, int idx_g, int idx_b)
{
   int hits = (idx_r > 255) + (idx_g > 255) + (idx_b > 255);
   int peak = idx_r;

   if (idx_g > peak) peak = idx_g;
   if (idx_b > peak) peak = idx_b;
   if (peak > (int)mod_peak)
      mod_peak = (uint32_t)peak;

   mod_pixels++;
   if (hits)
   {
      mod_sat_pixels++;
      mod_sat_channels += (uint64_t)hits;
   }

   if (!(mod_pixels & 0xFFFFFFull) && log_cb)
      log_cb(RETRO_LOG_INFO,
            "[GPU modulate] pixels=%llu saturating=%llu (%.2f%%) "
            "channels=%llu peak=%u (%.2fx)\n",
            (unsigned long long)mod_pixels,
            (unsigned long long)mod_sat_pixels,
            100.0 * (double)mod_sat_pixels / (double)mod_pixels,
            (unsigned long long)mod_sat_channels,
            mod_peak, (double)mod_peak / 255.0);
}

void GPU_GetModulateStats(uint64_t *pixels, uint64_t *sat_pixels,
      uint64_t *sat_channels, uint32_t *peak)
{
   if (pixels)       *pixels       = mod_pixels;
   if (sat_pixels)   *sat_pixels   = mod_sat_pixels;
   if (sat_channels) *sat_channels = mod_sat_channels;
   if (peak)         *peak         = mod_peak;
}
#endif

/* Raster workers share GPU.vram. Compare immutable pages only after
 * settling them, so the raster hot paths need no snapshot bookkeeping.
 * The page tables and the page pool are made when managed states are
 * enabled and on a resolution change, so saving and loading allocate
 * nothing. */
#define SW_VRAM_PAGE_WORDS 8192
#define SW_VRAM_SNAPSHOT_SLOTS 16
#define SW_VRAM_POOL_BUDGET ((size_t)256 << 20)

struct sw_vram_page
{
   unsigned refs;
   uint16_t words[SW_VRAM_PAGE_WORDS];
};

struct sw_vram_snapshot
{
   struct sw_vram_page **pages;
   size_t count;
   uint32_t generation;
};

static const uint16_t sw_vram_zero[SW_VRAM_PAGE_WORDS];
static struct sw_vram_snapshot sw_vram_states[SW_VRAM_SNAPSHOT_SLOTS];
static struct sw_vram_page **sw_vram_tables;
static struct page_pool sw_vram_pool;
static size_t sw_vram_count;
static unsigned sw_vram_latest;
static bool sw_vram_wanted;

/* Native rows written since VRAM last matched the latest capture, kept by
 * the emulation thread per command: primitives are clipped to the drawing
 * area, so a draw marks that area's rows once it changes or a capture is
 * taken, and fills, copies and CPU uploads mark their own rectangles. A
 * capture compares and copies only the pages over these rows; a restore
 * copies only these and the pages its capture does not share. */
static uint8_t sw_vram_rows[512];
static bool sw_vram_draw_dirty;
/* BEETLE_SW_VRAM_VERIFY=1 (tools/glhost/sw_vram_verify.sh): every page a
 * capture leaves unexamined, and all of VRAM after a restore, is checked
 * against its capture; a mismatch is a write the rows missed. */
static int sw_vram_verify = -1;

extern retro_log_printf_t log_cb;

static void sw_vram_mismatch(const char *what, size_t page)
{
   if (log_cb)
      log_cb(RETRO_LOG_ERROR, "[sw_vram] %s: page %u differs from its capture\n",
            what, (unsigned)page);
}

/* A renderer that keeps a copy of this VRAM (the Direct3D 9 one, which
 * samples and shows what the software rasterizer drew) asks which rows
 * were written since it last asked: GPU_WatchRows, GPU_TakeWrittenRows.
 * The rows are noted where the snapshots' are, as each command is decoded
 * on the emulation thread. */
static bool    gpu_rows_watched;
static gpu_command_watch_t gpu_command_watch;
gpu_polygon_watch_t gpu_polygon_watch;
static uint16_t *gpu_uploads_kept;
static unsigned  gpu_uploads_missing;
/* Bits that were not in the last transfer's words where they went */
static uint16_t  gpu_uploads_changed;
static uint8_t gpu_rows_written[512];
static bool    gpu_rows_any;
/* A CPU to VRAM transfer whose words are still coming in, or came in
 * since the rows were last taken: its rows count as written until a take
 * finds it over. */
static bool     gpu_rows_transfer;
static unsigned gpu_rows_transfer_y, gpu_rows_transfer_h;

static void sw_vram_mark(unsigned y, unsigned h)
{
   if (gpu_rows_watched)
   {
      gpu_rows_any = true;
      if (h >= 512)
         memset(gpu_rows_written, 1, sizeof(gpu_rows_written));
      else
      {
         unsigned yy = y, hh = h;
         while (hh--)
            gpu_rows_written[yy++ & 511] = 1;
      }
   }
   if (h >= 512)
   {
      memset(sw_vram_rows, 1, sizeof(sw_vram_rows));
      return;
   }
   while (h--)
      sw_vram_rows[y++ & 511] = 1;
}

/* Rows past 511 wrap, as the rasterizers' do. */
static void sw_vram_mark_draw(const PS_GPU *g)
{
   if (!sw_vram_draw_dirty)
      return;
   if (g->ClipY1 >= g->ClipY0)
      sw_vram_mark(g->ClipY0, g->ClipY1 - g->ClipY0 + 1);
   sw_vram_draw_dirty = false;
}

#if defined(__GNUC__)
/* (out of line in every caller, the picture code's being there or not) */
static void sw_vram_note(const PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *cb) __attribute__((noinline));
#endif
static void sw_vram_note(const PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *cb)
{
   unsigned h;
   if (gpu_command_watch && (cont || (cc >= 0x20 && cc <= 0xBF) || cc == 0x02))
      gpu_command_watch(g, cc, cont, cb);
   if (cont || (cc >= 0x20 && cc <= 0x7F))
      sw_vram_draw_dirty = true;
   else if (cc == 0x02)
      sw_vram_mark((cb[1] >> 16) & 511, (cb[2] >> 16) & 0x1FF);
   else if (cc >= 0x80 && cc <= 0x9F)
   {
      h = (cb[3] >> 16) & 0x1FF;
      sw_vram_mark((cb[2] >> 16) & 511, h ? h : 512);
   }
   else if (cc >= 0xA0 && cc <= 0xBF)
   {
      h = (cb[2] >> 16) & 0x1FF;
      sw_vram_mark((cb[1] >> 16) & 511, h ? h : 512);
      gpu_uploads_missing = h ? h : 512;
      gpu_uploads_missing *= (cb[2] & 0x3FF) ? (cb[2] & 0x3FF) : 1024;
      gpu_uploads_changed = 0;
      gpu_rows_transfer   = gpu_rows_watched;
      gpu_rows_transfer_y = (cb[1] >> 16) & 511;
      gpu_rows_transfer_h = h ? h : 512;
   }
   else if (cc == 0xE3 || cc == 0xE4)
      sw_vram_mark_draw(g);
}

/* VRAM matches a capture again. A CPU upload still under way goes on
 * writing its rectangle, which stays marked. */
static void sw_vram_rows_clear(void)
{
   memset(sw_vram_rows, 0, sizeof(sw_vram_rows));
   if (GPU.InCmd == INCMD_FBWRITE)
      sw_vram_mark(GPU.FBRW_Y & 511, GPU.FBRW_H);
}

/* Whether page i lies over a marked row. */
static bool sw_vram_page_marked(size_t i)
{
   const unsigned stride = GPU.native_row_stride;
   const unsigned begin = (unsigned)i * SW_VRAM_PAGE_WORDS;
   unsigned r0 = begin / stride;
   const unsigned r1 = (begin + SW_VRAM_PAGE_WORDS - 1) / stride;
   for (; r0 <= r1; r0++)
      if (sw_vram_rows[r0])
         return true;
   return false;
}

static void sw_vram_snapshot_free(struct sw_vram_snapshot *state)
{
   size_t i;
   for (i = 0; i < state->count; i++)
   {
      struct sw_vram_page *page = state->pages[i];
      if (page && !--page->refs)
         page_pool_put(&sw_vram_pool, page);
   }
   state->count      = 0;
   state->generation = 0;
}

static void sw_vram_snapshots_reserve(void)
{
   size_t pool;
   unsigned i;
   for (i = 0; i < SW_VRAM_SNAPSHOT_SLOTS; i++)
      sw_vram_snapshot_free(&sw_vram_states[i]);
   free(sw_vram_tables);
   sw_vram_tables = NULL;
   sw_vram_count  = 0;
   page_pool_deinit(&sw_vram_pool);
   memset(sw_vram_rows, 1, sizeof(sw_vram_rows));
   sw_vram_draw_dirty = false;
   if (sw_vram_verify < 0)
   {
      const char *e  = getenv("BEETLE_SW_VRAM_VERIFY");
      sw_vram_verify = (e && *e && *e != '0') ? 1 : 0;
   }
   if (!sw_vram_wanted || !GPU.vram || GPU.upscale_factor == 1)
      return;

   sw_vram_count = 512u * GPU.native_row_stride / SW_VRAM_PAGE_WORDS;
   pool = 4 * sw_vram_count;
   if (pool > SW_VRAM_POOL_BUDGET / sizeof(struct sw_vram_page))
      pool = SW_VRAM_POOL_BUDGET / sizeof(struct sw_vram_page);
   sw_vram_tables = (struct sw_vram_page **)malloc(
         SW_VRAM_SNAPSHOT_SLOTS * sw_vram_count * sizeof(*sw_vram_tables));
   if (!sw_vram_tables || !page_pool_init(&sw_vram_pool,
            sizeof(struct sw_vram_page), pool))
   {
      free(sw_vram_tables);
      sw_vram_tables = NULL;
      sw_vram_count  = 0;
      page_pool_deinit(&sw_vram_pool);
      return;
   }
   for (i = 0; i < SW_VRAM_SNAPSHOT_SLOTS; i++)
      sw_vram_states[i].pages = sw_vram_tables + i * sw_vram_count;
}

void GPU_SoftwareSnapshotEnable(bool on)
{
   if (on == sw_vram_wanted && (!on || sw_vram_tables || GPU.upscale_factor == 1))
      return;
   sw_vram_wanted = on;
   sw_vram_snapshots_reserve();
}

bool GPU_SoftwareSnapshotSave(uint32_t *slot, uint32_t *gen)
{
   static uint32_t generation;
   struct sw_vram_snapshot *latest = &sw_vram_states[sw_vram_latest];
   struct sw_vram_snapshot *next;
   size_t i;
   unsigned dest;

   if (!sw_vram_tables || !GPU.vram || GPU.upscale_factor == 1)
      return false;
   /* A released latest capture stays the comparison for the next save.
    * When its slot is the only free one it is dropped and this save
    * captures in full. */
   for (dest = 0; dest < SW_VRAM_SNAPSHOT_SLOTS; dest++)
      if (!sw_vram_states[dest].generation && dest != sw_vram_latest)
         break;
   if (dest == SW_VRAM_SNAPSHOT_SLOTS)
   {
      if (latest->generation)
         return false;
      sw_vram_snapshot_free(latest);
      dest = sw_vram_latest;
   }

   gpu_thread_settle();
   sw_vram_mark_draw(&GPU);
   next = &sw_vram_states[dest];
   sw_vram_snapshot_free(next);

   for (i = 0; i < sw_vram_count; i++)
   {
      const uint16_t *words = GPU.vram + i * SW_VRAM_PAGE_WORDS;
      struct sw_vram_page *page = latest->count ? latest->pages[i] : NULL;
      /* Unmarked, the page still holds what the latest capture took. */
      if (latest->count && !sw_vram_page_marked(i))
      {
         if (sw_vram_verify && memcmp(words, page ? page->words : sw_vram_zero,
                  sizeof(sw_vram_zero)))
            sw_vram_mismatch("capture", i);
      }
      else if (!page || memcmp(words, page->words, sizeof(sw_vram_zero)))
      {
         page = NULL;
         if (memcmp(words, sw_vram_zero, sizeof(sw_vram_zero)))
         {
            page = (struct sw_vram_page *)page_pool_get(&sw_vram_pool);
            if (!page)
               goto failed;
            page->refs = 0;
            memcpy(page->words, words, sizeof(page->words));
         }
      }
      if (page)
         page->refs++;
      next->pages[i] = page;
   }
   next->count = sw_vram_count;
   sw_vram_rows_clear();

   if (latest != next && !latest->generation)
      sw_vram_snapshot_free(latest);
   if (++generation == 0)
      generation++;
   next->generation = generation;
   sw_vram_latest = dest;
   *slot = dest;
   *gen = generation;
   return true;

failed:
   next->count = i;
   sw_vram_snapshot_free(next);
   if (latest != next && !latest->generation)
      sw_vram_snapshot_free(latest);
   return false;
}

bool GPU_SoftwareSnapshotValid(uint32_t slot, uint32_t gen)
{
   return slot < SW_VRAM_SNAPSHOT_SLOTS && gen &&
         sw_vram_states[slot].generation == gen;
}

bool GPU_SoftwareSnapshotRestore(uint32_t slot, uint32_t gen)
{
   const struct sw_vram_snapshot *state;
   struct sw_vram_snapshot *latest;
   size_t i;
   if (!GPU_SoftwareSnapshotValid(slot, gen))
      return false;

   /* The GPU state loader already settled the workers. The next batch
    * picks up the restored contents through the same VRAM pointer. */
   state  = &sw_vram_states[slot];
   latest = &sw_vram_states[sw_vram_latest];
   sw_vram_mark_draw(&GPU);
   /* VRAM is the latest capture plus the marked rows: only those and the
    * pages this capture holds differently can differ, and of those only
    * the ones that do are written. */
   for (i = 0; i < state->count; i++)
   {
      uint16_t *dest = GPU.vram + i * SW_VRAM_PAGE_WORDS;
      const struct sw_vram_page *page = state->pages[i];
      const uint16_t *words = page ? page->words : sw_vram_zero;
      if (latest->count && latest->pages[i] == page &&
          !sw_vram_page_marked(i))
         continue;
      if (memcmp(dest, words, sizeof(sw_vram_zero)))
         memcpy(dest, words, sizeof(sw_vram_zero));
   }
   if (sw_vram_verify)
      for (i = 0; i < state->count; i++)
         if (memcmp(GPU.vram + i * SW_VRAM_PAGE_WORDS, state->pages[i]
                  ? state->pages[i]->words : sw_vram_zero, sizeof(sw_vram_zero)))
            sw_vram_mismatch("restore", i);
   /* VRAM now is this capture: it becomes the comparison. */
   if (slot != sw_vram_latest && !latest->generation)
      sw_vram_snapshot_free(latest);
   sw_vram_latest = slot;
   sw_vram_rows_clear();
   return true;
}

void GPU_SoftwareSnapshotRelease(uint32_t slot, uint32_t gen)
{
   if (!GPU_SoftwareSnapshotValid(slot, gen))
      return;
   if (slot == sw_vram_latest)
      sw_vram_states[slot].generation = 0;
   else
      sw_vram_snapshot_free(&sw_vram_states[slot]);
}

/* Allocate the GPU framebuffer at the requested scale. Returns
 * NULL on allocation failure. Was previously `new uint16_t[size]`,
 * which under -fno-exceptions either aborts (libstdc++) or returns
 * NULL but leaves the global new-handler unspecified. malloc + an
 * explicit NULL check is portable and matches the audit-pass error
 * regime (no exceptions, callers propagate failure via return codes). */
static uint16_t *VRAM_Alloc(uint8_t upscale_factor)
{
   unsigned width  = 1024u * upscale_factor;
   unsigned height =  512u * upscale_factor;
   size_t   bytes  = (size_t)width * height * sizeof(uint16_t);
   uint16_t *vram  = (uint16_t *)malloc(bytes);

   if (!vram)
      return NULL;

   memset(vram, 0, bytes);
   return vram;
}

bool GPU_Init(bool pal_clock_and_tv,
      int sls, int sle, uint8_t upscale_factor)
{
   int i;
   int x, y, v;

   GPU.vram = VRAM_Alloc(upscale_factor);
   if (!GPU.vram)
      return false;

   GPU.HardwarePALType = pal_clock_and_tv;
#ifdef GPU_TABLE_RUNTIME
   gpu_has_table = (cpu_features_get() & RETRO_SIMD_SSSE3) != 0;
#endif
#ifdef GPU_WIDE_SPANS
   gpu_has_wide  = (cpu_features_get() & RETRO_SIMD_AVX2) != 0;
#endif

   for(y = 0; y < 4; y++)
   {
      for(x = 0; x < 4; x++)
      {
         for(v = 0; v < 512; v++)
         {
            int value = v;

            value += dither_table[y][x];

            value >>= 3;

            if(value < 0)
               value = 0;

            if(value > 0x1F)
               value = 0x1F;

            GPU.DitherLUT[y][v][x] = value;
         }
      }
   }

   GPU_RecalcClockRatio();

   memset(GPU.RGB8SAT_Under, 0, sizeof(GPU.RGB8SAT_Under));

   for(i = 0; i < 256; i++)
      GPU.RGB8SAT[i] = i;

   memset(GPU.RGB8SAT_Over, 0xFF, sizeof(GPU.RGB8SAT_Over));

   GPU.LineVisFirst = sls;
   GPU.LineVisLast = sle;

   GPU.display_possibly_dirty = false;
   GPU.display_change_count = 0;

   GPU.role = GPU_ROLE_INLINE;
   GPU_set_upscale_factor(upscale_factor);
   GPU.dither_scale = 0;
   GPU_set_dither_scale(1);
   state_vram_1x_fit();

   GPU.killQuadPart = 0;

   return true;
}

/* ---- The console's own time ------------------------------------------
 *
 * With a Patch Manager patch that keeps the console's time
 * (PATCH_MANAGER_STOCK_TIME) the GPU scans out faster than the console's
 * (GPU_RecalcClockRatio: so many pictures in so many of the console's
 * fields), and what the program sees of the display's timing is not that
 * scan's but the console's own, kept here: a second count of lines and
 * fields on the console's GPU clock, started from the GPU's own while
 * both run alike. The vertical blank's interrupt, the root counters'
 * horizontal and vertical blanks and dot clock, and GPUSTAT's line and
 * field bits come from it; pictures and the frame's end from the scan.
 * Only GPU_UpdateIntStock, the update a disc with patches runs, looks at
 * it. */
static struct
{
   uint64_t clocks;      /* its clocks not yet counted, 16.16 */
   int32_t  ratio;       /* the console's GPU clock, as GPUClockRatio */
   int32_t  line_clocks; /* as LineClockCounter */
   uint32_t dot_clocks;  /* as DotClockCounter */
   uint32_t scanline;
   uint32_t lines;       /* as LinesPerField */
   uint32_t y_offset;    /* as DisplayFB_CurYOffset */
   uint32_t line_y;      /* as DisplayFB_CurLineYReadout */
   int32_t  pend;        /* system clocks its side has not been given */
   int32_t  left;        /* system clocks to its next event */
   int32_t  end_ts;      /* where the part of its line ends, as of its last
                          * event: a timestamp */
   int32_t  dma_carry;   /* system clocks the DMA was not given at a run's
                          * end (DMA_UpdateLanes) */
   bool     zero;        /* its scanline 0 has come since its frame's end */
   uint8_t  line_phase;
   uint8_t  phase_change;
   uint8_t  field;
   uint8_t  readout;     /* as field_ram_readout */
   bool     in_vblank;
   bool     on;
} gpu_stock;

/* The lines the scan has shown of a present that began in the console's
 * own vertical blank, while that blank lasts: the console's beam has not
 * reached them, so a display start the program sets in that blank is the
 * one they show (gpu_stock_rescan) */
typedef struct
{
   int32_t  dest_line;
   uint32_t y;
   int32_t  udx_start;
   int32_t  udx_end;
   uint32_t udmw;
   int32_t  ufb_x;
} gpu_stock_line_t;

static gpu_stock_line_t gpu_stock_line[GPU_DEST_LINE_MAX];
static unsigned         gpu_stock_nlines;
static bool             gpu_stock_line_blank; /* the present began in it */
/* The display start when the console's vertical blank began: what the
 * rest of a present that began before it shows, the console having shown
 * its field by then (a display start set in the blank is the next
 * field's) */
static bool             gpu_stock_latched;
static uint32_t         gpu_stock_latch_x;
static uint32_t         gpu_stock_latch_y;
/* The rows that rest shows, as VRAM had them when the console's vertical
 * blank began: the program draws its next picture into the buffer the
 * field showed as soon as it has set the new display start, and the
 * console's beam is past that buffer by then. Rows snap_y0 on, snap_rows
 * of them, whole (1024 pixels at snap_up) */
static uint16_t        *gpu_stock_snap;
static size_t           gpu_stock_snap_cap;   /* in pixels */
static uint32_t         gpu_stock_snap_y0;
static uint32_t         gpu_stock_snap_rows;  /* 0: none taken */
static uint8_t          gpu_stock_snap_up;
static size_t           gpu_stock_snap_end;   /* the GPU thread's record that
                                               * has the last of them there */
static void gpu_stock_rescan(uint32_t was_x, uint32_t was_y);
static void gpu_stock_snap_take(void);

void GPU_SetStockTime(bool on)
{
   if (on == gpu_stock.on)
      return;
   /* every update is the one that keeps it from here: none skipped */
   PSX_WakeVirtual(false);
   GPU_Unlazy();
   gpu_stock.on = on;
   if (on)
   {
      gpu_stock.pend         = 0;
      gpu_stock.left         = 0;
      /* (a run begins, in GPU_StartFrame next: this is its last one's) */
      gpu_stock.zero         = false;
      gpu_stock.clocks       = GPU.GPUClockCounter;
      gpu_stock.line_clocks  = GPU.LineClockCounter;
      gpu_stock.dot_clocks   = GPU.DotClockCounter;
      gpu_stock.line_phase   = GPU.LinePhase;
      gpu_stock.phase_change = GPU.PhaseChange;
      gpu_stock.field        = GPU.field;
      gpu_stock.readout      = GPU.field_ram_readout;
      gpu_stock.in_vblank    = GPU.InVBlank;
      gpu_stock.scanline     = GPU.scanline;
      gpu_stock.lines        = GPU.LinesPerField;
      gpu_stock.y_offset     = GPU.DisplayFB_CurYOffset;
      gpu_stock.line_y       = GPU.DisplayFB_CurLineYReadout;
      return;
   }
   /* the scan goes on from the console's own line and field, at the
    * console's rate again */
   GPU.GPUClockCounter           = gpu_stock.clocks;
   GPU.LineClockCounter          = gpu_stock.line_clocks;
   GPU.DotClockCounter           = gpu_stock.dot_clocks;
   GPU.LinePhase                 = gpu_stock.line_phase;
   GPU.PhaseChange               = gpu_stock.phase_change;
   GPU.field                     = gpu_stock.field;
   GPU.field_ram_readout         = gpu_stock.readout;
   GPU.InVBlank                  = gpu_stock.in_vblank;
   GPU.scanline                  = gpu_stock.scanline;
   GPU.LinesPerField             = gpu_stock.lines;
   GPU.DisplayFB_CurYOffset      = gpu_stock.y_offset;
   GPU.DisplayFB_CurLineYReadout = gpu_stock.line_y;
}

bool GPU_StockTime(void)
{
   return gpu_stock.on;
}

unsigned GPU_DrawField(const PS_GPU *g)
{
   if (g != &GPU)
      return g->field_ram_readout;
   if (gpu_stock.on)
      return gpu_stock.in_vblank ? 0 : gpu_stock.readout;
   return GPU.InVBlank ? 0 : GPU.field_ram_readout;
}

/* The scan and the console's own time are one at a console's frame end
 * (PSX_StockFrameEnd) where a state or another setting has left the
 * scan's frame ends off the console's present grid. On the grid the scan
 * is at the console's line at one console frame end of every grid fields
 * (the fields of a setting's presents, made least; none where the scan
 * has a rate of its own): only where it is at none of grid such frame
 * ends in a row is it made the console's */
static unsigned gpu_stock_grid;
static unsigned gpu_stock_reanchor;

void GPU_SetStockGrid(unsigned fields)
{
   gpu_stock_grid = fields;
}

void GPU_StockReanchor(void)
{
   gpu_stock_reanchor = gpu_stock.on ? gpu_stock_grid : 0;
}

bool GPU_StockReanchorNow(void)
{
   if (!gpu_stock_reanchor)
      return false;
   if (!gpu_stock.on || gpu_stock.pend
         || (GPU.scanline == gpu_stock.scanline
            && GPU.field == gpu_stock.field))
   {
      gpu_stock_reanchor = 0;
      return false;
   }
   if (--gpu_stock_reanchor)
      return false;
   GPU.GPUClockCounter           = gpu_stock.clocks;
   GPU.LineClockCounter          = gpu_stock.line_clocks;
   GPU.DotClockCounter           = gpu_stock.dot_clocks;
   GPU.LinePhase                 = gpu_stock.line_phase;
   GPU.PhaseChange               = gpu_stock.phase_change;
   GPU.field                     = gpu_stock.field;
   GPU.field_ram_readout         = gpu_stock.readout;
   GPU.InVBlank                  = gpu_stock.in_vblank;
   GPU.scanline                  = gpu_stock.scanline;
   GPU.LinesPerField             = gpu_stock.lines;
   GPU.DisplayFB_CurYOffset      = gpu_stock.y_offset;
   GPU.DisplayFB_CurLineYReadout = gpu_stock.line_y;
   return true;
}

/* The console's own frame has ended: its run would end here, with every
 * device brought to the processor's time and the GPU's event made from
 * there. The processor's loop does the same where it next stands
 * (PSX_StockFrameEnd), the GPU's event the console's own this once */
bool GPU_StockFrameEnd;

void GPU_StockEventNow(void)
{
   gpu_stock.left   = 0;
   gpu_stock.end_ts = GPU.lastts;
}

/* Its event after the last of a row that begins at 'first' and is over
 * before 'end' */
static INLINE int32_t gpu_stock_event_after(int32_t first, int32_t end)
{
   int32_t ts = first;

   if (end > first)
      ts += (end - first + EventCycles - 1) / EventCycles * EventCycles;
   return ts < gpu_stock.end_ts ? ts : gpu_stock.end_ts;
}

/* While the event is virtual: its next one is after the grid point the
 * row has come to */
static INLINE void gpu_stock_sync_left(void)
{
   gpu_stock.left = gpu_stock_event_after(GPU.idle_last + EventCycles, 0)
      - GPU.lastts;
}

int32_t *GPU_StockDMACarry(void)
{
   return &gpu_stock.dma_carry;
}

bool GPU_ScanOnly(const int32_t event_time)
{
   if (!gpu_stock.on)
      return false;
   /* (the events up to the end of a row have not been run yet) */
   if (GPU.idle_virtual)
      return event_time >= GPU.idle_line_end
         && gpu_stock_event_after(GPU.idle_last, GPU.idle_line_end)
            > event_time;
   if (GPU.lazy)
      return event_time >= GPU.part_end
         && gpu_stock_event_after(GPU.lastts + gpu_stock.left, GPU.part_end)
            > event_time;
   return gpu_stock.left - (event_time - GPU.lastts) > 0;
}

/* Where its line is, from the start of its sync on, by the clocks left of
 * the part it is in, and how many it is from there to an end of what the
 * display's range leaves blank */
static INLINE int32_t gpu_line_x(unsigned phase, int32_t clocks)
{
   if ((GPU.DisplayMode & DISP_PAL) && fast_pal)
      clocks = clocks * 5994 / 5000;
   if (phase)
      return 200 - clocks;
   return ((GPU.DisplayMode & DISP_PAL) ? 3405 : 3412) - clocks;
}

static INLINE bool gpu_x_blank(const int32_t x)
{
   return x < (int32_t)GPU.HorizStart || x >= (int32_t)GPU.HorizEnd;
}

static int32_t gpu_to_blank_end(unsigned phase, int32_t clocks)
{
   const int32_t x = gpu_line_x(phase, clocks);
   int32_t to      = clocks;

   if (x < (int32_t)GPU.HorizStart)
      to = (int32_t)GPU.HorizStart - x;
   else if (x < (int32_t)GPU.HorizEnd)
      to = (int32_t)GPU.HorizEnd - x;
   if ((GPU.DisplayMode & DISP_PAL) && fast_pal)
      to = (to * 5000 + 5993) / 5994;
   return to < clocks ? to : clocks;
}

/* As of its last update */
bool GPU_InHBlank(void)
{
   return gpu_x_blank(gpu_stock.on
         ? gpu_line_x(gpu_stock.line_phase, gpu_stock.line_clocks)
         : gpu_line_x(GPU.LinePhase, GPU.LineClockCounter));
}

static void gpu_blank_end(const int32_t sys_timestamp)
{
   PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));
   TIMER_SetHBlank(GPU_InHBlank());
   PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));
}

/* A part of its line ends: as GPU_UpdateInt's */
static void gpu_stock_line_end(const int32_t sys_timestamp)
{
   PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));
   gpu_stock.line_phase = (gpu_stock.line_phase + 1) & 1;
   if (gpu_stock.line_phase)
   {
      TIMER_SetHRetrace(true);
      if ((GPU.DisplayMode & DISP_PAL) && fast_pal)
         gpu_stock.line_clocks = (200 * 50) / 59.94;
      else
         gpu_stock.line_clocks = 200;
      TIMER_ClockHRetrace();
   }
   else
   {
      uint32_t yoffset, vert_end;

      TIMER_SetHRetrace(false);
      if (GPU.DisplayMode & DISP_PAL)
      {
         if (fast_pal)
            gpu_stock.line_clocks = ((3405 - 200) * 50) / 59.94;
         else
            gpu_stock.line_clocks = 3405 - 200;
      }
      else
         gpu_stock.line_clocks = 3412 + gpu_stock.phase_change - 200;

      gpu_stock.scanline     = (gpu_stock.scanline + 1) % gpu_stock.lines;
      vert_end               = GPU.VertEnd < gpu_stock.lines ? GPU.VertEnd : 0;
      gpu_stock.phase_change = !gpu_stock.phase_change;
      gpu_stock.dot_clocks   = 0;

      /* its frame's end, where the console's run ends (GPU_UpdateInt's
       * three places) */
      if (gpu_stock.zero
            && (   (gpu_stock.scanline == ((GPU.DisplayMode & DISP_PAL) ? 308u : 256u)
                  && GPU.VertEnd <= gpu_stock.scanline)
                || gpu_stock.scanline == gpu_stock.lines - 1))
      {
         gpu_stock.zero     = false;
         GPU_StockFrameEnd  = true;
         /* the processor stops at once, as it does at the console's
          * run end (PSX_RequestMLExit), also where a device's read or
          * write ran this event */
         PSX_StopNow();
      }
      if (gpu_stock.scanline == gpu_stock.lines - 1)
         gpu_stock.field = (GPU.DisplayMode & DISP_INTERLACED)
            ? !gpu_stock.field : 0;
      if (gpu_stock.scanline == 0)
      {
         gpu_stock.zero = true;
         if (GPU.DisplayMode & DISP_INTERLACED)
            gpu_stock.lines = ((GPU.DisplayMode & DISP_PAL) ? 313 : 263)
               - gpu_stock.field;
         else
         {
            gpu_stock.field = 0;
            gpu_stock.lines = (GPU.DisplayMode & DISP_PAL) ? 314 : 263;
         }
      }
      if (gpu_stock.scanline == vert_end && !gpu_stock.in_vblank)
      {
         if (gpu_stock.zero
               && gpu_stock.scanline >= ((GPU.DisplayMode & DISP_PAL) ? 260u : 232u))
         {
            gpu_stock.zero    = false;
            GPU_StockFrameEnd = true;
            PSX_StopNow();
         }
         gpu_stock.in_vblank = true;
         gpu_stock.y_offset  = 0;
         gpu_stock_latched   = true;
         gpu_stock_latch_x   = GPU.DisplayFB_XStart;
         gpu_stock_latch_y   = GPU.DisplayFB_YStart;
         gpu_stock_snap_take();
         gpu_stock.readout   = (GPU.DisplayMode & 0x24) == 0x24
            ? !gpu_stock.field : 0;
      }
      if (gpu_stock.scanline == GPU.VertStart && gpu_stock.in_vblank)
      {
         gpu_stock.in_vblank = false;
         gpu_stock_nlines    = 0;
      }

      IRQ_Assert(IRQ_VBLANK, gpu_stock.in_vblank);
      TIMER_SetVBlank(gpu_stock.in_vblank);

      yoffset = gpu_stock.y_offset;
      if ((GPU.DisplayMode & 0x24) == 0x24)
         yoffset = (gpu_stock.y_offset << 1)
            + (gpu_stock.in_vblank ? 0 : gpu_stock.readout);
      gpu_stock.line_y = (GPU.DisplayFB_YStart + yoffset) & 0x1FF;
      if (!gpu_stock.in_vblank)
         gpu_stock.y_offset = (gpu_stock.y_offset + 1) & 0x1FF;
   }
   PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));
}

/* The time that passed, on the console's clock */
static void gpu_stock_advance(const int32_t sys_timestamp, int32_t sys_clocks)
{
   int32_t clocks;

   gpu_stock.clocks += (uint64_t)sys_clocks * gpu_stock.ratio;
   clocks            = (int32_t)(gpu_stock.clocks >> 16);
   gpu_stock.clocks -= (uint64_t)clocks << 16;
   while (clocks > 0)
   {
      const unsigned width = (GPU.DisplayMode & 0x40) ? 4
         : (GPU.DisplayMode & 0x3);
      uint32_t dots;
      int32_t chunk = clocks;

      if (chunk > gpu_stock.line_clocks)
         chunk = gpu_stock.line_clocks;
      if (TIMER_HBlankSeen())
      {
         const int32_t to = gpu_to_blank_end(gpu_stock.line_phase,
               gpu_stock.line_clocks);
         if (chunk > to)
            chunk = to;
      }
      clocks                -= chunk;
      gpu_stock.line_clocks -= chunk;
      gpu_stock.dot_clocks  += chunk;
      dots                   = gpu_dots(gpu_stock.dot_clocks, width);
      gpu_stock.dot_clocks  -= dots * gpu_dot_ratios[width];
      TIMER_AddDotClocks(dots);
      if (!gpu_stock.line_clocks)
         gpu_stock_line_end(sys_timestamp);
      if (TIMER_HBlankSeen())
         gpu_blank_end(sys_timestamp);
   }
}

/* The system clocks to the end of the part of its line it is in */
static int32_t gpu_stock_next(void)
{
   int64_t left = ((int64_t)(TIMER_HBlankSeen()
            ? gpu_to_blank_end(gpu_stock.line_phase, gpu_stock.line_clocks)
            : gpu_stock.line_clocks) << 16)
         - (int64_t)gpu_stock.clocks + gpu_stock.ratio - 1;

   if (left >= 0 && left <= 0xFFFFFFFF && gpu_stock.ratio > 0)
   {
      static gpu_divide_t clock;
      left = gpu_divided(&clock, (uint32_t)left, (uint32_t)gpu_stock.ratio);
   }
   else
      left = left / gpu_stock.ratio;
   return left < 1 ? 1 : (int32_t)left;
}

void GPU_RecalcClockRatio(void) {
   if(GPU.HardwarePALType == false)  /* NTSC clock */
      GPU.GPUClockRatio = 103896; /* 65536 * 53693181.818 / (44100 * 768) */
   else  /* PAL clock */
      GPU.GPUClockRatio = 102948; /* 65536 * 53203425 / (44100 * 768) */

   /* The console's own clock, for its own time */
   gpu_stock.ratio = GPU.GPUClockRatio;
   overclock_cpu_to_device(&gpu_stock.ratio);

   /* A patch that runs the console's vertical blank faster: the GPU's
    * clock with it, so a field keeps its lines. One that keeps the
    * console's time has the scan alone go faster, by a whole ratio to the
    * console's fields */
   {
      double console = rhi_console_timing_fps();
      double rate    = patch_manager_rate(console);
      unsigned presents, fields;
      if (patch_manager_stock_time(console, &presents, &fields))
         GPU.GPUClockRatio = (uint32_t)(((uint64_t)GPU.GPUClockRatio
                  * presents + fields / 2) / fields);
      else if (rate != console)
         GPU.GPUClockRatio = (uint32_t)(GPU.GPUClockRatio * rate / console
               + 0.5);
   }

   overclock_cpu_to_device(&GPU.GPUClockRatio);
   GPU_Unlazy();
}

void GPU_Destroy(void)
{
   gpu_thread_stop();
   sw_vram_wanted = false;
   sw_vram_snapshots_reserve();
   free(GPU.vram);
   GPU.vram = NULL;
   free(state_vram_1x);
   state_vram_1x = NULL;
   free(pm_pic.mem);
   pm_pic.mem = NULL;
   free(gpu_stock_snap);
   gpu_stock_snap      = NULL;
   gpu_stock_snap_cap  = 0;
   gpu_stock_snap_rows = 0;
}

/* Seed the new raster from native texels, optionally sampled from an old
 * upscaled image. Expand one row, then copy it into its remaining sub-rows. */
static void gpu_seed_vram(const uint16_t *source, unsigned source_scale)
{
   const unsigned scale = GPU.upscale_factor;
   const unsigned source_stride = 1024u * source_scale * source_scale;
   uint16_t *dest = GPU.vram;
   unsigned x, y, sub;

   for (y = 0; y < 512; y++)
   {
      for (x = 0; x < 1024; x++)
      {
         const uint16_t value = source[x * source_scale];
         for (sub = 0; sub < scale; sub++)
            dest[x * scale + sub] = value;
      }
      for (sub = 1; sub < scale; sub++)
         memcpy(dest + sub * GPU.vram_pitch, dest, GPU.vram_pitch * sizeof(*dest));
      dest += GPU.native_row_stride;
      source += source_stride;
   }
}

/* Allocate before negotiating the frontend geometry. Once accepted, the
 * old VRAM can be sampled directly into its replacement with no scratch. */
bool GPU_Rescale(uint8_t scale, bool (*accept_geometry)(void))
{
   const unsigned old_scale = GPU.upscale_factor;
   uint16_t *old_vram = GPU.vram;
   uint16_t *replacement = VRAM_Alloc(scale);

   if (!replacement)
      return false;
   if (!accept_geometry())
   {
      free(replacement);
      return false;
   }

   gpu_thread_settle();
   GPU.vram = replacement;
   GPU_set_upscale_factor(scale);
   state_vram_1x_fit();
   sw_vram_snapshots_reserve();
   if (pm_pic.mem)
      pm_pic_fit(true);
   gpu_seed_vram(old_vram, old_scale);
   free(old_vram);
   return true;
}

/* The part of GP1(00h) that the drawing sees, for the instance g. */
#if defined(__GNUC__)
static void SoftResetRaster(PS_GPU *g) __attribute__((noinline));
#endif
static void SoftResetRaster(PS_GPU *g)
{
   /* Rows drawn so far count against the clip being reset. */
   if ((sw_vram_tables || gpu_rows_watched) && GPU_ON_EMU_THREAD(g))
      sw_vram_mark_draw(g);
   InvalidateCache(g);
   g->InCmd = INCMD_NONE;

   g->off_u = g->off_v = 0;
   g->may_be_2d = false;

   g->TexPageX = 0;
   g->TexPageY = 0;

   g->SpriteFlip = 0;

   g->abr = 0;
   g->TexMode = 0;

   g->dtd = 0;
   g->dfe = 0;

   g->tww = 0;
   g->twh = 0;
   g->twx = 0;
   g->twy = 0;

   RecalcTexWindowStuff(g);

   g->ClipX0 = 0;
   g->ClipY0 = 0;
   g->ClipX1 = 0;
   g->ClipY1 = 0;

   g->OffsX = 0;
   g->OffsY = 0;

   g->MaskSetOR = 0;
   g->MaskEvalAND = 0;

   g->TexDisable = false;
   g->TexDisableAllowChange = false;
}

/* What a CPU to VRAM transfer still in flight has written so far, to the
 * renderer: it is sent there when it completes otherwise */
static void gpu_upload_so_far(void)
{
   const uint32_t rows = (GPU.FBRW_CurY - GPU.FBRW_Y) & 511;
   const bool     mt   = GPU.MaskEvalAND != 0;
   const bool     ms   = GPU.MaskSetOR != 0;
   if (rows)
      rhi_intf_load_image(GPU.FBRW_X, GPU.FBRW_Y, GPU.FBRW_W, rows,
            GPU.vram, 0, mt, ms);
   if (GPU.FBRW_CurX != GPU.FBRW_X)
      rhi_intf_load_image(GPU.FBRW_X, GPU.FBRW_CurY,
            (GPU.FBRW_CurX - GPU.FBRW_X) & 1023, 1, GPU.vram, 0, mt, ms);
}

/* A reset that ends a transfer leaves in VRAM what has come of it */
static void gpu_upload_cut_short(void)
{
   if (     GPU.InCmd != INCMD_FBWRITE || gpu_ov_on
         || rhi_intf_is_type() == RHI_SOFTWARE)
      return;
   gpu_thread_drain();
   gpu_upload_so_far();
}

static void GPU_SoftReset(void) /* Control command 0x00 */
{
   gpu_upload_cut_short();
   GPU.IRQPending = false;
   IRQ_Assert(IRQ_GPU, GPU.IRQPending);

   SoftResetRaster(&GPU);
   rhi_intf_invalidate_clut_cache();
   GPU.DMAControl = 0;

   if(GPU.DrawTimeAvail < 0)
      GPU.DrawTimeAvail = 0;

   FastFIFO_Flush(&GPU_BlitterFIFO);
   GPU.DataReadBufferEx = 0;

   GPU.DisplayOff = 1;
   GPU.DisplayFB_XStart = 0;
   GPU.DisplayFB_YStart = 0;

   GPU.DisplayMode = 0;
   GPU_RefreshTiming();

   GPU.HorizStart = 0x200;
   GPU.HorizEnd = 0xC00;
   GPU.crop_window = 608u | (2560u << 16);

   GPU.VertStart = 0x10;
   GPU.VertEnd = 0x100;

   rhi_intf_set_tex_window(GPU.tww, GPU.twh, GPU.twx, GPU.twy);
}

void GPU_Power(void)
{
   if (cpu_free_capable)
   {
      gpu_lane_reset();
      gpu_stock.on = false;
      GPU_PictureReset();
   }
   gpu_thread_settle();
   memset(GPU.vram, 0, 512u * GPU.native_row_stride * sizeof(*GPU.vram));
   sw_vram_mark(0, 512);

   memset(GPU.CLUT_Cache, 0, sizeof(GPU.CLUT_Cache));
   GPU.CLUT_Cache_VB = ~0U;

   memset(GPU.TexCache, 0xFF, sizeof(GPU.TexCache));
   memset(GPU.TexCacheTimingTag, 0xFF, sizeof(GPU.TexCacheTimingTag));
   GPU.last_timing_line = ~0U;

   GPU.DMAControl    = 0;
   GPU.ClipX0        = 0;
   GPU.ClipY0        = 0;
   GPU.ClipX1        = 0;
   GPU.ClipY1        = 0;

   GPU.OffsX         = 0;
   GPU.OffsY         = 0;

   GPU.dtd           = false;
   GPU.dfe           = false;

   GPU.MaskSetOR     = 0;
   GPU.MaskEvalAND   = 0;

   GPU.TexDisable            = false;
   GPU.TexDisableAllowChange = false;

   GPU.tww = 0;
   GPU.twh = 0;
   GPU.twx = 0;
   GPU.twy = 0;

   RecalcTexWindowStuff(&GPU);

   GPU.TexPageX = 0;
   GPU.TexPageY = 0;
   GPU.SpriteFlip = 0;

   GPU.abr = 0;
   GPU.TexMode = 0;

   FastFIFO_Flush(&GPU_BlitterFIFO);

   GPU.DataReadBuffer = 0; /* Don't reset in SoftReset() */
   GPU.DataReadBufferEx = 0;
   GPU.InCmd = INCMD_NONE;
   GPU.InCmd_CC = 0;
   /* Clear pending-quad state; GPU_SoftReset() clears UV corrections. */
   GPU.InQuad_clut = 0;
   GPU.InQuad_invalidW = false;
   GPU.InQuad_projection = 0;
   GPU.killQuadPart = 0;
   memset(GPU.InQuad_F3Vertices, 0, sizeof(GPU.InQuad_F3Vertices));
   memset(&GPU.InPLine_PrevPoint, 0, sizeof(GPU.InPLine_PrevPoint));

   GPU.FBRW_X = 0;
   GPU.FBRW_Y = 0;
   GPU.FBRW_W = 0;
   GPU.FBRW_H = 0;
   GPU.FBRW_CurY = 0;
   GPU.FBRW_CurX = 0;

   GPU.DisplayMode = 0;
   GPU.DisplayOff = 1;
   GPU.DisplayFB_XStart = 0;
   GPU.DisplayFB_YStart = 0;

   GPU.HorizStart = 0;
   GPU.HorizEnd = 0;
   GPU.crop_window = 608u | (2560u << 16);

   GPU.VertStart = 0;
   GPU.VertEnd = 0;

   /* */
   /* */
   /* */
   GPU.DisplayFB_CurYOffset = 0;
   GPU.DisplayFB_CurLineYReadout = 0;
   GPU.InVBlank = true;

   /* TODO: factor out in a separate function. */
   GPU.LinesPerField = 263;

   /* */
   /* */
   /* */
   GPU.scanline = 0;
   GPU.field = 0;
   GPU.field_ram_readout = 0;
   GPU.PhaseChange = 0;

   /* */
   /* */
   /* */
   GPU.DotClockCounter = 0;
   GPU.GPUClockCounter = 0;
   GPU.LineClockCounter = 3412 - 200;
   GPU.LinePhase = 0;

   GPU.DrawTimeAvail = 0;

   GPU.lastts = 0;
   GPU.idle_virtual = false;
   GPU.idle_last = 0;
   GPU.idle_line_end = 0;
   GPU.seen_ts = 0;
   GPU.part_end = 0;
   GPU.seen_known = false;
   GPU.lazy = false;
   GPU.idle_write_seen = false;
   GPU.idle_streak = 0;

   GPU_SoftReset();

   IRQ_Assert(IRQ_VBLANK, GPU.InVBlank);
   TIMER_SetVBlank(GPU.InVBlank);
}

void GPU_ResetTS(void)
{
   /* Called right after a ForceEventUpdates() that set lastts to the
    * rebase point, so lastts is the amount every timestamp loses. */
   GPU.idle_last -= GPU.lastts;
   GPU.idle_line_end -= GPU.lastts;
   GPU.seen_ts -= GPU.lastts;
   GPU.part_end -= GPU.lastts;
   gpu_stock.end_ts -= GPU.lastts;
   GPU.lastts = 0;
}



/* A word of a CPU to VRAM transfer, before it is written (GPU_KeepUploads) */
static void gpu_keep_upload_word(uint32_t word)
{
   uint32_t  x    = GPU.FBRW_CurX, y = GPU.FBRW_CurY;
   uint16_t *kept = &gpu_uploads_kept[(y & 511) * 1024 + (x & 1023)];
   gpu_uploads_changed |= *kept ^ (uint16_t)word;
   *kept = (uint16_t)word;
   if (gpu_uploads_missing <= 1)
   {
      gpu_uploads_missing = 0;
      return;
   }
   gpu_uploads_missing -= 2;
   if (++x == GPU.FBRW_X + GPU.FBRW_W)
   {
      x = GPU.FBRW_X;
      y++;
   }
   kept  = &gpu_uploads_kept[(y & 511) * 1024 + (x & 1023)];
   gpu_uploads_changed |= *kept ^ (uint16_t)(word >> 16);
   *kept = (uint16_t)(word >> 16);
}

/* Run one GP0 command on instance g: a textured polygon's in-band texture
 * page, then the command.  cont: the second half of a quad, or a further
 * polyline vertex, whose words carry no command byte. */
static INLINE void gpu_run_command(PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *CB)
{
   if ((sw_vram_tables || gpu_rows_watched) && GPU_ON_EMU_THREAD(g))
      sw_vram_note(g, cc, cont, CB);
   gpu_dispatch_command(g, cc, cont, CB);
}

/* The FIFO's words that came from a patch's own list in patch memory
 * (GPU_WriteDMAPatch), a bit for each of its places: a command they
 * start takes none of the GPU's time, as the patch's DMA takes none
 * (dma.c), so the game's own drawing keeps its time */
static uint32_t gpu_fifo_patch;
static bool gpu_fifo_patch_in;

/* ov: the commands are a picture's, drawn into its overlay (free code
 * sends them, between SAVE and the picture's end). Inlined into each of
 * its two entries, so the GPU's own has nothing of the overlay's */
#if defined(__GNUC__)
static inline __attribute__((always_inline)) void ProcessFIFO_T(
      uint32_t in_count, const bool ov)
#elif defined(_MSC_VER)
static __forceinline void ProcessFIFO_T(uint32_t in_count, const bool ov)
#else
static INLINE void ProcessFIFO_T(uint32_t in_count, const bool ov)
#endif
{
   uint32_t CB_local[0x10], InData;
   uint32_t *CB = CB_local;
   int32_t patch_time;
   uint32_t *rec = NULL;
   unsigned i;
   unsigned command_len;
   uint32_t cc            = GPU.InCmd_CC;
   const CTEntry *command = &Commands[cc];
   bool read_fifo         = false;

   switch (GPU.InCmd)
   {
      default:
      case INCMD_NONE:
         break;
      case INCMD_FBWRITE:
         InData = FastFIFO_Read(&GPU_BlitterFIFO);

         if (ov)
         {
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_fbwrite_ov(InData);
            /* (the software renderer's alone: nothing to hand on) */
            gpu_ov_fbwrite_word(&GPU, InData);
            return;
         }

         if (GPU.role == GPU_ROLE_FRONT)
            gpu_thread_fbwrite(InData);

         if (gpu_uploads_kept)
            gpu_keep_upload_word(InData);
         if (gpu_fbwrite_word(&GPU, InData))
         {
            /* Upload complete, send over to RHI: lent from the ring
             * record the GPU thread writes VRAM from, or from VRAM once
             * the GPU thread has written it */
            const uint16_t *lent = NULL;
            if (GPU.role == GPU_ROLE_FRONT)
               lent = gpu_thread_fbwrite_lend();
            if (!lent && rhi_intf_is_type() != RHI_SOFTWARE)
               gpu_thread_drain();
            rhi_intf_load_image(
                  GPU.FBRW_X, GPU.FBRW_Y,
                  GPU.FBRW_W, GPU.FBRW_H,
                  lent ? lent : GPU.vram, lent ? GPU.FBRW_W : 0,
                  GPU.MaskEvalAND != 0,
                  GPU.MaskSetOR != 0);
            if (lent)
               gpu_thread_fbwrite_end();
         }
         return;

      case INCMD_QUAD:
         if(GPU.DrawTimeAvail < 0)
            return;

         command_len      = 1 + (bool)(cc & 0x4) + (bool)(cc & 0x10);
         read_fifo = true;
         break;
      case INCMD_PLINE:
         if(GPU.DrawTimeAvail < 0)
            return;

         command_len        = 1 + (bool)(GPU.InCmd_CC & 0x10);

         if((FastFIFO_Peek(&GPU_BlitterFIFO) & 0xF000F000) == 0x50005000)
         {
            FastFIFO_Read(&GPU_BlitterFIFO);
            GPU.InCmd = INCMD_NONE;
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_gp1(0x01000000);
            return;
         }

         read_fifo = true;
         break;
   }

   if (!read_fifo)
   {
      cc          = FastFIFO_Peek(&GPU_BlitterFIFO) >> 24;
      command     = &Commands[cc];
      command_len = command->len;

      if(GPU.DrawTimeAvail < 0 && !command->ss_cmd)
         return;
   }

   if(in_count < command_len)
      return;

   /* a patch's command (gpu_fifo_patch): the time it takes is given back */
   patch_time = (gpu_fifo_patch >> GPU_BlitterFIFO.read_pos) & 1u
      ? GPU.DrawTimeAvail : INT32_MIN;

   /* The command's words go once from the FIFO to where they are run
    * from: the ring record the GPU thread runs them from too. */
   if (GPU.role == GPU_ROLE_FRONT)
   {
      rec = gpu_thread_cmd_begin(command_len);
      CB  = rec + 2;
      GPU.fp_write[1] = 0;
      GPU.fp_clut[1]  = 0;
      GPU.fp_textured = false;
   }

   {
      uint32_t pos = GPU_BlitterFIFO.read_pos;

      if (PGXP_enabled())
         for (i = 0; i < command_len; i++)
            PGXP_WriteCB(PGXP_ReadFIFO((pos + i) & FASTFIFO_SIZE_MASK), i);
      for (i = 0; i < command_len; i++)
      {
         CB[i] = GPU_BlitterFIFO.data[pos];
         pos   = (pos + 1) & FASTFIFO_SIZE_MASK;
      }
      GPU_BlitterFIFO.read_pos  = pos;
      GPU_BlitterFIFO.in_count -= command_len;
   }

   if (!read_fifo && !command->ss_cmd)
      GPU.DrawTimeAvail -= 2;

   if (ov)
      gpu_ov_run_command(&GPU, cc, read_fifo, CB);
   else
      gpu_run_command(&GPU, cc, read_fifo, CB);
   if (MDFN_UNLIKELY(patch_time != INT32_MIN))
      GPU.DrawTimeAvail = patch_time;

   if (rec)
   {
      gpu_thread_cmd_end(rec, cc, read_fifo, command_len, ov);
      if (!ov && GPU.InCmd == INCMD_FBWRITE)
         gpu_thread_fbwrite_begin((GPU.FBRW_W * GPU.FBRW_H + 1) / 2);
      /* The transfer is read out of VRAM here, once the GPU thread has
       * drawn everything before it. */
      if (GPU.InCmd == INCMD_FBREAD)
         gpu_thread_drain();
   }
}

static void ProcessFIFO(uint32_t in_count)
{
   ProcessFIFO_T(in_count, false);
}

#if defined(__GNUC__)
static void ProcessFIFOOv(uint32_t in_count) __attribute__((noinline));
#endif
static void ProcessFIFOOv(uint32_t in_count)
{
   ProcessFIFO_T(in_count, true);
}


/* ---- Free GPU work --------------------------------------------------
 *
 * GP0 and GP1 accesses the processor makes while it runs free code (a
 * Patch Manager patch's own, or a free section: CPU_InFree), and the DMA
 * transfers it starts there (dma.c), use a lane of their own: what they
 * send is run at once, with no drawing time charged, no FIFO filling and
 * nothing to wait for. The game's lane (its FIFO and a command half way
 * through, its drawing time, the transfer registers, GPUREAD's word, the
 * DMA direction, and the texture and CLUT caches its drawing time goes
 * by) is kept aside meanwhile and put back as it was, so the game's
 * drawing takes the time it would have taken without the patch's, to the
 * cycle, and GPUSTAT, the DMA and the interrupts are as the game would
 * have seen them. What the free work draws, the display settings it makes
 * and the drawing settings (E1h..E6h) it leaves are the program's, as on
 * the console; but commands the game still has waiting when the free work
 * comes get their drawing settings back before they run. The free work
 * is drawn where the game's command stream has got to: commands of the
 * game's still in the FIFO, or still to come by DMA, are drawn after it.
 *
 * Every device path the game's time drives (GPU_Update, the game's DMA)
 * runs on the game's lane; the lane is changed only where an access
 * comes from the other side. */
typedef struct gpu_lane
{
   FastFIFO   fifo;
   tri_vertex InQuad_F3Vertices[3];
   line_point InPLine_PrevPoint;
   uint32_t   InQuad_clut;
   uint32_t   killQuadPart;
   uint32_t   FBRW_X, FBRW_Y, FBRW_W, FBRW_H, FBRW_CurY, FBRW_CurX;
   uint32_t   DMAControl;
   uint32_t   DataReadBuffer, DataReadBufferEx;
   int32_t    DrawTimeAvail;
   uint16_t   off_u, off_v, min_u, min_v, max_u, max_v;
   bool       InQuad_invalidW;
   uint8_t    InQuad_projection;
   bool       may_be_2d;
   uint8_t    InCmd;
   uint8_t    InCmd_CC;
   uint32_t   fifo_patch;
} gpu_lane_t;

/* The lane not in the GPU now */
static gpu_lane_t gpu_lane_kept;
/* The game's caches and drawing settings, while the free lane is in */
static uint16_t   gpu_lane_clut[256];
static uint32_t   gpu_lane_clut_vb;
static struct TexCache_t gpu_lane_tc[256];
static uint32_t   gpu_lane_tc_timing[256];
static uint32_t   gpu_lane_timing_line;
static bool       gpu_lane_tc_invalidated;
static uint32_t   gpu_lane_env[6];

/* A free lane is never short of drawing time */
#define GPU_FREE_TIME 0x40000000

/* The lane's state in g (all but the FIFO, the emulation thread's) */
static void gpu_lane_take(const PS_GPU *g, gpu_lane_t *l)
{
   memcpy(l->InQuad_F3Vertices, g->InQuad_F3Vertices,
         sizeof(l->InQuad_F3Vertices));
   l->InPLine_PrevPoint = g->InPLine_PrevPoint;
   l->InQuad_clut       = g->InQuad_clut;
   l->killQuadPart      = g->killQuadPart;
   l->FBRW_X            = g->FBRW_X;
   l->FBRW_Y            = g->FBRW_Y;
   l->FBRW_W            = g->FBRW_W;
   l->FBRW_H            = g->FBRW_H;
   l->FBRW_CurY         = g->FBRW_CurY;
   l->FBRW_CurX         = g->FBRW_CurX;
   l->DMAControl        = g->DMAControl;
   l->DataReadBuffer    = g->DataReadBuffer;
   l->DataReadBufferEx  = g->DataReadBufferEx;
   l->DrawTimeAvail     = g->DrawTimeAvail;
   l->off_u             = g->off_u;
   l->off_v             = g->off_v;
   l->min_u             = g->min_u;
   l->min_v             = g->min_v;
   l->max_u             = g->max_u;
   l->max_v             = g->max_v;
   l->InQuad_invalidW   = g->InQuad_invalidW;
   l->InQuad_projection = g->InQuad_projection;
   l->may_be_2d         = g->may_be_2d;
   l->InCmd             = g->InCmd;
   l->InCmd_CC          = g->InCmd_CC;
}

static void gpu_lane_give(PS_GPU *g, const gpu_lane_t *l)
{
   memcpy(g->InQuad_F3Vertices, l->InQuad_F3Vertices,
         sizeof(l->InQuad_F3Vertices));
   g->InPLine_PrevPoint = l->InPLine_PrevPoint;
   g->InQuad_clut       = l->InQuad_clut;
   g->killQuadPart      = l->killQuadPart;
   g->FBRW_X            = l->FBRW_X;
   g->FBRW_Y            = l->FBRW_Y;
   g->FBRW_W            = l->FBRW_W;
   g->FBRW_H            = l->FBRW_H;
   g->FBRW_CurY         = l->FBRW_CurY;
   g->FBRW_CurX         = l->FBRW_CurX;
   g->DMAControl        = l->DMAControl;
   g->DataReadBuffer    = l->DataReadBuffer;
   g->DataReadBufferEx  = l->DataReadBufferEx;
   g->DrawTimeAvail     = l->DrawTimeAvail;
   g->off_u             = l->off_u;
   g->off_v             = l->off_v;
   g->min_u             = l->min_u;
   g->min_v             = l->min_v;
   g->max_u             = l->max_u;
   g->max_v             = l->max_v;
   g->InQuad_invalidW   = l->InQuad_invalidW;
   g->InQuad_projection = l->InQuad_projection;
   g->may_be_2d         = l->may_be_2d;
   g->InCmd             = l->InCmd;
   g->InCmd_CC          = l->InCmd_CC;
}

static void gpu_lane_swap(void)
{
   gpu_lane_t t;
   gpu_lane_take(&GPU, &t);
   t.fifo       = GPU_BlitterFIFO;
   t.fifo_patch = gpu_fifo_patch;
   gpu_lane_give(&GPU, &gpu_lane_kept);
   GPU_BlitterFIFO = gpu_lane_kept.fifo;
   gpu_fifo_patch  = gpu_lane_kept.fifo_patch;
   gpu_lane_kept = t;
   PGXP_SwapFIFO();
}

/* The drawing settings as E1h..E6h commands */
static void gpu_lane_env_get(uint32_t *e)
{
   e[0] = 0xE1000000u | (GPU.TexPageX >> 6) | ((GPU.TexPageY >> 8) << 4)
      | (GPU.abr << 5) | (GPU.TexMode << 7) | ((uint32_t)GPU.dtd << 9)
      | ((uint32_t)GPU.dfe << 10) | ((uint32_t)GPU.TexDisable << 11)
      | (GPU.SpriteFlip & 0x3000);
   e[1] = 0xE2000000u | GPU.tww | (GPU.twh << 5) | (GPU.twx << 10)
      | (GPU.twy << 15);
   e[2] = 0xE3000000u | (GPU.ClipX0 & 1023) | ((GPU.ClipY0 & 1023) << 10);
   e[3] = 0xE4000000u | (GPU.ClipX1 & 1023) | ((GPU.ClipY1 & 1023) << 10);
   e[4] = 0xE5000000u | ((uint32_t)GPU.OffsX & 2047)
      | (((uint32_t)GPU.OffsY & 2047) << 11);
   e[5] = 0xE6000000u | (GPU.MaskSetOR ? 1u : 0u)
      | (GPU.MaskEvalAND ? 2u : 0u);
}

static void ProcessFIFO(uint32_t in_count);
static void ProcessFIFOOv(uint32_t in_count);

/* The game's lane has commands to come: in the FIFO, half way through
 * one, or by the game's DMA */
static bool gpu_lane_game_busy(void)
{
   return gpu_lane_kept.fifo.in_count || gpu_lane_kept.InCmd != INCMD_NONE
      || DMA_GPUBusy();
}

static void gpu_lane_turn(bool free)
{
   bool dropped = false;

   if (free)
   {
      DMA_WakeGPUStall();
      /* the game's caches, which its drawing time goes by, and its
       * drawing settings, aside */
      memcpy(gpu_lane_clut, GPU.CLUT_Cache, sizeof(gpu_lane_clut));
      gpu_lane_clut_vb = GPU.CLUT_Cache_VB;
      memcpy(gpu_lane_tc, GPU.TexCache, sizeof(gpu_lane_tc));
      memcpy(gpu_lane_tc_timing, GPU.TexCacheTimingTag,
            sizeof(gpu_lane_tc_timing));
      gpu_lane_timing_line    = GPU.last_timing_line;
      gpu_lane_tc_invalidated = GPU.tc_invalidated;
      gpu_lane_env_get(gpu_lane_env);
      gpu_lane_swap();
      if (GPU.role == GPU_ROLE_FRONT)
         gpu_thread_lane(true, false);
      gpu_lane_free     = true;
      GPU.DrawTimeAvail = GPU_FREE_TIME;
      return;
   }

   /* a picture not shown by now is not made, and VRAM is the game's
    * again before anything of the game's runs */
   if (pm_pic.rec)
      pm_pic_end();

   /* back to the game's: the commands it has waiting get the drawing
    * settings they were sent under, through the commands themselves so
    * every renderer and the GPU thread follow (a command the free lane
    * left half way is dropped) */
   if (gpu_lane_game_busy())
   {
      uint32_t now[6];
      unsigned i;
      gpu_lane_env_get(now);
      if (memcmp(now, gpu_lane_env, sizeof(now)))
      {
         FastFIFO_Flush(&GPU_BlitterFIFO);
         GPU.InCmd         = INCMD_NONE;
         dropped           = true;
         GPU.DrawTimeAvail = GPU_FREE_TIME;
         for (i = 0; i < 6; i++)
         {
            FastFIFO_Write(&GPU_BlitterFIFO, gpu_lane_env[i]);
            ProcessFIFO(GPU_BlitterFIFO.in_count);
         }
      }
   }
   gpu_lane_swap();
   if (GPU.role == GPU_ROLE_FRONT)
      gpu_thread_lane(false, dropped);
   gpu_lane_free = false;
   memcpy(GPU.CLUT_Cache, gpu_lane_clut, sizeof(gpu_lane_clut));
   GPU.CLUT_Cache_VB = gpu_lane_clut_vb;
   memcpy(GPU.TexCache, gpu_lane_tc, sizeof(gpu_lane_tc));
   memcpy(GPU.TexCacheTimingTag, gpu_lane_tc_timing,
         sizeof(gpu_lane_tc_timing));
   GPU.last_timing_line = gpu_lane_timing_line;
   GPU.tc_invalidated   = gpu_lane_tc_invalidated;
   GPU.last_tex_line    = ~0U;
   GPU.last_tex_c       = NULL;
}

/* The lanes as at power on: the game's in, the free one empty */
static void gpu_lane_reset(void)
{
   gpu_lane_free = false;
   memset(&gpu_lane_kept, 0, sizeof(gpu_lane_kept));
   gpu_lane_kept.InCmd         = INCMD_NONE;
   gpu_lane_kept.DrawTimeAvail = GPU_FREE_TIME;
}

void GPU_LaneGame(void)
{
   gpu_lane_set(false);
}

bool GPU_FreeLane(void)
{
   return gpu_lane_free;
}

/* The words the FIFO holds, besides those of the command the GPU has
 * taken out of it already */
#define GPU_FIFO_WORDS 0x10
/* As far behind as the drawing may get that way */
#define GPU_FIFO_DEBT_MAX (1 << 26)

/* A word written to a full FIFO: the console loses the oldest one waiting
 * (pcsx-redux/nugget, tests/bus/fifo-depths), and what is left runs as
 * other commands than the program sent. No program can want that, and
 * homebrew that writes on without asking whether the GPU is ready is
 * drawn as meant with every word kept: the command in front is run now,
 * and the time it takes is owed on top of what the GPU is busy with.
 * False when nothing can run: VRAM is being read out. */
static bool gpu_fifo_make_room(const bool ov)
{
   const uint32_t words = GPU_BlitterFIFO.in_count;
   const int32_t  owed  = GPU.DrawTimeAvail < 0 ? GPU.DrawTimeAvail : 0;

   if (GPU.InCmd == INCMD_FBREAD)
      return false;

   GPU.DrawTimeAvail -= owed;
   if (ov)
      ProcessFIFOOv(words);
   else
      ProcessFIFO(words);
   GPU.DrawTimeAvail += owed;
   if (GPU.DrawTimeAvail < -GPU_FIFO_DEBT_MAX)
      GPU.DrawTimeAvail = -GPU_FIFO_DEBT_MAX;
   return GPU_BlitterFIFO.in_count < words;
}

static INLINE void GPU_WriteCB(uint32_t InData, uint32_t addr,
      const bool ov)
{
   if (GPU_BlitterFIFO.in_count >= GPU_FIFO_WORDS)
   {
      const uint32_t held = (GPU.InCmd != INCMD_NONE) ? 0
         : Commands[FastFIFO_Peek(&GPU_BlitterFIFO) >> 24].fifo_fb_len;
      if (     GPU_BlitterFIFO.in_count - GPU_FIFO_WORDS >= held
            && !gpu_fifo_make_room(ov))
         return;
   }

   if(PGXP_enabled())
   {
      /* A word from where PGXP keeps nothing has no value of its own */
      PGXP_value *pv = (PGXP_GetModes()
            & (PGXP_MODE_MEMORY | PGXP_MODE_PATCH))
         ? ReadMem(addr) : NULL;
      if (pv)
         PGXP_WriteFIFO(pv, GPU_BlitterFIFO.write_pos);
      else
         PGXP_InvalidateFIFO(GPU_BlitterFIFO.write_pos);
   }
   if ((InData >> 24) == 0x1F)
   {
      GPU_Unlazy();
      PSX_EventLazy(PSX_EVENT_DMA, false, 0);
   }
   if (MDFN_UNLIKELY(gpu_fifo_patch_in))
      gpu_fifo_patch |= 1u << GPU_BlitterFIFO.write_pos;
   else
      gpu_fifo_patch &= ~(1u << GPU_BlitterFIFO.write_pos);
   FastFIFO_Write(&GPU_BlitterFIFO, InData);

   if(GPU_BlitterFIFO.in_count && GPU.InCmd != INCMD_FBREAD)
   {
      if (ov)
         ProcessFIFOOv(GPU_BlitterFIFO.in_count);
      else
         ProcessFIFO(GPU_BlitterFIFO.in_count);
   }
}

/* GP0 and GP1 from the processor. lanes: free code may be what writes
 * (GPU_SetFreeCapable), and the lane is its own then */
static INLINE void gpu_write(const int32_t timestamp, uint32_t A, uint32_t V,
      const bool lanes)
{
   if (lanes && CPU_InFree())
   {
      gpu_lane_set(true);
      GPU.DrawTimeAvail = GPU_FREE_TIME;
      if (pm_pic.rec && !(A & 4))
      {
         pm_pic_note(V << ((A & 3) * 8));
         /* a picture's command, into its overlay */
         if (gpu_ov_on)
         {
            GPU_WriteCB(V << ((A & 3) * 8), A, true);
            return;
         }
      }
   }
   else
   {
      if (lanes)
         gpu_lane_set(false);
      GPU.idle_write_seen = true;
      GPU_Unlazy();
      /* (DMA's event may be virtual waiting on the GPU, too) */
      if(PSX_AnyEventVirtual())
         GPU_WakeFromIdle(true);
   }

   V <<= (A & 3) * 8;

   if(A & 4)   /* GP1 ("Control") */
   {
      uint32_t command = V >> 24;

      V &= 0x00FFFFFF;


      switch(command)
      {
         /*
            0x40-0xFF do NOT appear to be mirrors, at least not on my PS1's GPU.
            */
         default:
            break;
         case 0x00:  /* Reset GPU */
            GPU_SoftReset();
            /* The reset blanks the display */
            GPU.display_change_count++;
            rhi_intf_set_draw_area(GPU.ClipX0, GPU.ClipY0,
                                   GPU.ClipX1, GPU.ClipY1);
            rhi_intf_toggle_display(GPU.DisplayOff); /* `true` set by GPU_SoftReset() */
            rhi_intf_set_vram_framebuffer_coords(GPU.DisplayFB_XStart, GPU.DisplayFB_YStart); /* (0, 0) set by GPU_SoftReset() */
            rhi_intf_set_horizontal_display_range(GPU.HorizStart, GPU.HorizEnd); /* 0x200, 0xC00 set by GPU_SoftReset() */
            rhi_intf_set_vertical_display_range(GPU.VertStart, GPU.VertEnd); /* 0x10, 0x100 set by GPU_SoftReset() */
            RHI_UpdateDisplayMode();
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_gp1(V | (command << 24));
            break;

         case 0x01:  /* Reset command buffer */
            gpu_upload_cut_short();
            if(GPU.DrawTimeAvail < 0)
               GPU.DrawTimeAvail = 0;
            FastFIFO_Flush(&GPU_BlitterFIFO);
            GPU.InCmd = INCMD_NONE;
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_gp1(V | (command << 24));
            break;

         case 0x02:  /* Acknowledge IRQ */
            GPU.IRQPending = false;
            IRQ_Assert(IRQ_GPU, GPU.IRQPending);
            break;

         case 0x03:  /* Display enable */
            /* Blanked or shown again is a new picture, even with VRAM
             * unchanged */
            if (GPU.DisplayOff != (V & 1))
               GPU.display_change_count++;
            GPU.DisplayOff = V & 1;
            rhi_intf_toggle_display(GPU.DisplayOff);
            break;

         case 0x04:  /* DMA Setup */
            GPU.DMAControl = V & 0x3;
            break;

         case 0x05:  /* Start of display area in framebuffer */
         {
            const uint32_t was_x = GPU.DisplayFB_XStart;
            const uint32_t was_y = GPU.DisplayFB_YStart;
            GPU.DisplayFB_XStart = V & 0x3FE; /* Lower bit is apparently ignored. */
            GPU.DisplayFB_YStart = (V >> 10) & 0x1FF;
            if (gpu_stock_nlines)
               gpu_stock_rescan(was_x, was_y);
            GPU.display_change_count++;
            rhi_intf_set_vram_framebuffer_coords(GPU.DisplayFB_XStart, GPU.DisplayFB_YStart);
            break;
         }

         case 0x06:  /* Horizontal display range */
            /* A new range is a new picture, even with VRAM unchanged */
            if (   GPU.HorizStart != (V & 0xFFF)
                || GPU.HorizEnd   != ((V >> 12) & 0xFFF))
               GPU.display_change_count++;
            GPU.HorizStart = V & 0xFFF;
            GPU.HorizEnd = (V >> 12) & 0xFFF;
            rhi_intf_set_horizontal_display_range(GPU.HorizStart, GPU.HorizEnd);
            break;

         case 0x07:
            if (   GPU.VertStart != (V & 0x3FF)
                || GPU.VertEnd   != ((V >> 10) & 0x3FF))
               GPU.display_change_count++;
            GPU.VertStart = V & 0x3FF;
            GPU.VertEnd = (V >> 10) & 0x3FF;
            rhi_intf_set_vertical_display_range(GPU.VertStart, GPU.VertEnd);
            break;

         case 0x08:
            /* So is a new width, depth or interlacing */
            if (GPU.DisplayMode != (V & 0xFF))
            {
               GPU.display_change_count++;
               GPU.DisplayMode = V & 0xFF;
               GPU_RefreshTiming();
            }
            RHI_UpdateDisplayMode();
            break;

         case 0x09:
            GPU.TexDisableAllowChange = V & 1;
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_gp1(V | (command << 24));
            break;

         case 0x10:  /* GPU info(?), and its mirrors */
         case 0x11: case 0x12: case 0x13: case 0x14: case 0x15:
         case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A:
         case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
            /* (free code's answer is the value alone: what the console
             * leaves above it from the read before is the game's lane's) */
            if (lanes && gpu_lane_free)
               GPU.DataReadBufferEx = 0;
            switch(V & 0xF)
            {
               /* DataReadBuffer must remain unchanged for any unhandled GPU info index. */
               default:
                  break;
               case 0x2:
                  GPU.DataReadBufferEx &= 0xFFF00000;
                  GPU.DataReadBufferEx |= (GPU.tww << 0) | (GPU.twh << 5) | (GPU.twx << 10) | (GPU.twy << 15);
                  GPU.DataReadBuffer    = GPU.DataReadBufferEx;
                  break;
               case 0x3:
                  GPU.DataReadBufferEx &= 0xFFF00000;
                  GPU.DataReadBufferEx |= (GPU.ClipY0 << 10) | GPU.ClipX0;
                  GPU.DataReadBuffer = GPU.DataReadBufferEx;
                  break;

               case 0x4:
                  GPU.DataReadBufferEx &= 0xFFF00000;
                  GPU.DataReadBufferEx |= (GPU.ClipY1 << 10) | GPU.ClipX1;
                  GPU.DataReadBuffer = GPU.DataReadBufferEx;
                  break;

               case 0x5:
                  GPU.DataReadBufferEx &= 0xFFC00000;
                  GPU.DataReadBufferEx |= (GPU.OffsX & 2047) | ((GPU.OffsY & 2047) << 11);
                  GPU.DataReadBuffer = GPU.DataReadBufferEx;
                  break;

               case 0x7:
                  GPU.DataReadBufferEx = 2;
                  GPU.DataReadBuffer = GPU.DataReadBufferEx;
                  break;

               case 0x8:
                  GPU.DataReadBufferEx = 0;
                  GPU.DataReadBuffer = GPU.DataReadBufferEx;
                  break;
            }
            break;

      }
   }
   else     /* GP0 ("Data") */
   {
      GPU_WriteCB(V, A, false);
   }
}

static void GPU_WriteGame(const int32_t timestamp, uint32_t A, uint32_t V)
{
   gpu_write(timestamp, A, V, false);
}

static void GPU_WriteLanes(const int32_t timestamp, uint32_t A, uint32_t V)
{
   gpu_write(timestamp, A, V, true);
}

void GPU_BeginPGXPDepthGroup(void)
{
   /* A boundary can reach the renderer directly only after every earlier
    * GPU command has been decoded, including the second half of a quad. */
   if (!GPU_BlitterFIFO.in_count && GPU.InCmd == INCMD_NONE)
      rhi_intf_begin_pgxp_depth_group();
}

void GPU_WriteDMA(uint32_t V, uint32_t addr)
{
   GPU.idle_write_seen = true;
   GPU_WriteCB(V, addr, false);
}

/* Of a command that DMA sends, the words short of its last, up to n: none of
 * them makes the GPU do anything (ProcessFIFO). Nor does any there is room for
 * while a drawing command waits for the time that is owed. */
static INLINE uint32_t gpu_dma_command_words(const uint32_t *src, uint32_t n)
{
   const uint32_t held = GPU_BlitterFIFO.in_count;
   uint32_t room = held < GPU_FIFO_WORDS ? GPU_FIFO_WORDS - held : 0;
   uint32_t len, i;

   if (GPU.InCmd == INCMD_NONE)
   {
      const CTEntry *command = &Commands[(held
            ? FastFIFO_Peek(&GPU_BlitterFIFO) : src[0]) >> 24];
      len = (GPU.DrawTimeAvail < 0 && !command->ss_cmd) ? 0 : command->len;
   }
   else if (GPU.InCmd == INCMD_QUAD)
      len = GPU.DrawTimeAvail < 0 ? 0
         : 1 + (bool)(GPU.InCmd_CC & 0x4) + (bool)(GPU.InCmd_CC & 0x10);
   else
      return 0;

   if (len)
   {
      len = held < len ? len - 1 - held : 0;
      if (room > len)
         room = len;
   }
   if (n > room)
      n = room;

   for (i = 0; i < n; i++)
   {
      if (MDFN_UNLIKELY((src[i] >> 24) == 0x1F))
      {
         GPU_Unlazy();
         PSX_EventLazy(PSX_EVENT_DMA, false, 0);
      }
      gpu_fifo_patch &= ~(1u << GPU_BlitterFIFO.write_pos);
      FastFIFO_Write(&GPU_BlitterFIFO, src[i]);
   }
   if (n)
      GPU.idle_write_seen = true;
   return n;
}

/* Up to n words of a picture on its way to VRAM (dma.c), but for its last,
 * or of a command: those taken here. The others go one by one. */
uint32_t GPU_WriteDMAWords(const uint32_t *src, uint32_t n)
{
#ifdef MSB_FIRST
   (void)src;
   (void)n;
   return 0;
#else
   uint32_t left, i, marks = 0;

   if (gpu_fifo_patch_in || PGXP_enabled())
      return 0;
   if (GPU.InCmd != INCMD_FBWRITE)
      return gpu_dma_command_words(src, n);
   if (GPU_BlitterFIFO.in_count || gpu_uploads_kept)
      return 0;

   /* The last word hands the picture on */
   left = GPU.FBRW_W * (GPU.FBRW_Y + GPU.FBRW_H - GPU.FBRW_CurY)
      - (GPU.FBRW_CurX - GPU.FBRW_X);
   left = (left + 1) / 2 - 1;
   if (n > left)
      n = left;
   if (!n || n > 0x10000)
      return 0;

   GPU.idle_write_seen = true;
   for (i = 0; i < n; i++)
      marks |= (src[i] >> 24) == 0x1F;
   if (marks)
   {
      GPU_Unlazy();
      PSX_EventLazy(PSX_EVENT_DMA, false, 0);
   }

   /* The FIFO is left as they would have gone through it */
   for (i = n > FASTFIFO_SIZE ? n - FASTFIFO_SIZE : 0; i < n; i++)
   {
      const uint32_t at = (GPU_BlitterFIFO.write_pos + i) & FASTFIFO_SIZE_MASK;
      GPU_BlitterFIFO.data[at] = src[i];
      gpu_fifo_patch          &= ~(1u << at);
   }
   GPU_BlitterFIFO.write_pos = (GPU_BlitterFIFO.write_pos + n) & FASTFIFO_SIZE_MASK;
   GPU_BlitterFIFO.read_pos  = GPU_BlitterFIFO.write_pos;

   if (GPU.role == GPU_ROLE_FRONT)
      for (i = 0; i < n; i++)
         gpu_thread_fbwrite(src[i]);
   gpu_fbwrite_words(&GPU, src, n);
   return n;
#endif
}

/* A word of a patch's own list in patch memory (dma.c) */
void GPU_WriteDMAPatch(uint32_t V, uint32_t addr)
{
   gpu_fifo_patch_in = true;
   GPU_WriteDMA(V, addr);
   gpu_fifo_patch_in = false;
}

/* A word of a free transfer's (dma.c): on the free lane */
void GPU_WriteDMAFree(uint32_t V, uint32_t addr)
{
   gpu_lane_set(true);
   GPU.DrawTimeAvail = GPU_FREE_TIME;
   if (pm_pic.rec)
      pm_pic_note(V);
   if (gpu_ov_on)
      GPU_WriteCB(V, addr, true);
   else
      GPU_WriteCB(V, addr, false);
}

/* A drawing command of a free transfer's, run from where its words lie:
 * the free lane waits for nothing, so its FIFO has nothing to hold */
static GPU_REC_INLINE void gpu_free_command_T(uint32_t cc, bool cont,
      const uint32_t *words, unsigned len, uint32_t addr, const bool ov)
{
   uint32_t *rec      = NULL;
   const uint32_t *CB = words;
   unsigned i;

   if (GPU.role == GPU_ROLE_FRONT)
   {
      rec = gpu_thread_cmd_begin(len);
      for (i = 0; i < len; i++)
         rec[2 + i] = words[i];
      CB  = rec + 2;
      GPU.fp_write[1] = 0;
      GPU.fp_clut[1]  = 0;
      GPU.fp_textured = false;
   }
   if (PGXP_enabled())
   {
      const bool kept = (PGXP_GetModes()
            & (PGXP_MODE_MEMORY | PGXP_MODE_PATCH)) != 0;
      for (i = 0; i < len; i++)
         PGXP_LendCB(kept ? ReadMem((addr + i * 4) & 0xFFFFFF) : NULL, i);
   }
   GPU.DrawTimeAvail = cont ? GPU_FREE_TIME : GPU_FREE_TIME - 2;
   if (ov)
      gpu_ov_run_command(&GPU, cc, cont, CB);
   else
      gpu_run_command(&GPU, cc, cont, CB);
   if (rec)
      gpu_thread_cmd_end(rec, cc, cont, len, ov);
}

static NO_INLINE void gpu_free_command(uint32_t cc, bool cont,
      const uint32_t *words, unsigned len, uint32_t addr)
{
   gpu_free_command_T(cc, cont, words, len, addr, false);
}

static NO_INLINE void gpu_free_command_ov(uint32_t cc, bool cont,
      const uint32_t *words, unsigned len, uint32_t addr)
{
   gpu_free_command_T(cc, cont, words, len, addr, true);
}

/* A packet of a free transfer's list, n words that lie one after another
 * at addr. The polygons, rectangles and lines in it are run in place; what
 * else there is, and what goes on in the next packet, by the FIFO. */
void GPU_WriteDMAFreePacket(const uint32_t *words, uint32_t n, uint32_t addr)
{
   gpu_lane_set(true);
   while (n)
   {
      uint32_t len = 0;

      if (!GPU_BlitterFIFO.in_count)
      {
         const bool cont   = GPU.InCmd == INCMD_QUAD;
         const uint32_t cc = cont ? GPU.InCmd_CC : words[0] >> 24;

         if (cont)
            len = 1 + (bool)(cc & 0x4) + (bool)(cc & 0x10);
         else if (GPU.InCmd == INCMD_NONE && cc - 0x20u < 0x60u)
            len = Commands[cc].len;
         if (len && len <= n)
         {
            if (!cont && pm_pic.rec && pm_pic.clip_open)
               pm_pic_note(words[0]);
            if (gpu_ov_on)
               gpu_free_command_ov(cc, cont, words, len, addr);
            else
               gpu_free_command(cc, cont, words, len, addr);
         }
         else
            len = 0;
      }
      if (!len)
      {
         len = 1;
         GPU_WriteDMAFree(words[0], addr);
      }
      words += len;
      addr   = (addr + len * 4) & 0xFFFFFF;
      n     -= len;
   }
}

static INLINE uint32_t GPU_ReadData(void)
{
   unsigned i;

   GPU.DataReadBufferEx = 0;

   for(i = 0; i < 2; i++)
   {
      GPU.DataReadBufferEx |=
         texel_fetch(&GPU,
                     GPU.FBRW_CurX & 1023,
                     GPU.FBRW_CurY & 511) << (i * 16);

      GPU.FBRW_CurX++;
      if(GPU.FBRW_CurX == (GPU.FBRW_X + GPU.FBRW_W))
      {
         if((GPU.FBRW_CurY + 1) == (GPU.FBRW_Y + GPU.FBRW_H))
            GPU.InCmd = INCMD_NONE;
         else
         {
            GPU.FBRW_CurY++;
            GPU.FBRW_CurX = GPU.FBRW_X;
         }
      }
   }

   return GPU.DataReadBufferEx;
}

uint32_t GPU_ReadDMA(void)
{
   if(GPU.InCmd != INCMD_FBREAD)
      return GPU.DataReadBuffer;
   return GPU_ReadData();
}

uint32_t GPU_ReadDMAWords(uint32_t *dst, uint32_t n)
{
#ifdef MSB_FIRST
   (void)dst;
   (void)n;
   return 0;
#else
   uint32_t done = 0;

   while(done < n && GPU.InCmd == INCMD_FBREAD)
   {
      const uint32_t left = GPU.FBRW_X + GPU.FBRW_W - GPU.FBRW_CurX;
      const uint32_t x    = GPU.FBRW_CurX & 1023;
      uint32_t       run  = (left < 1024 - x ? left : 1024 - x) / 2;

      if(run > n - done)
         run = n - done;
      if(!run)
      {
         /* a word of two rows, or of VRAM's two ends */
         dst[done++] = GPU_ReadData();
         continue;
      }

      gpu_move_pixels_from(&GPU, x, GPU.FBRW_CurY & 511,
            (uint16_t*)&dst[done], run * 2);
      done          += run;
      GPU.FBRW_CurX += run * 2;
      GPU.DataReadBufferEx = dst[done - 1];
      if(run * 2 == left)
      {
         if((GPU.FBRW_CurY + 1) == (GPU.FBRW_Y + GPU.FBRW_H))
            GPU.InCmd = INCMD_NONE;
         else
         {
            GPU.FBRW_CurY++;
            GPU.FBRW_CurX = GPU.FBRW_X;
         }
      }
   }
   return done;
#endif
}

uint32_t GPU_ReadDMAFree(void)
{
   gpu_lane_set(true);
   return GPU_ReadDMA();
}

static void GPU_CatchUp(void);

/* The drawing time owed as of the last update there would have been, the
 * GPU's own or the one of DMA's, with those that were passed over */
static INLINE void GPU_StatusUpToDate(void)
{
   if (GPU.DrawTimeAvail < 0 && PSX_AnyEventVirtual())
   {
      if (GPU.idle_virtual)
         GPU_CatchUp();
      DMA_IdleUpdatesGPU();
   }
}

/* The first time from the next event's on at which the status may say that
 * what was owed is paid, where updates are passed over */
int32_t GPU_StatusChangeTS(const int32_t next_event)
{
   int32_t paid;
   if (GPU.DrawTimeAvail >= 0)
      return PSX_EVENT_MAXTS;
   paid = GPU_DrawPaidTS();
   return paid > next_event ? paid : next_event;
}

static uint32_t GPU_ReadGame(const int32_t timestamp, uint32_t A)
{
   uint32_t ret = 0;


   if(A & 4)   /* Status */
   {
      GPU_StatusUpToDate();
      ret = (((GPU.DisplayMode << 1) & 0x7F) | ((GPU.DisplayMode >> 6) & 1)) << 16;

      ret |= (GPU.DisplayMode & 0x80) << 7;

      ret |= GPU.DMAControl << 29;

      ret |= (GPU.DisplayFB_CurLineYReadout & 1) << 31;

      ret |= (!GPU.field) << 13;

      /* A DMA's request, or with a direction of 1 whether the FIFO has room */
      if(     (GPU.DMAControl & 0x02)
           || (GPU.DMAControl == 1 && GPU_BlitterFIFO.in_count < GPU_FIFO_WORDS))
         ret |= 1 << 25;

      ret |= GPU.IRQPending << 24;

      ret |= GPU.DisplayOff << 23;

      /* GPU idle bit */
      if(GPU.InCmd == INCMD_NONE && GPU.DrawTimeAvail >= 0
            && GPU_BlitterFIFO.in_count == 0x00)
         ret |= 1 << 26;

      if(GPU.InCmd == INCMD_FBREAD) /* Might want to more accurately emulate this in the future? */
         ret |= (1 << 27);

      ret |= CalcFIFOReadyBit() << 28;    /* FIFO has room bit? (kinda). */

      /* */
      /* */
      ret |= GPU.TexPageX >> 6;
      ret |= GPU.TexPageY >> 4;
      ret |= GPU.abr << 5;
      ret |= GPU.TexMode << 7;

      ret |= GPU.dtd << 9;
      ret |= GPU.dfe << 10;

      if(GPU.MaskSetOR)
         ret |= 1 << 11;

      if(GPU.MaskEvalAND)
         ret |= 1 << 12;

      ret |= GPU.TexDisable << 15;
   }
   else     /* "Data" */
   {
      if(GPU.InCmd == INCMD_FBREAD)
         ret = GPU_ReadData();
      else
         ret = GPU.DataReadBuffer;
   }

   return(ret >> ((A & 3) * 8));
}

static uint32_t GPU_ReadLanes(const int32_t timestamp, uint32_t A)
{
   uint32_t ret;

   gpu_lane_set(CPU_InFree());
   ret = GPU_ReadGame(timestamp, A);
   if (gpu_stock.on && (A & 4))
   {
      /* the line and the field are the console's own */
      const unsigned shift = (A & 3) * 8;
      ret &= ~(((1u << 31) | (1u << 13)) >> shift);
      ret |= (((gpu_stock.line_y & 1) << 31)
            | ((uint32_t)!gpu_stock.field << 13)) >> shift;
   }
   return ret;
}

/* RGB555 conversion over a contiguous range of one scaled VRAM row. */
static INLINE void scanout_rgb15_span(const uint16_t *src, uint32_t *dest, int32_t count)
{
#if defined(__SSE2__)
   const __m128i red_blue_mask = _mm_set1_epi16(0x00F8);
   const __m128i green_mask    = _mm_set1_epi16((short)0xF800);
   while (count >= 8)
   {
      const __m128i pixel = _mm_loadu_si128((const __m128i*)src);
      /* Build the upper and lower halves of XRGB8888 in 16-bit lanes. */
      const __m128i r = _mm_and_si128(_mm_slli_epi16(pixel, 3), red_blue_mask);
      const __m128i g = _mm_and_si128(_mm_slli_epi16(pixel, 6), green_mask);
      const __m128i b = _mm_and_si128(_mm_srli_epi16(pixel, 7), red_blue_mask);
      const __m128i gb = _mm_or_si128(g, b);
      _mm_storeu_si128((__m128i*)dest, _mm_unpacklo_epi16(gb, r));
      _mm_storeu_si128((__m128i*)(dest + 4), _mm_unpackhi_epi16(gb, r));
      src += 8;
      dest += 8;
      count -= 8;
   }
#elif defined(GPU_HAVE_NEON)
   const uint16x8_t red_blue_mask = vdupq_n_u16(0x00F8);
   const uint16x8_t green_mask = vdupq_n_u16(0xF800);
   while (count >= 8)
   {
      const uint16x8_t pixel = vld1q_u16(src);
      const uint16x8_t r = vandq_u16(vshlq_n_u16(pixel, 3), red_blue_mask);
      const uint16x8_t g = vandq_u16(vshlq_n_u16(pixel, 6), green_mask);
      const uint16x8_t b = vandq_u16(vshrq_n_u16(pixel, 7), red_blue_mask);
      const uint16x8_t gb = vorrq_u16(g, b);
      vst1q_u32(dest, vorrq_u32(vshlq_n_u32(vmovl_u16(vget_low_u16(r)), 16), vmovl_u16(vget_low_u16(gb))));
      vst1q_u32(dest + 4, vorrq_u32(vshlq_n_u32(vmovl_u16(vget_high_u16(r)), 16), vmovl_u16(vget_high_u16(gb))));
      src += 8;
      dest += 8;
      count -= 8;
   }
#endif
   while (count-- > 0)
   {
      uint32_t pixel = *src++;
      *dest++ = MAKECOLOR(
            ((pixel >> 0) & 0x1F) << 3,
            ((pixel >> 5) & 0x1F) << 3,
            ((pixel >> 10) & 0x1F) << 3, 0);
   }
}

static INLINE void ReorderRGB_Var(uint32_t out_Rshift,
      uint32_t out_Gshift, uint32_t out_Bshift,
      bool bpp24, const uint16_t *src, uint32_t *dest,
      const int32_t dx_start, const int32_t dx_end, int32_t fb_x,
      unsigned upscale)
{
   const int32_t row_bytes = 2048 * (int32_t)upscale;

   if(bpp24)   /* 24bpp */
   {
      int32_t x = dx_start;
#if defined(__SSE2__) || defined(GPU_HAVE_NEON)
      /* Native-res fast path.  At upscale_factor == 1 the 24bpp source
       * is a plain byte stream of consecutive R,G,B triplets: output
       * pixel p reads bytes [fb_x + 3*p + 0..2] as R,G,B and writes
       * dest = B | (G<<8) | (R<<16) (the RED/GREEN/BLUE_SHIFT layout,
       * 16/8/0).  fb_x advances by 3 per pixel and wraps at the
       * 2048-byte VRAM row boundary; vectorize the contiguous
       * span before the wrap and let the scalar loop finish the tail
       * (it wraps in the native byte stream). Upscaled output
       * replicates pixels and strides differently, so it stays scalar. */
      if (upscale == 1)
      {
         const uint8_t *bytes = (const uint8_t*)src;
#if defined(__SSE2__)
         /* 4 px from four stride-3 unaligned words.  word_p has bytes
          * [R,G,B,next] in ascending memory order; we want B|G<<8|R<<16,
          * i.e. swap the R and B bytes and drop the 4th. */
         while (x + 4 <= dx_end)
         {
            __m128i w, b0, b2, g, out;
            /* The block reads bytes [fb_x .. fb_x+12]; fb_x wraps at
             * byte 0x800. Bail if the linear
             * read would cross the wrap - the scalar tail handles it. */
            if ((fb_x + 12) >= row_bytes)
               break;
            w  = _mm_setr_epi32(
                  retro_get_unaligned_32le(bytes + fb_x), retro_get_unaligned_32le(bytes + fb_x + 3),
                  retro_get_unaligned_32le(bytes + fb_x + 6), retro_get_unaligned_32le(bytes + fb_x + 9));
            b0  = _mm_and_si128(w, _mm_set1_epi32(0x000000FF));                       /* R */
            b2  = _mm_and_si128(_mm_srli_epi32(w, 16), _mm_set1_epi32(0x000000FF));   /* B */
            g   = _mm_and_si128(w, _mm_set1_epi32(0x0000FF00));                       /* G<<8 */
            out = _mm_or_si128(_mm_or_si128(_mm_slli_epi32(b0, 16), b2), g);
            _mm_storeu_si128((__m128i*)&dest[x], out);
            x   += 4;
            fb_x = (fb_x + 12) & 2047;
         }
#else /* GPU_HAVE_NEON */
         /* vld3 de-interleaves 8 RGB triplets straight into R/G/B. */
         while (x + 8 <= dx_end)
         {
            uint8x8x3_t rgb;
            uint16x8_t  lo, hi;
            uint32x4_t  p0, p1;
            /* vld3 reads bytes [fb_x .. fb_x+24); fb_x wraps at byte
             * 0x800.  Bail if the read would cross the wrap. */
            if ((fb_x + 24) > row_bytes)
               break;
            rgb = vld3_u8(&bytes[fb_x]);
            lo  = vorrq_u16(vmovl_u8(rgb.val[2]), vshlq_n_u16(vmovl_u8(rgb.val[1]), 8)); /* B|G<<8 */
            hi  = vmovl_u8(rgb.val[0]);                                                  /* R */
            p0  = vorrq_u32(vmovl_u16(vget_low_u16(lo)),  vshlq_n_u32(vmovl_u16(vget_low_u16(hi)),  16));
            p1  = vorrq_u32(vmovl_u16(vget_high_u16(lo)), vshlq_n_u32(vmovl_u16(vget_high_u16(hi)), 16));
            vst1q_u32(&dest[x],     p0);
            vst1q_u32(&dest[x + 4], p1);
            x   += 8;
            fb_x = (fb_x + 24) & 2047;
         }
#endif
      }
#endif
      fb_x /= (int32_t)upscale;
      for (; x < dx_end; x += upscale)
      {
         int i;
         uint32_t color;
         uint32_t srcpix = src[(fb_x >> 1) * upscale]
            | ((uint32_t)src[(((fb_x >> 1) + 1) & 1023) * upscale] << 16);
         srcpix >>= (fb_x & 1) * 8;

         color =   (((srcpix >> 0) << RED_SHIFT)   & (0xFF << RED_SHIFT))
            | (((srcpix >> 8) << GREEN_SHIFT) & (0xFF << GREEN_SHIFT))
            | (((srcpix >> 16) << BLUE_SHIFT) & (0xFF << BLUE_SHIFT));

         for (i = 0; i < upscale; i++)
            dest[x + i] = color;

         fb_x = (fb_x + 3) & 2047;
      }
   }
   else
   {
      const int32_t row_words = row_bytes >> 1;
      int32_t src_x = fb_x >> 1;
      int32_t count = dx_end - dx_start;
      dest += dx_start;
      while (count > 0)
      {
         const int32_t span = MIN(count, row_words - src_x);
         scanout_rgb15_span(src + src_x, dest, span);
         count -= span;
         dest += span;
         src_x = 0;
      }
   }
}

/* One upscaled scanout row: zeros over [0, udx_start) and
 * [udx_end, udmw), VRAM in between, written to the columns of it the
 * surface holds.  udx_end < 0 leaves the right margin alone, as the
 * unsigned loop this replaces did. */
static INLINE void ScanoutRow(const MDFN_Surface *surface, uint32_t *row,
      bool rgb24, const uint16_t *src,
      int32_t udx_start, int32_t udx_end, uint32_t udmw, int32_t ufb_x,
      unsigned up, bool skip_margin)
{
   const int32_t x0 = surface->x0;
   const int32_t x1 = x0 + surface->w;
   int32_t a, b;

   if (!skip_margin)
   {
      a = MAX(x0, 0);
      b = MIN(x1, udx_start);
      if (b > a)
         memset(row + (a - x0), 0, (size_t)(b - a) * sizeof(uint32_t));
   }

   a = MAX(x0, udx_start);
   b = MIN(x1, udx_end);
   if (b > a)
   {
      const int32_t skip = a - udx_start;
      const int32_t row_bytes = 2048 * (int32_t)up;
      int32_t fb_x = ufb_x + (rgb24 ? (skip / (int32_t)up) * (3 * (int32_t)up)
                                    : skip * 2);
      if (fb_x >= row_bytes)
         fb_x %= row_bytes;
      ReorderRGB_Var(RED_SHIFT, GREEN_SHIFT, BLUE_SHIFT, rgb24, src,
            row, a - x0, b - x0, fb_x, up);
   }

   if (!skip_margin && udx_end >= 0)
   {
      a = MAX(x0, udx_end);
      b = MIN(x1, (int32_t)udmw);
      if (b > a)
         memset(row + (a - x0), 0, (size_t)(b - a) * sizeof(uint32_t));
   }
}

/* Zeroes the first cols pixels of the first rows rows of surface. */
static void gpu_surface_clear_now(MDFN_Surface *surface, int32_t rows,
      int32_t cols)
{
   int32_t y;
   for (y = 0; y < rows; y++)
      memset(surface->pixels + (size_t)y * surface->pitch32, 0,
            (size_t)cols * sizeof(uint32_t));
}

/* The same, in order with the GPU thread's scanout when it runs. */
static void gpu_surface_clear(MDFN_Surface *surface, int32_t rows,
      int32_t cols)
{
   if (GPU.role == GPU_ROLE_FRONT)
      gpu_thread_clear(surface, rows, cols);
   else
      gpu_surface_clear_now(surface, rows, cols);
}

/* One scanout line, all its upscaled rows, from vram into surface. */
static void gpu_scanout_line(const MDFN_Surface *surface, int32_t dest_line,
      uint32_t y, bool rgb24, bool skip_margin, int32_t udx_start,
      int32_t udx_end, uint32_t udmw, int32_t ufb_x,
      const uint16_t *vram, unsigned up)
{
   const unsigned pitch = 1024u * up;
   const uint16_t *src_row = vram + y * up * pitch;
   unsigned i;

   for (i = 0; i < up; i++)
   {
      const uint16_t *src = src_row + i * pitch;
      const int32_t   row = dest_line * (int32_t)up + (int32_t)i;

      if (row >= surface->h)
         break;

      ScanoutRow(surface,
            surface->pixels + (size_t)row * surface->pitch32,
            rgb24, src, udx_start, udx_end, udmw, ufb_x, up,
            skip_margin);
   }
}

/* The console's vertical blank begins with lines of the present still to
 * scan: the rows they show, from the display start latched, as VRAM has
 * them now and in order with the drawing (a present is one field's
 * picture, whole). The software renderer only: a hardware renderer shows
 * the present's picture at its end */
static void gpu_stock_snap_take(void)
{
   const unsigned up     = GPU.upscale_factor;
   const size_t   pitch  = (size_t)1024 * up;
   const bool     inter  = (GPU.DisplayMode & 0x24) == 0x24;
   const uint32_t height = GPU.VertEnd > GPU.VertStart
      ? GPU.VertEnd - GPU.VertStart : 0;
   uint32_t first, last, rows, done;

   gpu_stock_snap_rows = 0;
   if (     gpu_stock_line_blank || !GPU.surface
         || (GPU.DisplayMode & DISP_RGB24)
         || rhi_intf_is_type() != RHI_SOFTWARE)
      return;
   /* the scan in its own vertical blank: past its last line there is
    * nothing left to show; before its first, every line is (a present
    * that began a few lines before the console's blank did) */
   if (GPU.InVBlank && GPU.scanline >= GPU.VertEnd)
      return;
   first = GPU.InVBlank ? 0
      : inter ? (uint32_t)GPU.DisplayFB_CurYOffset << 1
      : (uint32_t)GPU.DisplayFB_CurYOffset;
   last  = inter ? (height << 1) + 1 : height;
   if (last <= first)
      return;
   rows = last - first;
   if (rows > 512)
      rows = 512;
   if ((size_t)rows * up * pitch > gpu_stock_snap_cap)
   {
      const size_t need = (size_t)512 * up * pitch;
      uint16_t *n;
      /* (the GPU thread may still scan from the rows before) */
      gpu_thread_drain();
      n = (uint16_t *)realloc(gpu_stock_snap, need * sizeof(uint16_t));
      if (!n)
         return;
      gpu_stock_snap     = n;
      gpu_stock_snap_cap = need;
   }
   gpu_stock_snap_y0 = (gpu_stock_latch_y + first) & 0x1FF;
   gpu_stock_snap_up = (uint8_t)up;
   /* in at most two runs, VRAM's rows wrapping at 512 */
   for (done = 0; done < rows; )
   {
      const uint32_t y = (gpu_stock_snap_y0 + done) & 0x1FF;
      uint32_t n = 512 - y;
      if (n > rows - done)
         n = rows - done;
      if (GPU.role == GPU_ROLE_FRONT)
         gpu_stock_snap_end = gpu_thread_rect(gpu_stock_snap + (size_t)done * up * pitch,
               (unsigned)pitch, GPU.vram + (size_t)y * up * pitch,
               (unsigned)pitch, (unsigned)pitch, n * up);
      else
         memcpy(gpu_stock_snap + (size_t)done * up * pitch,
               GPU.vram + (size_t)y * up * pitch,
               (size_t)n * up * pitch * sizeof(uint16_t));
      done += n;
   }
   gpu_stock_snap_rows = rows;
}

/* Row y of VRAM as the latched present shows it: from the rows taken at
 * the console's vertical blank, if they have it */
static const uint16_t *gpu_stock_snap_row(uint32_t y)
{
   const uint32_t i = (y - gpu_stock_snap_y0) & 0x1FF;
   if (     !gpu_stock_snap_rows || i >= gpu_stock_snap_rows
         || gpu_stock_snap_up != GPU.upscale_factor)
      return NULL;
   return gpu_stock_snap + (size_t)i * GPU.upscale_factor
      * GPU.upscale_factor * 1024u;
}

/* The display start set while the console's field is in its vertical
 * blank: the lines the scan has shown of this present again, from it */
static void gpu_stock_rescan(uint32_t was_x, uint32_t was_y)
{
   const int32_t dx = ((int32_t)GPU.DisplayFB_XStart - (int32_t)was_x) * 2
      * (int32_t)GPU.upscale_factor;
   unsigned i;

   if (     !gpu_stock.on || !gpu_stock.in_vblank || !GPU.surface
         || !gpu_stock_line_blank
         || rhi_intf_is_type() != RHI_SOFTWARE)
   {
      gpu_stock_nlines = 0;
      return;
   }
   for (i = 0; i < gpu_stock_nlines; i++)
   {
      gpu_stock_line_t *l = &gpu_stock_line[i];
      l->y      = (l->y + GPU.DisplayFB_YStart - was_y) & 0x1FF;
      l->ufb_x += dx;
      if (GPU.role == GPU_ROLE_FRONT)
         gpu_thread_scanout(GPU.surface, l->dest_line, l->y, false, false,
               l->udx_start, l->udx_end, l->udmw, l->ufb_x);
      else
         gpu_scanout_line(GPU.surface, l->dest_line, l->y, false, false,
               l->udx_start, l->udx_end, l->udmw, l->ufb_x, GPU.vram,
               GPU.upscale_factor);
   }
}

/* ---- Pictures a patch has the core present (see pm_pic above) -------- */

/* One line of a slot's picture, all its rows, into surface: src is the
 * slot's row for the line, spitch words on to the next */
static void gpu_scanout_picture(const MDFN_Surface *surface,
      int32_t dest_line, const uint16_t *src, unsigned spitch,
      bool skip_margin, int32_t udx_start, int32_t udx_end, uint32_t udmw,
      int32_t ufb_x, unsigned up)
{
   unsigned i;

   for (i = 0; i < up; i++)
   {
      const int32_t row = dest_line * (int32_t)up + (int32_t)i;

      if (row >= surface->h)
         break;

      ScanoutRow(surface,
            surface->pixels + (size_t)row * surface->pitch32,
            false, src + (size_t)i * spitch, udx_start, udx_end, udmw,
            ufb_x, up, skip_margin);
   }
}

/* Rows of pixels from one place to another, in order with the drawing */
static void pm_pic_blit(uint16_t *dst, unsigned dpitch, const uint16_t *src,
      unsigned spitch, unsigned words, unsigned rows)
{
   if (GPU.role == GPU_ROLE_FRONT)
   {
      gpu_thread_rect(dst, dpitch, src, spitch, words, rows);
      return;
   }
   while (rows--)
   {
      memcpy(dst, src, (size_t)words * sizeof(uint16_t));
      dst += dpitch;
      src += spitch;
   }
}

/* A rectangle of VRAM to the stash, which has VRAM's shape, or back */
static void pm_pic_stash(unsigned x, unsigned y, unsigned w, unsigned h,
      bool back)
{
   const unsigned up    = GPU.upscale_factor;
   const unsigned pitch = GPU.vram_pitch;
   const size_t   off   = (size_t)y * up * pitch + (size_t)x * up;

   /* The software renderer draws a picture in the overlay; a hardware
    * renderer in its own VRAM, and with the Software Framebuffer in the
    * core's too: those are kept aside and put back */
   if (rhi_intf_is_type() == RHI_SOFTWARE)
      return;
   if (back)
      pm_pic_blit(GPU.vram + off, pitch, pm_pic.mem + off, pitch,
            w * up, h * up);
   else
      pm_pic_blit(pm_pic.mem + off, pitch, GPU.vram + off, pitch,
            w * up, h * up);
   rhi_intf_slot_stash((uint16_t)x, (uint16_t)y, (uint16_t)w,
         (uint16_t)h, back);
}

/* The rectangle is about to be written: what no rectangle kept so far
 * has of it goes to the stash, band by band of the rows that the same
 * ones cover */
static void pm_pic_keep(unsigned x, unsigned y, unsigned w, unsigned h)
{
   unsigned i, yy;

   if (!w || !h)
      return;
   if (x + w > 1024)
   {
      x = 0;
      w = 1024;
   }
   if (y + h > 512)
   {
      y = 0;
      h = 512;
   }
   for (i = 0; i < pm_pic.nrects; i++)
   {
      const pm_pic_rect_t *r = &pm_pic.rect[i];
      if (     x >= r->x && y >= r->y
            && x + w <= (unsigned)r->x + r->w
            && y + h <= (unsigned)r->y + r->h)
         return;
   }
   /* no room for one more: the others, the picture's apart, become one */
   if (pm_pic.nrects == PM_PIC_RECTS)
   {
      unsigned x1 = x + w, y1 = y + h;
      for (i = 1; i < pm_pic.nrects; i++)
      {
         const pm_pic_rect_t *r = &pm_pic.rect[i];
         if (r->x < x)
            x = r->x;
         if (r->y < y)
            y = r->y;
         if ((unsigned)r->x + r->w > x1)
            x1 = (unsigned)r->x + r->w;
         if ((unsigned)r->y + r->h > y1)
            y1 = (unsigned)r->y + r->h;
      }
      w = x1 - x;
      h = y1 - y;
   }

   for (yy = y; yy < y + h; )
   {
      unsigned cut[PM_PIC_RECTS][2];
      unsigned ncut = 0;
      unsigned end  = y + h;
      unsigned a    = x;

      for (i = 0; i < pm_pic.nrects; i++)
      {
         const pm_pic_rect_t *r = &pm_pic.rect[i];
         if (r->y > yy)
         {
            if (r->y < end)
               end = r->y;
            continue;
         }
         if ((unsigned)r->y + r->h <= yy)
            continue;
         if ((unsigned)r->y + r->h < end)
            end = (unsigned)r->y + r->h;
         if (r->x < x + w && (unsigned)r->x + r->w > x)
         {
            cut[ncut][0] = r->x;
            cut[ncut][1] = (unsigned)r->x + r->w;
            ncut++;
         }
      }
      while (a < x + w)
      {
         unsigned b    = x + w;
         bool     kept = false;
         for (i = 0; i < ncut; i++)
         {
            if (cut[i][0] <= a && a < cut[i][1])
            {
               a    = cut[i][1];
               kept = true;
               break;
            }
            if (cut[i][0] > a && cut[i][0] < b)
               b = cut[i][0];
         }
         if (kept)
            continue;
         pm_pic_stash(a, yy, b - a, end - yy, false);
         a = b;
      }
      yy = end;
   }

   if (pm_pic.nrects == PM_PIC_RECTS)
      pm_pic.nrects = 1;
   pm_pic.rect[pm_pic.nrects].x = (uint16_t)x;
   pm_pic.rect[pm_pic.nrects].y = (uint16_t)y;
   pm_pic.rect[pm_pic.nrects].w = (uint16_t)w;
   pm_pic.rect[pm_pic.nrects].h = (uint16_t)h;
   pm_pic.nrects++;
}

/* The drawing area, which primitives are cut to */
static void pm_pic_keep_clip(unsigned x0, unsigned y0, unsigned x1,
      unsigned y1)
{
   if (x1 < x0 || y1 < y0)
      return;
   /* (rows past 511 wrap) */
   if (y1 > 511)
   {
      y0 = 0;
      y1 = 511;
   }
   pm_pic_keep(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

/* A GP0 word of the free lane's while a picture is drawn: the command it
 * completes, before it runs */
static void pm_pic_note(uint32_t V)
{
   const unsigned n = GPU_BlitterFIFO.in_count;
   uint32_t w[4];
   uint32_t cc;
   unsigned i, len;

   if (GPU.InCmd != INCMD_NONE)
      return;
   cc  = (n ? FastFIFO_Peek(&GPU_BlitterFIFO) : V) >> 24;
   /* a primitive draws in the drawing area alone: that is kept when the
    * first one comes, not before */
   if (cc >= 0x20 && cc <= 0x7F)
   {
      if (pm_pic.clip_open)
      {
         pm_pic.clip_open = false;
         pm_pic_keep_clip(GPU.ClipX0, GPU.ClipY0, GPU.ClipX1, GPU.ClipY1);
      }
      return;
   }
   len = Commands[cc].len;
   if (n + 1 != len || len > 4)
      return;
   for (i = 0; i < n; i++)
      w[i] = GPU_BlitterFIFO.data[(GPU_BlitterFIFO.read_pos + i)
         & FASTFIFO_SIZE_MASK];
   w[n] = V;

   if (cc == 0x02)
      pm_pic_keep(w[1] & 0x3F0, (w[1] >> 16) & 511,
            ((w[2] & 0x3FF) + 0xF) & ~0xFu, (w[2] >> 16) & 0x1FF);
   else if (cc >= 0x80 && cc <= 0x9F)
   {
      const unsigned cw = w[3] & 0x3FF;
      const unsigned ch = (w[3] >> 16) & 0x1FF;
      pm_pic_keep(w[2] & 0x3FF, (w[2] >> 16) & 511,
            cw ? cw : 0x400, ch ? ch : 0x200);
   }
   else if (cc >= 0xA0 && cc <= 0xBF)
   {
      const unsigned cw = w[2] & 0x3FF;
      const unsigned ch = (w[2] >> 16) & 0x1FF;
      pm_pic_keep(w[1] & 0x3FF, (w[1] >> 16) & 511,
            cw ? cw : 0x400, ch ? ch : 0x200);
   }
   else if (cc == 0xE3 || cc == 0xE4)
      pm_pic.clip_open = true;
}

/* All of VRAM, for the checking mode: the core's and, read back into the
 * pool's room, a hardware renderer's */
static uint64_t pm_pic_hash(void)
{
   const uint16_t *p = GPU.vram;
   size_t n          = (size_t)512 * GPU.native_row_stride;
   uint64_t h        = 0xCBF29CE484222325ULL;

   gpu_thread_drain();
   while (n--)
      h = (h ^ *p++) * 0x100000001B3ULL;
   if (     rhi_intf_is_type() != RHI_SOFTWARE
         && rhi_intf_read_vram(0, 0, 1024, 512, pm_pic.pool))
   {
      p = pm_pic.pool;
      n = (size_t)1024 * 512;
      while (n--)
         h = (h ^ *p++) * 0x100000001B3ULL;
   }
   return h;
}

/* The picture being drawn is over: VRAM as it was before it */
static void pm_pic_end(void)
{
   unsigned i;

   if (!pm_pic.rec)
      return;
   pm_pic.rec = false;
   gpu_ov_on  = false;
   for (i = 0; i < pm_pic.nrects; i++)
   {
      const pm_pic_rect_t *r = &pm_pic.rect[i];
      pm_pic_stash(r->x, r->y, r->w, r->h, true);
   }
   pm_pic.nrects = 0;
   if (rhi_intf_is_type() != RHI_SOFTWARE)
      rhi_intf_slot_end();
   if (pm_pic.check && pm_pic_hash() != pm_pic.check_hash)
   {
      pm_pic.mismatches++;
      if (log_cb)
         log_cb(RETRO_LOG_ERROR,
               "[patch manager] VRAM is not what it was before a picture\n");
   }
}

static size_t pm_pic_words(const pm_pic_entry_t *e)
{
   return (size_t)e->w * e->h * pm_pic.scale * pm_pic.scale;
}

static const pm_pic_entry_t *pm_pic_find(uint64_t gen)
{
   unsigned i;
   if (gen)
      for (i = 0; i < PM_PIC_POOL; i++)
         if (pm_pic.pool_e[i].gen == gen)
            return &pm_pic.pool_e[i];
   return NULL;
}

static void pm_pic_kept_add(uint32_t counter, uint32_t slot,
      uint32_t present, uint32_t wh, uint64_t gen)
{
   pm_pic_kept_t *k = &pm_pic_kept.rec[pm_pic_kept.head];
   k->gen     = gen;
   k->counter = counter;
   k->present = present;
   k->wh      = wh;
   k->slot    = slot;
   pm_pic_kept.head = (pm_pic_kept.head + 1) % PM_PIC_KEPT;
   if (pm_pic_kept.count < PM_PIC_KEPT)
      pm_pic_kept.count++;
}

/* The newest number kept for a slot at that place, still in the pool */
static uint64_t pm_pic_kept_find(uint32_t counter, uint32_t slot,
      uint32_t present, uint32_t wh)
{
   unsigned n, at = pm_pic_kept.head;
   for (n = 0; n < pm_pic_kept.count; n++)
   {
      const pm_pic_kept_t *k;
      at = (at + PM_PIC_KEPT - 1) % PM_PIC_KEPT;
      k  = &pm_pic_kept.rec[at];
      if (     k->counter == counter && k->slot == slot
            && k->present == present && k->wh == wh)
         return pm_pic_find(k->gen) ? k->gen : 0;
   }
   return 0;
}

/* Whether a picture of the pool is on show, or a slot's that is still to
 * come or is held */
static bool pm_pic_wanted(const pm_pic_entry_t *e)
{
   unsigned i;
   if (e == pm_pic.cur)
      return true;
   for (i = 0; i < PM_PIC_SLOTS; i++)
   {
      const pm_pic_slot_t *s = &pm_pic.slot[i];
      if (s->valid && !s->lost && s->gen == e->gen
            && ((s->present + s->hold - pm_pic.counter) & 0xFFFFFF)
               < 0x800000)
         return true;
   }
   return false;
}

/* The pool from off for need words is had with no wanted picture lost:
 * *newest is the newest of the others there, 0 where there is none */
static bool pm_pic_room(size_t off, size_t need, uint64_t *newest)
{
   unsigned i;
   *newest = 0;
   if (off + need > pm_pic.pool_words)
      return false;
   for (i = 0; i < PM_PIC_POOL; i++)
   {
      const pm_pic_entry_t *o = &pm_pic.pool_e[i];
      if (!o->gen || o->off >= off + need || o->off + pm_pic_words(o) <= off)
         continue;
      if (pm_pic_wanted(o))
         return false;
      if (o->gen > *newest)
         *newest = o->gen;
   }
   return true;
}

/* Room in the pool for a picture of w by h of the console's pixels, taken
 * from the pictures there longest of those not wanted any more (a frame's
 * own is made before the ones between and shown after them); where they
 * leave no such room, from the ones there longest. Never from the one being
 * scanned */
static pm_pic_entry_t *pm_pic_alloc(unsigned w, unsigned h)
{
   const size_t need = (size_t)w * h * pm_pic.scale * pm_pic.scale;
   pm_pic_entry_t *e = NULL;
   uint64_t least = 0, newest;
   size_t place   = 0;
   bool room, kept;
   unsigned i, turn;

   if (!pm_pic.mem || !need || need > pm_pic.pool_words)
      return NULL;
   /* on from the last one made, or from the start, or after another */
   if (pm_pic.pool_head + need > pm_pic.pool_words)
      pm_pic.pool_head = 0;
   place = pm_pic.pool_head;
   room  = pm_pic_room(place, need, &least);
   for (i = 0; i <= PM_PIC_POOL && !(room && !least); i++)
   {
      const pm_pic_entry_t *o = i ? &pm_pic.pool_e[i - 1] : NULL;
      const size_t at = o ? o->off + pm_pic_words(o) : 0;
      if ((o && !o->gen) || !pm_pic_room(at, need, &newest))
         continue;
      if (!room || newest < least)
      {
         place = at;
         least = newest;
         room  = true;
      }
   }
   if (room)
      pm_pic.pool_head = place;
   for (turn = 0; ; turn++)
   {
      if (pm_pic.pool_head + need > pm_pic.pool_words)
         pm_pic.pool_head = 0;
      if (     !pm_pic.cur
            || pm_pic.cur->off >= pm_pic.pool_head + need
            || pm_pic.cur->off + pm_pic_words(pm_pic.cur) <= pm_pic.pool_head)
         break;
      if (turn == 2)
         return NULL;
      pm_pic.pool_head = pm_pic.cur->off + pm_pic_words(pm_pic.cur);
   }
   for (i = 0; i < PM_PIC_POOL; i++)
   {
      pm_pic_entry_t *o = &pm_pic.pool_e[i];
      if (     o->gen && o->off < pm_pic.pool_head + need
            && o->off + pm_pic_words(o) > pm_pic.pool_head)
         o->gen = 0;
   }
   for (i = 0, kept = true; i < PM_PIC_POOL; i++)
   {
      pm_pic_entry_t *o = &pm_pic.pool_e[i];
      bool want;
      if (o == pm_pic.cur)
         continue;
      if (!o->gen)
      {
         e = o;
         break;
      }
      want = pm_pic_wanted(o);
      if (!e || (kept && !want) || (kept == want && o->gen < e->gen))
      {
         e    = o;
         kept = want;
      }
   }
   e->gen   = pm_pic.gen_next++;
   e->drawn = 0;
   e->off = pm_pic.pool_head;
   e->w   = (uint16_t)w;
   e->h   = (uint16_t)h;
   pm_pic.pool_head += need;
   return e;
}

/* The picture of the present being scanned: the slot scheduled for it,
 * or, where its picture is no longer there, the one shown last again */
static void pm_pic_select(void)
{
   const pm_pic_entry_t *was = pm_pic.cur;
   unsigned i;

   pm_pic.cur = NULL;
   for (i = 0; i < PM_PIC_SLOTS; i++)
   {
      pm_pic_slot_t *s = &pm_pic.slot[i];
      if (!s->valid || ((s->present ^ pm_pic.counter) & 0xFFFFFF))
         continue;
      if (!s->lost)
         pm_pic.cur = pm_pic_find(s->gen);
      if (!pm_pic.cur)
      {
         s->lost    = 1;
         pm_pic.cur = pm_pic_find(pm_pic.shown);
      }
      break;
   }
   if (i == PM_PIC_SLOTS)
   {
      /* none scheduled: where a slot is held this long, or one that is to
       * be held is still to come (the display is at that one's frame, or
       * past it), the newest of them all. That may be one after the held
       * one: what is on show does not go back to a picture before it, nor
       * where its slot is taken for another */
      uint32_t best = 0;
      bool hold = false, taken = was != NULL;
      const pm_pic_slot_t *held = NULL;
      for (i = 0; i < PM_PIC_SLOTS; i++)
      {
         const pm_pic_slot_t *s = &pm_pic.slot[i];
         const uint32_t gone    = (pm_pic.counter - s->present) & 0xFFFFFF;
         if (!s->valid || s->lost || !gone)
            continue;
         if (was && s->gen == was->gen)
            taken = false;
         if (s->hold && gone >= 0xFFFFF1)
            hold = true;
         if (gone > 15)
            continue;
         if (gone <= s->hold)
            hold = true;
         if (!held || gone < best)
         {
            held = s;
            best = gone;
         }
      }
      if (hold && taken)
         pm_pic.cur = was;
      else if (hold && held)
         pm_pic.cur = pm_pic_find(held->gen);
   }
   if (pm_pic.cur != was && pm_pic.open)
      pm_pic.late = true;
}

/* The scan's line from the picture of the present, if it has it. start is
 * the display's start as the line was scanned (PM_PIC_START): scanned again
 * at the frame's end a line is still the picture's same row, where the game
 * has flipped since */
static bool pm_pic_scan(const MDFN_Surface *surface, int32_t dest_line,
      uint32_t y, bool skip_margin, int32_t dx_start, int32_t dx_end,
      uint32_t dmw, int32_t fb_x, uint32_t start)
{
   const pm_pic_entry_t *e = pm_pic.cur;
   const unsigned up       = GPU.upscale_factor;
   const uint32_t row      = (y - (start >> 16)) & 511;
   const uint32_t col      = ((uint32_t)(fb_x >> 1) - (start & 0xFFFF))
      & 1023;
   const int32_t  n        = dx_end - dx_start;
   const unsigned spitch   = e->w * up;
   const uint16_t *src;

   if (n <= 0 || row >= e->h || col + (uint32_t)n > e->w)
      return false;
   src = pm_pic.pool + e->off + (size_t)row * up * spitch;
   if (GPU.role == GPU_ROLE_FRONT)
      gpu_thread_picture(surface, dest_line, y, src, spitch, skip_margin,
            dx_start * (int32_t)up, dx_end * (int32_t)up, dmw * up,
            (int32_t)(col * 2 * up), e->drawn);
   else
      gpu_scanout_picture(surface, dest_line, src, spitch, skip_margin,
            dx_start * (int32_t)up, dx_end * (int32_t)up, dmw * up,
            (int32_t)(col * 2 * up), up);
   return true;
}

/* A line again, from the picture or, where it had been the picture's and
 * is not now, from VRAM */
static void pm_pic_rescan(int32_t dest_line, uint32_t y, bool rgb24,
      bool was_slot, int32_t dx_start, int32_t dx_end, uint32_t dmw,
      int32_t fb_x, uint32_t start)
{
   const int32_t up = GPU.upscale_factor;

   if (     pm_pic.cur && !rgb24
         && pm_pic_scan(GPU.surface, dest_line, y, false, dx_start, dx_end,
            dmw, fb_x, start))
      return;
   if (!was_slot)
      return;
   if (GPU.role == GPU_ROLE_FRONT)
      gpu_thread_scanout(GPU.surface, dest_line, y, rgb24, false,
            dx_start * up, dx_end * up, dmw * (uint32_t)up, fb_x * up);
   else
      gpu_scanout_line(GPU.surface, dest_line, y, rgb24, false,
            dx_start * up, dx_end * up, dmw * (uint32_t)up, fb_x * up,
            GPU.vram, GPU.upscale_factor);
}

/* The frame's scan is over: lines scanned before the picture was there
 * are scanned again, the present is counted and the next one's picture
 * found. A present whose picture is not the one before's is a new
 * picture for the frontend */
static void pm_pic_frame_end(void)
{
   const uint64_t shown = pm_pic.cur ? pm_pic.cur->gen : 0;
   unsigned i;

   pm_pic.open = false;
   if (rhi_intf_is_type() == RHI_SOFTWARE && GPU.espec && GPU.surface)
   {
      if (pm_pic.cur && deferred_scanout_count)
      {
         /* both fields of the 480i picture that is scanned at the frame's
          * end */
         for (i = 0; i < deferred_scanout_count; i++)
         {
            const GPU_DeferredScanline *r = &deferred_scanouts[i];
            pm_pic_rescan(r->dest_line, (uint32_t)r->vram_y_native,
                  r->rgb24, true, r->dx_start, r->dx_end, (uint32_t)r->dmw,
                  r->fb_x, r->start);
            pm_pic_rescan(r->dest_line_other, (uint32_t)r->vram_y_other,
                  r->rgb24, true, r->dx_start, r->dx_end, (uint32_t)r->dmw,
                  r->fb_x, r->start);
            GPU.LineWidths[r->dest_line_other] = r->dmw;
         }
         deferred_scanout_count = 0;
         GPU_InvalidateScanoutCache();
      }
      else if (pm_pic.late)
         for (i = 0; i < pm_pic.nlines; i++)
         {
            const pm_pic_line_t *l = &pm_pic.line[i];
            pm_pic_rescan(l->dest_line, l->y, l->rgb24 != 0, l->slot != 0,
                  l->dx_start, l->dx_end, l->dmw, l->fb_x,
                  l->start);
         }
   }
   else if (rhi_intf_is_type() != RHI_SOFTWARE)
      rhi_intf_slot_show(pm_pic.cur ? (int)(pm_pic.cur - pm_pic.pool_e) : -1);
   if (shown != pm_pic.shown)
      GPU.display_possibly_dirty = true;
   pm_pic.shown   = shown;
   pm_pic.late    = false;
   pm_pic.nlines  = 0;
   pm_pic.counter = (pm_pic.counter + 1) & 0xFFFFFF;
   pm_pic_select();
}

/* Nothing scheduled, nothing drawn */
static void pm_pic_clear(void)
{
   pm_pic.rec    = false;
   pm_pic.nrects = 0;
   pm_pic.cur    = NULL;
   pm_pic.shown  = 0;
   pm_pic.late   = false;
   pm_pic.open   = false;
   pm_pic.nlines = 0;
   memset(pm_pic.slot, 0, sizeof(pm_pic.slot));
}

/* The stash and the pool, for VRAM as it is now or none: the pictures
 * there are gone, and the slots scheduled have lost theirs */
static void pm_pic_fit(bool on)
{
   const unsigned scale = GPU.upscale_factor;
   const size_t   plane = (size_t)1024 * 512 * scale * scale;
   unsigned i;

   gpu_thread_drain();
   free(pm_pic.mem);
   pm_pic.mem        = NULL;
   pm_pic.pool       = NULL;
   pm_pic.stage      = NULL;
   pm_pic.pool_words = 0;
   pm_pic.pool_head  = 0;
   pm_pic.rec        = false;
   pm_pic.nrects     = 0;
   pm_pic.cur        = NULL;
   pm_pic.shown      = 0;
   memset(pm_pic.pool_e, 0, sizeof(pm_pic.pool_e));
   for (i = 0; i < PM_PIC_SLOTS; i++)
      pm_pic.slot[i].lost = 1;
   if (!on)
   {
      memset(&pm_pic, 0, sizeof(pm_pic));
      return;
   }
   pm_pic.mem = (uint16_t *)malloc(((1 + PM_PIC_PLANES) * plane
         + PM_PIC_DATA_MAX / 2)
         * sizeof(uint16_t));
   if (!pm_pic.mem)
      return;
   pm_pic.scale      = (uint8_t)scale;
   pm_pic.pool       = pm_pic.mem + plane;
   pm_pic.pool_words = PM_PIC_PLANES * plane;
   pm_pic.stage      = pm_pic.pool + pm_pic.pool_words;
   /* the overlay has VRAM's shape, where the stash was */
   gpu_ov.plane      = pm_pic.mem;
   /* numbers no other run of the core gives its pictures */
   if (!pm_pic.gen_next)
      pm_pic.gen_next = ((uint64_t)cpu_features_get_perf_counter() << 24) | 1;
}

void GPU_PictureReset(void)
{
   pm_pic_clear();
   pm_pic_kept.head  = 0;
   pm_pic_kept.count = 0;
   pm_pic.counter = 0;
   pm_pic.used    = false;
   pm_pic.check   = false;
}

/* The port's first use: presents are counted from the frame it comes in,
 * whose scan may be under way */
static void pm_pic_use(void)
{
   if (pm_pic.used)
      return;
   pm_pic.used = true;
   if (GPU.sl_zero_reached)
   {
      pm_pic.open   = true;
      pm_pic.nlines = 0;
   }
}

static INLINE uint32_t pm_pic_read32(uint32_t address)
{
   if (PATCH_MEM_HAS(address))
      return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(address) & ~3u);
   return MASMEM_ReadU32(MainRAM, address & 0x1FFFFC);
}

uint32_t GPU_PictureRead(void)
{
   unsigned presents = 1, fields = 1;

   pm_pic_use();
   if (!patch_manager_stock_time(rhi_console_timing_fps(), &presents,
            &fields))
      presents = fields = 1;
   return pm_pic.counter | ((presents & 15) << 24) | ((fields & 15) << 28);
}

/* The lines of the present's scan gone by and the lines it has: a present
 * begins where a field's vertical blank begins (pm_pic_frame_end, from
 * gpu_update.h: the display's end where it is late in the field, else a
 * fixed line), so the place is the scanline from there; from the GPU's
 * registers alone, so a savestate has it */
uint32_t GPU_PicturePhase(void)
{
   const uint32_t lines = GPU.LinesPerField ? GPU.LinesPerField : 263;
   const bool pal       = (GPU.DisplayMode & DISP_PAL) != 0;
   uint32_t begin       = pal ? 308 : 256;
   if (GPU.VertEnd >= (pal ? 260u : 232u))
      begin = GPU.VertEnd;
   if (begin >= lines)
      begin = lines - 1;
   return ((GPU.scanline + lines - begin) % lines) | (lines << 16);
}

void GPU_Picture(uint32_t address)
{
   const uint32_t w0   = pm_pic_read32(address);
   const uint32_t w1   = pm_pic_read32(address + 4);
   const uint32_t w2   = pm_pic_read32(address + 8);
   const uint32_t w3   = pm_pic_read32(address + 12);
   const unsigned op   = w0 & 0xFF;
   const unsigned slot = (w0 >> 8) & 0xFF;
   const unsigned x    = w1 & 0xFFFF, y = w1 >> 16;
   const unsigned w    = w2 & 0xFFFF, h = w2 >> 16;
   uint32_t res        = 0;

   pm_pic_use();
   switch (op)
   {
      case PATCH_MANAGER_PICTURE_SAVE:
         pm_pic_end();
         if (     !pm_pic.mem || pm_pic.scale != GPU.upscale_factor
               || slot >= PM_PIC_SLOTS || !w || !h
               || x + w > 1024 || y + h > 512 || !CPU_InFree()
               || (rhi_intf_is_type() != RHI_SOFTWARE
                  && !rhi_intf_slot_begin()))
            break;
         /* (so that the game's lane coming back ends it) */
         gpu_lane_set(true);
         if (pm_pic.check)
            pm_pic.check_hash = pm_pic_hash();
         pm_pic.rec      = true;
         pm_pic.rec_slot = (uint8_t)slot;
         pm_pic.nrects   = 0;
         if (rhi_intf_is_type() == RHI_SOFTWARE)
         {
            /* drawn in the overlay, which has no tile yet */
            gpu_ov_on = true;
            if (GPU.role == GPU_ROLE_FRONT)
               gpu_thread_ov_begin();
            else
               memset(gpu_ov.own, 0, sizeof(gpu_ov.own));
         }
         pm_pic_keep(x, y, w, h);
         pm_pic.clip_open = true;
         res = 1;
         break;
      case PATCH_MANAGER_PICTURE_SHOW:
         if (slot >= PM_PIC_SLOTS)
            break;
         if (pm_pic.rec && pm_pic.rec_slot == slot)
         {
            const pm_pic_rect_t r = pm_pic.rect[0];
            const unsigned up     = GPU.upscale_factor;
            pm_pic_slot_t *s      = &pm_pic.slot[slot];
            pm_pic_entry_t *e     = pm_pic_alloc(r.w, r.h);

            s->valid = 0;
            /* a hardware renderer keeps the picture, under the place the
             * pool has for it */
            if (e && rhi_intf_is_type() != RHI_SOFTWARE
                  && !rhi_intf_slot_capture((unsigned)(e - pm_pic.pool_e),
                     r.x, r.y, r.w, r.h))
            {
               e->gen = 0;
               e      = NULL;
            }
            if (e)
            {
               if (rhi_intf_is_type() != RHI_SOFTWARE)
                  ;
               else if (GPU.role == GPU_ROLE_FRONT)
                  e->drawn = gpu_thread_ov_capture(pm_pic.pool + e->off, r.w * up,
                        r.x, r.y, r.w, r.h);
               else
                  gpu_ov_capture(&GPU, pm_pic.pool + e->off, r.w * up,
                        r.x, r.y, r.w, r.h);
               s->gen   = e->gen;
               s->w     = r.w;
               s->h     = r.h;
               s->valid = 1;
               s->lost  = 0;
            }
            pm_pic_end();
         }
         if (pm_pic.slot[slot].valid)
         {
            pm_pic.slot[slot].present = w3 & 0xFFFFFF;
            pm_pic.slot[slot].hold    = (w3 >> 24) & 15;
            /* a present gone by never comes */
            res = ((w3 - pm_pic.counter) & 0xFFFFFF) < 0x800000;
         }
         pm_pic_select();
         break;
      case PATCH_MANAGER_PICTURE_DROP:
         if (slot >= PM_PIC_SLOTS)
            break;
         if (pm_pic.rec && pm_pic.rec_slot == slot)
            pm_pic_end();
         pm_pic.slot[slot].valid = 0;
         pm_pic_select();
         res = 1;
         break;
      case PATCH_MANAGER_PICTURE_PART:
         if (!pm_pic.rec)
            break;
         if (slot > RHI_SLOT_LAYERS)
            break;
         if (slot)
            rhi_intf_slot_layer_part(slot, (float)(int16_t)x / 4096.0f,
                  (float)(int16_t)y / 4096.0f);
         else
            rhi_intf_slot_part((float)(int16_t)x / 4096.0f,
                  (float)(int16_t)y / 4096.0f);
         res = 1;
         break;
      case PATCH_MANAGER_PICTURE_CHECK:
         pm_pic.check = (w1 & 1) != 0;
         res = (pm_pic.mismatches > 0xFFFF ? 0xFFFF : pm_pic.mismatches)
            | ((pm_pic.refused > 0xFFFF ? 0xFFFF : pm_pic.refused) << 16);
         break;
      default:
         break;
   }
   if (!res && op >= PATCH_MANAGER_PICTURE_SAVE
         && op <= PATCH_MANAGER_PICTURE_DROP)
      pm_pic.refused++;

   address += 12;
   if (PATCH_MEM_HAS(address))
   {
      const uint32_t at = PATCH_MEM_OFFSET(address) & ~3u;
      MASMEM_WriteU32(PatchMem, at, res);
      CPU_CodeWritten(PSX_PATCH_MEM_BASE + at, 1);
   }
   else
   {
      address &= 0x1FFFFC;
      CPU_KeepRAMWrite(address);
      MASMEM_WriteU32(MainRAM, address, res);
      CPU_CodeWritten(0x80000000u | address, 1);
   }
}

/* The slots and the count of presents, in an optional section of their
 * own once the port has been used; with pixels, the pictures still to
 * come too, at the console's resolution, as far as PM_PIC_DATA_MAX
 * holds them. A state the frontend keeps for this run of the core needs
 * none: its pictures are in the pool under their numbers. Without
 * numbers the section is the console's alone, the same bytes on every
 * machine that ran the same, and a load in this run finds the pictures
 * by their slots' places (pm_pic_kept) */
int GPU_PictureStateAction(StateMem *sm, int load, int data_only, bool pixels,
      bool numbers)
{
   static uint32_t magic, counter, bytes, shown[2];
   static uint32_t size = PM_PIC_DATA_MAX;
   /* what the pictures have in a state's size: nothing but with the software
    * renderer, as no other's have pixels there */
   static uint32_t room;
   static uint32_t gen_lo[PM_PIC_SLOTS], gen_hi[PM_PIC_SLOTS];
   static uint32_t present[PM_PIC_SLOTS], wh[PM_PIC_SLOTS];
   static uint32_t flags[PM_PIC_SLOTS], at[PM_PIC_SLOTS];
   SFORMAT Regs[] =
   {
      SFVARN(magic, "magic"),
      SFVARN(counter, "counter"),
      SFVARN(bytes, "bytes"),
      SFARRAY32N(shown, 2, "shown"),
      /* slots 0..7, and those after them under names of their own, so
       * that states of either count load in the other's core */
      SFARRAY32N(gen_lo, 8, "gen_lo"),
      SFARRAY32N(gen_hi, 8, "gen_hi"),
      SFARRAY32N(present, 8, "present"),
      SFARRAY32N(wh, 8, "wh"),
      SFARRAY32N(flags, 8, "flags"),
      SFARRAY32N(at, 8, "at"),
      SFARRAY32N(gen_lo + 8, PM_PIC_SLOTS - 8, "gen_lo2"),
      SFARRAY32N(gen_hi + 8, PM_PIC_SLOTS - 8, "gen_hi2"),
      SFARRAY32N(present + 8, PM_PIC_SLOTS - 8, "present2"),
      SFARRAY32N(wh + 8, PM_PIC_SLOTS - 8, "wh2"),
      SFARRAY32N(flags + 8, PM_PIC_SLOTS - 8, "flags2"),
      SFARRAY32N(at + 8, PM_PIC_SLOTS - 8, "at2"),
      SFEND
   };
   SFORMAT Data[3];
   const unsigned up = GPU.upscale_factor;
   int ret = 1;
   unsigned i, px, py;

   Data[0].v     = &size;
   Data[0].size  = sizeof(size);
   Data[0].flags = MDFNSTATE_RLSB32;
   Data[0].name  = "size";
   Data[1].v     = pm_pic.stage;
   Data[1].flags = MDFNSTATE_RLSB16;
   Data[1].name  = "data";
   memset(&Data[2], 0, sizeof(SFORMAT));

   if (sm->sizing)
      room = pixels && rhi_intf_is_type() == RHI_SOFTWARE
         ? PM_PIC_DATA_MAX : 0;

   if (!load)
   {
      if (!sm->sizing && !pm_pic.used)
         return 1;
      if (!sm->sizing)
         gpu_thread_drain();
      magic    = 1;
      counter  = pm_pic.counter;
      bytes    = 0;
      shown[0] = numbers ? (uint32_t)pm_pic.shown : 0;
      shown[1] = numbers ? (uint32_t)(pm_pic.shown >> 32) : 0;
      if (!sm->sizing && !numbers && pm_pic_find(pm_pic.shown))
         pm_pic_kept_add(pm_pic.counter, PM_PIC_KEPT_SHOWN, 0, 0,
               pm_pic.shown);
      for (i = 0; i < PM_PIC_SLOTS; i++)
      {
         const pm_pic_slot_t  *s = &pm_pic.slot[i];
         const pm_pic_entry_t *e = s->lost ? NULL : pm_pic_find(s->gen);
         const uint32_t        n = (uint32_t)s->w * s->h * 2;

         gen_lo[i]  = numbers ? (uint32_t)s->gen : 0;
         gen_hi[i]  = numbers ? (uint32_t)(s->gen >> 32) : 0;
         present[i] = s->present | ((uint32_t)s->hold << 24);
         wh[i]      = s->w | ((uint32_t)s->h << 16);
         flags[i]   = s->valid | ((e || !numbers) ? 0u : 2u);
         at[i]      = ~0u;
         if (!sm->sizing && !numbers && s->valid && e)
            pm_pic_kept_add(pm_pic.counter, i, present[i], wh[i], s->gen);
         if (     sm->sizing || !pixels || !s->valid || !e || !pm_pic.stage
               || rhi_intf_is_type() != RHI_SOFTWARE
               || ((s->present - pm_pic.counter) & 0xFFFFFF) >= 0x800000
               || bytes + n > room)
            continue;
         for (py = 0; py < s->h; py++)
         {
            const uint16_t *src = pm_pic.pool + e->off
               + (size_t)py * up * e->w * up;
            uint16_t *dst = pm_pic.stage + bytes / 2 + (size_t)py * s->w;
            if (up == 1)
               memcpy(dst, src, (size_t)s->w * sizeof(uint16_t));
            else
               for (px = 0; px < s->w; px++)
                  dst[px] = src[px * up];
         }
         at[i]  = bytes;
         bytes += n;
      }
      if (sm->sizing)
         bytes = room;
      ret &= MDFNSS_StateAction(sm, load, data_only, Regs, "PMPIC");
      if (bytes && (pm_pic.stage || sm->sizing))
      {
         Data[1].size = bytes;
         if (sm->sizing)
            Data[1].v = &size;      /* (not looked at) */
         ret &= MDFNSS_StateAction(sm, load, data_only, Data, "PMPICD");
      }
      return ret;
   }

   magic = 0;
   bytes = 0;
   /* (a state of fewer slots has nothing for the rest) */
   memset(flags, 0, sizeof(flags));
   ret  &= MDFNSS_StateActionOptional(sm, load, data_only, Regs, "PMPIC");
   pm_pic_clear();
   pm_pic.counter = 0;
   pm_pic.used    = false;
   if (!magic)
      return ret;
   if (bytes > PM_PIC_DATA_MAX || (bytes & 1) || !pm_pic.stage)
      bytes = 0;
   if (bytes)
   {
      Data[1].size = bytes;
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, Data,
            "PMPICD");
   }
   gpu_thread_drain();
   pm_pic.used    = true;
   pm_pic.counter = counter & 0xFFFFFF;
   pm_pic.shown   = shown[0] | ((uint64_t)shown[1] << 32);
   if (!pm_pic.shown)
      pm_pic.shown = pm_pic_kept_find(pm_pic.counter, PM_PIC_KEPT_SHOWN,
            0, 0);
   if (!pm_pic_find(pm_pic.shown))
      pm_pic.shown = 0;
   for (i = 0; i < PM_PIC_SLOTS; i++)
   {
      pm_pic_slot_t *s = &pm_pic.slot[i];
      const pm_pic_entry_t *e;

      s->gen     = gen_lo[i] | ((uint64_t)gen_hi[i] << 32);
      if (!s->gen && (flags[i] & 1))
         s->gen  = pm_pic_kept_find(pm_pic.counter, i, present[i], wh[i]);
      s->present = present[i] & 0xFFFFFF;
      s->hold    = (present[i] >> 24) & 15;
      s->w       = (uint16_t)wh[i];
      s->h       = (uint16_t)(wh[i] >> 16);
      s->valid   = flags[i] & 1;
      s->lost    = 1;
      if (!s->valid || !s->w || !s->h)
      {
         s->valid = 0;
         continue;
      }
      e = (flags[i] & 2) ? NULL : pm_pic_find(s->gen);
      if (e && e->w == s->w && e->h == s->h)
         s->lost = 0;
      else if (   up == 1 && rhi_intf_is_type() == RHI_SOFTWARE
               && at[i] < bytes && !(at[i] & 1)
               && (uint32_t)s->w * s->h * 2 <= bytes - at[i])
      {
         /* its pixels, which at the console's resolution are the
          * picture's own */
         pm_pic_entry_t *n = pm_pic_alloc(s->w, s->h);
         if (n)
         {
            /* (the state's own pixels are next in the stage) */
            memcpy(pm_pic.pool + n->off, pm_pic.stage + at[i] / 2,
                  (size_t)s->w * s->h * sizeof(uint16_t));
            s->gen  = n->gen;
            s->lost = 0;
         }
      }
      if (s->lost)
         pm_pic.lost++;
   }
   pm_pic_select();
   return ret;
}

/* The surface the frame started on, while on a loan. */
static MDFN_Surface *loan_own;

/* Start of the frame proper: move to the loan if the frame fits it,
 * bringing along the rows scanned out before this point. */
static void EnterLoan(bool fits)
{
   MDFN_Surface *own  = GPU.surface;
   MDFN_Surface *loan = GPU.espec->loan;
   const int32_t scale = GPU.upscale_factor;
   int32_t line;

   if (!loan || own == loan)
      return;
   if (!fits)
   {
      GPU.espec->loan = NULL;
      return;
   }

   for (line = 0; line < GPU.espec->loan_h && line < GPU_DEST_LINE_MAX; line++)
   {
      unsigned i;
      if (row_written[line] != ROW_OWN)
         continue;
      for (i = 0; i < (unsigned)scale; i++)
      {
         const int32_t row = line * scale + (int32_t)i;
         if (row >= loan->h)
            break;
         /* The GPU thread scanned those rows out, so it moves them */
         if (GPU.role == GPU_ROLE_FRONT)
            gpu_thread_copy(loan->pixels + (size_t)row * loan->pitchinpix,
                  own->pixels + (size_t)row * own->pitchinpix + loan->x0,
                  (size_t)loan->w * sizeof(uint32_t));
         else
            memcpy(loan->pixels + (size_t)row * loan->pitchinpix,
                  own->pixels + (size_t)row * own->pitchinpix + loan->x0,
                  (size_t)loan->w * sizeof(uint32_t));
      }
   }

   loan_own           = own;
   GPU.surface        = loan;
   GPU.espec->surface = loan;
   GPU_InvalidateScanoutCache();
   scanout_cache_surface = loan;
}

/* Back to the frame's own surface, unless something is already drawn
 * in the loan; the driver then finds the frame does not fit it. */
static void LeaveLoan(void)
{
   int32_t line;

   for (line = 0; line < GPU_DEST_LINE_MAX; line++)
      if (row_written[line] == ROW_LOAN)
         return;

   GPU.surface        = loan_own;
   GPU.espec->surface = loan_own;
   GPU.espec->loan    = NULL;
}

bool GPU_LoanComplete(int32_t lines)
{
   int32_t line;
   if (loan_short || lines > GPU_DEST_LINE_MAX)
      return false;
   for (line = 0; line < lines; line++)
      if (row_written[line] == ROW_NONE)
         return false;
   return true;
}

enum
{
   GPU_UPD_EVENT,    /* the GPU's own event (or ForceEventUpdates) */
   GPU_UPD_PASSIVE,  /* another device's event: idle schedule untouched */
   GPU_UPD_CATCHUP   /* a wake bringing the state to a grid point */
};

static int32_t GPU_UpdateInt(const int32_t sys_timestamp, int mode);
static int32_t GPU_UpdateIntStock(const int32_t sys_timestamp, int mode);

static int32_t GPU_UpdateGame(const int32_t sys_timestamp)
{
   return GPU_UpdateInt(sys_timestamp, GPU_UPD_EVENT);
}

void GPU_UpdatePassive(const int32_t sys_timestamp)
{
   /* Another device's update may already have carried the state past
    * this point; the state is exact over any span, so nothing is lost. */
   if(sys_timestamp < GPU.lastts
         || (sys_timestamp == GPU.lastts
            && !(gpu_stock.on && gpu_stock.pend)))
      return;
   if(gpu_stock.on)
      GPU_UpdateIntStock(sys_timestamp, GPU_UPD_PASSIVE);
   else
      GPU_UpdateInt(sys_timestamp, GPU_UPD_PASSIVE);
}

/* The next regular grid point after a virtual one, as GPU_Update()
 * would have scheduled it from there: EventCycles later, or the end of
 * the line if that comes first. */
static INLINE int32_t GPU_NextGridPoint(const int32_t at)
{
   int32_t nt = at + EventCycles;

   if(nt >= GPU.idle_line_end)
      nt = GPU.idle_line_end;

   return nt;
}

/* Bring the state to the last grid point the cadence ran. It is exact
 * over any span, so one update lands where the skipped updates would
 * have - unless another device's update already carried it past. */
static void GPU_CatchUp(void)
{
   if(gpu_stock.on)
   {
      gpu_stock_sync_left();
      if(GPU.idle_last > GPU.lastts)
         GPU_UpdateIntStock(GPU.idle_last, GPU_UPD_CATCHUP);
   }
   else if(GPU.idle_last > GPU.lastts)
      GPU_UpdateInt(GPU.idle_last, GPU_UPD_CATCHUP);
}

/* From the last grid point before the line's end on the event is real, at
 * that end */
void GPU_VirtualToEnd(const int32_t last)
{
   GPU.idle_last    = last;
   GPU.idle_virtual = false;
   /* and the processor goes past it, where it is an end it does not see */
   if(GPU.seen_ts > GPU.idle_line_end)
   {
      GPU.lazy = true;
      PSX_EventLazy(PSX_EVENT_GPU, true, GPU.seen_ts);
   }
   PSX_EventVirtual(PSX_EVENT_GPU, false);
}

static int32_t GPU_VirtualAdvanceGame(const int32_t event_time)
{
   int32_t nt;

   GPU.idle_last = event_time;
   nt = GPU_NextGridPoint(event_time);

   if(nt == GPU.idle_line_end)
   {
      /* The line ends there: that update is real, and a write before
       * it must see the state as of this grid point. DMA stays idle if
       * the GPU still has nothing to do after that update. */
      GPU_CatchUp();
      GPU_VirtualToEnd(event_time);
   }

   return nt;
}

bool GPU_EventVirtual(void)
{
   return GPU.idle_virtual;
}

void GPU_VirtualRun(const int32_t last)
{
   GPU.idle_last = last;
}

/* The virtual events from 'at' up to 'now' are run: the next one's time, or 0,
 * and none is, where one is the last in its line or the next is after
 * 'before' */
int32_t GPU_IdleStep(int32_t at, const int32_t now, const int32_t before)
{
   if(now - at >= EventCycles)
      at += (now - at) / EventCycles * EventCycles;
   if(at >= GPU.idle_line_end - EventCycles || at > before - EventCycles)
      return 0;
   gpu_lane_set(false);
   GPU.idle_last = at;
   return at + EventCycles;
}

/* The end of the line an idle GPU's virtual events lead to */
int32_t GPU_IdleLineEnd(void)
{
   return GPU.idle_line_end;
}

/* The end of the line's part the display is in, as of the last event */
int32_t GPU_PartEndTS(void)
{
   return GPU.part_end;
}

/* Where the processor stops for them */
int32_t GPU_IdleSeenTS(void)
{
   return GPU.seen_ts;
}

static void gpu_unlazy_event(void)
{
   if (!GPU.lazy)
      return;
   GPU.lazy = false;
   PSX_EventLazy(PSX_EVENT_GPU, false, 0);
}

/* The processor may change what it sees of the lines: it stops for the
 * event again, which looks anew */
static void gpu_see_idle_line(void)
{
   GPU.seen_known = false;
   if (GPU.idle_virtual && GPU.seen_ts != GPU.idle_line_end)
   {
      GPU.seen_ts = GPU.idle_line_end;
      PSX_EventVirtual(PSX_EVENT_GPU, true);
   }
}

void GPU_Unlazy(void)
{
   gpu_see_idle_line();
   gpu_unlazy_event();
}

/* The processor waits for the next event, which may be for a line: it stops
 * where the line's part ends, whatever it sees of that */
void GPU_SeeLineEnd(void)
{
   gpu_see_idle_line();
   if (GPU.lazy)
      PSX_EventLazy(PSX_EVENT_GPU, true, GPU.part_end);
}

/* Whether a GPU's update between the ends of a line's part can make an
 * interrupt: GP0(1Fh) waiting in the FIFO, as far as a word's top byte
 * says (a parameter that looks like it only keeps the event real) */
static INLINE bool gpu_fifo_irq_word(void)
{
   uint32_t i;
   for (i = 0; i < GPU_BlitterFIFO.in_count; i++)
      if ((GPU_BlitterFIFO.data[(GPU_BlitterFIFO.read_pos + i)
               & FASTFIFO_SIZE_MASK] >> 24) == 0x1F)
         return true;
   return false;
}

bool GPU_FIFOMayInterrupt(void)
{
   return gpu_fifo_irq_word();
}

/* When the display comes to a line that the processor sees something of
 * without looking: the vertical blank's interrupt, the end of a run, or a new
 * field, from which on the lines are counted anew. next_dt from now a line's
 * part ends. The others' ends run where the processor next stops or looks,
 * unless a timer or a light gun can make an interrupt of them. */
static int32_t GPU_NextSeen(const int32_t sys_timestamp, const int32_t next_dt)
{
   const bool pal = (GPU.DisplayMode & DISP_PAL) != 0;
   const uint32_t lines = GPU.LinesPerField;
   const uint32_t line  = GPU.scanline;
   uint32_t seen, ahead, clocks;

   if (GPU.seen_known && GPU.seen_ts >= sys_timestamp + next_dt)
      return GPU.seen_ts;
   GPU.seen_known = false;

   /* (after power on the display is in a blank whose interrupt the next line
    * makes) */
   if (     TIMER_LinesSeen()
         || (GPU.InVBlank && !IRQ_Asserted(IRQ_VBLANK))
         || (pal && fast_pal) || line >= lines
         || FrontIO_ReadsScanout(PSX_FIO))
      return sys_timestamp + next_dt;

   seen = lines;                          /* the next field's first */
#define GPU_SEEN(at) \
   do { \
      const uint32_t at_ = (at); \
      if (at_ > line && at_ < seen) \
         seen = at_; \
   } while(0)
   GPU_SEEN(GPU.VertEnd);
   GPU_SEEN(pal ? 308u : 256u);
   GPU_SEEN(lines - 1);
#undef GPU_SEEN
   ahead  = seen - line - 1;

   /* the rest of this line, its blank too, and those between: every other
    * one of NTSC's is a clock longer */
   clocks = GPU.LineClockCounter + (GPU.LinePhase ? 0 : 200)
      + ahead * (pal ? 3405 : 3412)
      + (pal ? 0 : (ahead + (GPU.PhaseChange ? 1 : 0)) / 2);

   GPU.seen_ts    = sys_timestamp + (int32_t)((((uint64_t)clocks << 16)
            - GPU.GPUClockCounter + GPU.GPUClockRatio - 1)
         / GPU.GPUClockRatio);
   GPU.seen_known = true;
   return GPU.seen_ts;
}

static void GPU_WakeVirtualGame(void)
{
   if(!GPU.idle_virtual)
      return;

   GPU_CatchUp();

   GPU.idle_virtual = false;
   PSX_EventVirtual(PSX_EVENT_GPU, false);
}

void GPU_WakeFromIdle(bool from_cpu)
{
   PSX_WakeVirtual(from_cpu);
}

/* The console's own */
#define GPU_UPDATE_NAME GPU_UpdateInt
#define GPU_UPDATE_STOCK 0
#include "gpu_update.h"
#undef GPU_UPDATE_NAME
#undef GPU_UPDATE_STOCK

/* And with a disc that has patches */
#define GPU_UPDATE_NAME GPU_UpdateIntStock
#define GPU_UPDATE_STOCK 1
#include "gpu_update.h"
#undef GPU_UPDATE_NAME
#undef GPU_UPDATE_STOCK

void GPU_StartFrame(EmulateSpecStruct *espec_arg)
{
   GPU.sl_zero_reached = false;
   GPU.espec           = espec_arg;
   GPU.surface         = GPU.espec->surface;
   GPU.DisplayRect     = &GPU.espec->DisplayRect;
   GPU.LineWidths      = GPU.espec->LineWidths;
   memset(row_written, 0, sizeof(row_written));
   loan_short = false;

   /* Discard any deferred-scanout records left over from a
    * previous frame.  Start of a fresh frame, fresh records. */
   deferred_scanout_count = 0;
}

/*
 * Process the per-frame deferred-scanout records collected during
 * Update().  Called from libretro.c's retro_run() right after
 * CPU_Run() returns, i.e. after the rasteriser is done for this
 * frame.  At that point VRAM holds the settled frame contents and
 * the recorded VRAM-y addresses can be safely read into the
 * surface without racing the rasteriser.
 *
 * No-op when no records are pending (which is the common case -
 * the immediate-scanout path in Update() is what runs unless
 * psx_gpu_rasterize_both_fields is set + SW renderer + 480i).
 */
bool GPU_DeferredScanoutWhole(int32_t lines, int32_t *dmw)
{
   uint8_t  seen[GPU_DEST_LINE_MAX];
   int32_t  filled = 0;
   unsigned r;

   if (!deferred_scanout_count || lines <= 0 || lines > GPU_DEST_LINE_MAX)
      return false;

   memset(seen, 0, (size_t)lines);
   *dmw = deferred_scanouts[0].dmw;

   for (r = 0; r < deferred_scanout_count; r++)
   {
      const GPU_DeferredScanline *rec = &deferred_scanouts[r];
      int32_t line[2];
      int     k;

      if (rec->dmw != *dmw)
         return false;
      line[0] = rec->dest_line;
      line[1] = rec->dest_line_other;
      for (k = 0; k < 2; k++)
      {
         if (line[k] < 0 || line[k] >= lines)
            return false;
         if (!seen[line[k]])
         {
            seen[line[k]] = 1;
            filled++;
         }
      }
   }
   return filled == lines;
}

void GPU_FlushDeferredScanout(MDFN_Surface *target)
{
   const int32_t up = GPU.upscale_factor;
   int32_t   pitch_pix;
   uint32_t *pixels;
   unsigned r;

   /* Fast path and HW-renderer safety:  with no deferred records
    * there's nothing to flush, and dereferencing GPU.surface below
    * would crash on the HW renderers where alloc_surface() now
    * skips the SW surface allocation.  Records are only ever
    * appended in the SW path, so count == 0 implies "no surface
    * needed". */
   if (deferred_scanout_count == 0)
      return;

   gpu_thread_drain();

   if (target)
   {
      /* A frontend buffer the picture is cut to; every row of it is
       * written (GPU_DeferredScanoutWhole), margins included. The
       * core's own surface and its margin cache are left alone. */
      for (r = 0; r < deferred_scanout_count; r++)
      {
         const GPU_DeferredScanline *rec = &deferred_scanouts[r];
         int field;

         for (field = 0; field < 2; field++)
         {
            const int32_t  dest_line = field ? rec->dest_line_other : rec->dest_line;
            const uint32_t y_up      = (uint32_t)(field ? rec->vram_y_other
                                                        : rec->vram_y_native) * up;
            unsigned i;

            for (i = 0; i < (unsigned)up; i++)
            {
               const int32_t row = (dest_line * up) + (int32_t)i;
               if (row >= target->h)
                  break;
               ScanoutRow(target,
                     target->pixels + (size_t)row * target->pitchinpix,
                     rec->rgb24, GPU.vram + (y_up + i) * GPU.vram_pitch,
                     rec->dx_start * up, rec->dx_end * up,
                     (uint32_t)rec->dmw * up, rec->fb_x * up,
                     up, false);
            }
         }
         GPU.LineWidths[rec->dest_line_other] = rec->dmw;
      }
      deferred_scanout_count = 0;
      return;
   }

   ScanoutCacheTarget(GPU.surface);
   pitch_pix = GPU.surface->pitch32;
   pixels    = GPU.surface->pixels;

   for (r = 0; r < deferred_scanout_count; r++)
   {
      const GPU_DeferredScanline *rec = &deferred_scanouts[r];
      const uint32_t udmw      = (uint32_t)rec->dmw      * up;
      const int32_t  udx_start = rec->dx_start * up;
      const int32_t  udx_end   = rec->dx_end   * up;
      const int32_t  ufb_x     = rec->fb_x     * up;
      int field;

      /* Two passes: this-field row, then opposite-field row.
       * Both populate the surface from CURRENT-frame VRAM, so the
       * displayed image is a single-instant snapshot rather than
       * a temporal interleave between the two fields. */
      for (field = 0; field < 2; field++)
      {
         const int32_t  dest_line = field ? rec->dest_line_other : rec->dest_line;
         const uint32_t y_up      = (uint32_t)(field ? rec->vram_y_other
                                                     : rec->vram_y_native) * up;
         /* Margin zero-fill skip - same rationale as the immediate-
          * scanout path.  Both fields' rows are checked / updated
          * independently because they live at different dest_lines
          * in the surface. */
         const bool skip_margin =
                dest_line >= 0
             && dest_line < GPU_DEST_LINE_MAX
             && scanout_cache[dest_line].valid
             && scanout_cache[dest_line].dx_start == rec->dx_start
             && scanout_cache[dest_line].dx_end   == rec->dx_end
             && scanout_cache[dest_line].dmw      == (uint32_t)rec->dmw;
         unsigned i;

         for (i = 0; i < (unsigned)up; i++)
         {
            const uint16_t *src = GPU.vram +
               (y_up + i) * GPU.vram_pitch;
            uint32_t *dest = pixels +
               (size_t)(((dest_line * up) + i)) * pitch_pix;
            uint32_t x;

            if (!skip_margin)
               memset(dest, 0, udx_start * sizeof(uint32_t));

            ReorderRGB_Var(
                  RED_SHIFT,
                  GREEN_SHIFT,
                  BLUE_SHIFT,
                  rec->rgb24,
                  src,
                  dest,
                  udx_start,
                  udx_end,
                  ufb_x,
                  up);

            if (!skip_margin)
               for (x = (uint32_t)udx_end; x < udmw; x++)
                  dest[x] = 0;
         }

         if (dest_line >= 0 && dest_line < GPU_DEST_LINE_MAX)
         {
            scanout_cache[dest_line].dx_start = rec->dx_start;
            scanout_cache[dest_line].dx_end   = rec->dx_end;
            scanout_cache[dest_line].dmw      = (uint32_t)rec->dmw;
            scanout_cache[dest_line].valid    = true;
         }
      }

      /* Make sure both rows in LineWidths report the same width
       * (the per-scanline path only set LineWidths[dest_line]). */
      GPU.LineWidths[rec->dest_line_other] = rec->dmw;
   }

   deferred_scanout_count = 0;
}


/* sizing: the state is only being measured (retro_serialize_size), its
 * bytes never read, so nothing has to be brought up to date for it. */
/* A managed state's snapshot of VRAM as the hardware renderer held it,
 * put back in place of uploading the state's 1x VRAM. */
static bool     gpu_snapshot_on, gpu_snapshot_restoring, gpu_snapshot_saved;
static uint32_t gpu_snapshot_slot, gpu_snapshot_gen;
/* The CLUT going into a state (gpu_save_clut) */
static uint16_t gpu_state_clut[256];

bool GPU_UploadOpen(void)
{
   return GPU.InCmd == INCMD_FBWRITE;
}

void GPU_RestoreStateP1(bool load, bool sizing)
{
   unsigned i;
   gpu_thread_settle();
   /* The idle schedule is not part of a state; the ForceEventUpdates()
    * after a load puts the GPU on a fresh grid, as it always has. */
   if (load && GPU.idle_virtual)
   {
      GPU.idle_virtual = false;
      PSX_EventVirtual(PSX_EVENT_GPU, false);
   }
   if (load)
      GPU_Unlazy();

   /* A managed state that took a snapshot carries the GPU's VRAM there:
    * the readback below would only fetch what the snapshot holds. */
   if (!load && !sizing && !rhi_intf_has_software_renderer()
         && !gpu_snapshot_saved)
   {
      /* Pure hardware renderer: the composited framebuffer lives only on the
       * GPU. CPU-side GPU.vram is coherent solely where the game issued an
       * FBRead (see Command_FBRead) or CPU-uploaded, so anything the GPU
       * rendered but the game never read back is stale here. Without this,
       * the savestate below (which reads GPU.vram) serializes that stale
       * data as garbage, and it reloads corrupt in every colour mode. Sync
       * the whole framebuffer back from the GPU before capture; the coherence
       * tracker still skips the transfer for regions that are already clean.
       *
       * A CPU->VRAM transfer still in flight has written its pixels so far to
       * GPU.vram but reaches the GPU only when it completes, so the readback
       * would overwrite them with what the GPU held before. Hand the written
       * part to the GPU first. The completing upload sends the whole rect
       * again, which writes the same values. */
      if (GPU.InCmd == INCMD_FBWRITE)
         gpu_upload_so_far();
      rhi_intf_read_vram_state(GPU.vram);
   }

   if (GPU.upscale_factor == 1)
   {
      /* No upscaling, we can dump the VRAM contents directly */
      vram_new = GPU.vram;
   }
   else
   {
      /* We have increased internal resolution, savestates are always */
      /* made at 1x for compatibility. The 1MB scratch is exposed to */
      /* MDFNSS_StateAction via SFARRAY16N below; if this allocation */
      /* fails the SFARRAY16N would deref NULL, so we leave vram_new */
      /* at NULL and the StateAction caller is responsible for noticing */
      /* (an upcoming change will surface the failure to libretro). */
      vram_new = state_vram_1x;

      if (vram_new && !load && !sizing)
      {
         unsigned y;
         /* We must downscale the current VRAM contents back to 1x */
         for (y = 0; y < 512; y++)
         {
            unsigned x;
            for (x = 0; x < 1024; x++)
               vram_new[y * 1024 + x] = texel_fetch(&GPU, x, y);
         }
      }
   }

   for(i = 0; i < 256; i++)
   {
      unsigned j;
      TexCache_Tag[i] = GPU.TexCache[i].Tag;
      /* where the drawing charges its time from the cache itself its own
       * tags are the timing tags; else the timing walk's (gpu_set_role) */
      TexCache_TimingTag[i] = GPU.timing == GPU_TIMING_RASTER
         ? GPU.TexCache[i].Tag : GPU.TexCacheTimingTag[i];

      for(j = 0; j < 4; j++)
         TexCache_Data[i][j] = GPU.TexCache[i].Data[j];

   }
}

void GPU_RestoreStateP2(bool load)
{
   if (GPU.upscale_factor > 1)
   {
      if (load && vram_new)
      {
         sw_vram_mark(0, 512);
         gpu_seed_vram(vram_new, 1);
      }

      vram_new = NULL;
   }
}

static void gpu_restore_state_p3(bool upload_all, bool restore_vram);
static void gpu_restore_state_snapshot(void);

static int gpu_full_upload = -1;

static bool gpu_full_vram_upload(void)
{
   if (gpu_full_upload < 0)
   {
      const char *e   = getenv("BEETLE_FULL_VRAM_UPLOAD");
      gpu_full_upload = (e && *e && *e != '0') ? 1 : 0;
   }
   return gpu_full_upload != 0;
}

void GPU_RestoreStateP3(bool restore_vram)
{
   gpu_restore_state_p3(true, restore_vram);
}


static void gpu_restore_state_snapshot(void)
{
   gpu_snapshot_restoring = true;
   gpu_restore_state_p3(false, true);
   gpu_snapshot_restoring = false;
}

/* The state being saved has its VRAM in a snapshot: GPU.vram is saved as
 * it is, without bringing it up to date from the GPU first. */
void GPU_SetStateSnapshotSaved(bool on)
{
   gpu_snapshot_saved = on;
}

void GPU_SetStateSnapshot(bool on, uint32_t slot, uint32_t gen)
{
   gpu_snapshot_on   = on;
   gpu_snapshot_slot = slot;
   gpu_snapshot_gen  = gen;
}

/* Upload rows [y0, y1) of each run of set 32-pixel column groups. */
static void gpu_upload_cols(uint32_t cols, unsigned y0, unsigned y1)
{
   unsigned g = 0;
   while (cols)
   {
      unsigned n = 0;
      while (!(cols & 1u))
      {
         cols >>= 1;
         g++;
      }
      while (cols & 1u)
      {
         cols >>= 1;
         n++;
      }
      rhi_intf_load_image(g * 32, y0, n * 32, y1 - y0, GPU.vram, 0,
            false, false);
      g += n;
   }
}

/* Hand the hardware renderer the VRAM rows a diff load changed, in bands
 * of 16 rows cut to runs of changed 32-pixel column groups, a band joining
 * the one above when it continues it over the same columns. Rows the load
 * left alone already hold the same pixels on the GPU - at its internal
 * resolution, which a re-upload of the 1x copy would throw away. With
 * `dirty` the GPU matches GPU.vram only where the coherence map says so,
 * and its dirty blocks go up as well. */
static void gpu_upload_changed_rows(bool dirty)
{
   unsigned band, py0 = 0, py1 = 0;
   uint32_t pcols = 0;

   for (band = 0; band < 512; band += 16)
   {
      unsigned y, y0 = 512, y1 = 0;
      uint32_t cols = 0;

      if (dirty)
      {
         uint32_t d0 = rhi_intf_vram_dirty_groups(band >> 3);
         uint32_t d1 = rhi_intf_vram_dirty_groups((band >> 3) + 1);
         if (d0)
         {
            y0 = band;
            y1 = band + 8;
         }
         if (d1)
         {
            if (!d0)
               y0 = band + 8;
            y1 = band + 16;
         }
         cols = d0 | d1;
      }

      for (y = band; y < band + 16; y++)
      {
         uint16_t e = state_vram_rows[y];
         if (!(e & MDFNSS_DIFF_CHANGED))
            continue;
         /* 64-byte blocks are the 32-pixel groups. */
         cols |= (uint32_t)(2u << MDFNSS_DIFF_LAST(e))
               - (1u << MDFNSS_DIFF_FIRST(e));
         if (y < y0)
            y0 = y;
         if (y1 < y + 1)
            y1 = y + 1;
      }

      if (!cols)
         continue;
      if (cols == pcols && y0 == py1)
      {
         py1 = y1;
         continue;
      }
      gpu_upload_cols(pcols, py0, py1);
      pcols = cols;
      py0   = y0;
      py1   = y1;
   }
   gpu_upload_cols(pcols, py0, py1);
}

/* The place and size of the CLUT the GPU has fetched, false for none. With
 * its first 16 entries from another, it is that one. */
static bool gpu_clut_selected(uint16_t *x, uint16_t *y, unsigned *count)
{
   if ((GPU.CLUT_Cache_VB & 0xFFFF) == 0xFFFF)
      return false;
   *x     = (uint16_t)((GPU.CLUT_Cache_VB & 0x3f) << 4);
   *y     = (uint16_t)((GPU.CLUT_Cache_VB >> 6) & 0x1ff);
   *count = (GPU.CLUT_Cache_VB >> 16) == (GPU.CLUT_Cache_VB & 0xFFFF)
      ? 256 : 16;
   return true;
}

/* The fetched CLUT for a state being saved. The Software renderer's is
 * GPU.CLUT_Cache. Without it GPU.vram, where that was fetched from, need
 * not have been what the GPU drew there: the hardware renderer is asked,
 * and where it says that VRAM still has the CLUT, VRAM was read back. It
 * keeps one CLUT: what is left of another is taken from VRAM as well. */
static void gpu_save_clut(uint16_t *clut)
{
   uint16_t x, y;
   unsigned count, i;
   bool     live = false;

   memcpy(clut, GPU.CLUT_Cache, sizeof(GPU.CLUT_Cache));
   if (     !rhi_intf_has_software_renderer() && !gpu_snapshot_saved
         && GPU.upscale_factor == 1 && gpu_clut_selected(&x, &y, &count)
         && count == 16 && (GPU.CLUT_Cache_VB >> 16) != 0xFFFF)
   {
      const uint32_t rest = GPU.CLUT_Cache_VB >> 16;
      for (i = 16; i < 256; i++)
         clut[i] = GPU.vram[(rest >> 6) * 1024 + ((((rest & 0x3F) << 4) + i) & 1023)];
   }
   if (     rhi_intf_has_software_renderer() || gpu_snapshot_saved
         || GPU.upscale_factor != 1
         || !gpu_clut_selected(&x, &y, &count)
         || !rhi_intf_read_clut_cache(x, y, count, clut, &live) || !live)
      return;
   for (i = 0; i < count; i++)
      clut[i] = GPU.vram[y * 1024 + ((x + i) & 1023)];
}

/* CLUT_Cache_VB as states had it: a CLUT's place, and bit 16 for one of 256
 * colours */
static uint32_t gpu_clut_tag_old(uint32_t held)
{
   const uint32_t first = held & 0xFFFF;
   if (first == 0xFFFF)
      return ~0U;
   return first | ((held >> 16) == first ? 0x10000 : 0);
}

static uint32_t gpu_clut_tag_from_old(uint32_t old)
{
   if (old == ~0U)
      return ~0U;
   return (old & 0x7FFF) | ((old >> 16) ? (old & 0x7FFF) << 16 : 0xFFFF0000U);
}

/* A loaded state's CLUT for the hardware renderer, which has just been
 * given the state's VRAM. One that VRAM no longer has goes up first and
 * the row as it is over it: the renderer then keeps the entries aside, as
 * it does when a game writes over a CLUT in use. */
static void gpu_restore_clut(void)
{
   uint16_t x, y;
   unsigned count, i;

   if (     rhi_intf_is_type() == RHI_SOFTWARE || GPU.upscale_factor != 1
         || !gpu_clut_selected(&x, &y, &count))
      return;
   for (i = 0; i < count; i++)
      if (GPU.CLUT_Cache[i] != GPU.vram[y * 1024 + ((x + i) & 1023)])
         break;
   if (i < count)
      rhi_intf_load_image(x, y, (uint16_t)count, 1, GPU.CLUT_Cache, count, false, false);
   rhi_intf_select_clut_cache(x, y, count);
   if (i < count)
      rhi_intf_load_image(x, y, (uint16_t)count, 1, GPU.vram, 0, false, false);
}

static void gpu_restore_state_p3(bool upload_all, bool restore_vram)
{
   unsigned i;
   /* the state's display mode has a say in it, and then the tags are its */
   gpu_set_role(&GPU, GPU.role);
   for(i = 0; i < 256; i++)
   {
      unsigned j;
      GPU.TexCache[i].Tag = TexCache_Tag[i];
      /* a state from before the timing tags starts them from the cache's */
      GPU.TexCacheTimingTag[i] = TexCache_TimingTag[0] == TIMING_TAG_ABSENT
         ? TexCache_Tag[i] : TexCache_TimingTag[i];

      for(j = 0; j < 4; j++)
         GPU.TexCache[i].Data[j] = TexCache_Data[i][j];
   }
   /* TexCache was rewritten directly; drop the same-line shortcut so it
    * cannot reference a pre-restore line. */
   GPU.last_tex_line = ~0U;
   GPU.last_tex_c    = NULL;
   GPU.last_timing_line = ~0U;
   RecalcTexWindowStuff(&GPU);
   rhi_intf_set_tex_window(GPU.tww, GPU.twh, GPU.twx, GPU.twy);
   /* (gpu_restore_clut or the snapshot has it back below) */
   rhi_intf_invalidate_clut_cache();

   FastFIFO_SaveStatePostLoad(&GPU_BlitterFIFO);

   GPU.HorizStart &= 0xFFF;
   GPU.HorizEnd &= 0xFFF;

   GPU.DisplayFB_CurYOffset &= 0x1FF;
   GPU.DisplayFB_CurLineYReadout &= 0x1FF;

   GPU.TexPageX &= 0xF * 64;
   GPU.TexPageY &= 0x10 * 16;
   GPU.TexMode &= 0x3;
   GPU.abr &= 0x3;

   GPU.ClipX0 &= 1023;
   GPU.ClipY0 &= 1023;
   GPU.ClipX1 &= 1023;
   GPU.ClipY1 &= 1023;

   GPU.OffsX = sign_x_to_s32(11, GPU.OffsX);
   GPU.OffsY = sign_x_to_s32(11, GPU.OffsY);

   IRQ_Assert(IRQ_GPU, GPU.IRQPending);

   rhi_intf_toggle_display(GPU.DisplayOff);
   rhi_intf_set_draw_area( GPU.ClipX0, GPU.ClipY0,
                           GPU.ClipX1, GPU.ClipY1);

   if (restore_vram && gpu_rows_watched)
   {
      /* (a loaded state's VRAM is all new to a renderer that copies it,
       * unless it can go by what the load changed) */
      if (!gpu_command_watch || !state_vram_diffed)
      {
         memset(gpu_rows_written, 1, sizeof(gpu_rows_written));
         gpu_rows_any = true;
      }
      gpu_rows_transfer = false;
      if (gpu_command_watch)
         gpu_command_watch(&GPU, 0, false, NULL);
      /* (and one made half way through a transfer goes on with it) */
      gpu_rows_transfer   = GPU.InCmd == INCMD_FBWRITE;
      gpu_rows_transfer_y = GPU.FBRW_Y & 511;
      gpu_rows_transfer_h = GPU.FBRW_H ? GPU.FBRW_H : 512;
   }
   if (restore_vram)
   {
      rhi_intf_state_vram(true);
      if (gpu_snapshot_restoring)
      {
         if (!rhi_intf_snapshot_restore(gpu_snapshot_slot, gpu_snapshot_gen))
            rhi_intf_load_image(0, 0, 1024, 512, GPU.vram, 0, false, false);
      }
      else
      {
         if (upload_all)
            rhi_intf_load_image(0, 0, 1024, 512, GPU.vram, 0, false, false);
         else
            gpu_upload_changed_rows(!rhi_intf_has_software_renderer());
         gpu_restore_clut();
      }
      rhi_intf_state_vram(false);
   }

   rhi_intf_set_vram_framebuffer_coords(GPU.DisplayFB_XStart, GPU.DisplayFB_YStart);
   rhi_intf_set_horizontal_display_range(GPU.HorizStart, GPU.HorizEnd);
   rhi_intf_set_vertical_display_range(GPU.VertStart, GPU.VertEnd);

   RHI_UpdateDisplayMode();
}


/* No colour is this: the state being loaded says nothing of it. */
#define QUAD_CF_ABSENT -1.0e30f
/* No CLUT's place has bit 15 and is not 0xFFFF */
#define CLUT_TAGS_ABSENT 0xFFFF8000u

static int GPU_StateActionGame(StateMem *sm, int load, int data_only)
{
   /* Retain pending UV corrections; adjusted vertices cannot reconstruct them.
    * Neutral defaults keep older states from inheriting a previous draw. */
   uint16_t off_u = !load && GPU.InCmd == INCMD_QUAD ? GPU.off_u : 0;
   uint16_t off_v = !load && GPU.InCmd == INCMD_QUAD ? GPU.off_v : 0;
   bool may_be_2d = !load && GPU.InCmd == INCMD_QUAD && GPU.may_be_2d;
   /* Older states contain raw depth. Commit this optional metadata only
    * after a successful load, just like the retained UV corrections. */
   uint8_t projection = load ? 0 : GPU.InQuad_projection;
   /* The precise colours of the corners a quad has so far, which the plain
    * ones beside them cannot give back. Older states have none. */
   float    quad_cf[3][3];
   uint32_t clut_tag_old, clut_tags;
   /* Which of the FIFO's words came from patch memory (gpu_fifo_patch);
    * an older state has none, so its commands are charged as before */
   uint32_t fifo_patch = load ? 0 : gpu_fifo_patch;
   /* A load only has to hand the hardware renderer the VRAM it changed,
    * plus, without the software framebuffer, the blocks the coherence map
    * does not know to match GPU.vram. The context must be up. With
    * BEETLE_FULL_VRAM_UPLOAD=1 every load uploads all of VRAM. */
   /* A managed state whose snapshot is there needs no upload at all */
   bool snapshot  = load && gpu_snapshot_on
         && rhi_intf_snapshot_valid(gpu_snapshot_slot, gpu_snapshot_gen);
   bool diff_load = load && !snapshot && GPU.upscale_factor == 1
         && rhi_intf_is_type() != RHI_SOFTWARE
         && rhi_intf_context_ready()
         && !gpu_full_vram_upload();
   /* The one exception: a CPU->VRAM transfer half way through has put its
    * pixels in GPU.vram but not yet on the GPU, so what it has written
    * goes up too, whether the load changes it or not. */
   bool     fbw      = diff_load && GPU.InCmd == INCMD_FBWRITE;
   uint32_t fbw_x    = GPU.FBRW_X, fbw_y = GPU.FBRW_Y, fbw_w = GPU.FBRW_W;
   uint32_t fbw_rows = (GPU.FBRW_CurY - GPU.FBRW_Y) & 511;
   uint32_t fbw_cury = GPU.FBRW_CurY;
   uint32_t fbw_curx = (GPU.FBRW_CurX - GPU.FBRW_X) & 1023;
   int      ret;

   /* The clip is about to be replaced: rows drawn so far count against
    * the one they were drawn in. */
   if (load && sw_vram_tables)
      sw_vram_mark_draw(&GPU);
   /* The snapshot has the GPU's picture and the state the software's, so
    * what the GPU thread has still to draw is seen by nothing (but a
    * Patch Manager picture may be in it) */
   if (snapshot && rhi_intf_is_type() != RHI_SOFTWARE
         && !cpu_free_capable && !pm_pic.used)
      gpu_thread_settle_drop();
   GPU_RestoreStateP1(load, sm->sizing);
   {
      unsigned v, c;
      for (v = 0; v < 3; v++)
         for (c = 0; c < 3; c++)
            quad_cf[v][c] = load ? QUAD_CF_ABSENT
               : GPU.InCmd == INCMD_QUAD ? GPU.InQuad_F3Vertices[v].cf[c] : 0.0f;
   }

   if (!load && !sm->sizing)
      gpu_save_clut(gpu_state_clut);
   clut_tag_old = gpu_clut_tag_old(GPU.CLUT_Cache_VB);
   clut_tags    = GPU.CLUT_Cache_VB;

   /* Invalidate cache tags missing from older states. */
   if (load)
   {
      GPU.CLUT_Cache_VB = ~0U;
      clut_tag_old      = ~0U;
      clut_tags         = CLUT_TAGS_ABSENT;
      memset(TexCache_Tag, 0xFF, sizeof(TexCache_Tag));
      TexCache_TimingTag[0] = TIMING_TAG_ABSENT;
   }

   /* The table takes GPU.vram and its size as GPU_RestoreStateP1 left
    * them, so it opens a block of its own here. */
   {
   SFORMAT StateRegs[] =
   {
      /* Hardcode entry name to remain backward compatible with the */
      /* previous fixed internal resolution code */
      SFARRAY16N(vram_new, 1024 * 512, "&GPURAM[0][0]"),

      SFVARN(GPU.DMAControl, "DMAControl"),

      SFVARN(GPU.ClipX0, "ClipX0"),
      SFVARN(GPU.ClipY0, "ClipY0"),
      SFVARN(GPU.ClipX1, "ClipX1"),
      SFVARN(GPU.ClipY1, "ClipY1"),

      SFVARN(GPU.OffsX, "OffsX"),
      SFVARN(GPU.OffsY, "OffsY"),

      SFVARN(GPU.dtd, "dtd"),
      SFVARN(GPU.dfe, "dfe"),

      SFVARN(GPU.MaskSetOR, "MaskSetOR"),
      SFVARN(GPU.MaskEvalAND, "MaskEvalAND"),

      SFVARN(GPU.TexDisable, "TexDisable"),
      SFVARN(GPU.TexDisableAllowChange, "TexDisableAllowChange"),

      SFVARN(GPU.tww, "tww"),
      SFVARN(GPU.twh, "twh"),
      SFVARN(GPU.twx, "twx"),
      SFVARN(GPU.twy, "twy"),

      SFVARN(GPU.TexPageX, "TexPageX"),
      SFVARN(GPU.TexPageY, "TexPageY"),

      SFVARN(GPU.SpriteFlip, "SpriteFlip"),

      SFVARN(GPU.abr, "abr"),
      SFVARN(GPU.TexMode, "TexMode"),

      SFARRAY32N(&GPU_BlitterFIFO.data[0], sizeof(GPU_BlitterFIFO.data) / sizeof(GPU_BlitterFIFO.data[0]), "&BlitterFIFO.data[0]"),
      SFVARN(GPU_BlitterFIFO.read_pos, "BlitterFIFO.read_pos"),
      SFVARN(GPU_BlitterFIFO.write_pos, "BlitterFIFO.write_pos"),
      SFVARN(GPU_BlitterFIFO.in_count, "BlitterFIFO.in_count"),

      SFVARN(GPU.DataReadBuffer, "DataReadBuffer"),
      SFVARN(GPU.DataReadBufferEx, "DataReadBufferEx"),

      SFVARN(GPU.IRQPending, "IRQPending"),

      SFVARN(GPU.InCmd, "InCmd"),
      SFVARN(GPU.InCmd_CC, "InCmd_CC"),

      /* Mid-quad-command state. These fields are read by the second
       * triangle of a quad command (gpu_polygon.cpp line 560+) only
       * when InCmd == INCMD_QUAD. Without saving them, a state-save
       * mid-quad followed by a load uses stale-from-prior-session
       * values for clut, invalidW, killQuadPart, and the precise[]
       * PGXP fields, giving a non-deterministic second triangle.
       * The fields are meaningless when InCmd != INCMD_QUAD, but
       * saving them unconditionally is simpler than gating and the
       * cost is tiny. precise[N] is a float; the state framework
       * stores it as a 4-byte MDFNSTATE_RLSB blob, which round-trips
       * correctly within an architecture (libretro savestates are
       * not portable across endianness regardless). */
      SFVARN(GPU.InQuad_clut, "InQuad_clut"),
      SFVARN(GPU.InQuad_invalidW, "InQuad_invalidW"),
      SFVARN(GPU.killQuadPart, "killQuadPart"),

      SFVARN(GPU.InQuad_F3Vertices[0].x, "InQuad_F3Vertices[0].x"),
      SFVARN(GPU.InQuad_F3Vertices[0].y, "InQuad_F3Vertices[0].y"),
      SFVARN(GPU.InQuad_F3Vertices[0].u, "InQuad_F3Vertices[0].u"),
      SFVARN(GPU.InQuad_F3Vertices[0].v, "InQuad_F3Vertices[0].v"),
      SFVARN(GPU.InQuad_F3Vertices[0].r, "InQuad_F3Vertices[0].r"),
      SFVARN(GPU.InQuad_F3Vertices[0].g, "InQuad_F3Vertices[0].g"),
      SFVARN(GPU.InQuad_F3Vertices[0].b, "InQuad_F3Vertices[0].b"),
      SFVARN(GPU.InQuad_F3Vertices[0].precise[0], "InQuad_F3Vertices[0].precise[0]"),
      SFVARN(GPU.InQuad_F3Vertices[0].precise[1], "InQuad_F3Vertices[0].precise[1]"),
      SFVARN(GPU.InQuad_F3Vertices[0].precise[2], "InQuad_F3Vertices[0].precise[2]"),

      SFVARN(GPU.InQuad_F3Vertices[1].x, "InQuad_F3Vertices[1].x"),
      SFVARN(GPU.InQuad_F3Vertices[1].y, "InQuad_F3Vertices[1].y"),
      SFVARN(GPU.InQuad_F3Vertices[1].u, "InQuad_F3Vertices[1].u"),
      SFVARN(GPU.InQuad_F3Vertices[1].v, "InQuad_F3Vertices[1].v"),
      SFVARN(GPU.InQuad_F3Vertices[1].r, "InQuad_F3Vertices[1].r"),
      SFVARN(GPU.InQuad_F3Vertices[1].g, "InQuad_F3Vertices[1].g"),
      SFVARN(GPU.InQuad_F3Vertices[1].b, "InQuad_F3Vertices[1].b"),
      SFVARN(GPU.InQuad_F3Vertices[1].precise[0], "InQuad_F3Vertices[1].precise[0]"),
      SFVARN(GPU.InQuad_F3Vertices[1].precise[1], "InQuad_F3Vertices[1].precise[1]"),
      SFVARN(GPU.InQuad_F3Vertices[1].precise[2], "InQuad_F3Vertices[1].precise[2]"),

      SFVARN(GPU.InQuad_F3Vertices[2].x, "InQuad_F3Vertices[2].x"),
      SFVARN(GPU.InQuad_F3Vertices[2].y, "InQuad_F3Vertices[2].y"),
      SFVARN(GPU.InQuad_F3Vertices[2].u, "InQuad_F3Vertices[2].u"),
      SFVARN(GPU.InQuad_F3Vertices[2].v, "InQuad_F3Vertices[2].v"),
      SFVARN(GPU.InQuad_F3Vertices[2].r, "InQuad_F3Vertices[2].r"),
      SFVARN(GPU.InQuad_F3Vertices[2].g, "InQuad_F3Vertices[2].g"),
      SFVARN(GPU.InQuad_F3Vertices[2].b, "InQuad_F3Vertices[2].b"),
      SFVARN(GPU.InQuad_F3Vertices[2].precise[0], "InQuad_F3Vertices[2].precise[0]"),
      SFVARN(GPU.InQuad_F3Vertices[2].precise[1], "InQuad_F3Vertices[2].precise[1]"),
      SFVARN(GPU.InQuad_F3Vertices[2].precise[2], "InQuad_F3Vertices[2].precise[2]"),

      SFVARN(GPU.InPLine_PrevPoint.x, "InPLine_PrevPoint.x"),
      SFVARN(GPU.InPLine_PrevPoint.y, "InPLine_PrevPoint.y"),
      SFVARN(GPU.InPLine_PrevPoint.r, "InPLine_PrevPoint.r"),
      SFVARN(GPU.InPLine_PrevPoint.g, "InPLine_PrevPoint.g"),
      SFVARN(GPU.InPLine_PrevPoint.b, "InPLine_PrevPoint.b"),

      SFVARN(GPU.FBRW_X, "FBRW_X"),
      SFVARN(GPU.FBRW_Y, "FBRW_Y"),
      SFVARN(GPU.FBRW_W, "FBRW_W"),
      SFVARN(GPU.FBRW_H, "FBRW_H"),
      SFVARN(GPU.FBRW_CurY, "FBRW_CurY"),
      SFVARN(GPU.FBRW_CurX, "FBRW_CurX"),

      SFVARN(GPU.DisplayMode, "DisplayMode"),
      SFVARN(GPU.DisplayOff, "DisplayOff"),
      SFVARN(GPU.DisplayFB_XStart, "DisplayFB_XStart"),
      SFVARN(GPU.DisplayFB_YStart, "DisplayFB_YStart"),

      SFVARN(GPU.HorizStart, "HorizStart"),
      SFVARN(GPU.HorizEnd, "HorizEnd"),

      SFVARN(GPU.VertStart, "VertStart"),
      SFVARN(GPU.VertEnd, "VertEnd"),

      SFVARN(GPU.DisplayFB_CurYOffset, "DisplayFB_CurYOffset"),
      SFVARN(GPU.DisplayFB_CurLineYReadout, "DisplayFB_CurLineYReadout"),

      SFVARN(GPU.InVBlank, "InVBlank"),

      SFVARN(GPU.LinesPerField, "LinesPerField"),
      SFVARN(GPU.scanline, "scanline"),
      SFVARN(GPU.field, "field"),
      SFVARN(GPU.field_ram_readout, "field_ram_readout"),
      SFVARN(GPU.PhaseChange, "PhaseChange"),

      SFVARN(GPU.DotClockCounter, "DotClockCounter"),

      SFVARN(GPU.GPUClockCounter, "GPUClockCounter"),
      SFVARN(GPU.LineClockCounter, "LineClockCounter"),
      SFVARN(GPU.LinePhase, "LinePhase"),

      SFVARN(GPU.DrawTimeAvail, "DrawTimeAvail"),

      /* Append so older positional fast states keep their existing order. */
      SFVARN(off_u, "InQuad_off_u"),
      SFVARN(off_v, "InQuad_off_v"),
      SFVARN(may_be_2d, "InQuad_may_be_2d"),

      /* Retained PS1 cache contents can differ from VRAM. */
      SFARRAY16N(load ? GPU.CLUT_Cache : gpu_state_clut, 256, "CLUT_Cache"),
      SFVARN(clut_tag_old, "CLUT_Cache_VB"),
      SFARRAY32N(TexCache_Tag, 256, "TexCache_Tag"),
      SFARRAY32N(TexCache_TimingTag, 256, "TexCache_TimingTag"),
      SFARRAY16N(&TexCache_Data[0][0], 256 * 4, "TexCache_Data"),

      /* Append to preserve the order of positional fast-state fields. */
      SFVARN(projection, "InQuad_normalized_depth"),
      SFVARN(fifo_patch, "FIFO_patch"),
      SFVARN(quad_cf[0][0], "InQuad_cf00"),
      SFVARN(quad_cf[0][1], "InQuad_cf01"),
      SFVARN(quad_cf[0][2], "InQuad_cf02"),
      SFVARN(quad_cf[1][0], "InQuad_cf10"),
      SFVARN(quad_cf[1][1], "InQuad_cf11"),
      SFVARN(quad_cf[1][2], "InQuad_cf12"),
      SFVARN(quad_cf[2][0], "InQuad_cf20"),
      SFVARN(quad_cf[2][1], "InQuad_cf21"),
      SFVARN(quad_cf[2][2], "InQuad_cf22"),
      SFVARN(clut_tags, "CLUT_Cache_tags"),

      SFEND
   };

   if (load && GPU.upscale_factor == 1)
   {
      /* Compare before copying: a state one frame old leaves most of VRAM
       * as it is. */
      StateRegs[0].flags |= MDFNSTATE_DIFF;
      memset(state_vram_rows, 0, sizeof(state_vram_rows));
      MDFNSS_SetDiffMap(state_vram_rows, 1024 * sizeof(uint16_t));
   }

   ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "GPU");
   MDFNSS_SetDiffMap(NULL, 0);

   if(load && ret)
   {
      GPU.off_u = off_u;
      GPU.off_v = off_v;
      GPU.may_be_2d = may_be_2d;
      GPU.InQuad_projection = projection;
      GPU.CLUT_Cache_VB = clut_tags != CLUT_TAGS_ABSENT ? clut_tags
         : gpu_clut_tag_from_old(clut_tag_old);
      {
         unsigned v;
         for (v = 0; v < 3; v++)
         {
            tri_vertex *q  = &GPU.InQuad_F3Vertices[v];
            bool        cf = quad_cf[v][0] != QUAD_CF_ABSENT;
            q->cf[0] = cf ? quad_cf[v][0] : q->r / 255.0f;
            q->cf[1] = cf ? quad_cf[v][1] : q->g / 255.0f;
            q->cf[2] = cf ? quad_cf[v][2] : q->b / 255.0f;
         }
      }
      gpu_fifo_patch = fifo_patch;
      gpu_fifo_patch_in = false;
   }

   /* The full software snapshot replaces the native-resolution upload. */
   GPU_RestoreStateP2(load && !(snapshot && ret &&
         rhi_intf_is_type() == RHI_SOFTWARE));

   if(load)
   {
      state_vram_diffed = ret && GPU.upscale_factor == 1;
      if (snapshot && ret)
         gpu_restore_state_snapshot();
      else
         gpu_restore_state_p3(!(diff_load && ret), true);
      state_vram_diffed = false;
      if (fbw && ret)
      {
         if (fbw_rows)
            rhi_intf_load_image(fbw_x, fbw_y, fbw_w, fbw_rows, GPU.vram, 0,
                  false, false);
         if (fbw_curx)
            rhi_intf_load_image(fbw_x, fbw_cury, fbw_curx, 1, GPU.vram, 0,
                  false, false);
      }
   }
   }

   return(ret);
}

bool GPU_get_display_possibly_dirty(void)
{
   return GPU.display_possibly_dirty;
}

void GPU_set_display_possibly_dirty(bool dirty)
{
   GPU.display_possibly_dirty = dirty;
}

void GPU_set_display_change_count(unsigned a)
{
   GPU.display_change_count = a;
}

unsigned GPU_get_display_change_count(void)
{
   return GPU.display_change_count;
}

void GPU_set_dither_scale(uint8_t factor)
{
   unsigned x, y;
   if (factor == GPU.dither_scale)
      return;
   gpu_thread_settle();
   GPU.dither_scale = factor;
   for (x = 0; x < sizeof(gpu_dither_columns); x++)
      gpu_dither_columns[x] = (x / factor) & 3;
   for (y = 0; y < 4; y++)
      for (x = 0; x < 4u * PSX_MAX_RESOLUTION_SCALE + 16; x++)
         gpu_dither_wide[y][x] = dither_table[y][(x / factor) & 3];
}

uint8_t GPU_get_upscale_factor(void)
{
   return GPU.upscale_factor;
}

uint32_t GPU_get_vertical_range_lines(void)
{
   return GPU.VertEnd - GPU.VertStart;
}

uint32_t GPU_get_crop_window(void)
{
   return GPU.crop_window;
}

bool GPU_DMACanWrite(void)
{
   return CalcFIFOReadyBit();
}

/* Whether, brought up to sys_timestamp, the GPU would still owe drawing
 * time with nothing it may run meanwhile: a polygon or polyline in
 * progress, or a drawing command at the FIFO's head. Its drawing time
 * grows by the same amount per cycle until it is no longer owed (the cap
 * is above 0), whoever updates it in between, and until then those wait.
 * A VRAM transfer moves words regardless, and a command that only sets
 * state runs regardless. */
/* The first system timestamp at which the draw time owed is paid */
int32_t GPU_DrawPaidTS(void)
{
   const int64_t avail = GPU.DrawTimeAvail;
   const unsigned sh = 1 + psx_gpu_overclock_shift;

   if(avail >= 0)
      return GPU.lastts;
   return GPU.lastts + (int32_t)(((-avail) + ((int64_t)1 << sh) - 1) >> sh);
}

int32_t GPU_OwedRowEnd(void)
{
   int32_t paid;

   /* (lazy: no interrupt can come of it, and no timer counts its dots) */
   if(!GPU.lazy || GPU.idle_virtual || GPU_StockTime()
         || TIMER_DotClockActive() || !GPU_DrawOwedAt(GPU.lastts))
      return 0;

   paid = GPU_DrawPaidTS();
   return paid < GPU.part_end ? paid : GPU.part_end;
}

bool GPU_DrawOwedAt(const int32_t sys_timestamp)
{
   int64_t avail = GPU.DrawTimeAvail;

   if(GPU.InCmd & (INCMD_FBREAD | INCMD_FBWRITE))
      return false;

   if(!(GPU.InCmd & (INCMD_PLINE | INCMD_QUAD)))
   {
      if(!GPU_BlitterFIFO.in_count
            || Commands[FastFIFO_Peek(&GPU_BlitterFIFO) >> 24].ss_cmd)
         return false;
   }

   if(sys_timestamp > GPU.lastts)
      avail += (int64_t)(sys_timestamp - GPU.lastts)
         << (1 + psx_gpu_overclock_shift);

   return avail < 0;
}

/* The game's time drives the game's lane */
static int32_t GPU_UpdateLanes(const int32_t sys_timestamp)
{
   gpu_lane_set(false);
   /* (the scan's own line end leaves the console's side where it is) */
   if (GPU_ScanOnly(sys_timestamp))
      DMA_IdleUpdatesGPU();
   return GPU_UpdateIntStock(sys_timestamp, GPU_UPD_EVENT);
}

void GPU_GameLane(void)
{
   gpu_lane_set(false);
}

void GPU_GameTime(const int32_t sys_timestamp)
{
   gpu_lane_set(false);
   /* (the DMA's own update of the GPU then finds it there) */
   if (gpu_stock.on && (sys_timestamp > GPU.lastts || gpu_stock.pend))
      GPU_UpdateIntStock(sys_timestamp, GPU_UPD_PASSIVE);
}

static int32_t GPU_VirtualAdvanceLanes(const int32_t event_time)
{
   gpu_lane_set(false);
   return GPU_VirtualAdvanceGame(event_time);
}

static void GPU_WakeVirtualLanes(void)
{
   gpu_lane_set(false);
   GPU_WakeVirtualGame();
}

/* A state is the game's lane; the free one starts empty after a load.
 * The console's own time is in a section of its own while it is kept */
static int GPU_StateActionLanes(StateMem *sm, int load, int data_only)
{
   SFORMAT StockRegs[] =
   {
      SFVARN(gpu_stock.on, "on"),
      SFVARN(gpu_stock.clocks, "clocks"),
      SFVARN(gpu_stock.line_clocks, "line_clocks"),
      SFVARN(gpu_stock.dot_clocks, "dot_clocks"),
      SFVARN(gpu_stock.scanline, "scanline"),
      SFVARN(gpu_stock.lines, "lines"),
      SFVARN(gpu_stock.y_offset, "y_offset"),
      SFVARN(gpu_stock.line_y, "line_y"),
      SFVARN(gpu_stock.line_phase, "line_phase"),
      SFVARN(gpu_stock.phase_change, "phase_change"),
      SFVARN(gpu_stock.field, "field"),
      SFVARN(gpu_stock.readout, "readout"),
      SFVARN(gpu_stock.in_vblank, "in_vblank"),
      SFVARN(gpu_stock.pend, "pend"),
      SFVARN(gpu_stock.left, "left"),
      SFVARN(gpu_stock.dma_carry, "dma_carry"),
      SFVARN(gpu_stock.zero, "zero"),
      SFEND
   };
   int ret;

   gpu_lane_set(false);
   if (load)
      gpu_lane_reset();
   ret = GPU_StateActionGame(sm, load, data_only);
   if (load)
   {
      gpu_stock.on        = false;
      gpu_stock.pend      = 0;
      gpu_stock.left      = 0;
      gpu_stock.dma_carry = 0;
      gpu_stock.zero      = false;
      GPU_StockFrameEnd = false;
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, StockRegs,
            "GPUSTOCK");
      /* (a state is taken at a run's end: what brings the devices to
       * the time after its load is that same moment's) */
      if (gpu_stock.on)
      {
         CPU_RunLeft = true;
         /* (made at another setting, or another frame end than this
          * setting's: the scan back on the console's grid) */
         GPU_StockReanchor();
      }
   }
   /* (and while the DMA is owed clocks from a run that ended with it kept:
    * DMA_UpdateLanes pays them at its next update, kept or not) */
   else if (gpu_stock.on || gpu_stock.dma_carry || sm->sizing)
      ret &= MDFNSS_StateAction(sm, load, data_only, StockRegs, "GPUSTOCK");
   return ret;
}

/* The GPU as the processor and the events reach it: the console's own,
 * and with a disc that has patches (free code can run: cpu.h) the entries
 * that put the right lane in first (the DMA puts the game's in itself
 * where it comes in: dma.c). Chosen here, once, so that without
 * such a disc nothing looks */
void     (*GPU_Write)(const int32_t timestamp, uint32_t A, uint32_t V) = GPU_WriteGame;
uint32_t (*GPU_Read)(const int32_t timestamp, uint32_t A) = GPU_ReadGame;
int32_t  (*GPU_Update)(const int32_t sys_timestamp) = GPU_UpdateGame;
int      (*GPU_StateAction)(StateMem *sm, int load, int data_only) = GPU_StateActionGame;
int32_t  (*GPU_VirtualAdvance)(const int32_t event_time) = GPU_VirtualAdvanceGame;
void     (*GPU_WakeVirtual)(void) = GPU_WakeVirtualGame;

void GPU_SetFreeCapable(bool capable)
{
   /* the console's clock stands: a state can put its time back in where
    * no option made it anew (GPU_RecalcClockRatio) */
   const int32_t ratio = gpu_stock.ratio;

   gpu_lane_reset();
   /* (nothing else of a game before is kept) */
   memset(&gpu_stock, 0, sizeof(gpu_stock));
   gpu_stock.ratio   = ratio;
   GPU_StockFrameEnd = false;
   if (capable || pm_pic.mem)
      pm_pic_fit(capable);
   GPU_Write       = capable ? GPU_WriteLanes : GPU_WriteGame;
   GPU_Read        = capable ? GPU_ReadLanes : GPU_ReadGame;
   GPU_Update         = capable ? GPU_UpdateLanes : GPU_UpdateGame;
   GPU_VirtualAdvance = capable ? GPU_VirtualAdvanceLanes : GPU_VirtualAdvanceGame;
   GPU_WakeVirtual    = capable ? GPU_WakeVirtualLanes : GPU_WakeVirtualGame;
   GPU_StateAction    = capable ? GPU_StateActionLanes : GPU_StateActionGame;
}

/* A partial GP0 upload already wrote its prefix to CPU VRAM. Its GPU
 * upload is published only when the final word arrives. */
bool GPU_vram_upload_pending(void)
{
   return GPU.InCmd == INCMD_FBWRITE;
}

void GPU_WatchCommands(gpu_command_watch_t watch)
{
   gpu_command_watch = watch;
}

void GPU_KeepUploads(uint16_t *words)
{
   gpu_uploads_kept = words;
}

const uint16_t *GPU_LoadedVRAM(void)
{
   return state_vram_diffed ? state_vram_rows : NULL;
}

bool GPU_UploadChanged(void)
{
   return gpu_uploads_changed != 0;
}

unsigned GPU_UploadMissing(void)
{
   return gpu_uploads_missing;
}

void GPU_WatchRows(bool on)
{
   gpu_rows_watched = on;
   /* (nothing is known of what was written before) */
   memset(gpu_rows_written, on ? 1 : 0, sizeof(gpu_rows_written));
   gpu_rows_any = on;
}

/* rows[y] is set for every row written since the last call; false when
 * none was. The rows of the drawing area count as written once anything
 * was drawn. */
bool GPU_TakeWrittenRows(uint8_t rows[512])
{
   /* (the snapshots' rows are marked by the same call) */
   sw_vram_mark_draw(&GPU);
   if (gpu_rows_transfer)
   {
      sw_vram_mark(gpu_rows_transfer_y, gpu_rows_transfer_h);
      gpu_rows_transfer = GPU.InCmd == INCMD_FBWRITE;
   }
   if (!gpu_rows_any)
      return false;
   memcpy(rows, gpu_rows_written, sizeof(gpu_rows_written));
   memset(gpu_rows_written, 0, sizeof(gpu_rows_written));
   gpu_rows_any = false;
   return true;
}

/* After a take: the rows of a CPU to VRAM transfer that goes on, whose
 * words come before any other command. */
bool GPU_TransferRows(unsigned *y, unsigned *height)
{
   if (!gpu_rows_transfer)
      return false;
   *y      = gpu_rows_transfer_y;
   *height = gpu_rows_transfer_h;
   return true;
}

uint16_t *GPU_get_vram(void)
{
   gpu_thread_drain();
   return GPU.vram;
}

/* Beetle PSX addition, allows runtime configuration of visible scanlines in software renderer */
void GPU_set_visible_scanlines(int sls, int sle)
{
   GPU.LineVisFirst = sls;
   GPU.LineVisLast = sle;
}

#include "gpu_thread.c"
