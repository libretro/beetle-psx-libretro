#include "rhi_intf.h"
#include "tt_trace.h"
#if defined(TEXTURE_DUMPING_ENABLED) /* defined exactly when rhi_tt.c is built */
#include "rhi_tt.h" /* texture_tracker_session_reset */
#endif

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "boolean.h"
#include "libretro.h"

#include "beetle_psx_globals.h"
#include "../osd_message.h"
#include "libretro_cbs.h"
#include "libretro_options.h"
#include "mednafen/mednafen.h"
#include "mednafen/psx/gpu.h"
#include "mednafen/settings.h"
#include "patch_manager/patch_manager.h"

#ifdef RHI_DUMP
#include "rhi_dump.h"
#endif

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
#include "rhi_lib_gl.h"
#endif

#if defined(HAVE_VULKAN)
#include "rhi_lib_vulkan.h"
#endif

/* What the renderer behind the Vulkan entry points asks the frontend for
 * and is called. With HAVE_DEKO3D (Nintendo Switch) that is the same
 * renderer on deko3d: rhi_lib_deko3d.c has those entry points in the place
 * of rhi_lib_vulkan.c, and rhi_type is RHI_VULKAN for it. With
 * RHI_METAL_ALONE (Apple's systems, without the Vulkan renderer) it is
 * rhi_lib_metal.c that has them. */
#if defined(HAVE_DEKO3D)
#define RHI_VULKAN_CONTEXT RETRO_HW_CONTEXT_DEKO3D
#define RHI_VULKAN_FORCE   FORCE_DEKO3D
#define RHI_VULKAN_OPTION  "hardware_deko3d"
#define RHI_VULKAN_NAME    "deko3d"
#elif defined(RHI_METAL_ALONE)
#define RHI_VULKAN_CONTEXT RETRO_HW_CONTEXT_METAL
#define RHI_VULKAN_FORCE   FORCE_METAL
#define RHI_VULKAN_OPTION  "hardware_metal"
#define RHI_VULKAN_NAME    "Metal"
#else
#define RHI_VULKAN_CONTEXT RETRO_HW_CONTEXT_VULKAN
#define RHI_VULKAN_FORCE   FORCE_VULKAN
#define RHI_VULKAN_OPTION  "hardware_vk"
#define RHI_VULKAN_NAME    "Vulkan"
#endif

/* The Vulkan renderer on D3D12 or D3D11 (Windows). It is the same
 * renderer, so rhi_type stays RHI_VULKAN for it; only the entry points
 * differ. */
#if defined(HAVE_D3D12) || defined(HAVE_D3D11)
#include "rhi_intf_d3d.h"
#endif
#if defined(HAVE_D3D12)
bool rhi_on_d3d12 = false;
#endif
#if defined(HAVE_D3D11)
bool rhi_on_d3d11 = false;
#endif

/* And on Metal beside Vulkan (macOS, iOS, tvOS), likewise. */
#if defined(HAVE_METAL) && !defined(RHI_METAL_ALONE)
#define RHI_METAL_BESIDE
#include "rhi_intf_metal.h"
bool rhi_on_metal = false;
#endif

extern retro_log_printf_t log_cb;
extern bool fast_pal;
extern unsigned int image_height;

#if defined(HAVE_D3D9)
/* The frame on a Direct3D 9 device (rhi_lib_d3d9.c). The software
 * rasterizer still draws it, so rhi_type stays RHI_SOFTWARE; only the
 * frame's way out differs. */
#include "rhi_lib_d3d9.h"
static bool rhi_on_d3d9 = false;
#endif

enum rhi_renderer_type rhi_type                 = RHI_SOFTWARE;

static bool gl_initialized                      = false;
static bool vk_initialized                      = false;

/* GPU reset defaults */
static int rhi_width_mode = WIDTH_MODE_256;
static int rhi_height_mode = HEIGHT_MODE_240;
/* GP1(06h) range: x1 in the low 16 bits, x2 in the high 16 bits. */
static uint32_t rhi_hrange = 0x200u | (0xC00u << 16);

#include "rhi_coherence.h"

/* A state's read of VRAM begun at a frame's end: how many frames there were
 * between the last two states, how many since the last, and the writes to
 * VRAM there had been when it began (any since, and it is not used). */
static unsigned rhi_state_period;
static unsigned rhi_state_frames;
static bool     rhi_ahead_on;
static uint32_t rhi_ahead_epoch;

static void rhi_intf_read_ahead(void);

static bool rhi_soft_open(bool is_pal)
{
   content_is_pal = is_pal;
   return true;
}

/* Push the frontend callbacks into whatever backend rhi_type now names. The
 * frontend sets video_cb / environ_cb (in libretro_cbs) once, conventionally
 * before a backend is selected, so the rhi_type-gated forwarding in the setters
 * below would otherwise drop them and leave the chosen backend's own copy NULL.
 * These globals are the single source of truth, so re-push them straight from
 * there the moment a backend is opened - no extra cached copies to drift. */
static void rhi_intf_push_cbs(void)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
      case RHI_OPENGL:
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         if (environ_cb)
            rhi_vulkan_set_environment(environ_cb);
         if (video_cb)
            rhi_vulkan_set_video_refresh(video_cb);
#endif
         break;
   }
}

void rhi_intf_set_environment(retro_environment_t cb)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_environment(cb);
#endif
         break;
   }
}

void rhi_intf_set_video_refresh(retro_video_refresh_t cb)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_video_refresh(cb);
#endif
         break;
   }
}

void rhi_intf_get_system_av_info(struct retro_system_av_info *info)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_get_system_av_info(info);
            return;
         }
#endif
      {
         int first_visible_scanline = MDFN_GetSettingI(content_is_pal ? "psx.slstartp" : "psx.slstart");
         int last_visible_scanline  = MDFN_GetSettingI(content_is_pal ? "psx.slendp" : "psx.slend");
         int manual_height          = last_visible_scanline - first_visible_scanline + 1;

         /* Compensate height in smart/dynamic crop mode to keep proper aspect ratio */
         if (crop_overscan == 2 && image_height && manual_height > image_height)
         {
            first_visible_scanline = 0;
            last_visible_scanline  = first_visible_scanline + image_height - 1;
         }

         memset(info, 0, sizeof(*info));
         info->timing.fps            = rhi_common_get_timing_fps();
         info->timing.sample_rate    = rhi_common_get_sample_rate();
         info->geometry.base_width   = MEDNAFEN_CORE_GEOMETRY_BASE_W;
         info->geometry.base_height  = MEDNAFEN_CORE_GEOMETRY_BASE_H;
         info->geometry.max_width    = MEDNAFEN_CORE_GEOMETRY_MAX_W  * psx_gpu_software_scale;
         info->geometry.max_height   = MEDNAFEN_CORE_GEOMETRY_MAX_H  * psx_gpu_software_scale;
         info->geometry.aspect_ratio = rhi_common_get_aspect_ratio(content_is_pal, crop_overscan,
                                          first_visible_scanline, last_visible_scanline,
                                          aspect_ratio_setting, false, widescreen_hack, widescreen_hack_aspect_ratio_setting);
         break;
      }
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_get_system_av_info(info);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_get_system_av_info(info);
#endif
         break;
   }
}

enum rhi_renderer_type rhi_intf_is_type(void)
{
   return rhi_type;
}

bool rhi_intf_on_console_grid(void)
{
   switch (rhi_type)
   {
      case RHI_VULKAN:
         return psx_gpu_vulkan_scale <= 1;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         return rhi_gl_on_console_grid();
#endif
      default:
         break;
   }
   return false;
}

bool rhi_intf_on_d3d9(void)
{
#if defined(HAVE_D3D9)
   return rhi_on_d3d9;
#else
   return false;
#endif
}

/* `static inline` (rather than the original plain `inline`) so that
 * unoptimised builds link. With -O3 (release) every call site got
 * inlined and no out-of-line definition was needed; under DEBUG=1
 * (-O0) the inliner doesn't fire, and per C99/C11 semantics a plain
 * `inline` definition without a matching `extern` declaration does
 * not emit a symbol either - producing the link-time
 *   undefined reference to `rhi_intf_dump_init'
 * from every call site in this file. `static inline` keeps the
 * intent (compiler may inline) and guarantees a TU-local symbol when
 * inlining is suppressed. */
