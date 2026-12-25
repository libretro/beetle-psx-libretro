/* d3d11host: a headless libretro frontend with a D3D11 hardware context,
 * for running the core's D3D11 renderer (rhi/rhi_lib_d3d11.c) the way
 * tools/vkhost runs the Vulkan one. Windows; under wine it runs on DXVK
 * (tools/d3dhost/core.sh).
 *
 * It makes the device, offers the D3D11 hardware render interface, runs
 * content, and for each dumped frame copies the texture the core handed
 * over to frame_NNNN.raw (the exact bytes, top row first) and, for an
 * 8-bit format, frame_NNNN.ppm.
 *
 * Version 2 of the interface is offered when the core negotiates it
 * (two sync indices, the immediate context shared by lock_context /
 * unlock_context, the frame by set_texture); version 1 otherwise, or
 * with D3D11HOST_VERSION=1 (the frame is the view at pixel shader
 * register 0 when video_refresh is called).
 *
 * As a frontend that draws with the same context would, it clears the
 * context's state after every frame, and says so from the next
 * lock_context. It counts what a frontend relies on and a core can get
 * wrong: a frame without a texture; under version 2, a texture handed
 * over without the lock or without wait_sync_index before it,
 * wait_sync_index or video_refresh called with the lock held, a lock
 * still held when retro_run returns.
 *
 * Usage: d3d11host core.dll content frames outdir
 *   D3D12HOST_VARS: semicolon list of key=value core option overrides
 *   (the names d3d12host takes, so that one script runs both).
 *   D3D12HOST_DUMP_EVERY: dump every Nth frame (default: the last only).
 *   D3D12HOST_RAM_OUT: path:offset:length (hex) - after the last frame,
 *   write that window of system RAM to path (content can copy VRAM there
 *   through GP0), as tools/vkhost's VKHOST_RAM_OUT does.
 *   D3D12HOST_SYSTEM_DIR / D3D12HOST_SAVE_DIR.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <libretro.h>
#include <libretro_d3d11.h>

#include "host_ahead.h"
#include "host_play.h"

#define MAX_VARS 512
static char *var_keys[MAX_VARS], *var_vals[MAX_VARS];
static int n_vars;

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static struct retro_hw_render_callback hw_render;
static struct retro_hw_render_interface_d3d11 iface;
static unsigned host_version = 2, negotiated_version = 1;
static int context_live;
static unsigned av_max_width, av_max_height;
static char sysdir[512] = ".", savedir[512] = ".";

/* The frame in hand */
static ID3D11Texture2D *frame_texture;
static int frame_have_texture;
static unsigned frame_width, frame_height;
static int frame_new;
static unsigned sync_index;
static int waited_this_frame;
static int lock_depth, context_used;
static long n_frames, n_dupes, n_no_texture, n_no_wait, n_no_lock, n_lock_held, n_resets;

