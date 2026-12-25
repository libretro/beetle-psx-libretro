/* mtlhost: a headless libretro frontend with a Metal device, as
 * RetroArch's Metal driver is one, for the core built with HAVE_METAL=1.
 * On Linux the Metal is mtlsim.c, a stand-in that holds the core to
 * Metal's rules (mtlsim.h); on a Mac, built with -DMTLHOST_MAC, it is the
 * system's own, which is where it shows whether Apple's Metal takes the
 * AIR in rhi/shaders_metal.
 *
 *   mtlhost <core> <content> <frames> <outdir>
 *
 *   MTLHOST_VARS, MTLHOST_SYSTEM_DIR, MTLHOST_SAVE_DIR: as vkhost's
 *   MTLHOST_VARS_AT: frame:key=value;... option changes before that frame
 *   MTLHOST_DUMP_EVERY=n: dump every nth frame, not just the last
 *   MTLHOST_RESET_AT=n: destroy and reset the context before frame n
 *   MTLHOST_RAM_OUT=path:offset:length (hex): that window of system RAM
 *     after the last frame, as vkhost's
 *   MTLHOST_HDR=1: take the HDR pixel formats
 *   MTLHOST_DUMP_RAW=1: a frame of 10 bits a channel also as its words, in
 *     frame_<n>.raw, as vkhost's (stand-in only)
 *   MTLHOST_SOFTWARE=1: no Metal, the software renderer
 *   MTLHOST_NO_WAITS=n: from frame n on the core waits for the GPU no more
 *     (stand-in only)
 *   MTLHOST_OLD=1: macOS 10.11, Metal 1.1 (stand-in only)
 *   MTLHOST_LAG=n: the GPU is n command buffers behind (stand-in only)
 *   D3DHOST_RUNAHEAD=n: tools/d3dhost/host_ahead.h
 *
 * The interface is libretro_metal.h's, three sync indices, and held to
 * what that header says. A frame is read as late as the frontend may, when
 * its index comes round again: a texture written or let go of before that
 * is a wrong picture. Exits non-zero on a breach here or in the stand-in,
 * 77 where a machine has no Metal device. Test tool only. */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "libretro.h"
#include "libretro_metal.h"
#ifndef MTLHOST_MAC
#include "mtlsim.h"
#else
extern id MTLCreateSystemDefaultDevice(void);
#endif

typedef void *HMODULE;
#define GetProcAddress dlsym
#include "../d3dhost/host_ahead.h"

#define INDICES 3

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

static char sysdir[512] = "/tmp/mtlhost_sys", savedir[512] = "/tmp/mtlhost_save";
static const char *outdir;
static long now_frame, last_frame, dump_every, n_frames, n_dupes, n_breaches, n_dumped, n_resets, n_lit;
static struct retro_hw_render_callback hw;
static struct retro_hw_render_interface_metal iface;
static enum retro_pixel_format pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;
static int context_live, software;
static unsigned av_w, av_h;

/* The frame of each sync index, and when it was shown */
static struct
{
   id texture;
   unsigned w, h;
   int new_;
   long frame;
} slots[INDICES];
static unsigned index_;
static long reading;                /* the frame read_texture is given */
static id given;

static void breach(const char *what)
{
   fprintf(stderr, "[mtlhost] frame %ld: %s\n", now_frame, what);
   n_breaches++;
}

typedef void (*msg_t)(void);
static msg_t message = (msg_t)objc_msgSend;
static id send(id o, const char *sel)
{
   return ((id (*)(id, SEL))message)(o, sel_registerName(sel));
}
static void give_back(id *o) { if (*o) send(*o, "release"); *o = NULL; }

static void dump(long frame, unsigned w, unsigned h, const unsigned char *rgb)
{
   char path[1200];
   FILE *f;
   size_t k, n = (size_t)w * h * 3;
   if (frame != last_frame && !(dump_every && !(frame % dump_every)))
      return;
   for (k = 0; k < n && rgb[k] < 9; k++) ;
   n_lit += k < n;
   snprintf(path, sizeof(path), "%s/frame_%04ld.ppm", outdir, frame);
   if (!(f = fopen(path, "wb")))
      return;
   fprintf(f, "P6\n%u %u\n255\n", w, h);
   if (fwrite(rgb, 1, n, f) == n)
      n_dumped++;
   fclose(f);
}

#ifdef MTLHOST_MAC
typedef unsigned long uint_;
typedef struct { uint_ width, height, depth; } size3_t;
typedef struct { uint_ x, y, z; } origin3_t;

