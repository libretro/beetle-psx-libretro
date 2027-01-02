// WARNING WARNING WARNING:  ONLY use CanRead() method of BlitterFIFO, and NOT CanWrite(), since the FIFO is larger than the actual PS1 GPU FIFO to accommodate
// our lack of fancy superscalarish command sequencer.

#ifndef __MDFN_PSX_GPU_H
#define __MDFN_PSX_GPU_H

#include <stdint.h>
#include <boolean.h>
#include <math.h>

#include "../git.h"

#define INCMD_NONE     0
#define INCMD_PLINE    1
#define INCMD_QUAD     2
#define INCMD_FBWRITE  4
#define INCMD_FBREAD   8

/* Which part of the work a PS_GPU instance does.  INLINE does all of it
 * on the emulation thread.  With the GPU thread running, the emulation
 * thread's instance is FRONT: it decodes every GP0 command for emulated
 * timing and for the GL/Vulkan renderers, without touching VRAM.  The GPU
 * thread's instance is BACK: it runs the same commands from the ring and
 * draws them into VRAM, with no timing and no renderer calls. */
#define GPU_ROLE_INLINE 0
#define GPU_ROLE_FRONT  1
#define GPU_ROLE_BACK   2

#define DISP_VERT480    0x04
#define DISP_PAL        0x08
#define DISP_RGB24      0x10
#define DISP_INTERLACED 0x20

enum dither_mode
{
   DITHER_NATIVE   = 0,
   DITHER_UPSCALED,
   DITHER_OFF
};

struct tri_vertex
{
   int32_t x, y;
   int32_t u, v;
   int32_t r, g, b;
   // Precise x, y, and w coordinates using PGXP (if available)
   float precise[3];
   /* Precise colour in 1.0 == 0xFF scale: the GTE's pre-saturation value
    * when the PGXP shadow was accepted (may exceed 1.0), else r/g/b / 255.
    * Only consulted by the hardware renderers when the precise-colour
    * option is on. */
   float cf[3];
};
typedef struct tri_vertex tri_vertex;

struct i_group;
struct i_deltas;

struct line_point
{
   int32_t x, y;
   uint8_t r, g, b;
};
typedef struct line_point line_point;

#define vertex_swap(_type, _a, _b) \
{                           \
   _type tmp = _a;          \
   _a = _b;                 \
   _b = tmp;                \
}                           \

struct PS_GPU
{
   uint16_t CLUT_Cache[256];

   /* Which CLUT entries 0 to 15 are of, and in the upper half which the
    * others are of: bits 0 to 14 of its GP0 word, 0xFFFF for none.  The
    * console has them on their own (nugget, tests/gpu/cache-flush): a 4bpp
    * draw takes the first of a 256 colour one, and loads no others. */
   uint32_t CLUT_Cache_VB;

   struct   // Speedup-cache varibles, derived from other variables; shouldn't be saved in save states.
   {
      // TW*_* variables derived from tww, twh, twx, twy, TexPageX, TexPageY
      uint32_t TWX_AND;
      uint32_t TWX_ADD;

      uint32_t TWY_AND;
      uint32_t TWY_ADD;
   } SUCV;

   /* Pad so TexCache below starts on a 16-byte boundary relative to the
    * struct (CLUT_Cache 512 + CLUT_Cache_VB 4 + SUCV 16 = 532; +12 = 544).
    * Together with the 64-byte alignment of the GPU global this keeps
    * every 16-byte TexCache entry inside a single host cache line. */
   uint32_t TexCacheAlignPad_[3];

   struct TexCache_t
   {
      uint16_t Data[4];
      uint32_t Tag;
      /* Entry padded from 12 to 16 bytes: 4 entries per 64-byte host
       * cache line with no entry straddling a line boundary, and the
       * entry index scales by a power of two.  Not serialised - the
       * savestate path marshals Tag/Data element-wise. */
      uint32_t EntryPad_;
   } TexCache[256];

   /* Same-cache-line fast path for the textured-span inner loop: when a
    * pixel maps to the same texel cache line as the previous one (the common
    * case along a span), reuse the resolved cache pointer and skip the index
    * shuffle + tag compare. last_tex_c is void* to avoid the nested-struct
    * type in the header; reset (line=~0, c=NULL) before each draw command. */
   uint32_t last_tex_line;
   void    *last_tex_c;