static void host_log(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   (void)level;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static const char *find_var(const char *key)
{
   int i;
   for (i = 0; i < n_vars; i++)
      if (!strcmp(var_keys[i], key))
         return var_vals[i];
   return NULL;
}

static void add_var(const char *key, const char *val)
{
   int i;
   for (i = 0; i < n_vars; i++)
      if (!strcmp(var_keys[i], key))
      {
         free(var_vals[i]);
         var_vals[i] = _strdup(val);
         return;
      }
   if (n_vars < MAX_VARS)
   {
      var_keys[n_vars] = _strdup(key);
      var_vals[n_vars] = _strdup(val);
      n_vars++;
   }
}

/* ---- the interface ---- */

static bool if_lock_context(void *handle)
{
   bool used = context_used != 0;
   (void)handle;
   lock_depth++;
   context_used = 0;
   return used;
}

static void if_unlock_context(void *handle)
{
   (void)handle;
   if (lock_depth > 0)
      lock_depth--;
   else
      n_no_lock++;
}

static void if_set_texture(void *handle, ID3D11Texture2D *texture)
{
   (void)handle;
   if (!lock_depth)
      n_no_lock++;
   if (texture && !waited_this_frame)
      n_no_wait++;
   frame_texture      = texture;
   frame_have_texture = texture != NULL;
}

static unsigned if_get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned if_get_sync_index_mask(void *handle) { (void)handle; return 3; }

/* The host reads a frame back before it runs the next, so it is never
 * still using a texture here; the call is only counted. */
static void if_wait_sync_index(void *handle)
{
   (void)handle;
   if (lock_depth)
      n_lock_held++;
   waited_this_frame = 1;
}

static void host_fill_interface(void)
{
   memset(&iface, 0, sizeof(iface));
   iface.interface_type    = RETRO_HW_RENDER_INTERFACE_D3D11;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D11_VERSION;
   iface.handle            = &iface;
   iface.device            = device;
   iface.context           = context;
   iface.featureLevel      = D3D_FEATURE_LEVEL_11_0;
   if (host_version >= 2 && negotiated_version >= 2)
   {
      iface.interface_version   = RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2;
      iface.lock_context        = if_lock_context;
      iface.unlock_context      = if_unlock_context;
      iface.set_texture         = if_set_texture;
      iface.get_sync_index      = if_get_sync_index;
      iface.get_sync_index_mask = if_get_sync_index_mask;
      iface.wait_sync_index     = if_wait_sync_index;
   }
}

static void host_reinit_context(void)
{
   hw_render.context_destroy();
   frame_have_texture = 0;
   frame_texture = NULL;
   hw_render.context_reset();
   n_resets++;
}

static bool RETRO_CALLCONV env_cb(unsigned cmd, void *data)
{
   if (host_ahead_env(cmd, data))
      return true;
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = host_log;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
         *(const char **)data = sysdir;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = savedir;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         /* (as RetroArch when its video driver may not be switched) */
         if (getenv("D3DHOST_NO_SWITCH"))
            return false;
         *(unsigned *)data = RETRO_HW_CONTEXT_D3D11;
         return true;
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
      {
         const struct retro_core_options_v2 *o2 =
            (cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL)
            ? ((const struct retro_core_options_v2_intl *)data)->us
            : (const struct retro_core_options_v2 *)data;
         const struct retro_core_option_v2_definition *d;
         if (!o2)
            return true;
         for (d = o2->definitions; d && d->key; d++)
            if (d->default_value && !find_var(d->key))
               add_var(d->key, d->default_value);
         return true;
      }
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
         *(unsigned *)data = 2;
         return true;
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
      {
         /* As RetroArch: a new maximum size reinitialises the video
          * driver, the core's context destroyed and reset. */
         struct retro_system_av_info *info = (struct retro_system_av_info *)data;
         bool reinit = info->geometry.max_width != av_max_width
               || info->geometry.max_height != av_max_height;
         av_max_width  = info->geometry.max_width;
         av_max_height = info->geometry.max_height;
         if (reinit && context_live && hw_render.context_destroy && hw_render.context_reset)
            host_reinit_context();
         return true;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = find_var(var->key);
         return var->value != NULL;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = false;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb = (struct retro_hw_render_callback *)data;
         if (cb->context_type != RETRO_HW_CONTEXT_D3D11)
            return false;
         hw_render = *cb;
         return true;
      }
      case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
      {
         const struct retro_hw_render_context_negotiation_interface_d3d11 *n =
            (const struct retro_hw_render_context_negotiation_interface_d3d11 *)data;
         if (!n || n->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11)
            return false;
         negotiated_version = n->max_render_interface_version;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!context_live)
            return false;
         host_fill_interface();
         *(const struct retro_hw_render_interface_d3d11 **)data = &iface;
         return true;
      default:
         return false;
   }
}