/* through a copy on the queue, as a frontend draws it */
static int read_texture(id tex, unsigned w, unsigned h, unsigned char *rgb)
{
   size_t n = (size_t)w * h, k;
   const origin3_t zero = { 0, 0, 0 };
   size3_t size;
   id pool = send((id)objc_getClass("NSAutoreleasePool"), "new"), buf, cmd, blit;
   const unsigned char *px;
   uint_ format = ((uint_ (*)(id, SEL))message)(tex, sel_registerName("pixelFormat"));
   if (format != 70)
   {
      send(pool, "drain");
      return 0;
   }
   size.width = w; size.height = h; size.depth = 1;
   buf  = ((id (*)(id, SEL, uint_, uint_))message)((id)iface.device,
         sel_registerName("newBufferWithLength:options:"), n * 4, 0);
   cmd  = send((id)iface.command_queue, "commandBuffer");
   blit = send(cmd, "blitCommandEncoder");
   ((void (*)(id, SEL, id, uint_, uint_, origin3_t, size3_t, id, uint_, uint_, uint_))message)(
         blit, sel_registerName("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
         tex, 0, 0, zero, size, buf, 0, (uint_)w * 4, n * 4);
   send(blit, "endEncoding");
   send(cmd, "commit");
   send(cmd, "waitUntilCompleted");
   px = (const unsigned char *)send(buf, "contents");
   for (k = 0; k < n; k++)
      memcpy(rgb + k * 3, px + k * 4, 3);
   give_back(&buf);
   send(pool, "drain");
   return 1;
}
#else
static int read_texture(id tex, unsigned w, unsigned h, unsigned char *rgb)
{
   unsigned tw, th, format, x, y;
   float *row;
   FILE *raw = NULL;
   if (!mtlsim_shown_ok(tex) || !mtlsim_texture_size(tex, &tw, &th, &format) || w > tw || h > th)
      return 0;
   row = (float *)malloc((size_t)tw * 16);
   if (format == 90 && getenv("MTLHOST_DUMP_RAW"))
   {
      char path[1200];
      snprintf(path, sizeof(path), "%s/frame_%04ld.raw", outdir, reading);
      raw = fopen(path, "wb");
   }
   for (y = 0; y < h; y++)
   {
      mtlsim_texture_row(tex, y, row);
      for (x = 0; raw && x < w; x++)
      {
         const uint32_t v = (uint32_t)(row[x * 4] * 1023.0f + 0.5f) | (uint32_t)(row[x * 4 + 1] * 1023.0f + 0.5f) << 10
            | (uint32_t)(row[x * 4 + 2] * 1023.0f + 0.5f) << 20 | (uint32_t)(row[x * 4 + 3] * 3.0f + 0.5f) << 30;
         fwrite(&v, 4, 1, raw);
      }
      for (x = 0; x < w * 4; x++)
         if ((x & 3) != 3)
         {
            const float v = row[x] > 0.0f ? row[x] < 1.0f ? row[x] : 1.0f : 0.0f;
            *rgb++ = (unsigned char)(v * 255.0f + 0.5f);
         }
   }
   if (raw)
      fclose(raw);
   free(row);
   return 1;
}
#endif

/* The frontend's last use of an index's texture */
static void finish(unsigned i)
{
   unsigned char *rgb;
   if (slots[i].new_ && (rgb = (unsigned char *)malloc((size_t)slots[i].w * slots[i].h * 3)) != NULL)
   {
      reading = slots[i].frame;
      if (!read_texture(slots[i].texture, slots[i].w, slots[i].h, rgb))
         breach("the frame's texture is not one a frontend can show");
      else
         dump(slots[i].frame, slots[i].w, slots[i].h, rgb);
      free(rgb);
   }
   slots[i].new_ = 0;
   give_back(&slots[i].texture);
}

static void if_set_texture(void *handle, void *texture)
{
   if (handle != &iface)
      breach("set_texture: not the interface's handle");
   if (texture)
      send((id)texture, "retain");
   give_back(&given);
   given = (id)texture;
}
static unsigned if_index(void *h) { (void)h; return index_; }
static unsigned if_mask(void *h) { (void)h; return (1u << INDICES) - 1; }
static void if_wait(void *h) { (void)h; }

static void software_frame(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned char *rgb = (unsigned char *)malloc((size_t)w * h * 3), *o = rgb;
   unsigned x, y;
   for (y = 0; rgb && y < h; y++)
      for (x = 0; x < w; x++, o += 3)
      {
         const unsigned char *row = (const unsigned char *)data + y * pitch;
         if (pixel_format == RETRO_PIXEL_FORMAT_XRGB8888)
         {
            const uint32_t p = ((const uint32_t *)(const void *)row)[x];
            o[0] = (unsigned char)(p >> 16); o[1] = (unsigned char)(p >> 8); o[2] = (unsigned char)p;
         }
         else
         {
            const uint16_t p = ((const uint16_t *)(const void *)row)[x];
            o[0] = (unsigned char)((p >> 11) * 255 / 31);
            o[1] = (unsigned char)(((p >> 5) & 63) * 255 / 63);
            o[2] = (unsigned char)((p & 31) * 255 / 31);
         }
      }
   if (rgb)
      dump(now_frame, w, h, rgb);
   free(rgb);
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   if (host_ahead_hidden)
      return;
   n_frames++;
   if (!data)
   {
      n_dupes++;
      return;
   }
   if (data != RETRO_HW_FRAME_BUFFER_VALID)
   {
      if (!software)
         breach("a frame of the software renderer");
      software_frame(data, w, h, pitch);
      return;
   }
   if (!given)
   {
      breach("video_refresh without set_texture");
      return;
   }
   slots[index_].texture = given;
   send(given, "retain");
   slots[index_].w     = w;
   slots[index_].h     = h;
   slots[index_].new_  = 1;
   slots[index_].frame = now_frame;
   index_ = (index_ + 1) % INDICES;
#ifndef MTLHOST_MAC
   mtlsim_advance((id)iface.command_queue, getenv("MTLHOST_LAG") ? (unsigned)atoi(getenv("MTLHOST_LAG")) : 2);
#endif
}
/* The frontend's uses of a texture end when its index comes round */
static void frame_begin(void)
{
#ifndef MTLHOST_MAC
   /* (the frontend's own command buffers, in their order: nothing the
    * core records after this has run yet) */
   if (slots[index_].new_ && (slots[index_].frame == last_frame || (dump_every && !(slots[index_].frame % dump_every))))
      mtlsim_advance((id)iface.command_queue, 0);
#endif
   finish(index_);
}

static void context_destroy_(void)
{
   unsigned i;
   if (software)
      return;
#ifndef MTLHOST_MAC
   mtlsim_advance((id)iface.command_queue, 0);
#endif
   for (i = 0; i < INDICES; i++)
      finish((index_ + i) % INDICES);
   hw.context_destroy();
   give_back(&given);
   context_live = 0;
}
static void context_reset_(void)
{
   if (software)
      return;
   context_live = 1;
   n_resets++;
   hw.context_reset();
}

static void host_log(enum retro_log_level level, const char *fmt, ...)
{
   char line[2048];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(line, sizeof(line), fmt, ap);
   va_end(ap);
   if (level >= RETRO_LOG_ERROR && strstr(line, "etal"))
      n_breaches++;
   fputs(line, stderr);
}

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
         if (*(const enum retro_pixel_format *)data > RETRO_PIXEL_FORMAT_RGB565 && !getenv("MTLHOST_HDR"))
            return false;
         pixel_format = *(const enum retro_pixel_format *)data;
         return true;
      case RETRO_ENVIRONMENT_SET_GEOMETRY: return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned *)data = software ? RETRO_HW_CONTEXT_NONE : RETRO_HW_CONTEXT_METAL;
         return true;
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
         if (software || ((struct retro_hw_render_callback *)data)->context_type != RETRO_HW_CONTEXT_METAL)
            return false;
         hw = *(struct retro_hw_render_callback *)data;
         return true;
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!context_live)
            return false;
         *(const struct retro_hw_render_interface_metal **)data = &iface;
         return true;
      default: break;
   }
   return false;
}
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{ (void)p; (void)d; (void)i; (void)id; return 0; }
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }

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
   struct retro_game_info info;
   struct retro_system_av_info av;
   const char *e, *ram_out = getenv("MTLHOST_RAM_OUT");
   long i, frames, ahead = getenv("D3DHOST_RUNAHEAD") ? atol(getenv("D3DHOST_RUNAHEAD")) : 0;
   long reset_at = getenv("MTLHOST_RESET_AT") ? atol(getenv("MTLHOST_RESET_AT")) : 0;
   id device = NULL, queue = NULL;
   void *core;
