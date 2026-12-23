/* d3d9host: a headless libretro frontend with a Direct3D 9 hardware
 * context, for running the core on a Direct3D 9 device (rhi/rhi_lib_d3d9.c)
 * the way d3d11host runs the D3D11 renderer. Windows; under wine it runs
 * on DXVK (tools/d3dhost/core.sh).
 *
 * It makes the device on a hidden window, offers the D3D9 hardware render
 * interface (libretro_d3d9.h), runs content, and for each dumped frame
 * copies the texture the core handed over to frame_NNNN.ppm. A core that
 * asks for no hardware context is run as well, and its frames are the
 * pixels it hands to video_refresh: the software renderer's picture, to
 * compare with.
 *
 * As a frontend that draws with the same device would, it changes the
 * device's state after every frame and says so from the next
 * lock_context. It counts what a frontend relies on and a core can get
 * wrong: a frame without a texture, a texture handed over without the
 * device held or without wait_sync_index before it, wait_sync_index or
 * video_refresh called with the device held, the device still held when
 * retro_run returns, and a device that cannot be reset after
 * context_destroy because something of the core's is still on it.
 *
 * Usage: d3d9host core.dll content frames outdir
 *   D3D12HOST_VARS: semicolon list of key=value core option overrides
 *   (the names the other hosts take, so that one script runs them all).
 *   D3D12HOST_DUMP_EVERY: dump every Nth frame (default: the last only).
 *   D3D12HOST_SYSTEM_DIR / D3D12HOST_SAVE_DIR.
 *   D3D9HOST_RESET_AT: before that frame the device is reset, as when it
 *   is lost: context_destroy, IDirect3DDevice9::Reset, context_reset.
 *   D3D9HOST_SYNC_MASK: the sync index mask (default 3: two indices).
 *   D3D9HOST_STATE: a savestate loaded before the first frame.
 *   D3D9HOST_RUNAHEAD: one frame of run-ahead: each frame is run and
 *   saved, the one after it is run and shown, and the save is loaded; up
 *   to the frame given.
 *   D3D9HOST_PLAIN_STATES: that frontend knows of no managed states
 *     (RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME), as older ones.
 *   D3D9HOST_VAR_AT: frame:key=value - before that frame the option
 *   changes, as when the user edits it, and the core is told options
 *   have changed.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <libretro.h>
#include <libretro_d3d9.h>

#define MAX_VARS 512
static char *var_keys[MAX_VARS], *var_vals[MAX_VARS];
static int n_vars;

static IDirect3D9 *d3d;
static IDirect3DDevice9 *device;
static D3DPRESENT_PARAMETERS present;
static struct retro_hw_render_callback hw_render;
static struct retro_hw_render_interface_d3d9 iface;
static int have_hw, context_live;
static unsigned av_max_width, av_max_height;
static char sysdir[512] = ".", savedir[512] = ".";

/* The frame in hand */
static IDirect3DTexture9 *frame_texture;   /* a reference of the host's */
static const void *frame_pixels;           /* a core without a context */
static size_t frame_pitch;
static unsigned frame_width, frame_height;
static int frame_new;
static unsigned sync_index, sync_mask = 3;
static int waited_this_frame;
static int lock_depth, device_used = 1;
static int vars_updated;
static long n_frames, n_dupes, n_no_texture, n_no_wait, n_no_lock, n_lock_held, n_resets, n_reset_failed;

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

/* Whether each option is in the menu, as the core last said (all are
 * until it does) */
static char *display_keys[MAX_VARS];
static int   display_hidden[MAX_VARS], n_displays;

static void set_display(const struct retro_core_option_display *display)
{
   int i;
   if (!display || !display->key)
      return;
   for (i = 0; i < n_displays; i++)
      if (!strcmp(display_keys[i], display->key))
         break;
   if (i == n_displays)
   {
      if (n_displays == MAX_VARS)
         return;
      display_keys[n_displays++] = _strdup(display->key);
   }
   display_hidden[i] = !display->visible;
}

/* States the core is told of the release of, and frames not shown, as
 * RetroArch's Run-Ahead has them */
static retro_savestate_release_t state_release_cb;
static int states_plain, state_context, video_hidden;
static void  *held_state;                  /* saved and not yet released */
static size_t held_size;

static void host_release_state(void)
{
   if (held_state && state_release_cb)
      state_release_cb(held_state, held_size);
   held_state = NULL;
}

/* ---- the interface ---- */