   uint32_t DMAControl;

   /* The software VRAM is an exact 1024 * scale by 512 * scale image. */
   uint32_t vram_pitch;
   uint32_t native_row_stride;
   uint32_t span_scale_reciprocal;
   uint8_t upscale_factor;
   uint8_t dither_scale;
   uint8_t role;        /* GPU_ROLE_* */
   /* Band lanes (gpu_thread.c): 0, this instance draws every row; else
    * the rotation's lane count, of which it draws band_lane's bands of 8
    * native rows; GPU_BAND_NONE, it draws nothing and only follows the
    * raster state. */
   uint8_t band_lanes;
   uint8_t band_lane;
   /* Record where each texture cache index was last read (tc_pos), so the
    * lanes' caches can be merged into the one drawing in order would have */
   uint8_t tc_track;
   /* Drawing a Patch Manager picture into the overlay (gpu_ov): VRAM
    * access goes through it (gpu_common.h, texel_fetch) */
   uint8_t ov_view;
   /* GPU_TIMING_*, from role and upscale_factor (gpu_set_role): who
    * charges DrawTimeAvail for what the drawing reads */
   uint8_t timing;

   // Drawing stuff
   int32_t ClipX0;
   int32_t ClipY0;
   int32_t ClipX1;
   int32_t ClipY1;

   int32_t OffsX;
   int32_t OffsY;

   bool dtd;            // Dithering enable 
   bool dfe;

   uint32_t MaskSetOR;
   uint32_t MaskEvalAND;

   bool TexDisable;
   bool TexDisableAllowChange;

   uint8_t tww, twh, twx, twy;
   struct
   {
      uint8_t TexWindowXLUT_Pre[16];
      uint8_t TexWindowXLUT[256];
      uint8_t TexWindowXLUT_Post[16];
   };

   struct
   {
      uint8_t TexWindowYLUT_Pre[16];
      uint8_t TexWindowYLUT[256];
      uint8_t TexWindowYLUT_Post[16];
   };

   uint32_t TexPageX; // 0, 64, 128, 192, etc up to 960
   uint32_t TexPageY; // 0 or 256

   uint32_t SpriteFlip;

   uint32_t abr;        // Semi-transparency mode(0~3)
   uint32_t TexMode;

   struct
   {
      uint8_t RGB8SAT_Under[256];
      uint8_t RGB8SAT[256];
      uint8_t RGB8SAT_Over[256];
   };

   uint32_t DataReadBuffer;
   uint32_t DataReadBufferEx;

   bool IRQPending;

   // Powers of 2 for faster multiple equality testing(just for multi-testing; InCmd itself will only contain 0, or a power of 2).
   uint8_t InCmd;
   uint8_t InCmd_CC;

   tri_vertex InQuad_F3Vertices[3];
   uint32_t InQuad_clut;
   bool InQuad_invalidW;
   uint8_t InQuad_projection;
   uint32_t killQuadPart;	// bit flags for tris in quad that are to be culled

   // primitive UV offsets (used to correct flipped sprites)
   uint16_t off_u, off_v;
   // primitive UV limits (used to clamp texture sampling)
   uint16_t min_u, min_v, max_u, max_v;
   bool may_be_2d;

   line_point InPLine_PrevPoint;

   uint32_t FBRW_X;
   uint32_t FBRW_Y;
   uint32_t FBRW_W;
   uint32_t FBRW_H;
   uint32_t FBRW_CurY;
   uint32_t FBRW_CurX;

   //
   // Display Parameters
   //
   uint32_t DisplayMode;

   bool DisplayOff;
   uint32_t DisplayFB_XStart;
   uint32_t DisplayFB_YStart;

   bool display_possibly_dirty;
   unsigned display_change_count;

   uint32_t HorizStart;
   uint32_t HorizEnd;
   /* The overscan crop window for the frame being scanned out, latched
    * at its first visible line (rhi_common_crop_window) */
   uint32_t crop_window;

   uint32_t VertStart;
   uint32_t VertEnd;

