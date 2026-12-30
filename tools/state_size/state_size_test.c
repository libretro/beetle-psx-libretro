/* state_size_test: the size the core gives a frontend for its savestates.
 *
 * A frontend asks once and sizes its buffers by the answer, so it must hold
 * every state the game comes to: with other options, other controllers and
 * the CPU overclocked, all changed while it runs. It is the size of the most
 * there can be, not some round number far above it: what is past the state
 * is zeroed at every save, and a frontend that rewinds compares it all.
 *
 *   - the size is the same at every time asked, and every state fits;
 *   - it has room for all eight memory cards, and for 8 MB of RAM when the
 *     core has that, and is no more than LIMIT above the state;
 *   - an ordinary state's bytes do not depend on what the buffer held;
 *   - of one only this instance reads (Run-Ahead's), no more is written
 *     than the mark at which a load stops, and it loads over what a longer
 *     state left behind it: the frames after it are the ones they were.
 *
 * usage: state_size_test <core> <content> [ram8]
 * Runs in the current directory: it writes an all-zero BIOS image there.
 * Content is tools/gpu_thread's probe. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "libretro.h"

#define BIOS_PATH "scph5501.bin"
#define FRAMES    40
#define CHANGE_AT 12            /* the options and controllers change */
#define CARDS     (8 * 128 * 1024)
#define LIMIT     (CARDS + 256 * 1024)
#define MARK      32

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

static int      fails;
static int      changed, update, ram8;
static int      context = RETRO_SAVESTATE_CONTEXT_NORMAL;
static uint32_t picture;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("[state_size] FAIL: %s\n", what);
      fails++;
   }
}

/* Copied, not cast: ISO C has no conversion between object and function
 * pointers */
static int core_sym(core_handle core, const char *name, void *fn, size_t size)
{
   core_proc p = CORE_SYM(core, name);
   if (!p || size != sizeof(p))
   {
      fprintf(stderr, "no %s in the core\n", name);
      return 0;
   }
   memcpy(fn, &p, size);
   return 1;
}

static void RETRO_CALLCONV log_cb(enum retro_log_level level, const char *fmt, ...)
{
   (void)level;
   (void)fmt;
}

static const char *get_var(const char *key)
{
   /* (a core with the hardware renderers has hw_ before each) */
   if (strncmp(key, "beetle_psx_", 11))
      return NULL;
   key += strncmp(key + 11, "hw_", 3) ? 11 : 14;
   if (!strcmp(key, "skip_bios"))
      return "enabled";
   if (!strcmp(key, "renderer"))
      return "software";
   if (!strcmp(key, "enable_8mb_ram"))
      return ram8 ? "enabled" : "disabled";
   if (!changed)
      return NULL;
   if (!strcmp(key, "cpu_freq_scale"))
      return "170%";
   if (     !strcmp(key, "enable_multitap_port1")
         || !strcmp(key, "enable_multitap_port2")
         || !strcmp(key, "enable_memcard1"))
      return "enabled";
   if (!strcmp(key, "pgxp_mode"))
      return "memory only";
   if (!strcmp(key, "internal_resolution"))
      return "2x";
   return NULL;
}

static bool RETRO_CALLCONV env_cb(unsigned cmd, void *data)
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
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (data)
            *(int *)data = context;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = get_var(var->key);
         return var->value != NULL;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = update != 0;
         update = 0;
         return true;
      default:
         return false;
   }
}

static void RETRO_CALLCONV video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;
   if (!data)
      return;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         uint32_t v;
         memcpy(&v, (const unsigned char *)data + y * pitch + x * 4, 4);
         picture = (picture ^ v) * 16777619u;
      }
}
static void RETRO_CALLCONV poll_cb(void) { }
static int16_t RETRO_CALLCONV input_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{
   (void)p; (void)d; (void)i; (void)id;
   return 0;
}
static void RETRO_CALLCONV audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t RETRO_CALLCONV batch_cb(const int16_t *data, size_t frames)
{
   (void)data;
   return frames;
}

/* The state's own length, from its header */
static size_t state_length(const unsigned char *s)
{
   return s[20] | ((size_t)s[21] << 8) | ((size_t)s[22] << 16) | ((size_t)s[23] << 24);
}

static size_t count_not(const unsigned char *s, size_t from, size_t to, int v)
{
   size_t n = 0;
   for (; from < to; from++)
      n += s[from] != v;
   return n;
}

