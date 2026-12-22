/* The core on a Direct3D 9 device, through the frontend's device
 * (libretro_d3d9.h). The plan is in rhi/D3D_BACKENDS.md: Direct3D 9 has
 * shader model 3, with no integers, no texel fetches and no compute, so
 * the Vulkan renderer's shaders cannot run on it and this is to be a
 * renderer of its own, after the OpenGL one's design.
 *
 * What is here is its first stage, the frame's way to the frontend: the
 * context, the frame textures by sync index, the device taken and given
 * back around every use, and the device lost and reset. The picture is
 * still the software rasterizer's, copied into the frame texture; the
 * drawing commands come next, and nothing else here changes when they do.
 *
 * The interface's rules, all of which the test host counts breaches of
 * (tools/d3dhost/d3d9host.c):
 *  - the device is touched only between lock_context and unlock_context,
 *    and is never held across video_refresh or the return from retro_run;
 *  - wait_sync_index is called before a frame's texture is written, and
 *    never with the device held;
 *  - there is one frame texture for each index the mask has;
 *  - context_destroy leaves nothing of the core's on the device, so the
 *    frontend can reset it.
 *
 * C89. */
#if defined(HAVE_D3D9)

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <string.h>

#include <libretro.h>
#include <libretro_d3d9.h>

#include "libretro_cbs.h"
#include "libretro_options.h"
#include "rhi_lib_d3d9.h"

extern retro_log_printf_t log_cb;

#define RHI_D3D9_SYNC_INDICES 32

static struct
{
   const struct retro_hw_render_interface_d3d9 *d3d9_iface;
   IDirect3DDevice9  *d3d9_device;
   /* The frame textures, one for each sync index: all of one size, the
    * largest frame there has been, of which a frame shows its own part. */
   IDirect3DTexture9 *d3d9_frame[RHI_D3D9_SYNC_INDICES];
   unsigned           d3d9_frame_width, d3d9_frame_height;
   unsigned           d3d9_shown_width, d3d9_shown_height;
   bool               d3d9_frame_shown;
} rhi_d3d9;

static struct retro_hw_render_callback rhi_d3d9_hw_render;

/* With the device held. */
static void rhi_d3d9_release_frames(void)
{
   unsigned i;
   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
      if (rhi_d3d9.d3d9_frame[i])
      {
         IDirect3DTexture9_Release(rhi_d3d9.d3d9_frame[i]);
         rhi_d3d9.d3d9_frame[i] = NULL;
      }
   rhi_d3d9.d3d9_frame_width  = 0;
   rhi_d3d9.d3d9_frame_height = 0;
   rhi_d3d9.d3d9_frame_shown  = false;
}

/* With the device held: a texture for every index the frontend has, all
 * made here and now, so that no frame in play makes one. They are made
 * again only for a frame larger than any before it. */
static bool rhi_d3d9_make_frames(unsigned width, unsigned height)
{
   const unsigned mask = rhi_d3d9.d3d9_iface->get_sync_index_mask(rhi_d3d9.d3d9_iface->handle);
   unsigned i;

   rhi_d3d9.d3d9_iface->set_texture(rhi_d3d9.d3d9_iface->handle, NULL);
   rhi_d3d9_release_frames();
   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
   {
      if (!(mask & (1u << i)))
         continue;
      /* (written whole every frame, never read: a dynamic texture, which
       * a device with the Ex interface has as well) */
      if (FAILED(IDirect3DDevice9_CreateTexture(rhi_d3d9.d3d9_device, width, height, 1,
                  D3DUSAGE_DYNAMIC, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT,
                  &rhi_d3d9.d3d9_frame[i], NULL)))
      {
         rhi_d3d9.d3d9_frame[i] = NULL;
         rhi_d3d9_release_frames();
         return false;
      }
   }
   rhi_d3d9.d3d9_frame_width  = width;
   rhi_d3d9.d3d9_frame_height = height;
   return true;
}