   //
   // Display work vars
   //
   uint32_t DisplayFB_CurYOffset;
   uint32_t DisplayFB_CurLineYReadout;

   bool InVBlank;

   //
   //
   //
   uint32_t LinesPerField;
   uint32_t scanline;
   bool field;
   bool field_ram_readout;
   bool PhaseChange;

   uint32_t DotClockCounter;

   uint64_t GPUClockCounter;
   int32_t GPUClockRatio;
   int32_t LineClockCounter;
   int32_t LinePhase;

   int32_t DrawTimeAvail;

   int32_t lastts;

   /* Idle scheduling. While the GPU has nothing to draw its event is
    * virtual: it stays in the event list and the handler advances it
    * through the regular EventCycles grid points without an update
    * and without stopping the CPU for them, until the end of the line
    * where it turns real again. idle_last is the last grid point the
    * handler advanced through; idle_line_end is where the event turns
    * real. A GPU write wakes the GPU: the grid points up to the CPU's
    * last event check are advanced through as the regular cadence
    * would have run them, the state is brought to the last of them,
    * and the event turns real on the next one. Not saved: a loaded
    * state re-phases the grid, exactly as the ForceEventUpdates()
    * after every load always did. */
   bool idle_virtual;
   int32_t idle_last;
   int32_t idle_line_end;
   /* Where the line's part ends, seen or not. Not saved */
   int32_t part_end;
   /* Where the processor stops for it: at the next end of a line that it
    * sees without a register's read (GPU_NextSeen). Not saved */
   int32_t seen_ts;
   /* it is still where that is: nothing has been written that moves it */
   bool seen_known;
   /* Hysteresis: the event only goes virtual after whole grid
    * intervals with no GP0/GP1 or DMA write, so a stream of small
    * draws does not pay a wake for every one. */
   bool idle_write_seen;
   uint8_t idle_streak;
   /* While it draws, between the ends of a line's two parts: its event
    * is lazy (PSX_EventLazy), nothing it does there being seen but
    * through a device's register, which brings it up to date first. Not
    * saved: a load makes it real */
   bool lazy;

   bool sl_zero_reached;

   EmulateSpecStruct *espec;
   MDFN_Surface *surface;
   MDFN_Rect *DisplayRect;
   int32_t *LineWidths;
   bool HardwarePALType;
   int LineVisFirst, LineVisLast;

   /* Y, 8-bit source value (256 extra for saturation), X.
    * X is innermost so the four x-phases of one source value share a
    * host cache line: as a span cycles x&3, gouraud-continuous colour
    * values re-hit the same lines instead of hopping between four
    * 512-byte tables.  "dither offset" pointers used with ModTexel are
    * &DitherLUT[y][0][x] and index values at stride 4 (free scaled
    * addressing); direct sites index [y][value][x]. */
   uint8_t DitherLUT[4][512][4];

   /* Texture cache tags as emulated GPU timing sees them at an upscale:
    * the polygon timing walk and sprites fill them at native resolution,
    * so DrawTimeAvail does not depend on the internal resolution. At 1x
    * the TexCache tags serve timing and these are unused. */
   uint32_t TexCacheTimingTag[256];
   /* The line of the last timing fetch: its tag is known to match */
   uint32_t last_timing_line;

   /* Texture cache reads in drawing order while the lanes draw bands: the
    * stamp of the last read of each index, for the merge.  tc_draw counts
    * draws in its upper bits; a lane drawing bands stamps each row it
    * draws with (draw << 16) | the row's place in the draw (tc_row).
    * Unused, and not kept, otherwise. */
   uint64_t tc_pos[256];
   uint64_t tc_draw;
   uint64_t tc_stamp;
   /* Rows the current draw has visited, in drawing order: a triangle's
    * half can run bottom-up, so the row number does not order them */
   uint32_t tc_row;
   /* The texture cache and its stamps before a triangle the Line Render
    * enhancement adds, put back after it (gpu_polygon.c) */
   uint64_t tc_pos_line[256];
   struct TexCache_t TexCache_line[256];

   /* The emulation thread's account of the command it last ran, for the
    * lanes' hazards (gpu_thread.c): native rectangles as x | y << 16 and
    * w | h << 16, written, and read from the texture page and CLUT */
   uint32_t fp_write[2];
   uint32_t fp_page[2];
   uint32_t fp_clut[2];
   bool     fp_textured;
   bool     tc_invalidated;  /* the texture cache was invalidated */

