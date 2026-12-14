/* Software renderer benchmark: host time per frame for a fixed GPU load.
 *
 * A probe EXE sends one linked list of GPU commands by DMA again and
 * again; the host writes the list into RAM. The list is what games send:
 * small and large triangles and quads, flat and Gouraud, textured in each
 * colour depth and not, every blend mode, mask set and test, and sprites.
 * The console's GPU timing bounds what is drawn in a frame the same way
 * on every build, so the host time compares builds.
 *
 * usage: gpu_bench <core> <internal resolution> <gpu thread> [frames]
 *   e.g. gpu_bench ./mednafen_psx_libretro.so 1x(native) disabled 600
 * Prints the best of three runs in ms per frame, and a hash of the
 * frames before them, which a change that keeps the pictures must keep. Runs in the current
 * directory: it writes the probe EXE and an all-zero BIOS image there. */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "libretro.h"

#ifdef _WIN32
typedef HMODULE core_handle;
typedef FARPROC core_proc;
#define CORE_OPEN(p)    LoadLibraryA(p)
#define CORE_SYM(h, n)  GetProcAddress((h), (n))
#else
typedef void *core_handle;
typedef void *core_proc;
#define CORE_OPEN(p)    dlopen((p), RTLD_NOW | RTLD_LOCAL)
#define CORE_SYM(h, n)  dlsym((h), (n))
#endif

#define LIST_AT   0x100000u   /* RAM offset of the command list */
#define WARMUP    120  /* frames hashed, not timed */

static const char *opt_res    = "1x(native)";
static const char *opt_thread = "disabled";

/* --- the probe ----------------------------------------------------- */

static uint32_t code[128];
static unsigned ncode;

static void emit(uint32_t w) { code[ncode++] = w; }
static void li_t0(uint32_t v)
{
   emit(0x3C080000u | (v >> 16));     /* lui  t0,hi */
   emit(0x35080000u | (v & 0xFFFFu)); /* ori  t0,t0,lo */
}
static void sw_t0(uint32_t off) { emit(0xAE280000u | off); } /* sw t0,off(s1) */

static void put32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static int write_file(const char *path, const void *p, size_t n)
{
   FILE *f = fopen(path, "wb");
   if (!f)
      return 0;
   fwrite(p, 1, n, f);
   return fclose(f) == 0;
}

static int write_probe(void)
{
   static uint8_t image[0x1000];
   static uint8_t bios[512 * 1024];
   unsigned i, loop;

   ncode = 0;
   emit(0x3C111F80u);                         /* lui s1,0x1F80 */
   li_t0(0x00000000u); sw_t0(0x1814);         /* GP1 reset */
   for (i = 0; i < 24; i++)
   {
      li_t0(0x08000001u); sw_t0(0x1814);      /* 320x240 NTSC */
   }
   li_t0(0x06C60260u); sw_t0(0x1814);
   li_t0(0x07040010u); sw_t0(0x1814);
   li_t0(0x05000000u); sw_t0(0x1814);
   li_t0(0x04000002u); sw_t0(0x1814);         /* DMA to GP0 */
   li_t0(0x03000000u); sw_t0(0x1814);         /* display on */
   li_t0(0x00000800u); sw_t0(0x10F0);         /* DMA 2 on */
   loop = ncode;
   li_t0(LIST_AT);     sw_t0(0x10A0);         /* MADR */
   emit(0xAE2010A4u);                         /* sw zero,BCR */
   li_t0(0x01000401u); sw_t0(0x10A8);         /* linked list, start */
   emit(0x8E2810A8u);                         /* lw  t0,CHCR */
   emit(0x00000000u);
   emit(0x00084602u);                         /* srl t0,t0,24 */
   emit(0x31080001u);                         /* andi t0,t0,1 */
   emit(0x1500FFFBu);                         /* bnez t0,the lw */
   emit(0x00000000u);
   emit(0x10000000u | ((loop - (ncode + 1)) & 0xFFFFu)); /* b loop */
   emit(0x00000000u);

   memset(image, 0, sizeof(image));
   memcpy(image, "PS-X EXE", 8);
   put32(image + 0x10, 0x80010000u);
   put32(image + 0x18, 0x80010000u);
   put32(image + 0x1C, 0x800u);
   put32(image + 0x30, 0x801FFFF0u);
   for (i = 0; i < ncode; i++)
      put32(image + 0x800 + i * 4, code[i]);
   memset(bios, 0, sizeof(bios));
   return write_file("bench.exe", image, sizeof(image))
       && write_file("scph5501.bin", bios, sizeof(bios));
}

