/* dkhost: a headless libretro frontend with a deko3d device, as
 * RetroArch's deko3d driver is one, for the core built with HAVE_DEKO3D=1
 * on Linux. deko3d itself is dk_model.c (on OpenGL, for pictures) or the
 * real library on a stand-in for libnx (null_gpu.cpp, for its own
 * checks): whichever the core and this program are linked to.
 *
 *   dkhost <core.so> <content> <frames> <outdir>
 *
 *   DKHOST_VARS, DKHOST_SYSTEM_DIR, DKHOST_SAVE_DIR: as vkhost's
 *   DKHOST_VARS_AT: frame:key=value;... option changes before that frame
 *   DKHOST_DUMP_EVERY=n: dump every nth frame, not just the last
 *   DKHOST_RESET_AT=n: destroy and reset the context before frame n
 *   DKHOST_RAM_OUT=path:offset:length (hex): that window of system RAM
 *     after the last frame, as vkhost's
 *   DKHOST_HDR=1: take the HDR pixel formats
 *   DKHOST_NO_PICTURE=1: nothing is drawn (the real library): no dumps
 *   D3DHOST_RUNAHEAD=n: tools/d3dhost/host_ahead.h
 *
 * The interface is libretro_deko3d.h's, two frames in flight, and held to
 * what that header says: the image has the usage flag, the fence was
 * signalled by a submission that has been flushed, the current index is
 * waited for before the core runs. A frame is read as late as the
 * frontend may, when its index comes round again: an image written or
 * freed before that is a wrong picture. Exits non-zero on a breach here
 * or in the deko3d underneath. C99, Linux, test tool only. */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include "libretro.h"
#include "libretro_deko3d.h"
#include "dk_model.h"

typedef void *HMODULE;
#define GetProcAddress dlsym
#include "../d3dhost/host_ahead.h"

#define FRAMES 2

static char *var_keys[512], *var_vals[512];
static int n_vars, vars_updated;
static const char *find_var(const char *k)
{
   int i;
   for (i = 0; i < n_vars; i++)
      if (!strcmp(var_keys[i], k))
         return var_vals[i];
   return NULL;
}
static void set_var(const char *k, const char *v)
{
   int i;
   for (i = 0; i < n_vars; i++)
      if (!strcmp(var_keys[i], k))
      {
         free(var_vals[i]);
         var_vals[i] = strdup(v);
         return;
      }
   if (n_vars < 512)
   {
      var_keys[n_vars] = strdup(k);
      var_vals[n_vars++] = strdup(v);
   }
}

static char sysdir[512] = "/tmp/dkhost_sys", savedir[512] = "/tmp/dkhost_save";
static const char *outdir;
static long now_frame, last_frame, dump_every, n_frames, n_dupes, n_breaches, n_dumped, n_resets;
static struct retro_hw_render_callback hw;
static struct retro_hw_render_interface_deko3d iface;
static DkQueue host_queue;
static int context_live, picture = 1;
static unsigned av_w, av_h;

/* The frame of each sync index, and when it was shown */
static struct
{
   DkImage image;
   DkFence acquire;
   unsigned w, h;
   int held, new_, waited;
   long frame;
} slots[FRAMES];
static unsigned index_, shown = FRAMES;

static void breach(const char *what)
{
   fprintf(stderr, "[dkhost] frame %ld: %s\n", now_frame, what);
   n_breaches++;
}

/* The frontend's queue is done with what an index was given */
static void finish(unsigned i)
{
   float *px;
   if (!slots[i].held)
      return;
   if (dkFenceWait(&slots[i].acquire, -1) != DkResult_Success)
      breach("the frame's fence did not come");
   if (slots[i].new_ && picture && (slots[i].frame == last_frame || (dump_every && !(slots[i].frame % dump_every))) &&
         (px = malloc((size_t)slots[i].w * slots[i].h * 16)) != NULL)
   {
      if (!dk_model_image_read(&slots[i].image, slots[i].w, slots[i].h, px))
         breach("the frame's image is gone while it is shown");
      else
      {
         char path[1200];
         FILE *f;
         size_t n = (size_t)slots[i].w * slots[i].h, k;
         snprintf(path, sizeof(path), "%s/frame_%04ld.ppm", outdir, slots[i].frame);
         if ((f = fopen(path, "wb")))
         {
            fprintf(f, "P6\n%u %u\n255\n", slots[i].w, slots[i].h);
            for (k = 0; k < n * 4; k++)
               if ((k & 3) != 3)
               {
                  float v = px[k] < 0 ? 0 : px[k] > 1 ? 1 : px[k];
                  fputc((int)(v * 255.0f + 0.5f), f);
               }
            fclose(f);
            n_dumped++;
         }
      }
      free(px);
   }
   slots[i].new_ = 0;
}

