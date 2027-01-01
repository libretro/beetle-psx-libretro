/* Run the real GTE and consume its PGXP vertex through a command buffer. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include "../../mednafen/psx/gte.h"
#include "../../mednafen/psx/psx_mem.h"
#include "../../patch_manager/patch_manager.h"
#include "../../patch_manager/toca/projection.h"
#include "../../pgxp/pgxp_gpu.h"
#include "../../pgxp/pgxp_gte.h"
#include "../../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
#include "../../pgxp/pgxp_value.h"

retro_log_printf_t log_cb;
bool psx_gte_overclock;
uint8_t widescreen_hack;
uint8_t widescreen_hack_aspect_ratio_setting;

int MDFNSS_StateAction(void *st, int load, int data_only,
      SFORMAT *sf, const char *name)
{
   abort();
}

static OGLVertex project(uint32_t op, uint32_t mode, uint32_t *word)
{
   OGLVertex vertex = {0};
   unsigned i;

   GTE_Power();
   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION | mode);
   GTE_WriteCR(0, 2048);
   GTE_WriteCR(2, 2048);
   GTE_WriteCR(4, 4096);
   GTE_WriteCR(26, 320);
   for (i = 0; i < 6; i += 2)
   {
      GTE_WriteDR(i, 0xfffd0003u);
      GTE_WriteDR(i + 1, 256);
   }

   GTE_Instruction((1u << 19) | op);
   *word = GTE_ReadDR(14);
   PGXP_GTE_SWC2(14u << 16, *word, 0x10000);
   PGXP_WriteCB(ReadMem(0x10000), 0);
   PGXP_GetVertex(0, word, &vertex, 0, 0);
   return vertex;
}

static void configure_fractional(unsigned h, uint32_t translation)
{
   GTE_Power();
   GTE_WriteCR(0, 4096);
   GTE_WriteCR(2, 4096);
   GTE_WriteCR(4, 2048);
   GTE_WriteCR(7, translation);
   GTE_WriteCR(26, h);
}

static void set_input(unsigned vertex, int x, int y, int z)
{
   GTE_WriteDR(vertex * 2, ((uint32_t)(uint16_t)y << 16) | (uint16_t)x);
   GTE_WriteDR(vertex * 2 + 1, (uint16_t)z);
}

static OGLVertex recover(unsigned reg, uint32_t word)
{
   OGLVertex vertex = {0};
   PGXP_GTE_SWC2(reg << 16, word, 0x10000);
   PGXP_WriteCB(ReadMem(0x10000), 0);
   PGXP_GetVertex(0, &word, &vertex, 0, 0);
   return vertex;
}

/* X = 40960 exceeds IR1. At H = 256 and Z = 32768 the full X
 * projects to 320. Only CMR2's marked RTPT during a Far draw gets
 * that position. Both paths keep the console's saturated IR1. */
static int far_projection(uint32_t mode)
{
   extern int test_far_draw;
   static const struct
   {
      uint32_t op;
      int active;
      float x;
   } cases[] = {
      {PATCH_MANAGER_RTPT_FAR, 0, 255.9921875f},
      {0x4a280030u,            1, 255.9921875f},
      {PATCH_MANAGER_RTPT_FAR, 1, 320.f},
      {PATCH_MANAGER_RTPT_FAR, 0, 255.9921875f}
   };
   unsigned i, j;
   int failed = 0;

   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION | mode);
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      OGLVertex v;
      uint32_t word;
      test_far_draw = cases[i].active;
      configure_fractional(256, 32768);
      GTE_WriteCR(5, 40960);
      for (j = 0; j < 3; j++)
         set_input(j, 0, 0, 0);
      GTE_Instruction(cases[i].op);
      word = GTE_ReadDR(14);
      v = recover(14, word);
      if (word != (uint32_t)cases[i].x || GTE_ReadDR(9) != 32767 ||
            !v.valid_w || v.w != 32768.f ||
            v.x != cases[i].x)
      {
         fprintf(stderr, "Far projection failed at step %u, mode %u, "
               "word %08x, x %.9g, w %.9g\n", i, (unsigned)mode,
               (unsigned)word, v.x, v.w);
         failed = 1;
      }
   }
   return failed;
}

/* The screen X of the same triangles with PGXP off, where a command's
 * vertices are projected together */
static int far_projection_native(void)
{
   extern int test_far_draw;
   static const struct
   {
      uint32_t op;
      int active;
      uint32_t x;
   } cases[] = {
      {PATCH_MANAGER_RTPT_FAR, 0, 255},
      {0x4a280030u,            1, 255},
      {PATCH_MANAGER_RTPT_FAR, 1, 320},
      {PATCH_MANAGER_RTPT_FAR, 0, 255}
   };
   unsigned i, j;
   int failed = 0;

   PGXP_SetModes(0);
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      test_far_draw = cases[i].active;
      configure_fractional(256, 32768);
      GTE_WriteCR(5, 40960);
      for (j = 0; j < 3; j++)
         set_input(j, 0, 0, 0);
      GTE_Instruction(cases[i].op);
      for (j = 12; j < 15; j++)
         if (GTE_ReadDR(j) != cases[i].x || GTE_ReadDR(9) != 32767)
         {
            fprintf(stderr, "Far projection without PGXP failed at step %u, "
                  "register %u, word %08x, wanted %08x\n", i, j,
                  (unsigned)GTE_ReadDR(j), (unsigned)cases[i].x);
            failed = 1;
         }
   }
   test_far_draw = 0;
   return failed;
}

