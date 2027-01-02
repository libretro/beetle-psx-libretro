/* Homebrew lane: what programs written against a real console rely on,
 * each case a PS-X EXE put together here and side-loaded.
 *
 *   vblank  a display range that ends below the field's last line (24..264,
 *           NTSC) still gives a VBlank every field, and the picture stays
 *           where it is
 *   last, last-field, last-pal
 *           a picture filled with a new colour every VBlank has one colour
 *           down to its last line, with a display range that ends late in
 *           the field (19..259), below it (24..264) and late in a PAL one
 *           (37..312)
 *   pal     a PAL picture on an NTSC console is shown
 *   fifo    words written on after a screen's fill, without asking whether
 *           the GPU is ready, are all drawn
 *   mdec    a block's data read by the processor right after its input; a
 *           quantiser scale of 0 takes the coefficients in plain order
 *   dots    timer 0 counts the whole dots of a line, at each width, the 368
 *           pixel one among them (nugget, tests/gpu/gpustat-mirror)
 *   skip    in 480i the lines not drawn are those of GPUSTAT bit 31, in
 *           VBlank and out of it (nugget, tests/gpu/dfe-480i)
 *   timer2  which sync modes stop timer 2, that clock bit 8 does not, and
 *           that the interrupt bit is set (nugget, tests/timers)
 *   timer0  its sync modes, by the processor's clock and by dots: it stops
 *           in the horizontal blank, which is all outside of the display's
 *           range, goes back to 0 at its end, counts only in it, or from the
 *           first one on (ps1-tests, timers)
 *   registers
 *           bits that the interrupt mask and SIO's mode do not have, one
 *           CD-ROM register in every byte of a wide read, and the block
 *           that MDEC is at (ps1-tests, cpu/io-access-bitwidth)
 *   stack, stack-offset
 *           a program whose header has no stack keeps the one there is, in
 *           RAM; one with a stack gets it with what is to be added to it,
 *           and the global pointer
 *
 * usage: homebrew_test <core> <case>
 * Runs in the current directory: it writes the EXE there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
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

#define OUT_AT   0x100000  /* RAM offset of what the program leaves */
#define EXE_TEXT 0x4000
#define DATA_AT  0x2000    /* the words to send, in the text */

/* --- the program ---------------------------------------------------- */

static uint8_t exe[0x800 + EXE_TEXT];
static unsigned at;
static unsigned data_words;

enum { ZERO = 0, V0 = 2, A0 = 4, A1 = 5, A2 = 6, T0 = 8, T1 = 9, S0 = 16 };

static void put32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static uint32_t rd32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void op(uint32_t w)
{
   put32(exe + 0x800 + at, w);
   at += 4;
}

static void op_i(unsigned code, unsigned rs, unsigned rt, int imm)
{
   op(((uint32_t)code << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF));
}

static void li(unsigned rt, uint32_t v)
{
   op_i(0x0F, 0, rt, (int)(v >> 16));       /* lui */
   op_i(0x0D, rt, rt, (int)(v & 0xFFFF));   /* ori */
}

#define LW(rt, off, rs)    op_i(0x23, rs, rt, off)
#define SW(rt, off, rs)    op_i(0x2B, rs, rt, off)
#define ADDIU(rt, rs, imm) op_i(0x09, rs, rt, imm)
#define ANDI(rt, rs, imm)  op_i(0x0C, rs, rt, imm)
#define NOP()              op(0)
#define BNE(rs, rt, to)    op_i(0x05, rs, rt, ((int)(to) - (int)at - 4) / 4)
#define BEQ(rs, rt, to)    op_i(0x04, rs, rt, ((int)(to) - (int)at - 4) / 4)

static void gp1(uint32_t v)
{
   li(T0, v);
   SW(T0, 0x1814, S0);
}

/* The next words of the data */
static void data(uint32_t v)
{
   put32(exe + 0x800 + DATA_AT + data_words++ * 4, v);
}

