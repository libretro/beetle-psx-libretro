/* OpenBIOS boot lane: the core's built-in OpenBIOS (no BIOS file in the
 * system directory) runs a program, from a disc and side-loaded as a PS-X
 * EXE, with Skip BIOS on and off.
 *
 * The probe writes a magic word to RAM and then counts in the word after
 * it; the lane passes once the magic is there and the count still moves.
 * The core patches the Sony kernel at fixed addresses to skip its intro and
 * to side-load an EXE; those addresses mean nothing in OpenBIOS, so a patch
 * written there breaks it.
 *
 * usage: openbios_boot_test <core> <cd|exe> <skip|noskip>
 * Runs in the current directory: it writes the disc or EXE there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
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

#define PROBE_AT  0x100000  /* RAM offset of the magic; the count after it */
#define MAGIC     0x0B105C00u
#define FRAMES    1200
#define CHECK_AT  1100

#define SECTOR 2352

/* A Mode 2 Form 1 sector's error codes, which the core checks */
static uint32_t edc_table[256];
static uint8_t ecc_f[256];
static uint8_t ecc_b[256];

static void ecc_tables(void)
{
   unsigned i, j;
   for (i = 0; i < 256; i++)
   {
      uint32_t edc = i;
      unsigned f   = (i << 1) ^ ((i & 0x80) ? 0x11D : 0);
      for (j = 0; j < 8; j++)
         edc = (edc >> 1) ^ ((edc & 1) ? 0xD8018001u : 0);
      edc_table[i]  = edc;
      ecc_f[i]      = (uint8_t)f;
      ecc_b[i ^ f]  = (uint8_t)i;
   }
}

static void ecc_block(const uint8_t *src, unsigned major_count,
      unsigned minor_count, unsigned major_mult, unsigned minor_inc,
      uint8_t *dest)
{
   unsigned size = major_count * minor_count;
   unsigned major, minor;
   for (major = 0; major < major_count; major++)
   {
      unsigned index = (major >> 1) * major_mult + (major & 1);
      uint8_t a      = 0;
      uint8_t b      = 0;
      for (minor = 0; minor < minor_count; minor++)
      {
         uint8_t t = src[index];
         index    += minor_inc;
         if (index >= size)
            index -= size;
         a ^= t;
         b ^= t;
         a  = ecc_f[a];
      }
      a                         = ecc_b[ecc_f[a] ^ b];
      dest[major]               = a;
      dest[major + major_count] = a ^ b;
   }
}

static void put_sector(FILE *f, unsigned lba, const uint8_t *data)
{
   static uint8_t raw[SECTOR];
   uint8_t address[4];
   uint32_t edc = 0;
   unsigned a   = lba + 150;
   unsigned i;

   if (!edc_table[1])
      ecc_tables();
   memset(raw, 0, sizeof(raw));
   memset(raw + 1, 0xFF, 10);
   raw[12] = (uint8_t)(((a / 75 / 60) / 10) << 4 | ((a / 75 / 60) % 10));
   raw[13] = (uint8_t)((((a / 75) % 60) / 10) << 4 | (((a / 75) % 60) % 10));
   raw[14] = (uint8_t)(((a % 75) / 10) << 4 | ((a % 75) % 10));
   raw[15] = 2;
   if (data)
      memcpy(raw + 24, data, 2048);
   for (i = 16; i < 2072; i++)
      edc = (edc >> 8) ^ edc_table[(edc ^ raw[i]) & 0xFF];
   raw[2072] = (uint8_t)edc;
   raw[2073] = (uint8_t)(edc >> 8);
   raw[2074] = (uint8_t)(edc >> 16);
   raw[2075] = (uint8_t)(edc >> 24);
   /* Mode 2's parity is worked out with the address clear */
   memcpy(address, raw + 12, 4);
   memset(raw + 12, 0, 4);
   ecc_block(raw + 12, 86, 24, 2, 86, raw + 2076);
   ecc_block(raw + 12, 52, 43, 86, 88, raw + 2248);
   memcpy(raw + 12, address, 4);
   fwrite(raw, 1, SECTOR, f);
}

static void dir_record(uint8_t *d, const char *name, unsigned name_len,
      unsigned lba, unsigned size, int dir)
{
   unsigned len = 33 + name_len + !(name_len & 1);
   memset(d, 0, len);
   d[0]  = (uint8_t)len;
   d[2]  = (uint8_t)lba;
   d[9]  = (uint8_t)lba;
   d[10] = (uint8_t)size;
   d[11] = (uint8_t)(size >> 8);
   d[16] = (uint8_t)(size >> 8);
   d[17] = (uint8_t)size;
   d[25] = dir ? 2 : 0;
   d[28] = 1;
   d[31] = 1;
   d[32] = (uint8_t)name_len;
   memcpy(d + 33, name, name_len);
}