static int fractional_projection(unsigned cpu_mode)
{
   OGLVertex a, b, c, far, saturated, invalid, near, zero;
   uint32_t a_word, b_word, near_word;
   int32_t front, back, flat;

   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION | PGXP_NCLIP_IMPL | cpu_mode);
   configure_fractional(320, 0);
   set_input(0, 107, 105, 348);
   set_input(1, 107, 105, 349);
   set_input(2, 120, 106, 350);
   GTE_Instruction((1u << 19) | 0x30);
   a_word = GTE_ReadDR(12);
   b_word = GTE_ReadDR(13);
   a = recover(12, a_word);
   b = recover(13, b_word);
   c = recover(14, GTE_ReadDR(14));
   GTE_Instruction(0x06);
   flat = (int32_t)GTE_ReadDR(24);
   invalid = recover(12, 0x000a0014u);

   configure_fractional(320, 0);
   set_input(0, 107, 105, 348);
   set_input(1, 111, 105, 349);
   set_input(2, 109, 106, 348);
   GTE_Instruction((1u << 19) | 0x30);
   GTE_Instruction(0x06);
   front = (int32_t)GTE_ReadDR(24);
   set_input(0, 111, 105, 349);
   set_input(1, 107, 105, 348);
   GTE_Instruction((1u << 19) | 0x30);
   GTE_Instruction(0x06);
   back = (int32_t)GTE_ReadDR(24);

   configure_fractional(1024, 65535);
   set_input(0, 32767, 0, 1);
   GTE_Instruction((1u << 19) | 0x01);
   saturated = recover(14, GTE_ReadDR(14));
   set_input(0, 32767, 0, 2);
   GTE_Instruction((1u << 19) | 0x01);
   far = recover(14, GTE_ReadDR(14));

   configure_fractional(320, 0);
   set_input(0, 10, 12, 319);
   GTE_Instruction((1u << 19) | 0x01);
   near_word = GTE_ReadDR(14);
   near = recover(14, near_word);
   configure_fractional(0, 0);
   set_input(0, 16, 0, 0);
   GTE_Instruction((1u << 19) | 0x01);
   zero = recover(14, GTE_ReadDR(14));

   if (a_word != b_word || !a.valid_w || !b.valid_w || !c.valid_w ||
       a.w != 174.f || b.w != 174.5f || c.w != 175.f ||
       a.x != b.x || a.y != b.y || a.y <= 193.f || a.y >= 194.f ||
       flat != 0 || front <= 0 || back != -front ||
       invalid.valid_w || invalid.x != 20.f || invalid.y != 10.f ||
       saturated.w != 65535.5f || far.w != 65536.f ||
       saturated.x != 511.9921875f || far.x != 511.984375f ||
       near.w != 160.f || near.x != 20.f || near.y != 24.f ||
       zero.w != 0.f || zero.x != 31.999755859375f)
   {
      fprintf(stderr, "Projection invariant failed, mode %u: "
            "xy %.9g %.9g %.9g %.9g, w %.9g %.9g %.9g, "
            "clip %d %d %d, invalid %.9g %.9g, sat %.9g %.9g, "
            "far %.9g %.9g, near %.9g %.9g %.9g, zero %.9g %.9g\n",
            cpu_mode, a.x, a.y, b.x, b.y, a.w, b.w, c.w,
            (int)flat, (int)front, (int)back, invalid.x, invalid.y,
            saturated.x, saturated.w, far.x, far.w,
            near.x, near.y, near.w, zero.x, zero.w);
      return 1;
   }
   return 0;
}

/* SXY0..2 and RGB0..2 keep FIFO order across pushes from RTPS, from a
 * load into SXYP and from colour pushes, and the command buffer reads
 * the value it was lent. */
/* LWC2 lends the memory entry: the GTE register ends up as the entry
 * after validation (or the zero of a never-written word, the invalid
 * value of an untracked address), and the entry itself is validated. */
static int lwc2_sources(void)
{
   static const PGXP_value zero;
   PGXP_value bios;
   uint32_t word;
   int failed = 0;

   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION);
   configure_fractional(512, 0);
   set_input(0, 30, 3, 512);
   GTE_Instruction((1u << 19) | 0x01);
   word = GTE_ReadDR(14);
   PGXP_GTE_SWC2(14u << 16, word, 0x10500);

   PGXP_GTE_LWC2(0u << 16, word, 0x10500);
   if (memcmp(PGXP_GTE_DataReg(0), ReadMem(0x10500), sizeof(zero)) ||
       !(PGXP_GTE_DataReg(0)->flags & VALID_01))
      failed = 1;
   /* another word in memory: the entry and the register lose it alike */
   PGXP_GTE_LWC2(1u << 16, word + 1, 0x10500);
   if (memcmp(PGXP_GTE_DataReg(1), ReadMem(0x10500), sizeof(zero)) ||
       (ReadMem(0x10500)->flags & VALID_01) == VALID_01)
      failed = 1;
   PGXP_GTE_LWC2(2u << 16, 0x1234, 0x801f0000);
   if (memcmp(PGXP_GTE_DataReg(2), &zero, sizeof(zero)))
      failed = 1;
   ValidateAndCopyMem(&bios, 0xbfc00000, 0);
   PGXP_GTE_LWC2(3u << 16, 0, 0xbfc00000);
   if (memcmp(PGXP_GTE_DataReg(3), &bios, sizeof(zero)) ||
       PGXP_GTE_DataReg(3)->gFlags != INVALID_ADDRESS)
      failed = 1;

   if (failed)
      fprintf(stderr, "LWC2 sources failed\n");
   return failed;
}