/* All of the data, in one go, to an I/O register */
static void send_data(int reg)
{
   unsigned loop;
   li(A0, 0x80010000u + DATA_AT);
   li(A1, 0x80010000u + DATA_AT + data_words * 4);
   loop = at;
   LW(T0, 0, A0);
   ADDIU(A0, A0, 4);
   SW(T0, reg, S0);
   BNE(A0, A1, loop);
   NOP();
}

/* Counts VBlanks at OUT_AT for good, from the interrupt's flag */
static void count_vblanks(void)
{
   unsigned loop;
   li(A2, 0x80000000u + OUT_AT);
   li(T1, 0);
   SW(ZERO, 0, A2);
   SW(ZERO, 0x1070, S0);
   loop = at;
   LW(T0, 0x1070, S0);
   NOP();
   ANDI(T0, T0, 1);
   BEQ(T0, ZERO, loop);
   NOP();
   SW(ZERO, 0x1070, S0);
   ADDIU(T1, T1, 1);
   SW(T1, 0, A2);
   BEQ(ZERO, ZERO, loop);
   NOP();
}

/* Fills the picture with another colour every VBlank */
static void fill_vblanks(void)
{
   unsigned loop, wait;
   li(T1, 0);
   SW(ZERO, 0x1070, S0);
   loop = at;
   wait = at;
   LW(T0, 0x1070, S0);
   NOP();
   ANDI(T0, T0, 1);
   BEQ(T0, ZERO, wait);
   NOP();
   SW(ZERO, 0x1070, S0);
   ADDIU(T1, T1, 8);
   ANDI(T1, T1, 0xF8);
   op_i(0x0F, 0, T0, 0x0240);               /* fill, blue 64: never black */
   op(((uint32_t)T0 << 21) | (T1 << 16) | (T0 << 11) | 0x25);
   SW(T0, 0x1810, S0);
   SW(ZERO, 0x1810, S0);
   li(T0, (288u << 16) | 320u);
   SW(T0, 0x1810, S0);
   BEQ(ZERO, ZERO, loop);
   NOP();
}

static void gp0(uint32_t v)
{
   li(T0, v);
   SW(T0, 0x1810, S0);
}

/* Until the GPU's status has a bit */
static void wait_stat(uint32_t bit)
{
   unsigned loop;
   li(T1, bit);
   loop = at;
   LW(T0, 0x1814, S0);
   NOP();
   op(((uint32_t)T0 << 21) | (T1 << 16) | (T0 << 11) | 0x24); /* and */
   BEQ(T0, ZERO, loop);
   NOP();
}

static void mark_end(int off)
{
   unsigned loop;
   li(T0, 0x600DDA7Au);
   SW(T0, off, A2);
   loop = at;
   BEQ(ZERO, ZERO, loop);
   NOP();
}

/* The dots of 64 lines at each width, at OUT_AT */
static const uint32_t dot_modes[5] = { 0x00, 0x01, 0x02, 0x03, 0x40 };

static void count_dots(void)
{
   unsigned i, loop;
   li(A2, 0x80000000u + OUT_AT);
   for (i = 0; i < 5; i++)
   {
      gp1(0x08000000u | dot_modes[i]);
      li(T0, 0x100);
      SW(T0, 0x1104, S0);
      SW(T0, 0x1114, S0);
      NOP();
      LW(A0, 0x1110, S0);
      loop = at;
      LW(T0, 0x1110, S0);
      NOP();
      BEQ(T0, A0, loop);
      NOP();
      LW(A1, 0x1100, S0);
      loop = at;
      LW(T0, 0x1110, S0);
      NOP();
      op(((uint32_t)T0 << 21) | (A0 << 16) | (T0 << 11) | 0x23); /* subu */
      ANDI(T0, T0, 0xFFFF);
      op_i(0x0B, T0, T0, 65);                                    /* sltiu */
      BNE(T0, ZERO, loop);
      NOP();
      LW(T1, 0x1100, S0);
      NOP();
      op(((uint32_t)T1 << 21) | (A1 << 16) | (T1 << 11) | 0x23);
      ANDI(T1, T1, 0xFFFF);
      SW(T1, (int)i * 4, A2);
   }
   mark_end(20);
}

