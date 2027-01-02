/* lightrec_host: headless libretro frontend for the lightrec regression
 * lane.
 *
 * Loads the software core, runs the EXE built by gen_exe.py for a number
 * of frames with the chosen CPU mode, then reads the program's running
 * sum and iteration count straight out of system RAM and checks the sum
 * against the same arithmetic done here. The program patches its own
 * code every iteration, so every path of the threaded compiler (pending
 * requests cancelled, in-flight compilations discarded, covered blocks
 * retired, deferred frees) is exercised on real content, and a wrong
 * sum is a wrong instruction executed.
 *
 * Usage: lightrec_host <core.so> <content.exe> <frames> [cpu_mode] [expected_iterations] [nosum]
 *   cpu_mode: execute (default), run_interpreter, disabled
 *   expected_iterations: when given, the iteration count read from RAM
 *     must match exactly - the emulated timing is part of the contract
 *   nosum: skip the sum check (content that does not keep a sum)
 *   sum=N: the value at the result address must equal N exactly
 *   selfcheck: the program checks itself; the word after the iteration
 *     count must stay 0 (no sum check)
 *   LRHOST_VARS: semicolon list of key=value core option overrides.
 *   LRHOST_SET: semicolon list of key=value@frame: the option changes
 *     before that frame, as a frontend's menu changes it.
 *   LRHOST_DISC: a cue sheet to load in the EXE's place; what the EXE has
 *     goes to its address in RAM before the first frame, for a BIOS that
 *     jumps there (gen_patch_disc.py makes both).
 *   LRHOST_SYS: the system directory.
 *   LRHOST_AHEAD: after each frame this many more, from a state that is then
 *     gone back to, as a frontend that runs ahead does.
 *   LRHOST_CONTEXT: what those states are said to be for (the number of a
 *     RETRO_SAVESTATE_CONTEXT); run-ahead in this instance if not given.
 *   LRHOST_SECOND: a copy of the core, which runs the frames ahead from the
 *     first one's states, and whose program must find no error either.
 *   LRHOST_PICTURE: the last picture's hash, in hex, which it must have.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <dlfcn.h>
#include "libretro.h"

#define N_FUNCS 256
#define RESULT_OFFSET 0xF0000

static char *var_keys[512]; static char *var_vals[512]; static int n_vars;
/* An option's name without the core's: beetle_psx_, or beetle_psx_hw_ with
 * the hardware renderers */
static const char *var_name(const char *k)
{
   if (strncmp(k, "beetle_psx_", 11))
      return k;
   return k + (strncmp(k + 11, "hw_", 3) ? 11 : 14);
}
static void add_var(const char *k, const char *v)
{ if (n_vars < 512) { var_keys[n_vars] = strdup(var_name(k)); var_vals[n_vars] = strdup(v); n_vars++; } }
static const char *find_var(const char *k)
{ int i; k = var_name(k); for (i = 0; i < n_vars; i++) if (!strcmp(var_keys[i], k)) return var_vals[i]; return NULL; }
static void set_var(const char *k, const char *v)
{
   int i;
   k = var_name(k);
   for (i = 0; i < n_vars; i++)
      if (!strcmp(var_keys[i], k)) { free(var_vals[i]); var_vals[i] = strdup(v); return; }
   add_var(k, v);
}
static int vars_updated;
static int ahead;
static int context = RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;

/* LRHOST_SET entries whose frame has come */
static void apply_sets(unsigned frame)
{
   const char *sets = getenv("LRHOST_SET");
   char buf[1024], *tok, *eq, *at;
   if (!sets)
      return;
   snprintf(buf, sizeof(buf), "%s", sets);
   for (tok = strtok(buf, ";"); tok; tok = strtok(NULL, ";"))
   {
      eq = strchr(tok, '=');
      at = strrchr(tok, '@');
      if (!eq || !at || at < eq || (unsigned)atoi(at + 1) != frame)
         continue;
      *eq = 0; *at = 0;
      set_var(tok, eq + 1);
      vars_updated = 1;
   }
}

static char sysdir[512] = "/tmp/lrhost_sys";
static char savedir[512] = "/tmp/lrhost_save";

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_INFO) return;
   va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

static int pixels_32;