static int fifo_order(void)
{
   static PGXP_value lent;
   uint32_t words[5], rgb[4];
   OGLVertex v[3], p;
   unsigned i;
   int failed = 0;

   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION);
   configure_fractional(512, 0);
   GTE_WriteCR(4, 4096);
   for (i = 1; i <= 4; i++)
   {
      set_input(0, 10 * i, i, 512);
      GTE_Instruction((1u << 19) | 0x01);
      words[i] = GTE_ReadDR(14);
   }
   for (i = 0; i < 3; i++)
      v[i] = recover(12 + i, GTE_ReadDR(12 + i));
   for (i = 0; i < 3; i++)
      if (!v[i].valid_w || v[i].x != (float)(10 * (i + 2)) ||
          v[i].y != (float)(i + 2))
         failed = 1;

   /* SXY0 through memory into SXYP: a push, as on the GTE. */
   PGXP_GTE_SWC2(12u << 16, words[2], 0x10100);
   GTE_WriteDR(15, words[2]);
   PGXP_GTE_LWC2(15u << 16, words[2], 0x10100);
   for (i = 0; i < 3; i++)
      v[i] = recover(12 + i, GTE_ReadDR(12 + i));
   p = recover(15, GTE_ReadDR(15));
   if (v[0].x != 30.f || v[1].x != 40.f || v[2].x != 20.f || p.x != 20.f ||
       !v[0].valid_w || !v[1].valid_w || !v[2].valid_w)
      failed = 1;

   for (i = 0; i < 4; i++)
   {
      rgb[i] = 0x100000u * i | 0x101u;
      PGXP_pushRGBf((float)i, 0.f, 0.f, rgb[i]);
   }
   for (i = 0; i < 3; i++)
   {
      PGXP_GTE_SWC2((20u + i) << 16, rgb[i + 1], 0x10200);
      if (ReadMem(0x10200)->x != (float)(i + 1))
         failed = 1;
   }

   memset(&lent, 0, sizeof(lent));
   PGXP_WriteCB(&lent, 3);
   lent.x = 7.f;
   if (PGXP_ReadCB(3) != &lent || PGXP_ReadCB(3)->x != 7.f)
      failed = 1;

   if (failed)
      fprintf(stderr, "FIFO order failed: sxy %.9g %.9g %.9g sxyp %.9g\n",
            v[0].x, v[1].x, v[2].x, p.x);
   return failed;
}

/* The vertex cache exists only while its mode is on, sized to the GTE's
 * clamped screen range, and answers for vertices at both ends of it. */
static OGLVertex cached(int x, uint32_t *word)
{
   static PGXP_value miss;
   OGLVertex v = {0};

   set_input(0, x, -x, 1024);
   GTE_Instruction((1u << 19) | 0x01);
   *word = GTE_ReadDR(14);
   /* A command word the FIFO shadow does not match: the cache answers. */
   PGXP_WriteCB(&miss, 0);
   PGXP_GetVertex(0, word, &v, 0, 0);
   return v;
}

static int vertex_cache(void)
{
   const uint32_t modes = PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION;
   const size_t bytes = (size_t)2048 * 2048 * 16;
   uint32_t lo_word, hi_word, off_word;
   OGLVertex lo, hi, off;
   size_t off_bytes, on_bytes;
   int failed = 0;

   PGXP_SetModes(modes);
   off_bytes = PGXP_VertexCacheBytes();
   PGXP_SetModes(modes | PGXP_VERTEX_CACHE);
   on_bytes = PGXP_VertexCacheBytes();

   configure_fractional(1024, 0);
   GTE_WriteCR(4, 4096);
   lo = cached(-30000, &lo_word);
   hi = cached(30000, &hi_word);

   PGXP_SetModes(modes);
   off = cached(30000, &off_word);

   if (off_bytes != 0 || on_bytes != bytes ||
       PGXP_VertexCacheBytes() != 0 ||
       lo_word != 0x03FFFC00u || hi_word != 0xFC0003FFu ||
       lo.x != -1024.f || lo.w != 1024.f ||
       hi.x != 1023.f || hi.w != 1024.f || off.x != 1023.f ||
       off.w != 1.f || off.valid_w)
   {
      fprintf(stderr, "Vertex cache failed: bytes %lu %lu %lu, "
            "words %08x %08x, lo %.9g %.9g, hi %.9g %.9g, off w %.9g\n",
            (unsigned long)off_bytes, (unsigned long)on_bytes,
            (unsigned long)PGXP_VertexCacheBytes(),
            (unsigned)lo_word, (unsigned)hi_word,
            lo.x, lo.w, hi.x, hi.w, off.w);
      failed = 1;
   }
   return failed;
}

/* within a pixel's 64th */
static int patch_near(float a, float b)
{
   float d = a > b ? a - b : b - a;
   return d < 1.0f / 64.0f;
}

/* Geometry Correction (Internal): a screen position stored from the GTE
 * takes its vertex with it, another on the same pixel its own, and a
 * copy through a GTE register the first's. One left behind in memory by
 * an earlier picture is not taken for the picture's */