static inline void rhi_intf_dump_init(void)
{
#if defined(RHI_DUMP)
   {
      const char *env = getenv("RHI_DUMP");
      if (env)
         rhi_dump_init(env);
   }
#endif
}

enum force_renderer_type rhi_intf_get_renderer_request(void)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   struct retro_variable var = { BEETLE_OPT(renderer), NULL };

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
#if defined(HAVE_D3D9)
      if (!strcmp(var.value, "hardware_d3d9"))
         return FORCE_D3D9;
#endif
      if (!strcmp(var.value, "hardware_gl"))
         return FORCE_OPENGL;
      if (!strcmp(var.value, RHI_VULKAN_OPTION))
         return RHI_VULKAN_FORCE;
#if defined(HAVE_D3D12)
      if (!strcmp(var.value, "hardware_d3d12"))
         return FORCE_D3D12;
#endif
#if defined(HAVE_D3D11)
      if (!strcmp(var.value, "hardware_d3d11"))
         return FORCE_D3D11;
#endif
#if defined(RHI_METAL_BESIDE)
      if (!strcmp(var.value, "hardware_metal"))
         return FORCE_METAL;
#endif
      if (strcmp(var.value, "software"))
         return AUTO;
   }
#endif
   return FORCE_SOFTWARE;
}

#if defined(HAVE_D3D12) || defined(HAVE_D3D11) || defined(HAVE_D3D9)
/* A Direct3D renderer, by the option that forces it; false when the
 * frontend has no such context or the build no such renderer. */
static bool rhi_intf_open_d3d(bool is_pal, enum force_renderer_type which)
{
   switch (which)
   {
#if defined(HAVE_D3D12)
      case FORCE_D3D12:
         if (!rhi_d3d12_open(is_pal))
            return false;
         rhi_on_d3d12   = true;
         rhi_type       = RHI_VULKAN;
         vk_initialized = true;
         rhi_intf_dump_init();
         rhi_intf_push_cbs();
         return true;
#endif
#if defined(HAVE_D3D11)
      case FORCE_D3D11:
         if (!rhi_d3d11_open(is_pal))
            return false;
         rhi_on_d3d11   = true;
         rhi_type       = RHI_VULKAN;
         vk_initialized = true;
         rhi_intf_dump_init();
         rhi_intf_push_cbs();
         return true;
#endif
#if defined(HAVE_D3D9)
      case FORCE_D3D9:
         if (!rhi_d3d9_open(is_pal) || !rhi_soft_open(is_pal))
            return false;
         rhi_on_d3d9 = true;
         rhi_type    = RHI_SOFTWARE;
         rhi_intf_dump_init();
         return true;
#endif
      default:
         break;
   }
   return false;
}
#endif

#if defined(RHI_METAL_BESIDE)
static bool rhi_intf_open_metal(bool is_pal)
{
   if (!rhi_metal_open(is_pal))
      return false;
   rhi_on_metal   = true;
   rhi_type       = RHI_VULKAN;
   vk_initialized = true;
   rhi_intf_dump_init();
   rhi_intf_push_cbs();
   return true;
}
#endif

/* What rhi_intf_repeats_texels goes by: a texture filter, which sprites are
 * kept from it (1: opaque ones, 2: all), and Replace Textures */
static bool     rhi_filters_textures;
static bool     rhi_replaces_textures;
static unsigned rhi_unfiltered_sprites;

bool rhi_intf_repeats_texels(bool blended)
{
   if (rhi_replaces_textures)
      return false;
   return !rhi_filters_textures || rhi_intf_on_console_grid()
         || rhi_unfiltered_sprites > (blended ? 1u : 0u);
}

static const char *rhi_option(const char *key)
{
   struct retro_variable var;
   var.key   = key;
   var.value = NULL;
   if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) || !var.value)
      return "";
   return var.value;
}

static void rhi_read_sprite_options(void)
{
   const char *value      = rhi_option(BEETLE_OPT(filter));
   rhi_filters_textures   = *value && strcmp(value, "nearest");
   rhi_replaces_textures  = !strcmp(rhi_option(BEETLE_OPT(replace_textures)),
         "enabled");
   value                  = rhi_option(BEETLE_OPT(filter_exclude_sprite));
   rhi_unfiltered_sprites = !strcmp(value, "all") ? 2
         : !strcmp(value, "opaque") ? 1 : 0;
}

bool rhi_intf_open(bool is_pal, enum force_renderer_type force_type)
{
   unsigned preferred = RETRO_HW_CONTEXT_DUMMY;
   vk_initialized     = false;
   gl_initialized     = false;
#if defined(HAVE_D3D12)
   rhi_on_d3d12       = false;
#endif
#if defined(HAVE_D3D11)
   rhi_on_d3d11       = false;
#endif
#if defined(RHI_METAL_BESIDE)
   rhi_on_metal       = false;
#endif
#if defined(HAVE_D3D9)
   rhi_on_d3d9        = false;
#endif

   tt_coh_reset();
   rhi_state_period = rhi_state_frames = 0;
   rhi_ahead_on     = false;
   rhi_read_sprite_options();

   if (force_type != FORCE_SOFTWARE)
   {
      /* Check for any hardware renderer forces before performing auto sequence.
       * One the frontend refuses goes on to that sequence: the option is
       * often another video driver's, and where the frontend may not switch
       * drivers the one that runs has a hardware renderer as well. */
      if (force_type == RHI_VULKAN_FORCE)
      {
#if defined (HAVE_VULKAN)
         if (rhi_vulkan_open(is_pal))
         {
            rhi_type = RHI_VULKAN;
            vk_initialized = true;
            rhi_intf_dump_init();
            rhi_intf_push_cbs();
            return true;
         }
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force " RHI_VULKAN_NAME " renderer. Trying what the video driver has.");
#else
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Attempted to force " RHI_VULKAN_NAME " renderer, but core was built without it. Trying what the video driver has.");

#endif
      }
#if defined(HAVE_D3D12)
      else if (force_type == FORCE_D3D12)
      {
         if (rhi_intf_open_d3d(is_pal, force_type))
            return true;
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force Direct3D 12 renderer. Trying what the video driver has.");
      }
#endif
#if defined(HAVE_D3D11)
      else if (force_type == FORCE_D3D11)
      {
         if (rhi_intf_open_d3d(is_pal, force_type))
            return true;
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force Direct3D 11 renderer. Trying what the video driver has.");
      }
#endif
#if defined(RHI_METAL_BESIDE)
      else if (force_type == FORCE_METAL)
      {
         if (rhi_intf_open_metal(is_pal))
            return true;
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force Metal renderer. Trying what the video driver has.");
      }
#endif
#if defined(HAVE_D3D9)
      else if (force_type == FORCE_D3D9)
      {
         if (rhi_intf_open_d3d(is_pal, force_type))
            return true;
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force Direct3D 9 renderer. Trying what the video driver has.");
      }
#endif
      else if (force_type == FORCE_OPENGL)
      {
#if defined (HAVE_OPENGL) || defined(HAVE_OPENGLES)
         if (rhi_gl_open(is_pal))
         {
            rhi_type = RHI_OPENGL;
            gl_initialized = true;
            rhi_intf_dump_init();
            return true;
         }
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Could not force OpenGL renderer. Trying what the video driver has.");
#else
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Attempted to force OpenGL renderer, but core was built without it. Trying what the video driver has.");
#endif
      }
      /* End forces section */

      if (!environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred))
      {
         preferred = RETRO_HW_CONTEXT_DUMMY;
      }
      /* If GET_PREFERRED_HW_RENDER is not supported by frontend, then we just go
       * down the list attempting to open a hardware renderer until we get one */

#if defined(RHI_METAL_BESIDE)
      if (preferred == RETRO_HW_CONTEXT_METAL && rhi_intf_open_metal(is_pal))
         return true;
#endif

#if defined(HAVE_VULKAN)
      if ((preferred == RETRO_HW_CONTEXT_DUMMY ||
           preferred == RHI_VULKAN_CONTEXT)
          && rhi_vulkan_open(is_pal))
      {
         rhi_type       = RHI_VULKAN;
         vk_initialized = true;
         rhi_intf_dump_init();
         rhi_intf_push_cbs();
         return true;
      }
#endif

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if ((   preferred == RETRO_HW_CONTEXT_DUMMY
           || preferred == RETRO_HW_CONTEXT_OPENGL
           || preferred == RETRO_HW_CONTEXT_OPENGL_CORE
#if defined(HAVE_OPENGLES)
           || preferred == RETRO_HW_CONTEXT_OPENGLES2
           || preferred == RETRO_HW_CONTEXT_OPENGLES3
           || preferred == RETRO_HW_CONTEXT_OPENGLES_VERSION
#endif
         )
          && rhi_gl_open(is_pal))
      {
         rhi_type       = RHI_OPENGL;
         gl_initialized = true;
         rhi_intf_dump_init();
         return true;
      }
#endif

#if defined(RHI_METAL_BESIDE)
      if (preferred == RETRO_HW_CONTEXT_DUMMY && rhi_intf_open_metal(is_pal))
         return true;
#endif

      /* The frontend's Direct3D driver's own renderer. With no preference
       * said, which is also what one says whose driver may not be switched,
       * the frontend refuses what its driver has not. */
#if defined(HAVE_D3D12)
      if ((preferred == RETRO_HW_CONTEXT_DUMMY || preferred == RETRO_HW_CONTEXT_D3D12)
            && rhi_intf_open_d3d(is_pal, FORCE_D3D12))
         return true;
#endif
#if defined(HAVE_D3D11)
      if ((preferred == RETRO_HW_CONTEXT_DUMMY || preferred == RETRO_HW_CONTEXT_D3D11)
            && rhi_intf_open_d3d(is_pal, FORCE_D3D11))
         return true;
#endif
#if defined(HAVE_D3D9)
      if ((preferred == RETRO_HW_CONTEXT_DUMMY || preferred == RETRO_HW_CONTEXT_D3D9)
            && rhi_intf_open_d3d(is_pal, FORCE_D3D9))
         return true;
#endif

      if (preferred == RETRO_HW_CONTEXT_DUMMY)
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "No hardware renderers could be opened. Falling back to software renderer.");
      else
         osd_message(3, RETRO_LOG_ERROR,
               RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION,
               "Unable to find or open hardware renderer for frontend preferred hardware context. Falling back to software renderer.");
   }

   /* rhi_soft_open(is_pal) always returns true */
   if (rhi_soft_open(is_pal))
   {
      rhi_type = RHI_SOFTWARE;
      rhi_intf_dump_init();
      return true;
   }

   return false;
}