/* The probe: a byte sent to the pad port right after a reset of it, and a
 * wait for the one that comes back; GPU_cw(0), as a game's graphics setup
 * does; then timer 1 set by the BIOS to interrupt every 312 lines and its mode at
 * 0x80100008, then magic at 0x80100000 and a count at 0x80100004 forever.
 * GPU_cw waits for the GPU DMA channel: a transfer the boot left pending
 * stops it. */
static const uint32_t probe_code[] = {
   0x3C0B1F80u,   /* lui   t3,0x1F80 */
   0x24090040u,   /* li    t1,0x40 (reset) */
   0xA569104Au,   /* sh    t1,0x104A(t3) */
   0x2409000Du,   /* li    t1,0x0D */
   0xA5691048u,   /* sh    t1,0x1048(t3) */
   0x24090088u,   /* li    t1,0x88 */
   0xA569104Eu,   /* sh    t1,0x104E(t3) */
   0x24090003u,   /* li    t1,3 (TXEN, DTR) */
   0xA569104Au,   /* sh    t1,0x104A(t3) */
   0xA1691040u,   /* sb    t1,0x1040(t3) */
   0x8D691044u,   /* lw    t1,0x1044(t3) */
   0x00000000u,
   0x31290002u,   /* andi  t1,t1,2 (a byte is in) */
   0x1120FFFCu,   /* beqz  t1, the lw */
   0x00000000u,
   0xA560104Au,   /* sh    zero,0x104A(t3) */
   0x00002025u,   /* move  a0,zero */
   0x240A00A0u,   /* li    t2,0xA0 */
   0x0140F809u,   /* jalr  t2 */
   0x24090049u,   /* li    t1,0x49 (GPU_cw) */
   0x3C04F200u,   /* lui   a0,0xF200 */
   0x34840001u,   /* ori   a0,a0,1 (timer 1) */
   0x24050138u,   /* li    a1,312 */
   0x24061000u,   /* li    a2,0x1000 (interrupts; not the system clock) */
   0x240A00B0u,   /* li    t2,0xB0 */
   0x0140F809u,   /* jalr  t2 */
   0x24090002u,   /* li    t1,2 (SetRCnt) */
   0x3C0B1F80u,   /* lui   t3,0x1F80 */
   0x8D6C1114u,   /* lw    t4,0x1114(t3) */
   0x3C088010u,   /* lui   t0,0x8010 */
   0xAD0C0008u,   /* sw    t4,8(t0) */
   0x3C090B10u,   /* lui   t1,0x0B10 */
   0x35295C00u,   /* ori   t1,t1,0x5C00 */
   0xAD090000u,   /* sw    t1,0(t0) */
   0x8D0A0004u,   /* lw    t2,4(t0) */
   0x00000000u,
   0x254A0001u,   /* addiu t2,t2,1 */
   0xAD0A0004u,   /* sw    t2,4(t0) */
   0x1000FFFBu,   /* b     the lw */
   0x00000000u
};

static uint8_t exe_image[0x1000];

static void put32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static void build_exe(void)
{
   unsigned i;
   memset(exe_image, 0, sizeof(exe_image));
   memcpy(exe_image, "PS-X EXE", 8);
   put32(exe_image + 0x10, 0x80010000u);
   put32(exe_image + 0x18, 0x80010000u);
   put32(exe_image + 0x1C, 0x800u);
   put32(exe_image + 0x30, 0x801FFFF0u);
   for (i = 0; i < sizeof(probe_code) / sizeof(probe_code[0]); i++)
      put32(exe_image + 0x800 + i * 4, probe_code[i]);
}

static int write_exe(const char *path)
{
   FILE *f = fopen(path, "wb");
   if (!f)
      return 0;
   fwrite(exe_image, 1, sizeof(exe_image), f);
   return fclose(f) == 0;
}

/* A disc whose SYSTEM.CNF boots the probe; its name is a serial, as the
 * core takes a disc for a PlayStation one by its BOOT line */
