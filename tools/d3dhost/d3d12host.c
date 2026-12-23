/* d3d12host: a headless libretro frontend with a D3D12 hardware context,
 * for running the core's D3D12 renderer (rhi/rhi_lib_d3d12.c) the way
 * tools/vkhost runs the Vulkan one. Windows; under wine it runs on
 * vkd3d-proton (tools/d3dhost/core.sh).
 *
 * It makes the device and queue, offers version 2 of the D3D12 hardware
 * render interface (two sync indices, as a two-buffer swapchain), runs
 * content, and for each dumped frame copies the texture the core handed
 * over - after the core's fence has reached its value, as the interface
 * says - to frame_NNNN.raw (the exact bytes, top row first) and, for an
 * 8-bit format, frame_NNNN.ppm.
 *
 * It also counts what a frontend relies on and a core can get wrong:
 * a frame without a texture, a texture handed over without
 * wait_sync_index before it, a fence that never reaches its value.
 *
 * Usage: d3d12host core.dll content frames outdir
 *   D3D12HOST_VARS: semicolon list of key=value core option overrides.
 *   D3D12HOST_DUMP_EVERY: dump every Nth frame (default: the last only).
 *   D3D12HOST_RAM_OUT: path:offset:length (hex) - after the last frame,
 *   write that window of system RAM to path (content can copy VRAM there
 *   through GP0), as tools/vkhost's VKHOST_RAM_OUT does.
 *   D3D12HOST_SYSTEM_DIR / D3D12HOST_SAVE_DIR.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <libretro.h>
#include <libretro_d3d12.h>

#include "host_ahead.h"

#define MAX_VARS 512
static char *var_keys[MAX_VARS], *var_vals[MAX_VARS];
static int vars_updated;
static int n_vars;

static ID3D12Device *device;
static ID3D12CommandQueue *queue;
static ID3D12CommandAllocator *allocator;
static ID3D12GraphicsCommandList *list;
static ID3D12Fence *host_fence;
static UINT64 host_fence_value;
static HANDLE host_event;

static struct retro_hw_render_callback hw_render;
static struct retro_hw_render_interface_d3d12 iface;
/* D3D12HOST_VERSION: 2, or 1 for a frontend from before the negotiation */
static int host_version = 2;
static int context_live;
static unsigned av_max_width, av_max_height;
static char sysdir[512] = ".", savedir[512] = ".";

/* The frame in hand */
static ID3D12Resource *frame_texture;
static DXGI_FORMAT frame_format;
static ID3D12Fence *frame_fence;
static UINT64 frame_fence_value;
static int frame_have_texture;
static unsigned frame_width, frame_height;
static int frame_new;

static unsigned sync_index;
static int waited_this_frame;
static long n_frames, n_dupes, n_no_texture, n_no_wait, n_fence_timeout, n_resets;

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

static unsigned if_get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned if_get_sync_index_mask(void *handle) { (void)handle; return 3; }

/* The host reads a frame back before it runs the next, so it is never
 * still using a texture here; the call is only counted. */
static void if_wait_sync_index(void *handle) { (void)handle; waited_this_frame = 1; }

static void if_set_texture(void *handle, ID3D12Resource *texture, DXGI_FORMAT format)
{
   (void)handle; (void)texture; (void)format;
   fprintf(stderr, "[d3d12host] the core used the version 1 hand-over\n");
   n_no_texture++;
}

static void if_set_texture_fenced(void *handle, ID3D12Resource *texture,
      DXGI_FORMAT format, ID3D12Fence *fence, UINT64 value)
{
   (void)handle;
   if (!waited_this_frame)
      n_no_wait++;
   frame_texture      = texture;
   frame_format       = format;
   frame_fence        = fence;
   frame_fence_value  = value;
   frame_have_texture = 1;
}

static void host_wait_queue(void)
{
   host_fence_value++;
   ID3D12CommandQueue_Signal(queue, host_fence, host_fence_value);
   if (ID3D12Fence_GetCompletedValue(host_fence) < host_fence_value)
   {
      ID3D12Fence_SetEventOnCompletion(host_fence, host_fence_value, host_event);
      WaitForSingleObject(host_event, INFINITE);
   }
}