void rhi_intf_state_vram(bool loading)
{
#if defined(TEXTURE_DUMPING_ENABLED)
   texture_tracker_vram_loading(loading);
#endif
}

void rhi_intf_close(void)
{
#if defined(RHI_DUMP)
   rhi_dump_deinit();
#endif

#if defined(TEXTURE_DUMPING_ENABLED)
   /* The game is going: its Replace Textures on/off (kept across renderer
    * rebuilds) must not carry over to the next one. */
   texture_tracker_session_reset();
#endif

   if (rhi_type != RHI_SOFTWARE)
   {
#if defined(HAVE_VULKAN)
	   if (vk_initialized)
		   return;
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
	   if (gl_initialized)
	   {
		   rhi_gl_close();
		   return;
	   }
#endif
   }
}

void rhi_intf_refresh_variables(void)
{
   rhi_read_sprite_options();

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_refresh_variables();
            break;
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_refresh_variables();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_refresh_variables();
#endif
         break;
   }
}

void rhi_intf_prepare_frame(void)
{
#ifdef RHI_DUMP
   rhi_dump_prepare_frame();
#endif

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_prepare_frame();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_prepare_frame();
#endif
         break;
   }
}

void rhi_intf_apply_pending_geometry(void)
{
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_apply_pending_geometry();
#endif
}

void rhi_intf_finalize_frame(const void *fb, unsigned width, 
                             unsigned height, unsigned pitch)
{
#ifdef RHI_DUMP
   rhi_dump_finalize_frame();
#endif
#ifdef DEBUG
   tt_log("finalize_frame display=%ux%u\n",
         (unsigned)width, (unsigned)height);
#endif

   rhi_intf_read_ahead();
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_finalize_frame(fb, width, height, pitch);
            break;
         }
#endif
         video_cb(fb, width, height, pitch);
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_finalize_frame(fb, width, height, pitch);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_finalize_frame(fb, width, height, pitch);
#endif
         break;
   }
}

void rhi_intf_set_tex_window(uint8_t tww, uint8_t twh,
                             uint8_t twx, uint8_t twy)
{
#ifdef RHI_DUMP
   rhi_dump_set_tex_window(tww, twh, twx, twy);
#endif
#ifdef DEBUG
   tt_log("set_tex_window tww=%u twh=%u twx=%u twy=%u\n",
		   (unsigned)tww, (unsigned)twh, (unsigned)twx, (unsigned)twy);
#endif

   switch (rhi_type)
   {
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_tex_window(tww, twh, twx, twy);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_tex_window(tww, twh, twx, twy);
#endif
         break;
      default:
         break;
   }
}

void rhi_intf_invalidate_clut_cache(void)
{
   switch (rhi_type)
   {
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_invalidate_clut_cache();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_invalidate_clut_cache();
#endif
         break;
      default:
         break;
   }
}

/* The CLUT the hardware renderer goes on drawing with (see
 * rhi_vulkan_read_clut_cache), for a savestate: read, and put back. */
bool rhi_intf_read_clut_cache(uint16_t x, uint16_t y, unsigned count,
      uint16_t *clut, bool *live)
{
   switch (rhi_type)
   {
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         return rhi_gl_read_clut_cache(x, y, count, clut, live);
#else
         break;
#endif
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         return rhi_vulkan_read_clut_cache(x, y, count, clut, live);
#else
         break;
#endif
      default:
         break;
   }
   return false;
}

void rhi_intf_select_clut_cache(uint16_t x, uint16_t y, unsigned count)
{
   switch (rhi_type)
   {
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_select_clut_cache(x, y, count);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_select_clut_cache(x, y, count);
#endif
         break;
      default:
         break;
   }
}

void rhi_intf_begin_pgxp_depth_group(void)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
            rhi_d3d9_begin_pgxp_depth_group();
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_begin_pgxp_depth_group();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_begin_pgxp_depth_group();
#endif
         break;
      default:
         break;
   }
}

void rhi_intf_set_draw_area(uint16_t x0, uint16_t y0,
                            uint16_t x1, uint16_t y1)
{
#ifdef RHI_DUMP
   rhi_dump_set_draw_area(x0, y0, x1, y1);
#endif
#ifdef DEBUG
   tt_log("set_draw_area top_left=(%u,%u) bot_right_inclusive=(%u,%u)\n",
         (unsigned)x0, (unsigned)y0, (unsigned)x1, (unsigned)y1);
#endif

   tt_coh_dax = x0;
   tt_coh_day = y0;
   tt_coh_daw = (x1 >= x0) ? (uint16_t)(x1 - x0 + 1) : 0;
   tt_coh_dah = (y1 >= y0) ? (uint16_t)(y1 - y0 + 1) : 0;
   tt_coh_da_pending = true;

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_draw_area(x0, y0, x1, y1);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_draw_area(x0, y0, x1, y1);
#endif
         break;
   }
}

void rhi_intf_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart)
{
#ifdef RHI_DUMP
   rhi_dump_set_vram_framebuffer_coords(xstart, ystart);
#endif

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_set_vram_framebuffer_coords(xstart, ystart);
            break;
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_vram_framebuffer_coords(xstart, ystart);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_vram_framebuffer_coords(xstart, ystart);
#endif
         break;
   }
}