static int patch_stores(void)
{
   static const PGXP_value none;
   uint32_t word[2] = {0, 0};
   float x[2] = {0, 0};
   OGLVertex v;
   unsigned z, n = 0, i;
   int failed = 0;

   PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION | PGXP_NCLIP_IMPL);
   configure_fractional(512, 0);
   /* two vertices on one pixel, a part of it apart */
   for (z = 600; z < 700 && n < 2; z++)
   {
      set_input(0, 30, 3, z);
      GTE_Instruction((1u << 19) | 0x01);
      if (n && (GTE_ReadDR(14) != word[0]
               || patch_near(PGXP_GTE_DataReg(14)->x, x[0])))
         continue;
      word[n] = GTE_ReadDR(14);
      x[n]    = PGXP_GTE_DataReg(14)->x;
      PGXP_PictureStore(14, word[n], 0x10600 + n * 4);
      n++;
   }
   if (n < 2)
   {
      fprintf(stderr, "patch stores: no two vertices on one pixel\n");
      return 1;
   }
   PGXP_PictureLoad(14, word[0], 0x10600);
   PGXP_PictureStore(14, word[0], 0x10608);
   PGXP_PictureEnd();

   for (i = 0; i < 3; i++)
   {
      memset(&v, 0, sizeof(v));
      PGXP_WriteCB(ReadMem(0x10600 + i * 4), 0);
      PGXP_GetVertex(0, &word[i & 1], &v, 0, 0);
      if (!v.valid_w || !patch_near(v.x, x[i & 1]))
         failed = 1;
   }
   /* the word from somewhere nothing was stored: one of the picture's */
   memset(&v, 0, sizeof(v));
   PGXP_WriteCB((PGXP_value *)&none, 0);
   PGXP_GetVertex(0, &word[0], &v, 0, 0);
   if (!v.valid_w || (!patch_near(v.x, x[0]) && !patch_near(v.x, x[1])))
      failed = 1;

   /* pictures later, with the word no longer projected */
   for (i = 0; i < 4; i++)
   {
      set_input(0, 100 + (int)i, 50, 512);
      GTE_Instruction((1u << 19) | 0x01);
      PGXP_PictureEnd();
   }
   memset(&v, 0, sizeof(v));
   PGXP_WriteCB(ReadMem(0x10600), 0);
   PGXP_GetVertex(0, &word[0], &v, 0, 0);
   if (v.valid_w)
      failed = 1;

   PGXP_SetModes(0);
   if (failed)
      fprintf(stderr, "patch stores failed\n");
   return failed;
}

/* Compare the same RTPS with and without fractional screen projection.
 * The command word and the depth sent to the renderer stay the same. */
static int precise_projection(void)
{
   OGLVertex v, scaled, ordinary;
   uint32_t native, precise;
   uint32_t mode = PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION;

   ordinary = project(0x01, 0, &native);
   v = project(0x01, PGXP_PRECISE_PROJECTION, &precise);
   if (precise != native || !v.valid_w || !ordinary.valid_w ||
       v.x != 1.875f || v.y != -1.875f || v.w != 256.f ||
       ordinary.x == v.x || ordinary.y == v.y || ordinary.w != v.w ||
       PGXP_ProjectionMode() != 2)
      return 1;
   PGXP_SetModes(mode);
   if (PGXP_ProjectionMode() || recover(14, native).valid_w)
      return 1;
   PGXP_SetModes(mode | PGXP_NORMALIZE_DEPTH);
   if (PGXP_ProjectionMode() != 1)
      return 1;
   PGXP_SetModes(mode | PGXP_PRECISE_PROJECTION);
   configure_fractional(320, 0);
   set_input(0, 107, 105, 349);
   set_input(1, 107, 105, 348);
   set_input(2, 120, 106, 350);
   GTE_Instruction((1u << 19) | 0x30);
   v = recover(12, GTE_ReadDR(12));
   scaled = recover(13, GTE_ReadDR(13));
   if (!v.valid_w || !scaled.valid_w || v.x >= scaled.x ||
       v.y >= scaled.y || v.w != 174.5f || scaled.w != 174.f)
      return 1;

   /* X saturates but Y still has its fraction. */
   configure_fractional(256, 0);
   GTE_WriteCR(5, 40000);
   GTE_WriteCR(2, 2048);
   set_input(0, 0, 3, 32767);
   GTE_Instruction((1u << 19) | 0x01);
   v = recover(14, GTE_ReadDR(14));
   if (!v.valid_w || v.x != 32767.f * (256.f / 16383.f) ||
       !patch_near(v.y * 1024.f, 1.5f * (256.f / 16383.5f) * 1024.f))
      return 1;

   /* With SF clear, the input registers have no fractional bits. */
   configure_fractional(256, 0);
   GTE_WriteCR(0, 1);
   set_input(0, 5, 0, 512);
   GTE_Instruction(0x01);
   v = recover(14, GTE_ReadDR(14));
   return !v.valid_w || v.x != 5.f || v.w != 256.f;
}

/* The tag affects the depth of a repeated projection only while the
 * patch is supplying precise coordinates. */