/* --- the command list ---------------------------------------------- */

static uint32_t rng = 0x12345678u;
static uint32_t rnd(uint32_t n)
{
   rng = rng * 1103515245u + 12345u;
   return (rng >> 8) % n;
}
static uint32_t xy(uint32_t x, uint32_t y) { return (y << 16) | (x & 0xFFFF); }

static uint8_t *ram;
static uint32_t list_pos, node_at;

static void node_begin(void) { node_at = list_pos; list_pos += 4; }
static void word(uint32_t w) { put32(ram + list_pos, w); list_pos += 4; }
static void node_end(void)
{
   uint32_t n = (list_pos - node_at) / 4 - 1;
   put32(ram + node_at, (n << 24) | ((list_pos) & 0xFFFFFF));
}

static void tri_points(uint32_t size, uint32_t *p)
{
   uint32_t x = rnd(320 - size), y = rnd(240 - size);
   p[0] = xy(x, y);
   p[1] = xy(x + size, y + rnd(size));
   p[2] = xy(x + rnd(size), y + size);
   p[3] = xy(x + size, y + size);
}

static void build_list(void)
{
   uint32_t p[4], i, k;

   list_pos = LIST_AT;
   /* draw area, offset, texture window, dither on */
   node_begin();
   word(0xE1000200u);
   word(0xE3000000u);
   word(0xE4000000u | (239u << 10) | 319u);
   word(0xE5000000u);
   word(0xE2000000u);
   word(0xE6000000u);
   node_end();
   for (i = 0; i < 1600; i++)
   {
      const uint32_t semi  = rnd(2) << 25;        /* 0x02 bit of the command */
      const uint32_t abr   = rnd(4) << 5;          /* blend mode */
      const uint32_t depth = rnd(3) << 7;          /* 4, 8, 15 bit */
      const uint32_t tpage = abr | depth | rnd(16) | (rnd(2) << 4);
      const uint32_t clut  = (rnd(32) | ((480 + rnd(32)) << 6)) << 16;
      const uint32_t col   = 0x808080u ^ rnd(0x404040u);
      const uint32_t kind  = rnd(16);
      const uint32_t size  = kind == 0 ? 120 + rnd(100) : 6 + rnd(40);

      node_begin();
      if ((i & 63) == 0)
         word(0xE6000000u | rnd(4));               /* mask set / test */
      word(0xE1000200u | abr);                     /* untextured blend mode */
      tri_points(size, p);
      switch (kind % 8)
      {
         case 0: /* Gouraud textured triangle */
         case 1:
            word(0x34000000u | semi | col);
            word(p[0]); word(clut | rnd(256));
            word(col ^ 0x202020u); word(p[1]); word((tpage << 16) | rnd(0x10000));
            word(col ^ 0x101010u); word(p[2]); word(rnd(0x10000));
            break;
         case 2: /* flat triangle */
            word(0x20000000u | semi | col);
            word(p[0]); word(p[1]); word(p[2]);
            break;
         case 3: /* Gouraud quad */
            word(0x38000000u | semi | col);
            word(p[0]);
            for (k = 1; k < 4; k++)
            {
               word(col ^ (0x111111u * k));
               word(p[k]);
            }
            break;
         case 4: /* flat textured quad, raw or modulated */
         case 5:
            word(0x2C000000u | semi | (rnd(2) << 24) | col);
            word(p[0]); word(clut | rnd(256));
            word(p[1]); word((tpage << 16) | rnd(0x10000));
            word(p[2]); word(rnd(0x10000));
            word(p[3]); word(rnd(0x10000));
            break;
         case 6: /* textured sprite */
            word(0x64000000u | semi | col);
            word(p[0]); word(clut | rnd(0x10000));
            word(xy(size, size));
            break;
         default: /* Gouraud triangle */
            word(0x30000000u | semi | col);
            word(p[0]);
            word(col ^ 0x303030u); word(p[1]);
            word(col ^ 0x0F0F0Fu); word(p[2]);
            break;
      }
      node_end();
   }
   /* the list's end */
   put32(ram + node_at, (((list_pos - node_at) / 4 - 1) << 24) | 0xFFFFFFu);
}