/* Timer 2 in each mode: how far it gets, and the mode, at OUT_AT */
static const uint32_t timer2_modes[6] = { 0x000, 0x100, 0x001, 0x003, 0x005,
   0x007 };

static void count_timer2(void)
{
   unsigned i, loop;
   li(A2, 0x80000000u + OUT_AT);
   li(T0, 0xFFFF);
   SW(T0, 0x1128, S0);
   for (i = 0; i < 6; i++)
   {
      li(T0, timer2_modes[i]);
      SW(T0, 0x1124, S0);
      li(T0, 200);
      loop = at;
      ADDIU(T0, T0, -1);
      BNE(T0, ZERO, loop);
      NOP();
      LW(T0, 0x1120, S0);
      LW(T1, 0x1124, S0);
      SW(T0, (int)i * 8, A2);
      SW(T1, (int)i * 8 + 4, A2);
   }
   mark_end(48);
}

/* Timer 0 in each sync mode, for some lines: how far it gets, where it is
 * then, and the processor's clocks by timer 2, at OUT_AT */
static void count_timer0(void)
{
   unsigned i, loop, skip;
   li(A2, 0x80000000u + OUT_AT);
   li(T0, 0xFFFF);
   SW(T0, 0x1108, S0);
   SW(T0, 0x1128, S0);
   for (i = 0; i < 8; i++)
   {
      li(A1, 0);
      li(A0, 1500);
      li(T0, (i & 3) << 1 | 1 | (i & 4) << 6);
      SW(T0, 0x1104, S0);
      SW(ZERO, 0x1124, S0);
      loop = at;
      LW(T0, 0x1100, S0);
      NOP();
      ANDI(T0, T0, 0xFFFF);
      op(((uint32_t)A1 << 21) | (T0 << 16) | (T1 << 11) | 0x2B); /* sltu */
      skip = at + 16;
      BEQ(T1, ZERO, skip);
      ADDIU(A0, A0, -1);
      ADDIU(A1, T0, 0);
      NOP();
      BNE(A0, ZERO, loop);
      NOP();
      LW(T0, 0x1100, S0);
      LW(T1, 0x1120, S0);
      SW(A1, (int)i * 12, A2);
      SW(T0, (int)i * 12 + 4, A2);
      SW(T1, (int)i * 12 + 8, A2);
   }
   mark_end(96);
}

static void read_registers(void)
{
   li(A2, 0x80000000u + OUT_AT);
   li(T1, 0x12345678u);
   SW(ZERO, 0x1070, S0);
   op_i(0x29, S0, T1, 0x1074);               /* sh */
   op_i(0x25, S0, T0, 0x1074);               /* lhu */
   SW(ZERO, 0x1074, S0);
   SW(T0, 0, A2);
   op_i(0x29, S0, T1, 0x1058);
   op_i(0x25, S0, T0, 0x1058);
   NOP();
   SW(T0, 4, A2);
   op_i(0x24, S0, T0, 0x1800);               /* lbu */
   NOP();
   SW(T0, 8, A2);
   op_i(0x25, S0, T0, 0x1800);
   NOP();
   SW(T0, 12, A2);
   LW(T0, 0x1800, S0);
   NOP();
   SW(T0, 16, A2);
   li(T0, 0x80000000u);
   SW(T0, 0x1824, S0);
   LW(T0, 0x1824, S0);
   NOP();
   SW(T0, 20, A2);
   mark_end(24);
}

/* A rectangle of 2x16 drawn in SKIP_FIELDS fields, half of them in VBlank:
 * the status and what is then in VRAM, 17 words each at OUT_AT */
#define SKIP_FIELDS 16