void rhi_intf_set_horizontal_display_range(uint16_t x1, uint16_t x2)
{
   const uint32_t hrange = (uint32_t)x1 | ((uint32_t)x2 << 16);

   if (hrange != rhi_hrange)
   {
      /* The window's width is what the aspect ratio follows. */
      if (   RHI_CROP_WIN_WIDTH(rhi_common_crop_window(crop_overscan,
                  (int32_t)(rhi_hrange & 0xFFFFu), (int32_t)(rhi_hrange >> 16)))
          != RHI_CROP_WIN_WIDTH(rhi_common_crop_window(crop_overscan, x1, x2)))
         crop_window_dirty = true;
      rhi_hrange = hrange;
   }

#ifdef RHI_DUMP
   rhi_dump_set_horizontal_display_range(x1, x2);
#endif

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_set_horizontal_display_range(x1, x2);
            break;
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_horizontal_display_range(x1, x2);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_horizontal_display_range(x1, x2);
#endif
         break;
   }
}

void rhi_intf_set_vertical_display_range(uint16_t y1, uint16_t y2)
{
#ifdef RHI_DUMP
   rhi_dump_set_vertical_display_range(y1, y2);
#endif

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_set_vertical_display_range(y1, y2);
            break;
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_vertical_display_range(y1, y2);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_vertical_display_range(y1, y2);
#endif
         break;
   }
}

void rhi_intf_set_display_mode(bool depth_24bpp,
                               bool is_pal, 
                               bool is_480i,
                               int width_mode)
{
#ifdef RHI_DUMP
   rhi_dump_set_display_mode(depth_24bpp, is_pal, is_480i, width_mode);
#endif

   /* During the first 20 GP1(0x08) writes (the BIOS boot animation),
    * suppress the dirty flags that trigger
    * retro_set_geometry/retro_set_system_av_info, since those round-
    * trip through the frontend and can cause a window/audio re-init
    * stutter for every BIOS-boot mode flip.
    *
    * Do NOT gate the renderer state propagation -- the HW renderers'
    * scanout texture dimensions, width_mode, is_pal and is_480i must
    * always reflect the current GP1(0x08) value, otherwise programs
    * that program their final display mode once early (single-purpose
    * homebrew/test EXEs that boot, set up GP regs, then sit in a
    * display loop without re-issuing GP1(0x08)) get the renderer
    * stuck at the default (NTSC 240p, WIDTH_MODE_320) forever.
    *
    * That stuck-default produces the classic symptom: HW renderer
    * shows the EXE's content squashed/scrambled into a 350x240 window
    * even though SW renders the same content correctly at 700x576. */
   if (startup_frame_count < 20)
      startup_frame_count++;
   else
   {
      /* Enforce weird interlaced non-480i modes as interlaced */
      if (rhi_type == RHI_SOFTWARE && image_height > MEDNAFEN_CORE_GEOMETRY_BASE_H)
         is_480i = true;

      /* Is this check accurate for 240i timing? May need to be fixed later */
      if (currently_interlaced != is_480i)
      {
         currently_interlaced = is_480i;
         interlace_setting_dirty = true;
      }

      /* Also verify if this is accurate for 240i */
      if ((rhi_width_mode != width_mode) || (rhi_height_mode != (int)is_480i))
      {
         rhi_width_mode = width_mode;
         rhi_height_mode = (int)is_480i;
         aspect_ratio_dirty = true;
      }
   }

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_set_display_mode(depth_24bpp, is_pal, is_480i, (int)width_mode);
            break;
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_set_display_mode(depth_24bpp, is_pal, is_480i, width_mode);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_set_display_mode(depth_24bpp, is_pal, is_480i, width_mode);
#endif
         break;
   }
}

/* PATCH_MANAGER_PICTURE_PART: how much further what is drawn lies than its
 * whole pixels say. 0 but in a patch's picture */
static float slot_part_x;
static float slot_part_y;
static float slot_layer[RHI_SLOT_LAYERS][2];
static float slot_scale = 1.0f; /* the renderer's pixels to one */
int rhi_slot_layers;

/* To the renderer's own pixels: between two of them the texels would be
 * taken at their edges */
static float slot_part_snap(float v)
{
   return (float)floor(v * slot_scale + 0.5f) / slot_scale;
}

void rhi_intf_slot_part(float x, float y)
{
   slot_part_x = slot_part_snap(x);
   slot_part_y = slot_part_snap(y);
}

void rhi_intf_slot_layer_part(unsigned n, float x, float y)
{
   if (n < 1 || n > RHI_SLOT_LAYERS)
      return;
   /* at the console's resolution the whole pixels are the picture's */
   if (slot_scale == 1.0f)
      x = y = 0.0f;
   slot_layer[n - 1][0] = slot_part_snap(x);
   slot_layer[n - 1][1] = slot_part_snap(y);
   rhi_slot_layers      = 1;
}

void rhi_intf_slot_layer(unsigned n)
{
   slot_part_x = n ? slot_layer[n - 1][0] : 0.0f;
   slot_part_y = n ? slot_layer[n - 1][1] : 0.0f;
}

void rhi_intf_push_triangle(
      float p0x, float p0y, float p0w,
      float p1x, float p1y, float p1w,
      float p2x, float p2y, float p2w,
      uint32_t c0,
      uint32_t c1,
      uint32_t c2,
      const float *precise_rgb,
      const uint32_t *uv_fraction,
      uint16_t t0x, uint16_t t0y,
      uint16_t t1x, uint16_t t1y,
      uint16_t t2x, uint16_t t2y,
      uint16_t min_u, uint16_t min_v,
      uint16_t max_u, uint16_t max_v,
      uint16_t texpage_x, uint16_t texpage_y,
      uint16_t clut_x, uint16_t clut_y,
      uint8_t texture_blend_mode,
      uint8_t depth_shift,
      bool dither,
      int blend_mode,
      bool mask_test,
      bool set_mask,
      bool may_be_2d,
      uint32_t uv_offset)
{
   if (slot_part_x != 0.0f || slot_part_y != 0.0f)
   {
      p0x += slot_part_x; p0y += slot_part_y;
      p1x += slot_part_x; p1y += slot_part_y;
      p2x += slot_part_x; p2y += slot_part_y;
   }

#ifdef RHI_DUMP
   {
      const rhi_dump_vertex vertices[3] = {
         { p0x, p0y, p0w, c0, t0x, t0y },
         { p1x, p1y, p1w, c1, t1x, t1y },
         { p2x, p2y, p2w, c2, t2x, t2y },
      };
      const rhi_render_state state = {
         texpage_x, texpage_y, clut_x, clut_y, texture_blend_mode, depth_shift, dither, blend_mode,
         mask_test, set_mask,
      };
      rhi_dump_triangle(vertices, &state);
   }
#endif

   /* Scissor-clipped to the draw area, so it is a guaranteed superset. */
   tt_coh_mark_draw_area();

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_push_triangle(p0x, p0y, p0w, p1x, p1y, p1w, p2x, p2y, p2w,
               c0, c1, c2, precise_rgb, uv_fraction, t0x, t0y, t1x, t1y, t2x, t2y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode,
               depth_shift,
               dither,
               blend_mode, mask_test, set_mask, may_be_2d,
               uv_offset);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_push_triangle(p0x, p0y, p0w, p1x, p1y, p1w, p2x, p2y, p2w,
               c0, c1, c2, precise_rgb, uv_fraction, t0x, t0y, t1x, t1y, t2x, t2y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode,
               depth_shift,
               dither,
               blend_mode, mask_test, set_mask, may_be_2d);
#endif
         break;
   }
}