static void rhi_d3d9_context_reset(void)
{
   const struct retro_hw_render_interface_d3d9 *iface = NULL;

   rhi_d3d9.d3d9_iface  = NULL;
   rhi_d3d9.d3d9_device = NULL;
   if (     !environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface)
         || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D9
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D9_VERSION
         || !iface->device)
   {
      if (log_cb)
         log_cb(RETRO_LOG_ERROR, "[D3D9] the frontend gave no Direct3D 9 interface\n");
      return;
   }
   rhi_d3d9.d3d9_iface  = iface;
   rhi_d3d9.d3d9_device = iface->device;

   iface->lock_context(iface->handle);
   if (!rhi_d3d9_make_frames(MEDNAFEN_CORE_GEOMETRY_MAX_W, MEDNAFEN_CORE_GEOMETRY_MAX_H) && log_cb)
      log_cb(RETRO_LOG_ERROR, "[D3D9] no frame textures\n");
   iface->unlock_context(iface->handle);
}

static void rhi_d3d9_context_destroy(void)
{
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   if (!iface)
      return;
   iface->lock_context(iface->handle);
   iface->set_texture(iface->handle, NULL);
   rhi_d3d9_release_frames();
   iface->unlock_context(iface->handle);
   rhi_d3d9.d3d9_iface  = NULL;
   rhi_d3d9.d3d9_device = NULL;
}

bool rhi_d3d9_open(bool is_pal)
{
   (void)is_pal;
   memset(&rhi_d3d9, 0, sizeof(rhi_d3d9));
   memset(&rhi_d3d9_hw_render, 0, sizeof(rhi_d3d9_hw_render));
   rhi_d3d9_hw_render.context_type    = RETRO_HW_CONTEXT_D3D9;
   rhi_d3d9_hw_render.version_major   = 9;
   rhi_d3d9_hw_render.version_minor   = 0;
   rhi_d3d9_hw_render.context_reset   = rhi_d3d9_context_reset;
   rhi_d3d9_hw_render.context_destroy = rhi_d3d9_context_destroy;
   rhi_d3d9_hw_render.cache_context   = false;
   return environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &rhi_d3d9_hw_render);
}

/* The software rasterizer's frame (X8R8G8B8, @pitch bytes a row) goes into
 * this sync index's texture and is handed over. NULL repeats the frame
 * the frontend has. */
void rhi_d3d9_finalize_frame(const void *fb, unsigned width,
      unsigned height, unsigned pitch)
{
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   IDirect3DTexture9 *frame;
   D3DLOCKED_RECT     lock;
   unsigned           index, y;
   bool               shown = false;

   if (!fb || !iface || !width || !height)
   {
      video_cb(NULL, rhi_d3d9.d3d9_shown_width, rhi_d3d9.d3d9_shown_height, 0);
      return;
   }

   index = iface->get_sync_index(iface->handle);
   /* (before the device is taken: the frontend needs it to finish) */
   iface->wait_sync_index(iface->handle);
   iface->lock_context(iface->handle);
   if (     width  > rhi_d3d9.d3d9_frame_width
         || height > rhi_d3d9.d3d9_frame_height)
      rhi_d3d9_make_frames(
            width  > rhi_d3d9.d3d9_frame_width  ? width  : rhi_d3d9.d3d9_frame_width,
            height > rhi_d3d9.d3d9_frame_height ? height : rhi_d3d9.d3d9_frame_height);
   frame = index < RHI_D3D9_SYNC_INDICES ? rhi_d3d9.d3d9_frame[index] : NULL;
   if (frame && SUCCEEDED(IDirect3DTexture9_LockRect(frame, 0, &lock, NULL, D3DLOCK_DISCARD)))
   {
      const uint8_t *src = (const uint8_t *)fb;
      uint8_t       *dst = (uint8_t *)lock.pBits;
      for (y = 0; y < height; y++)
         memcpy(dst + (size_t)y * (size_t)lock.Pitch, src + (size_t)y * pitch, (size_t)width * 4);
      IDirect3DTexture9_UnlockRect(frame, 0);
      iface->set_texture(iface->handle, frame);
      shown = true;
   }
   iface->unlock_context(iface->handle);

   if (shown)
   {
      rhi_d3d9.d3d9_shown_width  = width;
      rhi_d3d9.d3d9_shown_height = height;
      rhi_d3d9.d3d9_frame_shown  = true;
      video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
   }
   else
      video_cb(NULL, rhi_d3d9.d3d9_shown_width, rhi_d3d9.d3d9_shown_height, 0);
}

#endif /* HAVE_D3D9 */
