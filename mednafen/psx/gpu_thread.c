/* The GPU thread: software drawing off the emulation thread.
 *
 * Textually included at the end of gpu.c, after everything it calls.
 *
 * The emulation thread's PS_GPU (GPU, role FRONT) decodes every GP0
 * command as it always did: FIFO, emulated timing, GPUSTAT, the GL/Vulkan
 * renderer calls.  It does not touch VRAM.  Each command it decodes goes
 * into a single-producer single-consumer ring of words, written once from
 * the FIFO into the ring slot, and the GPU thread runs it from there on an
 * instance of its own (GPU_R, role BACK) through the same command code,
 * drawing into VRAM.  Both instances see the same stream, so the raster
 * state they derive from it (draw area, offset, texture page and window,
 * mask bits, the pending quad or polyline) stays the same on both.  What
 * the drawing reads that does not come from GP0 goes into the ring too:
 * the GP1 resets that clear raster state, the display state that line
 * skipping reads, and each command's PGXP vertices as the emulation thread
 * resolved them.  Scanout lines and the rows copied into a frontend loan
 * are records as well, so the GPU thread writes the picture in order with
 * the drawing it shows.  Where it is far behind, the emulation thread scans
 * out itself a line that nothing left in the ring may change (gpu_scan_now).
 *
 * VRAM belongs to the GPU thread while the GPU thread runs.  The emulation
 * thread reads it, but for such a line, only after a drain, which waits for
 * the ring to empty, and drains only at what needs VRAM: a VRAM-to-CPU
 * transfer, the end of a software-rendered frame with a line of it still in
 * the ring, a masked upload to a GPU renderer, GPU_get_vram(),
 * and anything that changes the GPU's state from outside the GP0 stream
 * (savestates, power, rescale, core options), which settle: drain, take
 * the texture and CLUT caches back from the GPU thread, and start it from
 * the emulation thread's state at the next record. A state's load that
 * brings back all of VRAM, on the GPU too, has no use for what is still to
 * be drawn, and drops it instead of waiting (gpu_thread_settle_drop).
 *
 * There is no lock.  The ring's positions are free-running counters, each
 * written by one side with a release store and read by the other with an
 * acquire load.  The GPU thread parks on an eventcount when the ring is
 * empty, the emulation thread on another when the ring is full or it
 * drains; both re-check between announcing a wait and committing to it.
 * The producer publishes every GPU_RING_BATCH words, at every wait and at
 * the end of a frame, and wakes a parked consumer every GPU_RING_WAKE
 * words and at those points: a wake is a system call.  A record never straddles the ring's end: a pad
 * record skips to the start instead.
 *
 * Under a GPU renderer a CPU-to-VRAM transfer's record holds the whole
 * transfer, and the renderer reads the finished upload from there
 * (rhi_intf_load_image with a stride), so it waits for nothing. */

#ifdef GPU_HAVE_THREAD
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#endif

/* 2 MiB: room for a whole-VRAM CPU-to-VRAM transfer in one record */
#define GPU_RING_WORDS   (1u << 19)
#define GPU_RING_MASK    (GPU_RING_WORDS - 1)
/* The producer publishes once this much is unpublished... */
#define GPU_RING_BATCH   256u
/* ...and wakes a parked consumer once this much is queued unseen. */
#define GPU_RING_WAKE    1024u
/* The consumer hands space back this often while it runs... */
#define GPU_RING_RETIRE  (GPU_RING_WORDS / 8)
/* ...and says how far it is, waking no one, this often. */
#define GPU_RING_TELL    256u
/* With more than this queued the emulation thread scans lines out itself,
 * those it can (gpu_scan_now). */
#define GPU_RING_BEHIND  2048u
/* Words a CPU-to-VRAM transfer record carries at most. */
#define GPU_FBW_CHUNK    2048u

/* Record header: type in the low byte, payload words above it. */
enum
{
   GPU_REC_PAD = 0,
   GPU_REC_CMD,      /* [cc | cont << 8 | len << 16] [len words] [PGXP] */
   GPU_REC_FBWRITE,  /* CPU-to-VRAM transfer words                      */
   GPU_REC_GP1,      /* [GP1 word]                                       */
   GPU_REC_DISP,     /* [DisplayMode] [DisplayFB_YStart] [field_ram_readout] */
   GPU_REC_SCANOUT,  /* [surface] [line] [y] [rgb24 | skip_margin << 1]
                      * [udx_start] [udx_end] [udmw] [ufb_x]           */
   GPU_REC_COPY,     /* [dst] [src] [bytes], pointers as two words each */
   GPU_REC_CLEAR,    /* [surface] [rows] [cols]                         */
   GPU_REC_RECT,     /* [dst] [src] [dst pitch] [src pitch] [words] [rows]:
                      * rows of 16-bit pixels (a Patch Manager picture) */
   GPU_REC_PICTURE,  /* [surface] [line] [y] [src] [src pitch]
                      * [skip_margin] [udx_start] [udx_end] [udmw] [ufb_x]:
                      * a scanout line from a Patch Manager picture      */
   GPU_REC_CMDOV,    /* as GPU_REC_CMD, drawn into the picture overlay  */
   GPU_REC_FBWRITEOV,/* transfer words, into the picture overlay        */
   GPU_REC_OVBEGIN,  /* a picture starts: the overlay has no tile       */
   GPU_REC_OVCAPTURE,/* [dst] [dst pitch] [x | y << 16] [w | h << 16]:
                      * the picture into its slot                        */
   GPU_REC_LANE      /* [free | dropped << 1]: the emulation thread
                      * changed lanes (gpu_lane_set): the drawing state
                      * a lane's commands go on from, and the caches,
                      * changed with it                                  */
};
#define GPU_REC(type, len) ((uint32_t)(type) | ((uint32_t)(len) << 8))

/* A command record's boundaries for the band lanes, in its second word
 * above cc, cont and len: set by the emulation thread (gpu_thread_cmd_end) */
#define GPU_CMD_BARRIER  (1u << 24)  /* the lanes finish what came before  */
#define GPU_CMD_SERIAL   (1u << 25)  /* ...merge their caches, and lane 0
                                      * draws alone from here              */
#define GPU_CMD_WHOLE    (1u << 26)  /* lane 0 draws this one alone        */
#define GPU_CMD_BANDED   (1u << 27)  /* the lanes draw bands again after it */

#define GPU_LANES_MAX    8

#ifdef GPU_HAVE_THREAD

/* Lane 0 is the GPU thread's; lanes 1 and up are band workers'. */
static MDFN_ALIGN(64) PS_GPU GPU_L[GPU_LANES_MAX];
#define GPU_R GPU_L[0]

static uint32_t           *gpu_ring;
/* The ring's positions, each in a cache line of its own: the side that does
 * not write one reads it seldom, and nothing else of its goes with it */
typedef struct
{
   retro_atomic_size_t at;
   uint8_t             room[MDFN_CACHE_LINE - sizeof(retro_atomic_size_t)];
} gpu_ring_pos_t;
static MDFN_ALIGN(MDFN_CACHE_LINE) gpu_ring_pos_t gpu_ring_write; /* published by the producer */
static MDFN_ALIGN(MDFN_CACHE_LINE) gpu_ring_pos_t gpu_ring_read;  /* published by the consumer */
static retro_eventcount_t  gpu_ec_work;      /* the consumer sleeps here  */
static retro_eventcount_t  gpu_ec_idle;      /* the producer sleeps here  */
static retro_atomic_int_t  gpu_thread_quit;
/* The records left are passed over, none of them run */
static retro_atomic_int_t  gpu_ring_drop;
static sthread_t          *gpu_thread;

/* Band lanes.  Set while every thread is idle (gpu_back_push). */
static unsigned            gpu_lanes = 1;    /* lanes drawing bands       */
static unsigned            gpu_workers_n;    /* worker threads running    */
static sthread_t          *gpu_workers[GPU_LANES_MAX];
/* Lane 0 hands a batch of records to the workers: the batch, then a
 * release increment of its generation; each worker counts itself out of
 * gpu_batch_left when done. */