void rhi_intf_push_quad(
   float p0x, float p0y, float p0w,
   float p1x, float p1y, float p1w,
   float p2x, float p2y, float p2w,
   float p3x, float p3y, float p3w,
   uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3,
   const float *precise_rgb,
   uint16_t t0x, uint16_t t0y,
   uint16_t t1x, uint16_t t1y,
   uint16_t t2x, uint16_t t2y,
   uint16_t t3x, uint16_t t3y,
   uint16_t min_u, uint16_t min_v,
   uint16_t max_u, uint16_t max_v,
   uint16_t texpage_x, uint16_t texpage_y,
   uint16_t clut_x, uint16_t clut_y,
   uint8_t texture_blend_mode,
   uint8_t depth_shift,
   bool dither,
   int blend_mode,
   bool mask_test,
   bool set_mask,
   bool is_sprite,
   bool may_be_2d,
   uint32_t uv_offset)
{
   /* Sprites are never dithered on hardware (the software renderer
    * uses the zero dither offset for them); resolve that once here so
    * every backend and the dump see the same value. */
   const bool quad_dither = dither && !is_sprite;

   /* The console draws a quad as two triangles, the second over the first.
    * In one draw the renderers put down all the texels without bit 15
    * before the others where a quad is blended or the mask bit matters (on
    * OpenGL to any textured one, once a game has tested it): the same
    * thing, unless the quad is folded and its triangles overlap. Those go
    * as the two triangles they are. */
   if (!is_sprite && (texture_blend_mode != 0 || blend_mode != BLEND_MODE_OPAQUE || mask_test))
   {
      const float dx = p2x - p1x, dy = p2y - p1y;
      const float s0 = dx * (p0y - p1y) - dy * (p0x - p1x);
      const float s3 = dx * (p3y - p1y) - dy * (p3x - p1x);
      if ((s0 > 0.0f && s3 > 0.0f) || (s0 < 0.0f && s3 < 0.0f))
      {
         rhi_intf_push_triangle(p0x, p0y, p0w, p1x, p1y, p1w, p2x, p2y, p2w,
               c0, c1, c2, precise_rgb, NULL,
               t0x, t0y,
               t1x, t1y,
               t2x, t2y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode, depth_shift, quad_dither,
               blend_mode, mask_test, set_mask, may_be_2d, uv_offset);
         rhi_intf_push_triangle(p1x, p1y, p1w, p2x, p2y, p2w, p3x, p3y, p3w,
               c1, c2, c3, precise_rgb ? precise_rgb + 3 : NULL, NULL,
               t1x, t1y,
               t2x, t2y,
               t3x, t3y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode, depth_shift, quad_dither,
               blend_mode, mask_test, set_mask, may_be_2d, uv_offset);
         return;
      }
   }

   if (slot_part_x != 0.0f || slot_part_y != 0.0f)
   {
      float x0 = slot_part_x, y0 = slot_part_y, x1 = x0, y1 = y0;
      /* A tile that reaches the edge of the draw area still does: the game
       * has the next tile only where a whole pixel of it is seen */
      if (rhi_slot_layers && is_sprite)
      {
         const float l = (float)tt_coh_dax - p0x;
         const float t = (float)tt_coh_day - p0y;
         const float r = (float)(tt_coh_dax + tt_coh_daw) - p3x;
         const float b = (float)(tt_coh_day + tt_coh_dah) - p3y;
         if (l >= 0.0f && x0 > l)
            x0 = l;
         if (t >= 0.0f && y0 > t)
            y0 = t;
         if (r <= 0.0f && x1 < r)
            x1 = r;
         if (b <= 0.0f && y1 < b)
            y1 = b;
      }
      p0x += x0; p0y += y0;
      p1x += x1; p1y += y0;
      p2x += x0; p2y += y1;
      p3x += x1; p3y += y1;
   }

#ifdef RHI_DUMP
   {
      const rhi_dump_vertex vertices[4] = {
         { p0x, p0y, p0w, c0, t0x, t0y },
         { p1x, p1y, p1w, c1, t1x, t1y },
         { p2x, p2y, p2w, c2, t2x, t2y },
         { p3x, p3y, p3w, c3, t3x, t3y },
      };
      const rhi_render_state state = {
         texpage_x, texpage_y, clut_x, clut_y, texture_blend_mode, depth_shift, quad_dither, blend_mode,
         mask_test, set_mask,
      };
      rhi_dump_quad(vertices, &state);
   }
#endif

   /* Scissor-clipped to the draw area, so it is a guaranteed superset. */
   tt_coh_mark_draw_area();

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_push_quad(p0x, p0y, p0w, p1x, p1y, p1w, p2x, p2y, p2w, p3x, p3y, p3w,
               c0, c1, c2, c3, precise_rgb,
               t0x, t0y, t1x, t1y, t2x, t2y, t3x, t3y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode,
               depth_shift,
               quad_dither,
               blend_mode, mask_test, set_mask, is_sprite, may_be_2d,
               uv_offset);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_push_quad(p0x, p0y, p0w, p1x, p1y, p1w, p2x, p2y, p2w, p3x, p3y, p3w,
               c0, c1, c2, c3, precise_rgb,
               t0x, t0y, t1x, t1y, t2x, t2y, t3x, t3y,
               min_u, min_v, max_u, max_v,
               texpage_x, texpage_y, clut_x, clut_y,
               texture_blend_mode,
               depth_shift,
               quad_dither,
               blend_mode, mask_test, set_mask, is_sprite, may_be_2d);
#endif
         break;
   }
}

/* The projected grid bars are one console pixel thick. A binary edge
 * makes a nearly level bar change slope as it crosses a sample row.
 * Give the outer quarter of a render pixel on either side of each
 * edge half coverage, keeping the original center and total width.
 * Use the same half-pixel end caps as the hardware line expansion. */
static bool rhi_projected_bar(float x0, float y0, float x1, float y1,
      uint32_t color, bool dither)
{
   float dx = x1 - x0, dy = y1 - y0;
   float slope, pad;
   unsigned pass, scale = 0;

   if (fabsf(dx) <= fabsf(dy))
      return false;
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      scale = rhi_gl_render_scale();
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      scale = psx_gpu_vulkan_scale;
#endif
   if (scale < 2)
      return false;

   slope = dy / dx;
   pad = 0.25f / scale;
   for (pass = 0; pass < 2; pass++, pad = -pad)
   {
      float l = (dx > 0 ? x0 : x1) - pad;
      float r = (dx > 0 ? x1 : x0) + 1.0f + pad;
      float a = (dx > 0 ? y0 : y1) - (0.5f + pad) * slope;
      float b = (dx > 0 ? y1 : y0) + (0.5f + pad) * slope;
      rhi_intf_push_quad(l, a - pad, 1.0f, l, a + 1.0f + pad, 1.0f,
            r, b - pad, 1.0f, r, b + 1.0f + pad, 1.0f,
            color, color, color, color, NULL,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            dither, pass ? BLEND_MODE_OPAQUE : BLEND_MODE_AVERAGE,
            false, false, false, false, 0);
   }
   return true;
}

void rhi_intf_push_line(int16_t p0x, int16_t p0y,
      int16_t p1x, int16_t p1y, const float *precise,
      uint32_t c0, uint32_t c1,
      bool dither,
      int blend_mode,
      bool mask_test,
      bool set_mask)
{
   const float x0 = precise ? precise[0] : p0x;
   const float y0 = precise ? precise[1] : p0y;
   const float x1 = precise ? precise[2] : p1x;
   const float y1 = precise ? precise[3] : p1y;
   if (precise && c0 == c1 && blend_mode == BLEND_MODE_OPAQUE &&
         !mask_test && !set_mask && rhi_projected_bar(x0, y0, x1, y1, c0, dither))
      return;
#ifdef RHI_DUMP
   {
      /* The dump format records the original integer command. */
      const rhi_dump_line_data line = {
         p0x, p0y, p1x, p1y, c0, c1, dither, blend_mode,
         mask_test, set_mask,
      };
      rhi_dump_line(&line);
   }
#endif

   tt_coh_mark_draw_area();

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_push_line(x0, y0, x1, y1, c0, c1, dither, blend_mode, mask_test, set_mask);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_push_line(x0, y0, x1, y1, c0, c1, dither, blend_mode, mask_test, set_mask);
#endif
         break;
   }
}

/* BEETLE_RHI_COHERENCE_CHECK=1: after every read, read the whole rect
 * again and log any pixel the coherence map left stale in the CPU copy.
 * tools/rhi_coherence/rollback_lanes.sh runs with it. */
static int rhi_coh_check = -1;

static bool rhi_intf_read_rects(const tt_coh_rect *r, unsigned n, uint16_t *vram);