static int repeated_projection(void)
{
   uint32_t plain, tagged;
   OGLVertex a = project(0x01, PGXP_PRECISE_PROJECTION, &plain);
   OGLVertex b = project(PATCH_MANAGER_RTPS_X16, PGXP_PRECISE_PROJECTION, &tagged);
   if (plain != tagged || !a.valid_w || !b.valid_w ||
       a.x != b.x || a.y != b.y || a.w != b.w * 16.f)
      return 1;
   a = project(0x01, 0, &plain);
   b = project(PATCH_MANAGER_RTPS_X16, 0, &tagged);
   return plain != tagged || a.x != b.x || a.y != b.y || a.w != b.w;
}

/* A marked projection is handed to the patch with the sums it is made of,
 * and what the patch adds to them is in the picture's vertex alone: the
 * registers a game reads are those of the command without the mark. */
extern void (*stub_project_terrain)(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc);

static struct
{
   const uint8_t *ram;
   uint32_t instr, rotation[5];
   int64_t acc[3];
   int vx;
   unsigned calls;
} marked;

static void take_marked(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc)
{
   marked.ram   = ram;
   marked.instr = instr;
   marked.vx    = vx;
   memcpy(marked.rotation, rotation, sizeof(marked.rotation));
   memcpy(marked.acc, acc, sizeof(marked.acc));
   marked.calls++;
   acc[0] += 2 * 4096;
   acc[1] -= 4 * 4096;
   acc[2] += 256 * 4096;
}

static OGLVertex project_marked(uint32_t op, int x, int y, uint32_t *regs)
{
   unsigned i;
   GTE_Power();
   GTE_WriteCR(0, 4096);
   GTE_WriteCR(2, 4096);
   GTE_WriteCR(4, 4096);
   GTE_WriteCR(5, 64);
   GTE_WriteCR(6, 4);
   GTE_WriteCR(26, 512);
   GTE_WriteCR(27, 256);
   set_input(0, x, y, 256);
   set_input(1, 5, 6, 256);
   set_input(2, 7, 8, 256);
   marked.calls = 0;
   GTE_Instruction(op);
   for (i = 0; i < 32; i++)
      regs[i] = GTE_ReadDR(i);
   regs[32] = GTE_ReadCR(31);
   return recover(14, GTE_ReadDR(14));
}

static int marked_projection(void)
{
   static const uint32_t marks[] = {
      PATCH_MANAGER_RTPS_X16, PATCH_MANAGER_RTPS_TERRAIN,
      PATCH_MANAGER_RTPS_CLOSE_X16, PATCH_MANAGER_RTPS_FAR
   };
   /* no mark, a mark on three vertices, with lm, without the fraction */
   static const uint32_t others[] = {
      0x4a180001u, 0x4a1800b0u, 0x4a180481u, 0x4a100081u
   };
   const uint32_t mode = PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION;
   static uint8_t ram[4];
   static MultiAccessSizeMem memory;
   uint32_t plain[33], regs[33];
   OGLVertex a, b;
   unsigned i;
   int failed = 0;

   memory.data8         = ram;
   MainRAM              = &memory;
   stub_project_terrain = take_marked;
   PGXP_SetModes(mode | PGXP_PRECISE_PROJECTION);
   a = project_marked(0x4a180001u, -32, 20, plain);
   /* 32, 24 and 256 away with the plane at 512 */
   if (!a.valid_w || a.x != 64.f || a.y != 48.f || a.w != 256.f)
      failed = 1;
   for (i = 0; i < sizeof(marks) / sizeof(marks[0]); i++)
   {
      b = project_marked(marks[i], -32, 20, regs);
      if (marked.calls != 1 || marked.ram != ram ||
          marked.instr != marks[i] || marked.vx != -32 ||
          marked.rotation[0] != 4096 || marked.rotation[1] != 0 ||
          marked.rotation[2] != 4096 || marked.rotation[3] != 0 ||
          marked.rotation[4] != 4096 || marked.acc[0] != 32 * 4096 ||
          marked.acc[1] != 24 * 4096 || marked.acc[2] != 256 * 4096)
         failed = 2;
      /* 34, 20 and 512 away */
      if (!b.valid_w || b.x != 34.f || b.y != 20.f ||
          b.w != (marks[i] == PATCH_MANAGER_RTPS_X16 ? 32.f : 512.f))
         failed = 3;
      if (memcmp(plain, regs, sizeof(regs)))
         failed = 4;
      /* a sum past what its register holds is the console's */
      project_marked(marks[i], 32767, 20, regs);
      if (marked.calls)
         failed = 5;
      project_marked(marks[i], -32, 32767, regs);
      if (marked.calls)
         failed = 5;
   }
   for (i = 0; i < sizeof(others) / sizeof(others[0]); i++)
   {
      project_marked(others[i], -32, 20, regs);
      if (marked.calls)
         failed = 6;
   }
   MainRAM = NULL;
   project_marked(PATCH_MANAGER_RTPS_TERRAIN, -32, 20, regs);
   if (marked.calls)
      failed = 7;
   MainRAM = &memory;
   PGXP_SetModes(mode);
   project_marked(PATCH_MANAGER_RTPS_TERRAIN, -32, 20, regs);
   if (marked.calls || memcmp(plain, regs, sizeof(regs)))
      failed = 8;
   PGXP_SetModes(0);
   project_marked(PATCH_MANAGER_RTPS_TERRAIN, -32, 20, regs);
   if (marked.calls || memcmp(plain, regs, sizeof(regs)))
      failed = 9;
   stub_project_terrain = NULL;
   MainRAM              = NULL;
   if (failed)
      fprintf(stderr, "marked projection failed: %d\n", failed);
   return failed;
}