static bool env_cb(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_cb; return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
         *(const char **)data = sysdir; return true;
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = savedir; return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         pixels_32 = *(const enum retro_pixel_format *)data
            == RETRO_PIXEL_FORMAT_XRGB8888;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (!ahead)
            return false;
         if (data)
            *(int *)data = context;
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true; return true;
      case RETRO_ENVIRONMENT_SET_VARIABLES:
      {
         const struct retro_variable *v = (const struct retro_variable *)data;
         for (; v && v->key; v++)
         {
            const char *semi = strchr(v->value, ';');
            if (semi && !find_var(v->key))
            {
               char buf[256]; const char *p = semi + 1; size_t n = 0;
               while (*p == ' ') p++;
               while (p[n] && p[n] != '|' && n < sizeof(buf) - 1) n++;
               memcpy(buf, p, n); buf[n] = 0;
               add_var(v->key, buf);
            }
         }
         return true;
      }
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
      {
         const struct retro_core_options_v2 *o2 =
            (cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL)
            ? ((const struct retro_core_options_v2_intl *)data)->us
            : (const struct retro_core_options_v2 *)data;
         const struct retro_core_option_v2_definition *d;
         if (!o2) return true;
         for (d = o2->definitions; d && d->key; d++)
            if (d->default_value && !find_var(d->key))
               add_var(d->key, d->default_value);
         return true;
      }
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         const char *v = find_var(var->key);
         var->value = v;
         return v != NULL;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = vars_updated; vars_updated = 0; return true;
      default:
         return false;
   }
}

/* The EXE's program into the console's RAM */
static int put_exe(const char *path, uint8_t *ram)
{
   uint32_t address, size;
   uint8_t header[2048];
   int ok = 0;
   FILE *f = fopen(path, "rb");
   if (!f)
      return 0;
   if (fread(header, 1, sizeof(header), f) == sizeof(header))
   {
      memcpy(&address, header + 0x18, 4);
      memcpy(&size, header + 0x1C, 4);
      address &= 0x1FFFFF;
      ok = size <= 0x200000 - address
         && fread(ram + address, 1, size, f) == size;
   }
   fclose(f);
   return ok;
}

/* Every picture has a size a console's can have */
static unsigned bad_frames;
/* The last one is hashed */
static int      hash_now;
static uint32_t picture = 2166136261u;
static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;
   if (!w || !h || w > 16384 || h > 16384)
   {
      bad_frames++;
      return;
   }
   if (!hash_now || !data)
      return;
   for (y = 0; y < h; y++)
   {
      const uint8_t *row = (const uint8_t *)data + y * pitch;
      for (x = 0; x < w; x++)
         picture = (picture ^ (pixels_32
                  ? ((const uint32_t *)row)[x] & 0xFFFFFFu
                  : ((const uint16_t *)row)[x])) * 16777619u;
   }
}
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{ (void)p; (void)d; (void)i; (void)id; return 0; }
static size_t audio_batch_cb(const int16_t *data, size_t frames) { (void)data; return frames; }
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }

/* Mirror of gen_exe.py: after iteration i the function i % N is set to
 * add 2 on even rounds and 1 on odd ones; each iteration also adds
 * 15+14+...+0 from the inner loop. */
static uint32_t expected_sum(uint32_t iterations)
{
   uint8_t imm[N_FUNCS];
   uint32_t sum = 0, i, f, idx = 0, parity = 0;

   for (f = 0; f < N_FUNCS; f++) imm[f] = 1;

   for (i = 0; i < iterations; i++)
   {
      for (f = 0; f < N_FUNCS; f++) sum += imm[f];
      imm[idx] = 2 - parity;
      if (++idx == N_FUNCS) { idx = 0; parity ^= 1; }
      sum += 120;
   }
   return sum;
}

/* A core from its file to its first frame, or NULL */
static void *second_core(const char *path, const char *content,
      const char *disc)
{
   struct retro_game_info info;
   struct retro_system_av_info av;
   void *core = dlopen(path, RTLD_NOW | RTLD_LOCAL);
   if (!core)
      return NULL;
   ((void (*)(retro_environment_t))dlsym(core, "retro_set_environment"))(env_cb);
   ((void (*)(void))dlsym(core, "retro_init"))();
   ((void (*)(retro_video_refresh_t))dlsym(core, "retro_set_video_refresh"))(video_cb);
   ((void (*)(retro_input_poll_t))dlsym(core, "retro_set_input_poll"))(input_poll_cb);
   ((void (*)(retro_input_state_t))dlsym(core, "retro_set_input_state"))(input_state_cb);
   ((void (*)(retro_audio_sample_t))dlsym(core, "retro_set_audio_sample"))(audio_cb);
   ((void (*)(retro_audio_sample_batch_t))dlsym(core, "retro_set_audio_sample_batch"))(audio_batch_cb);
   memset(&info, 0, sizeof(info));
   info.path = disc ? disc : content;
   if (!((bool (*)(const struct retro_game_info *))dlsym(core, "retro_load_game"))(&info))
      return NULL;
   ((void (*)(struct retro_system_av_info *))dlsym(core, "retro_get_system_av_info"))(&av);
   return core;
}