static void rhi_intf_check_read(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
      const uint16_t *vram, unsigned parts)
{
   static uint16_t *full;
   tt_coh_rect      whole;
   unsigned         xx, yy, bad = 0;
   if ((unsigned)x + w > TT_COH_VRAM_W || (unsigned)y + h > TT_COH_VRAM_H)
      return;
   if (!full && !(full = (uint16_t *)malloc(TT_COH_VRAM_W * TT_COH_VRAM_H * sizeof(uint16_t))))
      return;
   memcpy(full, vram, TT_COH_VRAM_W * TT_COH_VRAM_H * sizeof(uint16_t));
   whole.x = x; whole.y = y; whole.w = w; whole.h = h;
   if (!rhi_intf_read_rects(&whole, 1, full))
      return;
   for (yy = y; yy < (unsigned)y + h; yy++)
      for (xx = x; xx < (unsigned)x + w; xx++)
         if (full[yy * TT_COH_VRAM_W + xx] != vram[yy * TT_COH_VRAM_W + xx])
            bad++;
   if (bad && log_cb)
      log_cb(RETRO_LOG_ERROR, "[rhi_coherence] stale: read (%u,%u %ux%u) in %u part(s) "
            "left %u pixel(s) differing from the GPU\n",
            (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h, parts, bad);
   else if (log_cb)
      log_cb(RETRO_LOG_DEBUG, "[rhi_coherence] read (%u,%u %ux%u) in %u part(s) checked\n",
            (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h, parts);
}

bool rhi_intf_read_vram(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *vram)
{
   bool        ret = false;
   tt_coh_rect r[TT_COH_MAX_RECTS];
   unsigned    n;
#ifdef DEBUG
   tt_log("read_vram rect=(%u,%u %ux%u)\n",
         (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h);
#endif

   /* Skip the blocking GPU->CPU fence when the rect is already coherent
    * in g->vram, and otherwise fetch only its dirty parts. */
   if (rhi_coh_check < 0)
   {
      const char *e = getenv("BEETLE_RHI_COHERENCE_CHECK");
      rhi_coh_check = (e && *e && *e != '0') ? 1 : 0;
   }

   n = tt_coh_read_rects(x, y, w, h, r);
   if (!n)
   {
      if (rhi_coh_check)
         rhi_intf_check_read(x, y, w, h, vram, 0);
      return true;
   }

   ret = rhi_intf_read_rects(r, n, vram);
   if (ret && rhi_coh_check)
      rhi_intf_check_read(x, y, w, h, vram, n);

   /* On a successful readback the rect now mirrors the GPU. */
   if (ret)
   {
      tt_coh_clean_rect(x, y, w, h);
      tt_coh_da_pending = true;
   }

   return ret;
}

static void rhi_intf_read_ahead(void)
{
#if defined(HAVE_VULKAN) || defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   tt_coh_rect r[TT_COH_MAX_RECTS];
   uint16_t    q[TT_COH_MAX_RECTS][4];
   unsigned    i, n;

   rhi_ahead_on = false;
   if (rhi_state_frames < UINT_MAX)
      rhi_state_frames++;
   /* (the part so far of an upload the frame ends in goes to the GPU with
    * the state, which is a write) */
   if (     rhi_type == RHI_SOFTWARE || rhi_state_frames != rhi_state_period
         || GPU_UploadOpen()
         || rhi_intf_has_software_renderer() || !rhi_intf_context_ready())
      return;
   n = tt_coh_read_rects(0, 0, TT_COH_VRAM_W, TT_COH_VRAM_H, r);
   for (i = 0; i < n; i++)
   {
      q[i][0] = (uint16_t)r[i].x;
      q[i][1] = (uint16_t)r[i].y;
      q[i][2] = (uint16_t)r[i].w;
      q[i][3] = (uint16_t)r[i].h;
   }
   if (!n)
      return;
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_ahead_on = rhi_vulkan_read_ahead((const uint16_t (*)[4])q, n);
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      rhi_ahead_on = rhi_gl_read_ahead((const uint16_t (*)[4])q, n);
#endif
   rhi_ahead_epoch   = tt_coh_epoch;
   /* the next drawing is a write, in the drawing area it was in or not */
   tt_coh_da_pending = true;
#endif
}

bool rhi_intf_read_vram_state(uint16_t *vram)
{
   const bool ahead = rhi_ahead_on && rhi_ahead_epoch == tt_coh_epoch;
   bool       done  = false;

   rhi_ahead_on     = false;
   if (rhi_state_frames)
      rhi_state_period = rhi_state_frames;
   rhi_state_frames = 0;
   if (ahead)
   {
#if defined(HAVE_VULKAN)
      if (rhi_type == RHI_VULKAN)
         done = rhi_vulkan_read_ahead_end(vram);
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (rhi_type == RHI_OPENGL)
         done = rhi_gl_read_ahead_end(vram);
#endif
   }
   if (!done)
      return rhi_intf_read_vram(0, 0, TT_COH_VRAM_W, TT_COH_VRAM_H, vram);
   if (rhi_coh_check > 0)
   {
      log_cb(RETRO_LOG_DEBUG, "[rhi_coherence] state read ahead\n");
      rhi_intf_check_read(0, 0, TT_COH_VRAM_W, TT_COH_VRAM_H, vram, 0);
   }
   tt_coh_clean_rect(0, 0, TT_COH_VRAM_W, TT_COH_VRAM_H);
   tt_coh_da_pending = true;
   return true;
}

/* Fetch the rects from the active backend. */
static bool rhi_intf_read_rects(const tt_coh_rect *r, unsigned n, uint16_t *vram)
{
   bool     ret = false;
   unsigned i;

   switch (rhi_type)
   {
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         {
            /* All parts in one submission and one fence. */
            uint16_t q[TT_COH_MAX_RECTS][4];
            for (i = 0; i < n; i++)
            {
               q[i][0] = (uint16_t)r[i].x;
               q[i][1] = (uint16_t)r[i].y;
               q[i][2] = (uint16_t)r[i].w;
               q[i][3] = (uint16_t)r[i].h;
            }
            ret = rhi_vulkan_read_vram_rects((const uint16_t (*)[4])q, n, vram);
         }
#endif
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         /* The first read waits for rendering; the rest find it done. */
         ret = true;
         for (i = 0; i < n && ret; i++)
            ret = rhi_gl_read_vram((uint16_t)r[i].x, (uint16_t)r[i].y,
                  (uint16_t)r[i].w, (uint16_t)r[i].h, vram);
#endif
         break;
      default:
         break;
   }
   return ret;
}

void rhi_intf_load_image(uint16_t x, uint16_t y,
      uint16_t w, uint16_t h,
      const uint16_t *src, uint32_t stride, bool mask_test, bool set_mask)
{
#ifdef RHI_DUMP
   rhi_dump_load_image(x, y, w, h, src, stride, mask_test, set_mask);
#endif
#ifdef DEBUG
   tt_log("load_image rect=(%u,%u %ux%u) mask_test=%d set_mask=%d\n",
         (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h,
         (int)mask_test, (int)set_mask);
#endif

   tt_coh_epoch++;
   /* Unmasked FBWrite makes g->vram and GPU coherent for the rect. A masked
    * upload writes every pixel to g->vram but the GPU skips mask-blocked
    * ones, so the region may diverge - treat it as dirty. */
   if (mask_test)
   {
      tt_coh_dirty(x, y, w, h);
   }
   else
   {
      tt_coh_clean_rect(x, y, w, h);
      tt_coh_da_pending = true;   /* a clean inside the draw area must re-arm marking */
   }

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_load_image(x, y, w, h, src, stride, mask_test, set_mask);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_load_image(x, y, w, h, src, stride, mask_test, set_mask);
#endif
         break;
   }
}

static void fill_rect_rows(uint32_t color,
      uint16_t x, uint16_t y,
      uint16_t w, uint16_t h)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_fill_rect(color, x, y, w, h);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_fill_rect(color, x, y, w, h);
#endif
         break;
   }
}

/* No wider than what is left of VRAM at x */
static void fill_rect_inside(uint32_t color,
      uint16_t x, uint16_t y,
      uint16_t w, uint16_t h)
{
   if (y + h > 512)
   {
      fill_rect_rows(color, x, 0, w, y + h - 512);
      h = 512 - y;
   }
   fill_rect_rows(color, x, y, w, h);
}

void rhi_intf_fill_rect(uint32_t color,
      uint16_t x, uint16_t y,
      uint16_t w, uint16_t h)
{
#ifdef RHI_DUMP
   rhi_dump_fill_rect(color, x, y, w, h);
#endif
#ifdef DEBUG
   tt_log("fill_rect rect=(%u,%u %ux%u) color=0x%06x\n",
		   (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h,
		   (unsigned)(color & 0xFFFFFFu));
#endif

   tt_coh_dirty(x, y, w, h);

   /* What is past an edge of VRAM goes around to the other */
   y &= 511;
   if (x + w > 1024)
   {
      fill_rect_inside(color, 0, y, x + w - 1024, h);
      w = 1024 - x;
   }
   fill_rect_inside(color, x, y, w, h);
}

void rhi_intf_copy_rect(uint16_t src_x, uint16_t src_y,
      uint16_t dst_x, uint16_t dst_y,
      uint16_t w, uint16_t h, 
      bool mask_test, bool set_mask)
{
#ifdef RHI_DUMP
   rhi_dump_copy_rect(src_x, src_y, dst_x, dst_y, w, h, mask_test, set_mask);
#endif
#ifdef DEBUG
   tt_log("copy_rect src=(%u,%u) dst=(%u,%u) %ux%u mask_test=%d set_mask=%d\n",
         (unsigned)src_x, (unsigned)src_y,
         (unsigned)dst_x, (unsigned)dst_y,
         (unsigned)w, (unsigned)h,
         (int)mask_test, (int)set_mask);
#endif

   tt_coh_dirty(dst_x, dst_y, w, h);

   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         break;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         rhi_gl_copy_rect(src_x, src_y, dst_x, dst_y,
               w, h, mask_test, set_mask);
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         rhi_vulkan_copy_rect(src_x, src_y, dst_x, dst_y, w, h, mask_test, set_mask);
#endif
         break;
   }
}

bool rhi_intf_has_software_renderer(void)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         return true;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         return rhi_gl_has_software_renderer();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         return rhi_vulkan_has_software_renderer();
#else
         break;
#endif
   }

   return false;
}