   /*
   VRAM has to be a ptr type or else we have to rely on smartcode void* shenanigans to
   wrestle a variable-sized struct.
   */
   uint16_t *vram;

   /* PGXP vertices of the command being run, as the emulation thread
    * resolved them: written there and read back on the GPU thread, four
    * words each, from the command's ring record. */
   uint32_t *pgxp_side;
   unsigned  pgxp_side_n;
};
typedef struct PS_GPU PS_GPU;

#ifdef PSX_MEASURE_MODULATE
/* Texture-modulation saturation counters; see ModTexel in gpu_common.h.
 * Built only under -DPSX_MEASURE_MODULATE. */
void GPU_GetModulateStats(uint64_t *pixels, uint64_t *sat_pixels,
      uint64_t *sat_channels, uint32_t *peak);
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* A pointer the bus and the devices call a device's entry through: kept
 * to this library, so a call through it is one instruction as the call of
 * the function was */
#ifndef PSX_ENTRY
#if defined(__GNUC__) && !defined(_WIN32) && !defined(__CYGWIN__)
#define PSX_ENTRY __attribute__((visibility("hidden")))
#else
#define PSX_ENTRY
#endif
#endif

void     GPU_WriteDMA(uint32_t V, uint32_t addr);
/* a word of a patch's own list in patch memory: its command takes none
 * of the GPU's time */
void     GPU_WriteDMAPatch(uint32_t V, uint32_t addr);
void     GPU_BeginPGXPDepthGroup(void);
uint32_t GPU_ReadDMA(void);
bool     GPU_DMACanWrite(void);
/* Of n words that DMA sends from RAM, at addr there, those that are pixels
 * of a transfer to VRAM and leave it going on, or a command's but for its
 * last, taken at once as GPU_WriteDMA() takes them one by one: how many, 0
 * where it has to */
uint32_t GPU_WriteDMAWords(const uint32_t *src, uint32_t n);
/* GPU_ReadDMA() for up to n words at once, into dst: how many it read */
uint32_t GPU_ReadDMAWords(uint32_t *dst, uint32_t n);
int32_t  GPU_DrawPaidTS(void);
/* Up to when the GPU's updates find it owing that time and nothing else to
 * do, in the line's part it is in: 0 where one may do more */
int32_t  GPU_OwedRowEnd(void);
bool     GPU_DrawOwedAt(const int32_t sys_timestamp);
/* (GPU_Update, GPU_Write, GPU_Read, GPU_VirtualAdvance and GPU_WakeVirtual
 * are reached through pointers: see GPU_SetFreeCapable) */
extern PSX_ENTRY int32_t (*GPU_Update)(const int32_t sys_timestamp);

/* Puts the GPU back on its regular update cadence before something
 * changes the state its idle schedule relied on. from_cpu: the caller is
 * the running CPU core (a GP0/GP1 write, a timer 0 mode write), so the
 * grid points up to its last event check are processed first; false
 * from an event handler (a DMA transfer), where the event list has
 * already processed exactly what the regular cadence would have. */
void GPU_WakeFromIdle(bool from_cpu);

/* The GPU's update as called by another device's event (DMA): the state
 * advances, the idle schedule is untouched. */
void GPU_UpdatePassive(const int32_t sys_timestamp);

/* The event handler's path for the virtual GPU event. */
extern PSX_ENTRY int32_t (*GPU_VirtualAdvance)(const int32_t event_time);

/* Bring the GPU's state to the last grid point its cadence ran and make
 * its event real (PSX_WakeVirtual's second half). */
extern PSX_ENTRY void (*GPU_WakeVirtual)(void);

/* True while the GPU's event is virtual. */
bool GPU_EventVirtual(void);
int32_t GPU_IdleLineEnd(void);
int32_t GPU_IdleSeenTS(void);
int32_t GPU_PartEndTS(void);
bool GPU_FIFOMayInterrupt(void);
/* Its virtual events run up to the one at last, before the line's end is
 * next: no more than where it stands */