static int write_disc(const char *base)
{
   static uint8_t s[2048];
   static const char cnf[] =
      "BOOT = cdrom:\\SLUS_999.99;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n";
   char path[64];
   FILE *f;
   unsigned i;

   sprintf(path, "%s.cue", base);
   if (!(f = fopen(path, "wb")))
      return 0;
   fprintf(f, "FILE \"%s.bin\" BINARY\n  TRACK 01 MODE2/2352\n"
         "    INDEX 01 00:00:00\n", base);
   fclose(f);

   sprintf(path, "%s.bin", base);
   if (!(f = fopen(path, "wb")))
      return 0;
   for (i = 0; i < 16; i++)
      put_sector(f, i, NULL);
   memset(s, 0, sizeof(s));
   s[0] = 1;
   memcpy(s + 1, "CD001", 5);
   s[6] = 1;
   s[80] = s[87] = 200;                    /* volume space size */
   s[120] = s[123] = 1;                    /* volume set size */
   s[124] = s[127] = 1;                    /* volume sequence number */
   s[129] = s[130] = 8;                    /* logical block size 2048 */
   s[132] = s[139] = 10;                   /* path table size */
   s[140] = 22;                            /* L path table at 22 */
   dir_record(s + 156, "\0", 1, 18, 2048, 1);
   put_sector(f, 16, s);
   memset(s, 0, sizeof(s));
   s[0] = 0xFF;
   memcpy(s + 1, "CD001", 5);
   s[6] = 1;
   put_sector(f, 17, s);
   /* the root: itself, its parent, the probe at 20, SYSTEM.CNF at 19 */
   memset(s, 0, sizeof(s));
   dir_record(s, "\0", 1, 18, 2048, 1);
   dir_record(s + 34, "\1", 1, 18, 2048, 1);
   dir_record(s + 68, "SLUS_999.99;1", 13, 20, sizeof(exe_image), 0);
   dir_record(s + 114, "SYSTEM.CNF;1", 12, 19, (unsigned)strlen(cnf), 0);
   put_sector(f, 18, s);
   memset(s, 0, sizeof(s));
   memcpy(s, cnf, strlen(cnf));
   put_sector(f, 19, s);
   put_sector(f, 20, exe_image);
   put_sector(f, 21, exe_image + 2048);
   /* the path table, which OpenBIOS finds files by: the root alone */
   memset(s, 0, sizeof(s));
   s[0] = 1;
   s[2] = 18;
   s[6] = 1;
   put_sector(f, 22, s);
   for (i = 23; i < 200; i++)
      put_sector(f, i, NULL);
   return fclose(f) == 0;
}

/* --- frontend ------------------------------------------------------- */

static int skip;

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_ERROR && !getenv("OPENBIOS_DEBUG"))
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
   if (!strcmp(key, "skip_bios"))
      return skip ? "enabled" : "disabled";
   if (!strcmp(key, "override_bios"))
      return "disabled";
   if (!strcmp(key, "renderer"))
      return "software";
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

static void video_cb(const void *d, unsigned w, unsigned h, size_t p)
{
   (void)d; (void)w; (void)h; (void)p;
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

#define SYM(name, var) \
   do { core_proc p_ = CORE_SYM(core, name); \
      if (!p_) { fprintf(stderr, "missing %s\n", name); return 2; } \
      memcpy(&(var), &p_, sizeof(var)); } while (0)

static uint32_t rd32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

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
   const uint8_t *ram;
   const char *content;
   uint32_t count_at_check = 0;
   int n, seen = -1, cd;

   if (argc < 4)
   {
      fprintf(stderr, "usage: %s <core> <cd|exe> <skip|noskip>\n", argv[0]);
      return 2;
   }
   cd   = !strcmp(argv[2], "cd");
   skip = !strcmp(argv[3], "skip");
   build_exe();
   if (cd ? !write_disc("probe") : !write_exe("probe.exe"))
   {
      fprintf(stderr, "cannot write the content\n");
      return 2;
   }
   content = cd ? "probe.cue" : "probe.exe";

   if (!(core = CORE_OPEN(argv[1])))
   {
      fprintf(stderr, "cannot open %s\n", argv[1]);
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
   set_video(video_cb);
   set_poll(input_poll_cb);
   set_state(input_state_cb);
   set_audio(audio_cb);
   set_batch(audio_batch_cb);
   init();

   memset(&info, 0, sizeof(info));
   info.path = content;
   if (!load_game(&info))
   {
      fprintf(stderr, "openbios %s %s: load failed\n", argv[2], argv[3]);
      return 1;
   }
   ram = (const uint8_t *)memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      fprintf(stderr, "no system RAM\n");
      return 2;
   }

   for (n = 0; n < FRAMES; n++)
   {
      run();
      if (seen < 0 && rd32(ram + PROBE_AT) == MAGIC)
         seen = n;
      if (n == CHECK_AT)
         count_at_check = rd32(ram + PROBE_AT + 4);
   }

   /* No unload: a lane that wedged the emulated CPU need not tear down */
   if (seen < 0 || rd32(ram + PROBE_AT + 4) == count_at_check)
   {
      printf("FAIL openbios %s %s: probe %s\n", argv[2], argv[3],
            seen < 0 ? "never ran" : "stopped");
      return 1;
   }
   if ((rd32(ram + PROBE_AT + 8) & 0x3FF) != 0x158)
   {
      printf("FAIL openbios %s %s: timer 1's mode is %03x, not 158\n",
            argv[2], argv[3], (unsigned)(rd32(ram + PROBE_AT + 8) & 0x3FF));
      return 1;
   }
   printf("ok   openbios %s %s: probe running from frame %d\n",
         argv[2], argv[3], seen);
   return 0;
}