static size_t              gpu_batch_start, gpu_batch_end;
static bool                gpu_batch_whole;
static retro_atomic_int_t  gpu_batch_gen;
static retro_atomic_int_t  gpu_batch_left;
static retro_eventcount_t  gpu_ec_batch;     /* workers sleep here        */
static retro_eventcount_t  gpu_ec_done;      /* lane 0 sleeps here        */
/* GPU thread only: lane 0 draws alone until the cache is invalidated. Apart
 * from the producer's, which it writes with every command */
static MDFN_ALIGN(MDFN_CACHE_LINE) struct
{
   bool    on;
   uint8_t room[MDFN_CACHE_LINE - sizeof(bool)];
} gpu_serial;

/* Producer only. */
static size_t   gpu_w_pos;        /* next word to write          */
static size_t   gpu_w_pub;        /* last published gpu_w_pos    */
static size_t   gpu_w_woke;       /* gpu_w_pos at the last wake  */
static size_t   gpu_r_seen;       /* last gpu_ring_read seen     */
static bool     gpu_back_stale;   /* GPU_R restarts from GPU     */
static uint32_t *gpu_fbw_hdr;     /* open transfer record, or NULL */
static uint32_t gpu_fbw_len;
/* The open record holds the whole transfer, for a GPU renderer to read */
static bool     gpu_fbw_whole;
static uint32_t gpu_disp_sent[3];
static bool     gpu_disp_valid;
/* What the lanes may have written and read since their last boundary, in
 * tiles of 32x8 native pixels; whether lane 0 draws alone; whether the
 * texture cache has been read since it was last invalidated. */
static uint32_t gpu_tiles[64];
static uint32_t gpu_rtiles[64];
static bool     gpu_f_serial;
static bool     gpu_f_nonempty;

/* Producer only: what the records left may still write, for a line to be
 * scanned out ahead of them. VRAM by the tiles of gpu_tiles, in two parts:
 * all that is queued by the first's end has gone when that is reached, and
 * the second takes its place. The surface by the last record that writes a
 * line of it, any line, or all of it. */
static struct
{
   uint32_t tiles[2][64];
   size_t   end;                       /* of [0]                           */
   size_t   last;                      /* the last that writes VRAM, or may */
   size_t   surface;
   size_t   whole;
   size_t   line[GPU_DEST_LINE_MAX];
   bool     clip;                      /* the drawing area is in [1]       */
   bool     none;                      /* nothing is in either             */
} gpu_left;

static INLINE void gpu_put_ptr(uint32_t *w, const void *p)
{
   uint64_t v = (uint64_t)(uintptr_t)p;
   w[0] = (uint32_t)v;
   w[1] = (uint32_t)(v >> 32);
}

static INLINE void *gpu_get_ptr(const uint32_t *w)
{
   return (void*)(uintptr_t)((uint64_t)w[0] | ((uint64_t)w[1] << 32));
}

/* ------------------------------------------------------------------ */
/* Consumer                                                            */

static void gpu_back_disp(PS_GPU *g, const uint32_t *p)
{
   g->DisplayMode       = p[0];
   g->DisplayFB_YStart  = p[1];
   g->field_ram_readout = p[2] != 0;
}

static void gpu_back_gp1(PS_GPU *g, uint32_t v)
{
   switch (v >> 24)
   {
      case 0x00:
         SoftResetRaster(g);
         break;
      case 0x01:
         g->InCmd = INCMD_NONE;
         break;
      case 0x09:
         g->TexDisableAllowChange = v & 1;
         break;
   }
}

static void gpu_back_cmd(PS_GPU *g, uint32_t *p)
{
   const uint32_t cc   = p[0] & 0xFF;
   const bool     cont = (p[0] >> 8) & 1;
   const unsigned len  = (p[0] >> 16) & 0xFF;

   g->pgxp_side   = p + 1 + len;
   g->pgxp_side_n = 0;
   gpu_run_command(g, cc, cont, p + 1);
}

/* Each lane's other lane: as gpu_lane_set keeps it aside on the
 * emulation thread, so a quad or a line the game's commands are half way
 * through goes on from its own vertices after the free work, and the
 * game's caches are its own again */
static struct
{
   gpu_lane_t l;
   uint16_t   clut[256];
   uint32_t   clut_vb;
   uint32_t   tc_timing[256];
   uint32_t   timing_line;
   bool       tc_invalidated;
   uint8_t    tc[sizeof(GPU.TexCache)];
} gpu_back_lane[GPU_LANES_MAX];

static void gpu_back_lane_set(PS_GPU *g, uint32_t v)
{
   const unsigned k = (unsigned)(g - GPU_L) < GPU_LANES_MAX
      ? (unsigned)(g - GPU_L) : 0;
   gpu_lane_t t;

   if (v & 1)
   {
      memcpy(gpu_back_lane[k].clut, g->CLUT_Cache, sizeof(g->CLUT_Cache));
      gpu_back_lane[k].clut_vb        = g->CLUT_Cache_VB;
      memcpy(gpu_back_lane[k].tc, g->TexCache, sizeof(g->TexCache));
      memcpy(gpu_back_lane[k].tc_timing, g->TexCacheTimingTag,
            sizeof(g->TexCacheTimingTag));
      gpu_back_lane[k].timing_line    = g->last_timing_line;
      gpu_back_lane[k].tc_invalidated = g->tc_invalidated;
   }
   else if (v & 2)
      /* the free lane's command left half way is dropped */
      g->InCmd = INCMD_NONE;
   gpu_lane_take(g, &t);
   gpu_lane_give(g, &gpu_back_lane[k].l);
   gpu_back_lane[k].l = t;
   if (!(v & 1))
   {
      memcpy(g->CLUT_Cache, gpu_back_lane[k].clut, sizeof(g->CLUT_Cache));
      g->CLUT_Cache_VB    = gpu_back_lane[k].clut_vb;
      memcpy(g->TexCache, gpu_back_lane[k].tc, sizeof(g->TexCache));
      memcpy(g->TexCacheTimingTag, gpu_back_lane[k].tc_timing,
            sizeof(g->TexCacheTimingTag));
      g->last_timing_line = gpu_back_lane[k].timing_line;
      g->tc_invalidated   = gpu_back_lane[k].tc_invalidated;
      g->last_tex_line    = ~0U;
      g->last_tex_c       = NULL;
   }
}

/* A Patch Manager picture's records, kept out of gpu_back_run: only a
 * disc with patches sends them. */
#if defined(__GNUC__)
static void gpu_back_picture(PS_GPU *g, const uint32_t *rec)
   __attribute__((noinline));
#endif
static void gpu_back_picture(PS_GPU *g, const uint32_t *rec)
{
   const uint32_t *p = rec + 1;

   if ((rec[0] & 0xFF) == GPU_REC_RECT)
   {
      if (!g->band_lanes)
      {
         uint16_t       *dst = (uint16_t*)gpu_get_ptr(p);
         const uint16_t *src = (const uint16_t*)gpu_get_ptr(p + 2);
         uint32_t i;
         for (i = 0; i < p[7]; i++)
         {
            memcpy(dst, src, (size_t)p[6] * sizeof(uint16_t));
            dst += p[4];
            src += p[5];
         }
      }
   }
   else if ((rec[0] & 0xFF) == GPU_REC_PICTURE)
   {
      if (GPU_ROW_MINE(g, p[3]))
         gpu_scanout_picture((const MDFN_Surface*)gpu_get_ptr(p),
               (int32_t)p[2], (const uint16_t*)gpu_get_ptr(p + 4), p[6],
               p[7] != 0, (int32_t)p[8], (int32_t)p[9], p[10],
               (int32_t)p[11], g->upscale_factor);
   }
   else if ((rec[0] & 0xFF) == GPU_REC_CMDOV)
   {
      const uint32_t len = (p[0] >> 16) & 0xFF;
      g->pgxp_side   = (uint32_t *)p + 1 + len;
      g->pgxp_side_n = 0;
      gpu_ov_run_command(g, p[0] & 0xFF, (p[0] >> 8) & 1, p + 1);
   }
   else if ((rec[0] & 0xFF) == GPU_REC_FBWRITEOV)
   {
      const uint32_t len = rec[0] >> 8;
      uint32_t i;
      for (i = 0; i < len; i++)
         if (gpu_ov_fbwrite_word(g, p[i]))
            break;
   }
   else if ((rec[0] & 0xFF) == GPU_REC_OVBEGIN)
   {
      if (!g->band_lanes)
         memset(gpu_ov.own, 0, sizeof(gpu_ov.own));
   }
   else if ((rec[0] & 0xFF) == GPU_REC_OVCAPTURE)
   {
      if (!g->band_lanes)
         gpu_ov_capture(g, (uint16_t *)gpu_get_ptr(p), p[2], p[3] & 0xFFFF,
               p[3] >> 16, p[4] & 0xFFFF, p[4] >> 16);
   }
   else if ((rec[0] & 0xFF) == GPU_REC_LANE)
      gpu_back_lane_set(g, p[0]);
}