static void draw_fields(void)
{
   unsigned i, loop;
   li(A2, 0x80000000u + OUT_AT);
   for (i = 0; i < SKIP_FIELDS; i++)
   {
      gp1(0x05000000u | ((i & 4) << 8));     /* from line 0 or 1 */
      SW(ZERO, 0x1070, S0);
      loop = at;
      LW(T0, 0x1070, S0);
      NOP();
      ANDI(T0, T0, 1);
      BEQ(T0, ZERO, loop);
      NOP();
      li(T0, i >= SKIP_FIELDS / 2 ? 40000 : 400);
      loop = at;
      ADDIU(T0, T0, -1);
      BNE(T0, ZERO, loop);
      NOP();
      wait_stat(1u << 26);
      gp0(0xE1000400u);
      gp0(0x60000000u);
      gp0((64u << 16) | 640u);
      gp0((16u << 16) | 2u);
      wait_stat(1u << 26);
      gp0(0xE1000000u);
      gp0(0x60FFFFFFu);
      gp0((64u << 16) | 640u);
      gp0((16u << 16) | 2u);
      wait_stat(1u << 26);
      LW(T0, 0x1814, S0);
      NOP();
      SW(T0, 0, A2);
      gp0(0xC0000000u);
      gp0((64u << 16) | 640u);
      gp0((16u << 16) | 2u);
      wait_stat(1u << 27);
      li(A0, 16);
      loop = at;
      LW(T0, 0x1810, S0);
      ADDIU(A2, A2, 4);
      SW(T0, 0, A2);
      ADDIU(A0, A0, -1);
      BNE(A0, ZERO, loop);
      NOP();
      ADDIU(A2, A2, 4);
   }
   mark_end(0);
}

static void display(uint32_t mode, unsigned top, unsigned bottom)
{
   gp1(0x00000000u);
   gp1(0x03000000u);
   gp1(0x08000000u | mode);
   gp1(0x06C60260u);
   gp1(0x07000000u | ((uint32_t)bottom << 10) | top);
   data(0xE1000400u);
   data(0xE3000000u);
   data(0xE4000000u | (255u << 10) | 319u);
   data(0xE5000000u);
}

/* A picture whose every pixel is its own: 32x32, in the middle */
static uint32_t pattern(unsigned x, unsigned y)
{
   return (((x & 31) << 10) | ((y & 31) << 5) | ((x ^ y) & 31) | 1u) & 0x7FFFu;
}

static void upload(unsigned x0, unsigned y0)
{
   unsigned x, y;
   data(0xA0000000u);
   data((y0 << 16) | x0);
   data((32u << 16) | 32u);
   for (y = 0; y < 32; y++)
      for (x = 0; x < 32; x += 2)
         data(pattern(x, y) | (pattern(x + 1, y) << 16));
}