void GPU_VirtualRun(const int32_t last);
int32_t GPU_IdleStep(int32_t at, const int32_t now, const int32_t before);
void GPU_VirtualToEnd(const int32_t last);
int32_t GPU_StatusChangeTS(const int32_t next_event);
/* Its event real again: a write that may change what makes it lazy */
void GPU_Unlazy(void);
/* The end of the line's part seen: the processor waits for the next event */
void GPU_SeeLineEnd(void);

/* Used by rhi_lib_gl.c to access the VRAM contents and
 * to drive state restore points. */
uint16_t *GPU_get_vram(void);
/* Which rows of VRAM were written, for a renderer that keeps a copy of
 * it: see gpu.c. */
void GPU_WatchRows(bool on);
bool GPU_TakeWrittenRows(uint8_t rows[512]);
bool GPU_TransferRows(unsigned *y, unsigned *height);
/* The same renderer is shown every command that writes VRAM, before it
 * runs, on the emulation thread: @cc the command, @cb its words; @cont
 * for a quad's second triangle or a further vertex of a polyline, whose
 * words have no command word before them. @cc 0, with no words, says a
 * state was loaded: VRAM is another where GPU_LoadedVRAM says, and where
 * it was written since the rows were last taken. A NULL watch ends it. */
typedef void (*gpu_command_watch_t)(const PS_GPU *g, uint32_t cc, bool cont, const uint32_t *cb);
void GPU_WatchCommands(gpu_command_watch_t watch);
/* While a watch is told of a load: for each row whether the load changed
 * it and between which 32 pixel columns (MDFNSS_DIFF_CHANGED, _FIRST and
 * _LAST), or NULL when all of it may have. */
const uint16_t *GPU_LoadedVRAM(void);
/* With PGXP on, a polygon's three vertices follow the command that was
 * shown, before anything is drawn: the ones the software rasterizer is
 * given, with PGXP's places in precise[] and the depth in precise[2],
 * unless @flat, when it is 1 in all three. NULL ends it. */
typedef void (*gpu_polygon_watch_t)(const PS_GPU *g, const tri_vertex *vertices, bool flat);
extern gpu_polygon_watch_t gpu_polygon_watch;
/* The words of every CPU to VRAM transfer are also written, as they come,
 * into @words, 1024 by 512 of them, where they go in VRAM: neither the
 * mask test nor the mask bit set changes them, and drawing does not touch
 * them. NULL ends it. GPU_UploadMissing: how many of the last transfer's
 * have not come. GPU_UploadChanged: whether one that has is not the one
 * kept there before. */
void GPU_KeepUploads(uint16_t *words);
unsigned GPU_UploadMissing(void);
bool GPU_UploadChanged(void);
bool GPU_vram_upload_pending(void);
void     GPU_RestoreStateP1(bool load, bool sizing);
/* An upload to VRAM has begun and not had all its words. */
bool     GPU_UploadOpen(void);
void     GPU_RestoreStateP2(bool load);
void     GPU_RestoreStateP3(bool restore_vram);
void     GPU_SetStateSnapshot(bool on, uint32_t slot, uint32_t gen);
void     GPU_SetStateSnapshotSaved(bool on);
void     GPU_SoftwareSnapshotEnable(bool on);
bool     GPU_SoftwareSnapshotSave(uint32_t *slot, uint32_t *gen);
bool     GPU_SoftwareSnapshotValid(uint32_t slot, uint32_t gen);
bool     GPU_SoftwareSnapshotRestore(uint32_t slot, uint32_t gen);
void     GPU_SoftwareSnapshotRelease(uint32_t slot, uint32_t gen);

void GPU_set_dither_scale(uint8_t factor);

uint8_t GPU_get_upscale_factor(void);

/* Lines spanned by the programmed vertical display range (GP1(07)),
 * before any scanline cropping and before interlace doubling. */
uint32_t GPU_get_vertical_range_lines(void);
uint32_t GPU_get_crop_window(void);

bool GPU_get_display_possibly_dirty(void);

void GPU_set_display_possibly_dirty(bool dirty);

void GPU_set_display_change_count(unsigned a);

unsigned GPU_get_display_change_count(void);