/* Read through the picture store, just as the GPU does. The track
 * remainder can move a vertex without changing its packed position. */
static int track_projection(void)
{
   uint32_t view[TOCA_VIEW_WORDS] = {0};
   uint32_t *road = view + PATCH_MANAGER_ROAD_FRACTION;
   uint32_t *mark = view + PATCH_MANAGER_MARK_FRACTION;
   uint32_t word = 0;
   unsigned i;
   int failed = 0;
   patch_manager_race_view = view;
   road[0] = 1024;
   road[1] = (uint32_t)-2048;
   road[2] = 1024;
   road[3] = 1;
   mark[0] = (uint32_t)-5120;
   mark[1] = 6144;
   mark[2] = 5120;
   mark[3] = 1;
   PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION | PGXP_NCLIP_IMPL);
   for (i = 0; i < 7; i++)
   {
      unsigned j;
      OGLVertex v;
      int track = i == 1, skid = i == 4 || i == 5;
      float z = track ? 256.75f : skid ? 257.75f : 256.5f;
      configure_fractional(128, 256);
      for (j = 0; j < 3; j++)
         set_input(j, 20, -10, 1);
      if (i == 2)
         road[3] = 0;
      if (i == 3)
      {
         road[3] = 1;
         patch_manager_race_view = NULL;
      }
      if (i == 4)
         patch_manager_race_view = view;
      if (i == 6)
         mark[3] = 0;
      GTE_Instruction(i == 4 ? PATCH_MANAGER_RTPS_MARK :
            i >= 5 ? PATCH_MANAGER_RTPT_MARK :
            i ? PATCH_MANAGER_RTPT_ROAD : 0x4a280030u);
      if (!i)
         word = GTE_ReadDR(14);
      PGXP_PictureStore(14, word, 0x10600);
      PGXP_PictureEnd();
      memset(&v, 0, sizeof(v));
      PGXP_WriteCB(ReadMem(0x10600), 0);
      PGXP_GetVertex(0, &word, &v, 0, 0);
      if (!v.valid_w || GTE_ReadDR(14) != word || GTE_ReadDR(19) != 256 ||
            !patch_near(v.x, track ? 20.25f * 128 / z : skid ? 18.75f * 128 / z : 10.f) ||
            !patch_near(v.y, track ? -10.5f * 128 / z : skid ? -8.5f * 128 / z : -5.f) ||
            !patch_near(v.w, z))
         failed = 1;
   }
   PGXP_SetModes(0);
   return failed;
}

/* Two transforms can have the same native XY and different fractions.
 * Verify the command actually submitted, including invalidation and a
 * shadow point whose original coordinates no longer match its vector. */
static int scene_projection(void)
{
   uint32_t view[TOCA_VIEW_WORDS] = {0};
   unsigned pass, i;
   int failed = 0;
   patch_manager_race_view = view;
   PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION);
   for (i = TOCA_WORLD; i <= TOCA_OBJECT; i += 16)
   {
      view[i] = 1;
      view[i + 1] = view[i + 7] = view[i + 13] = 1u << 24;
      view[i + 4] = i == TOCA_WORLD ? 1u << 22 : 1u << 23;
      view[i + 15] = 1;
   }
   view[PATCH_MANAGER_MARK_FRACTION + 3] = 1;
   view[TOCA_SHADOW + 9] = 20 * 2048 + 1024;
   view[TOCA_SHADOW + 10] = (uint32_t)(-10 * 2048);
   view[TOCA_SHADOW + 11] = 2048;
   for (pass = 0; pass < 6; pass++)
   {
      OGLVertex v;
      uint32_t word;
      float x = pass == 0 ? 20.5f : pass == 1 ? 20.25f : pass == 2 ? 20.75f : 20.f;
      float z = pass < 3 ? 257.f : 256.5f;
      configure_fractional(128, 256);
      for (i = 0; i < 3; i++)
         set_input(i, 20, -10, 1);
      if (pass == 3)
         view[TOCA_SHADOW + 9] = 0;
      if (pass == 4)
         view[TOCA_OBJECT] = 0;
      GTE_Instruction(pass == 1 ? PATCH_MANAGER_RTPT_MARK :
            pass == 2 || pass == 3 ? PATCH_MANAGER_RTPS_SHADOW :
            pass == 5 ? 0x4a280030u : PATCH_MANAGER_RTPT_OBJECT);
      word = GTE_ReadDR(14);
      PGXP_PictureStore(14, word, 0x10700);
      PGXP_PictureEnd();
      memset(&v, 0, sizeof(v));
      PGXP_WriteCB(ReadMem(0x10700), 0);
      PGXP_GetVertex(0, &word, &v, 0, 0);
      if (!v.valid_w || !patch_near(v.x, pass < 3 ? x * 128 / z : 10.f) ||
            !patch_near(v.w, z) || GTE_ReadDR(19) != 256)
         failed = 1;
   }
   patch_manager_race_view = NULL;
   PGXP_SetModes(0);
   return failed;
}

/* Exercise the two stores through the FIFO. A matching packed word
 * alone must not lend its position to the line. */