#ifndef MTLHOST_MAC
   long no_waits = getenv("MTLHOST_NO_WAITS") ? atol(getenv("MTLHOST_NO_WAITS")) : 0;
   unsigned waits = 0, made = 0, own;
#endif
   if (argc < 5)
   {
      fprintf(stderr, "usage: %s core content frames outdir\n", argv[0]);
      return 2;
   }
   frames = last_frame = atol(argv[3]);
   outdir = argv[4];
   mkdir(outdir, 0777);
   software = getenv("MTLHOST_SOFTWARE") != NULL;
   if ((e = getenv("MTLHOST_DUMP_EVERY"))) dump_every = atol(e);
   if ((e = getenv("MTLHOST_SYSTEM_DIR"))) snprintf(sysdir, sizeof(sysdir), "%s", e);
   if ((e = getenv("MTLHOST_SAVE_DIR")))   snprintf(savedir, sizeof(savedir), "%s", e);
   mkdir(sysdir, 0777);
   mkdir(savedir, 0777);
   set_var("beetle_psx_hw_renderer", software ? "software" : "hardware_metal");
   if ((e = getenv("MTLHOST_VARS"))) vars_from(e, 0);
#ifndef MTLHOST_MAC
   mtlsim_old = getenv("MTLHOST_OLD") != NULL;