bool GPU_Init(bool pal_clock_and_tv,
      int sls, int sle, uint8_t upscale_factor);

void GPU_RecalcClockRatio(void);

void GPU_Destroy(void);

bool GPU_Rescale(uint8_t scale, bool (*accept_geometry)(void));

void GPU_Power(void);

void GPU_ResetTS(void);

extern PSX_ENTRY void (*GPU_Write)(const int32_t timestamp, uint32_t A, uint32_t V);

extern PSX_ENTRY uint32_t (*GPU_Read)(const int32_t timestamp, uint32_t A);

void GPU_StartFrame(EmulateSpecStruct *espec_arg);
/* Whether the deferred 480i scanout fills rows [0, lines) at one line
 * width, *dmw: the whole picture. */
bool GPU_DeferredScanoutWhole(int32_t lines, int32_t *dmw);
/* Scans the deferred records out into target (a frontend buffer cut to
 * the picture, by its x0 and w) or, NULL, into the core's surface. */
void GPU_FlushDeferredScanout(MDFN_Surface *target);

/* Resets the per-dest_line cache that lets the SW renderer skip
 * re-zeroing margin pixels each frame when geometry is unchanged.
 * Must be called whenever the surface storage has been replaced
 * (alloc_surface, GPU_Rescale) or when external code may have
 * dirtied the margin pixels (Deinterlacer_Process in WEAVE mode). */
void GPU_InvalidateScanoutCache(void);

/* Whether every line in [0, lines) of this frame was scanned out
 * across the whole of the loan. */
bool GPU_LoanComplete(int32_t lines);

extern PSX_ENTRY int (*GPU_StateAction)(StateMem *sm, int load, int data_only);

/* Software drawing on a thread of its own (gpu_thread.c).  Once per frame,
 * before it starts: 0, draw inline; -1, on the GPU thread, with band lanes
 * for the fast cores the emulation thread leaves, drawing bands when the
 * picture is upscaled; n, on n lanes always drawing bands.  Needs a
 * software renderer or framebuffer, and nothing reading the picture line
 * by line. */
void     GPU_ThreadSelect(int lanes);
/* Who charges emulated draw time, after the renderer or PGXP changed */
void     GPU_RefreshTiming(void);
/* After the frame's emulation: a software-rendered frame waits for its
 * picture; the GPU renderers' frames hand over what is pending. */
void     GPU_ThreadFrameEnd(void);
/* Before core options or a renderer change what the drawing reads, or a
 * renderer reads VRAM outside the GP0 stream. */
void     GPU_ThreadSettle(void);

void GPU_set_visible_scanlines(int sls, int sle); // Beetle PSX addition

/* A free transfer's words to and from the GPU (dma.c): on the GPU's free
 * lane, see gpu.c */
void     GPU_WriteDMAFree(uint32_t V, uint32_t addr);
void     GPU_WriteDMAFreePacket(const uint32_t *words, uint32_t n,
      uint32_t addr);
uint32_t GPU_ReadDMAFree(void);
/* The game's lane in, for what the game's time or the game's code drives
 * (the DMA, where it comes in) */
void GPU_LaneGame(void);
/* The same, and the GPU brought to the time the DMA is about to run at,
 * where that takes the update that keeps the console's own time */
void GPU_GameTime(const int32_t sys_timestamp);
/* The console's own time kept beside the scan's (a Patch Manager patch
 * with PATCH_MANAGER_STOCK_TIME is in): see gpu.c. Called before the
 * clock ratio is made again for it */
void GPU_SetStockTime(bool on);
bool GPU_StockTime(void);

/* Whether its line is outside of the range shown across, as of its last
 * update */
bool GPU_InHBlank(void);
/* The field whose rows drawing skips in 480i without dfe, 0 in vblank: with
 * DisplayFB_YStart it is GPUSTAT bit 31, which the GPU goes by (nugget,
 * tests/gpu/dfe-480i). The console's own, which with its time kept is not
 * the scan's (a setting's scan has its fields at the setting's rate) */
unsigned GPU_DrawField(const PS_GPU *g);
/* The scan's own line and field made the console's at a console frame
 * end if it is off the present grid (a state loaded, the presents a field
 * changed): asked for, then done there (GPU_StockReanchorNow, true when
 * it was) */