static int grid_projection(void)
{
   uint32_t view[TOCA_VIEW_WORDS] = {0};
   uint32_t *mark = view + PATCH_MANAGER_MARK_FRACTION;
   uint32_t cb[4] = {0x50AFAFAFu, 0, 0x00AFAFAFu, 0};
   float xy[4];
   unsigned pass, j;
   int failed = 0;
   patch_manager_race_view = view;
   PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION);
   configure_fractional(128, 256);
   mark[0] = (uint32_t)-5120;
   mark[1] = 6144;
   mark[2] = 5120;
   for (pass = 0; pass < 4; pass++)
   {
      mark[3] = pass != 1;
      for (j = 0; j < 2; j++)
      {
         unsigned k = 1 + 2 * j;
         set_input(0, 20 + j * 10, -10, 1);
         GTE_Instruction(pass == 2 && j ? PATCH_MANAGER_RTPS_MARK : PATCH_MANAGER_RTPS_GRID);
         cb[k] = GTE_ReadDR(14);
         PGXP_PictureStore(14, cb[k], 0x10600 + j * 4);
         PGXP_WriteFIFO(ReadMem(0x10600 + j * 4), k);
         PGXP_WriteCB(PGXP_ReadFIFO(k), k);
      }
      PGXP_PictureEnd();
      if (pass == 1 || pass == 2)
      {
         if (PGXP_Line(cb, xy, 160, 120))
            failed = 1;
         continue;
      }
      if (!PGXP_Line(cb, xy, 160, 120) ||
            !patch_near(xy[0], 159.5f + 18.75f * 128 / 257.75f) ||
            !patch_near(xy[1], 119.5f - 8.5f * 128 / 257.75f) ||
            !patch_near(xy[2], 159.5f + 28.75f * 128 / 257.75f) ||
            xy[3] != xy[1])
         failed = 1;
      cb[3] ^= 1;
      if (PGXP_Line(cb, xy, 160, 120))
         failed = 1;
      cb[3] ^= 1;
      PGXP_ReadFIFO(1)->count--;
      if (PGXP_Line(cb, xy, 160, 120))
         failed = 1;
      PGXP_ReadFIFO(1)->count++;
      if (!PGXP_Line(cb, xy, 160, 120))
         failed = 1;
      if (!pass)
      {
         PGXP_InitGPU();
         if (PGXP_Line(cb, xy, 160, 120))
            failed = 1;
      }
   }
   for (j = 0; j < 3; j++)
   {
      GTE_Instruction(0x4a180001u);
      PGXP_PictureEnd();
   }
   if (PGXP_Line(cb, xy, 160, 120))
      failed = 1;
   patch_manager_race_view = NULL;
   PGXP_SetModes(0);
   return failed;
}

/* The race uses centered coordinates. At depth 32768 and H = 128,
 * X = +/-49152 projects to +/-192, or +/-144 at 16:9. IR1 itself
 * must still saturate. Check the GPU command and its PGXP shadow. */
static int race_projection(void)
{
   uint32_t view[TOCA_VIEW_WORDS] = {0, 49152};
   int failed = 0, sign;
   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_GTE |
         PGXP_TEXTURE_CORRECTION | PGXP_PRECISE_PROJECTION);
   patch_manager_race_view = view;
   for (sign = -1; sign <= 1; sign += 2)
   {
      OGLVertex v;
      uint32_t word;
      unsigned i;
      configure_fractional(128, 32768);
      GTE_WriteCR(5, (uint32_t)(sign * 49152));
      for (i = 0; i < 3; i++)
         set_input(i, 0, 0, 0);
      view[1] = 49152;
      GTE_Instruction(0x4a280030u);
      word = GTE_ReadDR(14);
      v = recover(14, word);
      if ((int16_t)word != sign * 144 || !v.valid_w ||
            v.x != sign * 144.f || v.w != 32768.f ||
            (int16_t)GTE_ReadDR(9) != (sign < 0 ? -32768 : 32767))
         failed = 1;
      view[1] = 24576;
      GTE_WriteCR(5, (uint32_t)(sign * 131072));
      GTE_Instruction(0x4a280030u);
      word = GTE_ReadDR(14);
      v = recover(14, word);
      if ((int16_t)word != sign * 192 || !v.valid_w ||
            v.x != sign * 192.f || v.w != 32768.f)
         failed = 1;
      GTE_WriteCR(5, (uint32_t)(sign * 49152));
      view[1] = 0;
      view[0] = 1;
      GTE_Instruction(0x4a280030u);
      if ((int16_t)GTE_ReadDR(14) != sign * 192)
         failed = 1;
      GTE_Instruction(0x4a180001u);
      word = GTE_ReadDR(14);
      view[0] = 0;
      GTE_Instruction(0x4a280030u);
      if (GTE_ReadDR(14) != word ||
            (int16_t)word != (sign < 0 ? -128 : 127))
         failed = 1;
   }
   /* H/Z = 1/512. Even beyond SZ3, the 32:9 projection of X
    * = +/-262144 stays at +/-192. Only the sort depth is compressed. */
   view[0] = 1;
   view[1] = 24576;
   for (sign = -1; sign <= 1; sign += 2)
   {
      uint32_t word;
      OGLVertex v;
      configure_fractional(192, 98304);
      GTE_WriteCR(5, (uint32_t)(sign * 262144));
      GTE_WriteCR(6, (uint32_t)(sign * 49152));
      GTE_Instruction(0x4a280030u);
      word = GTE_ReadDR(14);
      v = recover(14, word);
      if ((int16_t)word != sign * 192 || (int16_t)(word >> 16) != sign * 96 ||
            GTE_ReadDR(19) != 54613 || !v.valid_w || v.w != 98304.f ||
            v.x != sign * 192.f || v.y != sign * 96.f)
         failed = 1;
   }
   GTE_Instruction(0x4a180001u);
   if (GTE_ReadDR(19) != 65535)
      failed = 1;
   view[0] = 0;
   GTE_Instruction(0x4a280030u);
   if (GTE_ReadDR(19) != 65535)
      failed = 1;
   view[0] = 1;
   configure_fractional(192, 32768);
   set_input(0, 0, 0, -2);
   set_input(1, 0, 0, 0);
   set_input(2, 0, 0, 6);
   GTE_Instruction(0x4a280030u);
   if (GTE_ReadDR(17) != 32767 || GTE_ReadDR(18) != 32768 ||
         GTE_ReadDR(19) != 32769)
      failed = 1;
   PGXP_SetModes(0);
   configure_fractional(128, 32768);
   GTE_WriteCR(5, 49152);
   view[1] = 49152;
   GTE_Instruction(0x4a280030u);
   if (GTE_ReadDR(14) != 144 || GTE_ReadDR(9) != 32767)
      failed = 1;
   patch_manager_race_view = NULL;
   return failed;
}