#endif
   if (!software)
   {
      if (!(device = MTLCreateSystemDefaultDevice()))
      {
         fprintf(stderr, "[mtlhost] this machine has no Metal device\n");
         return 77;
      }
      queue = send(device, "newCommandQueue");
   }
   iface.interface_type      = RETRO_HW_RENDER_INTERFACE_METAL;
   iface.interface_version   = RETRO_HW_RENDER_INTERFACE_METAL_VERSION;
   iface.handle              = &iface;
   iface.device              = device;
   iface.command_queue       = queue;
   iface.set_texture         = if_set_texture;
   iface.get_sync_index      = if_index;
   iface.get_sync_index_mask = if_mask;
   iface.wait_sync_index     = if_wait;
#ifndef MTLHOST_MAC
   own = mtlsim_alive();
#endif

   if (!(core = dlopen(argv[1], RTLD_NOW)))
   {
      fprintf(stderr, "[mtlhost] %s\n", dlerror());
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
      if (!retro_load_game(&info) || (!software && hw.context_type != RETRO_HW_CONTEXT_METAL))
      {
         fprintf(stderr, "[mtlhost] the content did not load%s\n", software ? "" : " on a Metal context");
         return 3;
      }
      retro_get_system_av_info(&av);
      av_w = av.geometry.max_width;
      av_h = av.geometry.max_height;
      context_reset_();
      for (i = 1; i <= frames; i++)
      {
         now_frame = i;
#ifndef MTLHOST_MAC
         if (no_waits && i == no_waits)
         {
            waits = mtlsim_waits;
            made  = mtlsim_pipelines;
         }
#endif
         if ((e = getenv("MTLHOST_VARS_AT"))) vars_from(e, i);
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
#ifndef MTLHOST_MAC
      if (no_waits && mtlsim_waits != waits)
         breach("the core waited for the GPU in play");
      if (no_waits && mtlsim_pipelines != made)
         breach("the core made a pipeline state in play");
#endif
      host_ahead_drop();
      context_destroy_();
      if (ram_out)
      {
         char path[1024];
         unsigned long at = 0, n = 0;
         const char *ram = (const char *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         FILE *f;
         if (sscanf(ram_out, "%1023[^:]:%lx:%lx", path, &at, &n) != 3 || !(f = fopen(path, "wb")) ||
               fwrite(ram + at, 1, n, f) != n || fclose(f))
            breach("MTLHOST_RAM_OUT was not written");
      }
      retro_unload_game();
      retro_deinit();
   }
#ifndef MTLHOST_MAC
   if (!software && mtlsim_alive() != own)
   {
      fprintf(stderr, "[mtlhost] %u of Metal's objects were not given back\n", mtlsim_alive() - own);
      n_breaches++;
   }
   fprintf(stderr, "[mtlhost] passes %u, draws %u, dispatches %u, waits %u, pipeline states %u, errors %u\n",
         mtlsim_passes, mtlsim_draws, mtlsim_dispatches, mtlsim_waits, mtlsim_pipelines, mtlsim_errors);
   n_breaches += mtlsim_errors;
#endif
   give_back(&queue);
   give_back(&device);
   fprintf(stderr, "[mtlhost] frames %ld, dupes %ld, dumped %ld, lit %ld, contexts %ld, breaches %ld\n",
         n_frames, n_dupes, n_dumped, n_lit, n_resets, n_breaches);
   return n_breaches || host_ahead_failed || !n_dumped ? 1 : 0;
}