void GPU_StockReanchor(void);
bool GPU_StockReanchorNow(void);
/* The fields of the setting's presents, made least (2 at 90: three
 * presents in two fields): its present grid's period; 0 for none (a
 * rate of the scan's own) */
void GPU_SetStockGrid(unsigned fields);
/* The GPU's next event of the console's own comes after t: an event of
 * the GPU's at t is the scan's own line end and nothing of the
 * console's */
bool GPU_ScanOnly(const int32_t event_time);
/* The console's own frame ended at the event just run (set by the GPU,
 * taken by the processor's loop: PSX_StockFrameEnd); the GPU's next event
 * call is the console's own; the clocks the DMA is owed (dma.c) */
extern bool GPU_StockFrameEnd;
void GPU_StockEventNow(void);
int32_t *GPU_StockDMACarry(void);
/* The free lane is in the GPU */
bool GPU_FreeLane(void);
/* A write to PATCH_MANAGER_PICTURE_PORT: the request block at address
 * (the console's RAM or patch memory); its read; the slots as at power
 * on; and their part of a state, pixels with the pictures' own where the
 * state may be loaded by another run of the core (gpu.c "Pictures a
 * patch has the core present"). Only with a disc that has patches */
void     GPU_Picture(uint32_t address);
uint32_t GPU_PictureRead(void);
/* A read of PATCH_MANAGER_PICTURE_PHASE_PORT */
uint32_t GPU_PicturePhase(void);
void     GPU_PictureReset(void);
int      GPU_PictureStateAction(StateMem *sm, int load, int data_only,
      bool pixels, bool numbers);

/* The overlay a picture is drawn in (gpu_raster.h): a plane of VRAM's
 * shape at the internal resolution, and which of its tiles of 32x8 of the
 * console's pixels the drawing has. A tile it has is the drawing's; any
 * other is VRAM's, which the drawing never writes. The tiles' rows are
 * the GPU thread's bands', so a lane only ever takes tiles of its own. */
#define GPU_OV_TILE_W   32
#define GPU_OV_TILE_H   8
#define GPU_OV_TILES_X  (1024 / GPU_OV_TILE_W)
#define GPU_OV_TILES_Y  (512 / GPU_OV_TILE_H)
typedef struct gpu_overlay
{
   uint16_t *plane;
   uint8_t   own[GPU_OV_TILES_Y][GPU_OV_TILES_X];
} gpu_overlay_t;
extern gpu_overlay_t gpu_ov;
/* A command, its words at cb, drawn into the overlay */
void gpu_ov_run_command(PS_GPU *g, uint32_t cc, bool cont,
      const uint32_t *cb);
/* A word of a CPU-to-VRAM transfer into the overlay; true when it ends */
bool gpu_ov_fbwrite_word(PS_GPU *g, uint32_t word);
/* A word of VRAM as the drawing sees it */
uint16_t gpu_ov_fetch(PS_GPU *g, uint32_t x, uint32_t y);
/* The rectangle as the drawing sees it, into dst (dpitch words apart) */
void gpu_ov_capture(PS_GPU *g, uint16_t *dst, unsigned dpitch,
      unsigned x, unsigned y, unsigned w, unsigned h);
/* Free code can run (a disc that has patches: cpu.h) or cannot: the
 * entries the processor and the DMA reach the GPU by are the ones that
 * look for it, or the console's own */
void GPU_SetFreeCapable(bool capable);
/* The game's lane in, with a disc that has patches */
void GPU_GameLane(void);

/* The texel column i of a sprite that starts at an odd one gets, through
 * the texture window (SPR_ODD_TEXEL, gpu_sprite.c). line: how many texels a
 * cache line has */
static INLINE unsigned gpu_sprite_odd_column(const PS_GPU *gpu, uint8_t u,
      int32_t i, unsigned line)
{
   const unsigned second = i & 1;
   const unsigned t      = ((uint8_t)(u + i - second) & ~(gpu->tww << 3) & 0xFF)
      | ((gpu->twx & gpu->tww) << 3);
   return (second && ((t + 1) & (line - 1))) ? t + 1 : t;
}

#ifdef __cplusplus
}
#endif

#endif