/* One record on lane g: every lane follows every record's state, and
 * draws what its bands hold (GPU_ROW_MINE).  A scanout line belongs to
 * the lane that draws its VRAM row; the frame surface's clears and the
 * loan's copies to one drawing every row. */
static void gpu_back_run(PS_GPU *g, uint32_t *rec)
{
   const uint32_t len = rec[0] >> 8;
   uint32_t      *p   = rec + 1;
   uint32_t       i;

   switch (rec[0] & 0xFF)
   {
      case GPU_REC_CMD:
         gpu_back_cmd(g, p);
         break;
      case GPU_REC_FBWRITE:
         gpu_fbwrite_words(g, p, len);
         break;
      case GPU_REC_GP1:
         gpu_back_gp1(g, p[0]);
         break;
      case GPU_REC_DISP:
         gpu_back_disp(g, p);
         break;
      case GPU_REC_SCANOUT:
         if (GPU_ROW_MINE(g, p[3]))
            gpu_scanout_line((const MDFN_Surface*)gpu_get_ptr(p),
                  (int32_t)p[2], p[3], (p[4] & 1) != 0, (p[4] & 2) != 0,
                  (int32_t)p[5], (int32_t)p[6], p[7], (int32_t)p[8],
                  g->vram, g->upscale_factor);
         break;
      case GPU_REC_COPY:
         if (!g->band_lanes)
            memcpy(gpu_get_ptr(p), gpu_get_ptr(p + 2), p[4]);
         break;
      case GPU_REC_CLEAR:
         if (!g->band_lanes)
            gpu_surface_clear_now((MDFN_Surface*)gpu_get_ptr(p),
                  (int32_t)p[2], (int32_t)p[3]);
         break;
      default:
         /* (a Patch Manager picture's) */
         gpu_back_picture(g, rec);
         break;
   }
}

static void gpu_back_range(PS_GPU *g, size_t r, size_t e)
{
   while (r != e && !retro_atomic_load_acquire_int(&gpu_ring_drop))
   {
      uint32_t *rec = &gpu_ring[r & GPU_RING_MASK];
      gpu_back_run(g, rec);
      r += 1 + (rec[0] >> 8);
   }
}

/* Which rows lane k draws in a batch: its bands, or for a batch lane 0
 * draws alone, all rows for lane 0 and none for the others. */
static INLINE void gpu_lane_bands(PS_GPU *g, unsigned k, bool alone)
{
   if (alone)
      g->band_lanes = k ? GPU_BAND_NONE : 0;
   else
   {
      g->band_lanes = (uint8_t)gpu_lanes;
      g->band_lane  = (uint8_t)k;
   }
}

static void gpu_worker_main(void *arg)
{
   const unsigned k    = (unsigned)(uintptr_t)arg;
   PS_GPU        *g    = &GPU_L[k];
   /* The generation the workers were started at, not the one this thread
    * first sees: lane 0 may publish a batch before it is scheduled. */
   int            seen = 0;

   sthread_setname("beetle-gpu-band");

   for (;;)
   {
      int key, gen = retro_atomic_load_acquire_int(&gpu_batch_gen);
      if (gen == seen)
      {
         key = retro_eventcount_prepare_wait(&gpu_ec_batch);
         gen = retro_atomic_load_acquire_int(&gpu_batch_gen);
         if (gen == seen)
         {
            if (retro_atomic_load_acquire_int(&gpu_thread_quit))
            {
               retro_eventcount_cancel_wait(&gpu_ec_batch);
               return;
            }
            retro_eventcount_commit_wait(&gpu_ec_batch, key);
            continue;
         }
         retro_eventcount_cancel_wait(&gpu_ec_batch);
      }
      seen = gen;
      gpu_lane_bands(g, k, gpu_batch_whole);
      gpu_back_range(g, gpu_batch_start, gpu_batch_end);
      if (retro_atomic_fetch_sub_int(&gpu_batch_left, 1) == 1)
         retro_eventcount_notify(&gpu_ec_done);
   }
}

/* Lane 0 runs [r, e) with the workers and waits for them. */
static void gpu_lanes_batch(size_t r, size_t e, bool alone)
{
   alone = alone || gpu_serial.on;
   gpu_batch_start = r;
   gpu_batch_end   = e;
   gpu_batch_whole = alone;
   retro_atomic_store_release_int(&gpu_batch_left, (int)gpu_lanes - 1);
   retro_atomic_fetch_add_int(&gpu_batch_gen, 1);
   retro_eventcount_notify(&gpu_ec_batch);

   gpu_lane_bands(&GPU_R, 0, alone);
   gpu_back_range(&GPU_R, r, e);

   for (;;)
   {
      int key;
      if (!retro_atomic_load_acquire_int(&gpu_batch_left))
         break;
      key = retro_eventcount_prepare_wait(&gpu_ec_done);
      if (!retro_atomic_load_acquire_int(&gpu_batch_left))
      {
         retro_eventcount_cancel_wait(&gpu_ec_done);
         break;
      }
      retro_eventcount_commit_wait(&gpu_ec_done, key);
   }
}

/* The texture cache drawing in order would hold, from the lanes' caches,
 * into lane 0's: for each index, the line of the lane that read it last
 * in drawing order (tc_pos).  While no draw has written under a cached
 * line, every lane's lines hold what VRAM holds, so the data comes along.
 * All lanes idle. */
static void gpu_lanes_merge(void)
{
   unsigned i, k;
   for (i = 0; i < 256; i++)
   {
      unsigned best = 0;
      for (k = 1; k < gpu_lanes; k++)
         if (GPU_L[k].tc_pos[i] > GPU_L[best].tc_pos[i])
            best = k;
      if (best)
      {
         GPU_R.TexCache[i]  = GPU_L[best].TexCache[i];
         GPU_R.tc_pos[i]    = GPU_L[best].tc_pos[i];
      }
   }
   GPU_R.last_tex_line = ~0U;
   GPU_R.last_tex_c    = NULL;
}

/* A Patch Manager picture's records */
static uint32_t gpu_rec_flags_picture(const uint32_t *rec)
{
   switch (rec[0] & 0xFF)
   {
      case GPU_REC_CMDOV:
         return rec[1] & (GPU_CMD_BARRIER | GPU_CMD_SERIAL | GPU_CMD_WHOLE
               | GPU_CMD_BANDED);
      case GPU_REC_OVBEGIN:
      case GPU_REC_OVCAPTURE:
         return GPU_CMD_WHOLE;
   }
   return 0;
}

static INLINE uint32_t gpu_rec_flags(const uint32_t *rec)
{
   switch (rec[0] & 0xFF)
   {
      case GPU_REC_CMD:
         return rec[1] & (GPU_CMD_BARRIER | GPU_CMD_SERIAL | GPU_CMD_WHOLE
               | GPU_CMD_BANDED);
      case GPU_REC_COPY:
      case GPU_REC_CLEAR:
      case GPU_REC_RECT:
         return GPU_CMD_WHOLE;
      default:
         return gpu_rec_flags_picture(rec);
   }
   return 0;
}