static void build(const char *name)
{
   memset(exe, 0, sizeof(exe));
   memcpy(exe, "PS-X EXE", 8);
   put32(exe + 0x10, 0x80010000u);
   put32(exe + 0x18, 0x80010000u);
   put32(exe + 0x1C, EXE_TEXT);
   put32(exe + 0x30, 0x801FFFF0u);

   if (!strncmp(name, "stack", 5))
   {
      unsigned loop;
      const int offset = name[5] != 0;
      put32(exe + 0x14, 0x80023456u);
      put32(exe + 0x30, offset ? 0x801F0000u : 0);
      put32(exe + 0x34, offset ? 0x1230u : 0);
      li(A0, 0x80000000u + OUT_AT);
      SW(29, 0, A0);
      SW(28, 4, A0);
      li(T0, 0x600DDA7Au);
      SW(T0, 8, A0);
      loop = at;
      BEQ(ZERO, ZERO, loop);
      NOP();
      return;
   }
   op_i(0x0F, 0, S0, 0x1F80);
   if (!strcmp(name, "mdec"))
   {
      unsigned i, j, loop;
      data(0x40000001u);                     /* quantisers, all 1 */
      for (i = 0; i < 32; i++)
         data(0x01010101u);
      data(0x60000000u);                     /* the scale table */
      for (i = 0; i < 64; i += 2)
      {
         uint32_t w = 0;
         for (j = 0; j < 2; j++)
         {
            const unsigned k = i + j, u = k >> 3, x = k & 7;
            double v = cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0)
               * (u ? 32767.0 : 23170.0);
            w |= ((uint32_t)(int32_t)(v < 0 ? v - 0.5 : v + 0.5) & 0xFFFFu)
               << (16 * j);
         }
         data(w);
      }
      /* one 8-bit signed block, quantiser scale 0: DC 0, and the third
       * coefficient, which is a wave across in plain order and down in
       * zigzag */
      data(0x2C000002u);
      data(0x04640000u);                     /* 0; skip 1, 100 */
      data(0xFE00FE00u);
      gp1(0);                                /* (nothing else is on) */
      li(T0, 0x80000000u);
      SW(T0, 0x1824, S0);
      SW(ZERO, 0x1824, S0);
      send_data(0x1820);
      li(A0, 0x80000000u + OUT_AT);
      li(A1, 0x80000000u + OUT_AT + 64);
      loop = at;
      LW(T0, 0x1820, S0);
      ADDIU(A0, A0, 4);
      SW(T0, -4, A0);
      BNE(A0, A1, loop);
      NOP();
      li(T0, 0x600DDA7Au);
      SW(T0, 0, A0);
      loop = at;
      BEQ(ZERO, ZERO, loop);
      NOP();
      return;
   }
   if (!strncmp(name, "last", 4))
   {
      if (!strcmp(name, "last-pal"))
         display(0x09, 37, 312);
      else if (!strcmp(name, "last-field"))
         display(0x01, 24, 264);
      else
         display(0x01, 19, 259);
      send_data(0x1810);
      fill_vblanks();
      return;
   }
   if (!strcmp(name, "dots"))
   {
      gp1(0);
      count_dots();
      return;
   }
   if (!strcmp(name, "timer2"))
   {
      gp1(0);
      count_timer2();
      return;
   }
   if (!strcmp(name, "timer0"))
   {
      display(0x01, 16, 256);
      count_timer0();
      return;
   }
   if (!strcmp(name, "registers"))
   {
      read_registers();
      return;
   }
   if (!strcmp(name, "skip"))
   {
      display(0x27, 16, 256);
      send_data(0x1810);
      gp0(0xE4000000u | (511u << 10) | 1023u);
      draw_fields();
      return;
   }
   if (!strcmp(name, "pal"))
      display(0x09, 0x25, 0x125);
   else if (!strcmp(name, "fifo"))
      display(0x01, 16, 256);
   else
      display(0x01, 24, 264);
   data(0x02000000u);
   data(0);
   data((256u << 16) | 320u);
   upload(144, 100);
   send_data(0x1810);
   count_vblanks();
}

/* --- frontend ------------------------------------------------------- */

static uint16_t shot[2][512 * 512];
static bool crop_smart; /* the core's default */
static unsigned shot_w, shot_h, shot_at;
static enum retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_ERROR)
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static bool env_cb(unsigned cmd, void *d)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)d)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)d = ".";
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         format = *(const enum retro_pixel_format *)d;
         return true;
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)d;
         var->value = NULL;
         if (strstr(var->key, "_renderer") && !strstr(var->key, "software"))
            var->value = "software";
         else if (strstr(var->key, "crop_overscan") && crop_smart)
            var->value = "smart";
         return var->value != NULL;
      }
      default:
         return false;
   }
}