/* --- frontend ------------------------------------------------------ */

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_ERROR)
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static const char *get_var(const char *key)
{
   if (!strncmp(key, "beetle_psx_hw_", 14))
      key += 14;
   else if (!strncmp(key, "beetle_psx_", 11))
      key += 11;
   else
      return NULL;
   if (!strcmp(key, "skip_bios"))           return "enabled";
   if (!strcmp(key, "renderer"))            return "software";
   if (!strcmp(key, "internal_resolution")) return opt_res;
   if (!strcmp(key, "gpu_thread"))          return opt_thread;
   return NULL;
}

static bool env_cb(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = ".";
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = get_var(var->key);
         return var->value != NULL;
      }
      default:
         return false;
   }
}

static uint32_t frame_hash = 2166136261u;
static int      hashing    = 1;
static void video_cb(const void *d, unsigned w, unsigned h, size_t p)
{
   unsigned y;
   size_t i;
   if (!d || !hashing)
      return;
   for (y = 0; y < h; y++)
   {
      const uint8_t *row = (const uint8_t *)d + y * p;
      for (i = 0; i < (size_t)w * 4; i++)
         frame_hash = (frame_hash ^ row[i]) * 16777619u;
   }
}
static void input_poll_cb(void) { }
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{
   (void)p; (void)d; (void)i; (void)id;
   return 0;
}
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
   (void)d;
   return frames;
}

static double now_ms(void)
{
#ifdef _WIN32
   LARGE_INTEGER f, c;
   QueryPerformanceFrequency(&f);
   QueryPerformanceCounter(&c);
   return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
}

#define SYM(name, var) \
   do { core_proc p_ = CORE_SYM(core, name); \
      if (!p_) { fprintf(stderr, "missing %s\n", name); return 2; } \
      memcpy(&(var), &p_, sizeof(var)); } while (0)

int main(int argc, char **argv)
{
   void (*set_env)(retro_environment_t);
   void (*set_video)(retro_video_refresh_t);
   void (*set_poll)(retro_input_poll_t);
   void (*set_state)(retro_input_state_t);
   void (*set_audio)(retro_audio_sample_t);
   void (*set_batch)(retro_audio_sample_batch_t);
   void (*init)(void);
   bool (*load_game)(const struct retro_game_info *);
   void (*run)(void);
   void *(*memory_data)(unsigned);
   struct retro_game_info info;
   core_handle core;
   unsigned frames = 600, n, r;
   double best = 1e30;

   if (argc < 4)
   {
      fprintf(stderr, "usage: %s <core> <internal resolution> <gpu thread> [frames]\n", argv[0]);
      return 2;
   }
   opt_res    = argv[2];
   opt_thread = argv[3];
   if (argc > 4)
      frames = (unsigned)atoi(argv[4]);
   if (!write_probe() || !(core = CORE_OPEN(argv[1])))
   {
      fprintf(stderr, "cannot set up\n");
      return 2;
   }
   SYM("retro_set_environment",        set_env);
   SYM("retro_set_video_refresh",      set_video);
   SYM("retro_set_input_poll",         set_poll);
   SYM("retro_set_input_state",        set_state);
   SYM("retro_set_audio_sample",       set_audio);
   SYM("retro_set_audio_sample_batch", set_batch);
   SYM("retro_init",                   init);
   SYM("retro_load_game",              load_game);
   SYM("retro_run",                    run);
   SYM("retro_get_memory_data",        memory_data);
   set_env(env_cb);
   init();
   set_video(video_cb);
   set_poll(input_poll_cb);
   set_state(input_state_cb);
   set_audio(audio_cb);
   set_batch(audio_batch_cb);
   memset(&info, 0, sizeof(info));
   info.path = "bench.exe";
   if (!load_game(&info) || !(ram = (uint8_t *)memory_data(RETRO_MEMORY_SYSTEM_RAM)))
   {
      fprintf(stderr, "the probe did not load\n");
      return 2;
   }
   build_list();
   for (n = 0; n < WARMUP; n++)
      run();
   hashing = 0;
   for (r = 0; r < 3; r++)
   {
      double t0 = now_ms(), ms;
      for (n = 0; n < frames; n++)
         run();
      ms = (now_ms() - t0) / frames;
      if (ms < best)
         best = ms;
   }
   printf("gpu_bench %s %s: %.3f ms/frame, pictures %08lX\n",
         opt_res, opt_thread, best, (unsigned long)frame_hash);
   return 0;
}