static void if_set_image(void *handle, const struct retro_deko3d_image *im, const DkFence *acquire)
{
   if (handle != &iface)
      breach("set_image: not the interface's handle");
   slots[index_].held = 0;
   if (!im)
      return;
   if (!slots[index_].waited)
      breach("set_image for an index that was not waited for");
   if (!(dk_model_image_flags(im->image) & DkImageFlags_Usage2DEngine))
      breach("set_image: the image has not DkImageFlags_Usage2DEngine");
   if (!im->width || !im->height || im->x + im->width > im->image_width || im->y + im->height > im->image_height)
      breach("set_image: the rectangle is not inside the image");
   if (acquire && !dk_model_fence_flushed(acquire))
      breach("set_image: the fence was not signalled and flushed");
   slots[index_].image   = *im->image;
   slots[index_].w       = im->width;
   slots[index_].h       = im->height;
   memset(&slots[index_].acquire, 0, sizeof(DkFence));
   if (acquire)
      slots[index_].acquire = *acquire;
   slots[index_].held = slots[index_].new_ = 1;
   slots[index_].frame = 0;
}
static uint32_t if_index(void *h) { (void)h; return index_; }
static uint32_t if_mask(void *h) { (void)h; return (1u << FRAMES) - 1; }
static void if_wait(void *h) { (void)h; finish(index_); slots[index_].waited = 1; }

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   (void)pitch;
   if (host_ahead_hidden)
      return;
   n_frames++;
   if (!data)
   {
      n_dupes++;
      return;
   }
   if (data != RETRO_HW_FRAME_BUFFER_VALID)
      return;
   if (!slots[index_].held || slots[index_].frame)
   {
      breach("video_refresh without set_image");
      return;
   }
   if (w != slots[index_].w || h != slots[index_].h)
      breach("video_refresh: not the image's size");
   slots[index_].frame = now_frame;
   shown  = index_;
   index_ = (index_ + 1) % FRAMES;
}
/* As RetroArch: the index the core gets next is waited for before it runs */
static void frame_begin(void)
{
   finish(index_);
   slots[index_].waited = 1;
}

static void context_destroy_(void)
{
   unsigned i;
   /* (RetroArch withdraws the image and waits for its queue first) */
   for (i = 0; i < FRAMES; i++)
      finish(i);
   hw.context_destroy();
   for (i = 0; i < FRAMES; i++)
      slots[i].held = 0;
   context_live = 0;
}
static void context_reset_(void)
{
   context_live = 1;
   n_resets++;
   hw.context_reset();
}

static void host_log(enum retro_log_level level, const char *fmt, ...)
{ va_list ap; (void)level; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); }

static bool env_cb(unsigned cmd, void *data)
{
   if (host_ahead_env(cmd, data))
      return true;
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = host_log; return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = sysdir; return true;
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = savedir; return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         /* (RetroArch's deko3d driver shows no HDR; with DKHOST_HDR=1 the
          * renderer's wide formats run all the same) */
         return *(const enum retro_pixel_format *)data <= RETRO_PIXEL_FORMAT_RGB565 || getenv("DKHOST_HDR");
      case RETRO_ENVIRONMENT_SET_GEOMETRY: return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER: *(unsigned *)data = RETRO_HW_CONTEXT_DEKO3D; return true;
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned *)data = 2; return true;
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
      {
         const struct retro_core_options_v2 *o = cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL
            ? ((const struct retro_core_options_v2_intl *)data)->us : (const struct retro_core_options_v2 *)data;
         const struct retro_core_option_v2_definition *d;
         for (d = o ? o->definitions : NULL; d && d->key; d++)
            if (d->default_value && !find_var(d->key))
               set_var(d->key, d->default_value);
         return true;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE:
         ((struct retro_variable *)data)->value = find_var(((struct retro_variable *)data)->key);
         return ((struct retro_variable *)data)->value != NULL;
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = vars_updated != 0; vars_updated = 0; return true;
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
      {
         const struct retro_system_av_info *av = (const struct retro_system_av_info *)data;
         const int again = av->geometry.max_width != av_w || av->geometry.max_height != av_h;
         av_w = av->geometry.max_width;
         av_h = av->geometry.max_height;
         if (again && context_live)
         {
            context_destroy_();
            context_reset_();
         }
         return true;
      }
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
         if (((struct retro_hw_render_callback *)data)->context_type != RETRO_HW_CONTEXT_DEKO3D)
            return false;
         hw = *(struct retro_hw_render_callback *)data;
         if (hw.bottom_left_origin)
            breach("the core's frames are top row first");
         return true;
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!context_live)
            return false;
         *(const struct retro_hw_render_interface_deko3d **)data = &iface;
         return true;
      default: break;
   }
   return false;
}
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id) { (void)p; (void)d; (void)i; (void)id; return 0; }
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }

static void dk_debug(void *user, const char *context, DkResult result, const char *message)
{
   (void)user;
   fprintf(stderr, "[deko3d] %s: %d %s\n", context, (int)result, message);
   if (result != DkResult_Success)
      n_breaches++;
}