static void RETRO_CALLCONV video_cb(const void *data, unsigned width, unsigned height, size_t pitch)
{
   (void)pitch;
   n_frames++;
   if (lock_depth)
      n_lock_held++;
   if (!data)
   {
      n_dupes++;
      return;
   }
   if (iface.interface_version < RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2 &&
         data == RETRO_HW_FRAME_BUFFER_VALID)
   {
      /* Version 1: the frame is the view at pixel shader register 0. */
      ID3D11ShaderResourceView *srv = NULL;
      ID3D11Resource *res = NULL;
      ID3D11DeviceContext_PSGetShaderResources(context, 0, 1, &srv);
      frame_have_texture = 0;
      if (srv)
      {
         ID3D11ShaderResourceView_GetResource(srv, &res);
         ID3D11ShaderResourceView_Release(srv);
      }
      if (res)
      {
         frame_texture      = (ID3D11Texture2D *)res;
         frame_have_texture = 1;
         ID3D11Resource_Release(res);   /* (the core keeps it alive) */
      }
   }
   if (data != RETRO_HW_FRAME_BUFFER_VALID || !frame_have_texture)
   {
      n_no_texture++;
      return;
   }
   frame_width  = width;
   frame_height = height;
   frame_new    = 1;
}

static void RETRO_CALLCONV input_poll_cb(void) { }
static void RETRO_CALLCONV audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t RETRO_CALLCONV audio_batch_cb(const int16_t *d, size_t frames) { (void)d; return frames; }

static unsigned format_bytes(DXGI_FORMAT f)
{
   switch (f)
   {
      case DXGI_FORMAT_R8G8B8A8_UNORM:
      case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
      case DXGI_FORMAT_B8G8R8A8_UNORM:
      case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
      case DXGI_FORMAT_R10G10B10A2_UNORM:
         return 4;
      case DXGI_FORMAT_R16G16B16A16_FLOAT:
      case DXGI_FORMAT_R16G16B16A16_UNORM:
         return 8;
      default:
         return 0;
   }
}

/* The frame in hand, copied out through a staging texture. */
static int dump_frame(const char *outdir, long number)
{
   D3D11_TEXTURE2D_DESC desc;
   D3D11_MAPPED_SUBRESOURCE map;
   ID3D11Texture2D *staging = NULL;
   unsigned bpp, y;
   char path[700];
   FILE *f;

   ID3D11Texture2D_GetDesc(frame_texture, &desc);
   bpp = format_bytes(desc.Format);
   if (!bpp)
   {
      fprintf(stderr, "[d3d11host] frame format %d is not one the host reads\n", (int)desc.Format);
      return 0;
   }
   desc.MipLevels      = 1;
   desc.Usage          = D3D11_USAGE_STAGING;
   desc.BindFlags      = 0;
   desc.MiscFlags      = 0;
   desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   if (FAILED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging)))
      return 0;
   ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)staging, 0, 0, 0, 0,
         (ID3D11Resource *)frame_texture, 0, NULL);
   if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map)))
   {
      ID3D11Texture2D_Release(staging);
      return 0;
   }
   snprintf(path, sizeof(path), "%s/frame_%04ld.raw", outdir, number);
   f = fopen(path, "wb");
   if (f)
   {
      for (y = 0; y < desc.Height; y++)
         fwrite((const uint8_t *)map.pData + (size_t)y * map.RowPitch, 1, (size_t)desc.Width * bpp, f);
      fclose(f);
   }
   if (bpp == 4 && desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM)
   {
      int bgr = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
      snprintf(path, sizeof(path), "%s/frame_%04ld.ppm", outdir, number);
      f = fopen(path, "wb");
      if (f)
      {
         unsigned x;
         fprintf(f, "P6\n%u %u\n255\n", (unsigned)desc.Width, (unsigned)desc.Height);
         for (y = 0; y < desc.Height; y++)
         {
            const uint8_t *row = (const uint8_t *)map.pData + (size_t)y * map.RowPitch;
            for (x = 0; x < desc.Width; x++)
            {
               uint8_t px[3];
               px[0] = row[x * 4 + (bgr ? 2 : 0)];
               px[1] = row[x * 4 + 1];
               px[2] = row[x * 4 + (bgr ? 0 : 2)];
               fwrite(px, 1, 3, f);
            }
         }
         fclose(f);
      }
   }
   fprintf(stderr, "[d3d11host] frame %ld: %ux%u texture, format %d, shown %ux%u\n", number,
         (unsigned)desc.Width, (unsigned)desc.Height, (int)desc.Format, frame_width, frame_height);
   ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
   ID3D11Texture2D_Release(staging);
   return 1;
}