static bool if_lock_context(void *handle)
{
   bool used = device_used != 0;
   (void)handle;
   lock_depth++;
   device_used = 0;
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

static void if_set_texture(void *handle, LPDIRECT3DTEXTURE9 texture)
{
   (void)handle;
   if (!lock_depth)
      n_no_lock++;
   if (texture && !waited_this_frame)
      n_no_wait++;
   /* (the frontend keeps a reference to the last one it was given) */
   if (texture)
      IDirect3DTexture9_AddRef(texture);
   if (frame_texture)
      IDirect3DTexture9_Release(frame_texture);
   frame_texture = texture;
}

static unsigned if_get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned if_get_sync_index_mask(void *handle) { (void)handle; return sync_mask; }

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
   iface.interface_type      = RETRO_HW_RENDER_INTERFACE_D3D9;
   iface.interface_version   = RETRO_HW_RENDER_INTERFACE_D3D9_VERSION;
   iface.handle              = &iface;
   iface.device              = device;
   iface.D3DCompile          = NULL;
   iface.lock_context        = if_lock_context;
   iface.unlock_context      = if_unlock_context;
   iface.set_texture         = if_set_texture;
   iface.get_sync_index      = if_get_sync_index;
   iface.get_sync_index_mask = if_get_sync_index_mask;
   iface.wait_sync_index     = if_wait_sync_index;
}

/* What a frontend's own drawing leaves behind: none of it is what a core
 * set. */
static void host_use_device(void)
{
   IDirect3DSurface9 *back = NULL;
   if (SUCCEEDED(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back)
   {
      IDirect3DDevice9_SetRenderTarget(device, 0, back);
      IDirect3DSurface9_Release(back);
   }
   IDirect3DDevice9_SetTexture(device, 0, NULL);
   IDirect3DDevice9_SetVertexShader(device, NULL);
   IDirect3DDevice9_SetPixelShader(device, NULL);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, TRUE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, TRUE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_CW);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, D3DZB_TRUE);
   device_used = 1;
}

/* The device lost and back: everything of the core's has to be off it
 * for the reset to go through. */
static void host_reset_device(void)
{
   host_release_state();
   hw_render.context_destroy();
   context_live = 0;
   if (frame_texture)
   {
      /* (a frontend's own reference: it lets go of it as well) */
      IDirect3DTexture9_Release(frame_texture);
      frame_texture = NULL;
   }
   if (FAILED(IDirect3DDevice9_Reset(device, &present)))
      n_reset_failed++;
   device_used  = 1;
   context_live = 1;
   hw_render.context_reset();
   n_resets++;
}

static bool RETRO_CALLCONV env_cb(unsigned cmd, void *data)
{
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
         return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888;
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         /* (as RetroArch when its video driver may not be switched) */
         if (getenv("D3DHOST_NO_SWITCH"))
            return false;
         *(unsigned *)data = RETRO_HW_CONTEXT_D3D9;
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
      case RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME:
         if (states_plain)
            return false;
         state_release_cb = ((const struct retro_savestate_lifetime *)data)->release;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         *(int *)data = state_context;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         *(int *)data = (video_hidden ? 0 : RETRO_AV_ENABLE_VIDEO) | RETRO_AV_ENABLE_AUDIO;
         return true;
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
         set_display((const struct retro_core_option_display *)data);
         return true;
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
         if (reinit && have_hw && context_live && hw_render.context_destroy && hw_render.context_reset)
            host_reset_device();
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
         if (cb->context_type != RETRO_HW_CONTEXT_D3D9)
            return false;
         hw_render = *cb;
         have_hw   = 1;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!context_live)
            return false;
         host_fill_interface();
         *(const struct retro_hw_render_interface_d3d9 **)data = &iface;
         return true;
      default:
         return false;
   }
}