/* The records in [r, w) through the lanes: batches between boundaries. */
static void gpu_lanes_run(size_t r, size_t w)
{
   size_t retired = r;
   while (r != w && !retro_atomic_load_acquire_int(&gpu_ring_drop))
   {
      uint32_t *rec = &gpu_ring[r & GPU_RING_MASK];
      uint32_t  f   = gpu_rec_flags(rec);
      size_t    e   = r + 1 + (rec[0] >> 8);

      if ((f & GPU_CMD_SERIAL) && !gpu_serial.on)
      {
         gpu_lanes_merge();
         gpu_serial.on = true;
      }
      if (!(f & (GPU_CMD_WHOLE | GPU_CMD_BANDED)))
         while (e != w)
         {
            uint32_t *next = &gpu_ring[e & GPU_RING_MASK];
            uint32_t  nf   = gpu_rec_flags(next);
            if (nf & (GPU_CMD_BARRIER | GPU_CMD_SERIAL | GPU_CMD_WHOLE))
               break;
            e += 1 + (next[0] >> 8);
            if (nf & GPU_CMD_BANDED)
            {
               f |= GPU_CMD_BANDED;
               break;
            }
         }
      gpu_lanes_batch(r, e, (f & GPU_CMD_WHOLE) != 0);
      if (f & GPU_CMD_BANDED)
      {
         /* The CLUT lane 0 loaded drawing alone, which the others did not
          * read VRAM for */
         unsigned k;
         for (k = 1; k < gpu_lanes; k++)
         {
            memcpy(GPU_L[k].CLUT_Cache, GPU_R.CLUT_Cache,
                  sizeof(GPU_R.CLUT_Cache));
            GPU_L[k].CLUT_Cache_VB = GPU_R.CLUT_Cache_VB;
         }
         gpu_serial.on = false;
      }
      r = e;
      if (r - retired >= GPU_RING_RETIRE)
      {
         retro_atomic_store_release_size(&gpu_ring_read.at, r);
         retro_eventcount_notify(&gpu_ec_idle);
         retired = r;
      }
      else
         retro_atomic_store_release_size(&gpu_ring_read.at, r);
   }
}

static void gpu_thread_main(void *unused)
{
   size_t r = retro_atomic_load_acquire_size(&gpu_ring_read.at);
   (void)unused;

   sthread_setname("beetle-gpu");

   for (;;)
   {
      size_t w = retro_atomic_load_acquire_size(&gpu_ring_write.at);
      size_t retired;

      if (r == w)
      {
         int key = retro_eventcount_prepare_wait(&gpu_ec_work);
         if (     retro_atomic_load_acquire_size(&gpu_ring_write.at) != r
               || retro_atomic_load_acquire_int(&gpu_thread_quit))
         {
            retro_eventcount_cancel_wait(&gpu_ec_work);
            if (     retro_atomic_load_acquire_int(&gpu_thread_quit)
                  && retro_atomic_load_acquire_size(&gpu_ring_write.at) == r)
               return;
            continue;
         }
         retro_eventcount_commit_wait(&gpu_ec_work, key);
         continue;
      }

      if (gpu_lanes > 1)
         gpu_lanes_run(r, w);
      else
      {
         size_t told = r;
         retired = r;
         while (r != w && !retro_atomic_load_acquire_int(&gpu_ring_drop))
         {
            uint32_t *rec = &gpu_ring[r & GPU_RING_MASK];
            gpu_back_run(&GPU_R, rec);
            r += 1 + (rec[0] >> 8);
            if (r - retired >= GPU_RING_RETIRE)
            {
               retro_atomic_store_release_size(&gpu_ring_read.at, r);
               retro_eventcount_notify(&gpu_ec_idle);
               retired = r;
            }
            else if (r - told >= GPU_RING_TELL)
            {
               retro_atomic_store_release_size(&gpu_ring_read.at, r);
               told = r;
            }
         }
      }
      r = w;
      retro_atomic_store_release_size(&gpu_ring_read.at, r);
      retro_eventcount_notify(&gpu_ec_idle);
   }
}

/* ------------------------------------------------------------------ */
/* Producer                                                            */

/* A running consumer sees what is published; a parked one is woken for
 * GPU_RING_WAKE words at a time, or at once when the producer is about to
 * wait or the frame ends (wake). */
static INLINE void gpu_ring_publish_wake(bool wake)
{
   if (gpu_w_pub != gpu_w_pos)
   {
      retro_atomic_store_release_size(&gpu_ring_write.at, gpu_w_pos);
      gpu_w_pub = gpu_w_pos;
   }
   if (gpu_w_woke != gpu_w_pos && (wake || gpu_w_pos - gpu_w_woke >= GPU_RING_WAKE))
   {
      gpu_w_woke = gpu_w_pos;
      retro_eventcount_notify(&gpu_ec_work);
   }
}

static INLINE void gpu_ring_publish(void)
{
   gpu_ring_publish_wake(true);
}

/* Park until the consumer's position satisfies room for need words, or,
 * with need 0, until it has caught up. */
static void gpu_ring_wait(size_t need)
{
   gpu_ring_publish();
   for (;;)
   {
      int key;
      gpu_r_seen = retro_atomic_load_acquire_size(&gpu_ring_read.at);
      if (need ? (gpu_w_pos + need - gpu_r_seen <= GPU_RING_WORDS)
               : (gpu_r_seen == gpu_w_pos))
         return;
      key = retro_eventcount_prepare_wait(&gpu_ec_idle);
      gpu_r_seen = retro_atomic_load_acquire_size(&gpu_ring_read.at);
      if (need ? (gpu_w_pos + need - gpu_r_seen <= GPU_RING_WORDS)
               : (gpu_r_seen == gpu_w_pos))
      {
         retro_eventcount_cancel_wait(&gpu_ec_idle);
         return;
      }
      retro_eventcount_commit_wait(&gpu_ec_idle, key);
   }
}

static void gpu_back_push(void);

static INLINE void gpu_fbw_close(void)
{
   if (!gpu_fbw_hdr)
      return;
   *gpu_fbw_hdr  = GPU_REC(GPU_REC_FBWRITE, gpu_fbw_len);
   gpu_w_pos    += 1 + gpu_fbw_len;
   gpu_left.last = gpu_w_pos;
   gpu_fbw_hdr   = NULL;
   gpu_fbw_whole = false;
   if (gpu_w_pos - gpu_w_pub >= GPU_RING_BATCH)
      gpu_ring_publish_wake(false);
}

/* Room for n contiguous words, a record's header included; the record is
 * written in place and handed over by gpu_ring_commit. */
static uint32_t *gpu_ring_reserve(uint32_t n)
{
   uint32_t at;

   gpu_fbw_close();
   if (gpu_back_stale)
      gpu_back_push();

   at = (uint32_t)(gpu_w_pos & GPU_RING_MASK);
   if (at + n > GPU_RING_WORDS)
   {
      uint32_t pad = GPU_RING_WORDS - at;
      if (gpu_w_pos + pad - gpu_r_seen > GPU_RING_WORDS)
         gpu_ring_wait(pad);
      gpu_ring[at] = GPU_REC(GPU_REC_PAD, pad - 1);
      gpu_w_pos   += pad;
   }
   if (gpu_w_pos + n - gpu_r_seen > GPU_RING_WORDS)
      gpu_ring_wait(n);
   return &gpu_ring[gpu_w_pos & GPU_RING_MASK];
}

static INLINE void gpu_ring_commit(uint32_t n)
{
   gpu_w_pos += n;
   if (gpu_w_pos - gpu_w_pub >= GPU_RING_BATCH)
      gpu_ring_publish_wake(false);
}

/* The display state line skipping reads, when it has changed: the field
 * is the console's own (GPU_DrawField). */
static INLINE void gpu_thread_disp(void)
{
   uint32_t *rec;
   const uint32_t field = GPU_DrawField(&GPU);
   if (     gpu_disp_valid
         && gpu_disp_sent[0] == GPU.DisplayMode
         && gpu_disp_sent[1] == GPU.DisplayFB_YStart
         && gpu_disp_sent[2] == field)
      return;
   rec    = gpu_ring_reserve(4);
   rec[0] = GPU_REC(GPU_REC_DISP, 3);
   rec[1] = gpu_disp_sent[0] = GPU.DisplayMode;
   rec[2] = gpu_disp_sent[1] = GPU.DisplayFB_YStart;
   rec[3] = gpu_disp_sent[2] = field;
   gpu_disp_valid = true;
   gpu_ring_commit(4);
}

/* Starts a command record; its words go where the return points. */
static GPU_REC_INLINE uint32_t *gpu_thread_cmd_begin(unsigned len)
{
   uint32_t *rec;
   gpu_thread_disp();
   rec             = gpu_ring_reserve(2 + len + 12);
   GPU.pgxp_side   = rec + 2 + len;
   GPU.pgxp_side_n = 0;
   return rec;
}

/* Tile rows (bits of a 64-bit mask) and columns (of a 32-bit one) a
 * native rectangle covers, wrapping at 1024x512 as VRAM does. */