static void vars_from(const char *list, long frame)
{
   char *dup = strdup(list), *save, *t;
   for (t = strtok_r(dup, ";", &save); t; t = strtok_r(NULL, ";", &save))
   {
      char *key = t, *eq;
      if (frame)
      {
         if (atol(t) != frame || !(key = strchr(t, ':')))
            continue;
         key++;
         vars_updated = 1;
      }
      if ((eq = strchr(key, '=')))
      {
         *eq = 0;
         set_var(key, eq + 1);
      }
   }
   free(dup);
}

int main(int argc, char **argv)
{
   DkDeviceMaker dm;
   DkQueueMaker qm;
   struct retro_game_info info;
   struct retro_system_av_info av;
   const char *e, *ram_out = getenv("DKHOST_RAM_OUT");
   long i, frames, ahead = getenv("D3DHOST_RUNAHEAD") ? atol(getenv("D3DHOST_RUNAHEAD")) : 0;
   long reset_at = getenv("DKHOST_RESET_AT") ? atol(getenv("DKHOST_RESET_AT")) : 0;
   void *core;
   if (argc < 5)
   {
      fprintf(stderr, "usage: %s core.so content frames outdir\n", argv[0]);
      return 2;
   }
   frames = last_frame = atol(argv[3]);
   outdir = argv[4];
   mkdir(outdir, 0777);
   if ((e = getenv("DKHOST_DUMP_EVERY"))) dump_every = atol(e);
   if ((e = getenv("DKHOST_SYSTEM_DIR"))) snprintf(sysdir, sizeof(sysdir), "%s", e);
   if ((e = getenv("DKHOST_SAVE_DIR")))   snprintf(savedir, sizeof(savedir), "%s", e);
   if (getenv("DKHOST_NO_PICTURE")) picture = 0;
   mkdir(sysdir, 0777);
   mkdir(savedir, 0777);
   set_var("beetle_psx_hw_renderer", "hardware_deko3d");
   if ((e = getenv("DKHOST_VARS"))) vars_from(e, 0);

   dkDeviceMakerDefaults(&dm);
   dm.flags   = DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginLowerLeft;
   dm.cbDebug = dk_debug;
   iface.interface_type      = RETRO_HW_RENDER_INTERFACE_DEKO3D;
   iface.interface_version   = RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION;
   iface.handle              = &iface;
   iface.set_image           = if_set_image;
   iface.get_sync_index      = if_index;
   iface.get_sync_index_mask = if_mask;
   iface.wait_sync_index     = if_wait;
   if (!(iface.device = dkDeviceCreate(&dm)))
      return 2;
   if (!picture)
   {
      /* (the real library: the frontend has a queue as well) */
      dkQueueMakerDefaults(&qm, iface.device);
      qm.flags = DkQueueFlags_Graphics;
      host_queue = dkQueueCreate(&qm);
   }

   if (!(core = dlopen(argv[1], RTLD_NOW)))
   {
      fprintf(stderr, "[dkhost] %s\n", dlerror());
      return 2;
   }
#define SYM(ret, name, args) ret (*name) args = (ret (*) args)dlsym(core, #name)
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
      if (!retro_load_game(&info) || hw.context_type != RETRO_HW_CONTEXT_DEKO3D)
      {
         fprintf(stderr, "[dkhost] the content did not load on a deko3d context\n");
         return 3;
      }
      retro_get_system_av_info(&av);
      av_w = av.geometry.max_width;
      av_h = av.geometry.max_height;
      context_reset_();
      for (i = 1; i <= frames; i++)
      {
         now_frame = i;
         if ((e = getenv("DKHOST_VARS_AT"))) vars_from(e, i);
         if (i == reset_at)
         {
            context_destroy_();
            context_reset_();
         }
         if (i <= ahead)
            host_ahead_frame(core, frame_begin);
         else
         {
            frame_begin();
            retro_run();
         }
      }
      host_ahead_drop();
      context_destroy_();
      if (ram_out)
      {
         char path[1024];
         unsigned long at = 0, n = 0;
         const char *ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         FILE *f;
         if (sscanf(ram_out, "%1023[^:]:%lx:%lx", path, &at, &n) != 3 || !(f = fopen(path, "wb")) ||
               fwrite(ram + at, 1, n, f) != n || fclose(f))
            breach("DKHOST_RAM_OUT was not written");
      }
      retro_unload_game();
      retro_deinit();
   }
   if (host_queue)
      dkQueueDestroy(host_queue);
   dkDeviceDestroy(iface.device);
   n_breaches += dk_model_errors();
   fprintf(stderr, "[dkhost] frames %ld, dupes %ld, dumped %ld, contexts %ld, breaches %ld\n",
         n_frames, n_dupes, n_dumped, n_resets, n_breaches);
   return n_breaches || host_ahead_failed || (picture && !n_dumped) ? 1 : 0;
}