static void host_reinit_context(void)
{
   host_wait_queue();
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
         *(unsigned *)data = RETRO_HW_CONTEXT_D3D12;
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
         *(bool *)data = vars_updated != 0;
         vars_updated  = 0;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb = (struct retro_hw_render_callback *)data;
         if (cb->context_type != RETRO_HW_CONTEXT_D3D12)
            return false;
         hw_render = *cb;
         return true;
      }
      /* As RetroArch: version 2 of the interface only for a core that
       * asked for it. */
      case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT:
      {
         struct retro_hw_render_context_negotiation_interface *n =
            (struct retro_hw_render_context_negotiation_interface *)data;
         n->interface_version = (host_version >= 2 &&
               n->interface_type == RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12) ? 1 : 0;
         return true;
      }
      case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
      {
         const struct retro_hw_render_context_negotiation_interface_d3d12 *n =
            (const struct retro_hw_render_context_negotiation_interface_d3d12 *)data;
         if (n && host_version >= 2 &&
               n->interface_type == RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12 &&
               n->max_render_interface_version >= RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2)
         {
            iface.interface_version   = RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2;
            iface.get_sync_index      = if_get_sync_index;
            iface.get_sync_index_mask = if_get_sync_index_mask;
            iface.wait_sync_index     = if_wait_sync_index;
            iface.set_texture_fenced  = if_set_texture_fenced;
         }
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!context_live)
            return false;
         *(const struct retro_hw_render_interface_d3d12 **)data = &iface;
         return true;
      default:
         return false;
   }
}