static INLINE uint32_t gpu_tile_cols(uint32_t rect0, uint32_t rect1)
{
   const uint32_t x = rect0 & 1023, w = rect1 & 0xFFFF;
   const uint32_t c0 = x >> 5, n = ((x + w - 1) >> 5) - c0 + 1;
   uint32_t m;
   if (n >= 32)
      return ~0u;
   m = (1u << n) - 1;
   return c0 ? (m << c0) | (m >> (32 - c0)) : m;
}

static INLINE uint64_t gpu_tile_rows(uint32_t rect0, uint32_t rect1)
{
   const uint32_t y = (rect0 >> 16) & 511, h = rect1 >> 16;
   const uint32_t r0 = y >> 3, n = ((y + h - 1) >> 3) - r0 + 1;
   uint64_t m;
   if (n >= 64)
      return ~(uint64_t)0;
   m = ((uint64_t)1 << n) - 1;
   return r0 ? (m << r0) | (m >> (64 - r0)) : m;
}

static void gpu_tiles_mark(uint32_t *t, uint32_t rect0, uint32_t rect1)
{
   const uint32_t cols = gpu_tile_cols(rect0, rect1);
   const uint64_t rows = gpu_tile_rows(rect0, rect1);
   unsigned r;
   for (r = 0; r < 64; r++)
      if (rows & ((uint64_t)1 << r))
         t[r] |= cols;
}

/* Whether the consumer has yet to reach a record's end */
static INLINE bool gpu_ring_ahead(size_t end)
{
   if (end - gpu_r_seen - 1 >= GPU_RING_WORDS)
      return false;
   gpu_r_seen = retro_atomic_load_acquire_size(&gpu_ring_read.at);
   return end - gpu_r_seen - 1 < GPU_RING_WORDS;
}

/* A transfer from the CPU that is not over goes on writing its rectangle */
static void gpu_left_transfer(void)
{
   if (GPU.InCmd & INCMD_FBWRITE)
      gpu_tiles_mark(gpu_left.tiles[1], GPU.FBRW_X | (GPU.FBRW_Y << 16),
            GPU.FBRW_W | (GPU.FBRW_H << 16));
}

/* With every thread idle */
static void gpu_left_none(void)
{
   memset(gpu_left.tiles, 0, sizeof(gpu_left.tiles));
   gpu_left.end  = gpu_left.last = gpu_w_pos;
   gpu_left.clip = false;
   gpu_left.none = false;
   gpu_left_transfer();
}

/* What a command writes: a drawing within the drawing area, which is
 * looked at once while it stays */
static GPU_REC_INLINE void gpu_left_command(uint32_t cc, const uint32_t *cb)
{
   uint32_t *const t = gpu_left.tiles[1];

   if (cc - 0x20u < 0x60u)
   {
      if (MDFN_LIKELY(gpu_left.clip))
         return;
      gpu_left.clip = true;
      if (GPU.ClipX1 >= GPU.ClipX0 && GPU.ClipY1 >= GPU.ClipY0)
         gpu_tiles_mark(t, (uint32_t)GPU.ClipX0 | ((uint32_t)GPU.ClipY0 << 16),
               (uint32_t)(GPU.ClipX1 - GPU.ClipX0 + 1)
               | ((uint32_t)(GPU.ClipY1 - GPU.ClipY0 + 1) << 16));
   }
   else if (cc >= 0xE3 && cc <= 0xE4)
      gpu_left.clip = false;
   else if (cc == 0x02)
      gpu_tiles_mark(t, cb[1] & 0x01FF03F0u,
            ((cb[2] & 0x3FFu) + 16) | ((cb[2] & 0x01FF0000u) + 0x10000u));
   else if (cc >= 0x80 && cc <= 0x9F)
      gpu_tiles_mark(t, cb[2] & 0x01FF03FFu,
            (((cb[3] - 1) & 0x3FFu) + 1)
            | (((((cb[3] >> 16) - 1) & 0x1FFu) + 1) << 16));
   else if (cc >= 0xA0 && cc <= 0xBF)
      gpu_left_transfer();
}

/* What has gone is taken out: at every line, that little is left in which is
 * no more */
static INLINE void gpu_left_turn(void)
{
   if (gpu_left.none && gpu_left.last == gpu_left.end && !gpu_fbw_hdr)
      return;
   if (gpu_ring_ahead(gpu_left.end))
      return;
   /* (an open record's words are not counted yet) */
   gpu_fbw_close();
   gpu_left.none = gpu_left.last == gpu_left.end;
   memcpy(gpu_left.tiles[0], gpu_left.tiles[1], sizeof(gpu_left.tiles[0]));
   memset(gpu_left.tiles[1], 0, sizeof(gpu_left.tiles[1]));
   gpu_left.end  = gpu_left.last;
   gpu_left.clip = false;
   gpu_left_transfer();
}

/* Whether any record left may write row y of VRAM from x on, w pixels */
static INLINE bool gpu_left_vram(uint32_t x, uint32_t y, uint32_t w)
{
   const uint32_t cols = gpu_tile_cols(x, w);

   return ((gpu_left.tiles[0][(y & 511) >> 3]
            | gpu_left.tiles[1][(y & 511) >> 3]) & cols) != 0;
}

/* Whether the emulation thread is to scan a line out itself, whose pixels
 * are there when the record that ends at source is done: the GPU thread has
 * much to do before it would, and nothing it has left writes the line. */
static bool gpu_scan_now(int32_t dest_line, size_t source)
{
   if (gpu_w_pos - gpu_r_seen <= GPU_RING_BEHIND)
      return false;
   gpu_r_seen = retro_atomic_load_acquire_size(&gpu_ring_read.at);
   return gpu_w_pos - gpu_r_seen > GPU_RING_BEHIND
      && (uint32_t)dest_line < GPU_DEST_LINE_MAX
      && !gpu_ring_ahead(source)
      && !gpu_ring_ahead(gpu_left.whole)
      && !gpu_ring_ahead(gpu_left.line[dest_line]);
}

/* A line's record is queued, or with -1 one that writes more */
static INLINE void gpu_left_surface(int32_t dest_line)
{
   gpu_left.surface = gpu_w_pos;
   if ((uint32_t)dest_line < GPU_DEST_LINE_MAX)
      gpu_left.line[dest_line] = gpu_w_pos;
   else
      gpu_left.whole = gpu_w_pos;
}

static bool gpu_tiles_hit(const uint32_t *t, uint32_t rect0, uint32_t rect1)
{
   const uint32_t cols = gpu_tile_cols(rect0, rect1);
   const uint64_t rows = gpu_tile_rows(rect0, rect1);
   unsigned r;
   for (r = 0; r < 64; r++)
      if ((rows & ((uint64_t)1 << r)) && (t[r] & cols))
         return true;
   return false;
}

static INLINE bool gpu_rects_meet(uint32_t a0, uint32_t a1,
      uint32_t b0, uint32_t b1)
{
   return (gpu_tile_cols(a0, a1) & gpu_tile_cols(b0, b1))
      && (gpu_tile_rows(a0, a1) & gpu_tile_rows(b0, b1));
}

/* The lanes' boundary before and after a command, from what it wrote and
 * read (gpu.h, fp_*):
 *  - a command that reads, from its texture page or CLUT, tiles the lanes
 *    may have written since their last boundary, or writes tiles they may
 *    have read, waits for them;
 *  - a draw under the texture page while the cache may hold lines of it,
 *    the command's own reads included, leaves cached lines that VRAM no
 *    longer matches: the lanes merge their caches into the one drawing in
 *    order would hold, and lane 0 draws alone until the cache is next
 *    invalidated;
 *  - so does a draw over its own CLUT, which every lane loads, and a lane
 *    that is ahead may draw over before the last has;
 *  - a copy reads anywhere, and runs alone.
 * Rectangles are worked at the granularity of tiles, which only ever
 * makes a boundary more likely. */