static bool run_ahead(void *core, void (*run)(void), void *second)
{
   size_t (*size)(void) = dlsym(core, "retro_serialize_size");
   bool (*save)(void *, size_t) = dlsym(core, "retro_serialize");
   bool (*load)(const void *, size_t) = dlsym(core, "retro_unserialize");
   static void *state;
   static size_t room;
   size_t now = size();
   int n;
   if (second)
   {
      load = dlsym(second, "retro_unserialize");
      run  = dlsym(second, "retro_run");
   }
   if (now > room)
   {
      free(state);
      state = malloc(room = now);
   }
   if (!state || !save(state, now))
      return false;
   if (second)
   {
      void *(*memory)(unsigned) = dlsym(second, "retro_get_memory_data");
      uint32_t error;
      if (!load(state, now))
         return false;
      for (n = 0; n < ahead; n++)
         run();
      memcpy(&error, (uint8_t *)memory(RETRO_MEMORY_SYSTEM_RAM)
            + RESULT_OFFSET + 8, 4);
      return !error;
   }
   for (n = 0; n < ahead; n++)
      run();
   return load(state, now);
}

int main(int argc, char **argv)
{
   const char *core_path, *content, *mode = "execute";
   const char *disc = getenv("LRHOST_DISC");
   void *core, *second = NULL;
   unsigned frames, i;
   const uint8_t *ram;
   uint32_t sum, count, want, error = 0;
   uint32_t detail[2] = { 0, 0 };
   long expected_iterations = -1;
   int check_sum = 1, self_check = 0;
   int exact_sum = 0;
   unsigned long exact_sum_value = 0;

   if (argc < 4)
   {
      fprintf(stderr, "usage: %s <core.so> <content.exe> <frames> [execute|run_interpreter|disabled]\n", argv[0]);
      return 2;
   }
   core_path = argv[1]; content = argv[2]; frames = (unsigned)atoi(argv[3]);
   if (argc > 4) mode = argv[4];
   if (argc > 5 && argv[5][0]) expected_iterations = atol(argv[5]);
   if (argc > 6 && !strcmp(argv[6], "nosum")) check_sum = 0;
   if (argc > 6 && !strcmp(argv[6], "selfcheck")) { check_sum = 0; self_check = 1; }
   if (argc > 6 && !strncmp(argv[6], "sum=", 4))
   {
      check_sum = 0;
      exact_sum = 1;
      exact_sum_value = strtoul(argv[6] + 4, NULL, 10);
   }

   if (getenv("LRHOST_AHEAD"))
      ahead = atoi(getenv("LRHOST_AHEAD"));
   if (getenv("LRHOST_SYS"))
      snprintf(sysdir, sizeof(sysdir), "%s", getenv("LRHOST_SYS"));
   add_var("beetle_psx_cpu_dynarec", mode);
   add_var("beetle_psx_skip_bios", "enabled");
   {
      const char *vars = getenv("LRHOST_VARS");
      if (vars)
      {
         char *dup = strdup(vars), *tok, *save = NULL;
         for (tok = strtok_r(dup, ";", &save); tok; tok = strtok_r(NULL, ";", &save))
         {
            char *eq = strchr(tok, '=');
            if (eq) { *eq = 0; add_var(tok, eq + 1); }
         }
         free(dup);
      }
   }

   core = dlopen(core_path, RTLD_NOW | RTLD_LOCAL);
   if (!core) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 2; }