static void RETRO_CALLCONV video_cb(const void *data, unsigned width, unsigned height, size_t pitch)
{
   n_frames++;
   if (lock_depth)
      n_lock_held++;
   if (!data)
   {
      n_dupes++;
      return;
   }
   if (!have_hw)
   {
      frame_pixels = data;
      frame_pitch  = pitch;
   }
   else if (data != RETRO_HW_FRAME_BUFFER_VALID || !frame_texture)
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

/* width x height pixels of B G R X bytes, as a PPM */
static int write_ppm(const char *outdir, long number, const uint8_t *pixels, size_t pitch,
      unsigned width, unsigned height)
{
   char path[700];
   unsigned x, y;
   FILE *f;
   snprintf(path, sizeof(path), "%s/frame_%04ld.ppm", outdir, number);
   f = fopen(path, "wb");
   if (!f)
      return 0;
   fprintf(f, "P6\n%u %u\n255\n", width, height);
   for (y = 0; y < height; y++)
   {
      const uint8_t *row = pixels + (size_t)y * pitch;
      for (x = 0; x < width; x++)
      {
         uint8_t px[3];
         px[0] = row[x * 4 + 2];
         px[1] = row[x * 4 + 1];
         px[2] = row[x * 4 + 0];
         fwrite(px, 1, 3, f);
      }
   }
   fclose(f);
   return 1;
}

/* The frame in hand: the part of the texture that is shown. A render
 * target is copied to system memory first; any other texture is read
 * where it is. */
static int dump_frame(const char *outdir, long number)
{
   D3DSURFACE_DESC desc;
   D3DLOCKED_RECT lock;
   IDirect3DSurface9 *level = NULL, *copy = NULL, *read;
   int ok = 0;

   if (!have_hw)
      return write_ppm(outdir, number, (const uint8_t *)frame_pixels, frame_pitch, frame_width, frame_height);

   if (FAILED(IDirect3DTexture9_GetLevelDesc(frame_texture, 0, &desc))
         || FAILED(IDirect3DTexture9_GetSurfaceLevel(frame_texture, 0, &level)))
      return 0;
   if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8)
   {
      fprintf(stderr, "[d3d9host] frame format %d is not one the host reads\n", (int)desc.Format);
      IDirect3DSurface9_Release(level);
      return 0;
   }
   read = level;
   if (desc.Usage & D3DUSAGE_RENDERTARGET)
   {
      if (FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, desc.Width, desc.Height,
                  desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL))
            || FAILED(IDirect3DDevice9_GetRenderTargetData(device, level, copy)))
      {
         if (copy)
            IDirect3DSurface9_Release(copy);
         IDirect3DSurface9_Release(level);
         return 0;
      }
      read = copy;
   }
   if (SUCCEEDED(IDirect3DSurface9_LockRect(read, &lock, NULL, D3DLOCK_READONLY)))
   {
      unsigned w = frame_width < desc.Width ? frame_width : desc.Width;
      unsigned h = frame_height < desc.Height ? frame_height : desc.Height;
      ok = write_ppm(outdir, number, (const uint8_t *)lock.pBits, (size_t)lock.Pitch, w, h);
      IDirect3DSurface9_UnlockRect(read);
   }
   fprintf(stderr, "[d3d9host] frame %ld: %ux%u texture, format %d, usage %lx, shown %ux%u\n", number,
         (unsigned)desc.Width, (unsigned)desc.Height, (int)desc.Format, (unsigned long)desc.Usage,
         frame_width, frame_height);
   if (copy)
      IDirect3DSurface9_Release(copy);
   IDirect3DSurface9_Release(level);
   return ok;
}

static int make_device(void)
{
   WNDCLASSA wc;
   HWND window;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc   = DefWindowProcA;
   wc.hInstance     = GetModuleHandleA(NULL);
   wc.lpszClassName = "d3d9host";
   RegisterClassA(&wc);
   window = CreateWindowA("d3d9host", "d3d9host", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480,
         NULL, NULL, wc.hInstance, NULL);
   d3d = Direct3DCreate9(D3D_SDK_VERSION);
   if (!window || !d3d)
      return 0;
   memset(&present, 0, sizeof(present));
   present.Windowed         = TRUE;
   present.SwapEffect       = D3DSWAPEFFECT_DISCARD;
   present.BackBufferFormat = D3DFMT_X8R8G8B8;
   present.BackBufferWidth  = 640;
   present.BackBufferHeight = 480;
   present.hDeviceWindow    = window;
   /* (as RetroArch makes it; the floating point state is the core's) */
   return SUCCEEDED(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
            D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &present, &device));
}