static void video_cb(const void *d, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;
   if (!d || w > 512 || h > 512)
      return;
   shot_w = w;
   shot_h = h;
   for (y = 0; y < h; y++)
   {
      const uint8_t *row = (const uint8_t *)d + y * pitch;
      for (x = 0; x < w; x++)
      {
         uint32_t v;
         if (format == RETRO_PIXEL_FORMAT_XRGB8888)
         {
            memcpy(&v, row + x * 4, 4);
            v = ((v >> 19) & 31) | (((v >> 11) & 31) << 5)
               | (((v >> 3) & 31) << 10);
         }
         else
         {
            uint16_t s;
            memcpy(&s, row + x * 2, 2);
            v = format == RETRO_PIXEL_FORMAT_RGB565
               ? (uint32_t)(((s >> 11) & 31) | (((s >> 6) & 31) << 5)
                     | ((s & 31) << 10))
               : (uint32_t)(((s >> 10) & 31) | (((s >> 5) & 31) << 5)
                     | ((s & 31) << 10));
         }
         shot[shot_at][y * 512 + x] = (uint16_t)v;
      }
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

/* Where the uploaded picture is on screen, whole; false if it is not */
static bool find_picture(const uint16_t *s, unsigned *px, unsigned *py)
{
   unsigned x, y, i;
   for (y = 0; y + 32 <= shot_h; y++)
      for (x = 0; x + 32 <= shot_w; x++)
      {
         for (i = 0; i < 1024; i++)
            if (s[(y + (i >> 5)) * 512 + x + (i & 31)]
                  != pattern(i & 31, i >> 5))
               break;
         if (i == 1024)
         {
            *px = x;
            *py = y;
            return true;
         }
      }
   return false;
}

/* The lines at the picture's end that are not in its first line's colour.
 * What a field has no line for is black. */
static unsigned odd_lines(const uint16_t *s)
{
   unsigned x, y, n = 0;
   for (y = 0; y < shot_h; y++)
   {
      for (x = 64; x < 256; x++)
         if (s[y * 512 + x] != s[64] || !s[64])
            break;
      if (x < 256)
         n++;
   }
   return n;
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
   const uint8_t *ram;
   const char *name;
   uint32_t before;
   unsigned x0 = 0, y0 = 0, x1 = 0, y1 = 0;
   FILE *f;
   int n;

   if (argc < 3)
   {
      fprintf(stderr, "usage: %s <core> <vblank|last|last-field|last-pal|pal|fifo|mdec|dots|skip|timer2|timer0|registers|stack|stack-offset>\n",
            argv[0]);
      return 2;
   }
   name = argv[2];
   crop_smart = !strncmp(name, "last", 4);
   build(name);
   if (at > DATA_AT || DATA_AT + data_words * 4 > EXE_TEXT
         || !(f = fopen("homebrew.exe", "wb")))
   {
      fprintf(stderr, "cannot write the program\n");
      return 2;
   }
   fwrite(exe, 1, sizeof(exe), f);
   fclose(f);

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
   info.path = "homebrew.exe";
   if (!load_game(&info)
         || !(ram = (const uint8_t *)memory_data(RETRO_MEMORY_SYSTEM_RAM)))
   {
      printf("FAIL homebrew %s: load failed\n", name);
      return 1;
   }

   for (n = 0; n < 60; n++)
      run();
   before  = rd32(ram + OUT_AT);
   shot_at = 1;
   for (n = 0; n < 60; n++)
      run();

   if (!strncmp(name, "last", 4))
   {
      /* 24..264 is 240 lines, of which a field of 263 has 239 */
      const unsigned missing = !strcmp(name, "last-field") ? 1 : 0;
      for (n = 0; n < 30; n++)
      {
         const uint16_t was = shot[1][64];
         run();
         if (odd_lines(shot[1]) != missing || shot[1][64] == was)
         {
            printf("FAIL homebrew %s: frame %d has %u lines of another"
                  " colour, of %u%s\n", name, n, odd_lines(shot[1]) - missing,
                  shot_h, shot[1][64] == was ? ", and is the one before" : "");
            return 1;
         }
      }
      printf("ok   homebrew %s: every picture has one colour, %u lines\n",
            name, shot_h - missing);
      return 0;
   }

   /* No unload: a lane that wedged the emulated CPU need not tear down */
   if (!strcmp(name, "mdec"))
   {
      const int8_t *px = (const int8_t *)ram + OUT_AT;
      if (rd32(ram + OUT_AT + 64) != 0x600DDA7Au)
      {
         printf("FAIL homebrew mdec: the program did not end\n");
         return 1;
      }
      for (n = 0; n < 64; n++)
         if (px[n] != px[n & 7] || px[n] != px[(n & 56) | (7 - (n & 7))])
            break;
      if (n < 64 || px[0] < 8 || px[3] > -8)
      {
         printf("FAIL homebrew mdec: row 0 %d %d %d %d, column 0 %d %d %d %d\n",
               px[0], px[1], px[2], px[3], px[0], px[8], px[16], px[24]);
         return 1;
      }
      printf("ok   homebrew mdec: read as it is decoded, in plain order\n");
      return 0;
   }

   if (!strncmp(name, "stack", 5))
   {
      const uint32_t sp = rd32(ram + OUT_AT), gp = rd32(ram + OUT_AT + 4);
      if (rd32(ram + OUT_AT + 8) != 0x600DDA7Au || gp != 0x80023456u
            || (name[5] ? sp != 0x801F1230u
                  : (sp & 3) || sp < 0x80010000u || sp > 0x80200000u))
      {
         printf("FAIL homebrew %s: the stack is at %08x, the global pointer"
               " %08x\n", name, (unsigned)sp, (unsigned)gp);
         return 1;
      }
      printf("ok   homebrew %s: at %08x\n", name, (unsigned)sp);
      return 0;
   }

   if (!strcmp(name, "dots"))
   {
      static const unsigned dots[5] = { 341, 426, 682, 853, 487 };
      if (rd32(ram + OUT_AT + 20) != 0x600DDA7Au)
      {
         printf("FAIL homebrew dots: the program did not end\n");
         return 1;
      }
      for (n = 0; n < 5; n++)
      {
         const unsigned got = (unsigned)rd32(ram + OUT_AT + n * 4);
         /* (when it is read is a few dots off) */
         if (got + 24 < dots[n] * 64 || got > dots[n] * 64 + 24)
         {
            printf("FAIL homebrew dots: mode %02x has %u in 64 lines, not"
                  " %u\n", (unsigned)dot_modes[n], got, dots[n] * 64);
            return 1;
         }
      }
      printf("ok   homebrew dots: whole ones in every line\n");
      return 0;
   }
   if (!strcmp(name, "timer0"))
   {
      if (rd32(ram + OUT_AT + 96) != 0x600DDA7Au)
      {
         printf("FAIL homebrew timer0: the program did not end\n");
         return 1;
      }
      for (n = 0; n < 8; n++)
      {
         /* 320 dots and 1629 clocks of a line's 426 and 2172 are shown.
          * (a dot is seen some after it came) */
         const bool dots      = n >= 4;
         const int32_t slack  = dots ? 30 : 24;
         const int32_t line   = dots ? 426 : 2172;
         const int32_t blank  = dots ? 106 : 543;
         const int32_t most   = (int32_t)rd32(ram + OUT_AT + n * 12);
         const int32_t last   = (int32_t)(rd32(ram + OUT_AT + n * 12 + 4) & 0xFFFF);
         const int32_t passed = (int32_t)((rd32(ram + OUT_AT + n * 12 + 8) & 0xFFFF)
               * (dots ? 426.5 / 2172.0 : 1.0));
         bool good;
         switch (n & 3)
         {
            case 0:  good = last > passed * 3 / 4 - blank
                        && last < passed * 3 / 4 + blank;           break;
            case 1:  good = most > line - slack && most < line + slack;   break;
            case 2:  good = most > blank - slack && most < blank + slack; break;
            default: good = last > passed - line - slack
                        && last <= passed + slack && last;          break;
         }
         if (!good || passed < line * 5)
         {
            printf("FAIL homebrew timer0: sync mode %d by %s is at %d of %d,"
                  " and was at %d\n", n & 3, dots ? "dots" : "clocks",
                  (int)last, (int)passed, (int)most);
            return 1;
         }
      }
      printf("ok   homebrew timer0: goes by the horizontal blank\n");
      return 0;
   }
   if (!strcmp(name, "registers"))
   {
      const uint32_t cd = rd32(ram + OUT_AT + 8);
      if (rd32(ram + OUT_AT + 24) != 0x600DDA7Au
            || rd32(ram + OUT_AT) != 0x678 || rd32(ram + OUT_AT + 4) != 0x78
            || rd32(ram + OUT_AT + 12) != cd * 0x101u
            || rd32(ram + OUT_AT + 16) != cd * 0x1010101u
            || (rd32(ram + OUT_AT + 20) >> 16 & 7) != 4)
      {
         printf("FAIL homebrew registers: %x %x %x %x %x %x\n",
               (unsigned)rd32(ram + OUT_AT), (unsigned)rd32(ram + OUT_AT + 4),
               (unsigned)cd, (unsigned)rd32(ram + OUT_AT + 12),
               (unsigned)rd32(ram + OUT_AT + 16),
               (unsigned)rd32(ram + OUT_AT + 20));
         return 1;
      }
      printf("ok   homebrew registers: as a console has them\n");
      return 0;
   }
   if (!strcmp(name, "timer2"))
   {
      if (rd32(ram + OUT_AT + 48) != 0x600DDA7Au)
      {
         printf("FAIL homebrew timer2: the program did not end\n");
         return 1;
      }
      for (n = 0; n < 6; n++)
      {
         const uint32_t sync = timer2_modes[n] & 7;
         const uint32_t got  = rd32(ram + OUT_AT + n * 8) & 0xFFFF;
         const uint32_t mode = rd32(ram + OUT_AT + n * 8 + 4) & 0x7FF;
         if ((got > 100) != (sync != 1 && sync != 7)
               || mode != (timer2_modes[n] | 0x400))
         {
            printf("FAIL homebrew timer2: mode %03x reads %03x, and gets to"
                  " %u\n", (unsigned)timer2_modes[n], (unsigned)mode,
                  (unsigned)got);
            return 1;
         }
      }
      printf("ok   homebrew timer2: stops in sync modes 0 and 3 alone\n");
      return 0;
   }
   if (!strcmp(name, "skip"))
   {
      unsigned seen = 0;
      if (rd32(ram + OUT_AT + SKIP_FIELDS * 68) != 0x600DDA7Au)
      {
         printf("FAIL homebrew skip: the program did not end\n");
         return 1;
      }
      for (n = 0; n < SKIP_FIELDS; n++)
      {
         const uint8_t *p    = ram + OUT_AT + n * 68;
         const unsigned bit  = (unsigned)(rd32(p) >> 31);
         unsigned y;
         seen |= (n < SKIP_FIELDS / 2 ? 1u : 4u) << bit;
         for (y = 0; y < 16; y++)
            if ((rd32(p + 4 + y * 4) != 0) != ((y & 1) != bit))
            {
               printf("FAIL homebrew skip: field %d, line %u is %08x with"
                     " bit 31 %u\n", n, y, (unsigned)rd32(p + 4 + y * 4),
                     bit);
               return 1;
            }
      }
      if (seen != 15)
      {
         printf("FAIL homebrew skip: bit 31 did not change (%x)\n", seen);
         return 1;
      }
      printf("ok   homebrew skip: the lines of bit 31\n");
      return 0;
   }

   before = rd32(ram + OUT_AT) - before;
   if (before < 59 || before > 61)
   {
      printf("FAIL homebrew %s: %u VBlanks in 60 frames\n", name,
            (unsigned)before);
      return 1;
   }
   if (!find_picture(shot[0], &x0, &y0) || !find_picture(shot[1], &x1, &y1))
   {
      printf("FAIL homebrew %s: the picture is not there\n", name);
      return 1;
   }
   if (x0 != x1 || y0 != y1)
   {
      printf("FAIL homebrew %s: the picture moved, %u,%u to %u,%u\n", name,
            x0, y0, x1, y1);
      return 1;
   }
   printf("ok   homebrew %s: %u VBlanks in 60 frames, picture at %u,%u of %ux%u\n",
         name, (unsigned)before, x1, y1, shot_w, shot_h);
   return 0;
}