/* A FIFO entry owns the fraction even after RAM is reused. Losing one
 * half of a pair must fall back for the entire triangle. */
static int patch_texture(void)
{
   uint32_t packet[7] = {0x24808080, 1, 0x12340201, 2, 0x56780201, 3, 0x0201};
   uint32_t fraction[3];
   unsigned i;
   PGXP_SetModes(PGXP_MODE_PATCH | PGXP_TEXTURE_CORRECTION);
   for (i = 1; i <= 5; i += 2)
   {
      uint32_t addr = 0x10700 + 4 * i;
      PGXP_StoreTexturedVertex(addr, (float)i, 0, 256, packet[i],
            1.25f, 1.5f, packet[i + 1]);
      PGXP_WriteFIFO(ReadMem(addr), i);
      PGXP_WriteFIFO(ReadMem(addr + 4), i + 1);
      PGXP_WriteCB(PGXP_ReadFIFO(i), i);
      PGXP_WriteCB(PGXP_ReadFIFO(i + 1), i + 1);
      PGXP_StoreTexturedVertex(addr, (float)i, 0, 256, packet[i],
            0.75f, 2.25f, packet[i + 1]);
   }
   if (!PGXP_TriangleUV(packet, fraction) || fraction[0] != 0xc0002000 ||
       fraction[1] != fraction[0] || fraction[2] != fraction[0])
      return 1;
   packet[4] ^= 0x10000;
   if (PGXP_TriangleUV(packet, fraction))
      return 1;
   packet[4] ^= 0x10000;
   PGXP_WriteFIFO(ReadMem(0x10718), 6);
   if (PGXP_TriangleUV(packet, fraction))
      return 1;
   PGXP_WriteFIFO(ReadMem(0x10714), 5);
   if (!PGXP_TriangleUV(packet, fraction) || fraction[2] != 0x2000e000)
      return 1;
   PGXP_InvalidateFIFO(2);
   return PGXP_TriangleUV(packet, fraction) != NULL;
}

int main(void)
{
   static const uint32_t operations[] = {0x01, 0x30};
   unsigned i;
   int failed = 0;

   GTE_Init();
   PGXP_Init();
   for (i = 0; i < sizeof(operations) / sizeof(operations[0]); i++)
   {
      uint32_t off_word, on_word;
      const OGLVertex off = project(operations[i], 0, &off_word);
      const OGLVertex on = project(operations[i], PGXP_MODE_CPU, &on_word);

      if (off_word != on_word || !off.valid_w || !on.valid_w ||
          off.x != 1.25f || off.y != -2.5f || off.w != 256.f ||
          on.x != off.x || on.y != off.y || on.w != off.w)
      {
         fprintf(stderr, "GTE op %02x changes projection with CPU tracking mode\n",
               (unsigned)operations[i]);
         failed = 1;
      }
   }
   if (scene_projection())
   {
      fprintf(stderr, "scene projection failed\n");
      failed = 1;
   }
   if (grid_projection())
   {
      fprintf(stderr, "grid projection failed\n");
      failed = 1;
   }
   if (track_projection())
   {
      fprintf(stderr, "track projection failed\n");
      failed = 1;
   }
   if (race_projection())
   {
      fprintf(stderr, "race projection failed\n");
      failed = 1;
   }
   if (repeated_projection())
   {
      fprintf(stderr, "repeated projection failed\n");
      failed = 1;
   }
   if (marked_projection())
      failed = 1;
   if (precise_projection())
   {
      fprintf(stderr, "precise projection failed\n");
      failed = 1;
   }
   failed |= far_projection(0);
   failed |= far_projection(PGXP_PRECISE_PROJECTION);
   failed |= far_projection_native();
   failed |= fractional_projection(0);
   failed |= fractional_projection(PGXP_MODE_CPU);
   failed |= fractional_projection(PGXP_DEPTH_BUFFER);
   failed |= fifo_order();
   failed |= lwc2_sources();
   failed |= vertex_cache();
   failed |= patch_stores();
   failed |= patch_texture();
   PGXP_Shutdown();
   return failed;
}
