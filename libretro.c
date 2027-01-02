#include "mednafen/mednafen.h"
#include "mednafen/mempatcher.h"
#include "mednafen/git.h"
#include "mednafen/general.h"
#include "mednafen/settings.h"
#include <compat/msvc.h>
#include "mednafen/psx/gpu.h"
#include "mednafen/psx/vcd.h"
#ifdef NEED_DEINTERLACER
#include "mednafen/video/Deinterlacer.h"
#endif
#include <libretro.h>
#include "mc_async.h"
#include <streams/file_stream.h>
#include <vfs/vfs_hybrid.h>
#include <string/stdstring.h>
#include <lrc_hash.h>
#include <formats/data_transfer.h>
#include <streams/data_transfer_file.h>
#include "rhi/rhi_intf.h"
#include "rhi/rhi_resolution.h"
#include "libretro_cbs.h"
#include "beetle_psx_globals.h"
#include <features/features_cpu.h>
#include "libretro_game_database.h"
#include "patch_manager/patch_manager.h"
#include "libretro_options.h"
#include "input.h"
#include "osd_message.h"

retro_input_state_t dbg_input_state_cb = 0;

#include "mednafen/mednafen-types.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/psx_mem.h"
#include "mednafen/error.h"

#include "pgxp/pgxp_main.h"
#include "pgxp/pgxp_mem.h"
#include "pgxp/pgxp_state.h"
#include "pgxp/pgxp_gte.h"
#include "pgxp/pgxp_cpu.h"
#include "pgxp/pgxp_gpu.h"
#include "rhi/hdr_display.h"
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
#define HAVE_HDR_TRANSFORM
#include "rhi/hdr_transform.h"
#endif

#include <encodings/rzstd.h>
#include "deps/openbios/openbios.bin.h"
#include "patch_manager/patch_manager_unpack.h"
#include "patch_manager/patch_manager_chain.h"
#include "patch_manager/patch_manager_faces.h"
#include "patch_manager/patch_manager_terrain.h"

#if defined(HAVE_ASHMEM) || defined(HAVE_SHM)
#include <errno.h>
#endif
#include <stdlib.h>
#include <string.h>
#define ISHEXDEC ((codeLine[cursor]>='0') && (codeLine[cursor]<='9')) || ((codeLine[cursor]>='a') && (codeLine[cursor]<='f')) || ((codeLine[cursor]>='A') && (codeLine[cursor]<='F'))

#ifdef HAVE_LIGHTREC
#include <lightrec-config.h>
#ifndef _GNU_SOURCE /* The Unix build defines it on the command line */
#define _GNU_SOURCE /* For MFD_HUGETLB feature test macro define */
#endif
#include "switch_code.h"
#ifndef HAVE_SWITCH_CODE
#include <sys/mman.h>
#endif

#ifdef HAVE_ASHMEM
#include <sys/ioctl.h>
#include <linux/ashmem.h>
#include <dlfcn.h>
#endif

#if defined(HAVE_SHM) || defined(HAVE_ASHMEM)
#include <sys/syscall.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif

#ifdef HAVE_WIN_SHM
#include <windows.h>
#endif
#endif /* HAVE_LIGHTREC */

#if __APPLE__
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <mach/shared_region.h>
#include <sys/attr.h>
#define __MACOS__ 1
#define MACOS_VM_BASE (SHARED_REGION_BASE+SHARED_REGION_SIZE+ATTR_VOL_RESERVED_SIZE)
#endif
#endif

//Fast Save States exclude string labels from variables in the savestate, and are at least 20% faster.
extern bool FastSaveStates;


/* Core-wide global state, formerly defined in beetle_psx_globals.c. Declared in
 * beetle_psx_globals.h and consumed across the core and the mednafen PSX module;
 * a single definition lives here. */
bool content_is_pal = false;
uint8_t widescreen_hack;
uint8_t widescreen_hack_aspect_ratio_setting;
uint8_t psx_gpu_software_scale = 1;
unsigned psx_gpu_vulkan_scale = 1;
static bool software_render_requested;
bool psx_gpu_rasterize_both_fields = false;
/* Software drawing on the GPU thread, when the CPU has the cores for it:
 * GPU_ThreadSelect's lanes */
static int psx_gpu_thread = -1;
bool psx_gpu_bob_scanout = false;
int line_render_mode;
int filter_mode;
int crop_overscan = 0;
static int configured_crop_overscan;

enum core_timing_fps_modes core_timing_fps_mode = AUTO_TOGGLE_TIMING;
bool currently_interlaced = true;
bool interlace_setting_dirty = false;
uint8_t startup_frame_count = 0;

int aspect_ratio_setting = 0;
bool aspect_ratio_dirty = false;
bool crop_window_dirty = false;
bool gpu_fbwrite_fifo_delay = false;

/* libretro callback pointers, formerly defined in libretro_cbs.c. Declared in
 * libretro_cbs.h; assigned by retro_set_environment / retro_set_video_refresh
 * below. */
retro_video_refresh_t video_cb = NULL;
retro_environment_t environ_cb = NULL;

static bool libretro_supports_option_categories = false;
static bool libretro_supports_bitmasks = false;
static unsigned libretro_msg_interface_version = 0;

struct retro_perf_callback perf_cb;
retro_get_cpu_features_t perf_get_cpu_features_cb = NULL;
retro_log_printf_t log_cb;
static retro_audio_sample_t audio_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static unsigned frame_count = 0;
static unsigned internal_frame_count = 0;
static bool display_internal_framerate = false;
static bool display_notifications = true;
bool psx_frame_duping = false;
bool psx_frame_hidden = false;
static unsigned image_offset = 0;
static unsigned image_crop = 0;
static bool enable_memcard1 = false;
static int frame_width = 0;
static int frame_height = 0;
static char bios_path[4096];
static bool firmware_found = false;

// Switchable memory cards
static int memcard_left_index = 0;
static int memcard_left_index_old;
static int memcard_right_index = 1;
static int memcard_right_index_old;

unsigned cd_2x_speedup = 1;
/* A value of 0 means that the active database entry does not limit the
 * user-selected CD loading speed. */
static unsigned cd_speedup_compat_max = 0;
static bool compatibility_settings_enabled = true;
static bool compatibility_runtime_ready;
static char compatibility_disc_serial[BEETLE_DISC_SERIAL_SIZE];
static const struct beetle_game_database_entry *compatibility_game;
static void check_variables(bool startup);
static void update_resolution_visibility(bool content_loaded);
static void patch_manager_set_options(void);
static void patch_manager_free_options(void);
/* The patches turned on changed how fast the console's display runs */
static bool patch_manager_timing_dirty;
static uint32_t patch_manager_last_widescreen;
static unsigned disk_get_num_images(void);
bool cd_async = false;
bool cd_warned_slow = false;
int64_t cd_slow_timeout = 8000; // microseconds

// If true, PAL games will run at 60fps
bool fast_pal = false;
unsigned image_height = 0;

/* Engine-independent: referenced unconditionally by the SPU. */
bool         psx_spu_silent_voice_opt = true;

#ifdef HAVE_LIGHTREC
enum DYNAREC psx_dynarec;
bool         psx_dynarec_invalidate;
uint8_t      psx_dynarec_op_cycles;
bool         psx_dynarec_spgp_opt;
bool         hugetlb;
uint8_t      psx_mmap = 0;
uint8_t     *psx_mem = NULL;
uint8_t     *psx_bios = NULL;
uint8_t     *psx_scratch = NULL;
uint8_t     *lightrec_codebuffer = NULL;
#if defined(HAVE_ASHMEM)
int memfd;
#endif
#endif

int32_t EventCycles = 128;
uint8_t spu_samples = 1;

/* CPU overclock factor (or 0 if disabled) */
int32_t psx_overclock_factor = 0;
/* What the devices' last spans left over: see overclock_cpu_span_to_device */
MDFN_ALIGN(MDFN_CACHE_LINE) int32_t psx_overclock_rem[OVERCLOCK_REM_ROOM];
/* GPU rasterizer overclock shift */
unsigned psx_gpu_overclock_shift = 0;

/* Sets how often (in number of output frames/retro_run invocations)
 * the internal framerace counter should be updated if
 * display_internal_framerate is true. */
#define INTERNAL_FPS_SAMPLE_PERIOD 64

static int psx_skipbios;
static int override_bios;

bool psx_gte_overclock;
enum dither_mode psx_gpu_dither_mode;

/* Output color format state (see beetle_psx_globals.h). Defaults keep
 * the historical 24-bit path; psx_hdr_active stays false until the
 * Vulkan renderer is confirmed and the frontend reports it can present
 * 10-bit end to end. */
int   psx_color_format         = PSX_COLOR_FORMAT_24BIT;
bool  psx_hdr_active           = false;
int   psx_hdr_scrgb            = 0;
/* Peak the display can reach. The gap above paper white is the whole headroom
 * for highlights, so guessing it wrong either wastes range or clips. 1000 is
 * the fallback for a frontend that does not answer: it is the HDR10 reference
 * peak and roughly what mid-range panels manage. */
float psx_hdr_max_nits         = 1000.0f;
float psx_hdr_paper_white_nits = 200.0f;
int   psx_hdr_expand_gamut     = 0;   /* VID_GAMUT_ACCURATE equivalent */
int   psx_hdr_output_mode      = 1;   /* assume HDR10 when unqueryable */
/* Display state for the encode, both zero until the frontend reports it:
 * PQ(panel black) for the BT.2390 toe, and linear Rec.2020 -> panel RGB
 * (column-major) for gamut compression, zero meaning the panel is unknown. */
float psx_hdr_black_pq         = 0.0f;
float psx_hdr_to_panel[9]      = { 0.0f };
/* Which metadata query the frontend answers, settled on first use: 0 when
 * it answers neither, so the per-frame refresh costs nothing there. The
 * primaries and black the derived values above were built from are kept so
 * they are only rebuilt when the frontend reports a change. */
static unsigned hdr_meta_cmd;
/* The panel's primaries (CIE xy x 10000, zero = unknown) and peak, for the
 * Display Transform's ACES 2.0 Auto gamut and Display peak. */
uint16_t psx_hdr_panel_xy[8];
static float hdr_panel_peak_nits;
/* HDR Display Peak Luminance: 0 the frontend's, -1 the panel's, else nits. */
static float hdr_peak_option;
static float    hdr_black_nits;
/* HDR highlight roll-off curve applied to the over-paper-white region only:
 * 0 = Reinhard soft-knee (default, matches the validated behaviour),
 * 1 = ACES filmic shoulder. No core option yet - flip here to evaluate. */
int   psx_hdr_shoulder         = 0;
/* HDR additive/subtractive blend source: 0 clamps the ~2x modulated source to
 * reference white before blending (over-white only from stacking, default);
 * 1 leaves it hot for punchier single-layer glow. Read from a core option. */
int   psx_hdr_overbright_hot   = 0;
int   psx_pgxp_color           = 0;
int   psx_pgxp_fog             = 0;
int   psx_hdr_multipass        = 0;
enum psx_internal_color_mode_e psx_internal_color_mode =
      PSX_INTERNAL_COLOR_16BPP;

static void reset_hdr_output_state(void)
{
   unsigned i;
   psx_hdr_active   = false;
   psx_hdr_scrgb    = 0;
   psx_pgxp_color   = 0;
   psx_pgxp_fog     = 0;
   psx_hdr_black_pq = 0.0f;
   hdr_black_nits   = 0.0f;
   hdr_meta_cmd     = RETRO_ENVIRONMENT_GET_DISPLAY_METADATA;
   for (i = 0; i < 9; i++)
      psx_hdr_to_panel[i] = 0.0f;
   for (i = 0; i < 8; i++)
      psx_hdr_panel_xy[i]     = 0;
   hdr_panel_peak_nits = 0.0f;
}

/* Reference SDR transfer the 24-bit path is assumed to have been viewed
 * through, used to linearise before the HDR encode: 0 = BT.1886 pure 2.4
 * (default, matches RetroArch's own SDR->HDR composition), 1 = pure 2.2,
 * 2 = sRGB piecewise. Read from a core option. */
int   psx_hdr_sdr_eotf         = 0;
/* Analog video path. 0 = RGB (the PSX multi-out's top tier, a straight
 * bypass and the default), 1 = S-Video, 2 = composite. Only the Vulkan
 * renderer implements it, and only at 1x internal resolution - the whole
 * premise is native-resolution output, and upscaled input has no meaningful
 * mapping onto a fixed-rate analog signal. */
int   psx_video_cable          = 0;
/* Chromaticities the content was authored against. Orthogonal to the cable -
 * primaries are a property of the authoring monitor, not the wire - so this
 * applies to RGB output too. HDR path only: every option maps some primary
 * outside Rec.709, which an SDR output would simply clip. */
int   psx_src_primaries        = 0;
/* Carrier misalignment at the decoder, in cycles (1.0 = 360 degrees). Applied
 * to the demodulator only - the encoder keeps true phase - which is how a
 * mistuned or drifting decoder behaves. Zero on a direct cable; realistic on
 * RF, where the modulator and channel are the source. This is what makes PAL's
 * line-alternating V worth having: the same error that shifts hue outright on
 * NTSC becomes complementary line to line on PAL and cancels in the delay
 * line. */
float psx_phase_error          = 0.0f;
/* NTSC setup pedestal. Black sits 7.5 IRE above blanking on NTSC-M and at 0 on
 * NTSC-J and PAL; a matched encoder and receiver cancel, so this only does
 * anything when the two disagree - which is exactly what happened when a disc
 * crossed between those markets. 0 = matched, 1 = NTSC-M signal read without
 * setup (blacks lifted), 2 = NTSC-J signal read as though it had setup (blacks
 * crushed). NTSC only, and only with a cable that carries a composite
 * luminance signal - RGB has no pedestal concept at all. */
int   psx_black_setup          = 0;

#define NEGCON_RANGE 0x7FFF

/* Memory card paths: a save directory plus a file name. At libretro-common's
 * desktop PATH_MAX_LENGTH there is room for any directory a frontend hands
 * over from a DIR_MAX_LENGTH buffer. Every card path is built at this size,
 * so the file a card loads from is the file it saves to. The extension
 * buffer holds "%d.mcr", at most 15 characters. */
#define MEMCARD_PATH_MAX 2048
#define MEMCARD_EXT_MAX  16

char retro_save_directory[4096];
char retro_base_directory[4096];
char retro_cd_base_directory[4096];
static char retro_cd_path[4096];
char retro_cd_base_name[4096];
#ifdef _WIN32
static const char retro_slash = '\\';
#else
static const char retro_slash = '/';
#endif

/* PGXP options */
unsigned int psx_pgxp_mode;
int psx_pgxp_2d_tol;
unsigned int psx_pgxp_vertex_caching;
unsigned int psx_pgxp_texture_correction;
unsigned int psx_pgxp_nclip;
bool psx_pgxp_depth_buffer;
/* PGXP_DEPTH_BUFFER as applied: the renderers test this, not the option. */
bool psx_pgxp_depth_test;
static uint32_t psx_pgxp_depth_normalization;
bool psx_pgxp_gl_line_expansion;

static bool state_lifetime;

static void apply_pgxp_settings(void)
{
   unsigned geometry = patch_manager_geometry();

   /* Packed corners need CPU tracking and both sources of depth scale.
    * Only the drawing instructions marked by the patch use precise
    * winding. Leave the game's other NCLIP decisions alone. */
   if (geometry == PATCH_MANAGER_GEOMETRY_TRACKED)
      PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_CPU | PGXP_MODE_GTE
            | PGXP_TEXTURE_CORRECTION | PGXP_PRECISE_PROJECTION
            | PGXP_DEPTH_NORMALIZATION);
   /* Geometry Correction (Internal): PGXP's own options set aside. Its
    * NCLIP goes with it: the GTE's own precise screen positions decide
    * which way a small polygon faces, as PGXP's does */
   else if (geometry == PATCH_MANAGER_GEOMETRY_INTERNAL)
      PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION
            | PGXP_NCLIP_IMPL);
   else
      PGXP_SetModes(psx_pgxp_mode ? psx_pgxp_mode | psx_pgxp_vertex_caching |
            psx_pgxp_texture_correction | psx_pgxp_nclip |
            psx_pgxp_depth_normalization |
            (psx_pgxp_depth_buffer && psx_pgxp_texture_correction &&
             (rhi_intf_is_type() != RHI_SOFTWARE || rhi_intf_on_d3d9()) ?
             PGXP_DEPTH_BUFFER : 0) : PGXP_MODE_NONE);
   psx_pgxp_depth_test = (PGXP_GetModes() & PGXP_DEPTH_BUFFER) != 0;
   PGXP_StateEnable(state_lifetime && PGXP_GetModes());
}

static void apply_game_compatibility_settings(void)
{
   unsigned previous_mode;
   unsigned previous_vertex;
   unsigned previous_texture;
   unsigned previous_nclip;
   unsigned previous_cd_speedup_max;
   uint32_t supported_controllers = BEETLE_DB_CTRL_NONE;
   bool previous_fbwrite_delay;
   uint32_t previous_depth_normalization;
   bool controller_changed;
   uint32_t settings = 0;

   previous_mode = psx_pgxp_mode;
   previous_vertex = psx_pgxp_vertex_caching;
   previous_texture = psx_pgxp_texture_correction;
   previous_nclip = psx_pgxp_nclip;
   previous_cd_speedup_max = cd_speedup_compat_max;
   previous_fbwrite_delay = gpu_fbwrite_fifo_delay;
   previous_depth_normalization = psx_pgxp_depth_normalization;

   cd_speedup_compat_max = 0;
   gpu_fbwrite_fifo_delay = false;
   psx_pgxp_depth_normalization = 0;

   if (compatibility_settings_enabled && compatibility_game)
   {
      settings = compatibility_game->settings;
      cd_speedup_compat_max =
         PSX_COMPAT_GET_MAX_CD_SPEED(settings);
      gpu_fbwrite_fifo_delay =
         !!(settings & PSX_COMPAT_FBWRITE_FIFO_DELAY);

      if (cd_speedup_compat_max && cd_2x_speedup > cd_speedup_compat_max)
         cd_2x_speedup = cd_speedup_compat_max;

      if (psx_pgxp_mode != PGXP_MODE_NONE)
      {
         if (settings & PSX_COMPAT_PGXP_MEM_CPU)
            psx_pgxp_mode = PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_MODE_CPU;
         if (settings & PSX_COMPAT_PGXP_CACHE_OFF)
            psx_pgxp_vertex_caching = PGXP_MODE_NONE;
         else if (settings & PSX_COMPAT_PGXP_CACHE_ON)
            psx_pgxp_vertex_caching = PGXP_VERTEX_CACHE;
         if (settings & PSX_COMPAT_PGXP_PCT_OFF)
            psx_pgxp_texture_correction = PGXP_MODE_NONE;
         else if (settings & PSX_COMPAT_PGXP_PCT_ON)
            psx_pgxp_texture_correction = PGXP_TEXTURE_CORRECTION;
         if (settings & PSX_COMPAT_PGXP_CULLING_OFF)
            psx_pgxp_nclip = PGXP_MODE_NONE;
         else if (settings & PSX_COMPAT_PGXP_CULLING_ON)
            psx_pgxp_nclip = PGXP_NCLIP_IMPL;
         if (psx_pgxp_texture_correction)
         {
            if (settings & PSX_COMPAT_PGXP_NORMALIZE_DEPTH)
               psx_pgxp_depth_normalization = PGXP_NORMALIZE_DEPTH;
            else if (settings & PSX_COMPAT_PGXP_NORMALIZE_STORED_DEPTH)
               psx_pgxp_depth_normalization = PGXP_NORMALIZE_STORED_DEPTH;
         }
      }

      supported_controllers =
         BEETLE_DB_GET_PORT1_SUPPORT(settings);
   }

   controller_changed = input_set_controller_port_compatibility(
         0, supported_controllers);

   if (!compatibility_settings_enabled || !compatibility_game)
      return;

   if (previous_mode != psx_pgxp_mode ||
       previous_vertex != psx_pgxp_vertex_caching ||
       previous_texture != psx_pgxp_texture_correction ||
       previous_nclip != psx_pgxp_nclip ||
       previous_cd_speedup_max != cd_speedup_compat_max ||
       previous_fbwrite_delay != gpu_fbwrite_fifo_delay ||
       previous_depth_normalization != psx_pgxp_depth_normalization ||
       controller_changed)
      log_cb(RETRO_LOG_INFO,
            "Compatibility settings applied: %s (%s)\n",
            beetle_game_database_title(compatibility_game),
            compatibility_disc_serial);
}

static void apply_setting_dependencies(void)
{
   /* This compatibility opt-out applies only to PGXP line expansion.
    * With PGXP off, the renderer selects exact native pixels or expanded
    * quads for enhanced rendering independently of vertex caching. */
   psx_pgxp_gl_line_expansion = compatibility_settings_enabled &&
         psx_pgxp_mode != PGXP_MODE_NONE;
}

static void apply_compatibility_settings(void)
{
   apply_game_compatibility_settings();
   apply_setting_dependencies();
}


/* end of Mednafen psx.cpp */

#ifdef NEED_DEINTERLACER
static bool PrevInterlaced;
static Deinterlacer deint;
#endif

static MDFN_Surface *surf = NULL;

/* A patch's framing replaces the scanline options while it is on.
 * Keep the configured lines intact for a switch back to ordinary play. */
static void apply_visible_scanlines(void)
{
   const patch_manager_crop_t *crop = patch_manager_widescreen_crop();
   crop_overscan = crop ? crop->overscan : configured_crop_overscan;
   if (crop)
      GPU_set_visible_scanlines(crop->first, crop->last);
   else
      GPU_set_visible_scanlines(
            MDFN_GetSettingI(content_is_pal ? "psx.slstartp" : "psx.slstart"),
            MDFN_GetSettingI(content_is_pal ? "psx.slendp" : "psx.slend"));
}

/* Left edge of the picture in a line of *width dots, and *width cut
 * down to the picture, when overscan is cropped.  The line starts at GPU
 * clock 488 and spans 2800 clocks; what is kept is the window the GPU
 * latched for the frame (rhi_common_crop_window). */
static unsigned crop_line(unsigned *width)
{
   uint32_t win;
   unsigned clock_div, start, w;

   if (!crop_overscan)
      return 0;

   switch (*width)
   {
      case 280: clock_div = 10; break;
      case 350: clock_div = 8;  break;
      case 400: clock_div = 7;  break;
      case 560: clock_div = 5;  break;
      case 700: clock_div = 4;  break;
      default:
         /* This shouldn't happen. */
         return 0;
   }

   win   = GPU_get_crop_window();
   /* Same truncation as the scanout's own dx_start */
   start = (unsigned)RHI_CROP_WIN_START(win) / clock_div - 488 / clock_div;
   /* Rounded to the dot: the standard 2560 clocks keep 366 in 368 mode */
   w     = ((unsigned)RHI_CROP_WIN_WIDTH(win) + clock_div / 2) / clock_div;
   if (w > *width - start)
      w = *width - start;

   if (patch_manager_widescreen_crop())
   {
      *width = w;
      return start;
   }
   *width = w - image_crop;
   return start - image_offset + (image_crop / 2);
}

/* RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER for the software
 * renderer: a buffer of the frontend's own, exactly the size of the
 * picture video_cb is given, that the GPU scans this frame out into
 * instead of surf; video_cb then gets back the same pointer, width,
 * height and pitch, and nothing is copied on the way to the screen.
 *
 * It is sized from the previous frame, as a window onto the columns
 * of the scanout the overscan crop keeps.  The GPU only moves into it
 * once the frame has started and is seen to fit; a frame that turns
 * out not to (a mode change) is either scanned out into surf as
 * before, or, if it had already started in the loan, shown as a dupe.
 *
 * Not taken for interlaced pictures, whose deinterlacing reads the
 * previous field back out of surf, with a light gun connected, which
 * samples the picture by whole surface rows, or for Video CD output. */
static MDFN_Surface lent_surf;
static size_t       lent_pitch;

/* The previous frame's line width and field height, when it was a
 * progressive software frame. */
static bool         lend_known;
static int32_t      lend_dmw;
static int32_t      lend_h;

static void acquire_lent_surface(EmulateSpecStruct *spec)
{
   struct retro_framebuffer fb;
   const unsigned scale = GPU_get_upscale_factor();
   unsigned width    = (unsigned)lend_dmw;
   unsigned x0;

   if (!surf || !environ_cb || !lend_known)
      return;
   if (currently_interlaced || PrevInterlaced)
      return;
   if (FrontIO_ReadsScanout(PSX_FIO))
      return;
   if (VCD_GetMode() != VCD_MODE_OFF && VCD_GetAVSwitch())
      return;

   /* Columns past the line's own dots are not scanned out. */
   x0 = crop_line(&width);
   if (!width || x0 > (unsigned)lend_dmw || width > (unsigned)lend_dmw - x0)
      return;

   memset(&fb, 0, sizeof(fb));
   fb.width        = width * scale;
   fb.height       = (unsigned)lend_h * scale;
   fb.access_flags = RETRO_MEMORY_ACCESS_WRITE;

   if (   !environ_cb(RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER, &fb)
       || !fb.data
       || fb.format != RETRO_PIXEL_FORMAT_XRGB8888
       || fb.pitch  <  (size_t)fb.width * sizeof(uint32_t)
       || fb.pitch  %  sizeof(uint32_t))
      return;

   lent_surf.pixels     = (uint32_t*)fb.data;
   lent_surf.w          = (int32_t)(width * scale);
   lent_surf.h          = lend_h * scale;
   lent_surf.pitchinpix = (int32_t)(fb.pitch / sizeof(uint32_t));
   lent_surf.x0         = (int32_t)(x0 * scale);
   lent_pitch           = fb.pitch;

   spec->loan     = &lent_surf;
   spec->loan_h   = lend_h;
   spec->loan_dmw = lend_dmw;
   spec->loan_win = GPU_get_crop_window();
}

/* The new Video CD picture, converted straight into a framebuffer of the
 * frontend's; NULL when the frontend has none to lend. */
static const void *lend_vcd_picture(unsigned w, unsigned h, size_t *pitch)
{
   struct retro_framebuffer fb;

   if (!environ_cb)
      return NULL;

   memset(&fb, 0, sizeof(fb));
   fb.width        = w;
   fb.height       = h;
   fb.access_flags = RETRO_MEMORY_ACCESS_WRITE;

   if (   !environ_cb(RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER, &fb)
       || !fb.data
       || fb.format != RETRO_PIXEL_FORMAT_XRGB8888
       || fb.pitch  <  (size_t)w * sizeof(uint32_t)
       || fb.pitch  %  sizeof(uint32_t))
      return NULL;

   VCD_ConvertVideo(fb.data, fb.pitch);
   *pitch = fb.pitch;
   return fb.data;
}

/* The 480i picture the deferred scanout (the "Off" deinterlacer) holds,
 * scanned out straight into a frontend buffer cut to x0, w, h (upscaled)
 * when it is the whole picture and the frontend lends one: its pixels,
 * and *pitch. Otherwise it goes to the core's surface, and NULL. */
static MDFN_Surface field_surf;

static const uint32_t *flush_deferred_scanout(unsigned x0, unsigned w,
      unsigned h, unsigned *pitch)
{
   struct retro_framebuffer fb;
   const unsigned scale = GPU_get_upscale_factor();
   int32_t        dmw;

   if (   !environ_cb
       || FrontIO_ReadsScanout(PSX_FIO)
       || (VCD_GetMode() != VCD_MODE_OFF && VCD_GetAVSwitch())
       || !GPU_DeferredScanoutWhole((int32_t)(h / scale), &dmw)
       || x0 + w > ((unsigned)dmw * scale))
   {
      GPU_FlushDeferredScanout(NULL);
      return NULL;
   }

   memset(&fb, 0, sizeof(fb));
   fb.width        = w;
   fb.height       = h;
   fb.access_flags = RETRO_MEMORY_ACCESS_WRITE;

   if (   !environ_cb(RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER, &fb)
       || !fb.data
       || fb.format != RETRO_PIXEL_FORMAT_XRGB8888
       || fb.pitch  <  (size_t)w * sizeof(uint32_t)
       || fb.pitch  %  sizeof(uint32_t))
   {
      GPU_FlushDeferredScanout(NULL);
      return NULL;
   }

   field_surf.pixels     = (uint32_t *)fb.data;
   field_surf.w          = (int32_t)w;
   field_surf.h          = (int32_t)h;
   field_surf.pitchinpix = (int32_t)(fb.pitch / sizeof(uint32_t));
   field_surf.x0         = (int32_t)x0;
   GPU_FlushDeferredScanout(&field_surf);

   *pitch = (unsigned)fb.pitch;
   return field_surf.pixels;
}

enum
{
   REGION_JP = 0,
   REGION_NA = 1,
   REGION_EU = 2,
};

#include <lists/dir_list.h>

static bool search_firmware(char *obtained_sha1, const char *bios_sha1)
{
   struct dir_listing *dir_list;
   int i, r;
   RFILE *BIOSFile;

   if (!bios_sha1)
      return false;

   log_cb(RETRO_LOG_INFO, "Searching for firmware checksum: %s\n", bios_sha1);

   /* Consider setting recursive flag */
   dir_list = dir_paths_new(retro_base_directory, NULL, false, false, false, false);

   if (dir_list == NULL)
      return false;

   for (i = 0; i < (int)dir_list->size; i++)
   {
      r = snprintf(bios_path, sizeof(bios_path), "%s", dir_list->entries[i].name);
      if (r >= 4096)
      {
         bios_path[4095] = '\0';
         log_cb(RETRO_LOG_ERROR, "Firmware path longer than 4095: %s\n", bios_path);
         break;
      }

      BIOSFile = filestream_open(bios_path,
                 RETRO_VFS_FILE_ACCESS_READ,
                 RETRO_VFS_FILE_ACCESS_HINT_NONE);

      if (BIOSFile)
      {
         int64_t bios_size = filestream_get_size(BIOSFile);

         filestream_close(BIOSFile);

         /* SHA1 is expensive, verify correct file size first.  Both the
          * stock 512K geometry and the 1M SCPH-5903 part are candidates. */
         if(bios_size == 512 * 1024 || bios_size == 1024 * 1024)
         {
            sha1_calculate(bios_path, obtained_sha1);

            if (strcmp(obtained_sha1, bios_sha1) == 0)
            {
               dir_listing_free(dir_list);
               return true;
            }
         }
      }
   }

   dir_listing_free(dir_list);
   return false;
}

static bool firmware_is_present(unsigned region)
{
   /* C90 requires array sizes to be integer constant expressions; a
    * `static const size_t list_size = 16` is not one, so spell it
    * with an enum. */
   enum { list_size = 16 };
   const char *bios_name_list[list_size] = {0};
   const char *bios_sha1 = NULL;
   char        obtained_sha1[41];
   size_t      i;
   int         r;

   log_cb(RETRO_LOG_INFO, "Checking if required firmware is present...\n");

   /* SHA1 and alternate BIOS names sourced from
   https://github.com/mamedev/mame/blob/master/src/mame/drivers/psx.cpp */


   if (override_bios)
   {
      if (override_bios == 1)
      {
        bios_name_list[0] = "psxonpsp660.bin";
        bios_name_list[1] = "PSXONPSP660.bin";
        bios_name_list[2] = "PSXONPSP660.BIN";
        bios_name_list[3] = NULL;
        bios_sha1 = "96880D1CA92A016FF054BE5159BB06FE03CB4E14";
      }
      else if (override_bios == 2)
      {
        bios_name_list[0] = "ps1_rom.bin";
        bios_name_list[1] = "PS1_ROM.bin";
        bios_name_list[2] = "PS1_ROM.BIN";
        bios_name_list[3] = NULL;
        bios_sha1 = "C40146361EB8CF670B19FDC9759190257803CAB7";
      }
      else if (override_bios == 3)
      {
        bios_name_list[0] = "openbios.bin";
        bios_name_list[1] = "OPENBIOS.bin";
        bios_name_list[2] = "OPENBIOS.BIN";
        bios_name_list[3] = NULL;
        bios_sha1 = NULL;
      }

      for (i = 0; i < list_size; ++i)
      {
         if (!bios_name_list[i])
            break;

         r = snprintf(bios_path, sizeof(bios_path), "%s%c%s", retro_base_directory, retro_slash, bios_name_list[i]);
         if (r >= 4096)
         {
            bios_path[4095] = '\0';
            log_cb(RETRO_LOG_ERROR, "Firmware path longer than 4095: %s\n", bios_path);
            break;
         }

         if (filestream_exists(bios_path))
         {
            firmware_found = true;
            break;
         }
      }

      /* Attempt firmware search on failure to find bios_path */
      if (!firmware_found)
         firmware_found = search_firmware(obtained_sha1, bios_sha1);

      if (firmware_found)
      {
         sha1_calculate(bios_path, obtained_sha1);
         if (bios_sha1 && strcmp(obtained_sha1, bios_sha1))
         {
            log_cb(RETRO_LOG_WARN, "Override firmware found but has invalid SHA1: %s\n", bios_path);
            log_cb(RETRO_LOG_WARN, "Expected SHA1: %s\n", bios_sha1);
            log_cb(RETRO_LOG_WARN, "Obtained SHA1: %s\n", obtained_sha1);
            log_cb(RETRO_LOG_WARN, "Unsupported firmware may cause emulation glitches.\n");
            return true;
         }

         log_cb(RETRO_LOG_INFO, "Override firmware found: %s\n", bios_path);
         log_cb(RETRO_LOG_INFO, "Override firmware SHA1: %s\n", obtained_sha1);

         return true;
      }
      log_cb(RETRO_LOG_WARN, "Override firmware is missing: %s\n", bios_name_list[0]);
      log_cb(RETRO_LOG_WARN, "Fallback to region specific firmware.\n");
   }


   if (region == REGION_JP)
   {
      bios_name_list[0] = "scph5500.bin";
      bios_name_list[1] = "SCPH5500.bin";
      bios_name_list[2] = "SCPH5500.BIN";
      bios_name_list[3] = "SCPH-5500.bin";
      bios_name_list[4] = "SCPH-5500.BIN";
      bios_name_list[5] = NULL;
      bios_sha1 = "B05DEF971D8EC59F346F2D9AC21FB742E3EB6917";

      /* The SCPH-5903 carries a Japanese kernel ("System ROM Version 2.2
       * 12/04/95 J") and expects SCEI discs, so it lives in the JP bucket.
       * It is not offered as the default: it is a 1 MB part and only the
       * Video CD use case wants it.  Selected explicitly via the BIOS path
       * override, or auto-detected by size + SHA1 during the firmware scan.
       *   size 1048576
       *   md5  81328b966e6dcf7ea1e32e55e1c104bb
       *   sha1 15c94da3cc5a38a582429575af4198c487fe893c   */
   }
   else if (region == REGION_NA)
   {
      bios_name_list[ 0] = "scph5501.bin";
      bios_name_list[ 1] = "SCPH5501.bin";
      bios_name_list[ 2] = "SCPH5501.BIN";
      bios_name_list[ 3] = "SCPH-5501.bin";
      bios_name_list[ 4] = "SCPH-5501.BIN";
      bios_name_list[ 5] = "scph5503.bin";
      bios_name_list[ 6] = "SCPH5503.bin";
      bios_name_list[ 7] = "SCPH5503.BIN";
      bios_name_list[ 8] = "SCPH-5503.bin";
      bios_name_list[ 9] = "SCPH-5503.BIN";
      bios_name_list[10] = "scph7003.bin";
      bios_name_list[11] = "SCPH7003.bin";
      bios_name_list[12] = "SCPH7003.BIN";
      bios_name_list[13] = "SCPH-7003.bin";
      bios_name_list[14] = "SCPH-7003.BIN";
      bios_name_list[15] = NULL;
      bios_sha1 = "0555C6FAE8906F3F09BAF5988F00E55F88E9F30B";
   }
   else if (region == REGION_EU)
   {
      bios_name_list[ 0] = "scph5502.bin";
      bios_name_list[ 1] = "SCPH5502.bin";
      bios_name_list[ 2] = "SCPH5502.BIN";
      bios_name_list[ 3] = "SCPH-5502.bin";
      bios_name_list[ 4] = "SCPH-5502.BIN";
      bios_name_list[ 5] = "scph5552.bin";
      bios_name_list[ 6] = "SCPH5552.bin";
      bios_name_list[ 7] = "SCPH5552.BIN";
      bios_name_list[ 8] = "SCPH-5552.bin";
      bios_name_list[ 9] = "SCPH-5552.BIN";
      bios_name_list[10] = NULL;
      bios_sha1 = "F6BC2D1F5EB6593DE7D089C425AC681D6FFFD3F0";
   }

   for (i = 0; i < list_size; ++i)
   {
      if (!bios_name_list[i])
         break;

      r = snprintf(bios_path, sizeof(bios_path), "%s%c%s", retro_base_directory, retro_slash, bios_name_list[i]);
      if (r >= 4096)
      {
         bios_path[4095] = '\0';
         log_cb(RETRO_LOG_ERROR, "Firmware path longer than 4095: %s\n", bios_path);
         break;
      }

      if (filestream_exists(bios_path))
      {
         firmware_found = true;
         break;
      }
   }

   /* Attempt firmware search on failure to find bios_path */
   if (!firmware_found)
      firmware_found = search_firmware(obtained_sha1, bios_sha1);

   if (!firmware_found)
   {
      log_cb(RETRO_LOG_INFO, "Firmware is missing: %s\n", bios_name_list[0]);
      return false;
   }

   sha1_calculate(bios_path, obtained_sha1);
   if (strcmp(obtained_sha1, bios_sha1))
   {
      log_cb(RETRO_LOG_WARN, "Firmware found but has invalid SHA1: %s\n", bios_path);
      log_cb(RETRO_LOG_WARN, "Expected SHA1: %s\n", bios_sha1);
      log_cb(RETRO_LOG_WARN, "Obtained SHA1: %s\n", obtained_sha1);
      log_cb(RETRO_LOG_WARN, "Unsupported firmware may cause emulation glitches.\n");
      return true;
   }

   log_cb(RETRO_LOG_INFO, "Firmware found: %s\n", bios_path);
   log_cb(RETRO_LOG_INFO, "Firmware SHA1: %s\n", obtained_sha1);

   return true;
}

static void extract_basename(char *buf, const char *path, size_t size)
{
   const char *base = strrchr(path, '/');
   char       *ext;
   if (!base)
      base = strrchr(path, '\\');
   if (!base)
      base = path;

   if (*base == '\\' || *base == '/')
      base++;

   strncpy(buf, base, size - strlen(buf) - 1);
   buf[size - 1] = '\0';

   ext = strrchr(buf, '.');
   if (ext)
      *ext = '\0';
}

static void extract_directory(char *buf, const char *path, size_t size)
{
   char *base;
   strncpy(buf, path, size - 1);
   buf[size - 1] = '\0';

   base = strrchr(buf, '/');
   if (!base)
      base = strrchr(buf, '\\');

   if (base)
      *base = '\0';
   else
      buf[0] = '\0';
}

/* start of Mednafen psx.cpp */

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

#include "mednafen/psx/psx.h"
#include "mednafen/psx/mdec.h"
#include "mednafen/psx/frontio.h"
#include "mednafen/psx/timer.h"
#include "mednafen/psx/sio.h"
#include "mednafen/psx/cdc.h"
#include "mednafen/psx/spu.h"
#include "mednafen/mempatcher.h"

#include <stdarg.h>
#include <ctype.h>

/* Based off(but not the same as) public-domain "JKISS" PRNG. */
struct MDFN_PseudoRNG
{
   uint32_t x,y,z,c;
   uint64_t lcgo;
};

static struct MDFN_PseudoRNG PSX_PRNG;

bool setting_apply_analog_toggle  = false;
bool setting_apply_analog_default = false;
bool use_mednafen_memcard0_method = false;

uint32_t PSX_GetRandU32(uint32_t mina, uint32_t maxa)
{
   uint32_t tmp;
   const uint32_t range_m1 = maxa - mina;
   uint32_t range_mask = range_m1;

   range_mask |= range_mask >> 1;
   range_mask |= range_mask >> 2;
   range_mask |= range_mask >> 4;
   range_mask |= range_mask >> 8;
   range_mask |= range_mask >> 16;

   do
   {
      uint64_t t = 4294584393ULL * PSX_PRNG.z + PSX_PRNG.c;

      PSX_PRNG.x = 314527869 * PSX_PRNG.x + 1234567;
      PSX_PRNG.y ^= PSX_PRNG.y << 5;
      PSX_PRNG.y ^= PSX_PRNG.y >> 7;
      PSX_PRNG.y ^= PSX_PRNG.y << 22;
      PSX_PRNG.c = t >> 32;
      PSX_PRNG.z = t;
      PSX_PRNG.lcgo = (19073486328125ULL * PSX_PRNG.lcgo) + 1;
      tmp = ((PSX_PRNG.x + PSX_PRNG.y + PSX_PRNG.z) ^ (PSX_PRNG.lcgo >> 16)) & range_mask;
   } while(tmp > range_m1);

   return(mina + tmp);
}

/* CDIF storage.
 *
 * The FIXME on the original CDInterfaces ("Cleanup on error out") is
 * addressed by routing every error path through cdif_array_clear,
 * which calls CDIF_Close on each entry rather than the previous
 * "delete" (which silently skipped CDIF's thread/mutex teardown,
 * leaking the read-thread on every failed multi-disc M3U load).
 */
struct cdif_array
{
   CDIF        **items;
   const char  **scex_ids;
   size_t        count;
   size_t        cap;
};

static struct cdif_array cdifs;
static int               cdifs_loaded;

static int cdif_array_reserve(struct cdif_array *a, size_t need)
{
   size_t       new_cap;
   CDIF        **new_items;
   const char  **new_ids;

   if (a->cap >= need)
      return 0;

   new_cap = a->cap ? a->cap * 2 : 8;
   while (new_cap < need)
      new_cap *= 2;

   new_items = (CDIF **)      realloc(a->items,    new_cap * sizeof(*new_items));
   if (!new_items)
      return -1;
   a->items = new_items;

   new_ids   = (const char **)realloc(a->scex_ids, new_cap * sizeof(*new_ids));
   if (!new_ids)
      return -1;
   a->scex_ids = new_ids;

   a->cap = new_cap;
   return 0;
}

static int cdif_array_push(struct cdif_array *a, CDIF *cdif)
{
   if (cdif_array_reserve(a, a->count + 1) < 0)
      return -1;
   a->items   [a->count] = cdif;
   a->scex_ids[a->count] = NULL;
   a->count++;
   return 0;
}

static void cdif_array_remove_at(struct cdif_array *a, size_t idx)
{
   size_t i;
   if (idx >= a->count)
      return;
   for (i = idx + 1; i < a->count; i++)
   {
      a->items   [i - 1] = a->items   [i];
      a->scex_ids[i - 1] = a->scex_ids[i];
   }
   a->count--;
}

/* Close every CDIF, free the backing arrays, reset to empty.
 *
 * Uses CDIF_Close - which does thread/mutex/cond teardown - rather
 * than `delete`, which on the post-cdromif-C struct CDIF would just
 * free the bytes and leak the read thread + sync primitives. */
static void cdif_array_clear(struct cdif_array *a)
{
   size_t i;
   for (i = 0; i < a->count; i++)
   {
      if (a->items[i])
         CDIF_Close(a->items[i]);
   }
   free(a->items);
   free(a->scex_ids);
   a->items    = NULL;
   a->scex_ids = NULL;
   a->count    = 0;
   a->cap      = 0;
}

static bool eject_state;

static bool CD_TrayOpen;
int CD_SelectedDisc;     // -1 for no disc

static bool CD_IsPBP = false;
extern int PBP_DiscCount;
/* The global value PBP_DiscCount is set to
 * zero when loading single-disk PBP files.
 * We therefore have to maintain a separate
 * 'physical' disk count, otherwise the
 * frontend disk control interface will fail */
static int PBP_PhysicalDiscCount;
static int PBP_LoadedDisc;

typedef struct
{
   char serial[BEETLE_DISC_SERIAL_SIZE];
   const struct beetle_game_database_entry *game;
   bool identified;
} disc_compatibility_t;

static disc_compatibility_t *disc_compatibility;
static size_t disc_compatibility_count;

static bool disc_compatibility_resize(size_t count)
{
   disc_compatibility_t *entries;
   size_t old_count = disc_compatibility_count;

   if (!count)
   {
      free(disc_compatibility);
      disc_compatibility = NULL;
      disc_compatibility_count = 0;
      return true;
   }

   entries = (disc_compatibility_t *)realloc(disc_compatibility,
         count * sizeof(*entries));
   if (!entries)
      return false;

   disc_compatibility = entries;
   if (count > old_count)
      memset(&disc_compatibility[old_count], 0,
            (count - old_count) * sizeof(*disc_compatibility));
   disc_compatibility_count = count;
   return true;
}

static void disc_compatibility_remove_at(size_t index)
{
   if (index >= disc_compatibility_count)
      return;
   if (index + 1 < disc_compatibility_count)
      memmove(&disc_compatibility[index],
            &disc_compatibility[index + 1],
            (disc_compatibility_count - index - 1) *
            sizeof(*disc_compatibility));
   disc_compatibility_count--;
}

static void disc_compatibility_set(size_t index, const char *serial)
{
   disc_compatibility_t *entry;

   if (index >= disc_compatibility_count)
      return;

   entry = &disc_compatibility[index];
   memset(entry, 0, sizeof(*entry));
   entry->identified = true;
   if (serial && *serial)
   {
      strlcpy(entry->serial, serial, sizeof(entry->serial));
      entry->game = beetle_game_database_lookup(entry->serial);
   }
}

static bool select_disc_compatibility(void)
{
   const disc_compatibility_t *entry = NULL;
   const char *serial = "";
   const struct beetle_game_database_entry *game = NULL;

   if (CD_SelectedDisc >= 0 &&
       (size_t)CD_SelectedDisc < disc_compatibility_count &&
       disc_compatibility[CD_SelectedDisc].identified)
   {
      entry = &disc_compatibility[CD_SelectedDisc];
      serial = entry->serial;
      game = entry->game;
   }

   if (compatibility_game == game &&
       string_is_equal(compatibility_disc_serial, serial))
      return false;

   strlcpy(compatibility_disc_serial, serial,
         sizeof(compatibility_disc_serial));
   compatibility_game = game;
   return true;
}

static void reapply_disc_compatibility(void)
{
   /* At runtime, first restore the frontend-selected values before layering
    * the active disc's compatibility settings over them. */
   if (compatibility_runtime_ready)
      check_variables(false);
   else
      apply_compatibility_settings();

   /* check_variables() only rewrites the psx_pgxp_* variables; the mode
    * word must still be pushed to PGXP here, since retro_run() only does
    * so after a core-option change and not after a disc change. */
   apply_pgxp_settings();
}

static void refresh_selected_disc_compatibility(void)
{
   if (!select_disc_compatibility())
      return;

   reapply_disc_compatibility();
}

static void restore_saved_disc_compatibility(void)
{
   const struct beetle_game_database_entry *game = NULL;

   if (compatibility_disc_serial[0])
      game = beetle_game_database_lookup(compatibility_disc_serial);

   if (compatibility_game == game)
      return;

   compatibility_game = game;
   reapply_disc_compatibility();
}

/* Dynamic array of C strings.  Used for the disk-control image
 * paths/labels lists and the M3U file list.  count is the number
 * of strings, cap is the allocated slot count; strings are
 * strdup-ed and freed individually by sv_clear. */
typedef struct
{
   char  **items;
   size_t  count;
   size_t  cap;
} string_vec_t;

static void sv_clear(string_vec_t *v)
{
   size_t i;
   for (i = 0; i < v->count; i++)
      free(v->items[i]);
   free(v->items);
   v->items = NULL;
   v->count = 0;
   v->cap   = 0;
}

static void sv_push(string_vec_t *v, const char *s)
{
   if (v->count == v->cap)
   {
      size_t new_cap = v->cap ? v->cap * 2 : 8;
      char **new_items = (char **)realloc(v->items, new_cap * sizeof(char *));
      if (!new_items) return;
      v->items = new_items;
      v->cap   = new_cap;
   }
   v->items[v->count++] = strdup(s ? s : "");
}

static void sv_set(string_vec_t *v, size_t idx, const char *s)
{
   if (idx >= v->count) return;
   free(v->items[idx]);
   v->items[idx] = strdup(s ? s : "");
}

static void sv_erase(string_vec_t *v, size_t idx)
{
   if (idx >= v->count) return;
   free(v->items[idx]);
   if (idx < v->count - 1)
      memmove(&v->items[idx], &v->items[idx + 1],
              (v->count - idx - 1) * sizeof(char *));
   v->count--;
}

typedef struct
{
   unsigned     initial_index;
   char        *initial_path;
   string_vec_t image_paths;
   string_vec_t image_labels;
} disk_control_ext_info_t;

static disk_control_ext_info_t disk_control_ext_info;

static uint64_t Memcard_PrevDC[8];
static int64_t Memcard_SaveDelay[8];

/* One whole card image to its file. Runs on the memory card writer's
 * thread (mc_async.c), or inline on the emulation thread when there is
 * no writer. */
static void mc_async_file_write(const char *path, const uint8_t *data, uint32_t size)
{
   RFILE *mf = filestream_open(path,
         RETRO_VFS_FILE_ACCESS_WRITE, RETRO_VFS_FILE_ACCESS_HINT_NONE);
   if (!mf)
      return;
   filestream_write(mf, data, size);
   filestream_close(mf);
}

/* Room for the saves of a card file, made before play. */
static void memcard_reserve(int index)
{
   char ext[MEMCARD_EXT_MAX];
   char memcard[MEMCARD_PATH_MAX];

   snprintf(ext, sizeof(ext), "%d.mcr", index);
   MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
   mc_async_reserve(memcard, 1 << 17);
}

/* PSX_CPU lives at file scope in cpu.c (always points at &s_cpu). */
PS_CDC *PSX_CDC = NULL;
FrontIO *PSX_FIO = NULL;

/* The SCPH-5903 (PU-16, "PSX with Video CD") ships a 1 Mbyte kernel ROM
 * (M538032E-02) rather than the usual 512 Kbyte part.  Low 512K is an
 * ordinary "System ROM Version 2.2 12/04/95 J" kernel; the upper half holds
 * an enlarged shell overlay at BFC80000h and the Video CD player image at
 * BFCD0000h.  Reserve the larger size unconditionally -- it is half a
 * megabyte of address space, and making the reservation conditional would
 * mean re-doing the lightrec mapping when the user swaps BIOS. */
#define BIOS_SIZE    0x100000
#define BIOS_SIZE_STD 0x80000

MultiAccessSizeMem *BIOSROM = NULL;

/* Address mask for the mapped BIOS: 0x7FFFF for a stock 512K image,
 * 0xFFFFF for the 1M SCPH-5903 image.  Set once at load time. */
static uint32_t bios_addr_mask = 0x7FFFF;
static uint32_t bios_mapped_size = BIOS_SIZE_STD;
/* Offset of the kernel's call to the shell, which Skip BIOS and EXE
 * side-loading patch; 0 when the BIOS has none we know. */
static uint32_t bios_shell_call;
bool psx_bios_is_scph5903 = false;
MultiAccessSizeMem *PIOMem = NULL;
MultiAccessSizeMem *MainRAM = NULL;
uint32_t psx_main_ram_mask = PSX_RAM_SIZE_STANDARD - 1;
MultiAccessSizeMem *ScratchRAM = NULL;
/* See psx_mem.h: there only while a Patch Manager game is loaded */
MultiAccessSizeMem *PatchMem = NULL;

typedef char patch_memory_is_where_the_patch_manager_has_it[
      (PSX_PATCH_MEM_BASE == PATCH_MANAGER_MEM_BASE
       && PSX_PATCH_MEM_SIZE == PATCH_MANAGER_MEM_SIZE) ? 1 : -1];

/* What a free section opened with 2 puts the console's RAM back from
 * (PATCH_MANAGER_FREE_PORT): with patch memory, for the same games */
static uint8_t *patch_keep_ram;

/* Patch memory in or out of the console's address space */
static void patch_memory_map(bool on)
{
   /* Publish both buffers together. Guest code also needs the CPU's
    * free sections, which are enabled by the RAM backup. */
   if (on)
   {
      if (!patch_keep_ram)
         patch_keep_ram = (uint8_t *)malloc(MainRAM->size);
      if (!PatchMem && patch_keep_ram)
         PatchMem = MultiAccessSizeMem_New(PSX_PATCH_MEM_SIZE);
      if (!patch_keep_ram || !PatchMem)
      {
         log_cb(RETRO_LOG_WARN, "Could not allocate patch memory. "
               "Patches requiring it are disabled.\n");
         on = false;
      }
   }
   CPU_SetKeepRAM(on ? patch_keep_ram : NULL);
   if (PatchMem)
      CPU_SetPatchMemory(PSX_CPU, on ? PatchMem->data8 : NULL,
            PSX_PATCH_MEM_SIZE);
   patch_manager_set_memory(on ? PatchMem->data8 : NULL, PSX_PATCH_MEM_SIZE);
   if (!on)
   {
      free(patch_keep_ram);
      patch_keep_ram = NULL;
      MultiAccessSizeMem_Free(PatchMem);
      PatchMem = NULL;
   }
}

#ifdef HAVE_LIGHTREC
/* Size of Expansion 1 (8MB) */
#define PSX_EXPANSION1_SIZE        0x800000U
/* Base address of Expansion 1 */
#define PSX_EXPANSION1_BASE        0x1F000000U

/* Mednafen splits the expansion in two buffers (PIOMem and TextMem). That's not
 * super convenient for us so we copy both of them into one contiguous buffer.
 *
 * Hoisted out of PSX_LoadExpansion1's function scope so Cleanup() can
 * actually free it - the previous function-static was allocated once
 * and leaked on every core unload. */
static uint8_t *psx_expansion1 = NULL;

const uint8_t *PSX_LoadExpansion1(void)
{
   unsigned i;

   if (!psx_expansion1)
   {
      psx_expansion1 = (uint8_t *)malloc(PSX_EXPANSION1_SIZE);
      if (!psx_expansion1)
         return NULL;
   }

   /* Read 32 bits at a time to speed things up.  The previous version
    * aliased psx_expansion1 (a uint8_t*) as uint32_t* to do four-byte
    * writes; the buffer is returned to callers as uint8_t* and read
    * byte-wise from there, so the effective type is uint8_t and the
    * uint32_t write was a strict-aliasing violation.  memcpy() is
    * bit-exact, lets the compiler still emit a single 4-byte store,
    * and stays within defined behaviour. */
   for (i = 0; i < PSX_EXPANSION1_SIZE / 4; i++)
   {
      uint32_t word = PSX_MemPeek32(PSX_EXPANSION1_BASE + i * 4);
      memcpy(psx_expansion1 + i * 4, &word, sizeof(word));
   }

   return psx_expansion1;
}

static void PSX_FreeExpansion1(void)
{
   if (psx_expansion1)
   {
      free(psx_expansion1);
      psx_expansion1 = NULL;
   }
}
#endif

static uint32_t TextMem_Start;
/* TextMem is a dynamic byte buffer that grows as PSX EXEs are
 * loaded; keeps PIOMem text segments contiguous from a base
 * address.  Realloc'd in place, freed on Cleanup. */
static uint8_t *TextMem      = NULL;
static size_t   TextMem_size = 0;

static bool TextMem_resize(size_t new_size)
{
   uint8_t *new_buf;
   if (new_size == TextMem_size)
      return true;
   new_buf = (uint8_t *)realloc(TextMem, new_size);
   if (!new_buf && new_size)
      return false;
   if (new_size > TextMem_size)
      memset(new_buf + TextMem_size, 0, new_size - TextMem_size);
   TextMem      = new_buf;
   TextMem_size = new_size;
   return true;
}

static const uint32_t SysControl_Mask[9] = { 0x00ffffff, 0x00ffffff, 0xffffffff, 0x2f1fffff,
                                             0xffffffff, 0x2f1fffff, 0x2f1fffff, 0xffffffff,
                                             0x0003ffff };

static const uint32_t SysControl_OR[9] = { 0x1f000000, 0x1f000000, 0x00000000, 0x00000000,
                                           0x00000000, 0x00000000, 0x00000000, 0x00000000,
                                           0x00000000 };

static struct
{
   union
   {
      struct
      {
         uint32_t PIO_Base;   // 0x1f801000  // BIOS Init: 0x1f000000, Writeable bits: 0x00ffffff(assumed, verify), FixedOR = 0x1f000000
         uint32_t Unknown0;   // 0x1f801004  // BIOS Init: 0x1f802000, Writeable bits: 0x00ffffff, FixedOR = 0x1f000000
         uint32_t Unknown1;   // 0x1f801008  // BIOS Init: 0x0013243f, ????
         uint32_t Unknown2;   // 0x1f80100c  // BIOS Init: 0x00003022, Writeable bits: 0x2f1fffff, FixedOR = 0x00000000

         uint32_t BIOS_Mapping;  // 0x1f801010  // BIOS Init: 0x0013243f, ????
         uint32_t SPU_Delay;  // 0x1f801014  // BIOS Init: 0x200931e1, Writeable bits: 0x2f1fffff, FixedOR = 0x00000000 - Affects bus timing on access to SPU
         uint32_t CDC_Delay;  // 0x1f801018  // BIOS Init: 0x00020843, Writeable bits: 0x2f1fffff, FixedOR = 0x00000000
         uint32_t Unknown4;   // 0x1f80101c  // BIOS Init: 0x00070777, ????
         uint32_t Unknown5;   // 0x1f801020  // BIOS Init: 0x00031125(but rewritten with other values often), Writeable bits: 0x0003ffff, FixedOR = 0x00000000 -- Possibly CDC related
      };
      uint32_t Regs[9];
   };
} SysControl;

static unsigned DMACycleSteal = 0;   // Doesn't need to be saved in save states, since it's calculated in the ForceEventUpdates() call chain.

void PSX_SetDMACycleSteal(unsigned stealage)
{
   if (stealage > 200) // Due to 8-bit limitations in the CPU core.
      stealage = 200;

   DMACycleSteal = stealage;
}

unsigned PSX_GetDMACycleSteal(void)
{
   return DMACycleSteal;
}

/* Event stuff */

static int32_t Running; // Set to -1 when not desiring exit, and 0 when we are.
/* What the processor's next stop is made with: Running, and 0 while the
 * console's own frame end, which a patch that keeps the console's time
 * has found, waits for the processor (PSX_StopNow) */
static int32_t RunningNT;

struct event_list_entry
{
   uint32_t which;
   int32_t event_time;
   struct event_list_entry *prev;
   struct event_list_entry *next;
};

static struct event_list_entry events[PSX_EVENT__COUNT];

/* While a device has nothing to do, its event stays in the list - so its
 * order among equal timestamps evolves exactly as before - but is
 * virtual: the CPU does not stop for it, and the event handler advances
 * it along its regular cadence without an update. The device turns it
 * real again itself (the GPU at the end of the line, DMA when the GPU
 * does), or a write wakes every virtual device at once. */
static uint32_t virtual_events;
#define VIRTUAL_PAIR ((1U << PSX_EVENT_GPU) | (1U << PSX_EVENT_DMA))
/* Events the processor goes past, run as ever where it next stops or
 * reaches a device (PSX_EventLazy) */
static uint32_t lazy_events;
/* and how far */
static int32_t lazy_end[PSX_EVENT__COUNT];
/* The event handler is running: the processor's next stop is made once,
 * as it ends, not at each event it moves */
static unsigned events_running;
/* FirstRealEventTS() as of the last change to the list */
static int32_t first_real_ts;
/* That may be another by now: an event the processor stops for has moved, or
 * which those are has changed */
static bool stop_moved;
/* An interrupt is pending, as of the last look. A core that looks for
 * interrupts where it stops takes one that a register's access or the end of
 * a run made, or that was held back, at the next end of a line's part or the
 * next of DMA's events: until it is taken the processor stops at those too */
static bool irq_waits;

/* Where the processor stops next: the first event that is not virtual,
 * or the end of a line that the idle GPU's virtual events lead to and the
 * processor sees, which is real (GPU_VirtualAdvance) and runs at its own
 * time */
static INLINE int32_t FirstRealEventTS(const bool line_ends)
{
   const uint32_t lazy = line_ends
      ? lazy_events & ~(1U << PSX_EVENT_DMA) : lazy_events;
   const uint32_t past = virtual_events | lazy;
   const struct event_list_entry *e = events[PSX_EVENT__SYNFIRST].next;
   int32_t ts;

   while((past >> e->which) & 1)
      e = e->next;
   ts = e->event_time;

   if(virtual_events & (1U << PSX_EVENT_DMA))
   {
      const int32_t w = DMA_StallWake(events[PSX_EVENT_DMA].event_time);
      if(w < ts)
         ts = w;
   }
   if(virtual_events & (1U << PSX_EVENT_GPU))
   {
      const int32_t at = line_ends ? GPU_IdleLineEnd() : GPU_IdleSeenTS();
      if(at < ts)
         ts = at;
   }
   if(lazy_events)
   {
      if(lazy_events & (1U << PSX_EVENT_GPU))
      {
         const int32_t at = line_ends ? GPU_PartEndTS()
            : lazy_end[PSX_EVENT_GPU];
         if(at < ts)
            ts = at;
      }
      if((lazy_events & (1U << PSX_EVENT_CDC)) && lazy_end[PSX_EVENT_CDC] < ts)
         ts = lazy_end[PSX_EVENT_CDC];
      if((lazy_events & (1U << PSX_EVENT_TIMER)) && lazy_end[PSX_EVENT_TIMER] < ts)
         ts = lazy_end[PSX_EVENT_TIMER];
   }
   return ts;
}

static INLINE void SetProcessorStop(void)
{
   if(stop_moved)
   {
      stop_moved    = false;
      first_real_ts = FirstRealEventTS(irq_waits);
   }
   CPU_SetEventNT(first_real_ts & RunningNT);
}

/* An interrupt came to be pending, or none is any more */
void PSX_IRQPending(bool pending)
{
   if(irq_waits == pending)
      return;
   irq_waits  = pending;
   stop_moved = true;
   if(!events_running)
      SetProcessorStop();
}

/* The next stop as a savestate has it: the same however many were gone past */
int32_t PSX_StateStopTS(void)
{
   return FirstRealEventTS(true);
}

/* Up to when a register of the GPU's is read the same: the next event that
 * does something, whether the processor stops for it or not. An idle
 * device's do nothing. */
int32_t PSX_NextChangeTS(void)
{
   const struct event_list_entry *e = events[PSX_EVENT__SYNFIRST].next;
   int32_t ts = first_real_ts;

   if(virtual_events)
   {
      /* (what the GPU owes is paid meanwhile) */
      const int32_t paid = GPU_StatusChangeTS(e->event_time);
      if(paid < ts)
         ts = paid;
      while(virtual_events & (1U << e->which))
         e = e->next;
   }

   if(e->event_time < ts)
      ts = e->event_time;
   return ts;
}

bool PSX_AnyEventVirtual(void)
{
   return virtual_events != 0;
}

void PSX_EventLazy(const int type, bool lazy, int32_t end)
{
   const uint32_t bit = 1U << type;

   if(lazy)
   {
      if((lazy_events & bit) && lazy_end[type] == end)
         return;
      lazy_events |= bit;
      lazy_end[type] = end;
      stop_moved = true;
   }
   else if(lazy_events & bit)
   {
      lazy_events &= ~bit;
      stop_moved = true;
   }
   else
      return;

   if (!events_running)
      SetProcessorStop();
}

void PSX_EventVirtual(const int type, bool virt)
{
   if(virt)
      virtual_events |= 1U << type;
   else
      virtual_events &= ~(1U << type);
   stop_moved = true;

   if (!events_running)
      SetProcessorStop();
}

static INLINE int32_t VirtualAdvance(const struct event_list_entry *e)
{
   if(e->which == PSX_EVENT_GPU)
      return GPU_VirtualAdvance(e->event_time);

   return DMA_VirtualAdvance(e->event_time);
}

/* A write from the running CPU: the regular cadence would have stopped
 * the CPU at every virtual event up to the core's last event check and
 * run it there. Advance them exactly as the handler would have, in list
 * order with one PSX_SetEventNT() each, so the list ends up in the same
 * order; then bring the devices' state to those points and make their
 * events real. From an event handler the list has already been walked
 * up to the right point, so only the second half runs. */
void PSX_WakeVirtual(bool from_cpu)
{
   if(!virtual_events)
      return;

   if(from_cpu)
   {
      const int32_t check = CPU_LastEventCheckTS();
      struct event_list_entry *e = events[PSX_EVENT__SYNFIRST].next;

      while(check >= e->event_time)
      {
         if(virtual_events & (1U << e->which))
         {
            struct event_list_entry *prev = e->prev;

            PSX_SetEventNT(e->which, VirtualAdvance(e));
            e = prev->next;
         }
         else
            e = e->next;
      }
   }

   /* DMA first: its update carries the GPU's state along. */
   DMA_WakeVirtual();
   GPU_WakeVirtual();
}

static void EventReset(void)
{
   unsigned i;

   virtual_events = 0;
   lazy_events = 0;
   for(i = 0; i < PSX_EVENT__COUNT; i++)
   {
      events[i].which = i;

      if(i == PSX_EVENT__SYNFIRST)
        events[i].event_time = (int32_t)0x80000000;
      else if(i == PSX_EVENT__SYNLAST)
         events[i].event_time = 0x7FFFFFFF;
      else
         events[i].event_time = PSX_EVENT_MAXTS;

      events[i].prev = (i > 0) ? &events[i - 1] : NULL;
      events[i].next = (i < (PSX_EVENT__COUNT - 1)) ? &events[i + 1] : NULL;
   }
}

bool psx_events_rephase;

static void RebaseTS(const int32_t timestamp)
{
   unsigned i;
   for(i = 0; i < PSX_EVENT__COUNT; i++)
   {
      if(i == PSX_EVENT__SYNFIRST || i == PSX_EVENT__SYNLAST)
         continue;

      assert(events[i].event_time > timestamp);
      events[i].event_time -= timestamp;
      lazy_end[i] -= timestamp;
   }

   stop_moved    = false;
   first_real_ts = FirstRealEventTS(irq_waits);
   CPU_SetEventNT(first_real_ts);
}

/* An event at another time, in its place in the list */
static INLINE void MoveEvent(struct event_list_entry *e, const int32_t next_timestamp)
{
   /* (a DMA event that is virtual while the GPU's is not waits for it, and
    * has a stop by where it is: DMA_StallWake; an interrupt that waits has
    * the processor stop for those it would go past) */
   if(!((virtual_events | lazy_events) & (1U << e->which)) || irq_waits
         || (e->which == PSX_EVENT_DMA
            && (virtual_events & VIRTUAL_PAIR) == (1U << PSX_EVENT_DMA)))
      stop_moved = true;

   /* Fast path: the new timestamp keeps the event in its current list
    * position - by far the most common case, since periodic events
    * re-arm to a nearby time. The conditions reproduce the insertion
    * points of the full walks below exactly, including the placement
    * among equal timestamps, so the resulting list is identical. */
   if(next_timestamp != e->event_time &&
      next_timestamp >= e->prev->event_time &&
      next_timestamp <= e->next->event_time)
   {
      e->event_time = next_timestamp;
      return;
   }

   if(next_timestamp < e->event_time)
   {
      struct event_list_entry *fe = e;

      do
      {
         fe = fe->prev;
      }while(next_timestamp < fe->event_time);

      // Remove this event from the list, temporarily of course.
      e->prev->next = e->next;
      e->next->prev = e->prev;

      // Insert into the list, just after "fe".
      e->prev = fe;
      e->next = fe->next;
      fe->next->prev = e;
      fe->next = e;

      e->event_time = next_timestamp;
   }
   else if(next_timestamp > e->event_time)
   {
      struct event_list_entry *fe = e;

      do
      {
         fe = fe->next;
      } while(next_timestamp > fe->event_time);

      // Remove this event from the list, temporarily of course
      e->prev->next = e->next;
      e->next->prev = e->prev;

      // Insert into the list, just BEFORE "fe".
      e->prev = fe->prev;
      e->next = fe;
      fe->prev->next = e;
      fe->prev = e;

      e->event_time = next_timestamp;
   }
}

void PSX_SetEventNT(const int type, const int32_t next_timestamp)
{
   MoveEvent(&events[type], next_timestamp);

   if (!events_running)
      SetProcessorStop();
}

/* Whether the sound's samples can wait to be run some at a time: until
 * then only the program's own accesses see the SPU (PSX_SoundTo), and with
 * its DMA channel idle and events that are moved more often than there are
 * samples, a sample is run after all else that is due at its time. */
bool PSX_SoundMayWait(void)
{
   int32_t sample = 768;

   overclock_device_to_cpu(&sample);
   return EventCycles < sample && !DMA_SPUStarted();
}

/* The program is at the SPU: every sample due by now is run */
static INLINE void PSX_SoundTo(const int32_t timestamp)
{
   PS_CDC_SoundTo(PSX_CDC, timestamp);
}

/* And does what samples may not wait with (the SPU's interrupt, its DMA):
 * the event is at the next one again, where it would have been, after all
 * that is due at that time (which has been moved there since) */
static void PSX_SoundWaitsNoMore(void)
{
   struct event_list_entry *e = &events[PSX_EVENT_CDC];
   struct event_list_entry *fe;
   const int32_t next = PS_CDC_NextSampleTS(PSX_CDC);

   if(next >= e->event_time)
      return;

   e->prev->next = e->next;
   e->next->prev = e->prev;
   fe = events[PSX_EVENT__SYNFIRST].next;
   while(fe->event_time <= next)
      fe = fe->next;
   e->prev = fe->prev;
   e->next = fe;
   fe->prev->next = e;
   fe->prev = e;
   e->event_time = next;
   stop_moved = true;

   if(!events_running)
      SetProcessorStop();
}

static void PSX_SoundWrite(const int32_t timestamp, uint32_t A, uint16_t V)
{
   SPU_Write(timestamp, A, V);
   if(SPU_IRQEnabled())
      PSX_SoundWaitsNoMore();
}

/* A write to the DMA controller, the SPU's channel among it */
static INLINE void PSX_SoundDMAWrite(const int32_t timestamp, uint32_t A)
{
   if((A & ~0xFU) == 0x1F8010C0)
   {
      PSX_SoundTo(timestamp);
      PSX_SoundWaitsNoMore();
   }
}

// Called from debug.cpp too.
void ForceEventUpdates(const int32_t timestamp)
{
   PSX_SetEventNT(PSX_EVENT_GPU, GPU_Update(timestamp));
   PSX_SetEventNT(PSX_EVENT_CDC, PS_CDC_Update(PSX_CDC, timestamp));

   PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(timestamp));

   PSX_SetEventNT(PSX_EVENT_DMA, DMA_Update(timestamp));

   PSX_SetEventNT(PSX_EVENT_FIO, FrontIO_Update(PSX_FIO, timestamp));

   PSX_SetEventNT(PSX_EVENT_SIO, SIO_Update(timestamp));

   stop_moved    = false;
   first_real_ts = FirstRealEventTS(irq_waits);
   CPU_SetEventNT(first_real_ts);
}

/* The idle GPU's and DMA's events, first and second in the list, up to
 * limit: rows of them that do nothing but move on, run at once: EventCycles
 * apart, DMA's by its own clock. So do those of a GPU that owes drawing time, and of the channel that
 * waits for it. The list ends up as one PSX_SetEventNT() each would leave it.
 * False where not even one of each is. */
static bool VirtualRows(struct event_list_entry *e, int32_t limit)
{
   struct event_list_entry *f = e->next;
   struct event_list_entry *gpu = e->which == PSX_EVENT_GPU ? e : f;
   struct event_list_entry *dma = e->which == PSX_EVENT_GPU ? f : e;
   const bool owed = !(virtual_events & (1U << PSX_EVENT_GPU));
   int32_t step, steps_gpu, steps_dma, end;
   bool turns;

   /* (they are the game's) */
   if(cpu_free_capable)
      GPU_GameLane();

   step = DMA_VirtualRow(dma->event_time);
   if(!step)
      return false;

   /* All of an idle line that is over: the GPU's update at its end is next,
    * which has nothing before it to be brought up to date for, as nothing
    * the program does comes between. (Not where the channel's point is at
    * that very time: whose is first goes by the ones before.) */
   if(!owed)
   {
      end = GPU_IdleLineEnd();
      if(end <= limit && end <= f->next->event_time
            && gpu->event_time < end && dma->event_time < end
            && !GPU_StockTime())
      {
         steps_dma = (end - 1 - dma->event_time) / step + 1;
         if(dma->event_time + steps_dma * step != end)
         {
            DMA_VirtualRun(dma->event_time + (steps_dma - 1) * step);
            GPU_VirtualToEnd(end - 1 - (end - 1 - gpu->event_time) % EventCycles);
            MoveEvent(dma, dma->event_time + steps_dma * step);
            MoveEvent(gpu, end);
            return true;
         }
      }
   }

   /* Short of the GPU's last one in the line, which wakes both, or of the
    * channel's that finds the time paid at the next */
   end = owed ? GPU_OwedRowEnd() : GPU_IdleLineEnd();
   if(owed && step > EventCycles)
      end -= step - EventCycles;
   if(limit > end - EventCycles - 1)
      limit = end - EventCycles - 1;
   if(limit > f->next->event_time - 1)
      limit = f->next->event_time - 1;
   if(limit < f->event_time)
      return false;

   steps_gpu = (limit - gpu->event_time) / EventCycles + 1;
   steps_dma = (limit - dma->event_time) / step + 1;
   /* (an update is exact over any span) */
   if(owed)
      GPU_Update(gpu->event_time + (steps_gpu - 1) * EventCycles);
   else
      GPU_VirtualRun(gpu->event_time + (steps_gpu - 1) * EventCycles);
   DMA_VirtualRun(dma->event_time + (steps_dma - 1) * step);

   /* Where both are due at one time the one moved there last is first: they
    * take turns at that, or it is the one with the shorter way */
   if(step == EventCycles)
      turns = (f == gpu ? steps_gpu : steps_dma) & 1;
   else
      turns = f == (step > EventCycles ? gpu : dma);
   if(turns)
   {
      struct event_list_entry *swap = e;
      e = f;
      f = swap;
   }
   MoveEvent(f, f->event_time
         + (f == gpu ? steps_gpu * EventCycles : steps_dma * step));
   MoveEvent(e, e->event_time
         + (e == gpu ? steps_gpu * EventCycles : steps_dma * step));
   return true;
}

bool MDFN_FASTCALL PSX_EventHandler(const int32_t timestamp)
{
   struct event_list_entry *e = events[PSX_EVENT__SYNFIRST].next;

   if(timestamp < e->event_time && !stop_moved)
      return(Running);

   /* Nothing due but an idle GPU's events short of its line's end, which
    * stay first in the list: no more than where the row has come to */
   if(e->which == PSX_EVENT_GPU && (virtual_events & (1U << PSX_EVENT_GPU))
         && !stop_moved && !irq_waits && timestamp < e->next->event_time)
   {
      const int32_t nt = GPU_IdleStep(e->event_time, timestamp,
            e->next->event_time);
      if(nt)
      {
         e->event_time = nt;
         return(Running);
      }
   }

   events_running++;

   while(timestamp >= e->event_time)   // If Running = 0, PSX_EventHandler() may be called even if there isn't an event per-se, so while() instead of do { ... } while
   {
      int32_t nt;
      struct event_list_entry *prev = e->prev;

      /* (one or two of each are as soon run one by one) */
      if((virtual_events & (1U << PSX_EVENT_DMA))
            && timestamp - e->event_time >= 2 * EventCycles
            && ((1U << e->which) | (1U << e->next->which)) == VIRTUAL_PAIR
            && e->next->next->event_time - e->event_time > 2 * EventCycles
            && VirtualRows(e, timestamp))
      {
         e = prev->next;
         continue;
      }

      switch(e->which)
      {
         default:
            /* Not an event: it fires no more */
            nt = PSX_EVENT_MAXTS;
            break;
         case PSX_EVENT_GPU:
            if(virtual_events & (1U << PSX_EVENT_GPU))
            {
               /* The grid points due up to the next event's time at
                * once: each would be re-armed first in the list again,
                * and run next, as here */
               const int32_t limit = e->next->event_time - 1 < timestamp
                  ? e->next->event_time - 1 : timestamp;
               nt = GPU_IdleStep(e->event_time, limit, 0x7FFFFFFF);
               if(nt)
                  break;
               nt = GPU_VirtualAdvance(e->event_time);
               while(nt <= limit && (virtual_events & (1U << PSX_EVENT_GPU)))
                  nt = GPU_VirtualAdvance(nt);
            }
            else
               nt = GPU_Update(e->event_time);
            break;
         case PSX_EVENT_CDC:
            nt = PS_CDC_Update(PSX_CDC, e->event_time);
            break;
         case PSX_EVENT_TIMER:
            nt = TIMER_Update(e->event_time);
            break;
         case PSX_EVENT_DMA:
            if(virtual_events & (1U << PSX_EVENT_DMA))
            {
               /* (as the GPU's: up to the next event's time at once) */
               const int32_t limit = e->next->event_time - 1 < timestamp
                  ? e->next->event_time - 1 : timestamp;
               nt = DMA_VirtualAdvance(e->event_time);
               while(nt <= limit && (virtual_events & (1U << PSX_EVENT_DMA)))
                  nt = DMA_VirtualAdvance(nt);
            }
            else
               nt = DMA_Update(e->event_time);
            break;
         case PSX_EVENT_FIO:
            nt = FrontIO_Update(PSX_FIO, e->event_time);
            break;
         case PSX_EVENT_SIO:
            nt = SIO_Update(e->event_time);
            break;
      }

      MoveEvent(e, nt);

      // Order of events can change due to calling PSX_SetEventNT(), this prev business ensures we don't miss an event due to reordering.
      e = prev->next;
   }

   if (!--events_running)
      SetProcessorStop();
   return(Running);
}

/* The processor stopped at timestamp for nothing but the scan's own line
 * end, which a patch that keeps the console's time adds to the console's
 * events (GPU_ScanOnly): a core that looks for interrupts where it stops
 * does not look there. Only if it stopped before the GPU's next event of
 * the console's own too: where it has reached that one, the console stops
 * there as well */
bool PSX_ScanStop(const int32_t timestamp)
{
   const struct event_list_entry *e = events[PSX_EVENT__SYNFIRST].next;

   for(; timestamp >= e->event_time; e = e->next)
      if(e->which != PSX_EVENT_GPU
            && !((lazy_events | virtual_events) & (1U << e->which)))
         return false;

   return events[PSX_EVENT_GPU].event_time <= timestamp
      && GPU_ScanOnly(timestamp);
}

/* With the console's time kept its run ends where the console's own
 * frame does, not where the scan's does: the processor's loop, standing
 * at timestamp after the event that ended it, brings every device there
 * as the end of a run does */
void PSX_StockFrameEnd(const int32_t timestamp)
{
   RunningNT = Running;
   GPU_StockFrameEnd = false;
   GPU_StockEventNow();
   ForceEventUpdates(timestamp);
   /* and the scan from here the console's, where it was asked for */
   if (GPU_StockReanchorNow())
      PSX_SetEventNT(PSX_EVENT_GPU, GPU_Update(timestamp));
}

/* The processor stops where it next looks for an event, and goes on
 * after PSX_StockFrameEnd */
void PSX_StopNow(void)
{
   RunningNT = 0;
   CPU_SetEventNT(0);
}

void PSX_RequestMLExit(void)
{
   Running = 0;
   RunningNT = 0;
   CPU_SetEventNT(0);
}

/* End event stuff */

/* Memory access entry points.
 *
 * These were previously thin wrappers around a single parameterised
 * MemRW(timestamp, A, V_p, size, is_write, access24).  Because every
 * caller passes size/is_write/access24 as compile-time constants, the
 * body has been folded into each entry point with those constants
 * propagated and the resulting dead branches removed - so each path is
 * straight-line for its (direction, size, access24) case with no
 * per-access dispatch, independent of whether the compiler chose to
 * inline the old static-INLINE MemRW.
 *
 * The address decode is therefore replicated per entry point; it is
 * verified bit-for-bit equivalent to the former MemRW over an
 * exhaustive boundary sweep.  Remember to update MemPeek()/MemPoke()
 * and keep these decodes in sync when address decoding changes. */

void MDFN_FASTCALL PSX_MemWrite8(int32_t timestamp, uint32_t A, uint32_t V)
{
   if(A < PSX_RAM_WINDOW_SIZE)                       { MASMEM_WriteU8(MainRAM, A & PSX_RAMMask(), V); return; }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))   return;
   /* Patch memory (PSX_MemRead8): a store there runs no events from free
    * code, the game's own run those due */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(timestamp);
      MASMEM_WriteU8(PatchMem, PATCH_MEM_OFFSET(A), V);
      return;
   }
   if(timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
      PSX_EventHandler(timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801C00 && A <= 0x1F801FFF){ PSX_SoundTo(timestamp); PSX_SoundWrite(timestamp, A & ~1, V); return; }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ PS_CDC_Write(PSX_CDC, timestamp, A & 0x3, V); return; }
      if(A >= 0x1F801810 && A <= 0x1F801817){ GPU_Write(timestamp, A, V); return; }
      if(A >= 0x1F801820 && A <= 0x1F801827){ MDEC_Write(timestamp, A, V); return; }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; V <<= (A & 3) * 8; SysControl.Regs[index] = V & SysControl_Mask[index]; return; }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ FrontIO_Write(PSX_FIO, timestamp, A, V); return; }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ SIO_Write(timestamp, A, V); return; }
      if(A >= 0x1F801070 && A <= 0x1F801077){ IRQ_Write(A, V); return; }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ PSX_SoundDMAWrite(timestamp, A); DMA_Write(timestamp, A, V); return; }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ GPU_Unlazy(); TIMER_Write(timestamp, A, V); return; }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)   return;
   if(A == 0xFFFE0130)                      CPU_SetBIU(PSX_CPU, V);
}

void MDFN_FASTCALL PSX_MemWrite16(int32_t timestamp, uint32_t A, uint32_t V)
{
   if(A < PSX_RAM_WINDOW_SIZE)                       { MASMEM_WriteU16(MainRAM, A & PSX_RAMMask(), V); return; }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))   return;
   /* Patch memory (PSX_MemRead8): a store there runs no events from free
    * code, the game's own run those due */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(timestamp);
      MASMEM_WriteU16(PatchMem, PATCH_MEM_OFFSET(A), V);
      return;
   }
   if(timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
      PSX_EventHandler(timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801C00 && A <= 0x1F801FFF){ PSX_SoundTo(timestamp); PSX_SoundWrite(timestamp, A & ~1, V); return; }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ PS_CDC_Write(PSX_CDC, timestamp, A & 0x3, V); return; }
      if(A >= 0x1F801810 && A <= 0x1F801817){ GPU_Write(timestamp, A, V); return; }
      if(A >= 0x1F801820 && A <= 0x1F801827){ MDEC_Write(timestamp, A, V); return; }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; V <<= (A & 3) * 8; SysControl.Regs[index] = V & SysControl_Mask[index]; return; }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ FrontIO_Write(PSX_FIO, timestamp, A, V); return; }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ SIO_Write(timestamp, A, V); return; }
      if(A >= 0x1F801070 && A <= 0x1F801077){ IRQ_Write(A, V); return; }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ PSX_SoundDMAWrite(timestamp, A); DMA_Write(timestamp, A, V); return; }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ GPU_Unlazy(); TIMER_Write(timestamp, A, V); return; }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)   return;
   if(A == 0xFFFE0130)                      CPU_SetBIU(PSX_CPU, V);
}

void MDFN_FASTCALL PSX_MemWrite24(int32_t timestamp, uint32_t A, uint32_t V)
{
   if(A < PSX_RAM_WINDOW_SIZE)                       { MASMEM_WriteU24(MainRAM, A & PSX_RAMMask(), V); return; }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))   return;
   /* Patch memory (PSX_MemRead8): a store there runs no events from free
    * code, the game's own run those due */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(timestamp);
      MASMEM_WriteU24(PatchMem, PATCH_MEM_OFFSET(A), V);
      return;
   }
   if(timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
      PSX_EventHandler(timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801C00 && A <= 0x1F801FFF){ PSX_SoundTo(timestamp); PSX_SoundWrite(timestamp, A & ~1, V); return; }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ PS_CDC_Write(PSX_CDC, timestamp, A & 0x3, V); return; }
      if(A >= 0x1F801810 && A <= 0x1F801817){ GPU_Write(timestamp, A, V); return; }
      if(A >= 0x1F801820 && A <= 0x1F801827){ MDEC_Write(timestamp, A, V); return; }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; V <<= (A & 3) * 8; SysControl.Regs[index] = V & SysControl_Mask[index]; return; }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ FrontIO_Write(PSX_FIO, timestamp, A, V); return; }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ SIO_Write(timestamp, A, V); return; }
      if(A >= 0x1F801070 && A <= 0x1F801077){ IRQ_Write(A, V); return; }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ PSX_SoundDMAWrite(timestamp, A); DMA_Write(timestamp, A, V); return; }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ GPU_Unlazy(); TIMER_Write(timestamp, A, V); return; }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)   return;
   if(A == 0xFFFE0130)                      CPU_SetBIU(PSX_CPU, V);
}

/* ---- PATCH_MANAGER_READ_PORT: a stretch of the disc into the console's
 * RAM in one call, for a patch that loads for the game instead of the
 * drive. The disc must be an image: the frontend's play from a real disc
 * is a drive, whose pace is its own and which has nothing to read from,
 * and there the request is refused and the game's read goes to the
 * emulated drive as ever. */

static INLINE uint32_t pm_arg_read32(uint32_t address)
{
   if (PATCH_MEM_HAS(address))
      return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(address) & ~3u);
   return MASMEM_ReadU32(MainRAM, address & PSX_RAMMask() & ~3u);
}

static INLINE void pm_arg_write32(uint32_t address, uint32_t value)
{
   if (PATCH_MEM_HAS(address))
      MASMEM_WriteU32(PatchMem, PATCH_MEM_OFFSET(address) & ~3u, value);
   else
      MASMEM_WriteU32(MainRAM, address & PSX_RAMMask() & ~3u, value);
}

/* The disc image in the drive, NULL where there is none to read */
static CDIF *pm_disc_image(void)
{
   CDIF *cdif;

   if (!patch_manager_game())
      return NULL;
   if (!cdifs_loaded || CD_TrayOpen || CD_SelectedDisc < 0
         || (size_t)CD_SelectedDisc >= cdifs.count)
      return NULL;
   cdif = cdifs.items[(size_t)CD_SelectedDisc];
   if (!cdif || CDIF_IsPhysical(cdif))
      return NULL;
   return cdif;
}

/* The disc a read of the game's would come from instead of the drive */
static CDIF *pm_read_disc(void)
{
   return patch_manager_image_read() ? pm_disc_image() : NULL;
}

/* So much of the console's RAM is about to be written: kept as a store of
 * the processor's is */
static void pm_keep_ram(uint32_t offset, uint32_t bytes)
{
   uint32_t at;
   for (at = offset & ~0xFFFu; at < offset + bytes; at += 0x1000)
      CPU_KeepRAMWrite(at);
}

static void PatchManagerImageRead(uint32_t address)
{
   uint8_t  tail[2048];
   CDIF    *cdif  = pm_read_disc();
   uint32_t lba   = pm_arg_read32(address);
   uint32_t bytes = pm_arg_read32(address + 4);
   uint32_t dest  = pm_arg_read32(address + 8);
   uint32_t done  = 0;

   if (cdif && MainRAM && bytes)
   {
      uint32_t offset = dest & PSX_RAMMask() & ~3u;
      uint32_t whole  = bytes / 2048u;
      uint32_t rest   = bytes - whole * 2048u;

      if (bytes <= MainRAM->size && offset <= MainRAM->size - bytes)
      {
         done = 1;
         pm_keep_ram(offset, bytes);
         /* straight from the image into where the game wants it; only a
          * part of a sector at the end goes through a buffer */
         if (whole && !CDIF_ReadSector(cdif, MainRAM->data8 + offset, lba,
                  whole))
            done = 0;
         if (done && rest)
         {
            if (CDIF_ReadSector(cdif, tail, lba + whole, 1))
               memcpy(MainRAM->data8 + offset + whole * 2048u, tail, rest);
            else
               done = 0;
         }
         /* what was written may be code */
         if (done)
            CPU_CodeWritten(dest, (bytes + 3u) / 4u);
      }
   }
   pm_arg_write32(address + 12, done);
}

/* ---- PATCH_MANAGER_SPU_PORT: samples into the SPU's RAM in one call,
 * as the game's own upload leaves them, where the read port reads */
static void PatchManagerSpuWrite(int32_t timestamp, uint32_t address)
{
   uint32_t reg   = pm_arg_read32(address);
   uint32_t from  = pm_arg_read32(address + 4);
   uint32_t bytes = pm_arg_read32(address + 8);
   uint32_t done  = 0;

   if (pm_read_disc() && MainRAM && bytes && bytes <= 0x80000u)
   {
      uint32_t offset    = from & PSX_RAMMask();
      uint32_t halfwords = (bytes + 1u) >> 1;

      if (!(offset & 1u) && halfwords * 2u <= MainRAM->size
            && offset <= MainRAM->size - halfwords * 2u)
      {
         uint32_t i;
         PSX_SoundTo(timestamp);
         SPU_Write(timestamp, 0x1F801DA6, (uint16_t)reg);
         for (i = 0; i + 1u < halfwords; i += 2u)
            SPU_WriteDMA((uint32_t)MASMEM_ReadU16(MainRAM, offset + i * 2u)
                  | ((uint32_t)MASMEM_ReadU16(MainRAM, offset + i * 2u + 2u)
                     << 16));
         /* an odd last halfword through the data port */
         if (halfwords & 1u)
            SPU_Write(timestamp, 0x1F801DA8,
                  MASMEM_ReadU16(MainRAM, offset + i * 2u));
         done = 1;
      }
   }
   pm_arg_write32(address + 12, done);
}

/* ---- PATCH_MANAGER_UNPACK_PORT: a packed file unpacked on the host into
 * the console's RAM, in one call */

/* the formats the core unpacks, as the port's read gives them */
static uint32_t pm_unpack_formats(void)
{
   uint32_t f = 1u << PATCH_MANAGER_UNPACK_LZSS32;
#ifdef HAVE_CHD
   f |= 1u << PATCH_MANAGER_UNPACK_GZIP;
#endif
   return f;
}

static void PatchManagerUnpack(uint32_t address)
{
   uint32_t format   = pm_arg_read32(address);
   uint32_t from     = pm_arg_read32(address + 4);
   uint32_t src_len  = pm_arg_read32(address + 8);
   uint32_t dest     = pm_arg_read32(address + 12);
   uint32_t out_max  = pm_arg_read32(address + 16);
   uint32_t kind     = format & ~PATCH_MANAGER_UNPACK_IMAGE;
   uint8_t *src      = NULL;
   uint8_t *out      = NULL;
   size_t   wrote    = 0, used = 0;
   uint32_t offset   = dest & PSX_RAMMask();

   if (!MainRAM || kind >= 32 || !(pm_unpack_formats() & (1u << kind))
         || !src_len || src_len > 0x800000u || !out_max
         || out_max > MainRAM->size || offset > MainRAM->size - out_max)
      goto done;

   if (format & PATCH_MANAGER_UNPACK_IMAGE)
   {
      CDIF    *cdif    = pm_read_disc();
      uint32_t sectors = (src_len + 2047u) / 2048u;
      if (!cdif || !(src = (uint8_t *)malloc((size_t)sectors * 2048u)))
         goto done;
      if (!CDIF_ReadSector(cdif, src, from, sectors))
         goto done;
   }
   else
   {
      uint32_t at = from & PSX_RAMMask();
      if (src_len > MainRAM->size || at > MainRAM->size - src_len)
         goto done;
      if (!(src = (uint8_t *)malloc(src_len)))
         goto done;
      memcpy(src, MainRAM->data8 + at, src_len);
   }

   if (!(out = (uint8_t *)malloc(out_max)))
      goto done;
   if (kind == PATCH_MANAGER_UNPACK_LZSS32)
      wrote = pm_unpack_lzss32(src, src_len, out, out_max, &used);
   else
      wrote = pm_unpack_gzip(src, src_len, out, out_max, &used);
   if (wrote)
   {
      /* all of it or none: written only once it unpacked whole */
      pm_keep_ram(offset, (uint32_t)wrote);
      memcpy(MainRAM->data8 + offset, out, wrote);
      CPU_CodeWritten(dest, (uint32_t)((wrote + 3u) / 4u));
   }

done:
   free(src);
   free(out);
   pm_arg_write32(address + 20, (uint32_t)wrote);
   pm_arg_write32(address + 24, (uint32_t)used);
}

/* ---- PATCH_MANAGER_CHAIN_PORT: work on the GPU's linked lists on the
 * host (patch_manager_chain.c). A node lies in the console's RAM or in
 * patch memory; anywhere else it reads as the list's end and is not
 * written */

static uint32_t pm_chain_read32(void *user, uint32_t a)
{
   (void)user;
   if (a < PSX_RAM_WINDOW_SIZE)
      return MASMEM_ReadU32(MainRAM, a & PSX_RAMMask());
   if (PATCH_MEM_HAS(a))
      return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(a));
   return 0x00FFFFFFu;
}

static void pm_chain_write32(void *user, uint32_t a, uint32_t v)
{
   (void)user;
   if (a < PSX_RAM_WINDOW_SIZE)
   {
      /* kept as a store of the processor's is, where a section puts
       * the console's RAM back as it closes */
      CPU_KeepRAMWrite(a & PSX_RAMMask());
      MASMEM_WriteU32(MainRAM, a & PSX_RAMMask(), v);
   }
   else if (PATCH_MEM_HAS(a))
      MASMEM_WriteU32(PatchMem, PATCH_MEM_OFFSET(a), v);
}

static void PatchManagerChain(uint32_t address)
{
   pm_chain_mem_t m;
   if (!MainRAM)
      return;
   m.read32   = pm_chain_read32;
   m.write32  = pm_chain_write32;
   m.user     = NULL;
   m.ram      = MainRAM->data8;
   m.ram_end  = PSX_RAM_WINDOW_SIZE;
   m.ram_mask = PSX_RAMMask();
   m.patch    = PatchMem ? PatchMem->data8 : NULL;
   m.patch_base  = PSX_PATCH_MEM_BASE;
   m.patch_bytes = PSX_PATCH_MEM_SIZE;
   pm_chain_run(&m, address);
}

/* ---- PATCH_MANAGER_TERRAIN_PORT: a game's land drawn on the host
 * (patch_manager_terrain.c) */

static int pm_terrain_disc(void *user, uint32_t sector, uint32_t bytes,
      uint8_t *to)
{
   CDIF *cdif = pm_disc_image();
   (void)user;
   return cdif && !(bytes & 2047u)
      && CDIF_ReadSector(cdif, to, sector, bytes / 2048u);
}

static uint8_t *pm_terrain_lend(void *user, uint32_t address, uint32_t bytes)
{
   uint32_t offset = address - PSX_PATCH_MEM_BASE;
   (void)user;
   if (!PatchMem || (address & 3u) || offset >= PSX_PATCH_MEM_SIZE
         || bytes > PSX_PATCH_MEM_SIZE - offset)
      return NULL;
   return PatchMem->data8 + offset;
}

static void pm_terrain_corner(void *user, uint32_t address, uint32_t value,
      int32_t x, int32_t y, int32_t z)
{
   (void)user;
   PGXP_StoreVertex(address, x / 65536.f, y / 65536.f, (float)z, value);
}

/* ---- PATCH_MANAGER_FACES_PORT: a model's faces drawn on the host
 * (patch_manager_faces.c) */

static uint8_t *pm_faces_lend(void *user, uint32_t address, uint32_t bytes)
{
   const uint32_t a = address & 0x1FFFFFFFu;
   (void)user;
   if (address - 0x80000000u >= 0x20000000u && address >= 0x20000000u)
      return NULL;
   if (a < MainRAM->size && bytes <= MainRAM->size - a)
      return MainRAM->data8 + a;
   if (PATCH_MEM_HAS(a) && bytes <= PSX_PATCH_MEM_SIZE - PATCH_MEM_OFFSET(a))
      return PatchMem->data8 + PATCH_MEM_OFFSET(a);
   return NULL;
}

static void pm_faces_write(void *user, uint32_t address)
{
   (void)user;
   if ((address & 0x1FFFFFFFu) < PSX_RAM_WINDOW_SIZE)
      CPU_KeepRAMWrite(address & PSX_RAMMask());
}

/* PGXP's own tracking of memory follows the values as it does for the
 * game's code: mfc2 $t0+corner, $reg, then sw of that, or swc2 */
static void pm_faces_moved(void *user, unsigned corner, unsigned reg,
      uint32_t value)
{
   (void)user;
   PGXP_GTE_MFC2(0x48000000u | ((8u + corner) << 16) | (reg << 11),
         value, value);
}

static void pm_faces_stored(void *user, unsigned from, uint32_t address,
      uint32_t value)
{
   (void)user;
   if (from < 4)
      PGXP_CPU_SW(0xAC000000u | ((8u + from) << 16), value, address);
   else if (from < PM_FACES_NONE)
      PGXP_GTE_SWC2(0xE8000000u | ((from - PM_FACES_REG) << 16), value,
            address);
   else
      PGXP_InvalidateMem(address);
}

/* and a corner placed once for its faces is as both of those leave it */
static void pm_faces_corner(void *user, unsigned nth, uint32_t address,
      const gte_place_t *place, uint32_t count)
{
   (void)user;
   PGXP_PlaceVertex(address, address ? 0 : 8u + nth, place->precise,
         place->xy, PGXP_VertexPushCount() + count);
}

static void pm_faces_counted(void *user, uint32_t corners)
{
   (void)user;
   PGXP_CountVertices(corners);
}

static void PatchManagerFaces(uint32_t address)
{
   pm_faces_mem_t m;
   const uint32_t modes = PGXP_GetModes();
   /* (what PGXP makes of the processor's own work is not made here) */
   if (!MainRAM || (modes & PGXP_MODE_CPU))
      return;
   m.lend   = pm_faces_lend;
   m.write  = pm_faces_write;
   m.moved  = (modes & PGXP_MODE_MEMORY) ? pm_faces_moved : NULL;
   m.stored = (modes & PGXP_MODE_MEMORY) ? pm_faces_stored : NULL;
   m.user   = NULL;
   /* A corner may be placed once where PGXP has it in memory alone: its
    * vertex cache has the last of each place on the screen, its own NCLIP
    * the GTE's, and Geometry Correction's pictures every one */
   m.whole  = modes && (!(modes & PGXP_MODE_MEMORY)
         || (modes & (PGXP_VERTEX_CACHE | PGXP_NCLIP_IMPL)));
   m.corner  = m.stored && !m.whole ? pm_faces_corner : NULL;
   m.counted = m.corner ? pm_faces_counted : NULL;
   pm_faces_run(&m, address);
}

static void PatchManagerTerrain(uint32_t address)
{
   pm_terrain_mem_t m;
   pm_terrain_gte_t g;
   unsigned i;
   if (!MainRAM || !pm_disc_image())
      return;
   m.read32  = pm_chain_read32;
   m.write32 = pm_chain_write32;
   m.corner  = PGXP_GetModes() ? pm_terrain_corner : NULL;
   m.disc    = pm_terrain_disc;
   m.lend    = pm_terrain_lend;
   m.user    = NULL;
   g.ofx     = (int32_t)GTE_ReadCR(24);
   g.ofy     = (int32_t)GTE_ReadCR(25);
   g.h       = GTE_ReadCR(26) & 0xFFFFu;
   g.aspect  = GTE_ScreenAspect();
   if (!g.aspect)
      g.aspect = 0x10000;
   for (i = 0; i < 9; i++)
   {
      g.light[i]  = (int16_t)(GTE_ReadCR(8 + i / 2) >> ((i & 1) * 16));
      g.colour[i] = (int16_t)(GTE_ReadCR(16 + i / 2) >> ((i & 1) * 16));
   }
   for (i = 0; i < 3; i++)
      g.back[i] = (int32_t)GTE_ReadCR(13 + i);
   pm_terrain_run(&m, &g, address);
}

void MDFN_FASTCALL PSX_MemWrite32(int32_t timestamp, uint32_t A, uint32_t V)
{
   if(A < PSX_RAM_WINDOW_SIZE)                       { MASMEM_WriteU32(MainRAM, A & PSX_RAMMask(), V); return; }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))   return;
   /* Patch memory (PSX_MemRead8): a store there runs no events from free
    * code, the game's own run those due */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(timestamp);
      MASMEM_WriteU32(PatchMem, PATCH_MEM_OFFSET(A), V);
      return;
   }
   /* PATCH_MANAGER_CHAIN_PORT: memory work alone, which runs no events
    * (as a store to patch memory runs none) */
   if(A == PATCH_MANAGER_CHAIN_PORT)
   {
      if (patch_manager_game())
         PatchManagerChain(V);
      return;
   }
   if(A == PATCH_MANAGER_TERRAIN_PORT)
   {
      if (patch_manager_game())
         PatchManagerTerrain(V);
      return;
   }
   if(A == PATCH_MANAGER_FACES_PORT)
   {
      if (patch_manager_game())
         PatchManagerFaces(V);
      return;
   }
   if(timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
      PSX_EventHandler(timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801C00 && A <= 0x1F801FFF){ PSX_SoundTo(timestamp); PSX_SoundWrite(timestamp, A | 0, V); PSX_SoundWrite(timestamp, A | 2, V >> 16); return; }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ PS_CDC_Write(PSX_CDC, timestamp, A & 0x3, V); return; }
      if(A >= 0x1F801810 && A <= 0x1F801817){ GPU_Write(timestamp, A, V); return; }
      if(A >= 0x1F801820 && A <= 0x1F801827){ MDEC_Write(timestamp, A, V); return; }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; V <<= (A & 3) * 8; SysControl.Regs[index] = V & SysControl_Mask[index]; return; }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ FrontIO_Write(PSX_FIO, timestamp, A, V); return; }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ SIO_Write(timestamp, A, V); return; }
      /* A patch's code waiting for an interrupt: see PATCH_MANAGER_IDLE_PORT */
      if(A == PATCH_MANAGER_IDLE_PORT)
      {
         if (patch_manager_game())
         {
            /* (it may be a line that is waited for) */
            GPU_SeeLineEnd();
            CPU_Idle();
         }
         return;
      }
      if(A >= 0x1F801070 && A <= 0x1F801077){ IRQ_Write(A, V); return; }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ PSX_SoundDMAWrite(timestamp, A); DMA_Write(timestamp, A, V); return; }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ GPU_Unlazy(); TIMER_Write(timestamp, A, V); return; }
      /* (after every device, whose writes it then costs nothing) */
      if(A == PATCH_MANAGER_FREE_PORT){ if (patch_manager_game()) CPU_FreeSection(V > 3 ? 1 : V, timestamp); return; }
      if(A == PATCH_MANAGER_LATER_PORT){ if (patch_manager_game()) CPU_Later(V); return; }
      if(A == PATCH_MANAGER_PICTURE_PORT){ if (patch_manager_game()) GPU_Picture(V); return; }
      if(A == PATCH_MANAGER_GEOMETRY_PORT){ if (patch_manager_game()) PGXP_PictureBegin(); return; }
      if(A == PATCH_MANAGER_GEOMETRY_SCALE_PORT){ if (patch_manager_game()) PGXP_PictureScale(V); return; }
      if(A == PATCH_MANAGER_READ_PORT){ if (patch_manager_game()) PatchManagerImageRead(V); return; }
      if(A == PATCH_MANAGER_SPU_PORT){ if (patch_manager_game()) PatchManagerSpuWrite(timestamp, V); return; }
      if(A == PATCH_MANAGER_UNPACK_PORT){ if (patch_manager_game()) PatchManagerUnpack(V); return; }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)   return;
   if(A == 0xFFFE0130)                      CPU_SetBIU(PSX_CPU, V);
}

/* What PSX_MemRead8 to 32 add to the time on the way to the device a
 * read of bytes bytes (3 for 24 bits) at A is of: free code, whose time
 * stands still, reads so much before its time (cpu.c), and no device is
 * brought past it */
int32_t PSX_ReadCost(uint32_t A, unsigned bytes)
{
   int32_t cost = (int32_t)DMACycleSteal;

   if(A >= 0x1F801C00 && A <= 0x1F801FFF)
      cost += bytes == 4 ? 36 : 16;
   else if(A >= 0x1f801800 && A <= 0x1f80180F)
      cost += bytes == 1 ? 6 : bytes == 2 ? 12 : 24;
   else if(   (A >= 0x1F801810 && A <= 0x1F801827)
           || (A >= 0x1F801000 && A <= 0x1F801023)
           || (A >= 0x1F801040 && A <= 0x1F80105F)
           || (A >= 0x1F801070 && A <= 0x1F801077)
           || (A >= 0x1F801080 && A <= 0x1F80113F))
      cost += 1;
   return cost;
}

/* PSX_MemRead{8,16,24,32}: signatures take int32_t *timestamp;
 * cpu.c calls these from its ReadMemory_uN helpers. */
/* The CD-ROM's bus is 8 bits wide, and does not go on to the next register
 * (bit 13 of its delay): a wider read is that of one several times over
 * (ps1-tests, cpu/io-access-bitwidth) */
static uint32_t PSX_CDReadWide(const int32_t timestamp, uint32_t A, unsigned bytes)
{
   uint32_t ret = 0;
   unsigned i;
   for (i = 0; i < bytes; i++)
      ret |= (uint32_t)PS_CDC_Read(PSX_CDC, timestamp, A) << (i * 8);
   return ret;
}

uint8_t MDFN_FASTCALL PSX_MemRead8(int32_t *timestamp, uint32_t A)
{
   uint32_t V = 0;
   *timestamp += DMACycleSteal;
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if (!psx_gte_overclock)
         *timestamp += 3;
      return MASMEM_ReadU8(MainRAM, A & PSX_RAMMask());
   }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
      return MASMEM_ReadU8(BIOSROM, A & bios_addr_mask);
   /* Patch memory, past everything a console answers at. A load there
    * takes no time and runs no events: free code's time stands still, and
    * the events due at it are run where the game's code next is. The
    * game's own loads there (patch_manager.h) run the events due, as on a
    * console, which answers 0 there at no cost */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && *timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(*timestamp);
      return MASMEM_ReadU8(PatchMem, PATCH_MEM_OFFSET(A));
   }
   /* (the interrupts, which games wait on, are no reason to run the events
    * the processor goes past: none of those makes one) */
   if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time
         && ((A & ~7U) != 0x1F801070 || *timestamp >= first_real_ts))
      PSX_EventHandler(*timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801070 && A <= 0x1F801077){ (*timestamp)++;   return IRQ_Read(A); }
      if(A >= 0x1F801810 && A <= 0x1F801817){ (*timestamp)++;   return GPU_Read(*timestamp, A); }
      if(A >= 0x1F801C00 && A <= 0x1F801FFF)
      {
         *timestamp += 16;
         if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
            PSX_EventHandler(*timestamp);
         PSX_SoundTo(*timestamp);
         return SPU_Read(*timestamp, A & ~1);
      }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ *timestamp += 6;  return PS_CDC_Read(PSX_CDC, *timestamp, A & 0x3); }
      if(A >= 0x1F801820 && A <= 0x1F801827){ (*timestamp)++;   return MDEC_Read(timestamp, A); }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; (*timestamp)++; V = SysControl.Regs[index] | SysControl_OR[index]; return V >> ((A & 3) * 8); }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ (*timestamp)++;   return FrontIO_Read(PSX_FIO, *timestamp, A); }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ (*timestamp)++;   return SIO_Read(*timestamp, A); }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ (*timestamp)++;   return DMA_Read(*timestamp, A); }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ (*timestamp)++;   return TIMER_Read(*timestamp, A); }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)
   {
      V = ~0U; /* A game this affects:  Tetris with Cardcaptor Sakura */
      if(PIOMem)
      {
         if((A & 0x7FFFFF) < 65536)
            V = MASMEM_ReadU8(PIOMem, A & 0x7FFFFF);
         else if((A & 0x7FFFFF) < (65536 + TextMem_size))
            V = TextMem[(A & 0x7FFFFF) - 65536];
      }
      return V;
   }
   if(A == 0xFFFE0130)
      return CPU_GetBIU(PSX_CPU);
   return 0;
}

uint16_t MDFN_FASTCALL PSX_MemRead16(int32_t *timestamp, uint32_t A)
{
   uint32_t V = 0;
   *timestamp += DMACycleSteal;
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if (!psx_gte_overclock)
         *timestamp += 3;
      return MASMEM_ReadU16(MainRAM, A & PSX_RAMMask());
   }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
      return MASMEM_ReadU16(BIOSROM, A & bios_addr_mask);
   /* Patch memory, past everything a console answers at. A load there
    * takes no time and runs no events: free code's time stands still, and
    * the events due at it are run where the game's code next is. The
    * game's own loads there (patch_manager.h) run the events due, as on a
    * console, which answers 0 there at no cost */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && *timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(*timestamp);
      return MASMEM_ReadU16(PatchMem, PATCH_MEM_OFFSET(A));
   }
   /* (the interrupts, which games wait on, are no reason to run the events
    * the processor goes past: none of those makes one) */
   if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time
         && ((A & ~7U) != 0x1F801070 || *timestamp >= first_real_ts))
      PSX_EventHandler(*timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801070 && A <= 0x1F801077){ (*timestamp)++;   return IRQ_Read(A); }
      if(A >= 0x1F801810 && A <= 0x1F801817){ (*timestamp)++;   return GPU_Read(*timestamp, A); }
      if(A >= 0x1F801C00 && A <= 0x1F801FFF)
      {
         *timestamp += 16;
         if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
            PSX_EventHandler(*timestamp);
         PSX_SoundTo(*timestamp);
         return SPU_Read(*timestamp, A & ~1);
      }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ *timestamp += 12; return PSX_CDReadWide(*timestamp, A & 0x3, 2); }
      if(A >= 0x1F801820 && A <= 0x1F801827){ (*timestamp)++;   return MDEC_Read(timestamp, A); }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; (*timestamp)++; V = SysControl.Regs[index] | SysControl_OR[index]; return V >> ((A & 3) * 8); }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ (*timestamp)++;   return FrontIO_Read(PSX_FIO, *timestamp, A); }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ (*timestamp)++;   return SIO_Read(*timestamp, A); }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ (*timestamp)++;   return DMA_Read(*timestamp, A); }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ (*timestamp)++;   return TIMER_Read(*timestamp, A); }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)
   {
      V = ~0U;
      if(PIOMem)
      {
         if((A & 0x7FFFFF) < 65536)
            V = MASMEM_ReadU16(PIOMem, A & 0x7FFFFF);
         else if((A & 0x7FFFFF) < (65536 + TextMem_size))
         {
            const uint8_t *_p = &TextMem[(A & 0x7FFFFF) - 65536];
            uint16_t _v;
#ifdef MSB_FIRST
            _v = (uint16_t)_p[0] | ((uint16_t)_p[1] << 8);
#else
            memcpy(&_v, _p, 2);
#endif
            V = _v;
         }
      }
      return V;
   }
   if(A == 0xFFFE0130)
      return CPU_GetBIU(PSX_CPU);
   return 0;
}

uint32_t MDFN_FASTCALL PSX_MemRead24(int32_t *timestamp, uint32_t A)
{
   uint32_t V = 0;
   *timestamp += DMACycleSteal;
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if (!psx_gte_overclock)
         *timestamp += 3;
      return MASMEM_ReadU24(MainRAM, A & PSX_RAMMask());
   }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
      return MASMEM_ReadU24(BIOSROM, A & bios_addr_mask);
   /* Patch memory, past everything a console answers at. A load there
    * takes no time and runs no events: free code's time stands still, and
    * the events due at it are run where the game's code next is. The
    * game's own loads there (patch_manager.h) run the events due, as on a
    * console, which answers 0 there at no cost */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && *timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(*timestamp);
      return MASMEM_ReadU24(PatchMem, PATCH_MEM_OFFSET(A));
   }
   /* (the interrupts, which games wait on, are no reason to run the events
    * the processor goes past: none of those makes one) */
   if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time
         && ((A & ~7U) != 0x1F801070 || *timestamp >= first_real_ts))
      PSX_EventHandler(*timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801070 && A <= 0x1F801077){ (*timestamp)++;   return IRQ_Read(A); }
      if(A >= 0x1F801810 && A <= 0x1F801817){ (*timestamp)++;   return GPU_Read(*timestamp, A); }
      if(A >= 0x1F801C00 && A <= 0x1F801FFF)
      {
         *timestamp += 16;
         if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
            PSX_EventHandler(*timestamp);
         PSX_SoundTo(*timestamp);
         return SPU_Read(*timestamp, A & ~1);
      }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ *timestamp += 24; return PSX_CDReadWide(*timestamp, A & 0x3, 4); }
      if(A >= 0x1F801820 && A <= 0x1F801827){ (*timestamp)++;   return MDEC_Read(timestamp, A); }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; (*timestamp)++; V = SysControl.Regs[index] | SysControl_OR[index]; return V >> ((A & 3) * 8); }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ (*timestamp)++;   return FrontIO_Read(PSX_FIO, *timestamp, A); }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ (*timestamp)++;   return SIO_Read(*timestamp, A); }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ (*timestamp)++;   return DMA_Read(*timestamp, A); }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ (*timestamp)++;   return TIMER_Read(*timestamp, A); }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)
   {
      V = ~0U;
      if(PIOMem)
      {
         if((A & 0x7FFFFF) < 65536)
            V = MASMEM_ReadU24(PIOMem, A & 0x7FFFFF);
         else if((A & 0x7FFFFF) < (65536 + TextMem_size))
         {
            const uint8_t *_p = &TextMem[(A & 0x7FFFFF) - 65536];
            V = ((uint32_t)_p[0]) | ((uint32_t)_p[1] << 8) | ((uint32_t)_p[2] << 16);
         }
      }
      return V;
   }
   if(A == 0xFFFE0130)
      return CPU_GetBIU(PSX_CPU);
   return 0;
}

uint32_t MDFN_FASTCALL PSX_MemRead32(int32_t *timestamp, uint32_t A)
{
   uint32_t V = 0;
   *timestamp += DMACycleSteal;
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if (!psx_gte_overclock)
         *timestamp += 3;
      return MASMEM_ReadU32(MainRAM, A & PSX_RAMMask());
   }
   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
      return MASMEM_ReadU32(BIOSROM, A & bios_addr_mask);
   /* Patch memory, past everything a console answers at. A load there
    * takes no time and runs no events: free code's time stands still, and
    * the events due at it are run where the game's code next is. The
    * game's own loads there (patch_manager.h) run the events due, as on a
    * console, which answers 0 there at no cost */
   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(!CPU_InFree() && *timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
         PSX_EventHandler(*timestamp);
      return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(A));
   }
   /* (the interrupts, which games wait on, are no reason to run the events
    * the processor goes past: none of those makes one) */
   if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time
         && ((A & ~7U) != 0x1F801070 || *timestamp >= first_real_ts))
      PSX_EventHandler(*timestamp);
   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801070 && A <= 0x1F801077){ (*timestamp)++;   return IRQ_Read(A); }
      if(A >= 0x1F801810 && A <= 0x1F801817){ (*timestamp)++;   return GPU_Read(*timestamp, A); }
      if(A >= 0x1F801C00 && A <= 0x1F801FFF)
      {
         *timestamp += 36;
         if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
            PSX_EventHandler(*timestamp);
         PSX_SoundTo(*timestamp);
         return SPU_Read(*timestamp, A) | (SPU_Read(*timestamp, A | 2) << 16);
      }
      if(A >= 0x1f801800 && A <= 0x1f80180F){ *timestamp += 24; return PSX_CDReadWide(*timestamp, A & 0x3, 4); }
      if(A >= 0x1F801820 && A <= 0x1F801827){ (*timestamp)++;   return MDEC_Read(timestamp, A); }
      if(A >= 0x1F801000 && A <= 0x1F801023){ unsigned index = (A & 0x1F) >> 2; (*timestamp)++; V = SysControl.Regs[index] | SysControl_OR[index]; return V >> ((A & 3) * 8); }
      if(A >= 0x1F801040 && A <= 0x1F80104F){ (*timestamp)++;   return FrontIO_Read(PSX_FIO, *timestamp, A); }
      if(A >= 0x1F801050 && A <= 0x1F80105F){ (*timestamp)++;   return SIO_Read(*timestamp, A); }
      if(A >= 0x1F801080 && A <= 0x1F8010FF){ (*timestamp)++;   return DMA_Read(*timestamp, A); }
      if(A >= 0x1F801100 && A <= 0x1F80113F){ (*timestamp)++;   return TIMER_Read(*timestamp, A); }
      /* (after every device, whose reads it then costs nothing) */
      if(A == PATCH_MANAGER_PICTURE_PORT && patch_manager_game()) return GPU_PictureRead();
      if((A == PATCH_MANAGER_READ_PORT || A == PATCH_MANAGER_SPU_PORT)
            && patch_manager_game()) return pm_read_disc() ? 1u : 0u;
      if(A == PATCH_MANAGER_UNPACK_PORT && patch_manager_game()) return pm_unpack_formats();
      if(A == PATCH_MANAGER_CHAIN_PORT && patch_manager_game()) return pm_chain_ops();
      if(A == PATCH_MANAGER_TERRAIN_PORT && patch_manager_game()) return pm_disc_image() ? pm_terrain_ops() : 0u;
      /* (the GPU brought to now first, so its scanline is this one) */
      if(A == PATCH_MANAGER_PICTURE_PHASE_PORT && patch_manager_game())
      {
         if(*timestamp >= events[PSX_EVENT__SYNFIRST].next->event_time)
            PSX_EventHandler(*timestamp);
         return GPU_PicturePhase();
      }
   }
   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)
   {
      V = ~0U;
      if(PIOMem)
      {
         if((A & 0x7FFFFF) < 65536)
            V = MASMEM_ReadU32(PIOMem, A & 0x7FFFFF);
         else if((A & 0x7FFFFF) < (65536 + TextMem_size))
         {
            const uint8_t *_p = &TextMem[(A & 0x7FFFFF) - 65536];
            uint32_t _v;
#ifdef MSB_FIRST
            _v = (uint32_t)_p[0] | ((uint32_t)_p[1] << 8) | ((uint32_t)_p[2] << 16) | ((uint32_t)_p[3] << 24);
#else
            memcpy(&_v, _p, 4);
#endif
            V = _v;
         }
      }
      return V;
   }
   if(A == 0xFFFE0130)
      return CPU_GetBIU(PSX_CPU);
   return 0;
}

static INLINE uint32_t MemPeek(int32_t timestamp, uint32_t A, unsigned size, bool access24)
{
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if(access24)
         return(MASMEM_ReadU24(MainRAM, A & PSX_RAMMask()));
      if (size == 4)
         return MASMEM_ReadU32(MainRAM, A & PSX_RAMMask());
      if (size == 2)
         return MASMEM_ReadU16(MainRAM, A & PSX_RAMMask());
      return MASMEM_ReadU8(MainRAM, A & PSX_RAMMask());
   }

   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(access24)
         return MASMEM_ReadU24(PatchMem, PATCH_MEM_OFFSET(A));
      if (size == 4)
         return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(A));
      if (size == 2)
         return MASMEM_ReadU16(PatchMem, PATCH_MEM_OFFSET(A));
      return MASMEM_ReadU8(PatchMem, PATCH_MEM_OFFSET(A));
   }

   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
   {
      if(access24)
         return(MASMEM_ReadU24(BIOSROM, A & bios_addr_mask));
      if (size == 4)
         return MASMEM_ReadU32(BIOSROM, A & bios_addr_mask);
      if (size == 2)
         return MASMEM_ReadU16(BIOSROM, A & bios_addr_mask);
      return MASMEM_ReadU8(BIOSROM, A & bios_addr_mask);
   }

   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801000 && A <= 0x1F801023)
      {
         unsigned index = (A & 0x1F) >> 2;
         return((SysControl.Regs[index] | SysControl_OR[index]) >> ((A & 3) * 8));
      }
   }


   if(A >= 0x1F000000 && A <= 0x1F7FFFFF)
   {
      if(PIOMem)
      {
         if((A & 0x7FFFFF) < 65536)
         {
            if(access24)
               return(MASMEM_ReadU24(PIOMem, A & 0x7FFFFF));
            if (size == 4)
               return MASMEM_ReadU32(PIOMem, A & 0x7FFFFF);
            if (size == 2)
               return MASMEM_ReadU16(PIOMem, A & 0x7FFFFF);
            return MASMEM_ReadU8(PIOMem, A & 0x7FFFFF);
         }
         else if((A & 0x7FFFFF) < (65536 + TextMem_size))
         {
            const uint8_t *_p = &TextMem[(A & 0x7FFFFF) - 65536];
            if(access24)
               return ((uint32_t)_p[0])
                    | ((uint32_t)_p[1] << 8)
                    | ((uint32_t)_p[2] << 16);
            else switch(size)
            {
               case 1:
                  return _p[0];
               case 2:
               {
                  uint16_t _v;
#ifdef MSB_FIRST
                  _v = (uint16_t)_p[0] | ((uint16_t)_p[1] << 8);
#else
                  memcpy(&_v, _p, 2);
#endif
                  return _v;
               }
               case 4:
               {
                  uint32_t _v;
#ifdef MSB_FIRST
                  _v = (uint32_t)_p[0] | ((uint32_t)_p[1] << 8) | ((uint32_t)_p[2] << 16) | ((uint32_t)_p[3] << 24);
#else
                  memcpy(&_v, _p, 4);
#endif
                  return _v;
               }
            }
         }
      }
      return(~0U);
   }

   if(A == 0xFFFE0130)
      return CPU_GetBIU(PSX_CPU);

   return(0);
}

uint8_t PSX_MemPeek8(uint32_t A)
{
   return MemPeek(0, A, 1, false);
}

uint32_t PSX_MemPeek32(uint32_t A)
{
   return MemPeek(0, A, 4, false);
}

/* FIXME: Add PSX_Reset() and Reset() so that emulated input devices don't get
 * power-reset on reset-button reset. */
static void PSX_Power(void)
{
   unsigned i;

   PSX_PRNG.x = 123456789;
   PSX_PRNG.y = 987654321;
   PSX_PRNG.z = 43219876;
   PSX_PRNG.c = 6543217;
   PSX_PRNG.lcgo = 0xDEADBEEFCAFEBABEULL;

   cd_warned_slow = false;

   memset(MultiAccessSizeMem_get_data32(MainRAM), 0, MainRAM->size);
   if (PatchMem)
      memset(PatchMem->data8, 0, PSX_PATCH_MEM_SIZE);

   for(i = 0; i < 9; i++)
      SysControl.Regs[i] = 0;

   CPU_Power(PSX_CPU);

   EventReset();

   TIMER_Power();

   memset(psx_overclock_rem, 0, sizeof(psx_overclock_rem));
   DMA_Power();

   FrontIO_Power(PSX_FIO);
   SIO_Power();

   MDEC_Power();
   PS_CDC_Power(PSX_CDC);
   GPU_Power();
   IRQ_Power();

   ForceEventUpdates(0);
   startup_frame_count = 0;
}

static INLINE void MemPoke(int32_t timestamp, uint32_t A, uint32_t V, unsigned size, bool access24)
{
   if(A < PSX_RAM_WINDOW_SIZE)
   {
      if(access24)
         MASMEM_WriteU24(MainRAM, A & PSX_RAMMask(), V);
      else
      {
         if (size == 4)
            MASMEM_WriteU32(MainRAM, A & PSX_RAMMask(), V);
         else if (size == 2)
            MASMEM_WriteU16(MainRAM, A & PSX_RAMMask(), V);
         else
            MASMEM_WriteU8(MainRAM, A & PSX_RAMMask(), V);
      }

      return;
   }

   if((A - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE && PatchMem)
   {
      if(access24)
         MASMEM_WriteU24(PatchMem, PATCH_MEM_OFFSET(A), V);
      else if (size == 4)
         MASMEM_WriteU32(PatchMem, PATCH_MEM_OFFSET(A), V);
      else if (size == 2)
         MASMEM_WriteU16(PatchMem, PATCH_MEM_OFFSET(A), V);
      else
         MASMEM_WriteU8(PatchMem, PATCH_MEM_OFFSET(A), V);
      return;
   }

   if(A >= 0x1FC00000 && A <= (0x1FC00000 + bios_addr_mask))
   {
      if(access24)
         MASMEM_WriteU24(BIOSROM, A & bios_addr_mask, V);
      else
      {
         if (size == 4)
            MASMEM_WriteU32(BIOSROM, A & bios_addr_mask, V);
         else if (size == 2)
            MASMEM_WriteU16(BIOSROM, A & bios_addr_mask, V);
         else
            MASMEM_WriteU8(BIOSROM, A & bios_addr_mask, V);
      }

      return;
   }

   if(A >= 0x1F801000 && A <= 0x1F802FFF)
   {
      if(A >= 0x1F801000 && A <= 0x1F801023)
      {
         unsigned index = (A & 0x1F) >> 2;
         SysControl.Regs[index] = (V << ((A & 3) * 8)) & SysControl_Mask[index];
         return;
      }
   }

   if(A == 0xFFFE0130)
   {
      CPU_SetBIU(PSX_CPU, V);
      return;
   }
}

void PSX_MemPoke8(uint32_t A, uint8_t V)
{
   MemPoke(0, A, V, 1, false);
}

/* Test whether the supplied file looks like a PS-X EXE. The original
 * code returned true unconditionally because both branches returned
 * true - the magic check had no effect. Now we actually require the
 * "PS-X EXE" signature, which is what PSX EXEs have at offset 0. */
static bool TestMagic(const char *name, RFILE *fp, int64_t size)
{
   uint8_t header[8];

   if (size < 0x800)
      return false;

   if (filestream_read(fp, header, 8) != 8)
      return false;

   return (header[0] == 'P') && (header[1] == 'S') && (header[2] == '-') &&
          (header[3] == 'X') && (header[4] == ' ') && (header[5] == 'E') &&
          (header[6] == 'X') && (header[7] == 'E');
}

static const char *CalcDiscSCEx_BySYSTEMCNF(CDIF *c, unsigned *rr,
      char serial[BEETLE_DISC_SERIAL_SIZE])
{
   /* Find SYSTEM.CNF on the disc and pull the PSX serial out of its
    * BOOT= line.
    *
    * Used to go through CDIF_MakeStream + the abstract Stream API.
    * That abstraction is gone; we now talk to CDIF_ReadSector
    * directly, tracking position in whole sectors.  Every read in
    * this function is naturally sector-aligned (PVD scan, root
    * directory walk, SYSTEM.CNF fetch), so a sector-granular cursor
    * is the right primitive here. */
   uint8_t pvd[2048];
   uint8_t dir_sector[2048];   /* one-sector cache for the root dir walk */
   uint32_t rdel, rdel_len;
   uint32_t dir_cursor_sector = 0;   /* LBA of the sector currently in dir_sector */
   uint32_t dir_walked        = 0;   /* bytes of dir walked so far */
   uint32_t dir_off_in_sector = 0;   /* byte offset within dir_sector */
   bool dir_have_sector       = false;
   const char *ret            = NULL;
   unsigned pvd_search_count  = 0;
   uint32_t pvd_sector;

   if (serial)
      serial[0] = '\0';
   if (!c)
      return NULL;

   /* PVD scan: ISO 9660 places volume descriptors starting at LBA 16
    * (0x8000 bytes in).  Read one sector at a time until we find
    * type 0x01 (Primary VD) or hit the 32-sector safety cap. */
   for (pvd_sector = 16; ; pvd_sector++)
   {
      if ((pvd_search_count++) == 32)
      {
         log_cb(RETRO_LOG_ERROR, "PVD search count limit met.\n");
         return NULL;
      }

      if (!CDIF_ReadSector(c, pvd, pvd_sector, 1))
         return NULL;

      if (memcmp(&pvd[1], "CD001", 5))
      {
         log_cb(RETRO_LOG_ERROR, "Not ISO-9660\n");
         return NULL;
      }

      if (pvd[0] == 0xFF)
      {
         log_cb(RETRO_LOG_ERROR, "Missing Primary Volume Descriptor\n");
         return NULL;
      }

      if (pvd[0] == 0x01)
         break;
   }

   /* [156 ... 189], 34 bytes - Root directory record */
#ifdef MSB_FIRST
   rdel     = (uint32_t)pvd[0x9E] | ((uint32_t)pvd[0x9F] << 8) | ((uint32_t)pvd[0xA0] << 16) | ((uint32_t)pvd[0xA1] << 24);
   rdel_len = (uint32_t)pvd[0xA6] | ((uint32_t)pvd[0xA7] << 8) | ((uint32_t)pvd[0xA8] << 16) | ((uint32_t)pvd[0xA9] << 24);
#else
   memcpy(&rdel,     &pvd[0x9E], 4);
   memcpy(&rdel_len, &pvd[0xA6], 4);
#endif

   if (rdel_len >= (1024 * 1024 * 10))  /* Arbitrary sanity check. */
   {
      log_cb(RETRO_LOG_ERROR, "Root directory table too large\n");
      return NULL;
   }

   /* Walk the root directory: each record starts with its own
    * length byte (len_dr), and records never cross sector boundaries
    * (ISO 9660 zero-pads the tail of the sector if the next record
    * wouldn't fit).  We cache one sector at a time and advance to
    * the next when the current cursor would read past the end. */
   while (dir_walked < rdel_len)
   {
      uint8_t  dr[256 + 1];
      uint32_t needed_sector = rdel + (dir_walked / 2048);
      uint32_t off_in_sector = dir_walked % 2048;
      uint8_t  len_dr;
      uint8_t  len_fi;

      if (!dir_have_sector || dir_cursor_sector != needed_sector)
      {
         if (!CDIF_ReadSector(c, dir_sector, needed_sector, 1))
            return NULL;
         dir_cursor_sector = needed_sector;
         dir_have_sector   = true;
      }
      dir_off_in_sector = off_in_sector;

      len_dr = dir_sector[dir_off_in_sector];

      /* Preserve the historical Stream-based walk's break-on-zero
       * behaviour.  ISO 9660 zero-pads the tail of a sector when the
       * next directory record wouldn't fit, but PS1 SYSTEM.CNF is
       * always in the first sector of the root directory in practice,
       * so the loop never had to span sectors. */
      if (!len_dr)
         break;

      /* Cap dr at sizeof(dr)-1 (=256) to be safe.  len_dr counts the
       * header byte itself, so we copy len_dr bytes starting at the
       * len_dr byte. */
      if ((size_t)len_dr > sizeof(dr))
      {
         log_cb(RETRO_LOG_ERROR,
               "Directory record length out of range: %u\n", len_dr);
         return NULL;
      }

      memset(dr, 0, sizeof(dr));
      memcpy(dr, &dir_sector[dir_off_in_sector], len_dr);

      dir_walked += len_dr;
      len_fi      = dr[0x20];

      if (len_fi == 12 && !memcmp(&dr[0x21], "SYSTEM.CNF;1", 12))
      {
         uint32_t file_lba;
         uint8_t  fb[2048 + 1];
         char    *bootpos;
         char    *tmp;

#ifdef MSB_FIRST
         file_lba = (uint32_t)dr[0x02] | ((uint32_t)dr[0x03] << 8) | ((uint32_t)dr[0x04] << 16) | ((uint32_t)dr[0x05] << 24);
#else
         memcpy(&file_lba, &dr[0x02], 4);
#endif

         memset(fb, 0, sizeof(fb));
         if (!CDIF_ReadSector(c, fb, file_lba, 1))
            return NULL;

         /* Find "BOOT" in the SYSTEM.CNF buffer; bail out if missing
          * rather than dereferencing strstr's NULL return. */
         bootpos = strstr((char*)fb, "BOOT");
         if (!bootpos)
            return NULL;
         bootpos += 4;

         while (*bootpos == ' ' || *bootpos == '\t') bootpos++;
         if (*bootpos != '=')
            return NULL;

         bootpos++;
         while (*bootpos == ' ' || *bootpos == '\t') bootpos++;
         bootpos = (char *)beetle_game_database_boot_file(bootpos);
         if (!bootpos)
            return NULL;

         if (serial)
            beetle_game_database_normalize_serial(bootpos,
                  serial);

         if ((tmp = strchr(bootpos, '_'))) *tmp = 0;
         if ((tmp = strchr(bootpos, '.'))) *tmp = 0;
         if ((tmp = strchr(bootpos, ';'))) *tmp = 0;

         if (strlen(bootpos) == 4 && bootpos[0] == 'S' &&
            (bootpos[1] == 'C' || bootpos[1] == 'L' || bootpos[1] == 'I'))
         {
            switch (bootpos[2])
            {
               case 'E':
                  if (rr) *rr = REGION_EU;
                  ret = "SCEE";
                  return ret;

               case 'U':
                  if (rr) *rr = REGION_NA;
                  ret = "SCEA";
                  return ret;

               case 'K':   /* Korea? */
               case 'B':
               case 'P':
                  if (rr) *rr = REGION_JP;
                  ret = "SCEI";
                  return ret;
            }
         }

         /* SYSTEM.CNF found but the BOOT line wasn't a recognized
          * SC/SL/SI serial format; nothing more to find. */
         return NULL;
      }
   }

   return ret;
}

static unsigned CalcDiscSCEx(void)
{
   const char *prev_valid_id = NULL;
   unsigned ret_region       = MDFN_GetSettingI("psx.region_default");

   if (!disc_compatibility_resize(disk_get_num_images()))
      log_cb(RETRO_LOG_ERROR,
            "Failed to allocate disc compatibility metadata.\n");

   if (cdifs_loaded)
   {
      unsigned i;
      for (i = 0; i < cdifs.count; i++)
      {
         uint8_t buf[2048];
         uint8_t fbuf[2048 + 1];
         char serial[BEETLE_DISC_SERIAL_SIZE];
         size_t compatibility_index = CD_IsPBP ?
               (size_t)PBP_LoadedDisc : (size_t)i;
         const char *id;

         if (!cdifs.items[i])
         {
            cdifs.scex_ids[i] = NULL;
            continue;
         }

         id = CalcDiscSCEx_BySYSTEMCNF(cdifs.items[i],
               (i == 0) ? &ret_region : NULL, serial);

         /* no SYSTEM.CNF: a disc the database knows by its volume */
         if (!serial[0] && CDIF_ReadSector(cdifs.items[i], buf, 16, 1))
            beetle_game_database_volume_serial(buf, serial);

         memset(fbuf, 0, sizeof(fbuf));

         if(!id && CDIF_ReadSector(cdifs.items[i], buf, 4, 1) == 0x2)
         {
            unsigned ipos, opos;
            for(ipos = 0, opos = 0; ipos < 0x48; ipos++)
            {
               if(buf[ipos] > 0x20 && buf[ipos] < 0x80)
               {
                  fbuf[opos++] = tolower(buf[ipos]);
               }
            }

            fbuf[opos++] = 0;

            if (strstr((char *)fbuf, "licensedby"))
            {
               if (strstr((char *)fbuf, "america"))
               {
                  id = "SCEA";
                  if(!i)
                     ret_region = REGION_NA;
               }
               else if (strstr((char *)fbuf, "europe"))
               {
                  id = "SCEE";
                  if(!i)
                     ret_region = REGION_EU;
               }
               else if (strstr((char *)fbuf, "japan"))
               {
                  id = "SCEI";
                  if(!i)
                     ret_region = REGION_JP;
               }
               else if (strstr((char *)fbuf, "sonycomputerentertainmentinc."))
               {
                  id = "SCEI";
                  if(!i)
                     ret_region = REGION_JP;
               }
               else  /* Failure case */
               {
                  if (prev_valid_id)
                     id = prev_valid_id;
                  else
                  {
                     switch(ret_region)   /* Less than correct, but it cant be helped. */
                     {
                        case REGION_JP:
                           id = "SCEI";
                           break;

                        case REGION_NA:
                           id = "SCEA";
                           break;

                        case REGION_EU:
                           id = "SCEE";
                           break;
                     }
                  }
               }
            }
         }

         if (id)
            prev_valid_id = id;

         cdifs.scex_ids[i] = id;
         disc_compatibility_set(compatibility_index, serial);
      }
   }

   return ret_region;
}

static void SetDiscWrapper(const bool CD_TrayOpen) {
   CDIF *cdif = NULL;
   const char *disc_id = NULL;

   if (cdifs_loaded && CD_SelectedDisc >= 0 && !CD_TrayOpen) {
      /* Only allow one pbp file to be loaded (at index 0). */
      if (CD_IsPBP) {
         if (cdifs.count > 0)
         {
            cdif    = cdifs.items   [0];
            disc_id = cdifs.scex_ids[0];
         }
      } else {
         size_t idx = (size_t)CD_SelectedDisc;
         if (idx < cdifs.count)
         {
            cdif    = cdifs.items   [idx];
            disc_id = cdifs.scex_ids[idx];
         }
      }
   }

   if (PSX_CDC)
      PS_CDC_SetDisc(PSX_CDC, CD_TrayOpen, cdif, disc_id);

   if (!CD_TrayOpen)
      refresh_selected_disc_compatibility();
}

#define SCRATCH_SIZE 0x400
#define PIO_SIZE     65536

#if defined(HAVE_LIGHTREC) && !defined(HAVE_SWITCH_CODE)
/* Address-space strategy: reserve, then carve.
 *
 * The direct-mapped PSX address space needs several host mappings at exact,
 * related addresses (RAM plus its mirrors, the code buffer, the scratchpad,
 * the BIOS). Each candidate io_base is claimed in two phases:
 *
 * 1. Reserve every required block with a hinted, non-FIXED PROT_NONE
 *    mapping and verify the kernel honored the hint; if it did not, release
 *    the misplaced block and move to the next candidate. A hinted mmap
 *    never disturbs existing mappings, so probing is side-effect free.
 * 2. Carve the real mappings with MAP_FIXED strictly inside the blocks
 *    reserved in phase 1. Replacing a range this process owns and that is
 *    fully mapped is safe on every mmap implementation: it cannot unmap
 *    foreign memory, and XNU processes running with virtual-memory guards
 *    raise no EXC_GUARD (GUARD_TYPE_VIRT_MEMORY / kGUARD_EXC_DEALLOC_GAP)
 *    because the replaced range contains no gap.
 *
 * The reservation makes the claim atomic: once phase 1 succeeds nothing
 * else can allocate inside the range, so phase 2 cannot lose a race. Only
 * baseline POSIX semantics are required - MAP_FIXED_NOREPLACE (Linux 4.17+,
 * absent on XNU and the BSDs) is unnecessary, and destructive MAP_FIXED
 * probing at unowned addresses is never performed. */
#ifndef MFD_HUGETLB
#define MFD_HUGETLB 0x0004
#endif
#ifndef MAP_HUGETLB
/* don't try to map as hugetlb if not defined */
#define MAP_HUGETLB 0
#endif
#ifndef MAP_HUGE_SHIFT
/* MAP_HUGE_SHIFT is a newer addition than MAP_HUGETLB and may be missing on
   older kernel headers (e.g. some webOS toolchains). 26 is the kernel ABI
   value; only used when MAP_HUGETLB is real and hugetlb is requested. */
#define MAP_HUGE_SHIFT 26
#endif

#if __MACOS__
#define min_io_base MACOS_VM_BASE
#else
#define min_io_base 0x00000000
#endif

/* Try a few low address base */
#define max_io_base_32	0x90000000
#define inc_io_base_32	0x10000000
#define start_i_32	0

/* Some platforms might need higher address base for mmap to work */
#if UINTPTR_MAX == UINT64_MAX
#define max_io_base_64	0x900000000
#define inc_io_base_64	0x100000000
#define start_i_64	1
#endif

#ifdef HAVE_WIN_SHM
/* MapViewOfFileEx requires fd and offset in all cases, as the MAP_ANONYMOUS equivalent
 is mapping from INVALID_FILE_HANDLE memfd with offset */
#define MAP(addr, size, fd, offset) \
	MapViewOfFileEx(fd, FILE_MAP_ALL_ACCESS, 0, offset, size, addr)
#define MAP_SHM(addr,size,fd,offset)\
	MAP(addr,size,fd,offset)
#define MAP_CODE(addr,size,fd,offset)\
	MapViewOfFileEx(fd, FILE_MAP_ALL_ACCESS|FILE_MAP_EXECUTE, 0, offset, size, addr)
#define UNMAP(addr, size) UnmapViewOfFile(addr)
/* MapViewOfFileEx at an explicit base address fails cleanly when the range
   is busy instead of replacing it, so probing is already non-destructive
   and no separate reservation phase is needed. */
#define RESERVE(addr, size) (addr)
#define UNRESERVE(addr, size) ((void)0)
#define HAVE_RESERVATION 0
#define MFAILED NULL
#define NUM_MEM 4
#define MEMFDTYPE HANDLE
#elif defined(HAVE_SHM) || defined(HAVE_ASHMEM)

static void * mmap_huge(void *addr, size_t length, int prot, int flags,
			int fd, off_t offset)
{
	void *map = MAP_FAILED;

#if MAP_HUGETLB
	if (hugetlb && length >= 0x200000) {
		map = mmap(addr, length, prot,
			   flags | MAP_HUGETLB | (21 << MAP_HUGE_SHIFT),
			   fd, offset);
		if (map != MAP_FAILED)
			log_cb(RETRO_LOG_DEBUG, "Hugetlb mmap to address 0x%lx succeeded\n", (uintptr_t) addr);
	}
	else
#endif
	{
		map = mmap(addr, length, prot, flags, fd, offset);
		if (map != MAP_FAILED) {
			log_cb(RETRO_LOG_DEBUG, "Regular mmap to address 0x%lx succeeded\n", (uintptr_t) addr);
#ifdef MADV_HUGEPAGE
			madvise(map, length, MADV_HUGEPAGE);
#endif
		}
	}

	return map;
}

#ifndef MAP_NORESERVE
/* No-op where absent (Darwin defines it as a Sun-compat no-op already);
   PROT_NONE reservations carry no commit charge regardless. */
#define MAP_NORESERVE 0
#endif

/* Phase 1: hinted, non-destructive block reservation. */
#define RESERVE(addr, size) \
	mmap(addr, size, PROT_NONE, \
	MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0)
#define UNRESERVE(addr, size) munmap(addr, size)
#define HAVE_RESERVATION 1

/* Phase 2: MAP_FIXED is legal here only because the target range was
   reserved above and is therefore owned by us and fully mapped. */
/* mmap with MAP_ANONYMOUS can ignore fd and offset */
#define MAP(addr,size,fd,offset)\
	mmap(addr,size, PROT_READ | PROT_WRITE, \
	MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0)
#define MAP_SHM(addr, size, fd, offset) \
	mmap_huge(addr,size, PROT_READ | PROT_WRITE, \
	MAP_SHARED | MAP_FIXED, fd, offset)
#define MAP_CODE(addr, size, fd, offset) \
	mmap(addr,size, PROT_EXEC | PROT_READ | PROT_WRITE, \
	MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0)
#define UNMAP(addr, size) munmap(addr, size)
#define MFAILED MAP_FAILED
#define NUM_MEM 4
#define MEMFDTYPE int
#else
#define MAP(addr, size, fd, offset) \
	mmap(addr,size, PROT_READ | PROT_WRITE, \
	MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)
#define MAP_SHM(addr, size, fd, offset) \
	MAP(addr, size, fd, offset)
#define MAP_CODE(addr, size, fd, offset) \
	mmap(addr, size, PROT_EXEC | PROT_READ | PROT_WRITE, \
	MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)
/* Hint-only mappings; misplaced results are rejected by the caller. */
#define RESERVE(addr, size) (addr)
#define UNRESERVE(addr, size) ((void)0)
#define HAVE_RESERVATION 0
#define UNMAP(addr, size) munmap(addr, size)
#define MFAILED MAP_FAILED
#define NUM_MEM 1
#define MEMFDTYPE int
#endif

/* Return the number of RAM views mapped, or zero on failure. */
static int lightrec_try_map(MEMFDTYPE memfd, int i, uintptr_t inc_io_base,
      uintptr_t max_io_base, uint32_t ram_size, int views)
{
	int nmaps;
	uintptr_t io_base;
	size_t mirror_block_size;
	void *bios, *scratch, *map, *res;

	/* RAM, its mirrors and the code buffer form one contiguous block. */
	mirror_block_size = (size_t)views * ram_size;
	if (ENABLE_CODE_BUFFER)
		mirror_block_size += LIGHTREC_CODEBUFFER_SIZE;

	/* Try to map at various io_base addresses*/
	for (; i*inc_io_base <= max_io_base; i++)
	{
		io_base = i*inc_io_base;

		/* Skip base=0: even if the kernel honors a NULL hint (some
		 * permit it when mmap_min_addr is small or inside containers),
		 * psx_mem=NULL is indistinguishable from "no mmap" and would
		 * then be passed to placement-new for MainRAM, leaving
		 * MainRAM->data8 also NULL and breaking retro_get_memory_data
		 * + every direct RAM access. The first usable base is
		 * 0x10000000 or min_io_base, whichever is higher. */
		if(io_base < min_io_base || io_base == 0)
			continue;

		bios = (void *)(io_base + 0x1fc00000);
		scratch = (void *)(io_base + 0x1f800000);

		/* Phase 1: reserve all three blocks at this base. Hinted,
		 * non-FIXED mappings never disturb what the host process has
		 * mapped; a block that lands elsewhere is released and the
		 * base rejected. */
		res = RESERVE((void *)io_base, mirror_block_size);
		if (res == MFAILED)
			continue;
		if (res != (void *)io_base)
		{
			UNRESERVE(res, mirror_block_size);
			continue;
		}

		res = RESERVE(scratch, SCRATCH_SIZE);
		if (res == MFAILED)
			goto err_release_mirrors;
		if (res != scratch)
		{
			UNRESERVE(res, SCRATCH_SIZE);
			goto err_release_mirrors;
		}

		res = RESERVE(bios, BIOS_SIZE);
		if (res == MFAILED)
			goto err_release_scratch;
		if (res != bios)
		{
			UNRESERVE(res, BIOS_SIZE);
			goto err_release_scratch;
		}

		/* Phase 2: carve the real mappings inside our reservations.
		 * From here on MAP_FIXED only ever replaces memory this
		 * process reserved above. */
		for (nmaps = 0; nmaps < views; nmaps++) {
			map = MAP_SHM((void *)(io_base + nmaps * ram_size), ram_size, memfd, 0);
			if (map == MFAILED)
				break;
			else if (map != (void *)(io_base + nmaps * ram_size))
			{
				/* not at expected address, reject it */
				UNMAP(map, ram_size);
				break;
			}
		}

		/* All RAM views mapped at this base. */
		if (nmaps == views)
		{
			psx_mem = (uint8_t *)io_base;

			if (ENABLE_CODE_BUFFER) {
				/* The code buffer sits directly after the RAM
				 * mirrors, inside the reserved block. */
				map = MAP_CODE((void *)(io_base + views * ram_size), LIGHTREC_CODEBUFFER_SIZE, memfd, ram_size);

				if (map == MFAILED)
					goto err_unmap;

				lightrec_codebuffer = (uint8_t *)map;
			}

			map = MAP(bios, BIOS_SIZE, memfd, ram_size+LIGHTREC_CODEBUFFER_SIZE);
			if (map == MFAILED)
				goto err_unmap;

			psx_bios = (uint8_t *)map;

			if (map != bios)
				goto err_unmap;

			map = MAP(scratch, SCRATCH_SIZE, memfd, ram_size+LIGHTREC_CODEBUFFER_SIZE+BIOS_SIZE);
			if (map == MFAILED)
				goto err_unmap;

			psx_scratch = (uint8_t *)map;

			if (map != scratch)
				goto err_unmap;

			return nmaps;
		}

err_unmap:
#if HAVE_RESERVATION
		/* Every piece was carved inside the reserved blocks, so
		 * releasing the blocks whole is exact: each range is fully
		 * mapped (reservation + carvings), leaves no residue and
		 * contains no gap for XNU guard exceptions to trip on. */
		psx_mem = NULL;
		psx_bios = NULL;
		psx_scratch = NULL;
		lightrec_codebuffer = NULL;
		UNRESERVE(bios, BIOS_SIZE);
err_release_scratch:
		UNRESERVE(scratch, SCRATCH_SIZE);
err_release_mirrors:
		UNRESERVE((void *)io_base, mirror_block_size);
#else
		if(lightrec_codebuffer){
			UNMAP(lightrec_codebuffer, LIGHTREC_CODEBUFFER_SIZE);
			lightrec_codebuffer = NULL;
		}

		if(psx_scratch){
			UNMAP(psx_scratch, SCRATCH_SIZE);
			psx_scratch = NULL;
		}

		if(psx_bios){
			UNMAP(psx_bios, BIOS_SIZE);
			psx_bios = NULL;
		}

		/* Clean up any mapped ram or mirrors and try again */
		for (; nmaps > 0; nmaps--)
			UNMAP((void *)(io_base + (nmaps - 1) * ram_size), ram_size);

		psx_mem = NULL;
err_release_scratch:
err_release_mirrors:
		;
#endif
	}

	return 0;
}

/* Return the number of RAM views mapped, or zero on failure. */
static int lightrec_init_mmap(uint32_t ram_size)
{
	int ret = 0;
	int views = ram_size == PSX_RAM_WINDOW_SIZE ? 1 : NUM_MEM;
#ifdef HAVE_ASHMEM
	/* open memfd and set size */
	memfd = open("/dev/ashmem", O_RDWR);

	if (memfd < 0) {
		/* Android 10+ / API 29+ gives EACCES (permission denied) 
                 * opening /dev/ashmem
		 * fallback to ASharedMemory_create available 
                 * since Android 8 / API 26 */
		if (errno == EACCES)
                {
			void *lib;
			int (*create)(const char*, size_t);
			int (*setProt)(int, int);
			char *error1, *error2;

			dlerror();      /* Clear any existing error */
			lib = dlopen("libandroid.so", RTLD_NOW);
			if (!lib)
                        {
				log_cb(RETRO_LOG_ERROR, "Failed to dlopen: %s\n", dlerror());
				return 0;
			}

			*(void **)(&create) = dlsym(lib, "ASharedMemory_create");
			error1 = dlerror();
			*(void **)(&setProt) = dlsym(lib, "ASharedMemory_setProt");
			error2 = dlerror();

			if (!error1)
				memfd = (*create)("lightrec_memfd",ram_size);

			if (memfd < 0)
                        {
				log_cb(RETRO_LOG_ERROR, "Failed to ASharedMemory_create: %s\n",
							(error1) ? error1 : strerror(errno));
				dlclose(lib);
				return 0;
			}

			if (error2 || (((*setProt)(memfd, PROT_READ|PROT_WRITE)) < 0))
				log_cb(RETRO_LOG_ERROR, "Failed to ASharedMemory_setProt: %s\n",
							(error2) ? error2 : strerror(errno));

			dlclose(lib);
		} else {
			log_cb(RETRO_LOG_ERROR, "Failed to create ASHMEM: %s\n", strerror(errno));
			return 0;
		}
	} else {
		ioctl(memfd, ASHMEM_SET_NAME, "lightrec_memfd");
		ioctl(memfd, ASHMEM_SET_SIZE, ram_size);
	}
#endif
#ifdef HAVE_SHM
	const char *shm_name = "/lightrec_memfd_beetle";
	/* Try memfd_create (HUGETLB when requested) first, then fall back to
	   the shm_open path below. Platforms without the syscall (macOS/iOS,
	   older webOS toolchains) skip straight to shm_open. Gating here also
	   avoids the syscall() deprecation warning on macOS. */
#ifdef SYS_memfd_create
	int memfd = syscall(SYS_memfd_create,shm_name,hugetlb?MFD_HUGETLB:0);
#else
	int memfd = -1;
#endif

#ifndef __ANDROID__
	/* Android can build with HAVE_SHM, but doesn't have shm_open/unlink
	   Support platforms with shm_open, but without memfd_create */
	if (memfd < 0)
        {
		memfd = shm_open(shm_name, O_RDWR | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);

		if (memfd < 0 && errno == EEXIST)
                {
			shm_unlink(shm_name);
			memfd = shm_open(shm_name, O_RDWR | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
		}

		/* unlink ASAP to prevent leaving a file in shared memory if we crash */
		shm_unlink(shm_name);
	}
#endif

	if (memfd < 0)
        {
		log_cb(RETRO_LOG_ERROR, "Failed to create SHM: %s\n", strerror(errno));
		return 0;
	}


	if (ftruncate(memfd, ram_size) < 0)
        {
		log_cb(RETRO_LOG_ERROR, "Could not truncate memfd size: %s\n", strerror(errno));
		goto close_return;
	}
#endif
#ifdef HAVE_WIN_SHM
	HANDLE memfd = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, ram_size+LIGHTREC_CODEBUFFER_SIZE+BIOS_SIZE+SCRATCH_SIZE, NULL);

	if (!memfd)
        {
		log_cb(RETRO_LOG_ERROR, "Failed to create WIN_SHM: %s (%d)\n", strerror(errno), GetLastError());
		return 0;
	}
#endif

	/* Try mapping at low address base */
	ret = lightrec_try_map(memfd, start_i_32, inc_io_base_32, max_io_base_32, ram_size, views);

#ifdef max_io_base_64
	/* Try higher base address on 64 bit if first lightrec_try_map failed */
	if (ret != views)
		ret = lightrec_try_map(memfd, start_i_64, inc_io_base_64, max_io_base_64, ram_size, views);
#endif

	/* We have tried all io_base addresses, give warning unless 
         * we are still in hugetlb mode, which will fallback to 
         * non-hugetlb and attempt lightrec_init_mmap() again */
	if (!hugetlb && ret != views)
		log_cb(RETRO_LOG_WARN, "Unable to mmap on any base address, dynarec will be slower numberof mmaps: %d\n",ret);

#ifdef HAVE_SHM
close_return:
	close(memfd);
#endif
#ifdef HAVE_WIN_SHM
	CloseHandle(memfd);
#endif
	return ret;
}

static void lightrec_free_mmap(uint32_t ram_size)
{
	int i;
	for (i = 0; i < psx_mmap; i++)
		UNMAP((void *)((uintptr_t)psx_mem + i * ram_size), ram_size);

	if (lightrec_codebuffer)
		UNMAP(lightrec_codebuffer, LIGHTREC_CODEBUFFER_SIZE);

	UNMAP(psx_bios, BIOS_SIZE);
	UNMAP(psx_scratch, SCRATCH_SIZE);
	psx_mem = NULL;
	psx_bios = NULL;
	psx_scratch = NULL;
	lightrec_codebuffer = NULL;
	psx_mmap = 0;

#ifdef HAVE_ASHMEM
	/* android shared memory is not pinned by mmap, it dies on close */
	close(memfd);
#endif
}
#endif /* HAVE_LIGHTREC && !HAVE_SWITCH_CODE */

#if defined(HAVE_LIGHTREC) && defined(HAVE_SWITCH_CODE)
/* RAM with its mirrors, the scratchpad and the BIOS at the distances the
 * console has them at. The code buffer is not part of it (cpu.c). Returns
 * the number of RAM views mapped, or zero on failure. */
static int lightrec_init_mmap(uint32_t ram_size)
{
   switch_map_part_t parts[SWITCH_MAP_PARTS];
   const int views = PSX_RAM_WINDOW_SIZE / ram_size;
   uint8_t *base;
   int i;

   for (i = 0; i < views; i++)
   {
      parts[i].at     = i * ram_size;
      parts[i].offset = 0;
      parts[i].size   = ram_size;
   }
   parts[i].at     = 0x1f800000;
   parts[i].offset = ram_size + BIOS_SIZE;
   parts[i].size   = SWITCH_MAP_PAGE;
   i++;
   parts[i].at     = 0x1fc00000;
   parts[i].offset = ram_size;
   parts[i].size   = BIOS_SIZE;
   i++;

   base = (uint8_t *)switch_map_make(ram_size + BIOS_SIZE + SWITCH_MAP_PAGE,
         0x1fc00000 + BIOS_SIZE, parts, i);
   if (!base)
   {
      log_cb(RETRO_LOG_WARN, "RAM cannot be mapped with its mirrors, the dynarec will be a little slower\n");
      return 0;
   }

   psx_mem     = base;
   psx_scratch = base + 0x1f800000;
   psx_bios    = base + 0x1fc00000;
   return views;
}

static void lightrec_free_mmap(uint32_t ram_size)
{
   (void)ram_size;
   switch_map_free();
   psx_mem     = NULL;
   psx_bios    = NULL;
   psx_scratch = NULL;
   psx_mmap    = 0;
}
#endif

/* LED interface */
static retro_set_led_state_t led_state_cb = NULL;
static unsigned int retro_led_state[2] = {0};
static void retro_led_interface(void)
{
   /* 0: Power
    * 1: CD */

   unsigned int led_state[2] = {0};
   unsigned int l            = 0;

   led_state[0] = (!Running) ? 1 : 0;
   led_state[1] = (PSX_CDC->DriveStatus > 0) ? 1 : 0;

   for (l = 0; l < sizeof(led_state)/sizeof(led_state[0]); l++)
   {
      if (retro_led_state[l] != led_state[l])
      {
         retro_led_state[l] = led_state[l];
         led_state_cb(l, led_state[l]);
      }
   }
}

static unsigned disk_get_num_images(void)
{
   if(cdifs_loaded)
      return CD_IsPBP ? PBP_PhysicalDiscCount : (unsigned)cdifs.count;
   return 0;
}

static void Cleanup(void)
{
   mc_async_flush_and_stop();
   TextMem_resize(0);
   MDFNMP_Kill();

   if (PSX_CDC)
   {
      PS_CDC_Destroy(PSX_CDC);
      free(PSX_CDC);
   }
   PSX_CDC = NULL;

   SPU_Kill();

   GPU_Destroy();

   if (PSX_CPU)
   {
      CPU_Destroy(PSX_CPU);
      PSX_CPU = NULL;
   }

   if(PSX_FIO)
   {
      FrontIO_Free(PSX_FIO);
      PSX_FIO = NULL;
   }
   input_set_fio(NULL);

#ifdef HAVE_LIGHTREC
#ifdef HAVE_SWITCH_CODE
   switch_code_free();
   lightrec_codebuffer = NULL;
#endif
   if (psx_mmap)
      lightrec_free_mmap(MainRAM->size);
   PSX_FreeExpansion1();
#endif

   MultiAccessSizeMem_Free(MainRAM);
   MultiAccessSizeMem_Free(ScratchRAM);
   MultiAccessSizeMem_Free(BIOSROM);
   MultiAccessSizeMem_Free(PIOMem);
   MainRAM = NULL;
   ScratchRAM = NULL;
   BIOSROM = NULL;
   PIOMem = NULL;

   PGXP_StateEnable(false);
   PGXP_MemorySetRAMSize(PSX_RAM_SIZE_STANDARD);
   psx_main_ram_mask = PSX_RAM_SIZE_STANDARD - 1;

   cdifs_loaded = 0;
}

static void CDInsertEject(void)
{
   CD_TrayOpen = !CD_TrayOpen;

   /* cdifs_loaded is 0 when no game is loaded; individual entries may
    * still be NULL after disk_add_image_index() reserves a slot but
    * before disk_replace_image_index() fills it. */
   if (cdifs_loaded)
   {
      size_t disc;
      for (disc = 0; disc < cdifs.count; disc++)
      {
         CDIF *cdif = cdifs.items[disc];
         if (!cdif)
            continue;
         if (!CDIF_Eject(cdif, CD_TrayOpen))
            CD_TrayOpen = !CD_TrayOpen;
      }
   }

   /* CDIF_Eject selects the requested internal PBP disc when the tray
    * closes. Identify that physical disc before passing its region and
    * compatibility metadata to the emulated CD controller. */
   if (!CD_TrayOpen && CD_IsPBP && CD_SelectedDisc >= 0)
   {
      /* Only re-read the disc when a different internal PBP disc was
       * selected, or when this slot has never been identified. Savestate
       * loads cycle the tray on every load, and re-identifying the same
       * disc there would add PVD/SYSTEM.CNF reads to every rewind and
       * runahead frame. */
      bool identified = (size_t)CD_SelectedDisc < disc_compatibility_count &&
            disc_compatibility[CD_SelectedDisc].identified;

      if (PBP_LoadedDisc != CD_SelectedDisc || !identified)
      {
         PBP_LoadedDisc = CD_SelectedDisc;
         CalcDiscSCEx();
      }
   }

   SetDiscWrapper(CD_TrayOpen);
}



static void CDEject(void)
{
   if (!CD_TrayOpen)
      CDInsertEject();
}

/* The Sony kernels call the shell at 6990h. OpenBIOS moves the call with
 * every build, so it is found by its shape: startShell(7) as
 * "li a0,7; jal startShell", startShell being the function that jumps to
 * the shell at 80030000h. Anything else, or more than one match, leaves
 * the BIOS unpatched. */
static uint32_t find_bios_shell_call(void)
{
   static const char banner[] = "PS-X Realtime Kernel OpenBios";
   const uint8_t *rom         = BIOSROM->data8;
   const uint32_t blen        = sizeof(banner) - 1;
   uint32_t off, site = 0;
   unsigned hits = 0;

   for (off = 0; off + blen <= bios_mapped_size; off++)
      if (rom[off] == 'P' && !memcmp(rom + off, banner, blen))
         break;
   if (off + blen > bios_mapped_size)
      return 0x6990;

   for (off = 0; off + 8 <= bios_mapped_size; off += 4)
   {
      uint32_t jal = MASMEM_ReadU32(BIOSROM, off + 4);
      uint32_t fn, i;
      bool to_shell = false;

      if (MASMEM_ReadU32(BIOSROM, off) != 0x24040007 || (jal >> 26) != 3)
         continue;
      fn = ((jal & 0x03FFFFFF) << 2) - (0xBFC00000 & 0x0FFFFFFF);
      if (fn >= bios_mapped_size)
         continue;
      for (i = 0; i < 64 && fn + i * 4 + 4 <= bios_mapped_size; i++)
      {
         uint32_t op = MASMEM_ReadU32(BIOSROM, fn + i * 4);
         if ((op & 0xFFE0FFFF) == 0x3C008003) /* lui rt,8003h */
            to_shell = true;
         else if (to_shell && (op & 0xFC1FFFFF) == 0x00000008
               && (op >> 21) != 31)           /* jr, not jr ra */
         {
            site = off + 4;
            hits++;
            break;
         }
      }
   }
   if (hits != 1)
   {
      log_cb(RETRO_LOG_WARN, "OpenBIOS: shell call not found; Skip BIOS and EXE loading unavailable\n");
      return 0;
   }
   return site;
}

static bool InitCommon(const bool EmulateMemcards, const bool WantPIOMem)
{
   struct retro_variable ram_option = { BEETLE_OPT(enable_8mb_ram), NULL };
   uint32_t ram_size = PSX_RAM_SIZE_STANDARD;
   uint32_t ma;
   unsigned region, i;
   bool emulate_memcard[8];
   bool emulate_multitap[2];
   int sls, sle;
   RFILE *BIOSFile;
   char biospath[4096];

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &ram_option) &&
         ram_option.value && !strcmp(ram_option.value, "enabled"))
      ram_size = PSX_RAM_WINDOW_SIZE;

   for(i = 0; i < 8; i++)
   {
      char buf[64];
      snprintf(buf, sizeof(buf), "psx.input.port%u.memcard", i + 1);
      emulate_memcard[i] = EmulateMemcards && MDFN_GetSettingB(buf);
   }

   if (!enable_memcard1) {
     emulate_memcard[1] = false;
   }

   emulate_multitap[0] = setting_psx_multitap_port_1;
   emulate_multitap[1] = setting_psx_multitap_port_2;

   cdifs_loaded       = 1;
   CD_TrayOpen        = true;
   CD_SelectedDisc    = -1;

   if (disk_get_num_images())
   {
      CD_TrayOpen     = false;
      CD_SelectedDisc = 0;

      /* Apply the frontend's requested initial disc before identifying
       * compatibility settings. */
      if ((disk_control_ext_info.initial_index > 0) &&
          (disk_control_ext_info.initial_index < disk_get_num_images()) &&
          (disk_control_ext_info.initial_index <
           disk_control_ext_info.image_paths.count) &&
          disk_control_ext_info.initial_path &&
          string_is_equal(
            disk_control_ext_info.image_paths.items[
                  disk_control_ext_info.initial_index],
            disk_control_ext_info.initial_path))
         CD_SelectedDisc = (int)disk_control_ext_info.initial_index;
   }

   region = CalcDiscSCEx();
   select_disc_compatibility();
   apply_compatibility_settings();

   if(!MDFN_GetSettingB("psx.region_autodetect"))
      region = MDFN_GetSettingI("psx.region_default");

   sls = MDFN_GetSettingI((region == REGION_EU) ? "psx.slstartp" : "psx.slstart");
   sle = MDFN_GetSettingI((region == REGION_EU) ? "psx.slendp" : "psx.slend");

   if(sls > sle)
   {
      int tmp = sls;
      sls = sle;
      sle = tmp;
   }

   PSX_CPU = CPU_New();
   SPU_Init();

   if (!GPU_Init(region == REGION_EU, sls, sle, psx_gpu_software_scale))
   {
      log_cb(RETRO_LOG_ERROR,
            "GPU_Init: VRAM allocation failed for %ux scaling\n",
            (unsigned)psx_gpu_software_scale);
      MDFN_Error(0, "GPU_Init failed");
      return false;
   }

   PSX_CDC = (PS_CDC *)calloc(1, sizeof(PS_CDC));
   PS_CDC_Init(PSX_CDC);
   PSX_FIO = FrontIO_New(emulate_memcard, emulate_multitap);
   FrontIO_SetAMCT(PSX_FIO, setting_psx_analog_toggle);
   for(i = 0; i < 2; i++)
   {
      char buf[64];
      snprintf(buf, sizeof(buf), "psx.input.port%u.gun_chairs", i + 1);
      FrontIO_SetCrosshairsColor(PSX_FIO, i, MDFN_GetSettingUI(buf));
   }

   input_set_fio(PSX_FIO);

   switch (psx_gpu_dither_mode)
   {
      case DITHER_NATIVE:
         GPU_set_dither_scale(psx_gpu_software_scale);
         break;
      case DITHER_UPSCALED:
         GPU_set_dither_scale(1);
         break;
      case DITHER_OFF:
         break;
   }

   PS_CDC_SetDisc(PSX_CDC, true, NULL, NULL);

   /* Multi-disk PBP files cause additional complication
    * here, since the first disk is always loaded by default */
   if(CD_IsPBP && (CD_SelectedDisc > 0))
   {
      CDEject();
      CDInsertEject();
   }
   else
      SetDiscWrapper(CD_TrayOpen);

#ifdef HAVE_LIGHTREC
   /* try hugetlb then fallback if mmap fails */
   hugetlb = true;
   psx_mmap = lightrec_init_mmap(ram_size);

#ifndef HAVE_SWITCH_CODE
   if(psx_mmap == 0)
   {
      hugetlb = false;
      psx_mmap = lightrec_init_mmap(ram_size);
   }
#endif

   if(psx_mmap > 0)
   {
      MainRAM = MultiAccessSizeMem_Attach(psx_mem, ram_size);
      ScratchRAM = MultiAccessSizeMem_Attach(psx_scratch, SCRATCH_SIZE);
      BIOSROM = MultiAccessSizeMem_Attach(psx_bios, BIOS_SIZE);
      if (!MainRAM || !ScratchRAM || !BIOSROM)
         lightrec_free_mmap(ram_size);
   }
   else
#endif
   {
      MainRAM = MultiAccessSizeMem_New(ram_size);
      ScratchRAM = MultiAccessSizeMem_New(SCRATCH_SIZE);
      BIOSROM = MultiAccessSizeMem_New(BIOS_SIZE);
   }

   if (WantPIOMem)
      PIOMem = MultiAccessSizeMem_New(PIO_SIZE);

   if (!MainRAM || !ScratchRAM || !BIOSROM || (WantPIOMem && !PIOMem) ||
         !PGXP_MemorySetRAMSize(ram_size))
   {
      MDFN_Error(0, "Could not allocate PlayStation memory");
      return false;
   }
   psx_main_ram_mask = ram_size - 1;

   apply_pgxp_settings();

   for (ma = 0; ma < PSX_RAM_WINDOW_SIZE; ma += ram_size)
   {
      CPU_SetFastMap(PSX_CPU, MainRAM->data8, 0x00000000 + ma, ram_size);
      CPU_SetFastMap(PSX_CPU, MainRAM->data8, 0x80000000 + ma, ram_size);
      CPU_SetFastMap(PSX_CPU, MainRAM->data8, 0xA0000000 + ma, ram_size);
   }

   CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(BIOSROM), 0x1FC00000, bios_mapped_size);
   CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(BIOSROM), 0x9FC00000, bios_mapped_size);
   CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(BIOSROM), 0xBFC00000, bios_mapped_size);

   if(PIOMem)
   {
      CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(PIOMem), 0x1F000000, 65536);
      CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(PIOMem), 0x9F000000, 65536);
      CPU_SetFastMap(PSX_CPU, MultiAccessSizeMem_get_data32(PIOMem), 0xBF000000, 65536);
   }


   MDFNMP_Init();

   if(firmware_is_present(region))
   {
      BIOSFile      = filestream_open(bios_path,
            RETRO_VFS_FILE_ACCESS_READ,
            RETRO_VFS_FILE_ACCESS_HINT_NONE);
   }
   else
   {
      const char *biospath_sname;

      if (region == REGION_JP)
         biospath_sname = "psx.bios_jp";
      else if (region == REGION_EU)
         biospath_sname = "psx.bios_eu";
      else if (region == REGION_NA)
         biospath_sname = "psx.bios_na";
      else
      {
         /* A libretro core must never abort() - that would tear down
          * the host process. Log the unexpected region value and fall
          * back to NA so we can still attempt to boot rather than
          * killing RetroArch. */
         log_cb(RETRO_LOG_WARN,
               "Unknown region %u, falling back to NA BIOS\n", region);
         biospath_sname = "psx.bios_na";
      }

      MDFN_MakeFName(MDFNMKF_FIRMWARE, 0,
            MDFN_GetSettingS(biospath_sname), biospath, sizeof(biospath));

      BIOSFile      = filestream_open(biospath,
            RETRO_VFS_FILE_ACCESS_READ,
            RETRO_VFS_FILE_ACCESS_HINT_NONE);
   }

   if (BIOSFile)
   {
      int64_t bios_size      = filestream_get_size(BIOSFile);
      int64_t expected       = BIOS_SIZE_STD;
      int64_t got;

      /* Two legal geometries: the stock 512 Kbyte kernel, and the 1 Mbyte
       * SCPH-5903 part (M538032E-02).  Anything else is loaded as a 512K
       * image and warned about, as before. */
      if (bios_size == BIOS_SIZE)
      {
         expected              = BIOS_SIZE;
         bios_addr_mask        = BIOS_SIZE - 1;
         bios_mapped_size      = BIOS_SIZE;
         psx_bios_is_scph5903  = true;
      }
      else
      {
         bios_addr_mask        = BIOS_SIZE_STD - 1;
         bios_mapped_size      = BIOS_SIZE_STD;
         psx_bios_is_scph5903  = false;
      }

      /* Zero the whole reservation, not just the part we are about to
       * fill: a 512K image left over 512K of stale bytes visible at
       * BFC80000h, which the 1M decode window now exposes. */
      memset(BIOSROM->data8, 0, BIOS_SIZE);

      got = filestream_read(BIOSFile, BIOSROM->data8, expected);
      filestream_close(BIOSFile);

      if (bios_size != expected)
         log_cb(RETRO_LOG_WARN,
               "BIOS file size %lld does not match expected %lld; results may differ from real hardware\n",
               (long long)bios_size, (long long)expected);
      else if (got != expected)
         log_cb(RETRO_LOG_WARN,
               "BIOS file short read (%lld of %lld bytes); results may differ from real hardware\n",
               (long long)got, (long long)expected);

      if (psx_bios_is_scph5903)
         log_cb(RETRO_LOG_INFO,
               "SCPH-5903 kernel detected (1 MB); Video CD daughterboard emulation available\n");
   }
   else
   {
      size_t wrote = 0;

      bios_addr_mask       = BIOS_SIZE_STD - 1;
      bios_mapped_size     = BIOS_SIZE_STD;
      psx_bios_is_scph5903 = false;
      /* The built-in OpenBIOS, decoded straight into the ROM */
      if (rzstd_decode(BIOSROM->data8, OPENBIOS_BYTES, openbios_z,
               sizeof(openbios_z), &wrote) != RZSTD_PROCESS_END
            || wrote != OPENBIOS_BYTES)
      {
         log_cb(RETRO_LOG_ERROR, "The built-in OpenBIOS does not decode\n");
         return false;
      }
      memset(BIOSROM->data8 + OPENBIOS_BYTES, 0, BIOS_SIZE - OPENBIOS_BYTES);
   }

   bios_shell_call = find_bios_shell_call();

   i = 0;

   if (!use_mednafen_memcard0_method)
   {
      FrontIO_LoadMemcard(PSX_FIO, 0);
      i = 1;
   }

   for(; i < 8; i++)
   {
      char ext[MEMCARD_EXT_MAX];
      char memcard[MEMCARD_PATH_MAX];
      if (i == 0)
         snprintf(ext, sizeof(ext), "%d.mcr", memcard_left_index);
      else if (i == 1)
         snprintf(ext, sizeof(ext), "%d.mcr", memcard_right_index);
      else
         snprintf(ext, sizeof(ext), "%d.mcr", i);
      MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
      FrontIO_LoadMemcardFromPath(PSX_FIO, i, memcard, false);
   }

   for(i = 0; i < 8; i++)
   {
      Memcard_PrevDC[i] = FrontIO_GetMemcardDirtyCount(PSX_FIO, i);
      Memcard_SaveDelay[i] = -1;
   }

   mc_async_init(mc_async_file_write);
   for (i = use_mednafen_memcard0_method ? 0 : 1; i < 8; i++)
      memcard_reserve(i == 0 ? memcard_left_index
                    : i == 1 ? memcard_right_index : i);

	input_init_calibration();

   PSX_Power();
   return true;
}

static uint32_t exe_header_word(const uint8_t *data, unsigned at)
{
   return (uint32_t)data[at] | ((uint32_t)data[at + 1] << 8)
      | ((uint32_t)data[at + 2] << 16) | ((uint32_t)data[at + 3] << 24);
}

static uint8_t *exe_put_op(uint8_t *po, uint32_t op)
{
   po[0] = (uint8_t)op;
   po[1] = (uint8_t)(op >> 8);
   po[2] = (uint8_t)(op >> 16);
   po[3] = (uint8_t)(op >> 24);
   return po + 4;
}

static bool LoadEXE(const uint8_t *data, const uint32_t size, bool ignore_pcsp)
{
   unsigned i;
   uint32_t PC, SP, TextStart, TextSize;
   uint8_t *po;
   uint32_t sa;

#ifdef MSB_FIRST
   PC        = (uint32_t)data[0x10] | ((uint32_t)data[0x11] << 8) | ((uint32_t)data[0x12] << 16) | ((uint32_t)data[0x13] << 24);
   SP        = (uint32_t)data[0x30] | ((uint32_t)data[0x31] << 8) | ((uint32_t)data[0x32] << 16) | ((uint32_t)data[0x33] << 24);
   TextStart = (uint32_t)data[0x18] | ((uint32_t)data[0x19] << 8) | ((uint32_t)data[0x1A] << 16) | ((uint32_t)data[0x1B] << 24);
   TextSize  = (uint32_t)data[0x1C] | ((uint32_t)data[0x1D] << 8) | ((uint32_t)data[0x1E] << 16) | ((uint32_t)data[0x1F] << 24);
#else
   memcpy(&PC,        &data[0x10], 4);
   memcpy(&SP,        &data[0x30], 4);
   memcpy(&TextStart, &data[0x18], 4);
   memcpy(&TextSize,  &data[0x1C], 4);
#endif

   if(ignore_pcsp)
      log_cb(RETRO_LOG_DEBUG, "TextStart=0x%08x\nTextSize=0x%08x\n", TextStart, TextSize);
   else
      log_cb(RETRO_LOG_DEBUG, "PC=0x%08x\nSP=0x%08x\nTextStart=0x%08x\nTextSize=0x%08x\n", PC, SP, TextStart, TextSize);

   TextStart &= PSX_RAMMask();

   if (TextSize > MainRAM->size || TextSize > PSX_RAM_WINDOW_SIZE - PIO_SIZE ||
         (MainRAM->size == PSX_RAM_WINDOW_SIZE && TextSize > MainRAM->size - TextStart))
   {
      MDFN_Error(0, "Text section too large");
      return false;
   }

   if(TextSize > (size - 0x800))
   {
      MDFN_Error(0, "Text section recorded size is larger than data available in file.  Header=0x%08x, Available=0x%08x", TextSize, size - 0x800);
      return false;
   }

   if(TextSize < (size - 0x800))
   {
      MDFN_Error(0, "Text section recorded size is smaller than data available in file.  Header=0x%08x, Available=0x%08x", TextSize, size - 0x800);
      return false;
   }

   if(!TextMem_size)
   {
      TextMem_Start = TextStart;
      if (!TextMem_resize(TextSize))
         return false;
   }

   if(TextStart < TextMem_Start)
   {
      uint32_t old_size = TextMem_size;

      if (!TextMem_resize(old_size + TextMem_Start - TextStart))
         return false;
      memmove(&TextMem[TextMem_Start - TextStart], &TextMem[0], old_size);

      TextMem_Start = TextStart;
   }

   if (TextMem_size < TextStart - TextMem_Start + TextSize &&
         !TextMem_resize(TextStart - TextMem_Start + TextSize))
      return false;

   memcpy(&TextMem[TextStart - TextMem_Start], data + 0x800, TextSize);

   /* The kernel calls the loader below in place of the shell */
   if (!bios_shell_call)
   {
      MDFN_Error(0, "This BIOS cannot side-load an EXE");
      return false;
   }
   MASMEM_WriteU32(BIOSROM, bios_shell_call, (3 << 26) | ((0xBF001000 >> 2) & ((1 << 26) - 1)));

   po = &PIOMem->data8[0x0800];

   {
      uint32_t _ev = (uint32_t)((0x0 << 26) | (31 << 21) | (0x8 << 0)); /* JR */
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;
   {
      uint32_t _ev = (uint32_t)(0); /* NOP (kinda) */
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;

   po = &PIOMem->data8[0x1000];

   /* Load cacheable-region target PC into r2 */
   {
      uint32_t _ev = (uint32_t)((0xF << 26) | (0 << 21) | (1 << 16) | (0x9F001010 >> 16)); /* LUI */
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;
   {
      uint32_t _ev = (uint32_t)((0xD << 26) | (1 << 21) | (2 << 16) | (0x9F001010 & 0xFFFF)); /* ORI */
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;

   // Jump to r2
   { uint32_t _ev = (uint32_t)((0x0 << 26) | (2 << 21) | (0x8 << 0));  // JR
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;
   { uint32_t _ev = (uint32_t)(0); // NOP(kinda)
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   /* 0x9F001010: */

   /* Load source address into r8 */
   sa = 0x9F000000 + 65536;
   { uint32_t _ev = (uint32_t)((0xF << 26) | (0 << 21) | (1 << 16) | (sa >> 16));  // LUI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;
   { uint32_t _ev = (uint32_t)((0xD << 26) | (1 << 21) | (8 << 16) | (sa & 0xFFFF));  // ORI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   // Load dest address into r9
   { uint32_t _ev = (uint32_t)((0xF << 26) | (0 << 21) | (1 << 16)  | (TextMem_Start >> 16));  // LUI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;
   { uint32_t _ev = (uint32_t)((0xD << 26) | (1 << 21) | (9 << 16) | (TextMem_Start & 0xFFFF));   // ORI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   // Load size into r10
   { uint32_t _ev = (uint32_t)((0xF << 26) | (0 << 21) | (1 << 16)  | (TextMem_size >> 16)); // LUI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;
   { uint32_t _ev = (uint32_t)((0xD << 26) | (1 << 21) | (10 << 16) | (TextMem_size & 0xFFFF));    // ORI
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   /* Loop begin */

   { uint32_t _ev = (uint32_t)((0x24 << 26) | (8 << 21) | (1 << 16));  // LBU to r1
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   { uint32_t _ev = (uint32_t)((0x08 << 26) | (10 << 21) | (10 << 16) | 0xFFFF);   // Decrement size
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   { uint32_t _ev = (uint32_t)((0x28 << 26) | (9 << 21) | (1 << 16));  // SB from r1
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   { uint32_t _ev = (uint32_t)((0x08 << 26) | (8 << 21) | (8 << 16) | 0x0001);  // Increment source addr
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   { uint32_t _ev = (uint32_t)((0x05 << 26) | (0 << 21) | (10 << 16) | (-5 & 0xFFFF));
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;
   { uint32_t _ev = (uint32_t)((0x08 << 26) | (9 << 21) | (9 << 16) | 0x0001);  // Increment dest addr
   #ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
   #else
      memcpy(po, &_ev, 4);
   #endif
   }
   po += 4;

   /* Loop end */

   /* Load SP into r29 and GP into r28 */
   if(ignore_pcsp)
      po += 24;
   else
   {
      const uint32_t gp = exe_header_word(data, 0x14);

      /* As the kernel's Exec: the base and what is added to it, and without
       * a base the stack stays where it is */
      if (SP)
      {
         SP += exe_header_word(data, 0x34);
         po  = exe_put_op(po, (0xFu << 26) | (1u << 16) | (SP >> 16));                  /* LUI */
         po  = exe_put_op(po, (0xDu << 26) | (1u << 21) | (29u << 16) | (SP & 0xFFFF)); /* ORI */
      }
      else
      {
         po = exe_put_op(po, 0);
         po = exe_put_op(po, 0);
      }
      po = exe_put_op(po, (0xFu << 26) | (1u << 16) | (gp >> 16));
      po = exe_put_op(po, (0xDu << 26) | (1u << 21) | (28u << 16) | (gp & 0xFFFF));

      /* Load PC into r2 */
      {
         uint32_t _ev = (uint32_t)((0xF << 26) | (0 << 21) | (1 << 16)  | ((PC >> 16) | 0x8000));      // LUI
#ifdef MSB_FIRST
         po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
         memcpy(po, &_ev, 4);
#endif
      }
      po += 4;
      {
         uint32_t _ev = (uint32_t)((0xD << 26) | (1 << 21) | (2 << 16) | (PC & 0xFFFF));   // ORI
#ifdef MSB_FIRST
         po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
         memcpy(po, &_ev, 4);
#endif
      }
      po += 4;
   }

   /* Half-assed instruction cache flush. ;)  With what loads GP it is 1024
    * instructions, so that a program starts when it always did */
   for(i = 0; i < 1022; i++)
   {
      {
         uint32_t _ev = (uint32_t)(0);
#ifdef MSB_FIRST
         po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
         memcpy(po, &_ev, 4);
#endif
      }
      po += 4;
   }

   /* Jump to r2 */
   {
      uint32_t _ev = (uint32_t)((0x0 << 26) | (2 << 21) | (0x8 << 0));  // JR
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;
   {
      uint32_t _ev = (uint32_t)(0); // NOP(kinda)
#ifdef MSB_FIRST
      po[0] = _ev; po[1] = _ev >> 8; po[2] = _ev >> 16; po[3] = _ev >> 24;
#else
      memcpy(po, &_ev, 4);
#endif
   }
   po += 4;

#ifdef HAVE_LIGHTREC
   /* Reload Expansion1 copy */
   PSX_LoadExpansion1();
#endif

   return true;
}

/* Load a raw PS-X EXE through a data_transfer prefix read: the whole
 * file arrives at a stable base with pages committed as the fill
 * advances, and a short read (I/O error, truncated file) reports as
 * failure instead of a silently short buffer. */
static int Load(const char *name, RFILE *fp)
{
   int64_t size     = filestream_get_size(fp);
   char image_label[4096];

   image_label[0] = '\0';

   if (!TestMagic(name, fp, size))
   {
      MDFN_Error(0, "File format is unknown to module psx..");
      return -1;
   }

   if (!InitCommon(true, true))
   {
      Cleanup();
      return -1;
   }

   TextMem_resize(0);

   if (size >= 0x800)
   {
      data_transfer_t *dt = data_transfer_open_prefix(name, 0);

      if (dt)
      {
         while (!data_transfer_complete(dt) && !data_transfer_failed(dt))
            data_transfer_iterate(dt, 0);
      }
      if (!dt || !data_transfer_complete(dt))
      {
         MDFN_Error(0, "Failed to read \"%s\"", name);
         data_transfer_free(dt);
         Cleanup();
         return -1;
      }

      {
         size_t         dt_len = 0;
         const uint8_t *data   = data_transfer_ptr(dt, &dt_len);

         if (!data || !LoadEXE(data, (uint32_t)dt_len, false))
         {
            data_transfer_free(dt);
            Cleanup();
            return -1;
         }
      }

      data_transfer_free(dt);
   }

   sv_push(&disk_control_ext_info.image_paths, name);
   extract_basename(image_label, name, sizeof(image_label));
   sv_push(&disk_control_ext_info.image_labels, image_label);

   return 1;
}

static int LoadCD(void)
{
   if (!InitCommon(true, false))
   {
      Cleanup();
      return 0;
   }

   if (psx_skipbios == 1 && BIOSROM && bios_shell_call)
      MASMEM_WriteU32(BIOSROM, bios_shell_call, 0);

   return 1;
}

static void CloseGame(void)
{
   int i;

   /* Drain and stop the async memcard writer before the synchronous save
    * loop and Cleanup(); guarantees no pending write is lost at teardown. */
   mc_async_flush_and_stop();

   /* If load failed partway through, PSX_FIO may be NULL while the
    * cdifs array and other state still exist. Skip memcard saves in
    * that case rather than segfaulting. */
   if (PSX_FIO)
   {
      for (i = 0; i < 8; i++)
      {
         char ext[MEMCARD_EXT_MAX];
         char memcard[MEMCARD_PATH_MAX];

         if (i == 0 && !use_mednafen_memcard0_method)
         {
            FrontIO_SaveMemcard(PSX_FIO, i);
            continue;
         }

         /* If saving one memcard fails, keep trying the others to
          * minimize potential data loss. SaveMemcard does not throw
          * (it logs and returns on error). */
         if (i == 0)
            snprintf(ext, sizeof(ext), "%d.mcr", memcard_left_index);
         else if (i == 1)
            snprintf(ext, sizeof(ext), "%d.mcr", memcard_right_index);
         else
            snprintf(ext, sizeof(ext), "%d.mcr", i);
         MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
         FrontIO_SaveMemcardToPath(PSX_FIO, i, memcard, false);
      }
   }

   Cleanup();
}

static void CDSelect(void)
{
   if(cdifs_loaded && CD_TrayOpen)
   {
      int disc_count = (CD_IsPBP ? PBP_PhysicalDiscCount : (int)cdifs.count);

      CD_SelectedDisc = (CD_SelectedDisc + 1) % (disc_count + 1);

      if(CD_SelectedDisc == disc_count)
         CD_SelectedDisc = -1;
   }
}

static bool state_managed(void);
static bool state_same_instance(void);
static bool state_second_instance(void);
static bool state_of_user(void);
static bool state_netplay(void);

static int patch_memory_extent(StateMem *sm, int load, int data_only,
      uint32_t *extent)
{
   SFORMAT fields[] = { SFVARN(*extent, "extent"), SFEND };
   return MDFNSS_StateActionOptional(sm, load, data_only, fields, "PMEM");
}

/* What of a memory a state's load changed, by page: loads compare before
 * they write (MDFNSTATE_DIFF), as a state of a frame ago has most of it as it
 * is. */
#define STATE_PAGE 4096u
static uint16_t state_pages[PSX_RAM_WINDOW_SIZE / STATE_PAGE];

static void state_pages_begin(void)
{
   memset(state_pages, 0, sizeof(state_pages));
   MDFNSS_SetDiffMap(state_pages, STATE_PAGE);
}

/* The dynarec's code goes where the memory it is from has changed, for the
 * states a frontend loads all the time: run-ahead's, in this instance or
 * another, and netplay's. With one that a user loads all of it does, in
 * CPU_StateAction(). */
static void state_pages_end(uint32_t addr, uint32_t size, bool again)
{
   MDFNSS_SetDiffMap(NULL, 0);
#ifdef HAVE_LIGHTREC
   if (again)
   {
      uint32_t i;
      for (i = 0; i < size / STATE_PAGE; i++)
      {
         const uint16_t e = state_pages[i];
         if (e & MDFNSS_DIFF_CHANGED)
            CPU_LightrecClear(addr + i * STATE_PAGE
                  + MDFNSS_DIFF_FIRST(e) * MDFNSS_DIFF_BLOCK,
                  (MDFNSS_DIFF_LAST(e) - MDFNSS_DIFF_FIRST(e) + 1)
                  * (MDFNSS_DIFF_BLOCK / 4));
      }
   }
#else
   (void)addr;
   (void)size;
   (void)again;
#endif
}

static bool state_page_clear(const uint8_t *page)
{
   uint64_t any = 0;
   uint32_t i;
   for (i = 0; i < STATE_PAGE; i += sizeof(any))
   {
      uint64_t v;
      memcpy(&v, page + i, sizeof(v));
      any |= v;
   }
   return !any;
}

static int MainStateAction(StateMem *sm, int load, int data_only, bool probe)
{
   SFORMAT StateRegs[] =
   {
      SFVAR(CD_TrayOpen),
      SFVAR(CD_SelectedDisc),
      SFARRAYN((uint8_t *)compatibility_disc_serial,
            sizeof(compatibility_disc_serial), "CompatibilityDiscSerial"),
      { MainRAM->data8, MainRAM->size, MDFNSTATE_DIFF, "MainRAM.data8" },
      SFARRAY32(SysControl.Regs, 9),
      SFVAR(PSX_PRNG.lcgo),
      SFVAR(PSX_PRNG.x),
      SFVAR(PSX_PRNG.y),
      SFVAR(PSX_PRNG.z),
      SFVAR(PSX_PRNG.c),
      SFEND
   };

   if (probe && !PatchMem && patch_manager_game())
   {
      /* The saved CPU can be inside a patch. Check before restoring
       * anything, accepting older states without a patch section. */
      uint32_t extent = 0;
      if (!patch_memory_extent(sm, load, data_only, &extent) || extent)
         return 0;
   }
   if (probe)
      return MDFNSS_StateFieldSizeMatches(sm, StateRegs, "MAIN", "MainRAM.data8");
   return MDFNSS_StateAction(sm, load, data_only, StateRegs, "MAIN");
}

int StateAction(StateMem *sm, int load, int data_only)
{
   int ret;
   const bool again = load && !state_of_user();

   /* a state of a game with patches made with free code open, the
    * console's own time kept or pictures of a patch's is read with the
    * paths that know them (the next frame goes back to the console's own
    * if no patch is in) */
   if (load && patch_manager_game()
         && (MDFNSS_HasSection(sm, "CPUFREE")
            || MDFNSS_HasSection(sm, "GPUSTOCK")
            || MDFNSS_HasSection(sm, "PMPIC")))
      CPU_SetFreeCapable(true);
   if (load)
      state_pages_begin();
   ret = MainStateAction(sm, load, data_only, false);
   if (load)
      state_pages_end(0x80000000u, MainRAM->size, again);

   /* Call SetDisc() BEFORE we load CDC state, since SetDisc() has emulation side effects.
    * We might want to clean this up in the future. */
   if(load)
   {
      compatibility_disc_serial[sizeof(compatibility_disc_serial) - 1] = '\0';

      if(CD_IsPBP)
      {
         const bool saved_tray_open = CD_TrayOpen;
         char saved_compatibility_serial[BEETLE_DISC_SERIAL_SIZE];

         strlcpy(saved_compatibility_serial, compatibility_disc_serial,
               sizeof(saved_compatibility_serial));

         if(!cdifs_loaded || CD_SelectedDisc >= PBP_PhysicalDiscCount)
            CD_SelectedDisc = -1;

         CDEject();
         CDInsertEject();
         if(saved_tray_open)
         {
            /* The forced close selects the next PBP disc and refreshes its
             * profile. Reopen the tray and restore the profile that was
             * active when the state was saved. */
            CDEject();
            strlcpy(compatibility_disc_serial,
                  saved_compatibility_serial,
                  sizeof(compatibility_disc_serial));
            restore_saved_disc_compatibility();
         }
      }
      else
      {
         if(!cdifs_loaded || CD_SelectedDisc >= (int)cdifs.count)
            CD_SelectedDisc = -1;

         SetDiscWrapper(CD_TrayOpen);
         /* While open, CD_SelectedDisc is the next insertion rather than the
          * disc whose code is still running. Restore the saved active serial. */
         if(CD_TrayOpen)
            restore_saved_disc_compatibility();
      }
   }

   /* TODO: Remember to increment dirty count in memory card state loading routine. */

   CPU_SetStateKeepsCode(again);
   ret &= CPU_StateAction(PSX_CPU, sm, load, data_only);
   ret &= DMA_StateAction(sm, load, data_only);
   ret &= TIMER_StateAction(sm, load, data_only);
   ret &= SIO_StateAction(sm, load, data_only);

   ret &= PS_CDC_StateAction(PSX_CDC, sm, load, data_only);
   ret &= MDEC_StateAction(sm, load, data_only);
   ret &= GPU_StateAction(sm, load, data_only);
   ret &= SPU_StateAction(sm, load, data_only);

   ret &= FrontIO_StateAction(PSX_FIO, sm, load, data_only);

   /* After the CDC, whose restored position the transport is re-primed
    * against, and harmless when no Video CD is mounted -- the section is
    * written either way so a state stays loadable across a disc change. */
   ret &= VCD_StateAction(sm, load, data_only);

   /* Patch memory, as far as it is used: its extent, then its contents.
    * Optional sections, written only while it is there: a state from
    * before it loads with it cleared, and the Patch Manager puts the
    * patches' code back on the next frame */
   if (PatchMem)
   {
      static uint32_t extent;
      static uint32_t size = PSX_PATCH_MEM_SIZE;
      /* (and what the patches' code has open in the processor) */
      int free_ok = CPU_FreeStateAction(sm, load, data_only);
      /* (and the pictures they have the core present: a netplay state's
       * are the same on every peer, whatever its renderer) */
      int pic_ok = GPU_PictureStateAction(sm, load, data_only,
            !state_managed() && !state_netplay(), state_same_instance());
      SFORMAT PmemData[3];
      uint32_t at;

      ret &= free_ok;
      ret &= pic_ok;
      if (load)
         extent = 0;
      else if (sm->sizing)
         /* retro_serialize_size(): the most it can be, so the size a
          * frontend sizes its buffers by once holds every later state */
         extent = PSX_PATCH_MEM_SIZE;
      else
      {
         extent = PSX_PATCH_MEM_SIZE;
         while (extent && state_page_clear(PatchMem->data8 + extent
                  - STATE_PAGE))
            extent -= STATE_PAGE;
      }
      ret &= patch_memory_extent(sm, load, data_only, &extent);
      if (extent > PSX_PATCH_MEM_SIZE || extent % STATE_PAGE)
         extent = 0;
      /* the size, so the section always has something in it */
      PmemData[0].v     = &size;
      PmemData[0].size  = sizeof(size);
      PmemData[0].flags = MDFNSTATE_RLSB32;
      PmemData[0].name  = "size";
      PmemData[1].v     = PatchMem->data8;
      PmemData[1].size  = extent;
      PmemData[1].flags = MDFNSTATE_DIFF;
      PmemData[1].name  = "data";
      memset(&PmemData[2], 0, sizeof(SFORMAT));
      if (load)
      {
         state_pages_begin();
         /* what the state has nothing for is clear */
         if (!MDFNSS_StateFieldSizeMatches(sm, PmemData, "PMEMD", "data"))
            extent = PmemData[1].size = 0;
         for (at = extent; at < PSX_PATCH_MEM_SIZE; at += STATE_PAGE)
            if (!state_page_clear(PatchMem->data8 + at))
            {
               memset(PatchMem->data8 + at, 0, STATE_PAGE);
               state_pages[at / STATE_PAGE] = MDFNSS_DIFF_CHANGED
                  | ((STATE_PAGE / MDFNSS_DIFF_BLOCK - 1) << 7);
            }
      }
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, PmemData,
            "PMEMD");
      if (load)
         state_pages_end(PSX_PATCH_MEM_BASE, PSX_PATCH_MEM_SIZE, again);
   }

   /* What the devices' spans left over under a CPU overclock: a section of
    * its own, written only when there is something in it, so a state made
    * without an overclock is as it was; none in a state means none left */
   {
      SFORMAT OverclockRems[] =
      {
         SFARRAY32N(psx_overclock_rem, OVERCLOCK_REMS, "rem"),
         SFEND
      };
      unsigned i;
      bool any = sm->sizing;
      for (i = 0; i < OVERCLOCK_REMS; i++)
         if (psx_overclock_rem[i])
            any = true;
      if (load)
      {
         memset(psx_overclock_rem, 0, sizeof(psx_overclock_rem));
         ret &= MDFNSS_StateActionOptional(sm, load, data_only, OverclockRems,
               "OCREM");
      }
      else if (any)
         ret &= MDFNSS_StateAction(sm, load, data_only, OverclockRems,
               "OCREM");
   }

   ret &= IRQ_StateAction(sm, load, data_only); // Do it last.

   if(load)
   {
      psx_events_rephase = true;
      ForceEventUpdates(0); // FIXME to work with debugger step mode.
      psx_events_rephase = false;
      if (ret)
         eject_state = CD_TrayOpen;
   }

   return(ret);
}

static void DoSimpleCommand(int cmd)
{
   switch(cmd)
   {
      case MDFN_MSC_RESET:
         PSX_Power();
         break;
      case MDFN_MSC_POWER:
         PSX_Power();
         break;
      case MDFN_MSC_INSERT_DISK:
         CDInsertEject();
         break;
      case MDFN_MSC_SELECT_DISK:
         CDSelect();
         break;
      case MDFN_MSC_EJECT_DISK:
         CDEject();
         break;
   }
}

enum GameSharkDecodeResult
{
   GS_INVALID,
   GS_UNSUPPORTED,
   GS_MORE,
   GS_COMPLETE
};

static enum GameSharkDecodeResult GSCondCode(MemoryPatch *patch,
      unsigned length, uint32_t addr, unsigned op, uint32_t value)
{
   MemoryPatchCondition *c;

   if (patch->condition_count >= MDFN_MEMPATCH_CONDITIONS_MAX)
      return GS_INVALID;
   c              = &patch->conditions[patch->condition_count++];
   c->cond_addr   = addr;
   c->cond_value  = (uint16_t)value;
   c->cond_length = (uint8_t)length;
   c->cond_op     = (uint8_t)op;
   return GS_MORE;
}

static bool GameSharkWideOpcode(unsigned opcode)
{
   return opcode == 0x90 || opcode == 0xA4 || opcode == 0xA6 || opcode == 0xA7;
}

static bool GameSharkConditionOpcode(unsigned opcode)
{
   return (opcode >= 0xD0 && opcode <= 0xD3) ||
          (opcode >= 0xE0 && opcode <= 0xE3);
}

static bool GameSharkRequiresOperand(unsigned opcode)
{
   return opcode == 0x00 || opcode == 0x50 || opcode == 0xA8 || opcode == 0xC2 ||
          GameSharkWideOpcode(opcode) || GameSharkConditionOpcode(opcode);
}

/* The tokenizer passes exactly 12 or 16 hex digits. A pending copy or slide
 * must receive its destination before the patch can be installed. */
static enum GameSharkDecodeResult DecodeGS(const char *command, size_t length,
      MemoryPatch *patch, bool *slide)
{
   uint64_t code = strtoull(command, NULL, 16);
   bool wide = length == 16;
   unsigned opcode = (unsigned)(code >> (wide ? 56 : 40));
   uint32_t addr = (uint32_t)(code >> (wide ? 32 : 16)) & 0xFFFFFFU;
   uint32_t value = wide ? (uint32_t)code : (uint16_t)code;

   if (!wide && GameSharkWideOpcode(opcode))
      return GS_INVALID;
   if (patch->type == 'T')
   {
      if (wide || opcode != 0x80)
         return GS_INVALID;
      patch->addr = addr;
      return GS_COMPLETE;
   }
   if (*slide && opcode != 0x10 && opcode != 0x11 &&
       opcode != 0x20 && opcode != 0x21 &&
       opcode != 0x30 && opcode != 0x50 && opcode != 0x80 && opcode != 0x90 &&
       opcode != 0xC2 &&
       !GameSharkConditionOpcode(opcode))
      return GS_INVALID;
   if (wide && !GameSharkWideOpcode(opcode))
      return GS_INVALID;

   patch->addr = addr;
   switch (opcode)
   {
      case 0x00:
         if (code != 0xFFFF)
            return GS_INVALID;
         patch->type = 'E';
         break;
      case 0x10:
      case 0x11:
      case 0x20:
      case 0x21:
         patch->type = 'A';
         patch->length = opcode < 0x20 ? 2 : 1;
         patch->val = opcode & 1 ? 0U - value : value;
         patch->mltpl_val_inc &= 0xFF;
         break;
      case 0x30:
      case 0x80:
      case 0x90:
         patch->type = 'R';
         patch->length = opcode == 0x30 ? 1 : opcode == 0x80 ? 2 : 4;
         patch->val = value;
         if (opcode != 0x90)
            patch->mltpl_val_inc &= 0xFF;
         break;
      case 0x50:
         *slide = true;
         patch->mltpl_count = (addr >> 8) & 0xFF;
         patch->mltpl_addr_inc = addr & 0xFF;
         patch->mltpl_val_inc = value;
         return GS_MORE;
      case 0xA4:
         patch->type = 'B';
         patch->val = value;
         break;
      case 0xA6:
      case 0xA7:
      case 0xA8:
         /* One restore must belong to a single RAM lifetime. */
         if (opcode == 0xA7 && addr == PSX_PATCH_MEM_BASE - 1)
            return GS_INVALID;
         patch->type = 'M';
         patch->length = opcode == 0xA8 ? 1 : 2;
         patch->compare = value >> (8 * patch->length);
         patch->val = value & (opcode == 0xA8 ? 0xFFU : 0xFFFFU);
         patch->restore = opcode != 0xA6;
         break;
      case 0xC2:
         /* A copy supplies its own repeat parameters, even after a slide. */
         *slide = false;
         patch->type = 'T';
         patch->length = 1;
         patch->copy_src_addr = addr;
         patch->copy_src_addr_inc = 1;
         patch->mltpl_count = value;
         patch->mltpl_addr_inc = 1;
         patch->mltpl_val_inc = 0;
         return GS_MORE;
      case 0xD0:
      case 0xD1:
      case 0xD2:
      case 0xD3:
      case 0xE0:
      case 0xE1:
      case 0xE2:
      case 0xE3:
         /* D0-D3/E0-E3: ==, !=, <, > as MDFN_CHEAT_COND_* */
         return GSCondCode(patch, opcode < 0xE0 ? 2 : 1, addr,
               opcode & 3, value & (opcode < 0xE0 ? 0xFFFFU : 0xFFU));
      default:
         return GS_UNSUPPORTED;
   }
   return GS_COMPLETE;
}

static MDFN_Surface *new_software_surface(unsigned scale)
{
   const uint32_t width = MEDNAFEN_CORE_GEOMETRY_MAX_W * scale;
   const uint32_t height = (content_is_pal ? MEDNAFEN_CORE_GEOMETRY_MAX_H : 480) * scale;
   return MDFN_Surface_New(width, height, width);
}

static void replace_software_surface(MDFN_Surface *replacement)
{
   MDFN_Surface_Delete(surf);
   surf = replacement;
   GPU_InvalidateScanoutCache();
#ifdef NEED_DEINTERLACER
   PrevInterlaced = false;
   Deinterlacer_ClearState(&deint);
#endif
}

static void check_system_specs(void)
{
   /* Hints that we need a fairly powerful system to run this. */
   unsigned level = 15;
   environ_cb(RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL, &level);
}

static bool disk_set_eject_state(bool ejected)
{
   if (ejected == eject_state)
      return false;

   DoSimpleCommand(ejected ? MDFN_MSC_EJECT_DISK : MDFN_MSC_INSERT_DISK);
   eject_state = ejected;
   return true;
}

static bool disk_get_eject_state(void)
{
   return eject_state;
}

static unsigned disk_get_image_index(void)
{
   // PSX global. Hacky.
   return CD_SelectedDisc;
}

static bool disk_set_image_index(unsigned index)
{
   unsigned num_images = disk_get_num_images();

   /* An index of num_images is a request to eject the disc in the libretro API. */
   if (index == num_images)
   {
      eject_state = true;
      CD_SelectedDisc = -1;
      DoSimpleCommand(MDFN_MSC_EJECT_DISK);
      return true;
   }

   if (num_images == 0)
      return false;
   if (index >= num_images)
      index = num_images - 1;

   /* CD_SelectedDisc is signed (-1 sentinel for "no disc"); the cast
    * is safe because we just bounded index above. The decrement is
    * because CDSelect's command path increments first. */
   CD_SelectedDisc = (int)index - 1;

   DoSimpleCommand(MDFN_MSC_SELECT_DISK);
   return true;
}

// Mednafen PSX really doesn't support adding disk images on the fly ...
// Hack around this.

// Untested ...
static bool disk_replace_image_index(unsigned index, const struct retro_game_info *info)
{
   if (!cdifs_loaded || index >= disk_get_num_images() || !eject_state || CD_IsPBP)
      return false;

   if (!info)
   {
      CDIF_Close(cdifs.items[index]);
      cdif_array_remove_at(&cdifs, index);
      disc_compatibility_remove_at(index);
      /* CD_SelectedDisc is signed; explicit cast to silence the
       * mixed-sign comparison and to make the intent clear. */
      if ((int)index < CD_SelectedDisc)
         CD_SelectedDisc--;

      sv_erase(&disk_control_ext_info.image_paths, index);
      sv_erase(&disk_control_ext_info.image_labels, index);

      // Poke into psx.cpp
      CalcDiscSCEx();
      return true;
   }

   {
      bool success = true;
      CDIF *iface  = CDIF_Open(&success, info->path, false, false);

      if (!success || !iface)
      {
         /* CDIF_Open's contract is to return NULL when success is false,
          * but be defensive about a partially-constructed CDIF leak. */
         if (iface)
            CDIF_Close(iface);
         return false;
      }

      CDIF_Close(cdifs.items[index]);
      cdifs.items[index] = iface;
      CalcDiscSCEx();

      /* If we replace, we want the "swap disk manually effect". */
      extract_basename(retro_cd_base_name, info->path, sizeof(retro_cd_base_name));

      /* Update disk path/label vectors */
      sv_set(&disk_control_ext_info.image_paths, index, info->path);
      sv_set(&disk_control_ext_info.image_labels, index, retro_cd_base_name);
   }

   return true;
}

static bool disk_add_image_index(void)
{
   if (CD_IsPBP || !cdifs_loaded)
      return false;

   if (cdif_array_push(&cdifs, NULL) < 0)
      return false;
   if (!disc_compatibility_resize(cdifs.count))
   {
      cdif_array_remove_at(&cdifs, cdifs.count - 1);
      return false;
   }
   sv_push(&disk_control_ext_info.image_paths, "");
   sv_push(&disk_control_ext_info.image_labels, "");
   return true;
}

static bool disk_set_initial_image(unsigned index, const char *path)
{
	if (string_is_empty(path))
		return false;

	disk_control_ext_info.initial_index = index;
	(free(disk_control_ext_info.initial_path), disk_control_ext_info.initial_path = strdup(path));

	return true;
}

static bool disk_get_image_path(unsigned index, char *path, size_t len)
{
	if (len < 1)
		return false;

	if ((index < disk_get_num_images()) &&
		 (index < disk_control_ext_info.image_paths.count))
	{
		if (!string_is_empty(disk_control_ext_info.image_paths.items[index]))
		{
			strlcpy(path, disk_control_ext_info.image_paths.items[index], len);
			return true;
		}
	}

	return false;
}

static bool disk_get_image_label(unsigned index, char *label, size_t len)
{
	if (len < 1)
		return false;

	if ((index < disk_get_num_images()) &&
		 (index < disk_control_ext_info.image_labels.count))
	{
		if (!string_is_empty(disk_control_ext_info.image_labels.items[index]))
		{
			strlcpy(label, disk_control_ext_info.image_labels.items[index], len);
			return true;
		}
	}

	return false;
}

static struct retro_disk_control_callback disk_interface = {
   disk_set_eject_state,
   disk_get_eject_state,
   disk_get_image_index,
   disk_set_image_index,
   disk_get_num_images,
   disk_replace_image_index,
   disk_add_image_index,
};

static struct retro_disk_control_ext_callback disk_interface_ext =
{
	disk_set_eject_state,
	disk_get_eject_state,
	disk_get_image_index,
	disk_set_image_index,
	disk_get_num_images,
	disk_replace_image_index,
	disk_add_image_index,
	disk_set_initial_image,
	disk_get_image_path,
	disk_get_image_label,
};

/* Without the frontend's log there is nowhere to log to */
static void fallback_log(enum retro_log_level level, const char *fmt, ...)
{
   (void)level;
   (void)fmt;
}

/* Managed savestates (RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME): a state
 * the frontend keeps in this instance for Run-Ahead or Preemptive Frames
 * ends in a token naming a snapshot of VRAM as the hardware renderer held
 * it, so a load puts the renderer back as it was - at its internal
 * resolution - instead of uploading the state's 1x VRAM. The state before
 * the token is an ordinary one: without its snapshot it loads as any other. */
#define STATE_TOKEN_MAGIC 0x4d535042u /* "BPSM" */
struct state_token
{
   uint32_t magic;
   uint32_t flags;
   uint32_t slot;
   uint32_t gen;
   uint32_t pgxp_slot;
   uint32_t pgxp_gen;
};
#define STATE_TOKEN_SIZE  sizeof(struct state_token)
#define STATE_SECTION_NAME 32       /* a section begins with (state.c) */
#define STATE_SIZE_ROOM    0x8000u

static uint32_t state_size_most;


/* A load by the frontend's own rollback (Run-Ahead, Preemptive Frames)
 * brings back what this instance already had */
/* A state the user loads, not one of run-ahead's or netplay's */
static bool state_of_user(void)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return !environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context)
      || context == RETRO_SAVESTATE_CONTEXT_NORMAL;
}

static bool state_same_instance(void)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context)
      && (context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE
       || context == RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED);
}

/* A state for run-ahead's other instance of this core */
static bool state_second_instance(void)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context)
      && context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_BINARY;
}

/* A netplay state: its checksum is checked against the other peers' */
static bool state_netplay(void)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context)
      && context == RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY;
}

/* Whether the frame being run is kept and run for the first time: a
 * frontend that cannot say runs every frame so */
static bool frame_retained(void)
{
   enum retro_execution_phase phase = RETRO_EXECUTION_PHASE_RETAINED;
   return !environ_cb(RETRO_ENVIRONMENT_GET_EXECUTION_PHASE, &phase)
      || phase == RETRO_EXECUTION_PHASE_RETAINED;
}

/* Whether the frontend shows this frame's picture: Run-Ahead's kept
 * frames and Preemptive Frames' replays are run with video off. A
 * frontend that cannot say shows every frame */
static bool frame_shown(void)
{
   int flags = 0;
   return !environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &flags)
      || (flags & RETRO_AV_ENABLE_VIDEO);
}

static bool state_managed(void)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return state_lifetime
      && environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context)
      && context == RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED;
}

#define STATE_TOKEN_SNAPSHOT 1u
#define STATE_TOKEN_VRAM_OLD 2u /* VRAM was left on the GPU. */
#define STATE_TOKEN_PGXP     4u
static struct state_token state_token_read(const uint8_t *end)
{
   struct state_token t;
   memcpy(&t, end - STATE_TOKEN_SIZE, sizeof(t));
   if (t.magic != STATE_TOKEN_MAGIC)
      t.flags = 0;
   return t;
}

static void RETRO_CALLCONV state_release(const void *data, size_t size)
{
   struct state_token t;
   if (!data || size < STATE_TOKEN_SIZE)
      return;
   t = state_token_read((const uint8_t*)data + size);
   if (t.flags & STATE_TOKEN_SNAPSHOT)
      rhi_intf_snapshot_release(t.slot, t.gen);
   if (t.flags & STATE_TOKEN_PGXP)
      PGXP_StateRelease(t.pgxp_slot, t.pgxp_gen);
}

void retro_init(void)
{
   struct retro_log_callback log;
   uint64_t serialization_quirks = RETRO_SERIALIZATION_QUIRK_CORE_VARIABLE_SIZE;
   unsigned dci_version          = 0;
   const char *dir               = NULL;

   VCD_Init();

   if (environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
      log_cb = log.log;
   else
      log_cb = fallback_log;

#ifdef NEED_DEINTERLACER
   /* The deinterlacer is a static-storage struct, so all fields
    * are zero-initialised at process start; explicit init is
    * still needed for the DeintType default (DEINT_WEAVE), which
    * is a non-zero enum value. */
   Deinterlacer_Init(&deint);
#endif

   if (environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &dir) && dir)
   {
      snprintf(retro_base_directory, sizeof(retro_base_directory), "%s", dir);
   }

   if (environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir)
   {
      // If save directory is defined use it, otherwise use system directory
      if (dir)
         snprintf(retro_save_directory, sizeof(retro_save_directory), "%s", dir);
      else
         snprintf(retro_save_directory, sizeof(retro_save_directory), "%s", retro_base_directory);
   }
   else
   {
      /* TODO: Add proper fallback */
      log_cb(RETRO_LOG_WARN, "Save directory is not defined. Fallback on using SYSTEM directory ...\n");
      snprintf(retro_save_directory, sizeof(retro_save_directory), "%s", retro_base_directory);
   }

   CDUtility_Init();
   eject_state = false;

   /* Initialise disk control interface */
   disk_control_ext_info.initial_index = 0;
   (free(disk_control_ext_info.initial_path), disk_control_ext_info.initial_path = NULL);
   sv_clear(&disk_control_ext_info.image_paths);
   sv_clear(&disk_control_ext_info.image_labels);

   if (environ_cb(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION, &dci_version) && (dci_version >= 1))
      environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &disk_interface_ext);
   else
      environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &disk_interface);

   if (environ_cb(RETRO_ENVIRONMENT_GET_PERF_INTERFACE, &perf_cb))
      perf_get_cpu_features_cb = perf_cb.get_cpu_features;
   else
      perf_get_cpu_features_cb = NULL;

   environ_cb(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &serialization_quirks);

   libretro_msg_interface_version = 0;
   environ_cb(RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION, &libretro_msg_interface_version);

   setting_initial_scanline = 0;
   setting_last_scanline = 239;
   setting_initial_scanline_pal = 0;
   setting_last_scanline_pal = 287;

   if (environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL))
      libretro_supports_bitmasks = true;

   {
      struct retro_savestate_lifetime lifetime;
      lifetime.version = RETRO_SAVESTATE_LIFETIME_VERSION;
      lifetime.release = state_release;
      state_lifetime   = environ_cb(RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME, &lifetime);
   }

   check_system_specs();
}

void retro_reset(void)
{
   /* PSX_Power() touches MainRAM, PSX_CPU, etc. - all NULL before
    * retro_load_game and after retro_unload_game. */
   if (!MainRAM || !PSX_CPU || !PSX_FIO)
      return;

   DoSimpleCommand(MDFN_MSC_RESET);

   currently_interlaced    = true;
   interlace_setting_dirty = true;
}

bool retro_load_game_special(unsigned game_type, const struct retro_game_info *info, size_t num_info)
{
   return false;
}

#ifdef EMSCRIPTEN
static bool cdimagecache = true;
#else
static bool cdimagecache = false;
#endif

static bool boot = true;

// shared memory cards support
static bool shared_memorycards = false;

static bool has_new_geometry = false;

/* Widescreen (Hint): the aspect's index in the widescreen tables (gte.c's
 * scales, rhi_intf.c's aspects: 0 16:10, 1 16:9, 5 21:9 (64:27), 6 32:9),
 * WIDESCREEN_HINT_OFF for off. Widescreen Mode Type: Hack widens every
 * game by the Widescreen Mode Hack, Auto a game with a widescreen patch by
 * its patch (where that is set to Auto) and any other by the hack */
#define WIDESCREEN_HINT_OFF 0xffu
static uint8_t widescreen_hint = WIDESCREEN_HINT_OFF;
static bool widescreen_mode_hack;

/* 4:3 over the aspect, Q16, as the Patch Manager's widescreen values */
static uint32_t widescreen_hint_scale(uint8_t hint)
{
   switch (hint)
   {
      case 0: return 54613u; /* 16:10 */
      case 1: return 49152u; /* 16:9 */
      case 5: return 36864u; /* 21:9, 64:27 */
      case 6: return 24576u; /* 32:9 */
   }
   return 0;
}

static void widescreen_read_hint(void)
{
   struct retro_variable var = {0};

   widescreen_hint = WIDESCREEN_HINT_OFF;
   var.key = BEETLE_OPT(widescreen_hint);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "enabled (16:9)"))
         widescreen_hint = 1;
      else if (!strcmp(var.value, "enabled (16:10)"))
         widescreen_hint = 0;
      else if (!strcmp(var.value, "enabled (21:9)"))
         widescreen_hint = 5;
      else if (!strcmp(var.value, "enabled (32:9)"))
         widescreen_hint = 6;
   }
   var.key   = BEETLE_OPT(widescreen_mode_type);
   var.value = NULL;
   widescreen_mode_hack = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
      && var.value && !strcmp(var.value, "hack");
   patch_manager_set_widescreen_hint(widescreen_mode_hack ? 0
         : widescreen_hint_scale(widescreen_hint));
}

/* The Widescreen Mode Hack is on for the hint where the game is not
 * widened by a patch of its own: with the Hack type, or a game with no
 * widescreen patch, unless a widescreen patch is set to an aspect of its
 * own. A game with one, its patch set to OFF, is not widened at all with
 * the Auto type */
static void widescreen_resolve(void)
{
   bool    hack   = widescreen_hint != WIDESCREEN_HINT_OFF
      && !patch_manager_widescreen_scale
      && (widescreen_mode_hack || !patch_manager_has_widescreen());
   uint8_t aspect = hack ? widescreen_hint : 1;

   if (hack != (bool)widescreen_hack
         || (hack && aspect != widescreen_hack_aspect_ratio_setting))
      has_new_geometry = true;
   widescreen_hack                      = hack;
   widescreen_hack_aspect_ratio_setting = aspect;
}
static bool has_new_timing = false;

uint8_t analog_combo[2] = {0};
uint8_t analog_combo_hold = 0;

extern void PSXDitherApply(bool);

#ifdef HAVE_HDR_TRANSFORM
/* Value keys of the Display Transform option in enum hdr_dt_curve order.
 * The two knees are hdr.h's own roll-off ("knee_exp" its filmic shoulder);
 * every other curve is the transform in rhi/hdr_transform.c. */
static const char *const display_transform_keys[HDR_DT_COUNT] = {
   "reinhard", "aces", "hejl", "gt", "hable", "lottes", "drago", "unreal",
   "filmicalu", "rplain", "rext", "expo", "hable2017", "aces2", "tumblin",
   "ward", "schlick", "devlin", "filmiclog", "jodie", "acesfit", "neutral",
   "agx", "aces2full"
};

static const char *display_transform_value(const char *key)
{
   struct retro_variable var;
   var.key   = key;
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      return var.value;
   return NULL;
}

/* Options that tune one Display Transform curve, shown only while that
 * curve is selected. The ACES 2.0 two belong to the full output transform;
 * the tone scale alone has no surround or limiting gamut. */
static const struct
{
   const char *key;
   const char *curve;
} dt_curve_options[] = {
   { BEETLE_OPT(hdr_aces2_surround),     "aces2full" },
   { BEETLE_OPT(hdr_aces2_gamut),        "aces2full" },
   { BEETLE_OPT(hdr_agx_look),           "agx" },
   { BEETLE_OPT(hdr_gt_toe),             "gt" },
   { BEETLE_OPT(hdr_gt_linear),          "gt" },
   { BEETLE_OPT(hdr_filmiclog_contrast), "filmiclog" },
   { BEETLE_OPT(hdr_filmiclog_range),    "filmiclog" }
};
#define DT_CURVE_OPTIONS (sizeof(dt_curve_options) / sizeof(dt_curve_options[0]))

/* Bit i set: dt_curve_options[i] is shown. Options start out visible. */
static unsigned dt_curve_options_shown = (1u << DT_CURVE_OPTIONS) - 1;

/* Returns whether any visibility changed, as the frontend's update-display
 * callback expects. */
static bool update_display_transform_options(void)
{
   const char *v    = display_transform_value(BEETLE_OPT(hdr_display_transform));
   unsigned    mask = 0;
   unsigned    i;

   if (!v)
      v = "reinhard";
   for (i = 0; i < DT_CURVE_OPTIONS; i++)
      if (!strcmp(v, dt_curve_options[i].curve))
         mask |= 1u << i;
   if (mask == dt_curve_options_shown)
      return false;
   for (i = 0; i < DT_CURVE_OPTIONS; i++)
   {
      struct retro_core_option_display option_display;
      if (!((mask ^ dt_curve_options_shown) & (1u << i)))
         continue;
      option_display.key     = dt_curve_options[i].key;
      option_display.visible = (mask >> i) & 1;
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }
   dt_curve_options_shown = mask;
   return true;
}

static void check_display_transform_variables(void)
{
   static const char *const contrast[7] = {
      "verylow", "low", "medium", "base", "medhigh", "high", "veryhigh" };
   struct hdr_dt_settings dt;
   struct hdr_post_settings post;
   const char *v;
   int i;

   memset(&dt, 0, sizeof(dt));
   dt.curve           = HDR_DT_KNEE;
   dt.aces2_surround  = 1;
   dt.aces2_gamut     = 3;
   dt.gt_toe          = 0.22f;
   dt.gt_linear       = 0.40f;
   dt.filmic_contrast = 3;
   dt.filmic_max_ev   = 4.026068811f;
   psx_hdr_shoulder   = 0;

   if ((v = display_transform_value(BEETLE_OPT(hdr_display_transform))))
   {
      if (!strcmp(v, "knee_exp"))
         psx_hdr_shoulder = 1;
      for (i = 1; i < HDR_DT_COUNT; i++)
         if (!strcmp(v, display_transform_keys[i]))
            dt.curve = i;
   }
   if ((v = display_transform_value(BEETLE_OPT(hdr_aces2_surround))))
      dt.aces2_surround = !strcmp(v, "dark") ? 0 : !strcmp(v, "average") ? 2 : 1;
   if ((v = display_transform_value(BEETLE_OPT(hdr_aces2_gamut))))
      dt.aces2_gamut = !strcmp(v, "rec709") ? 0 : !strcmp(v, "p3") ? 1
                     : !strcmp(v, "rec2020") ? 2 : 3;
   if ((v = display_transform_value(BEETLE_OPT(hdr_agx_look))))
      dt.agx_punchy = !strcmp(v, "punchy");
   if ((v = display_transform_value(BEETLE_OPT(hdr_gt_toe))))
      dt.gt_toe = (float)atof(v);
   if ((v = display_transform_value(BEETLE_OPT(hdr_gt_linear))))
      dt.gt_linear = (float)atof(v);
   if (!(dt.gt_toe > 0.0f && dt.gt_toe < 1.0f))
      dt.gt_toe = 0.22f;
   if (!(dt.gt_linear > 0.0f && dt.gt_linear < 1.0f))
      dt.gt_linear = 0.40f;
   if ((v = display_transform_value(BEETLE_OPT(hdr_filmiclog_contrast))))
      for (i = 0; i < 7; i++)
         if (!strcmp(v, contrast[i]))
            dt.filmic_contrast = i;
   if ((v = display_transform_value(BEETLE_OPT(hdr_filmiclog_range))))
   {
      float ev = (float)atof(v);
      dt.filmic_max_ev = (ev > 4.5f) ? ev : 4.026068811f;
   }
   if ((v = display_transform_value(BEETLE_OPT(hdr_highlight_hue))))
      dt.hue_preserve = !strcmp(v, "enabled");
   if ((v = display_transform_value(BEETLE_OPT(hdr_expansion))))
      dt.expansion = !strcmp(v, "inverse") ? 1 : !strcmp(v, "hue") ? 2 : 0;
   hdr_dt_configure(&dt);

   /* HDR post effects: bloom, halation, chromatic aberration. */
   memset(&post, 0, sizeof(post));
   post.firefly_knee = 1.0f;
   if ((v = display_transform_value(BEETLE_OPT(hdr_bloom))))
      post.bloom = !strcmp(v, "subtle") ? 0.55f : !strcmp(v, "standard") ? 1.0f
                 : !strcmp(v, "intense") ? 1.7f : 0.0f;
   if ((v = display_transform_value(BEETLE_OPT(hdr_bloom_select))))
      post.bloom_knee = !strcmp(v, "knee");
   if ((v = display_transform_value(BEETLE_OPT(hdr_bloom_range))))
      post.firefly_knee = !strcmp(v, "wide") ? 0.25f : !strcmp(v, "widest") ? 0.0625f : 1.0f;
   if ((v = display_transform_value(BEETLE_OPT(hdr_bloom_convolution))))
      post.convolution = !strcmp(v, "enabled");
   if ((v = display_transform_value(BEETLE_OPT(hdr_halation))))
      post.halation = !strcmp(v, "subtle") ? 1 : !strcmp(v, "strong") ? 2 : 0;
   if ((v = display_transform_value(BEETLE_OPT(hdr_post_compact))))
      post.compact = !strcmp(v, "enabled");
   if ((v = display_transform_value(BEETLE_OPT(hdr_chromatic))))
      post.chromatic = !strcmp(v, "subtle") ? 1 : !strcmp(v, "strong") ? 2
                     : !strcmp(v, "heavy") ? 3 : 0;
   hdr_post_configure(&post);
   update_display_transform_options();

   /* HDR Display Peak Luminance; the per-frame metadata refresh reapplies
    * it over whatever the frontend reports. */
   hdr_peak_option = 0.0f;
   if ((v = display_transform_value(BEETLE_OPT(hdr_peak))) && strcmp(v, "auto"))
      hdr_peak_option = !strcmp(v, "display") ? -1.0f : (float)atof(v);
   if (hdr_peak_option > 0.0f)
      psx_hdr_max_nits = hdr_peak_option;
   else if (hdr_peak_option < 0.0f && hdr_panel_peak_nits > 0.0f)
      psx_hdr_max_nits = hdr_panel_peak_nits;
}
#endif

/* Reads the loaded game's Patch Manager options. Returns whether the
 * rate of the console's vertical blank changed with them */
static bool patch_manager_check_variables(void)
{
   const patch_manager_game_t *game = patch_manager_game();
   /* the rate for a console of 1 a second: a multiple of its own or a
    * rate of its own, and either changes with the setting */
   double rate                      = patch_manager_rate(1.0);
   unsigned i;

   if (!game)
      return false;
   for (i = 0; i < game->num_patches; i++)
   {
      struct retro_variable var;

      var.key   = game->patches[i].key;
      var.value = NULL;
      if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var))
         var.value = NULL;
      patch_manager_select(i, var.value);
   }
   /* the options that do something only beside a patch that loads from
    * the disc image: shown while one is on */
   for (i = 0; i < game->num_patches; i++)
   {
      struct retro_core_option_display option_display;

      if (!(game->patches[i].flags & PATCH_MANAGER_WITH_IMAGE_READ))
         continue;
      option_display.key     = game->patches[i].key;
      option_display.visible = patch_manager_image_read() != 0;
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }
   {
      struct retro_variable var;

      var.key   = BEETLE_OPT(patch_fps_type);
      var.value = NULL;
      if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var))
         var.value = NULL;
      patch_manager_set_fps_type(var.value && !strcmp(var.value, "real"));
   }
   {
      const patch_manager_loop_t *loops;
      unsigned num = patch_manager_loops(&loops);
      CPU_SetPollLoops(loops, num);
   }
   return patch_manager_rate(1.0) != rate;
}

/* The CPU's clock: the option's, or what the patches turned on need where
 * that is more; and the GPU's clock against it */
static void check_cpu_freq_scale(void)
{
   struct retro_variable var = {0};
   int scale_percent         = 100;
   int32_t factor;

   var.key = BEETLE_OPT(cpu_freq_scale);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      scale_percent = atoi(var.value);

   if (scale_percent < (int)patch_manager_cpu_percent())
      scale_percent = (int)patch_manager_cpu_percent();

   factor = overclock_factor_from_percent(scale_percent);
   if (factor != psx_overclock_factor)
   {
      psx_overclock_factor = factor;
      if (PSX_CDC)
         PSX_SetEventNT(PSX_EVENT_CDC, PS_CDC_ClockChanged(PSX_CDC));
   }

   // Need to adjust the CPU<->GPU frequency ratio if the overclocking changes
   GPU_RecalcClockRatio();
}

/* The GPU's drawing clock: the option's, or what the patches turned on
 * need where that is more */
static void check_gpu_overclock(void)
{
   struct retro_variable var = {0};
   unsigned n                = 0;

   var.key = BEETLE_OPT(gpu_overclock);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      unsigned val = atoi(var.value);

      /* A power of two */
      while (val > 1)
      {
         val >>= 1;
         n++;
      }
   }
   if (n < patch_manager_gpu_shift())
      n = patch_manager_gpu_shift();
   psx_gpu_overclock_shift = n;
}

/* Brings the game's memory to the patches turned on. A patch's rate and
 * clocks count from when it is in that memory: until then, the BIOS's
 * start among it, the console's own */
static void patch_manager_sync(void)
{
   uint32_t lo[CPU_FREE_RANGES], len[CPU_FREE_RANGES];
   const patch_manager_crop_t *crop;
   int changed;
   unsigned cpu_percent;

   if (!patch_manager_game())
      return;
   /* a hardware renderer draws a texture in perspective from the
    * projected vertices' depths; the software renderer has none */
   patch_manager_set_perspective(rhi_intf_is_type() != RHI_SOFTWARE
         && (PGXP_GetModes() & PGXP_TEXTURE_CORRECTION));
   crop = patch_manager_widescreen_crop();
   cpu_percent = patch_manager_cpu_percent();
   changed = patch_manager_frame(MainRAM->data8, CPU_CodeWritten);
   if (crop != patch_manager_widescreen_crop())
   {
      /* A camera may become available during boot or disappear on
       * restore without a frontend option change. */
      GPU_ThreadSettle();
      widescreen_resolve();
      apply_visible_scanlines();
      if (rhi_intf_is_type() != RHI_SOFTWARE || rhi_intf_on_d3d9())
         rhi_intf_refresh_variables();
   }
   /* the paths that know free code while a patch is in (from before its
    * time is chosen, which they keep) */
   if (patch_manager_any_in())
      CPU_SetFreeCapable(true);
   /* a patch that keeps the console's time: from where the GPU is as the
    * patch goes in, before the scan's rate is the GPU's */
   {
      static unsigned last_presents, last_fields;
      unsigned presents = 0, fields = 0;
      const bool was = GPU_StockTime();
      GPU_SetStockTime(patch_manager_stock_time(rhi_console_timing_fps(),
               &presents, &fields) != 0);
      /* the present grid, where the scan's rate is the console's times
       * presents over fields (a rate of its own, as 60 Hz, has none) */
      if (GPU_StockTime() && presents && fields)
      {
         const double console = rhi_console_timing_fps();
         unsigned a = presents, b = fields;
         while (b)
         {
            const unsigned t = a % b;
            a = b;
            b = t;
         }
         GPU_SetStockGrid(fabs(patch_manager_rate(console)
                  - console * presents / fields) < 1e-6 * console
               ? fields / a : 0);
      }
      /* another number of presents a field: the scan back on the
       * console's grid */
      if (was && GPU_StockTime() && (presents != last_presents
               || fields != last_fields))
         GPU_StockReanchor();
      last_presents = presents;
      last_fields   = fields;
   }
   /* and the console's own when every patch is out and nothing free is
    * open (after its own time has gone back to the scan) */
   if (cpu_free_capable && !patch_manager_any_in() && !CPU_FreeBusy()
         && !GPU_StockTime())
      CPU_SetFreeCapable(false);
   if (changed)
   {
      check_cpu_freq_scale();
      check_gpu_overclock();
      patch_manager_timing_dirty = true;
   }
   /* a part of the game that needs a faster CPU came in or went */
   else if (cpu_percent != patch_manager_cpu_percent())
      check_cpu_freq_scale();
   /* the patches' code takes none of the console's time */
   CPU_SetFreeRanges(lo, len,
         patch_manager_free_ranges(lo, len, CPU_FREE_RANGES));
   CPU_SetGameWord(patch_manager_game_word);
}

static void check_variables(bool startup)
{
   struct retro_variable var = {0};

   /* Options change what the GPU thread's drawing reads */
   GPU_ThreadSettle();

   /* Widescreen (Hint) and its Mode Type, before the Patch Manager's
    * options: a widescreen patch set to Auto takes the hint's aspect */
   widescreen_read_hint();

   /* The Patch Manager's options, before the clocks they bear on */
   if (patch_manager_check_variables() && !startup)
      patch_manager_timing_dirty = true;

   var.key = BEETLE_OPT(gpu_thread);
   psx_gpu_thread = -1;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "disabled"))
         psx_gpu_thread = 0;
      else if (var.value[0] >= '1' && var.value[0] <= '8')
         psx_gpu_thread = var.value[0] - '0';
   }

   /* Read before refreshing either renderer, so an option change cannot
    * rebuild storage using the previous frame's drawing policy. */
   psx_internal_color_mode = PSX_INTERNAL_COLOR_16BPP;
   var.key = BEETLE_OPT(depth);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "native"))
         psx_internal_color_mode = PSX_INTERNAL_COLOR_NATIVE;
      else if (!strcmp(var.value, "32bpp"))
         psx_internal_color_mode = PSX_INTERNAL_COLOR_32BPP;
   }

   var.key = BEETLE_OPT(compatibility_settings);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      compatibility_settings_enabled = strcmp(var.value, "disabled") != 0;
   else
      compatibility_settings_enabled = true;

   /* Region default fallback (used by CalcDiscSCEx() for non-disc
    * content like raw PS-X EXEs, and for any disc whose region cannot
    * be determined from SYSTEM.CNF / "Licensed by" header).  Disc
    * region detection still wins for normal CD content.  Read on
    * startup only -- changing region implies a different BIOS file and
    * a fresh GPU_Init(), neither of which we can do mid-session. */
   if (startup)
   {
      var.key = BEETLE_OPT(region);
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "ntsc-j"))
            setting_region_default = 0; /* REGION_JP */
         else if (!strcmp(var.value, "ntsc-u"))
            setting_region_default = 1; /* REGION_NA */
         else if (!strcmp(var.value, "pal"))
            setting_region_default = 2; /* REGION_EU */
         else
            setting_region_default = 1; /* "auto" -> NA fallback */
      }
   }

#ifndef EMSCRIPTEN
   var.key = BEETLE_OPT(cd_access_method);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "sync") == 0)
      {
         cdimagecache = false;
         cd_async = false;
      }
      else if (strcmp(var.value, "async") == 0)
      {
         cdimagecache = false;
         cd_async = true;
      }
      else if (strcmp(var.value, "precache") == 0)
      {
         cdimagecache = true;
         cd_async = false;
      }
   }
#endif

#ifdef HAVE_LIGHTREC
   var.key = BEETLE_OPT(cpu_dynarec);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "execute") == 0)
         psx_dynarec = DYNAREC_EXECUTE;
      else if (strcmp(var.value, "run_interpreter") == 0)
         psx_dynarec = DYNAREC_RUN_INTERPRETER;
      else
         psx_dynarec = DYNAREC_DISABLED;
   }
   else
      psx_dynarec = DYNAREC_DISABLED;

   var.key = BEETLE_OPT(dynarec_invalidate);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "full") == 0)
         psx_dynarec_invalidate = false;
      else if (strcmp(var.value, "dma") == 0)
         psx_dynarec_invalidate = true;
   }
   else
      psx_dynarec_invalidate = false;

   var.key = BEETLE_OPT(dynarec_op_cycles);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      psx_dynarec_op_cycles = (strcmp(var.value, "1") == 0) ? 1 : 2;
   else
      psx_dynarec_op_cycles = 2;

   var.key = BEETLE_OPT(dynarec_spgp_opt);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         psx_dynarec_spgp_opt = true;
      else if (strcmp(var.value, "disabled") == 0)
         psx_dynarec_spgp_opt = false;
   }
   else
      psx_dynarec_spgp_opt = false;

   var.key = BEETLE_OPT(dynarec_eventcycles);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
	EventCycles = atoi(var.value);
   }
   else
      EventCycles = 128;

   var.key = BEETLE_OPT(dynarec_spu_samples);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
	spu_samples = atoi(var.value);
   }
   else
      spu_samples = 1;
#endif

   var.key = BEETLE_OPT(spu_silent_voice);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      psx_spu_silent_voice_opt = strcmp(var.value, "disabled") != 0;
   else
      psx_spu_silent_voice_opt = true;

   check_cpu_freq_scale();

   var.key = BEETLE_OPT(gte_overclock);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         psx_gte_overclock = true;
      else if (strcmp(var.value, "disabled") == 0)
         psx_gte_overclock = false;
   }
   else
      psx_gte_overclock = false;

   check_gpu_overclock();

   var.key = BEETLE_OPT(skip_bios);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         psx_skipbios = 1;
      else
         psx_skipbios = 0;
   }

   var.key = BEETLE_OPT(override_bios);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "disabled"))
      {
         override_bios = 0;
      }
      else if (!strcmp(var.value, "psxonpsp"))
	  {
         override_bios = 1;
      }
      else if (!strcmp(var.value, "ps1_rom"))
      {
         override_bios = 2;
      }
      else if (!strcmp(var.value, "openbios"))
      {
         override_bios = 3;
      }
   }

   widescreen_resolve();

   var.key = BEETLE_OPT(pal_video_timing_override);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      bool want_fast_pal = (strcmp(var.value, "enabled") == 0);

      if (want_fast_pal != fast_pal) {
         fast_pal = want_fast_pal;
         has_new_timing = true;
         GPU_Unlazy();
      }
   }

   var.key = BEETLE_OPT(analog_calibration);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         input_enable_calibration(true);
      else if (strcmp(var.value, "disabled") == 0)
         input_enable_calibration(false);
   }
   else
      input_enable_calibration(false);

   var.key = BEETLE_OPT(core_timing_fps);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "force_progressive") == 0)
      {
         if (!startup && core_timing_fps_mode != FORCE_PROGRESSIVE_TIMING)
            has_new_timing = true;

         core_timing_fps_mode = FORCE_PROGRESSIVE_TIMING;
      }
      else if (strcmp(var.value, "force_interlaced") == 0)
      {
         if (!startup && core_timing_fps_mode != FORCE_INTERLACED_TIMING)
            has_new_timing = true;

         core_timing_fps_mode = FORCE_INTERLACED_TIMING;
      }
      else // auto toggle setting, timing changes are allowed
      {
         if (!startup && core_timing_fps_mode != AUTO_TOGGLE_TIMING)
            has_new_timing = true;

         core_timing_fps_mode = AUTO_TOGGLE_TIMING;
      }
   }

   var.key = BEETLE_OPT(aspect_ratio);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "corrected"))
      {
         if (!startup && aspect_ratio_setting != 0)
            has_new_geometry = true;
         aspect_ratio_setting = 0;
      }
      else if (!strcmp(var.value, "uncorrected"))
      {
         if (!startup && aspect_ratio_setting != 1)
            has_new_geometry = true;
         aspect_ratio_setting = 1;
      }
      else if (!strcmp(var.value, "4:3"))
      {
         if (!startup && aspect_ratio_setting != 2)
            has_new_geometry = true;
         aspect_ratio_setting = 2;
      }
      else if (!strcmp(var.value, "ntsc"))
      {
         if (!startup && aspect_ratio_setting != 3)
            has_new_geometry = true;
         aspect_ratio_setting = 3;
      }
	  else if (!strcmp(var.value, "16:9"))
      {
         if (!startup && aspect_ratio_setting != 4)
            has_new_geometry = true;
         aspect_ratio_setting = 4;
      }
   }

   /* Analog video path. Deliberately read on every check_variables, not just
    * at startup: nothing about it needs a restart. The pipelines are built at
    * init whatever the setting is, the intermediates are per-frame, and the
    * option only selects which branch the scanout takes - so gating it behind
    * `if (startup)` just meant toggling it in the menu appeared to do nothing
    * until the core was reloaded. */
   var.key = BEETLE_OPT(src_primaries);
   psx_src_primaries = 0;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "auto"))
         psx_src_primaries = content_is_pal ? 2 : 1;
      else if (!strcmp(var.value, "smptec"))
         psx_src_primaries = 1;
      else if (!strcmp(var.value, "ebu"))
         psx_src_primaries = 2;
      else if (!strcmp(var.value, "ntsc1953"))
         psx_src_primaries = 3;
   }

   var.key = BEETLE_OPT(black_setup);
   psx_black_setup = 0;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "lifted"))
         psx_black_setup = 1;
      else if (!strcmp(var.value, "crushed"))
         psx_black_setup = 2;
   }

   var.key = BEETLE_OPT(phase_error);
   psx_phase_error = 0.0f;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      psx_phase_error = (float)atoi(var.value) / 360.0f;

   var.key = BEETLE_OPT(video_cable);
   psx_video_cable = 0;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "svideo"))
         psx_video_cable = 1;
      else if (!strcmp(var.value, "composite"))
         psx_video_cable = 2;
      else if (!strcmp(var.value, "rf"))
         psx_video_cable = 3;
      else if (!strcmp(var.value, "rgb"))
         psx_video_cable = 4;
   }

#ifdef HAVE_HDR_TRANSFORM
   /* Display Transform, its parameters and the post effects (HDR output
    * only). Read on every update, not just at startup: all of it is
    * consumed per frame, so a change applies on the next frame. */
   check_display_transform_variables();
#endif

   if (startup)
   {
      /* HDR engages after the selected renderer negotiates with the frontend. */
      reset_hdr_output_state();

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
      /* Record the requested output color format. This is only the
       * user's *request*; HDR is not engaged here. Whether it actually
       * takes effect is decided after rhi_intf_open, once the hardware
       * renderer and frontend accept HDR10. Software and rejected HDR
       * requests leave psx_hdr_active false and use the selected SDR
       * color policy. The output-format option requires a restart. */
      var.key = BEETLE_OPT(color_format);
      psx_color_format = PSX_COLOR_FORMAT_24BIT;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "30bit_hdr"))
            psx_color_format = PSX_COLOR_FORMAT_30BIT_HDR;
         else if (!strcmp(var.value, "64bit_scrgb"))
            psx_color_format = PSX_COLOR_FORMAT_64BIT_SCRGB;
      }

      /* Reference SDR transfer for the HDR encode (Vulkan HDR path only).
       * Inert unless the HDR scanout is actually engaged. */
      var.key = BEETLE_OPT(hdr_sdr_gamma);
      psx_hdr_sdr_eotf = 0;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "gamma22"))
            psx_hdr_sdr_eotf = 1;
         else if (!strcmp(var.value, "srgb"))
            psx_hdr_sdr_eotf = 2;
      }

      /* HDR additive/subtractive source clamp (Vulkan HDR path only): 0 clamps
       * the modulated source to reference white, 1 leaves it hot. */
      var.key = BEETLE_OPT(hdr_overbright);
      psx_hdr_overbright_hot = 0;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "hot"))
            psx_hdr_overbright_hot = 1;
      }


      /* HDR true multi-pass blending (Vulkan HDR path only): 1 routes
       * non-masked subtractive prims through the per-primitive programmable
       * blend path, 0 keeps fixed-function subtract plus a zero-floor pass.
       * Safe to toggle at runtime; consulted per flush. */
      var.key = BEETLE_OPT(hdr_multipass);
      psx_hdr_multipass = 0;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "enabled"))
            psx_hdr_multipass = 1;
      }
#endif

   }
   else
      rhi_intf_refresh_variables();

   /* Software runs at native resolution on hardware fallback. A pending
    * Renderer menu change takes effect only when the next content loads. */
   psx_gpu_software_scale = software_render_requested ?
         psx_requested_resolution(environ_cb) : 1;

   var.key = BEETLE_OPT(dither_mode);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "1x(native)") == 0)
         psx_gpu_dither_mode = DITHER_NATIVE;
      else if (strcmp(var.value, "internal resolution") == 0)
         psx_gpu_dither_mode = DITHER_UPSCALED;
      else if (strcmp(var.value, "disabled") == 0)
         psx_gpu_dither_mode = DITHER_OFF;
   }
   else
      psx_gpu_dither_mode = DITHER_NATIVE;

   // iCB: PGXP settings
   var.key = BEETLE_OPT(pgxp_mode);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         psx_pgxp_mode = PGXP_MODE_NONE;
      else if (strcmp(var.value, "memory only") == 0)
         psx_pgxp_mode = PGXP_MODE_MEMORY | PGXP_MODE_GTE;
      else if (strcmp(var.value, "memory + CPU") == 0)
         psx_pgxp_mode = PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_MODE_CPU;
   }
   else
      psx_pgxp_mode = PGXP_MODE_NONE;

   var.key = BEETLE_OPT(pgxp_2d_tol);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         psx_pgxp_2d_tol = -1;
      else
         psx_pgxp_2d_tol = atoi(var.value);
   }
   else
      psx_pgxp_2d_tol = -1;

   var.key = BEETLE_OPT(pgxp_vertex);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         psx_pgxp_vertex_caching = PGXP_MODE_NONE;
      else if (strcmp(var.value, "enabled") == 0)
         psx_pgxp_vertex_caching = PGXP_VERTEX_CACHE;
   }
   else
      psx_pgxp_vertex_caching = PGXP_MODE_NONE;

   var.key = BEETLE_OPT(pgxp_texture);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         psx_pgxp_texture_correction = PGXP_MODE_NONE;
      else if (strcmp(var.value, "enabled") == 0)
         psx_pgxp_texture_correction = PGXP_TEXTURE_CORRECTION;
   }
   else
      psx_pgxp_texture_correction = PGXP_MODE_NONE;
   // \iCB

   if (startup)
   {
      var.key = BEETLE_OPT(pgxp_depth_buffer);
      psx_pgxp_depth_buffer = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) &&
            var.value && strcmp(var.value, "enabled") == 0;
   }

   var.key = BEETLE_OPT(pgxp_nclip);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         psx_pgxp_nclip = PGXP_MODE_NONE;
      else if (strcmp(var.value, "enabled") == 0)
         psx_pgxp_nclip = PGXP_NCLIP_IMPL;
   }
   else
      psx_pgxp_nclip = PGXP_MODE_NONE;

   var.key = BEETLE_OPT(line_render);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         line_render_mode = 0;
      else if (strcmp(var.value, "default") == 0)
         line_render_mode = 1;
      else if (strcmp(var.value, "aggressive") == 0)
         line_render_mode = 2;
   }

   var.key = BEETLE_OPT(filter);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int old_filter_mode = filter_mode;
      if (strcmp(var.value, "nearest") == 0)
         filter_mode = 0;
      else if (strcmp(var.value, "xBR") == 0)
         filter_mode = 1;
      else if (strcmp(var.value, "SABR") == 0)
         filter_mode = 2;
      else if (strcmp(var.value, "bilinear") == 0)
         filter_mode = 3;
      else if (strcmp(var.value, "3-point") == 0)
         filter_mode = 4;
      else if (strcmp(var.value, "JINC2") == 0)
         filter_mode = 5;

      if(filter_mode != old_filter_mode)
      {
         /* opaque_check / semitrans_check were set here; both were
          * write-only globals with no remaining readers (the
          * renderer cleanup path that consumed them was removed
          * long ago). Removed. */
         old_filter_mode = filter_mode;
      }
   }

   var.key = BEETLE_OPT(analog_toggle);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if ((strcmp(var.value, "disabled") == 0)
            && setting_psx_analog_toggle)
      {
         setting_psx_analog_toggle = 0;
         setting_apply_analog_toggle = true;
         setting_apply_analog_default = false;
      }
      else if ((strcmp(var.value, "enabled") == 0)
            && (!setting_psx_analog_toggle || setting_apply_analog_default))
      {
         setting_psx_analog_toggle = 1;
         setting_apply_analog_toggle = true;
         setting_apply_analog_default = false;
      }
      else if ((strcmp(var.value, "enabled-analog") == 0)
            && (!setting_psx_analog_toggle || !setting_apply_analog_default))
      {
         setting_psx_analog_toggle = 1;
         setting_apply_analog_toggle = true;
         setting_apply_analog_default = true;
      }

      /* No need to apply if going to do it in InitCommon */
      if (startup)
         setting_apply_analog_toggle = false;
   }

   var.key = BEETLE_OPT(analog_toggle_combo);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "l1+l2+r1+r2+start+select") == 0)
      {
         analog_combo[0] = 0x09;
         analog_combo[1] = 0x0f;
      }
      else if (strcmp(var.value, "l1+r1+select") == 0)
      {
         analog_combo[0] = 0x01;
         analog_combo[1] = 0x0c;
      }
      else if (strcmp(var.value, "l1+r1+start") == 0)
      {
         analog_combo[0] = 0x08;
         analog_combo[1] = 0x0c;
      }
      else if (strcmp(var.value, "l1+r1+l3") == 0)
      {
         analog_combo[0] = 0x02;
         analog_combo[1] = 0x0c;
      }
      else if (strcmp(var.value, "l1+r1+r3") == 0)
      {
         analog_combo[0] = 0x04;
         analog_combo[1] = 0x0c;
      }
      else if (strcmp(var.value, "l2+r2+select") == 0)
      {
         analog_combo[0] = 0x01;
         analog_combo[1] = 0x03;
      }
      else if (strcmp(var.value, "l2+r2+start") == 0)
      {
         analog_combo[0] = 0x08;
         analog_combo[1] = 0x03;
      }
      else if (strcmp(var.value, "l2+r2+l3") == 0)
      {
         analog_combo[0] = 0x02;
         analog_combo[1] = 0x03;
      }
      else if (strcmp(var.value, "l2+r2+r3") == 0)
      {
         analog_combo[0] = 0x04;
         analog_combo[1] = 0x03;
      }
      else if (strcmp(var.value, "l3+r3") == 0)
      {
         analog_combo[0] = 0x06;
         analog_combo[1] = 0x00;
      }
   }

   var.key = BEETLE_OPT(analog_toggle_hold);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      analog_combo_hold = atoi(var.value);
   }

   var.key = BEETLE_OPT(crosshair_color_p1);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "red") == 0)
         setting_crosshair_color_p1 = 0xFF0000;
      else if (strcmp(var.value, "blue") == 0)
         setting_crosshair_color_p1 = 0x0080FF;
      else if (strcmp(var.value, "green") == 0)
         setting_crosshair_color_p1 = 0x00FF00;
      else if (strcmp(var.value, "orange") == 0)
         setting_crosshair_color_p1 = 0xFF8000;
      else if (strcmp(var.value, "yellow") == 0)
         setting_crosshair_color_p1 = 0xFFFF00;
      else if (strcmp(var.value, "cyan") == 0)
         setting_crosshair_color_p1 = 0x00FFFF;
      else if (strcmp(var.value, "pink") == 0)
         setting_crosshair_color_p1 = 0xFF00FF;
      else if (strcmp(var.value, "purple") == 0)
         setting_crosshair_color_p1 = 0x8000FF;
      else if (strcmp(var.value, "black") == 0)
         setting_crosshair_color_p1 = 0x000000;
      else if (strcmp(var.value, "white") == 0)
         setting_crosshair_color_p1 = 0xFFFFFF;
   }

   var.key = BEETLE_OPT(crosshair_color_p2);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "red") == 0)
         setting_crosshair_color_p2 = 0xFF0000;
      else if (strcmp(var.value, "blue") == 0)
         setting_crosshair_color_p2 = 0x0080FF;
      else if (strcmp(var.value, "green") == 0)
         setting_crosshair_color_p2 = 0x00FF00;
      else if (strcmp(var.value, "orange") == 0)
         setting_crosshair_color_p2 = 0xFF8000;
      else if (strcmp(var.value, "yellow") == 0)
         setting_crosshair_color_p2 = 0xFFFF00;
      else if (strcmp(var.value, "cyan") == 0)
         setting_crosshair_color_p2 = 0x00FFFF;
      else if (strcmp(var.value, "pink") == 0)
         setting_crosshair_color_p2 = 0xFF00FF;
      else if (strcmp(var.value, "purple") == 0)
         setting_crosshair_color_p2 = 0x8000FF;
      else if (strcmp(var.value, "black") == 0)
         setting_crosshair_color_p2 = 0x000000;
      else if (strcmp(var.value, "white") == 0)
         setting_crosshair_color_p2 = 0xFFFFFF;
   }

   var.key = BEETLE_OPT(enable_multitap_port1);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         setting_psx_multitap_port_1 = true;
      else if (strcmp(var.value, "disabled") == 0)
         setting_psx_multitap_port_1 = false;
   }

   var.key = BEETLE_OPT(enable_multitap_port2);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         setting_psx_multitap_port_2 = true;
      else if (strcmp(var.value, "disabled") == 0)
         setting_psx_multitap_port_2 = false;
   }

   var.key = BEETLE_OPT(mouse_sensitivity);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      input_set_mouse_sensitivity(atoi(var.value));

   var.key = BEETLE_OPT(gun_cursor);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "off") == 0)
         input_set_gun_cursor(SETTING_GUN_CROSSHAIR_OFF);
      else if (strcmp(var.value, "cross") == 0)
         input_set_gun_cursor(SETTING_GUN_CROSSHAIR_CROSS);
      else if (strcmp(var.value, "dot") == 0)
         input_set_gun_cursor(SETTING_GUN_CROSSHAIR_DOT);
   }

   var.key = BEETLE_OPT(gun_input_mode);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "lightgun") == 0)
         gun_input_mode = SETTING_GUN_INPUT_LIGHTGUN;
      else if (strcmp(var.value, "touchscreen") == 0)
         gun_input_mode = SETTING_GUN_INPUT_POINTER;
   }
   else
      gun_input_mode = SETTING_GUN_INPUT_LIGHTGUN;

   var.key = BEETLE_OPT(negcon_deadzone);
   input_set_negcon_deadzone(0);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      input_set_negcon_deadzone((int)(atoi(var.value) * 0.01f * NEGCON_RANGE));
   }

   var.key = BEETLE_OPT(negcon_response);
   input_set_negcon_linearity(1);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "quadratic") == 0)
         input_set_negcon_linearity(2);
      else if (strcmp(var.value, "cubic") == 0)
         input_set_negcon_linearity(3);
   }

   // Initial scanline NTSC
   var.key = BEETLE_OPT(initial_scanline);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int new_scanline_value = atoi(var.value);
      if (setting_initial_scanline != new_scanline_value)
      {
         has_new_geometry = true;
         setting_initial_scanline = new_scanline_value;
      }
   }

   // Last scanline NTSC
   var.key = BEETLE_OPT(last_scanline);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int new_scanline_value = atoi(var.value);
      if (setting_last_scanline != new_scanline_value)
      {
         has_new_geometry = true;
         setting_last_scanline = new_scanline_value;
      }
   }

   // Initial scanline PAL
   var.key = BEETLE_OPT(initial_scanline_pal);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int new_scanline_value = atoi(var.value);
      if (setting_initial_scanline_pal != new_scanline_value)
      {
         has_new_geometry = true;
         setting_initial_scanline_pal = new_scanline_value;
      }
   }

   // Last scanline PAL
   var.key = BEETLE_OPT(last_scanline_pal);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int new_scanline_value = atoi(var.value);
      if (setting_last_scanline_pal != new_scanline_value)
      {
         has_new_geometry = true;
         setting_last_scanline_pal = new_scanline_value;
      }
   }

   if(setting_psx_multitap_port_1 && setting_psx_multitap_port_2)
      input_set_player_count(8);
   else if (setting_psx_multitap_port_1 || setting_psx_multitap_port_2)
      input_set_player_count(5);
   else
      input_set_player_count(2);

   /* Memcards (startup only) */
   if (startup)
   {
      var.key = BEETLE_OPT(use_mednafen_memcard0_method);
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "libretro"))
            use_mednafen_memcard0_method = false;
         else if (!strcmp(var.value, "mednafen"))
            use_mednafen_memcard0_method = true;
      }

      var.key = BEETLE_OPT(enable_memcard1);
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "enabled"))
            enable_memcard1 = true;
         else if (!strcmp(var.value, "disabled"))
            enable_memcard1 = false;
      }

      var.key = BEETLE_OPT(shared_memory_cards);
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "enabled"))
         {
            // if(use_mednafen_memcard0_method)
               shared_memorycards = true;
            // else
               // osd_message(3, RETRO_LOG_WARN,
                     // RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
                     // "Memory Card 0 Method not set to Mednafen; shared memory cards could not be enabled.");
         }
         else if (!strcmp(var.value, "disabled"))
         {
            shared_memorycards = false;
         }
      }
   }
   /* End Memcards */

   var.key = BEETLE_OPT(frame_duping);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
      {
         bool can_dupe = false;
         if (environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &can_dupe))
            psx_frame_duping = can_dupe;
      }
      else if (strcmp(var.value, "disabled") == 0)
         psx_frame_duping = false;
   }
   else
      psx_frame_duping = false;

   var.key = BEETLE_OPT(display_internal_fps);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         display_internal_framerate = true;
      else if (strcmp(var.value, "disabled") == 0)
         display_internal_framerate = false;
   }
   else
      display_internal_framerate = false;

   var.key = BEETLE_OPT(display_osd);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "enabled") == 0)
         display_notifications = true;
      else if (strcmp(var.value, "disabled") == 0)
         display_notifications = false;
   }
   else
      display_notifications = true;

   var.key = BEETLE_OPT(crop_overscan);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      int old_crop_overscan = crop_overscan;
      if (strcmp(var.value, "disabled") == 0)
         configured_crop_overscan = 0;
      else if (strcmp(var.value, "static") == 0)
         configured_crop_overscan = 1;
      else if (strcmp(var.value, "smart") == 0)
         configured_crop_overscan = 2;

      if (!patch_manager_widescreen_crop())
         crop_overscan = configured_crop_overscan;
      if (crop_overscan != old_crop_overscan)
         has_new_geometry = true;
   }

   var.key = BEETLE_OPT(image_offset);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         image_offset = 0;
      else
         image_offset = atoi(var.value);
   }

   var.key = BEETLE_OPT(image_crop);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         image_crop = 0;
      else
         image_crop = atoi(var.value);
   }

   var.key = BEETLE_OPT(cd_fastload);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      uint8_t val = var.value[0] - '0';
      if (var.value[1] != 'x')
      {
         val  = (var.value[0] - '0') * 10;
         val += var.value[1] - '0';
      }
      // Value is a multiplier from the native 2x, so we divide by two
      cd_2x_speedup = val / 2;
   }
   else
      cd_2x_speedup = 1;

   var.key = BEETLE_OPT(memcard_left_index);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      memcard_left_index_old = memcard_left_index;
      memcard_left_index     = atoi(var.value);
   }

   var.key = BEETLE_OPT(memcard_right_index);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      memcard_right_index_old = memcard_right_index;
      memcard_right_index     = atoi(var.value);
   }

   var.key = BEETLE_OPT(deinterlacer);
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "bob") == 0)
         Deinterlacer_SetType(&deint, DEINT_BOB);
      else if (strcmp(var.value, "bob_offset") == 0)
         Deinterlacer_SetType(&deint, DEINT_BOB_OFFSET);
      else if (strcmp(var.value, "fastmad") == 0)
         Deinterlacer_SetType(&deint, DEINT_FASTMAD);
      else if (strcmp(var.value, "off") == 0)
         Deinterlacer_SetType(&deint, DEINT_OFF);
      else
         Deinterlacer_SetType(&deint, DEINT_WEAVE);

      psx_gpu_rasterize_both_fields = (Deinterlacer_GetType(&deint) == DEINT_OFF);
      psx_gpu_bob_scanout           = (Deinterlacer_GetType(&deint) == DEINT_BOB);
   }

   apply_compatibility_settings();
}

#ifdef NEED_CD
/* Read an M3U playlist into file_list, recursively expanding any
 * referenced .m3u entries.
 *
 * Two latent issues fixed here:
 *   1. The depth check used post-increment ("depth++"), so the
 *      recursive call received the original depth value. Mutual
 *      recursion (a.m3u -> b.m3u -> a.m3u) could pile up frames
 *      indefinitely. Each frame holds a 2KB linebuf plus a few
 *      std::strings; on PSP/Vita-class devices with small stacks
 *      that would overflow.
 *   2. The self-reference check (efp == path) only caught direct
 *      cycles, not mutual ones. The depth limit now bounds total
 *      recursion regardless, lowered from 99 to 8 since any
 *      legitimate playlist fits well within that. */
#define M3U_MAX_DEPTH 8

/* Total .m3u files expanded across the whole tree, not per branch.
 *
 * The depth limit alone bounds how deep the recursion goes, not how much
 * work it does: a playlist whose entries are themselves playlists fans
 * out multiplicatively, so eight levels of eight entries is 8^8 - about
 * 16.7 million ReadM3U calls - from nine files totalling a few hundred
 * bytes. Measured at 98 seconds, and it produces no entries at all;
 * raising the fan-out to twenty puts it past 10^10 and it never returns.
 * The files come with a downloaded multi-disc set like any other sidecar,
 * so this is reachable without the user doing anything unusual.
 *
 * Sixty-four is far above any real playlist - a multi-disc release is one
 * m3u listing a handful of cues - while bounding the work regardless of
 * how the tree is shaped. */
#define M3U_MAX_FILES 64

static void ReadM3U_r(string_vec_t *file_list, const char *path,
      unsigned depth, unsigned *files_seen)
{
   char  dir_path[4096];
   char  linebuf[2048];
   RFILE *fp;

   if (depth >= M3U_MAX_DEPTH)
   {
      log_cb(RETRO_LOG_ERROR, "M3U recursion limit (%u) reached at \"%s\"\n",
            M3U_MAX_DEPTH, path);
      return;
   }

   if (++(*files_seen) > M3U_MAX_FILES)
   {
      log_cb(RETRO_LOG_ERROR,
            "M3U expansion limit (%u files) reached at \"%s\"\n",
            M3U_MAX_FILES, path);
      return;
   }

   fp = filestream_open(path, RETRO_VFS_FILE_ACCESS_READ,
         RETRO_VFS_FILE_ACCESS_HINT_NONE);

   if (!fp)
      return;

   MDFN_GetFilePathComponents_c(path,
         dir_path, sizeof(dir_path),
         NULL, 0, NULL, 0);

   while (filestream_gets(fp, linebuf, sizeof(linebuf)))
   {
      char efp_buf[4096];
      size_t efp_len;

      if(linebuf[0] == '#')
         continue;
      string_trim_whitespace_right(linebuf);
      if(linebuf[0] == 0)
         continue;

      MDFN_EvalFIP_c(dir_path, linebuf, efp_buf, sizeof(efp_buf));

      efp_len = strlen(efp_buf);

      if(efp_len >= 4 && !strcmp(efp_buf + efp_len - 4, ".m3u"))
      {
         if(!strcmp(efp_buf, path))
         {
            log_cb(RETRO_LOG_ERROR, "M3U at \"%s\" references self.\n", efp_buf);
            goto end;
         }

         /* Pre-increment so the depth limit actually trips. */
         ReadM3U_r(file_list, efp_buf, depth + 1, files_seen);
      }
      else
         sv_push(file_list, efp_buf);
   }

end:
   filestream_close(fp);
}

static void ReadM3U(string_vec_t *file_list, const char *path, unsigned depth)
{
   unsigned files_seen = 0;
   ReadM3U_r(file_list, path, depth, &files_seen);
}

// TODO: LoadCommon()

/* Tear down the per-game disc state (CDIF array + the image
 * path/label vectors + the initial-index hint).  Call this from
 * every error path in MDFNI_LoadCD and from retro_unload_game so
 * three previously-duplicated cleanup blocks - which all also got
 * the broken `delete` wrong - share one correct implementation. */
static void clear_disc_state(void)
{
   cdif_array_clear(&cdifs);
   disc_compatibility_resize(0);
   compatibility_runtime_ready = false;
   compatibility_disc_serial[0] = '\0';
   compatibility_game = NULL;
   cd_speedup_compat_max = 0;
   gpu_fbwrite_fifo_delay = false;
   input_set_controller_port_compatibility(
         0, BEETLE_DB_CTRL_NONE);

   disk_control_ext_info.initial_index = 0;
   (free(disk_control_ext_info.initial_path), disk_control_ext_info.initial_path = NULL);
   sv_clear(&disk_control_ext_info.image_paths);
   sv_clear(&disk_control_ext_info.image_labels);
}

static bool MDFNI_LoadCD(const char *devicename)
{
   size_t devicename_len;
   bool   load_ok = true;

   log_cb(RETRO_LOG_INFO, "Loading \"%s\"\n", devicename);

   if (!devicename)
      return false;

   devicename_len = strlen(devicename);

   if (devicename_len > 4 && !strcasecmp(devicename + devicename_len - 4, ".m3u"))
   {
      unsigned i;
      ReadM3U(&disk_control_ext_info.image_paths, devicename, 0);

      for (i = 0; i < disk_control_ext_info.image_paths.count; i++)
      {
         char image_label[4096];
         bool success = true;
         CDIF *image  = CDIF_Open(&success,
               disk_control_ext_info.image_paths.items[i], false, cdimagecache);

         if (!success || !image)
         {
            log_cb(RETRO_LOG_ERROR, "Error opening CD: %s\n",
                  disk_control_ext_info.image_paths.items[i]);
            if (image)
               CDIF_Close(image);
            load_ok = false;
            break;
         }

         cdif_array_push(&cdifs, image);

         image_label[0] = '\0';
         extract_basename(image_label,
               disk_control_ext_info.image_paths.items[i],
               sizeof(image_label));
         sv_push(&disk_control_ext_info.image_labels, image_label);
      }
   }
   else if (devicename_len > 4 && !strcasecmp(devicename + devicename_len - 4, ".pbp"))
   {
      bool success = true;
      CDIF *image  = CDIF_Open(&success, devicename, false, cdimagecache);

      if (!success || !image)
      {
         log_cb(RETRO_LOG_ERROR, "Error opening PBP: %s\n", devicename);
         if (image)
            CDIF_Close(image);
         load_ok = false;
      }
      else
      {
         unsigned i;
         CD_IsPBP = true;
         PBP_LoadedDisc = 0;
         cdif_array_push(&cdifs, image);

         /* CDIF_Open() sets PBP_DiscCount, so we can populate
          * image_paths/image_labels here */
         PBP_PhysicalDiscCount = (PBP_DiscCount == 0) ?
               1 : PBP_DiscCount;

         for (i = 0; i < PBP_PhysicalDiscCount; i++)
         {
            /* image_name is at most 4096 - 4 (removing ".pbp")
             * gives label room to add index and quiets gcc warnings */
            char image_name[4092];
            char image_label[4096];
            char idx_suffix[16]; /* " #" + uint up to 10 digits + NUL */

            image_name[0]  = '\0';
            image_label[0] = '\0';

            /* All 'disks' have the same path when using
             * multi-disk PBP files */
            sv_push(&disk_control_ext_info.image_paths, devicename);

            /* Label is name+index. Build the suffix in a small fixed
             * buffer first, then concatenate via strlcpy/strlcat so
             * gcc can see no truncation is possible into image_label. */
            extract_basename(image_name, devicename, sizeof(image_name));
            snprintf(idx_suffix, sizeof(idx_suffix), " #%u", i + 1);
            strlcpy(image_label, image_name, sizeof(image_label));
            strlcat(image_label, idx_suffix, sizeof(image_label));
            sv_push(&disk_control_ext_info.image_labels, image_label);
         }
      }
   }
   else
   {
      char image_label[4096];
      bool success = true;
      bool cache = cdimagecache;
      CDIF *image;

      /* Don't precache if physical cdrom, will take way too long and be unresponsive */
      if (cdimagecache && !strncasecmp(devicename, "cdrom:", 6))
      {
         cache = false;
         log_cb(RETRO_LOG_INFO, "Skipping Pre-Cache due to using physical media: %s\n", devicename);
      }

      image = CDIF_Open(&success, devicename, false, cache);
      if (!success || !image)
      {
         log_cb(RETRO_LOG_ERROR, "Error opening CD: %s\n", devicename);
         if (image)
            CDIF_Close(image);
         /* No partial state has been pushed, so a bare return is
          * still safe here.  Routing through clear_disc_state would
          * be a no-op but stays consistent with the other branches. */
         clear_disc_state();
         return false;
      }

      cdif_array_push(&cdifs, image);

      image_label[0] = '\0';
      sv_push(&disk_control_ext_info.image_paths, devicename);
      extract_basename(image_label, devicename, sizeof(image_label));
      sv_push(&disk_control_ext_info.image_labels, image_label);
   }

   if (!load_ok)
   {
      clear_disc_state();
      return false;
   }

#ifdef DEBUG
   // Print out a track list for all discs.
   for(unsigned i = 0; i < cdifs.count; i++)
   {
      TOC toc;
      TOC_Clear(&toc);

      CDIF_ReadTOC(cdifs.items[i], &toc);

      log_cb(RETRO_LOG_DEBUG, "CD %d Layout:\n", i + 1);

      for(int32_t track = toc.first_track; track <= toc.last_track; track++)
      {
         log_cb(RETRO_LOG_DEBUG, "Track %2d, LBA: %6d  %s\n", track, toc.tracks[track].lba, (toc.tracks[track].control & 0x4) ? "DATA" : "AUDIO");
      }

      log_cb(RETRO_LOG_DEBUG, "Leadout: %6d\n", toc.tracks[100].lba);
   }
#endif

   if(!LoadCD())
   {
      clear_disc_state();
      return false;
   }


   return true;
}
#endif

static bool MDFNI_LoadGame(const char *name)
{
   RFILE *GameFile = NULL;
   size_t name_len;

   if (!name)
      return false;
   name_len = strlen(name);

   if(name_len > 3 && (
      !strcasecmp(name + name_len - 3, "cue") ||
      !strcasecmp(name + name_len - 3, "ccd") ||
      !strcasecmp(name + name_len - 3, "toc") ||
      !strcasecmp(name + name_len - 3, "m3u") ||
      !strcasecmp(name + name_len - 3, "chd") ||
      !strcasecmp(name + name_len - 3, "pbp") ||
      /* Raw track images with no cue/toc sheet: the CD backend
       * synthesizes a single MODE2/2352 data track for these, so
       * route them to the disc loader rather than the PS-X EXE
       * loader (which would reject them as an unknown format). */
      !strcasecmp(name + name_len - 3, "bin") ||
      !strcasecmp(name + name_len - 3, "img") ||
      !strcasecmp(name + name_len - 3, "iso")
      ))
    return MDFNI_LoadCD(name);

   GameFile = filestream_open(name,
         RETRO_VFS_FILE_ACCESS_READ,
         RETRO_VFS_FILE_ACCESS_HINT_NONE);

   if(!GameFile)
      goto error;

   if(Load(name, GameFile) <= 0)
      goto error;

   filestream_close(GameFile);
   GameFile   = NULL;

   return true;

error:
   if (GameFile)
      filestream_close(GameFile);
   GameFile     = NULL;

   return false;
}

static void hdr_metadata_init(struct retro_hdr_metadata *m)
{
   unsigned i;
   m->version           = 1;
   m->size              = sizeof(*m);
   m->output_mode       = 0;
   m->source_formats    = 0;
   m->paper_white_nits  = 0.0f;
   m->max_nits          = 0.0f;
   m->min_nits          = 0.0f;
   m->expand_gamut      = 0;
   m->max_cll           = 0.0f;
   m->max_fall          = 0.0f;
   m->color_primaries   = 0;
   m->transfer_function = 0;
   m->passthrough       = false;
   m->tonemap_operator  = 0;
   for (i = 0; i < sizeof(m->reserved) / sizeof(m->reserved[0]); i++)
      m->reserved[i]    = 0;
}

/* Asks for GET_DISPLAY_METADATA, which carries the HDR block plus the
 * panel's own capabilities, and drops to GET_HDR_METADATA (caps left zero)
 * on a frontend that only has that. Returns false when neither is answered. */
static bool query_hdr_metadata(struct retro_display_metadata *d)
{
   unsigned i;
   d->version                   = 1;
   d->size                      = sizeof(*d);
   d->geo.native_width          = 0;
   d->geo.native_height         = 0;
   d->geo.width_mm              = 0;
   d->geo.height_mm             = 0;
   d->geo.refresh_min_mHz       = 0;
   d->geo.refresh_max_mHz       = 0;
   hdr_metadata_init(&d->hdr);
   d->caps.peak_nits            = 0.0f;
   d->caps.min_nits             = 0.0f;
   d->caps.max_frame_avg_nits   = 0.0f;
   for (i = 0; i < 8; i++)
      d->caps.primaries_xy[i]   = 0;
   d->caps.supported_eotf_mask  = 0;
   d->caps.edid_gamma_x100      = 0;
   d->caps.capability_source    = 0;

   if (hdr_meta_cmd == RETRO_ENVIRONMENT_GET_DISPLAY_METADATA)
   {
      if (environ_cb(RETRO_ENVIRONMENT_GET_DISPLAY_METADATA, d))
         return true;
      hdr_meta_cmd = RETRO_ENVIRONMENT_GET_HDR_METADATA;
   }
   if (hdr_meta_cmd == RETRO_ENVIRONMENT_GET_HDR_METADATA)
   {
      if (environ_cb(RETRO_ENVIRONMENT_GET_HDR_METADATA, &d->hdr))
         return true;
      hdr_meta_cmd = 0;
   }
   return false;
}

/* Moves an answered query into the globals the output encode works from.
 * A zero paper white or peak is ignored rather than letting the encode
 * divide or clamp against nothing. The frontend's own peak and black are
 * its effective targets and win; the panel's measured values fill in only
 * where the frontend reports none. */
static void apply_hdr_metadata(const struct retro_display_metadata *d)
{
   const struct retro_hdr_metadata *h = &d->hdr;
   float black = (h->min_nits > 0.0f) ? h->min_nits : d->caps.min_nits;

   if (h->paper_white_nits > 0.0f)
      psx_hdr_paper_white_nits = h->paper_white_nits;
   if (h->max_nits > 0.0f)
      psx_hdr_max_nits         = h->max_nits;
   else if (d->caps.peak_nits > 0.0f)
      psx_hdr_max_nits         = d->caps.peak_nits;
   hdr_panel_peak_nits         = d->caps.peak_nits;
   if (hdr_peak_option > 0.0f)
      psx_hdr_max_nits         = hdr_peak_option;
   else if (hdr_peak_option < 0.0f && hdr_panel_peak_nits > 0.0f)
      psx_hdr_max_nits         = hdr_panel_peak_nits;
   psx_hdr_expand_gamut        = (int)h->expand_gamut;
   psx_hdr_output_mode         = (int)h->output_mode;

   /* A black at or above paper white is not a black level. */
   if (!(black > 0.0f && black < psx_hdr_paper_white_nits))
      black = 0.0f;
   if (black != hdr_black_nits)
   {
      hdr_black_nits   = black;
      psx_hdr_black_pq = (black > 0.0f) ? hdr_display_pq(black) : 0.0f;
   }

   if (memcmp(psx_hdr_panel_xy, d->caps.primaries_xy, sizeof(psx_hdr_panel_xy)) != 0)
   {
      memcpy(psx_hdr_panel_xy, d->caps.primaries_xy, sizeof(psx_hdr_panel_xy));
      hdr_display_panel_matrix(psx_hdr_panel_xy, psx_hdr_to_panel);
   }
}

/* Memory card file swaps and saves, out of line: each holds a full path
 * buffer, which would otherwise sit in retro_run's frame every frame for a
 * branch taken only when a card is switched or saved. */
static NO_INLINE void memcard_swap_index(unsigned port, int old_index, int new_index)
{
   char ext[MEMCARD_EXT_MAX];
   char memcard[MEMCARD_PATH_MAX];

   /* Save the slot's contents to the previously selected index */
   snprintf(ext, sizeof(ext), "%d.mcr", old_index);
   MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
   FrontIO_SaveMemcardToPath(PSX_FIO, port, memcard, true);

   /* Load the currently selected index into the slot */
   snprintf(ext, sizeof(ext), "%d.mcr", new_index);
   MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
   FrontIO_LoadMemcardFromPath(PSX_FIO, port, memcard, true);
   mc_async_reserve(memcard, 1 << 17);
}

static NO_INLINE void memcard_save_index_async(unsigned port, int index)
{
   char ext[MEMCARD_EXT_MAX];
   char memcard[MEMCARD_PATH_MAX];

   snprintf(ext, sizeof(ext), "%d.mcr", index);
   MDFN_MakeFName(MDFNMKF_SAV, 0, ext, memcard, sizeof(memcard));
   FrontIO_SaveMemcardToPathAsync(PSX_FIO, port, memcard, mc_async_enqueue);
}

/* Per-frame re-query, kept out of line so the metadata block lives in this
 * frame rather than retro_run's. */
static NO_INLINE void refresh_hdr_metadata(void)
{
   struct retro_display_metadata meta;
   if (query_hdr_metadata(&meta))
      apply_hdr_metadata(&meta);
}

/* Finalize the HDR decision once a hardware renderer is confirmed
 * (Vulkan or OpenGL - both carry the fp16 scaled framebuffer and the HDR
 * display encode). HDR is engaged only when the user requested it AND the
 * frontend accepted an HDR pixel format: SCRGB_RGBA16F first when that was
 * requested, then HDR10_2101010. All env queries are read-only and inert on
 * frontends that don't recognise them; rejection falls back to 24-bit. */
static void negotiate_hdr_output(void)
{
   bool        regraded = false;
   const char *asked;

   /* The frontend's paper-white / gamut / output-mode values are cached
    * for the renderer's output stage to encode against, so an HDR frame
    * matches the frontend's own SDR->HDR composition rather than
    * diverging in brightness or saturation. */
   reset_hdr_output_state();
   if (     psx_color_format != PSX_COLOR_FORMAT_30BIT_HDR
         && psx_color_format != PSX_COLOR_FORMAT_64BIT_SCRGB)
      return;
   asked = (psx_color_format == PSX_COLOR_FORMAT_64BIT_SCRGB)
      ? "64-bit scRGB" : "30-bit HDR";

   /* scRGB is offered only to a frontend that lists it in source_formats:
    * one from before RETRO_PIXEL_FORMAT_SCRGB_RGBA16F existed cannot list it,
    * and must not be handed a format number it may accept without
    * understanding. The frontend converts it on the GPU for its own output
    * and applies neither SDR expansion nor a paper-white scale, which is
    * what the passthrough guard below establishes for HDR10, so acceptance
    * alone engages it. Rejection falls through to HDR10. */
   if (psx_color_format == PSX_COLOR_FORMAT_64BIT_SCRGB)
   {
      struct retro_display_metadata meta;
      if (     query_hdr_metadata(&meta)
            && (meta.hdr.source_formats & RETRO_HDR_SOURCE_FORMAT_SCRGB_RGBA16F))
      {
         enum retro_pixel_format scrgbfmt = RETRO_PIXEL_FORMAT_SCRGB_RGBA16F;
         if (environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &scrgbfmt))
         {
            apply_hdr_metadata(&meta);
            psx_hdr_scrgb  = 1;
            psx_hdr_active = true;
         }
      }
   }

   if (!psx_hdr_active)
   {
      /* The confirmed contract (RetroArch gfx/video_driver.c: source_hdr10
       * is set from this pixel format; gfx/drivers/vulkan.c routes it to
       * the HDR passthrough composition, and the HW-render set_image() path
       * feeds the same filter chain): SET_PIXEL_FORMAT(HDR10_2101010) IS
       * the signal that our presented image is PQ Rec.2020. Unlike
       * XRGB2101010, a frontend that cannot present HDR10 must *reject*
       * this format rather than silently down-convert, so a true return is
       * an authoritative "HDR is on and will be presented". On rejection
       * we restore XRGB8888 and fall back to 24-bit. */
      enum retro_pixel_format hdrfmt = RETRO_PIXEL_FORMAT_HDR10_2101010;
      if (environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &hdrfmt))
      {
         struct retro_display_metadata meta;
         bool answered = query_hdr_metadata(&meta);
         /* The output mode is cached for the log and deliberately not
          * compensated for. libretro.h notes that a linear Rec.709 (scRGB)
          * swapchain rotates Rec.2020 -> Rec.709 on the way, but that
          * rotation is exactly the inverse of the container
          * reinterpretation: for emitted samples X the perceived colour is
          * M_2020 * X under PQ and M_709 * M_2020->709 * X = M_2020 * X under
          * scRGB. Identical, and that holds for the deliberate mis-mappings
          * the Colour Boost modes rely on too, since the boost is baked into
          * X either way. Kept in case that analysis is ever shown wrong, as
          * no scRGB frontend has been available to test against. */

         /* The encode places absolute luminance itself, so it relies on the
          * frontend presenting the frame untouched. A frontend that is
          * presenting HDR but says it will apply its own paper-white scale,
          * curve or gamut expansion to HDR10 input would grade the picture a
          * second time; the 24-bit path is then the correct one, since that
          * is exactly the SDR content its composition is built for. With
          * output mode 0 nothing is being presented yet (RetroArch answers
          * that until its video driver is up), so passthrough says nothing
          * and HDR stays engaged. */
         if (answered && meta.hdr.output_mode != 0 && !meta.hdr.passthrough)
         {
            enum retro_pixel_format sdrfmt = RETRO_PIXEL_FORMAT_XRGB8888;
            environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &sdrfmt);
            regraded = true;
         }
         else
         {
            if (answered)
               apply_hdr_metadata(&meta);
            psx_hdr_active = true;
         }
      }
      else
      {
         /* Rejected: restore the SDR frame format the SW-fallback path
          * (FMV / software framebuffer) still uses. */
         enum retro_pixel_format sdrfmt = RETRO_PIXEL_FORMAT_XRGB8888;
         environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &sdrfmt);
      }
   }

   /* Precise colour and linear-light fog are derived from the accepted
    * output mode, not the user's request. They feed primitive generation
    * as well as both hardware renderers, so a rejected request must leave
    * them off just like the standard 24-bit path. */
   psx_pgxp_color = psx_hdr_active;
   psx_pgxp_fog   = psx_hdr_active;

   if (log_cb)
   {
      log_cb(RETRO_LOG_INFO,
            "[Color Format] %s requested: %s (paper white %.0f nits, gamut %d, output mode %d).\n",
            asked,
            !psx_hdr_active ? (regraded
               ? "frontend would re-grade HDR10 input - falling back to 24-bit"
               : "rejected by frontend - falling back to 24-bit")
            : psx_hdr_scrgb ? "engaged as scRGB FP16"
            : "engaged as HDR10",
            psx_hdr_paper_white_nits, psx_hdr_expand_gamut, psx_hdr_output_mode);
      log_cb(RETRO_LOG_INFO, "[HDR] Display peak: %.0f nits, black %.3f nits, panel gamut %s\n",
            psx_hdr_max_nits, hdr_black_nits,
            psx_hdr_to_panel[0] != 0.0f ? "mapped" : "unknown");
   }
}

bool retro_load_game(const struct retro_game_info *info)
{
   char tocbasepath[4096];
   enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
   int r;
   unsigned disc_region;
   enum force_renderer_type renderer_request;
   bool ret;
   struct retro_core_option_display option_display;

   if (!info || !info->path)
      return false;

   input_init_env(environ_cb);

   if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt))
      return false;

   extract_basename(retro_cd_base_name,       info->path, sizeof(retro_cd_base_name));
   extract_directory(retro_cd_base_directory, info->path, sizeof(retro_cd_base_directory));

   r = snprintf(tocbasepath, sizeof(tocbasepath), "%s%c%s.toc", retro_cd_base_directory, retro_slash, retro_cd_base_name);

   if (r >= 0 && r < (int)sizeof(tocbasepath) && filestream_exists(tocbasepath))
      snprintf(retro_cd_path, sizeof(retro_cd_path), "%s", tocbasepath);
   else
      snprintf(retro_cd_path, sizeof(retro_cd_path), "%s", info->path);

   renderer_request = rhi_intf_get_renderer_request();
   /* (the Direct3D 9 renderer keeps the software rasterizer at native
    * resolution and has the internal resolution for its own) */
   software_render_requested = renderer_request == FORCE_SOFTWARE;
   check_variables(true);

   if (!MDFNI_LoadGame(retro_cd_path))
      return false;


   /* The software surface size depends on the display standard. */
   disc_region = CalcDiscSCEx();
   select_disc_compatibility();
   content_is_pal = (disc_region == REGION_EU);

   /* The disc's patches, their options, and the clocks those change */
   patch_manager_set_ram_size(MainRAM->size);
   patch_manager_set_game(patch_manager_find(compatibility_disc_serial));
   if (patch_manager_game())
   {
      patch_manager_set_pal(content_is_pal);
      patch_memory_map(true);
      patch_manager_set_options();
      patch_manager_check_variables();
      widescreen_resolve();
      apply_visible_scanlines();
      check_cpu_freq_scale();
      check_gpu_overclock();
   }
   apply_compatibility_settings();
   apply_pgxp_settings();
   GPU_SoftwareSnapshotEnable(state_lifetime);

   input_init();

   boot = false;

   frame_count = 0;
   internal_frame_count = 0;

   ret = rhi_intf_open(content_is_pal, renderer_request);

   if (rhi_intf_is_type() == RHI_SOFTWARE)
   {
      MDFN_Surface *replacement = new_software_surface(GPU_get_upscale_factor());
      if (!replacement)
      {
         log_cb(RETRO_LOG_ERROR, "Could not allocate the software display surface.\n");
         retro_unload_game();
         return false;
      }
      replace_software_surface(replacement);
   }
   else
      replace_software_surface(NULL);

   update_resolution_visibility(true);

   /* The effective renderer can differ after a hardware fallback. */
   apply_pgxp_settings();

   /* Hide irrelevant core options */
   switch (rhi_intf_is_type())
   {
      case RHI_SOFTWARE:
      {
         struct retro_core_option_display option_display;
         option_display.visible = false;

         option_display.key = BEETLE_OPT(renderer_software_fb);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(scaled_uv_offset);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(display_vram);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         /* pgxp_texture is no longer hidden in SW mode: the SW
          * rasteriser implements perspective-correct texturing
          * via the precise[2] (w) PGXP carries on every vertex.
          * pgxp_vertex below stays hidden - it's still HW-only. */

         /* The Direct3D 9 renderer has the rasterizer beneath it, and
          * filters, takes PGXP's positions, lays out its frame itself and
          * keeps what it draws in a picture of its own. */
         if (rhi_intf_on_d3d9())
         {
            option_display.key = BEETLE_OPT(image_offset);
            environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
            break;
         }
         option_display.key = BEETLE_OPT(track_textures);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(dump_textures);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(replace_textures);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(mdec_yuv);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(msaa);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(adaptive_smoothing);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(super_sampling);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(depth);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(pgxp_vertex);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(filter);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(filter_exclude_sprite);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(filter_exclude_2d_polygon);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         option_display.key = BEETLE_OPT(image_offset_cycles);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         break;
      }
      case RHI_OPENGL:
      {
         struct retro_core_option_display option_display;
         option_display.visible = false;

         negotiate_hdr_output();


         /* Track/Dump/Replace Textures are NOT hidden here any more: the
          * GL backend drives the same shared tracker (rhi/rhi_tt.c) as the
          * Vulkan one, and rhi_lib_gl.c's retro_refresh_variables() owns
          * the dependent visibility of Dump/Replace (they follow Track
          * Textures, exactly as on Vulkan). Hiding them here dated from
          * when tracking was Vulkan-only and merely made the whole feature
          * unreachable on an OpenGL frontend. */

         option_display.key = BEETLE_OPT(image_offset);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         option_display.key = BEETLE_OPT(frame_duping);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         break;
      }
      case RHI_VULKAN:
      {
         struct retro_core_option_display option_display;
         option_display.visible = false;

         negotiate_hdr_output();

         option_display.key = BEETLE_OPT(image_offset);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         break;
      }
   }

   /* Hide irrelevant scanline core options for current content */
   option_display.visible = false;
   if (content_is_pal)
   {
      option_display.key = BEETLE_OPT(initial_scanline);
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      option_display.key = BEETLE_OPT(last_scanline);
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }
   else
   {
      option_display.key = BEETLE_OPT(initial_scanline_pal);
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      option_display.key = BEETLE_OPT(last_scanline_pal);
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }

   /* Publish the memory map so frontends (RetroAchievements, cheat
    * search, debuggers) can read the console's address space. Main RAM
    * was always reachable via RETRO_MEMORY_SYSTEM_RAM, but the 1KB
    * scratchpad at 0x1F800000 was not exposed anywhere; games such as
    * the Rockman Complete Works ports keep lives/health/ammo there.
    * RetroAchievements maps the scratchpad immediately after main RAM
    * using these two descriptors in order. */
   if (MainRAM && ScratchRAM)
   {
      struct retro_memory_descriptor descs[2];
      struct retro_memory_map mmap;

      memset(descs, 0, sizeof(descs));

      descs[0].flags  = RETRO_MEMDESC_SYSTEM_RAM;
      descs[0].ptr    = MainRAM->data8;
      descs[0].start  = 0x00000000;
      descs[0].len    = MainRAM->size;
      descs[0].select = 0;

      descs[1].flags  = RETRO_MEMDESC_SYSTEM_RAM;
      descs[1].ptr    = ScratchRAM->data8;
      descs[1].start  = 0x1F800000;
      descs[1].len    = 1024;
      descs[1].select = 0;

      mmap.descriptors     = descs;
      mmap.num_descriptors = 2;

      environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &mmap);
   }

   /* Video CD mode selection.
    *
    * BOARD mode requires the 1 MB SCPH-5903 kernel, because the player UI
    * and the transport logic live in that ROM; we only stand in for the
    * daughterboard.  With any other kernel the disc still plays, but we
    * have to supply the player as well, so fall through to full HLE.
    * A non-VCD disc leaves the subsystem off entirely and costs nothing. */
   {
      VCD_DiscInfo vi;

      CDIF *vcd_cdif = (cdifs_loaded && cdifs.count > 0) ? cdifs.items[0] : NULL;

      if (vcd_cdif && VCD_ProbeDisc(vcd_cdif, &vi) != VCD_DISC_NONE)
      {
         VCD_SetMode(psx_bios_is_scph5903 ? VCD_MODE_BOARD : VCD_MODE_HLE);

         log_cb(RETRO_LOG_INFO,
               "Video CD detected: %s, %u entries, %s, PBC %s, mode %s\n",
               (vi.type == VCD_DISC_SVCD)  ? "SVCD"  :
               (vi.type == VCD_DISC_HQVCD) ? "HQ-VCD" :
               (vi.type == VCD_DISC_VCD20) ? "VCD 2.0" : "VCD 1.1",
               vi.num_entries,
               vi.pal ? "PAL" : "NTSC",
               vi.has_pbc ? "present" : "absent",
               psx_bios_is_scph5903 ? "daughterboard" : "HLE");

         if (!vi.num_entries)
            log_cb(RETRO_LOG_WARN,
                  "Video CD chapter list is empty or unreadable; "
                  "playback cannot be started automatically\n");

         /* HLE mode never boots the kernel: there is no PSX-side program on
          * a Video CD to boot, and the stock shell would just show "Audio
          * Disk !!" or refuse the disc outright. */
         if (!psx_bios_is_scph5903)
         {
            VCD_SetAVSwitch(true);
            if (vi.num_entries)
               VCD_Play(0);
         }
      }
      else
         VCD_SetMode(VCD_MODE_OFF);
   }

   /* the link cable, where the frontend has a link bus for this console:
    * plugged into the serial port, and joined by the frontend */
   if (ret && sio_link_init(environ_cb))
      sio_link_attach(content_is_pal && !fast_pal);

   compatibility_runtime_ready = ret;
   return ret;
}

void retro_unload_game(void)
{
   state_size_most = 0;
   sio_link_detach();
   PGXP_StateEnable(false);
   VCD_SetMode(VCD_MODE_OFF);
   VCD_Reset();

   rhi_intf_close();
   reset_hdr_output_state();

   MDFN_FlushGameCheats(0);

   /* while the CPU is still there */
   patch_memory_map(false);
   pm_terrain_free();

   CloseGame();

   if (patch_manager_game())
   {
      unsigned long turns, passes;

      CPU_SetPollLoops(NULL, 0);
      CPU_PollLoopsPassed(&turns, &passes);
      if (turns)
         log_cb(RETRO_LOG_INFO, "Patch Manager: %lu turns of waiting loops"
               " passed in %lu steps\n", turns, passes);
      patch_manager_set_game(NULL);
      crop_overscan = configured_crop_overscan;
      CPU_SetFreeRanges(NULL, NULL, 0);
      CPU_SetGameWord(NULL);
      patch_manager_free_options();
      GPU_RecalcClockRatio();
   }
   patch_manager_timing_dirty = false;
   patch_manager_last_widescreen = 0;

   clear_disc_state();

   retro_cd_base_directory[0] = '\0';
   retro_cd_path[0]           = '\0';
   retro_cd_base_name[0]      = '\0';

   /* Restore visibility after a session that fell back to Software. */
   update_resolution_visibility(false);
}

/* The AV info the frontend has: what it last asked for or was told */
static struct retro_system_av_info av_sent;
static bool                        av_sent_valid;

bool psx_send_av_info(const struct retro_system_av_info *info)
{
   if (av_sent_valid
         && info->timing.fps          == av_sent.timing.fps
         && info->timing.sample_rate  == av_sent.timing.sample_rate
         && info->geometry.max_width  == av_sent.geometry.max_width
         && info->geometry.max_height == av_sent.geometry.max_height)
   {
      /* SET_SYSTEM_AV_INFO can reinitialise the frontend's drivers */
      if (     info->geometry.base_width   == av_sent.geometry.base_width
            && info->geometry.base_height  == av_sent.geometry.base_height
            && info->geometry.aspect_ratio == av_sent.geometry.aspect_ratio)
         return true;
      return psx_send_geometry(&info->geometry);
   }
   else if (!environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, (void *)info))
      return false;
   av_sent       = *info;
   av_sent_valid = true;
   return true;
}

bool psx_send_geometry(const struct retro_game_geometry *geometry)
{
   if (     av_sent_valid
         && geometry->base_width   == av_sent.geometry.base_width
         && geometry->base_height  == av_sent.geometry.base_height
         && geometry->aspect_ratio == av_sent.geometry.aspect_ratio)
      return true;
   if (!environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, (void *)geometry))
      return false;
   av_sent.geometry.base_width   = geometry->base_width;
   av_sent.geometry.base_height  = geometry->base_height;
   av_sent.geometry.aspect_ratio = geometry->aspect_ratio;
   return true;
}

static bool retro_set_geometry(void)
{
   struct retro_system_av_info new_av_info;

   rhi_intf_get_system_av_info(&new_av_info);
   return psx_send_geometry(&new_av_info.geometry);
}

static bool retro_set_system_av_info(void)
{
   struct retro_system_av_info new_av_info;

   rhi_intf_get_system_av_info(&new_av_info);
   return psx_send_av_info(&new_av_info);
}

void retro_run(void)
{
   bool updated = false;
   static int32_t rects[MEDNAFEN_CORE_GEOMETRY_MAX_H];
   MDFN_Surface *frame_surf;
   EmulateSpecStruct spec = {0};
   EmulateSpecStruct *espec;
   int32_t timestamp = 0;
   const void     *fb;
   unsigned        width;
   unsigned        height;
   uint8_t         scale;
   const uint32_t *pix;
   unsigned        pix_offset;
   unsigned        pitch;

   /* Defensive: a frontend should not call retro_run before
    * retro_load_game succeeds, but if it does we'd crash on the
    * unconditional PSX_CPU->Run / PSX_FIO->UpdateInput calls below. */
   if (!PSX_CPU || !PSX_FIO || !PSX_CDC)
      return;

   psx_frame_hidden = !frame_shown();

   /* Keep the HDR encode in sync with the frontend's live HDR controls.
    * RetroArch's paper-white and Colour Boost sliders change at runtime and
    * do NOT fire the core's variable-update path, so re-query them each frame
    * while HDR is engaged. They feed the display quad's push constant, so
    * updating the globals here takes effect on the very next present. One
    * env_cb read, gated on psx_hdr_active. */
   if (psx_hdr_active)
      refresh_hdr_metadata();

   /* Apply any geometry change deferred from a previous frame's
    * check_variables before beginning this frame, so the frontend's
    * synchronous video-driver reinit runs between frames. */
   rhi_intf_apply_pending_geometry();

   /* Options, and the AV info changes they bring, before the frame begins:
    * the frontend may reinitialise its video in SET_SYSTEM_AV_INFO */
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)
   {
      check_variables(false);

      if (GPU_get_upscale_factor() != psx_gpu_software_scale)
      {
         MDFN_Surface *replacement = new_software_surface(psx_gpu_software_scale);
         if (replacement && GPU_Rescale(psx_gpu_software_scale, retro_set_system_av_info))
         {
            replace_software_surface(replacement);
            has_new_geometry = false;
         }
         else
         {
            MDFN_Surface_Delete(replacement);
            log_cb(RETRO_LOG_WARN,
                  "Software resolution change to %ux failed. Keeping %ux.\n",
                  (unsigned)psx_gpu_software_scale, (unsigned)GPU_get_upscale_factor());
            psx_gpu_software_scale = GPU_get_upscale_factor();
         }
      }

      /* Core timing option changed, need to call SET_SYSTEM_AV_INFO
       *
       * Note: May be possible to bundle this dirty flag with the other
       * dirty flags such as the one for widescreen hack and do a full
       * RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO callback; should be acceptable
       * to have video/audio reinits after changing core options
       */
      if (has_new_timing)
      {
         if (retro_set_system_av_info())
            has_new_timing = false;
      }

      /* Widescreen hack, scanlines, overscan cropping, or aspect ratio setting
         changed, need to call SET_GEOMETRY to change aspect ratio */
      if (has_new_geometry)
      {
         if (retro_set_geometry())
            has_new_geometry = false;
      }

      switch (psx_gpu_dither_mode)
      {
         case DITHER_NATIVE:
            GPU_set_dither_scale(psx_gpu_software_scale);
            break;
         case DITHER_UPSCALED:
            GPU_set_dither_scale(1);
            break;
         case DITHER_OFF:
            break;
      }

      apply_visible_scanlines();

      apply_pgxp_settings();

      // Reload memory cards if they were changed
      if (use_mednafen_memcard0_method &&
          memcard_left_index_old != memcard_left_index)
      {
         osd_message(0, RETRO_LOG_INFO,
                          RETRO_MESSAGE_TARGET_OSD, RETRO_MESSAGE_TYPE_NOTIFICATION_ALT,
                          "changing from memory card %d to memory card %d in left slot",
                          memcard_left_index_old, memcard_left_index);

         memcard_swap_index(0, memcard_left_index_old, memcard_left_index);
      }

      if (memcard_right_index_old != memcard_right_index)
      {
         osd_message(0, RETRO_LOG_INFO,
                          RETRO_MESSAGE_TARGET_OSD, RETRO_MESSAGE_TYPE_NOTIFICATION_ALT,
                          "changing from memory card %d to memory card %d in right slot",
                          memcard_right_index_old, memcard_right_index);

         memcard_swap_index(1, memcard_right_index_old, memcard_right_index);
      }

      // Update gun crosshair color
      FrontIO_SetCrosshairsColor(PSX_FIO, 0, setting_crosshair_color_p1);
      FrontIO_SetCrosshairsColor(PSX_FIO, 1, setting_crosshair_color_p2);
   }

   /* The rate follows the last frame's interlacing */
   if (MDFN_UNLIKELY((core_timing_fps_mode == AUTO_TOGGLE_TIMING) && interlace_setting_dirty))
   {
      /* a patch's exact rate is made from the console's own, which is
       * the other one now */
      if (patch_manager_game())
         GPU_RecalcClockRatio();
      if (retro_set_system_av_info())
         interlace_setting_dirty = false;
   }

   /* ... and the vertical blank rate of the patches turned on */
   if (MDFN_UNLIKELY(patch_manager_timing_dirty))
   {
      if (retro_set_system_av_info())
         patch_manager_timing_dirty = false;
   }

   patch_manager_sync();

   rhi_intf_prepare_frame();

   /* We only start counting after the first frame we encounter. This
      way the value we display remains consistent if the real
      framerate is not a multiple of INTERNAL_FPS_SAMPLE_PERIOD
   */
   if (display_internal_framerate && internal_frame_count)
   {
      frame_count++;

      if (frame_count % INTERNAL_FPS_SAMPLE_PERIOD == 0)
      {
         float fps;
         char msg_buffer[64];
         float internal_fps;

         msg_buffer[0] = '\0';

         // Just report the "real-world" refresh rate here regardless of system av info reported to the frontend
         fps = (content_is_pal && !fast_pal) ?
                        (currently_interlaced ? FPS_PAL_INTERLACED : FPS_PAL_NONINTERLACED) :
                        (currently_interlaced ? FPS_NTSC_INTERLACED : FPS_NTSC_NONINTERLACED);
         fps = (float)patch_manager_rate(fps);
         internal_fps = (internal_frame_count * fps) / INTERNAL_FPS_SAMPLE_PERIOD;

         snprintf(msg_buffer, sizeof(msg_buffer),
               "Internal FPS: %.2f", internal_fps);

         osd_message(1, RETRO_LOG_INFO,
               RETRO_MESSAGE_TARGET_OSD, RETRO_MESSAGE_TYPE_STATUS,
               msg_buffer);

         internal_frame_count = 0;
      }
   }
   else
   {
      // Keep the counters at 0 so that they don't display a bogus
      // value if this option is enabled later on
      frame_count = 0;
      internal_frame_count = 0;
   }

   if (setting_apply_analog_toggle)
   {
      FrontIO_SetAMCT(PSX_FIO, setting_psx_analog_toggle);
      setting_apply_analog_toggle = false;
   }

   if (input_poll_cb)
      input_poll_cb();

   input_update(libretro_supports_bitmasks, input_state_cb);

   /* Video CD transport. In HLE mode there is no PSX-side player to read the
    * pad, so the buttons have to reach the transport directly or the disc
    * plays track one and nothing else. In BOARD mode this is what gets
    * forwarded to the daughterboard over command 1Fh. */
   if (VCD_GetMode() != VCD_MODE_OFF && input_state_cb)
   {
      uint16_t vcd_pad = 0;
      unsigned bi;
      static const unsigned vcd_ids[] =
      {
         RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START,
         RETRO_DEVICE_ID_JOYPAD_UP,     RETRO_DEVICE_ID_JOYPAD_DOWN,
         RETRO_DEVICE_ID_JOYPAD_LEFT,   RETRO_DEVICE_ID_JOYPAD_RIGHT,
         RETRO_DEVICE_ID_JOYPAD_A,      RETRO_DEVICE_ID_JOYPAD_B,
         RETRO_DEVICE_ID_JOYPAD_X,      RETRO_DEVICE_ID_JOYPAD_Y
      };

      for (bi = 0; bi < sizeof(vcd_ids) / sizeof(vcd_ids[0]); bi++)
         if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, vcd_ids[bi]))
            vcd_pad |= (uint16_t)(1u << bi);

      VCD_SetPadState(vcd_pad);
   }

   rects[0] = ~0;

   spec.surface      = surf;
   if (rhi_intf_is_type() == RHI_SOFTWARE && !rhi_intf_on_d3d9())
      acquire_lent_surface(&spec);
   spec.LineWidths   = rects;
   spec.SoundBufSize = 0;

   espec = (EmulateSpecStruct*)&spec;
   /* start of Emulate */

   espec->skip = false;

   MDFNMP_ApplyPeriodicCheats();

   espec->SoundBufSize = 0;

   FrontIO_UpdateInput(PSX_FIO);
   /* A light gun samples the picture line by line as it is scanned out:
    * each line it reads waits for the GPU thread, which costs more than the
    * thread gains unless a lane count is chosen */
   GPU_RefreshTiming();
   GPU_ThreadSelect(psx_gpu_thread < 0 && FrontIO_ReadsScanout(PSX_FIO)
         ? 0 : psx_gpu_thread);
   GPU_StartFrame(espec);
   CPU_LaterPresent();

   Running = -1;
   RunningNT = -1;
   /* the link cable's frame-start advance, before anything runs */
   sio_link_frame_begin();
   irq_waits     = IRQ_Pending();
   stop_moved    = false;
   first_real_ts = FirstRealEventTS(irq_waits);
   CPU_SetEventNT(first_real_ts);
   timestamp = CPU_Run(PSX_CPU, timestamp);

   assert(timestamp);

   psx_events_rephase = true;
   ForceEventUpdates(timestamp);
   psx_events_rephase = false;
   /* and its frame-end publish */
   sio_link_frame_end(timestamp);

   GPU_ThreadFrameEnd();

   /* The deferred SW-renderer scanout records collected during this
    * frame's emulation (psx_gpu_rasterize_both_fields) are drained in
    * retro_run below, once the picture's size is known: rasterisation
    * for this frame is finished, and nothing touches VRAM before. */

   espec->SoundBufSize = IntermediateBufferPos;
   IntermediateBufferPos = 0;

   PS_CDC_ResetTS(PSX_CDC);
   TIMER_ResetTS();
   DMA_ResetTS();
   GPU_ResetTS();
   FrontIO_ResetTS(PSX_FIO);

   RebaseTS(timestamp);

   /* Save memcards if dirty. Only the frames a frontend keeps and runs
    * for the first time count: a replayed frame's time was counted once,
    * and a speculative frame's card writes are thrown away with it */
   if (frame_retained())
   {
      unsigned players = input_get_player_count();
      int i;
      for(i = 0; i < (int)players; i++)
      {
         uint64_t new_dc = FrontIO_GetMemcardDirtyCount(PSX_FIO, i);

         if(new_dc > Memcard_PrevDC[i])
         {
            Memcard_PrevDC[i] = new_dc;
            Memcard_SaveDelay[i] = 0;
         }

         if(Memcard_SaveDelay[i] >= 0)
         {
            Memcard_SaveDelay[i] += timestamp;
            if(Memcard_SaveDelay[i] >= (33868800 * 2))   // Wait until about 2 seconds of no new writes.
            {
            int  index = i;

#ifndef NDEBUG
            log_cb(RETRO_LOG_INFO, "Saving memcard %d...\n", i);
#endif

            if (i == 0 && !use_mednafen_memcard0_method)
            {
               FrontIO_SaveMemcard(PSX_FIO, i);
               Memcard_SaveDelay[i] = -1;
               Memcard_PrevDC[i] = 0;
               continue;
            }

            if (i == 0) index = memcard_left_index;
            else if (i == 1) index = memcard_right_index;

            memcard_save_index_async(i, index);
            Memcard_SaveDelay[i] = -1;
            Memcard_PrevDC[i] = 0;
         }
      }
   }
   }

   /* end of Emulate */

   if (MDFN_UNLIKELY(patch_manager_widescreen_scale != patch_manager_last_widescreen)
         && retro_set_geometry())
      patch_manager_last_widescreen = patch_manager_widescreen_scale;

   // Check if aspect ratio needs to be changed due to display mode change on this frame
   if (MDFN_UNLIKELY((aspect_ratio_setting == 1) && aspect_ratio_dirty))
   {
      if (retro_set_geometry())
         aspect_ratio_dirty = false;

      // If unable to change geometry here, defer to next frame and leave aspect_ratio_dirty flagged
   }

   /* The cropped picture's aspect follows the crop window, which follows
    * the game's horizontal display range. */
   if (MDFN_UNLIKELY(crop_window_dirty))
   {
      if (!crop_overscan || retro_set_geometry())
         crop_window_dirty = false;
   }

   fb            = NULL;
   width         = rects[0];
   height        = spec.DisplayRect.h;
   scale = GPU_get_upscale_factor();
   pitch         = MEDNAFEN_CORE_GEOMETRY_MAX_W * (4 * scale);
   frame_surf    = spec.surface;

   if (rhi_intf_is_type() == RHI_SOFTWARE)
   {
      lend_known = !spec.InterlaceOn
         && rects[0] > 0
         && rects[0] <= MEDNAFEN_CORE_GEOMETRY_MAX_W
         && spec.DisplayRect.h > 0;
      lend_dmw   = rects[0];
      lend_h     = spec.DisplayRect.h;

#ifdef NEED_DEINTERLACER
      if (spec.InterlaceOn)
      {
         if (!PrevInterlaced)
            Deinterlacer_ClearState(&deint);

         Deinterlacer_Process(&deint, frame_surf, &spec.DisplayRect, rects, spec.InterlaceField);

         /* The scanout cache assumes margin pixels are still zero
          * from the previous frame's writes.  WEAVE's XReposition
          * memmove (and only that path) shifts active pixels into
          * the margin region, breaking the assumption.  BOB,
          * BOB_OFFSET and FASTMAD copy / blend whole row blocks
          * whose source rows still have zero margins, so they
          * preserve the invariant.
          *
          * Ask the deinterlacer whether the *last call* actually
          * disturbed margins, instead of invalidating on every
          * WEAVE frame.  In steady-state WEAVE (no inter-field
          * horizontal-resolution change), the memmove doesn't
          * run and the cache can stay hot. */
         if (Deinterlacer_DidDisturbMargins(&deint))
            GPU_InvalidateScanoutCache();

         PrevInterlaced = true;

         spec.InterlaceOn = false;
         spec.InterlaceField = 0;
      }
      else
         PrevInterlaced = false;
#endif
      // PSX is rather special, and needs specific handling ...
      width = rects[0]; // spec.DisplayRect.w is 0. Only rects[0].w seems to return something sane.
      height = spec.DisplayRect.h;

#ifdef NEED_DEINTERLACER
      if (     (currently_interlaced || PrevInterlaced)
            && Deinterlacer_GetType(&deint) == DEINT_BOB
            && height > MEDNAFEN_CORE_GEOMETRY_MAX_H / 2)
         height /= 2;
#endif

      // PSX core inserts padding on left and right (overscan). Optionally crop this.
      pix_offset = 0;

      if (crop_overscan)
      {
         pix_offset = crop_line(&width);

         /* Smart height geometry trigger */
         if (crop_overscan == 2)
         {
            /* Get rid of startup logo shift. Keyed on the 239-line window
             * the BIOS programs, not on the cropped height, so user
             * scanline crops on a 240-line title cannot trigger it. */
            if ((currently_interlaced || PrevInterlaced) &&
                GPU_get_vertical_range_lines() == 239)
            {
               if (height == 478 || height == 239)
                  height = (height == 239) ? 236 : 472;
            }

            if (image_height != height)
            {
               image_height = height;
               retro_set_geometry();
            }
         }
      }

      width  *= scale;
      height *= scale;

      pix = flush_deferred_scanout(pix_offset * scale,
            width, height, &pitch);
      if (pix)
      {
         /* the 480i "Off" picture, straight in a frontend buffer */
      }
      else if (frame_surf != &lent_surf)
         pix = frame_surf->pixels + (pix_offset * scale);
      /* Handed back only exactly as lent; anything else is a dupe. */
      else if (   (int32_t)(pix_offset * scale) == lent_surf.x0
               && (int32_t)width  == lent_surf.w
               && (int32_t)height == lent_surf.h
               && GPU_LoanComplete(spec.loan_h))
      {
         pix   = lent_surf.pixels;
         pitch = (unsigned)lent_pitch;
      }
      else
         pix = NULL;

      if (     pix
            && (GPU_get_display_possibly_dirty()
            || GPU_get_display_change_count()
            || (currently_interlaced || PrevInterlaced)
            || !psx_frame_duping))
         fb = pix;
   }

   /* Video CD output substitution.
    *
    * On real SCPH-5903 hardware the MPEG daughterboard drives its own
    * analogue RGB and audio; three multiplexors on the mainboard cut the
    * GPU and SPU out of the signal path entirely when Port F.3 is high.
    * The emulator equivalent is to bypass the GPU framebuffer and the SPU
    * mix here rather than trying to blit MPEG output into VRAM -- VRAM is
    * simply not where it lives.
    *
    * Note the GPU still runs: the kernel's player UI keeps drawing (and on
    * hardware keeps being generated) behind the multiplexor.  We just do
    * not show it.  Overlaying the two is NOT hardware behaviour. */
   if (VCD_GetMode() != VCD_MODE_OFF && VCD_GetAVSwitch())
   {
      unsigned    vcd_w = 0, vcd_h = 0;
      size_t      vcd_pitch = 0;
      const void *vcd_fb    = NULL;
      bool        fresh;

      VCD_RunFrame();
      fresh = VCD_PendingVideo(&vcd_w, &vcd_h);

      /* A Video CD runs at half the display rate or less. Where the
       * frontend dupes, a new picture is converted straight into its own
       * framebuffer and the frames between are dupes; otherwise each is
       * shown from the core's copy. */
      if (fresh && psx_frame_duping
            && rhi_intf_is_type() == RHI_SOFTWARE && !rhi_intf_on_d3d9())
         vcd_fb = lend_vcd_picture(vcd_w, vcd_h, &vcd_pitch);
      if (!vcd_fb && (fresh || !psx_frame_duping))
         vcd_fb = VCD_GetVideo(&vcd_w, &vcd_h, &vcd_pitch);

      if (vcd_fb)
         rhi_intf_finalize_frame(vcd_fb, vcd_w, vcd_h, (unsigned)vcd_pitch);
      else
         rhi_intf_finalize_frame(NULL, width, height,
               MEDNAFEN_CORE_GEOMETRY_MAX_W * (4 * scale));

      /* Handed over where it lies in the ring, in two spans at its wrap */
      if (audio_batch_cb)
      {
         unsigned       spans;
         size_t         frames;
         const int16_t *pcm;

         for (spans = 0; spans < 2 && (pcm = VCD_PeekAudio(&frames)); spans++)
         {
            audio_batch_cb(pcm, frames);
            VCD_ConsumeAudio(frames);
         }
      }
   }
   else
   {
   rhi_intf_finalize_frame(fb, width, height, pitch);

   if (audio_batch_cb)
      audio_batch_cb(&IntermediateBuffer[0][0], spec.SoundBufSize);
   }

   /* A change to the display is shown once: a hidden frame leaves it to
    * the next frame shown, which would otherwise repeat the picture the
    * frontend has from before it */
   if (     !psx_frame_hidden
         && (GPU_get_display_possibly_dirty() || GPU_get_display_change_count() != 0))
   {
      internal_frame_count++;
      GPU_set_display_change_count(0);
      GPU_set_display_possibly_dirty(false);
   }

   /* LED interface */
   if (led_state_cb)
      retro_led_interface();
}

void retro_get_system_info(struct retro_system_info *info)
{
   if (!info)
      return;
   memset(info, 0, sizeof(*info));
   info->library_name     = MEDNAFEN_CORE_NAME;
#ifdef GIT_VERSION
   info->library_version  = MEDNAFEN_CORE_VERSION GIT_VERSION;
#else
   info->library_version  = MEDNAFEN_CORE_VERSION;
#endif
   info->need_fullpath    = true;
   info->valid_extensions = MEDNAFEN_CORE_EXTENSIONS;
   info->block_extract    = false;
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
   if (!info)
      return;
   rhi_intf_get_system_av_info(info);
   av_sent       = *info;
   av_sent_valid = true;
}

/* Reset all process-lifetime state so that a subsequent retro_init()
 * starts from a clean slate. This matters on consoles and other
 * platforms that statically link the core: the same process loads
 * and unloads multiple games, and any state retained between sessions
 * leaks across them.
 *
 * The original implementation only reset two booleans, which meant
 * frame counters, GUI state, disc state, firmware-found flag, and
 * other module-level variables persisted into the next session and
 * caused subtle misbehavior. */
void retro_deinit(void)
{
   PGXP_StateEnable(false);
   VCD_Kill();
   input_deinit_env();

   if (surf)
   {
      MDFN_Surface_Delete(surf);
      surf = NULL;
   }

#ifdef NEED_DEINTERLACER
   Deinterlacer_Cleanup(&deint);
#endif

   /* Companion to retro_init's CDUtility_Init. Frees the Reed-Solomon
    * and Galois L-EC correction tables (~4 KB) which would otherwise
    * leak per dlopen/dlclose cycle. The Init has an internal Inited
    * guard, so a re-init in a subsequent retro_init call works
    * correctly. */
   CDUtility_Kill();

   /* Free any lazily-allocated PGXP buffers (vertex cache).  Same
    * dlopen/dlclose-cycle leak concern as CDUtility above. */
   PGXP_Shutdown();

   /* Frame/UI state. */
   frame_count           = 0;
   internal_frame_count  = 0;
   frame_width           = 0;
   frame_height          = 0;

   /* Loaded-content state. */
   firmware_found                = false;
   bios_path[0]                  = '\0';
   retro_cd_path[0]              = '\0';

   /* Disc-tray / multi-disc state. */
   eject_state           = false;
   CD_TrayOpen           = false;
   CD_IsPBP              = false;
   PBP_PhysicalDiscCount = 0;
   PBP_LoadedDisc        = 0;
   image_offset          = 0;
   image_crop            = 0;

   /* Memcard housekeeping. */
   memcard_left_index      = 0;
   memcard_left_index_old  = 0;
   memcard_right_index     = 1;
   memcard_right_index_old = 0;
   enable_memcard1         = false;
   memset(Memcard_PrevDC,    0, sizeof(Memcard_PrevDC));
   memset(Memcard_SaveDelay, 0, sizeof(Memcard_SaveDelay));

   /* Display/notification toggles. */
   display_internal_framerate = false;
   display_notifications      = true;
   psx_frame_duping         = false;
   psx_frame_hidden         = false;
   reset_hdr_output_state();

   /* Capability flags re-detected by retro_init. */
   libretro_supports_option_categories = false;
   libretro_supports_bitmasks          = false;
   libretro_msg_interface_version      = 0;

   /* Frontend callbacks may point into a dynamically loaded module. Do not
    * retain them across sessions, since the frontend can be reloaded at a
    * different address before the core is initialized again. */
   led_state_cb = NULL;
   memset(retro_led_state, 0, sizeof(retro_led_state));
}

unsigned retro_get_region(void)
{
   // simias: should I override this when fast_pal is set?
   //
   // I'm not entirely sure what's that used for.
   return content_is_pal ? RETRO_REGION_PAL : RETRO_REGION_NTSC;
}

unsigned retro_api_version(void)
{
   return RETRO_API_VERSION;
}

#include "libretro_core_options.h"

static void update_resolution_visibility(bool content_loaded)
{
   struct retro_core_option_display display = { BEETLE_OPT(internal_resolution), true };
   display.visible = !content_loaded || software_render_requested
      || rhi_intf_is_type() != RHI_SOFTWARE || rhi_intf_on_d3d9();
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
}

/* The core's options with the loaded game's patches after them, in a
 * Patch Manager category of their own: made when a game that has patches
 * is loaded, so the category is there for such a game only. */
static struct retro_core_option_v2_definition *patch_option_defs;
static struct retro_core_option_v2_category   *patch_option_cats;

static void patch_manager_free_options(void)
{
   if (!patch_option_defs && !patch_option_cats)
      return;
   options_us.categories  = option_cats_us;
   options_us.definitions = option_defs_us;
   free(patch_option_defs);
   free(patch_option_cats);
   patch_option_defs = NULL;
   patch_option_cats = NULL;
   /* The frontend holds pointers into the tables just freed */
   libretro_set_core_options(environ_cb, &libretro_supports_option_categories);
#ifdef HAVE_HDR_TRANSFORM
   dt_curve_options_shown = (1u << DT_CURVE_OPTIONS) - 1;
#endif
}

static void patch_manager_set_options(void)
{
   const patch_manager_game_t *game = patch_manager_game();
   size_t num_defs = 0;
   size_t num_cats = 0;
   unsigned i, j;

   patch_manager_free_options();
   if (!game || !game->num_patches)
      return;
   while (option_defs_us[num_defs].key)
      num_defs++;
   while (option_cats_us[num_cats].key)
      num_cats++;
   patch_option_defs = (struct retro_core_option_v2_definition *)calloc(
         num_defs + game->num_patches + 2, sizeof(*patch_option_defs));
   patch_option_cats = (struct retro_core_option_v2_category *)calloc(
         num_cats + 2, sizeof(*patch_option_cats));
   if (!patch_option_defs || !patch_option_cats)
   {
      free(patch_option_defs);
      free(patch_option_cats);
      patch_option_defs = NULL;
      patch_option_cats = NULL;
      return;
   }
   memcpy(patch_option_defs, option_defs_us, num_defs * sizeof(*patch_option_defs));
   memcpy(patch_option_cats, option_cats_us, num_cats * sizeof(*patch_option_cats));
   patch_option_cats[num_cats].key  = "patch_manager";
   patch_option_cats[num_cats].desc = "Patch Manager";
   patch_option_cats[num_cats].info =
      "Built-in enhancement patches for the loaded game.";
   for (i = 0; i < game->num_patches; i++)
   {
      const patch_manager_patch_t *patch = &game->patches[i];
      struct retro_core_option_v2_definition *def =
         &patch_option_defs[num_defs + i];
      const patch_manager_value_t *values;
      unsigned num_values;

      def->key             = patch->key;
      def->desc            = patch->label;
      def->info            = patch->info;
      def->category_key    = "patch_manager";
      def->values[0].value = "disabled";
      def->values[0].label = "OFF";
      values = patch_manager_values(patch, &num_values);
      for (j = 0; j < num_values
            && j + 2 < RETRO_NUM_CORE_OPTION_VALUES_MAX; j++)
      {
         def->values[j + 1].value = values[j].value;
         def->values[j + 1].label = values[j].label;
      }
      def->default_value   = patch->default_value ? patch->default_value
         : "disabled";
   }
   if (patch_manager_has_fps_type(game))
   {
      /* one for every patch that unlocks the rate: Interpolated is the
       * game's own pace with pictures between, Real its logic at the
       * rate where that is checked */
      struct retro_core_option_v2_definition *def =
         &patch_option_defs[num_defs + game->num_patches];
      def->key                 = BEETLE_OPT(patch_fps_type);
      def->desc                = "Unlocked FPS Type";
      def->info                = "Interpolated keeps the game's own pace and "
         "shows pictures between its frames. Real runs the game's logic at "
         "the FPS Unlock rate where that is known to work, and is "
         "Interpolated for the parts of a game where it is not.";
      def->category_key        = "patch_manager";
      def->values[0].value     = "interpolated";
      def->values[0].label     = "Interpolated";
      def->values[1].value     = "real";
      def->values[1].label     = "Real";
      def->default_value       = "interpolated";
   }
   options_us.categories  = patch_option_cats;
   options_us.definitions = patch_option_defs;
   libretro_set_core_options(environ_cb, &libretro_supports_option_categories);
#ifdef HAVE_HDR_TRANSFORM
   /* Setting the options made every one visible again */
   dt_curve_options_shown = (1u << DT_CURVE_OPTIONS) - 1;
#endif
}

void retro_set_environment(retro_environment_t cb)
{
   struct retro_vfs_interface_info vfs_iface_info;
   struct retro_led_interface led_interface = {0};
   environ_cb = cb;

   libretro_supports_option_categories = false;
   libretro_set_core_options(environ_cb, &libretro_supports_option_categories);

#ifdef HAVE_HDR_TRANSFORM
   /* Setting the options made every one visible again; the frontend asks
    * through the callback whenever its options menu may need refreshing,
    * so the curve options follow the Display Transform as it is changed. */
   {
      struct retro_core_options_update_display_callback update_display;
      dt_curve_options_shown      = (1u << DT_CURVE_OPTIONS) - 1;
      update_display.callback     = update_display_transform_options;
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK,
            &update_display);
   }
#endif

#ifndef STATIC_LINKING
   /*
      Hybrid VFS replaces the wholesale adoption: plain paths (disc
      images, BIOS, memcards) serve through the local implementation -
      no per-sector frontend indirection, and the local VFS can map
      disc images for the cdstream zero-copy path - while the frontend
      covers URI-shaped paths and sandboxed-platform fallback, plus
      dirent/stat coverage the old wiring lacked.
   */
   vfs_hybrid_init(environ_cb, NULL);
#endif

   /* Always refresh this frontend-owned callback. In particular, a frontend
    * module can be unloaded and reloaded while the core remains resident. */
   led_state_cb = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_LED_INTERFACE, &led_interface) &&
       led_interface.set_led_state)
      led_state_cb = led_interface.set_led_state;

   input_set_env(cb);

   rhi_intf_set_environment(cb);
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
   audio_cb = cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
   audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
   input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
   input_state_cb = cb;
   dbg_input_state_cb = cb;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
   video_cb = cb;

   rhi_intf_set_video_refresh(cb);
}

/* The most a state of this game can take, whatever comes to be in it: a
 * frontend sizes its buffers by this once. Measured once a game. */
size_t retro_serialize_size(void)
{
   if (!state_size_most)
   {
      StateMem st;

      st.data           = NULL;
      st.loc            = 0;
      st.len            = 0;
      st.malloced       = 0;
      st.initial_malloc = 0;
      st.fixed          = false;
      st.sizing         = true;

      if (!MainRAM || !PSX_CDC || !PSX_CPU || !PSX_FIO
            || !MDFNSS_SaveSM(&st, 0, 0, NULL, NULL, NULL))
         return 0;

      /* (room for other devices plugged in later: some save more) */
      state_size_most = (st.len + STATE_SIZE_ROOM + 0xFFFF) & ~0xFFFFu;
   }

   return state_size_most + (state_managed() ? STATE_TOKEN_SIZE : 0);
}

/* Most of what is past a state is clear already, from the save before or as
 * the frontend got it: only what is not is written. */
static void state_rest_clear(uint8_t *at, size_t size)
{
   for (; size >= STATE_PAGE; at += STATE_PAGE, size -= STATE_PAGE)
      if (!state_page_clear(at))
         memset(at, 0, STATE_PAGE);
   memset(at, 0, size);
}

bool UsingFastSavestates(void)
{
   int flags;
   if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &flags))
      return flags & 4;
   return false;
}

/* Serialize emulator state straight into the frontend's `data` buffer
 * of `size` bytes.  The buffer is never grown: a state that does not
 * fit fails the save. */
bool retro_serialize(void *data, size_t size)
{
   StateMem st;
   bool     ret;
   bool     managed = state_managed();
   struct state_token token = { STATE_TOKEN_MAGIC, 0, 0, 0, 0, 0 };

   if (!data || size == 0)
      return false;
   if (managed)
   {
      if (size <= STATE_TOKEN_SIZE)
         return false;
      size -= STATE_TOKEN_SIZE;
   }

   /* Same defensive check as retro_unserialize - StateAction touches
    * every subsystem and segfaults if any of them are NULL. */
   if (!MainRAM || !PSX_CDC || !PSX_CPU || !PSX_FIO)
      return false;

   st.data           = (uint8_t*)data;
   st.loc            = 0;
   st.len            = 0;
   st.malloced       = size > UINT32_MAX ? UINT32_MAX : (uint32_t)size;
   st.initial_malloc = 0;
   st.fixed          = true;
   st.sizing         = false;

   /* A GPU's snapshot has VRAM as it is there: what the state has beside
    * it need not be read back first, and the state cannot do without the
    * snapshot then. (The Software renderer's own has it either way.) */
   if (managed && rhi_intf_snapshot_save(&token.slot, &token.gen))
   {
      token.flags = STATE_TOKEN_SNAPSHOT;
      if (rhi_intf_is_type() != RHI_SOFTWARE)
      {
         if (!rhi_intf_has_software_renderer())
            token.flags |= STATE_TOKEN_VRAM_OLD;
         GPU_SetStateSnapshotSaved(true);
      }
   }

   FastSaveStates = UsingFastSavestates();
   ret            = MDFNSS_SaveSM(&st, 0, 0, NULL, NULL, NULL);
   FastSaveStates = false;
   GPU_SetStateSnapshotSaved(false);

   /* The rest of the buffer is zeroed, not left as it was: the same moment
    * saves the same bytes, whatever the buffer held before. Of a state that
    * nothing but this instance or run-ahead's other reads, only the next section's name, which is
    * where a load stops looking. */
   if (ret && st.len < size)
   {
      size_t rest = size - st.len;
      if (rest > STATE_SECTION_NAME
            && (state_same_instance() || state_second_instance()))
         rest = STATE_SECTION_NAME;
      state_rest_clear((uint8_t*)data + st.len, rest);
   }

   if (!ret)
      log_cb(RETRO_LOG_ERROR,
            "retro_serialize: saving into the frontend's %u bytes failed\n",
            (unsigned)size);

   if (managed)
   {
      /* Without a slot the state is saved as an ordinary one would be:
       * its load keeps the shadows as they are. */
      if (ret && PGXP_GetModes() &&
          (rhi_intf_is_type() == RHI_VULKAN ||
           rhi_intf_is_type() == RHI_OPENGL ||
           (rhi_intf_is_type() == RHI_SOFTWARE &&
            (token.flags & STATE_TOKEN_SNAPSHOT))) &&
          PGXP_StateSave(&token.pgxp_slot, &token.pgxp_gen))
         token.flags |= STATE_TOKEN_PGXP;
      if (ret)
         memcpy((uint8_t*)data + size, &token, sizeof(token));
      else if (token.flags & STATE_TOKEN_SNAPSHOT)
         rhi_intf_snapshot_release(token.slot, token.gen);
   }
   rhi_intf_return_to_frontend();

   return ret;
}

bool retro_unserialize(const void *data, size_t size)
{
   StateMem st;
   bool okay;
   bool pgxp = false;
   bool gpu_snapshot = false;
   bool same_instance;
   struct state_token token;
   uint32_t version;

   /* Frontends should only call this when a game is loaded, but be
    * defensive: StateAction walks every subsystem's StateAction
    * and dereferences MainRAM, PSX_CDC, etc. */
   if (!data || size == 0 || size > UINT32_MAX ||
         !MainRAM || !PSX_CDC || !PSX_CPU || !PSX_FIO)
      return false;

   if (state_managed())
   {
      if (size <= STATE_TOKEN_SIZE)
         return false;
      token = state_token_read((const uint8_t*)data + size);
      gpu_snapshot = (token.flags & STATE_TOKEN_SNAPSHOT) &&
            rhi_intf_snapshot_valid(token.slot, token.gen);
      if (!gpu_snapshot && (token.flags & STATE_TOKEN_VRAM_OLD))
         return false;
      /* A PGXP state no longer held, or taken in other modes, loads as
       * an ordinary state would. */
      if (token.flags & STATE_TOKEN_PGXP)
         pgxp = PGXP_StatePrepare(token.pgxp_slot, token.pgxp_gen);
      size -= STATE_TOKEN_SIZE;
   }

   st.data           = (uint8_t*)data;
   st.loc            = 0;
   st.len            = size;
   st.malloced       = 0;
   st.initial_malloc = 0;
   st.fixed          = true;
   st.sizing         = false;

   FastSaveStates = UsingFastSavestates();
   same_instance  = state_same_instance();

   /* Reject an incompatible RAM layout before touching the running
    * renderer, PGXP shadows or subsystem state. A state of this
    * instance's own has its RAM size (the option needs a restart). */
   if (!MDFNSS_ReadStateHeader(&st, &version) ||
         (!same_instance && !MainStateAction(&st, version, 0, true)))
   {
      FastSaveStates = false;
      return false;
   }

   if (gpu_snapshot)
      GPU_SetStateSnapshot(true, token.slot, token.gen);
   if (PGXP_GetModes() && !pgxp)
      PGXP_Init();

   FrontIO_SetStateLoadMarksMemcardsDirty(!same_instance);
   okay           = StateAction(&st, version, 0);
   FrontIO_SetStateLoadMarksMemcardsDirty(true);
   FastSaveStates = false;
   GPU_SetStateSnapshot(false, 0, 0);
   if (okay && pgxp)
      PGXP_StateLoad(token.pgxp_slot, token.pgxp_gen);
   if (okay && state_of_user())
      rhi_intf_history_restart();
   /* the patches as the state has them, and their rate from the first
    * frame */
   if (okay)
      patch_manager_sync();
   rhi_intf_return_to_frontend();
   return okay;
}

void *retro_get_memory_data(unsigned type)
{
   /* This callback may be invoked before retro_load_game or after
    * retro_unload_game. Returning NULL is a valid response per the
    * libretro spec; the frontend must cope with that. */
   switch (type)
   {
      case RETRO_MEMORY_SYSTEM_RAM:
         return MainRAM ? MainRAM->data8 : NULL;
      case RETRO_MEMORY_SAVE_RAM:
         if (!use_mednafen_memcard0_method && PSX_FIO)
         {
            InputDevice *mc = FrontIO_GetMemcardDevice(PSX_FIO, 0);
            return mc ? mc->vt->GetNVData(mc) : NULL;
         }
         break;
      default:
         break;
   }
   return NULL;
}

size_t retro_get_memory_size(unsigned type)
{
   switch (type)
   {
      case RETRO_MEMORY_SYSTEM_RAM:
         return MainRAM ? MainRAM->size : PSX_RAM_SIZE_STANDARD;
      case RETRO_MEMORY_SAVE_RAM:
         if (!use_mednafen_memcard0_method)
            return (1 << 17);
         break;
      default:
         break;
   }

   return 0;
}

void retro_cheat_reset(void)
{
   MDFN_FlushGameCheats(1);
}

void retro_cheat_set(unsigned index, bool enabled, const char *codeLine)
{
   const char *token_start = NULL;
   const char *address_token = NULL;
   const char *prefixed_token = NULL;
   unsigned address_opcode = 0;
   bool address_prefixed = false;
   char part[17];
   size_t token_len = 0;
   size_t cursor;
   size_t count = 0;
   MemoryPatch *patch;
   bool slide = false;
   bool pending = false;
   bool success = false;

   if (!enabled)
   {
      MDFNI_CommitCheats(index, 0);
      return;
   }
   if (!codeLine)
      return;

   /* Decode one joined or split command at a time, straight into the
    * table's room past the installed slots, so a failed decode or
    * allocation cannot disturb the installed slot. */
   if (!(patch = MDFNI_StageCheat(0)))
      goto finish;
   MemoryPatch_Init(patch);
   for (cursor = 0; ; cursor++)
   {
      size_t part_len = 0;

      if (ISHEXDEC)
      {
         if (!token_len)
            token_start = codeLine + cursor;
         if (token_len < sizeof(part))
            token_len++;
         continue;
      }

      if (token_len)
      {
         const bool prefixed = token_start == prefixed_token;
         const size_t value_len = GameSharkWideOpcode(address_opcode) ? 8 : 4;

         if (token_len == 1 && token_start[0] == '0' &&
             (codeLine[cursor] == 'x' || codeLine[cursor] == 'X'))
         {
            /* A prefix belongs to one token. Its first digit cannot
             * start a second prefix. */
            if (prefixed || !isxdigit((unsigned char)codeLine[cursor + 1]))
               goto finish;
            prefixed_token = codeLine + cursor + 1;
            token_len = 0;
            continue;
         }
         /* The older three-core codes reserve 0xADDRESS+0xVALUE for
          * these foreign commands. Whitespace-separated words use
          * the normal Beetle decoder, with or without prefixes. A reserved
          * pair is padding and leaves a pending command in place. */
         if (address_token && address_prefixed && prefixed && token_len == 8 &&
             token_start - address_token == 11 && address_token[8] == '+' &&
             (address_opcode == 0x00 || address_opcode == 0xA4 ||
              address_opcode == 0xA7 || address_opcode == 0xF1 ||
              address_opcode == 0xF6))
         {
            address_token = NULL;
            token_len = 0;
            if (!codeLine[cursor])
               break;
            continue;
         }
         if (address_token && token_len == value_len)
         {
            memcpy(part, address_token, 8);
            memcpy(part + 8, token_start, token_len);
            part_len = 8 + token_len;
            address_token = NULL;
         }
         else
         {
            /* Recover a stray legacy address. Require operands for
             * extended opcodes and legacy control commands. */
            if (address_token && (pending || GameSharkRequiresOperand(address_opcode) ||
                  (token_len != 8 && token_len != 12 && token_len != 16)))
               goto finish;
            address_token = NULL;
            if (token_len == 8)
            {
               char opcode_text[3];
               opcode_text[0] = token_start[0];
               opcode_text[1] = token_start[1];
               opcode_text[2] = '\0';
               address_opcode = (unsigned)strtoul(opcode_text, NULL, 16);
               address_token = token_start;
               address_prefixed = prefixed;
            }
            else if (token_len == 12 || token_len == 16)
            {
               memcpy(part, token_start, token_len);
               part_len = token_len;
            }
            else if (prefixed || token_len != 1 || token_start[0] != '0')
               goto finish;
         }
         token_len = 0;
      }

      if (part_len)
      {
         enum GameSharkDecodeResult result;

         part[part_len] = '\0';
         result = DecodeGS(part, part_len, patch, &slide);
         if (result == GS_INVALID)
            goto finish;
         if (result == GS_UNSUPPORTED)
         {
            if (pending)
               goto finish;
            log_cb(RETRO_LOG_WARN, "Skipping unsupported GameShark command in slot %u.\n",
                  index);
            MemoryPatch_Init(patch);
         }
         pending = result == GS_MORE;
         if (result == GS_COMPLETE)
         {
            patch->owner_index = index;
            patch->status      = true;
            /* (the table can move as it grows: the next one's place) */
            if (!(patch = MDFNI_StageCheat(++count)))
               goto finish;
            MemoryPatch_Init(patch);
            slide = false;
         }
      }

      if (!codeLine[cursor])
         break;
   }
   if (count && !pending && !address_token)
      success = MDFNI_CommitCheats(index, count);

finish:
   if (!success)
      log_cb(RETRO_LOG_ERROR, "Could not install GameShark cheat slot %u.\n", index);
}

void MDFN_MakeFName(MakeFName_Type type, int id1, const char *cd1,
      char *out, size_t outlen)
{
   int r;

   (void)id1;

   if (!out || outlen == 0)
      return;
   out[0] = '\0';

   if (!cd1)
      return;

   switch (type)
   {
      case MDFNMKF_SAV:
         r = snprintf(out, outlen, "%s%c%s.%s",
               retro_save_directory,
               retro_slash,
               shared_memorycards ? "mednafen_psx_libretro_shared" : retro_cd_base_name,
               cd1);
         break;
      case MDFNMKF_FIRMWARE:
         r = snprintf(out, outlen, "%s%c%s",
               retro_base_directory, retro_slash, cd1);
         break;
      default:
         return;
   }

   if (r < 0 || (size_t)r >= outlen)
   {
      out[outlen - 1] = '\0';
      if (log_cb)
         log_cb(RETRO_LOG_ERROR,
               "MDFN_MakeFName: path truncated to %zu bytes: %s\n",
               outlen, out);
   }
}

/*
 * osd_message - the only libretro OSD/log message helper for
 * this core. Formats the printf-style args into a 4 KiB stack
 * buffer (matching the historical MDFN_DispMessage behaviour;
 * 4 KiB is generous - none of the call sites approach that
 * size), then dispatches via RETRO_ENVIRONMENT_SET_MESSAGE_EXT
 * if the frontend advertises RETRO_MESSAGE_INTERFACE_VERSION
 * >= 1, falling back to the legacy SET_MESSAGE otherwise.
 *
 * Replaces the previous MDFN_DispMessage + MDFND_DispMessage
 * pair, which were a holdover from Mednafen's standalone-build
 * driver-abstraction layer (MDFND_* was the abstract driver
 * entry point implemented per frontend, MDFN_* was the printf-
 * style wrapper that built a string then called the driver).
 * In the libretro core there's only one frontend, so the
 * indirection added nothing; folded into one function. See
 * osd_message.h for the API contract.
 */
void osd_message(unsigned priority,
                 enum retro_log_level level,
                 enum retro_message_target target,
                 enum retro_message_type type,
                 const char *format, ...)
{
   char str[4096];
   va_list ap;

   if (!display_notifications)
      return;

   va_start(ap, format);
   vsnprintf(str, sizeof(str), format, ap);
   va_end(ap);

   if (libretro_msg_interface_version >= 1)
   {
      struct retro_message_ext msg = {
         str,
         3000,
         priority,
         level,
         target,
         type,
         -1
      };
      environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
   }
   else
   {
      struct retro_message msg = { str, 180 };
      environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
   }
}