int main(int argc, char **argv)
{
   core_handle core;
   void   (RETRO_CALLCONV *set_env)(retro_environment_t);
   void   (RETRO_CALLCONV *set_video)(retro_video_refresh_t);
   void   (RETRO_CALLCONV *set_poll)(retro_input_poll_t);
   void   (RETRO_CALLCONV *set_input)(retro_input_state_t);
   void   (RETRO_CALLCONV *set_audio)(retro_audio_sample_t);
   void   (RETRO_CALLCONV *set_batch)(retro_audio_sample_batch_t);
   void   (RETRO_CALLCONV *init)(void);
   void   (RETRO_CALLCONV *deinit)(void);
   bool   (RETRO_CALLCONV *load_game)(const struct retro_game_info *);
   void   (RETRO_CALLCONV *unload_game)(void);
   void   (RETRO_CALLCONV *run)(void);
   size_t (RETRO_CALLCONV *serialize_size)(void);
   bool   (RETRO_CALLCONV *serialize)(void *, size_t);
   bool   (RETRO_CALLCONV *unserialize)(const void *, size_t);
   void   (RETRO_CALLCONV *set_port)(unsigned, unsigned);
   struct retro_game_info info;
   unsigned char *a, *b;
   size_t size, len = 0, most = 0;
   uint32_t first, again;
   FILE *f;
   int i;

   if (argc < 3)
   {
      fprintf(stderr, "usage: %s <core> <content> [ram8]\n", argv[0]);
      return 2;
   }
   ram8 = argc > 3 && !strcmp(argv[3], "ram8");
   if (!(f = fopen(BIOS_PATH, "wb")))
      return 2;
   for (i = 0; i < 512 * 1024; i++)
      fputc(0, f);
   fclose(f);
   if (!(core = CORE_OPEN(argv[1])))
   {
      fprintf(stderr, "cannot open %s\n", argv[1]);
      return 2;
   }
   if (  !core_sym(core, "retro_set_environment",        &set_env,        sizeof(set_env))
      || !core_sym(core, "retro_set_video_refresh",      &set_video,      sizeof(set_video))
      || !core_sym(core, "retro_set_input_poll",         &set_poll,       sizeof(set_poll))
      || !core_sym(core, "retro_set_input_state",        &set_input,      sizeof(set_input))
      || !core_sym(core, "retro_set_audio_sample",       &set_audio,      sizeof(set_audio))
      || !core_sym(core, "retro_set_audio_sample_batch", &set_batch,      sizeof(set_batch))
      || !core_sym(core, "retro_init",                   &init,           sizeof(init))
      || !core_sym(core, "retro_deinit",                 &deinit,         sizeof(deinit))
      || !core_sym(core, "retro_load_game",              &load_game,      sizeof(load_game))
      || !core_sym(core, "retro_unload_game",            &unload_game,    sizeof(unload_game))
      || !core_sym(core, "retro_run",                    &run,            sizeof(run))
      || !core_sym(core, "retro_serialize_size",         &serialize_size, sizeof(serialize_size))
      || !core_sym(core, "retro_serialize",              &serialize,      sizeof(serialize))
      || !core_sym(core, "retro_unserialize",            &unserialize,    sizeof(unserialize))
      || !core_sym(core, "retro_set_controller_port_device", &set_port,   sizeof(set_port)))
      return 2;

   set_env(env_cb);
   init();
   set_video(video_cb);
   set_poll(poll_cb);
   set_input(input_cb);
   set_audio(audio_cb);
   set_batch(batch_cb);
   memset(&info, 0, sizeof(info));
   info.path = argv[2];
   if (!load_game(&info))
   {
      fprintf(stderr, "retro_load_game failed\n");
      return 2;
   }

   size = serialize_size();
   a    = (unsigned char *)malloc(size + 1);
   b    = (unsigned char *)malloc(size + 1);
   if (!size || !a || !b)
      return 2;
   for (i = 0; i < FRAMES; i++)
   {
      if (i == CHANGE_AT)
      {
         changed = update = 1;
         set_port(0, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_LIGHTGUN, 0));
         set_port(1, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_LIGHTGUN, 1));
      }
      run();
      check(serialize_size() == size, "the size stays what it was");
      a[size] = 0xA5;
      check(serialize(a, size), "every state fits");
      check(a[size] == 0xA5, "nothing is written past the buffer");
      len = state_length(a);
      if (len > most)
         most = len;
   }
   check(len >= 0x380000 + (ram8 ? 0x600000 : 0) && len <= size,
         "a state has its RAM, VRAM and sound RAM");
   check(size - most >= CARDS / 2, "there is room for the memory cards");
   check(size - most <= LIMIT, "and little more");

   memset(a, 0x00, size);
   memset(b, 0xFF, size);
   check(serialize(a, size) && serialize(b, size), "a state is saved twice");
   check(!memcmp(a, b, size), "with the same bytes, whatever was there");

   /* Run-Ahead's: over the end of a longer state, a section that is not
    * this one's and would be read */
   context = RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
   memset(b, 0xFF, size);
   check(serialize(b, size), "a state for this instance is saved");
   check(!memcmp(b, a, 16), "as a state is");
   len = size;
   while (len && b[len - 1] == 0xFF)
      len--;
   check(size - len >= CARDS / 2, "the rest of the buffer is left alone");
   check(len > MARK && !count_not(b, len - MARK, len, 0),
         "behind the mark at which a load stops");
   if (size - len >= MARK)
      memcpy(b + len, "OCREM", 6);
   picture = 2166136261u;
   run();
   run();
   first = picture;
   check(unserialize(b, size), "it loads");
   picture = 2166136261u;
   run();
   run();
   again = picture;
   check(first == again && first != 2166136261u,
         "the frames after it are the same again");

   free(a);
   free(b);
   unload_game();
   deinit();
   remove(BIOS_PATH);
   printf("[state_size] %s: %lu for states of up to %lu bytes: %s\n",
         ram8 ? "8 MB" : "2 MB", (unsigned long)size, (unsigned long)most,
         fails ? "FAIL" : "OK");
   return fails ? 1 : 0;
}