int main(int argc, char **argv)
{
   HMODULE core;
   struct retro_game_info info;
   struct retro_system_av_info av;
   const char *outdir;
   long n_state_failed = 0;
   long frames, i, dump_every = 0, dumped = 0, n_left_locked = 0, reset_at = 0, var_at = 0;
   char var_key[128] = "", var_value[128] = "";
   const char *e;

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
   states_plain = getenv("D3D9HOST_PLAIN_STATES") != NULL;
   if ((e = getenv("D3D9HOST_RESET_AT")))
      reset_at = atol(e);
   if ((e = getenv("D3D9HOST_VAR_AT")) && sscanf(e, "%ld:%127[^=]=%127s", &var_at, var_key, var_value) != 3)
      var_at = 0;
   if ((e = getenv("D3D9HOST_SYNC_MASK")))
      sync_mask = (unsigned)strtoul(e, NULL, 0);
   if (!sync_mask)
      sync_mask = 1;
   CreateDirectoryA(outdir, NULL);

   add_var("beetle_psx_hw_renderer", "hardware_d3d9");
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

   if (!make_device())
   {
      fprintf(stderr, "[d3d9host] no Direct3D 9 device\n");
      return 2;
   }

   core = LoadLibraryA(argv[1]);
   if (!core)
   {
      fprintf(stderr, "[d3d9host] could not load %s (%lu)\n", argv[1], GetLastError());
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
      SYM(size_t, retro_serialize_size, (void));
      SYM(bool, retro_serialize, (void *, size_t));
      SYM(bool, retro_unserialize, (const void *, size_t));
      void  *state      = NULL;
      size_t state_size = 0;
      long   runahead   = getenv("D3D9HOST_RUNAHEAD") ? atol(getenv("D3D9HOST_RUNAHEAD")) : 0;
      SYM(void, retro_deinit, (void));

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
         fprintf(stderr, "[d3d9host] retro_load_game failed\n");
         return 3;
      }
      retro_get_system_av_info(&av);
      av_max_width  = av.geometry.max_width;
      av_max_height = av.geometry.max_height;
      if (have_hw)
      {
         context_live = 1;
         hw_render.context_reset();
      }

      if ((e = getenv("D3D9HOST_STATE")))
      {
         FILE *f = fopen(e, "rb");
         size_t got = 0;
         state_size = retro_serialize_size();
         state      = calloc(1, state_size);
         if (f && state)
            got = fread(state, 1, state_size, f);
         if (f)
            fclose(f);
         if (!got || !retro_unserialize(state, got))
         {
            fprintf(stderr, "[d3d9host] the state %s was not loaded\n", e);
            return 3;
         }
         host_release_state();
         free(state);
         state = NULL;
      }
      for (i = 0; i < frames; i++)
      {
         /* The next index the mask has, in turn. */
         do
            sync_index = (sync_index + 1) & 31;
         while (!(sync_mask & (1u << sync_index)));
         waited_this_frame = 0;
         frame_new         = 0;
         if (have_hw && reset_at && i + 1 == reset_at)
            host_reset_device();
         if (var_at && i + 1 == var_at)
         {
            add_var(var_key, var_value);
            vars_updated = 1;
         }
         /* (the frame that is kept is not shown, the one after it is) */
         video_hidden = i < runahead;
         retro_run();
         video_hidden = 0;
         if (i < runahead)
         {
            state_context = state_release_cb ? RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED
               : RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
            host_release_state();
            if (!state)
            {
               state_size = retro_serialize_size();
               state      = malloc(state_size);
            }
            if (!state || !retro_serialize(state, state_size))
               n_state_failed++;
            else
            {
               held_state = state;
               held_size  = state_size;
            }
            state_context = RETRO_SAVESTATE_CONTEXT_NORMAL;
            do
               sync_index = (sync_index + 1) & 31;
            while (!(sync_mask & (1u << sync_index)));
            waited_this_frame = 0;
            frame_new         = 0;
            retro_run();
            state_context = state_release_cb ? RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED
               : RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
            if (!retro_unserialize(state, state_size))
               n_state_failed++;
            state_context = RETRO_SAVESTATE_CONTEXT_NORMAL;
         }
         if (lock_depth)
         {
            n_left_locked++;
            lock_depth = 0;
         }
         if (frame_new && ((dump_every && !((i + 1) % dump_every)) || i + 1 == frames))
            dumped += dump_frame(outdir, i + 1);
         /* The device was the frontend's for a while. */
         if (have_hw)
            host_use_device();
      }

      if (have_hw)
      {
         hw_render.context_destroy();
         context_live = 0;
         if (frame_texture)
         {
            IDirect3DTexture9_Release(frame_texture);
            frame_texture = NULL;
         }
         /* Whatever is still on the device is the core's. */
         if (FAILED(IDirect3DDevice9_Reset(device, &present)))
            n_reset_failed++;
      }
      retro_unload_game();
      retro_deinit();
   }

   fprintf(stderr, "[d3d9host] %s; frames %ld, dupes %ld, dumped %ld, device resets %ld\n",
         have_hw ? "Direct3D 9 context" : "no hardware context", n_frames, n_dupes, dumped, n_resets);
   fprintf(stderr, "[d3d9host] contract: no texture %ld, no wait before hand-over %ld, device used without the lock %ld, lock held where it must not be %ld, device not reset %ld\n",
         n_no_texture, n_no_wait, n_no_lock, n_lock_held + n_left_locked, n_reset_failed);
   {
      int i;
      for (i = 0; i < n_displays; i++)
         if (display_hidden[i])
            fprintf(stderr, "[d3d9host] not in the menu: %s\n", display_keys[i]);
   }
   if (n_state_failed)
      fprintf(stderr, "[d3d9host] states not saved or not loaded: %ld\n", n_state_failed);
   return (n_state_failed || n_no_texture || n_no_wait || n_no_lock || n_lock_held || n_left_locked || n_reset_failed || !dumped) ? 1 : 0;
}