/* Whether the active renderer's HW context is currently usable. The software
 * renderer is always ready; the HW backends report whether their device/GL
 * context is live (between context_reset and context_destroy). retro_run uses
 * this to avoid driving the display pipeline while a HW context is down. */
bool rhi_intf_context_ready(void)
{
   switch (rhi_type)
   {
      case RHI_SOFTWARE:
         return true;
      case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         return rhi_gl_context_ready();
#endif
         break;
      case RHI_VULKAN:
#if defined(HAVE_VULKAN)
         return rhi_vulkan_context_ready();
#else
         break;
#endif
   }

   return false;
}

/* The 32-pixel column groups of the 8-row block row `br` where the GPU's
 * VRAM may differ from GPU.vram, bit n for pixels [32n, 32n + 32). */
uint32_t rhi_intf_vram_dirty_groups(unsigned br)
{
   return tt_coh_dirty_groups(br);
}

/* Keep tokens distinct if the renderer changes while a state is retained. */
#define RHI_GL_SNAPSHOT_SLOT (UINT32_C(1) << 31)
#define RHI_SW_SNAPSHOT_SLOT (UINT32_C(1) << 30)
#define RHI_D3D9_SNAPSHOT_SLOT (UINT32_C(1) << 29)
bool rhi_intf_snapshot_save(uint32_t *slot, uint32_t *gen)
{
#if defined(HAVE_D3D9)
   if (rhi_on_d3d9)
   {
      if (!rhi_d3d9_snapshot_save(slot, gen))
         return false;
      *slot |= RHI_D3D9_SNAPSHOT_SLOT;
      return true;
   }
#endif
   if (rhi_type == RHI_SOFTWARE && GPU_SoftwareSnapshotSave(slot, gen))
   {
      *slot |= RHI_SW_SNAPSHOT_SLOT;
      return true;
   }
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL && rhi_gl_snapshot_save(slot, gen))
   {
      *slot |= RHI_GL_SNAPSHOT_SLOT;
      return true;
   }
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      return rhi_vulkan_snapshot_save(slot, gen);
#endif
   return false;
}

bool rhi_intf_snapshot_valid(uint32_t slot, uint32_t gen)
{
#if defined(HAVE_D3D9)
   if (slot & RHI_D3D9_SNAPSHOT_SLOT)
      return rhi_on_d3d9 && rhi_d3d9_snapshot_valid(slot & ~RHI_D3D9_SNAPSHOT_SLOT, gen);
#endif
   if (slot & RHI_SW_SNAPSHOT_SLOT)
      return rhi_type == RHI_SOFTWARE &&
            GPU_SoftwareSnapshotValid(slot & ~RHI_SW_SNAPSHOT_SLOT, gen);
   if (slot & RHI_GL_SNAPSHOT_SLOT)
   {
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (rhi_type == RHI_OPENGL)
         return rhi_gl_snapshot_valid(slot & ~RHI_GL_SNAPSHOT_SLOT, gen);
#endif
      return false;
   }
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      return rhi_vulkan_snapshot_valid(slot, gen);
#endif
   return false;
}

bool rhi_intf_snapshot_restore(uint32_t slot, uint32_t gen)
{
   bool restored = false;
#if defined(HAVE_D3D9)
   if (slot & RHI_D3D9_SNAPSHOT_SLOT)
      return rhi_on_d3d9 && rhi_d3d9_snapshot_restore(slot & ~RHI_D3D9_SNAPSHOT_SLOT, gen);
#endif
   if (slot & RHI_SW_SNAPSHOT_SLOT)
      return rhi_type == RHI_SOFTWARE &&
            GPU_SoftwareSnapshotRestore(slot & ~RHI_SW_SNAPSHOT_SLOT, gen);
   if (slot & RHI_GL_SNAPSHOT_SLOT)
   {
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (rhi_type == RHI_OPENGL)
         restored = rhi_gl_snapshot_restore(slot & ~RHI_GL_SNAPSHOT_SLOT, gen);
#endif
   }
#if defined(HAVE_VULKAN)
   else if (rhi_type == RHI_VULKAN)
      restored = rhi_vulkan_snapshot_restore(slot, gen);
#endif

   /* Recheck the native mirror after rollback; preserve the restored draw area. */
   if (restored)
      tt_coh_invalidate();
   return restored;
}

void rhi_intf_return_to_frontend(void)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      rhi_gl_return_to_frontend();
#endif
}

void rhi_intf_snapshot_release(uint32_t slot, uint32_t gen)
{
#if defined(HAVE_D3D9)
   if (slot & RHI_D3D9_SNAPSHOT_SLOT)
   {
      rhi_d3d9_snapshot_release(slot & ~RHI_D3D9_SNAPSHOT_SLOT, gen);
      return;
   }
#endif
   if (slot & RHI_SW_SNAPSHOT_SLOT)
   {
      GPU_SoftwareSnapshotRelease(slot & ~RHI_SW_SNAPSHOT_SLOT, gen);
      return;
   }
   if (slot & RHI_GL_SNAPSHOT_SLOT)
   {
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (rhi_type == RHI_OPENGL)
         rhi_gl_snapshot_release(slot & ~RHI_GL_SNAPSHOT_SLOT, gen);
#endif
      return;
   }
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_snapshot_release(slot, gen);
#endif
}

bool rhi_intf_slot_begin(void)
{
   unsigned scale = 0;
   rhi_intf_slot_part(0.0f, 0.0f);
   rhi_slot_layers = 0;
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      scale = rhi_gl_slot_begin();
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      scale = rhi_vulkan_slot_begin();
#endif
   if (scale)
      slot_scale = (float)scale;
   return scale != 0;
}

void rhi_intf_slot_stash(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
      bool back)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      rhi_gl_slot_stash(x, y, w, h, back);
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_slot_stash(x, y, w, h, back);
#endif
}