/* The next frame: the other sync index, and nothing handed over yet. */
static void host_frame_begin(void)
{
   sync_index       ^= 1;
   waited_this_frame = 0;
   frame_new         = 0;
}

int main(int argc, char **argv)
{
   HMODULE core;
   D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0, got;
   struct retro_game_info info;
   struct retro_system_av_info av;
   const char *outdir;
   long frames, i, dump_every = 0, dumped = 0, n_left_locked = 0;
   const char *e;
   int failed_ram = 0;

   if (argc < 5)
   {
      fprintf(stderr, "usage: %s core.dll content frames outdir\n", argv[0]);
      return 2;
   }
   frames = atol(argv[3]);
   outdir = argv[4];
   if ((e = getenv("D3D12HOST_DUMP_EVERY")))
      dump_every = atol(e);
   if ((e = getenv("D3D12HOST_SYSTEM_DIR")))
      snprintf(sysdir, sizeof(sysdir), "%s", e);
   if ((e = getenv("D3D12HOST_SAVE_DIR")))
      snprintf(savedir, sizeof(savedir), "%s", e);
   if ((e = getenv("D3D11HOST_VERSION")))
      host_version = (unsigned)atoi(e);
   CreateDirectoryA(outdir, NULL);

   add_var("beetle_psx_hw_renderer", "hardware_d3d11");
   add_var("beetle_psx_hw_internal_resolution", "1x(native)");
   if ((e = getenv("D3D12HOST_VARS")))
   {
      char *dup = _strdup(e), *tok = strtok(dup, ";");
      while (tok)
      {
         char *eq = strchr(tok, '=');
         if (eq)
         {
            *eq = 0;
            add_var(tok, eq + 1);
         }
         tok = strtok(NULL, ";");
      }
   }

   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &want, 1,
               D3D11_SDK_VERSION, &device, &got, &context)))
   {
      fprintf(stderr, "[d3d11host] no D3D11 device\n");
      return 2;
   }

   core = LoadLibraryA(argv[1]);
   if (!core)
   {
      fprintf(stderr, "[d3d11host] could not load %s (%lu)\n", argv[1], GetLastError());
      return 2;
   }