static void RETRO_CALLCONV video_cb(const void *data, unsigned width, unsigned height, size_t pitch)
{
   (void)pitch;
   n_frames++;
   if (!data)
   {
      n_dupes++;
      return;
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
static int16_t RETRO_CALLCONV input_state_cb(unsigned port, unsigned dev, unsigned index, unsigned id)
{
   (void)port; (void)dev; (void)index; (void)id;
   return 0;
}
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

/* The frame in hand, copied out once the core's fence says it is whole.
 * The texture is in the interface's required_state and is put back. */
static int dump_frame(const char *outdir, long number)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC bd;
   D3D12_RESOURCE_BARRIER b;
   D3D12_TEXTURE_COPY_LOCATION src, dst;
   D3D12_RANGE range;
   ID3D12Resource *buf = NULL;
   ID3D12CommandList *lists[1];
   UINT64 total = 0;
   UINT rows = 0;
   UINT64 row_size = 0;
   unsigned bpp, y;
   uint8_t *map = NULL;
   char path[700];
   FILE *f;
   typedef void (STDMETHODCALLTYPE *get_desc_t)(ID3D12Resource *, D3D12_RESOURCE_DESC *);

   if (frame_fence && ID3D12Fence_GetCompletedValue(frame_fence) < frame_fence_value)
   {
      ID3D12Fence_SetEventOnCompletion(frame_fence, frame_fence_value, host_event);
      if (WaitForSingleObject(host_event, 20000) != WAIT_OBJECT_0)
      {
         n_fence_timeout++;
         return 0;
      }
   }
   ((get_desc_t)frame_texture->lpVtbl->GetDesc)(frame_texture, &desc);
   bpp = format_bytes(desc.Format);
   if (!bpp)
   {
      fprintf(stderr, "[d3d12host] frame format %d is not one the host reads\n", (int)desc.Format);
      return 0;
   }
   ID3D12Device_GetCopyableFootprints(device, &desc, 0, 1, 0, &fp, &rows, &row_size, &total);

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_READBACK;
   memset(&bd, 0, sizeof(bd));
   bd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
   bd.Width            = total;
   bd.Height           = 1;
   bd.DepthOrArraySize = 1;
   bd.MipLevels        = 1;
   bd.SampleDesc.Count = 1;
   bd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(device, &hp, D3D12_HEAP_FLAG_NONE, &bd,
               D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&buf)))
      return 0;

   ID3D12CommandAllocator_Reset(allocator);
   ID3D12GraphicsCommandList_Reset(list, allocator, NULL);
   memset(&b, 0, sizeof(b));
   b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource   = frame_texture;
   b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b.Transition.StateBefore = iface.required_state;
   b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
   ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
   memset(&src, 0, sizeof(src));
   memset(&dst, 0, sizeof(dst));
   src.pResource        = frame_texture;
   src.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   dst.pResource        = buf;
   dst.Type             = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint  = fp;
   ID3D12GraphicsCommandList_CopyTextureRegion(list, &dst, 0, 0, 0, &src, NULL);
   b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
   b.Transition.StateAfter  = iface.required_state;
   ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
   ID3D12GraphicsCommandList_Close(list);
   lists[0] = (ID3D12CommandList *)list;
   ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
   host_wait_queue();

   range.Begin = 0;
   range.End   = (SIZE_T)total;
   if (FAILED(ID3D12Resource_Map(buf, 0, &range, (void **)&map)) || !map)
   {
      ID3D12Resource_Release(buf);
      return 0;
   }
   snprintf(path, sizeof(path), "%s/frame_%04ld.raw", outdir, number);
   f = fopen(path, "wb");
   if (f)
   {
      for (y = 0; y < desc.Height; y++)
         fwrite(map + fp.Offset + (size_t)y * fp.Footprint.RowPitch, 1, (size_t)desc.Width * bpp, f);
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
            const uint8_t *row = map + fp.Offset + (size_t)y * fp.Footprint.RowPitch;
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
   fprintf(stderr, "[d3d12host] frame %ld: %ux%u texture, format %d, shown %ux%u\n", number,
         (unsigned)desc.Width, (unsigned)desc.Height, (int)desc.Format, frame_width, frame_height);
   range.End = 0;
   ID3D12Resource_Unmap(buf, 0, &range);
   ID3D12Resource_Release(buf);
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
   D3D12_COMMAND_QUEUE_DESC qd;
   struct retro_game_info info;
   struct retro_system_av_info av;
   const char *outdir;
   long frames, i, dump_every = 0, dumped = 0;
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
   CreateDirectoryA(outdir, NULL);

   add_var("beetle_psx_hw_renderer", "hardware_d3d12");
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

   if (FAILED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device)))
   {
      fprintf(stderr, "[d3d12host] no D3D12 device\n");
      return 2;
   }
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
   if (FAILED(ID3D12Device_CreateCommandQueue(device, &qd, &IID_ID3D12CommandQueue, (void **)&queue)) ||
         FAILED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
               &IID_ID3D12CommandAllocator, (void **)&allocator)) ||
         FAILED(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator,
               NULL, &IID_ID3D12GraphicsCommandList, (void **)&list)) ||
         FAILED(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
               (void **)&host_fence)))
   {
      fprintf(stderr, "[d3d12host] could not set the device up\n");
      return 2;
   }
   ID3D12GraphicsCommandList_Close(list);
   host_event = CreateEventA(NULL, FALSE, FALSE, NULL);

   memset(&iface, 0, sizeof(iface));
   iface.interface_type      = RETRO_HW_RENDER_INTERFACE_D3D12;
   iface.interface_version   = RETRO_HW_RENDER_INTERFACE_D3D12_VERSION;
   iface.handle              = &iface;
   iface.device              = device;
   iface.queue               = queue;
   iface.required_state      = D3D12_RESOURCE_STATE_COPY_SOURCE;
   iface.set_texture         = if_set_texture;
   if ((e = getenv("D3D12HOST_VERSION")))
      host_version = atoi(e);

   core = LoadLibraryA(argv[1]);
   if (!core)
   {
      fprintf(stderr, "[d3d12host] could not load %s (%lu)\n", argv[1], GetLastError());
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

      long var_at = 0;
      char var_key[128] = "", var_value[128] = "";
      long ahead = getenv("D3DHOST_RUNAHEAD") ? atol(getenv("D3DHOST_RUNAHEAD")) : 0;

      retro_set_environment(env_cb);
      retro_init();
      retro_set_video_refresh(video_cb);
      retro_set_input_poll(input_poll_cb);
      retro_set_input_state(input_state_cb);
      retro_set_audio_sample(audio_cb);
      retro_set_audio_sample_batch(audio_batch_cb);

      memset(&info, 0, sizeof(info));
      info.path = argv[2];
      if (!retro_load_game(&info))
      {
         fprintf(stderr, "[d3d12host] retro_load_game failed\n");
         return 3;
      }
      if (hw_render.context_type != RETRO_HW_CONTEXT_D3D12)
      {
         fprintf(stderr, "[d3d12host] the core did not ask for a D3D12 context\n");
         return 3;
      }
      retro_get_system_av_info(&av);
      av_max_width  = av.geometry.max_width;
      av_max_height = av.geometry.max_height;
      context_live  = 1;
      hw_render.context_reset();

      /* D3D12HOST_VAR_AT=frame:key=value: that option changes before that
       * frame (from 1), and two frames on the host pauses for
       * D3D12HOST_VAR_PAUSE ms, in which the core's threads make what the
       * change needs */
      if ((e = getenv("D3D12HOST_VAR_AT")) && sscanf(e, "%ld:%127[^=]=%127s", &var_at, var_key, var_value) != 3)
         var_at = 0;

      for (i = 0; i < frames; i++)
      {
         if (var_at && i + 1 == var_at)
         {
            add_var(var_key, var_value);
            vars_updated = 1;
         }
         if (var_at && i + 1 == var_at + 2 && (e = getenv("D3D12HOST_VAR_PAUSE")))
            Sleep((DWORD)atol(e));
         if (i < ahead)
            host_ahead_frame(core, host_frame_begin);
         else
         {
            host_frame_begin();
            retro_run();
         }
         if (frame_new && ((dump_every && !((i + 1) % dump_every)) || i + 1 == frames))
            dumped += dump_frame(outdir, i + 1);
      }

      host_wait_queue();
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
   fprintf(stderr, "[d3d12host] frames %ld, dupes %ld, dumped %ld, context resets %ld\n",
         n_frames, n_dupes, dumped, n_resets);
   fprintf(stderr, "[d3d12host] contract: no texture %ld, no wait before hand-over %ld, fence timeouts %ld\n",
         n_no_texture, n_no_wait, n_fence_timeout);
   return (n_no_texture || n_no_wait || n_fence_timeout || !dumped || host_ahead_failed || failed_ram) ? 1 : 0;
}