static uint32_t gpu_lanes_flags(uint32_t cc, bool cont)
{
   const bool     inval    = GPU.tc_invalidated;
   const bool     write    = GPU.fp_write[1] != 0;
   /* The 256 halfwords the texture cache can hold lines of, across the
    * texture modes, at the texture page */
   const uint32_t page0    = GPU.TexPageX | (GPU.TexPageY << 16);
   const uint32_t page1    = 256u | (256u << 16);
   /* The halfwords this command's texels come from: the page at its mode */
   const uint32_t read1    = (64u << (GPU.TexMode ? (GPU.TexMode > 1 ? 2 : 1)
            : 0)) | (256u << 16);
   const bool     nonempty = (!inval && gpu_f_nonempty) || GPU.fp_textured;
   const bool     dirty    = write
      && ((nonempty
               && gpu_rects_meet(GPU.fp_write[0], GPU.fp_write[1], page0, page1))
            || (GPU.fp_clut[1]
               && gpu_rects_meet(GPU.fp_write[0], GPU.fp_write[1],
                  GPU.fp_clut[0], GPU.fp_clut[1])));
   uint32_t       f        = 0;

   if (!cont && cc >= 0x80 && cc <= 0x9F)
      f |= GPU_CMD_WHOLE;
   if (!gpu_f_serial)
   {
      if (dirty)
         f |= GPU_CMD_SERIAL;
      else if ((GPU.fp_textured
               && (   gpu_tiles_hit(gpu_tiles, page0, read1)
                   || (GPU.fp_clut[1]
                      && gpu_tiles_hit(gpu_tiles,
                         GPU.fp_clut[0], GPU.fp_clut[1]))))
            || (write && gpu_tiles_hit(gpu_rtiles,
                  GPU.fp_write[0], GPU.fp_write[1])))
         f |= GPU_CMD_BARRIER;
   }
   else if (inval && !dirty)
      f |= GPU_CMD_BANDED;

   if (f)
   {
      memset(gpu_tiles,  0, sizeof(gpu_tiles));
      memset(gpu_rtiles, 0, sizeof(gpu_rtiles));
   }
   if (f & GPU_CMD_SERIAL)
      gpu_f_serial = true;
   /* The command that ends lane 0 drawing alone is still marked: what
    * it writes, such as a transfer, goes on in bands */
   if (f & GPU_CMD_BANDED)
      gpu_f_serial = false;
   if (!gpu_f_serial && !(f & GPU_CMD_WHOLE))
   {
      if (write)
         gpu_tiles_mark(gpu_tiles, GPU.fp_write[0], GPU.fp_write[1]);
      if (GPU.fp_textured)
      {
         gpu_tiles_mark(gpu_rtiles, page0, read1);
         if (GPU.fp_clut[1])
            gpu_tiles_mark(gpu_rtiles, GPU.fp_clut[0], GPU.fp_clut[1]);
      }
   }

   gpu_f_nonempty     = nonempty;
   GPU.tc_invalidated = false;
   return f;
}

static GPU_REC_INLINE void gpu_thread_cmd_end(uint32_t *rec, uint32_t cc, bool cont,
      unsigned len, bool ov)
{
   const uint32_t plen = 1 + len + 4 * GPU.pgxp_side_n;
   /* (a picture's command is its own kind before the thread can see it) */
   rec[0] = GPU_REC(ov ? GPU_REC_CMDOV : GPU_REC_CMD, plen);
   rec[1] = cc | ((uint32_t)cont << 8) | ((uint32_t)len << 16);
   if (GPU.tc_track)
      rec[1] |= gpu_lanes_flags(cc, cont);
   if (ov)
   {
      gpu_ring_commit(1 + plen);
      return;
   }
   gpu_left_command(cc, rec + 2);
   gpu_ring_commit(1 + plen);
   gpu_left.last = gpu_w_pos;
}

/* A CPU-to-VRAM transfer of words words starts.  Under a GPU renderer
 * its record holds all of it, contiguous, so that the renderer can read
 * the finished transfer out of the ring (gpu_thread_fbwrite_lend)
 * instead of waiting for it to reach VRAM.  A masked transfer needs VRAM
 * itself, and on a big-endian host the words' halves are not the pixels'
 * order, so those go in chunks and the upload waits. */
static void gpu_thread_fbwrite_begin(uint32_t words)
{
#ifndef MSB_FIRST
   if (     rhi_intf_is_type() != RHI_SOFTWARE
         && !GPU.MaskEvalAND
         && words < GPU_RING_WORDS / 2)
   {
      gpu_fbw_hdr   = gpu_ring_reserve(1 + words);
      gpu_fbw_len   = 0;
      gpu_fbw_whole = true;
   }
#endif
}

static GPU_REC_INLINE void gpu_thread_fbwrite(uint32_t word)
{
   if (!gpu_fbw_hdr)
   {
      gpu_fbw_hdr = gpu_ring_reserve(1 + GPU_FBW_CHUNK);
      gpu_fbw_len = 0;
   }
   gpu_fbw_hdr[1 + gpu_fbw_len++] = word;
   if (!gpu_fbw_whole && gpu_fbw_len == GPU_FBW_CHUNK)
      gpu_fbw_close();
}

/* The finished transfer's pixels, in place in its record, rows the
 * transfer's width apart; NULL if it went in chunks.  With the mask bit
 * forced on, it goes into the words here, as the GPU thread puts it into
 * VRAM.  Valid until the record is handed over (gpu_thread_fbwrite_end). */
static const uint16_t *gpu_thread_fbwrite_lend(void)
{
   uint32_t i;
   if (!gpu_fbw_whole || !gpu_fbw_hdr)
      return NULL;
   if (GPU.MaskSetOR)
      for (i = 0; i < gpu_fbw_len; i++)
         gpu_fbw_hdr[1 + i] |= 0x80008000u;
   return (const uint16_t*)(gpu_fbw_hdr + 1);
}

static void gpu_thread_fbwrite_end(void)
{
   gpu_fbw_close();
}

static void gpu_thread_gp1(uint32_t v)
{
   uint32_t *rec = gpu_ring_reserve(2);
   rec[0] = GPU_REC(GPU_REC_GP1, 1);
   rec[1] = v;
   gpu_ring_commit(2);
}

static void gpu_thread_scanout(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, bool rgb24, bool skip_margin,
      int32_t udx_start, int32_t udx_end, uint32_t udmw, int32_t ufb_x)
{
   uint32_t *rec;
   const int32_t up    = GPU.upscale_factor;
   const int32_t width = udx_end > udx_start ? (udx_end - udx_start) / up : 0;

   gpu_left_turn();
   if (     gpu_scan_now(dest_line, 0)
         && !gpu_left_vram((uint32_t)(ufb_x / (2 * up)), y,
            (uint32_t)(rgb24 ? width + (width >> 1) + 2 : width + 1)))
   {
      gpu_scanout_line(surface, dest_line, y, rgb24, skip_margin, udx_start,
            udx_end, udmw, ufb_x, GPU.vram, GPU.upscale_factor);
      return;
   }
   rec    = gpu_ring_reserve(10);
   rec[0] = GPU_REC(GPU_REC_SCANOUT, 9);
   gpu_put_ptr(rec + 1, surface);
   rec[3] = (uint32_t)dest_line;
   rec[4] = y;
   rec[5] = (rgb24 ? 1u : 0u) | (skip_margin ? 2u : 0u);
   rec[6] = (uint32_t)udx_start;
   rec[7] = (uint32_t)udx_end;
   rec[8] = udmw;
   rec[9] = (uint32_t)ufb_x;
   gpu_ring_commit(10);
   gpu_left_surface(dest_line);
}

/* (from one surface to another) */
static void gpu_thread_copy(void *dst, const void *src, size_t bytes)
{
   uint32_t *rec;
   if (gpu_scan_now(0, gpu_left.surface))
   {
      memcpy(dst, src, bytes);
      return;
   }
   rec    = gpu_ring_reserve(6);
   rec[0] = GPU_REC(GPU_REC_COPY, 5);
   gpu_put_ptr(rec + 1, dst);
   gpu_put_ptr(rec + 3, src);
   rec[5] = (uint32_t)bytes;
   gpu_ring_commit(6);
   gpu_left_surface(-1);
}

/* Its record's end, and a picture's: when that is done the pixels are there
 * (gpu_thread_picture) */