#define SYM(name) name##_fn = dlsym(core, #name); if (!name##_fn) { fprintf(stderr, "missing %s\n", #name); return 2; }
   {
      void (*retro_set_environment_fn)(retro_environment_t); SYM(retro_set_environment);
      retro_set_environment_fn(env_cb);
   }
   { void (*retro_init_fn)(void); SYM(retro_init); retro_init_fn(); }
   { void (*f)(retro_video_refresh_t) = dlsym(core, "retro_set_video_refresh"); f(video_cb); }
   { void (*f)(retro_input_poll_t) = dlsym(core, "retro_set_input_poll"); f(input_poll_cb); }
   { void (*f)(retro_input_state_t) = dlsym(core, "retro_set_input_state"); f(input_state_cb); }
   { void (*f)(retro_audio_sample_t) = dlsym(core, "retro_set_audio_sample"); f(audio_cb); }
   { void (*f)(retro_audio_sample_batch_t) = dlsym(core, "retro_set_audio_sample_batch"); f(audio_batch_cb); }

   {
      struct retro_game_info info;
      bool (*retro_load_game_fn)(const struct retro_game_info *); SYM(retro_load_game);
      memset(&info, 0, sizeof(info));
      info.path = disc ? disc : content;
      if (!retro_load_game_fn(&info))
      { fprintf(stderr, "[lrhost] retro_load_game failed\n"); return 3; }
   }
   {
      struct retro_system_av_info av;
      void (*f)(struct retro_system_av_info *) = dlsym(core, "retro_get_system_av_info");
      f(&av);
   }

   {
      void (*retro_run_fn)(void);
      void *(*retro_get_memory_data_fn)(unsigned);
      SYM(retro_run);
      SYM(retro_get_memory_data);

      if (disc && !put_exe(content,
               (uint8_t *)retro_get_memory_data_fn(RETRO_MEMORY_SYSTEM_RAM)))
      { fprintf(stderr, "[lrhost] no program in %s\n", content); return 3; }

      if (getenv("LRHOST_CONTEXT"))
         context = atoi(getenv("LRHOST_CONTEXT"));
      if (getenv("LRHOST_SECOND")
            && !(second = second_core(getenv("LRHOST_SECOND"), content, disc)))
      { fprintf(stderr, "[lrhost] no second core\n"); return 3; }

      for (i = 0; i < frames; i++)
      {
         apply_sets(i);
         hash_now = i + 1 == frames;
         retro_run_fn();
         hash_now = 0;
         if (ahead && !run_ahead(core, retro_run_fn, second))
         { fprintf(stderr, "[lrhost] FAIL: a state at frame %u\n", i); return 1; }
      }

      ram = retro_get_memory_data_fn(RETRO_MEMORY_SYSTEM_RAM);
      if (!ram) { fprintf(stderr, "[lrhost] no system RAM\n"); return 3; }

      memcpy(&sum, ram + RESULT_OFFSET, 4);
      memcpy(&count, ram + RESULT_OFFSET + 4, 4);
      memcpy(&error, ram + RESULT_OFFSET + 8, 4);
      memcpy(&detail, ram + RESULT_OFFSET + 12, 8);
      want = exact_sum ? (uint32_t)exact_sum_value : expected_sum(count);

      fprintf(stderr, "[lrhost] mode=%s frames=%u iterations=%u sum=%u expected=%u picture=%08x\n",
              mode, frames, count, sum, want, picture);
   }

   if (second)
   {
      ((void (*)(void))dlsym(second, "retro_unload_game"))();
      ((void (*)(void))dlsym(second, "retro_deinit"))();
      dlclose(second);
   }
   { void (*f)(void) = dlsym(core, "retro_unload_game"); if (f) f(); }
   { void (*f)(void) = dlsym(core, "retro_deinit"); if (f) f(); }
   dlclose(core);

   if (self_check && error)
   {
      fprintf(stderr, "[lrhost] FAIL: the program's own check failed after %u iterations (words %08x %08x)\n",
              count, detail[0], detail[1]);
      return 1;
   }
   if (bad_frames)
   { fprintf(stderr, "[lrhost] FAIL: %u frames without a picture's size\n", bad_frames); return 1; }
   if (getenv("LRHOST_PICTURE")
         && picture != (uint32_t)strtoul(getenv("LRHOST_PICTURE"), NULL, 16))
   { fprintf(stderr, "[lrhost] FAIL: expected picture %s\n", getenv("LRHOST_PICTURE")); return 1; }
   if (count < 10)
   { fprintf(stderr, "[lrhost] FAIL: program barely ran (%u iterations)\n", count); return 1; }
   if (check_sum && sum != want)
   { fprintf(stderr, "[lrhost] FAIL: sum mismatch\n"); return 1; }
   if (exact_sum && sum != (uint32_t)exact_sum_value)
   { fprintf(stderr, "[lrhost] FAIL: expected sum %lu\n", exact_sum_value); return 1; }
   if (expected_iterations >= 0 && count != (uint32_t)expected_iterations)
   { fprintf(stderr, "[lrhost] FAIL: expected %ld iterations (timing changed)\n", expected_iterations); return 1; }

   fprintf(stderr, "[lrhost] OK\n");
   return 0;
}