#define SYM(ret, name, args) ret (RETRO_CALLCONV *name) args = \
      (ret (RETRO_CALLCONV *) args)(void *)GetProcAddress(core, #name)
   {
      SYM(void, retro_set_environment, (retro_environment_t));
      SYM(void, retro_init, (void));
      SYM(void, retro_set_video_refresh, (retro_video_refresh_t));
      SYM(void, retro_set_input_poll, (retro_input_poll_t));
      SYM(void, retro_set_input_state, (retro_input_state_t));
      SYM(void, retro_set_audio_sample, (retro_audio_sample_t));
      SYM(void, retro_set_audio_sample_batch, (retro_audio_sample_batch_t));
      SYM(bool, retro_load_game, (const struct retro_game_info *));
      SYM(void, retro_get_system_av_info, (struct retro_system_av_info *));
      SYM(void, retro_run, (void));
      SYM(void, retro_unload_game, (void));
      SYM(void *, retro_get_memory_data, (unsigned));
      SYM(size_t, retro_get_memory_size, (unsigned));
      SYM(void, retro_deinit, (void));

      long ahead = getenv("D3DHOST_RUNAHEAD") ? atol(getenv("D3DHOST_RUNAHEAD")) : 0;

      retro_set_environment(env_cb);
      retro_init();
      retro_set_video_refresh(video_cb);
      retro_set_input_poll(input_poll_cb);
      retro_set_input_state(host_play_input);
      retro_set_audio_sample(audio_cb);
      retro_set_audio_sample_batch(audio_batch_cb);

      memset(&info, 0, sizeof(info));
      info.path = argv[2];
      if (!retro_load_game(&info))
      {
         fprintf(stderr, "[d3d11host] retro_load_game failed\n");
         return 3;
      }
      if (hw_render.context_type != RETRO_HW_CONTEXT_D3D11)
      {
         fprintf(stderr, "[d3d11host] the core did not ask for a D3D11 context\n");
         return 3;
      }
      retro_get_system_av_info(&av);
      av_max_width  = av.geometry.max_width;
      av_max_height = av.geometry.max_height;
      context_live  = 1;
      hw_render.context_reset();

      if (!host_play_state(core))
      {
         fprintf(stderr, "[d3d11host] the savestate was not loaded\n");
         return 3;
      }
      for (i = 0; i < frames; i++)
      {
         host_play_frame = i;
         if (i && (e = getenv("D3DHOST_RESET_AT")) && atol(e) == i + 1)
            host_reinit_context();
         if (i < ahead)
            host_ahead_frame(core, host_frame_begin);
         else
         {
            host_frame_begin();
            retro_run();
         }
         if (lock_depth)
         {
            n_left_locked++;
            lock_depth = 0;
         }
         if (frame_new && ((dump_every && !((i + 1) % dump_every)) || i + 1 == frames))
            dumped += dump_frame(outdir, i + 1);
         /* The context was the frontend's for a while. */
         ID3D11DeviceContext_ClearState(context);
         context_used = 1;
      }

      host_ahead_drop();
      hw_render.context_destroy();
      context_live = 0;
      if ((e = getenv("D3D12HOST_RAM_OUT")))
      {
         char ram_path[1024];
         unsigned long ram_off = 0, ram_len = 0;
         const char *colon = strchr(e, ':');
         const unsigned char *ram = (const unsigned char *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         size_t ram_size = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
         FILE *ram_file = NULL;
         if (colon && (size_t)(colon - e) < sizeof(ram_path) &&
               sscanf(colon + 1, "%lx:%lx", &ram_off, &ram_len) == 2 && ram &&
               ram_off + ram_len <= ram_size)
         {
            memcpy(ram_path, e, (size_t)(colon - e));
            ram_path[colon - e] = 0;
            ram_file = fopen(ram_path, "wb");
         }
         if (!ram_file || fwrite(ram + ram_off, 1, ram_len, ram_file) != ram_len)
         {
            fprintf(stderr, "[d3dhost] D3D12HOST_RAM_OUT invalid or not written\n");
            failed_ram = 1;
         }
         if (ram_file)
            fclose(ram_file);
      }
      retro_unload_game();
      retro_deinit();
   }

   fprintf(stderr, "[d3d11host] interface version %u; frames %ld, dupes %ld, dumped %ld, context resets %ld\n",
         (unsigned)iface.interface_version, n_frames, n_dupes, dumped, n_resets);
   fprintf(stderr, "[d3d11host] contract: no texture %ld, no wait before hand-over %ld, context used without the lock %ld, lock held where it must not be %ld\n",
         n_no_texture, n_no_wait, n_no_lock, n_lock_held + n_left_locked);
   return (n_no_texture || n_no_wait || n_no_lock || n_lock_held || n_left_locked || !dumped || host_ahead_failed || failed_ram) ? 1 : 0;
}