static size_t gpu_thread_rect(uint16_t *dst, unsigned dpitch,
      const uint16_t *src, unsigned spitch, unsigned words, unsigned rows)
{
   uint32_t *rec = gpu_ring_reserve(9);
   rec[0] = GPU_REC(GPU_REC_RECT, 8);
   gpu_put_ptr(rec + 1, dst);
   gpu_put_ptr(rec + 3, src);
   rec[5] = dpitch;
   rec[6] = spitch;
   rec[7] = words;
   rec[8] = rows;
   gpu_ring_commit(9);
   /* (back from the stash, anywhere in VRAM) */
   if (dst >= GPU.vram && dst < GPU.vram + (size_t)512 * GPU.native_row_stride)
   {
      memset(gpu_left.tiles[1], 0xFF, sizeof(gpu_left.tiles[1]));
      gpu_left.last = gpu_w_pos;
   }
   return gpu_w_pos;
}

static void gpu_thread_picture(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, const uint16_t *src, unsigned spitch,
      bool skip_margin, int32_t udx_start, int32_t udx_end, uint32_t udmw,
      int32_t ufb_x, size_t source)
{
   uint32_t *rec;

   gpu_left_turn();
   if (gpu_scan_now(dest_line, source))
   {
      gpu_scanout_picture(surface, dest_line, src, spitch, skip_margin,
            udx_start, udx_end, udmw, ufb_x, GPU.upscale_factor);
      return;
   }
   rec     = gpu_ring_reserve(13);
   rec[0]  = GPU_REC(GPU_REC_PICTURE, 12);
   gpu_put_ptr(rec + 1, surface);
   rec[3]  = (uint32_t)dest_line;
   rec[4]  = y;
   gpu_put_ptr(rec + 5, src);
   rec[7]  = spitch;
   rec[8]  = skip_margin ? 1u : 0u;
   rec[9]  = (uint32_t)udx_start;
   rec[10] = (uint32_t)udx_end;
   rec[11] = udmw;
   rec[12] = (uint32_t)ufb_x;
   gpu_ring_commit(13);
   gpu_left_surface(dest_line);
}

static void gpu_thread_lane(bool free, bool dropped)
{
   uint32_t *rec = gpu_ring_reserve(2);
   rec[0] = GPU_REC(GPU_REC_LANE, 1);
   rec[1] = (free ? 1u : 0u) | (dropped ? 2u : 0u);
   gpu_ring_commit(2);
   gpu_left.clip = false;
}

/* A picture's records (gpu_back_picture) */
static void gpu_thread_ov_begin(void)
{
   uint32_t *rec = gpu_ring_reserve(1);
   rec[0] = GPU_REC(GPU_REC_OVBEGIN, 0);
   gpu_ring_commit(1);
}

static size_t gpu_thread_ov_capture(uint16_t *dst, unsigned dpitch,
      unsigned x, unsigned y, unsigned w, unsigned h)
{
   uint32_t *rec = gpu_ring_reserve(6);
   rec[0] = GPU_REC(GPU_REC_OVCAPTURE, 5);
   gpu_put_ptr(rec + 1, dst);
   rec[3] = dpitch;
   rec[4] = x | (y << 16);
   rec[5] = w | (h << 16);
   gpu_ring_commit(6);
   return gpu_w_pos;
}

static void gpu_thread_fbwrite_ov(uint32_t word)
{
   uint32_t *rec = gpu_ring_reserve(2);
   rec[0] = GPU_REC(GPU_REC_FBWRITEOV, 1);
   rec[1] = word;
   gpu_ring_commit(2);
}

static void gpu_thread_clear(MDFN_Surface *surface, int32_t rows,
      int32_t cols)
{
   uint32_t *rec;
   if (gpu_scan_now(0, gpu_left.surface))
   {
      gpu_surface_clear_now(surface, rows, cols);
      return;
   }
   rec    = gpu_ring_reserve(5);
   rec[0] = GPU_REC(GPU_REC_CLEAR, 4);
   gpu_put_ptr(rec + 1, surface);
   rec[3] = (uint32_t)rows;
   rec[4] = (uint32_t)cols;
   gpu_ring_commit(5);
   gpu_left_surface(-1);
}

/* Wait for the GPU thread to finish everything handed to it. */
static void gpu_thread_drain(void)
{
   if (GPU.role != GPU_ROLE_FRONT)
      return;
   gpu_fbw_close();
   gpu_ring_wait(0);
}

/* The lanes take the emulation thread's state.  Called with every thread
 * idle, before the first record after a settle.  The lanes draw bands
 * when there are more than one and either they were asked for or the
 * picture is upscaled. */
static unsigned gpu_lane_count = 1;   /* lanes the threads were started for */
static bool     gpu_lanes_forced;

static void gpu_back_push(void)
{
   unsigned k;

   gpu_lanes = (gpu_lane_count > 1 && (gpu_lanes_forced || GPU.upscale_factor > 1))
      ? gpu_lane_count : 1;
   for (k = 0; k < gpu_lane_count; k++)
   {
      PS_GPU *g = &GPU_L[k];
      memcpy(g, &GPU, sizeof(*g));
      gpu_set_role(g, GPU_ROLE_BACK);
      g->band_lanes    = 0;
      g->band_lane     = (uint8_t)k;
      g->tc_track      = gpu_lanes > 1;
      g->tc_draw       = 0;
      g->tc_stamp      = 0;
      g->tc_row        = 0;
      memset(g->tc_pos, 0, sizeof(g->tc_pos));
      g->last_tex_line = ~0U;
      g->last_tex_c    = NULL;
      g->pgxp_side     = NULL;
      /* the other lane as the emulation thread keeps it */
      gpu_back_lane[k].l              = gpu_lane_kept;
      memcpy(gpu_back_lane[k].clut, gpu_lane_clut, sizeof(gpu_lane_clut));
      gpu_back_lane[k].clut_vb        = gpu_lane_clut_vb;
      memcpy(gpu_back_lane[k].tc, gpu_lane_tc, sizeof(gpu_lane_tc));
      memcpy(gpu_back_lane[k].tc_timing, gpu_lane_tc_timing,
            sizeof(gpu_lane_tc_timing));
      gpu_back_lane[k].timing_line    = gpu_lane_timing_line;
      gpu_back_lane[k].tc_invalidated = gpu_lane_tc_invalidated;
   }
   /* The cache the lanes start from may hold lines VRAM no longer
    * matches: lane 0 draws alone until it is next invalidated, as after
    * a draw under it */
   gpu_serial.on       = gpu_lanes > 1;
   /* The emulation thread works out the lanes' boundaries when they draw
    * bands (GPU_FP) */
   GPU.tc_track        = gpu_lanes > 1;
   memset(gpu_tiles,  0, sizeof(gpu_tiles));
   memset(gpu_rtiles, 0, sizeof(gpu_rtiles));
   /* A CPU-to-VRAM transfer still open goes on writing its rectangle in
    * bands: what reads it waits for the lanes, as when it began */
   if ((GPU.InCmd & INCMD_FBWRITE) && gpu_lanes > 1)
      gpu_tiles_mark(gpu_tiles, GPU.FBRW_X | (GPU.FBRW_Y << 16),
            GPU.FBRW_W | (GPU.FBRW_H << 16));
   gpu_f_serial        = gpu_serial.on;
   gpu_f_nonempty      = true;
   gpu_disp_sent[0]    = GPU.DisplayMode;
   gpu_disp_sent[1]    = GPU.DisplayFB_YStart;
   gpu_disp_sent[2]    = GPU.field_ram_readout;
   gpu_disp_valid      = true;
   gpu_back_stale      = false;
   gpu_left_none();
}

/* Before the GPU's state is read or changed from outside the GP0 stream:
 * the GPU thread finishes, the emulation thread takes back the texture
 * cache drawing in order would hold and the CLUT cache, and the lanes
 * restart from the emulation thread's state at the next record. */
static void gpu_thread_settle(void)
{
   if (GPU.role != GPU_ROLE_FRONT)
      return;
   gpu_thread_drain();
   if (gpu_back_stale)
      return;
   if (gpu_lanes > 1 && !gpu_serial.on)
      gpu_lanes_merge();
   memcpy(GPU.TexCache, GPU_R.TexCache, sizeof(GPU.TexCache));
   memcpy(GPU.CLUT_Cache, GPU_R.CLUT_Cache, sizeof(GPU.CLUT_Cache));
   GPU.last_tex_line = ~0U;
   GPU.last_tex_c    = NULL;
   gpu_back_stale    = true;
}