bool rhi_intf_slot_capture(unsigned slot, uint16_t x, uint16_t y,
      uint16_t w, uint16_t h)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      return rhi_gl_slot_capture(slot, x, y, w, h);
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      return rhi_vulkan_slot_capture(slot, x, y, w, h);
#endif
   return false;
}

void rhi_intf_slot_end(void)
{
   rhi_intf_slot_part(0.0f, 0.0f);
   rhi_slot_layers = 0;
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      rhi_gl_slot_end();
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_slot_end();
#endif
}

void rhi_intf_slot_show(int slot)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
   if (rhi_type == RHI_OPENGL)
      rhi_gl_slot_show(slot);
#endif
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_slot_show(slot);
#endif
}

void rhi_intf_history_restart(void)
{
#if defined(HAVE_VULKAN)
   if (rhi_type == RHI_VULKAN)
      rhi_vulkan_history_restart();
#endif
}

void rhi_intf_toggle_display(bool status)
{
#ifdef RHI_DUMP
   rhi_dump_toggle_display(status);
#endif

    switch (rhi_type)
    {
    case RHI_SOFTWARE:
#if defined(HAVE_D3D9)
         if (rhi_on_d3d9)
         {
            rhi_d3d9_toggle_display(status);
            break;
         }
#endif
        break;
    case RHI_OPENGL:
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      rhi_gl_toggle_display(status);
#endif
        break;
    case RHI_VULKAN:
#if defined(HAVE_VULKAN)
      rhi_vulkan_toggle_display(status);
#endif
        break;
    }
}

double rhi_console_timing_fps(void)
{
   bool pal_timings = content_is_pal && !fast_pal;

   if (core_timing_fps_mode == FORCE_PROGRESSIVE_TIMING)
      return (pal_timings ? FPS_PAL_NONINTERLACED : FPS_NTSC_NONINTERLACED);

   else if (core_timing_fps_mode == FORCE_INTERLACED_TIMING)
      return (pal_timings ? FPS_PAL_INTERLACED : FPS_NTSC_INTERLACED);

   /*else AUTO_TOGGLE_TIMING */
   return (pal_timings ?
               (currently_interlaced ? FPS_PAL_INTERLACED : FPS_PAL_NONINTERLACED) :
               (currently_interlaced ? FPS_NTSC_INTERLACED : FPS_NTSC_NONINTERLACED));
}

double rhi_common_get_timing_fps(void)
{
   /* the vertical blank's rate, which a patch can change */
   return patch_manager_rate(rhi_console_timing_fps());
}

double rhi_common_get_sample_rate(void)
{
   /* A patch that keeps the console's time presents its pictures at the
    * setting's rate, so many in so many of the console's fields: where
    * that is not the console's own rate times the ratio (60 for 59.83),
    * the console's time is played that much faster, its sound with it */
   const double console = rhi_console_timing_fps();
   unsigned presents, fields;
   if (patch_manager_stock_time(console, &presents, &fields))
      return SOUND_FREQUENCY * patch_manager_rate(console) * fields
         / (console * presents);
   return SOUND_FREQUENCY;
}

uint32_t rhi_common_crop_window(int crop_overscan, int32_t x1, int32_t x2)
{
   int32_t width = x2 - x1;
   int32_t start;

   if (width <= 2560)
      return 608u | (2560u << 16);

   if (width > 2800)
      width = 2800;

   /* Every window stays on the 2800-clock line, which starts at clock
    * 488.  Where the dynamic crop pulls the picture over to the window,
    * the window moves left as far as the picture needs; elsewhere it
    * starts with the picture, and the line's end cuts what runs past. */
   if (crop_overscan == 2 && x1 < 938)
   {
      start = 3288 - width;
      if (start > 608)
         start = 608;
   }
   else
   {
      start = x1 < 488 ? 488 : x1;
      if (start > 3288 - 2560)
         start = 3288 - 2560;
      if (width > 3288 - start)
         width = 3288 - start;
   }

   return (uint32_t)start | ((uint32_t)width << 16);
}

/* The camera patch targets the active picture. Apply its framing to
 * the renderer's working values, leaving the frontend options intact. */
void rhi_common_patch_crop(int *overscan, int *offset, unsigned *crop,
      int *first, int *last, int *first_pal, int *last_pal)
{
   const patch_manager_crop_t *frame = patch_manager_widescreen_crop();
   if (frame)
   {
      *overscan = frame->overscan;
      *offset   = 0;
      *crop     = 0;
      if (frame->pal)
      {
         *first_pal = frame->first;
         *last_pal  = frame->last;
      }
      else
      {
         *first = frame->first;
         *last  = frame->last;
      }
   }
}

float rhi_common_get_aspect_ratio(bool pal_content, int crop_overscan,
                                  int first_visible_scanline, int last_visible_scanline,
                                  int aspect_ratio_setting, bool vram_override, bool widescreen_override,
                                  int widescreen_hack_aspect_ratio_setting)
{
   float ar              = (4.0 / 3.0);
   const int crop_clocks = RHI_CROP_WIN_WIDTH(rhi_common_crop_window(crop_overscan,
            (int32_t)(rhi_hrange & 0xFFFFu), (int32_t)(rhi_hrange >> 16)));

   /* Current assumptions
    *    When crop_overscan isn't 0, the crop window (rhi_common_crop_window) is kept
    *    aspect_ratio_setting is one of the following:
    *          0 - Corrected
    *          1 - Uncorrected (1:1 PAR)
    *          2 - Force 4:3 (traditionally what Beetle PSX has done prior to adding in this setting)
    *          3 - Force NTSC (get corrected NTSC aspect ratio even with PAL games)
    *
    * Aspect ratio overrides - VRAM and widescreen take precedence */

   if (vram_override)
      return 2.0 / 1.0;

   if (patch_manager_widescreen_aspect)
      return patch_manager_widescreen_aspect;

   if (widescreen_override)
      switch(widescreen_hack_aspect_ratio_setting)
      {
         case 0:
            return (16.0 / 10.0);
         case 1:
            return (16.0 / 9.0);
         case 2:
            return (18.0 / 9.0);
         case 3:
            return (19.0 / 9.0);
         case 4:
            return (20.0 / 9.0);
         case 5:
            return (64.0 / 27.0);
         case 6:
            return (32.0 / 9.0);
      }

   if (aspect_ratio_setting == 0) /* Corrected */
   {
      int num_vis_scanlines = last_visible_scanline - first_visible_scanline + 1;

      /* Calculate horizontal scaling in terms of gpu clock cycles */
      ar *= (crop_overscan ? (crop_clocks / 2800.0) : 1.0);

      /* Calculate vertical scaling in terms of visible scanline count */
      ar *= (pal_content ? (288.0 / num_vis_scanlines) : (240.0 / num_vis_scanlines));

      return ar;
   }
   else if (aspect_ratio_setting == 1) /* Uncorrected */
   {
      int width_base;
      int clock_div;
      double height_base;

      switch (rhi_width_mode)
      {
         case WIDTH_MODE_256:
            clock_div = 10;
            break;
         case WIDTH_MODE_512:
            clock_div = 5;
            break;
         case WIDTH_MODE_640:
            clock_div = 4;
            break;
         case WIDTH_MODE_368:
            clock_div = 7;
            break;
         default:
            clock_div = 8;
            break;
      }

      /* Rounded to the dot, as the software crop rounds it */
      width_base = ((crop_overscan ? crop_clocks : 2800) + clock_div / 2) / clock_div;

      height_base = (last_visible_scanline - first_visible_scanline + 1) *
                    (rhi_height_mode == HEIGHT_MODE_480 ? 2.0 : 1.0);

      /* Calculate aspect ratio as quotient of raw native framebuffer width and height */
      return width_base / height_base;
   }
   else if (aspect_ratio_setting == 3) /* Force NTSC */
   {
      int num_vis_scanlines = last_visible_scanline - first_visible_scanline + 1;

      ar *= (crop_overscan ? (crop_clocks / 2800.0) : 1.0);
      ar *= (240.0 / num_vis_scanlines);

      return ar;
   }
	else if (aspect_ratio_setting == 4) /* Force 16:9 */
   {
      return (16.0 / 9.0);
   }

   return ar; /* 4:3 */
}