/* The same before a load that replaces all of what the thread draws into,
 * its caches and the GPU renderer's picture: what is not drawn yet is not
 * drawn any more. */
static void gpu_thread_settle_drop(void)
{
   if (GPU.role != GPU_ROLE_FRONT)
      return;
   retro_atomic_store_release_int(&gpu_ring_drop, 1);
   gpu_thread_drain();
   retro_atomic_store_release_int(&gpu_ring_drop, 0);
   gpu_back_stale = true;
}

static void gpu_thread_stop(void);

static void gpu_thread_start(unsigned lanes)
{
   unsigned k;
   if (gpu_thread)
      return;
   gpu_ring = (uint32_t*)malloc(GPU_RING_WORDS * sizeof(uint32_t));
   if (!gpu_ring)
      return;
   retro_atomic_size_init(&gpu_ring_write.at, 0);
   retro_atomic_size_init(&gpu_ring_read.at, 0);
   retro_atomic_int_init(&gpu_thread_quit, 0);
   retro_atomic_int_init(&gpu_ring_drop, 0);
   retro_atomic_int_init(&gpu_batch_gen, 0);
   retro_atomic_int_init(&gpu_batch_left, 0);
   gpu_w_pos = gpu_w_pub = gpu_w_woke = gpu_r_seen = 0;
   memset(&gpu_left, 0, sizeof(gpu_left));
   gpu_fbw_hdr = NULL;
   gpu_lane_count = 1;
   gpu_workers_n  = 0;
   if (!retro_eventcount_init(&gpu_ec_work))
      goto fail_ring;
   if (!retro_eventcount_init(&gpu_ec_idle))
      goto fail_work;
   if (!retro_eventcount_init(&gpu_ec_batch))
      goto fail_idle;
   if (!retro_eventcount_init(&gpu_ec_done))
      goto fail_batch;
   gpu_thread = sthread_create(gpu_thread_main, NULL);
   if (!gpu_thread)
      goto fail_done;
   /* Lanes the workers could not be had for are simply not used */
   for (k = 1; k < lanes; k++)
   {
      gpu_workers[k] = sthread_create(gpu_worker_main, (void*)(uintptr_t)k);
      if (!gpu_workers[k])
         break;
      gpu_workers_n++;
   }
   gpu_lane_count = 1 + gpu_workers_n;
   return;
fail_done:
   retro_eventcount_free(&gpu_ec_done);
fail_batch:
   retro_eventcount_free(&gpu_ec_batch);
fail_idle:
   retro_eventcount_free(&gpu_ec_idle);
fail_work:
   retro_eventcount_free(&gpu_ec_work);
fail_ring:
   free(gpu_ring);
   gpu_ring = NULL;
}

static void gpu_thread_stop(void)
{
   unsigned k;
   if (!gpu_thread)
      return;
   gpu_thread_settle();
   gpu_set_role(&GPU, GPU_ROLE_INLINE);
   GPU.tc_track = 0;
   retro_atomic_store_release_int(&gpu_thread_quit, 1);
   retro_eventcount_notify(&gpu_ec_work);
   retro_eventcount_notify(&gpu_ec_batch);
   sthread_join(gpu_thread);
   gpu_thread = NULL;
   for (k = 1; k <= gpu_workers_n; k++)
   {
      sthread_join(gpu_workers[k]);
      gpu_workers[k] = NULL;
   }
   gpu_workers_n  = 0;
   gpu_lane_count = 1;
   retro_eventcount_free(&gpu_ec_done);
   retro_eventcount_free(&gpu_ec_batch);
   retro_eventcount_free(&gpu_ec_idle);
   retro_eventcount_free(&gpu_ec_work);
   free(gpu_ring);
   gpu_ring = NULL;
}

void GPU_ThreadSelect(int lanes)
{
   static int      cores = -1;
   static int      asked;
   unsigned        want_lanes;

   /* Without a software renderer or framebuffer there is nothing to draw.
    * Fast physical cores: one for each thread; without the topology (the
    * consoles) everything stays inline unless a lane count is chosen. */
   if (cores < 0)
   {
      unsigned fast = 0, slow = 0;
      cores = sthread_get_core_topology(&fast, &slow) ? (int)fast : 1;
   }
   if (!rhi_intf_has_software_renderer() || (cores < 2 && lanes < 0))
      lanes = 0;

   /* Automatic: a lane for each fast core the emulation thread leaves */
   want_lanes = lanes < 0 ? (unsigned)(cores - 1) : (unsigned)lanes;
   if (want_lanes > GPU_LANES_MAX)
      want_lanes = GPU_LANES_MAX;

   /* Other lanes than the threads were started for: start them again */
   if (gpu_thread && lanes != asked)
   {
      gpu_thread_stop();
      gpu_back_stale = true;
   }
   asked = lanes;

   if (lanes && GPU.role == GPU_ROLE_INLINE)
   {
      gpu_thread_start(want_lanes ? want_lanes : 1);
      if (!gpu_thread)
         return;
      gpu_lanes_forced = lanes > 0;
      gpu_set_role(&GPU, GPU_ROLE_FRONT);
      gpu_back_stale       = true;
   }
   else if (!lanes && GPU.role == GPU_ROLE_FRONT)
   {
      gpu_thread_settle();
      gpu_set_role(&GPU, GPU_ROLE_INLINE);
      GPU.tc_track = 0;
   }
}

void GPU_ThreadFrameEnd(void)
{
   if (GPU.role != GPU_ROLE_FRONT)
      return;
   /* The software renderer presents what has been scanned out, a line of
    * which the GPU thread may have left to do. What it has else is for
    * pictures to come; and the GPU renderers present their own. */
   if (rhi_intf_is_type() == RHI_SOFTWARE && gpu_ring_ahead(gpu_left.surface))
      gpu_thread_drain();
   else
   {
      gpu_fbw_close();
      gpu_ring_publish();
   }
}

void GPU_ThreadSettle(void)
{
   gpu_thread_settle();
}

#else /* !GPU_HAVE_THREAD: everything runs inline */

static INLINE uint32_t *gpu_thread_cmd_begin(unsigned len) { (void)len; return NULL; }
static INLINE void gpu_thread_cmd_end(uint32_t *rec, uint32_t cc, bool cont, unsigned len, bool ov) { }
static INLINE void gpu_thread_fbwrite(uint32_t word) { }
static INLINE void gpu_thread_fbwrite_begin(uint32_t words) { }
static INLINE const uint16_t *gpu_thread_fbwrite_lend(void) { return NULL; }
static INLINE void gpu_thread_fbwrite_end(void) { }
static INLINE void gpu_thread_gp1(uint32_t v) { }
static INLINE void gpu_thread_lane(bool free, bool dropped) { }
static INLINE void gpu_thread_scanout(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, bool rgb24, bool skip_margin,
      int32_t udx_start, int32_t udx_end, uint32_t udmw, int32_t ufb_x) { }
static INLINE void gpu_thread_copy(void *dst, const void *src, size_t bytes) { }
static INLINE size_t gpu_thread_rect(uint16_t *dst, unsigned dpitch,
      const uint16_t *src, unsigned spitch, unsigned words, unsigned rows) { return 0; }
static INLINE void gpu_thread_picture(const MDFN_Surface *surface,
      int32_t dest_line, uint32_t y, const uint16_t *src, unsigned spitch,
      bool skip_margin, int32_t udx_start, int32_t udx_end, uint32_t udmw,
      int32_t ufb_x, size_t source) { }
static INLINE void gpu_thread_clear(MDFN_Surface *surface, int32_t rows,
      int32_t cols) { }
static INLINE void gpu_thread_ov_begin(void) { }
static INLINE size_t gpu_thread_ov_capture(uint16_t *dst, unsigned dpitch,
      unsigned x, unsigned y, unsigned w, unsigned h) { return 0; }
static INLINE void gpu_thread_fbwrite_ov(uint32_t word) { }
static INLINE void gpu_thread_drain(void) { }
static INLINE void gpu_thread_settle(void) { }
static INLINE void gpu_thread_settle_drop(void) { }
static INLINE void gpu_thread_stop(void) { }

void GPU_ThreadSelect(int lanes) { (void)lanes; }
void GPU_ThreadFrameEnd(void) { }
void GPU_ThreadSettle(void) { }

#endif
