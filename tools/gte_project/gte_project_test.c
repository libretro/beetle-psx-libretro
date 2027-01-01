/* RTPS and RTPT keep what a vertex leaves for the one after it out of the
 * registers (ProjectVertices in mednafen/psx/gte.c). Every register and
 * flag has to be what the vertices one by one give, and so has all that PGXP
 * is told of each while it is on: the GTE is built in here with a PGXP that
 * only writes that down, and each command is run both ways from the same
 * registers, drawn at random around the ends of every range there is.
 *
 * With "bench" the time of a command either way is shown.
 *
 * usage: gte_project_test [seed] [commands] [bench] */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../../mednafen/psx/gte.c"

/* What the GTE has from the rest of the core */
uint32_t        gMode;
uint8_t         widescreen_hack;
uint8_t         widescreen_hack_aspect_ratio_setting;
bool            psx_gte_overclock;
int             psx_pgxp_fog;
uint32_t        patch_manager_widescreen_scale;
const uint32_t *patch_manager_widescreen_word;
MultiAccessSizeMem *MainRAM;

int MDFNSS_StateAction(void *st, int load, int data_only,
      SFORMAT *sf, const char *name)
{
   (void)st; (void)load; (void)data_only; (void)sf; (void)name;
   return 1;
}
void PGXP_GTE_SetFogContext(float pre_r, float pre_g, float pre_b,
      float fc_r, float fc_g, float fc_b, float t)
{
   (void)pre_r; (void)pre_g; (void)pre_b;
   (void)fc_r; (void)fc_g; (void)fc_b; (void)t;
}
void PGXP_pushRGBf(float r, float g, float b, uint32_t v)
{
   (void)r; (void)g; (void)b; (void)v;
}
/* What PGXP is told: vertices, a picture's, and the depth there then */
static struct
{
   float    at[8][3];
   uint32_t word[8], depth[8];
   unsigned n;
} told, told_one;
static void tell(float x, float y, float z, uint32_t v)
{
   if (told.n < 8)
   {
      told.at[told.n][0]  = x;
      told.at[told.n][1]  = y;
      told.at[told.n][2]  = z;
      told.word[told.n]   = v;
      told.depth[told.n] = GTE_ReadDR(19);
   }
   told.n++;
}
void PGXP_pushSXYZ2f(float x, float y, float z, uint32_t v)
{
   tell(x, y, z, v);
}
int PGXP_NCLIP_valid(uint32_t a, uint32_t b, uint32_t c)
{
   (void)a; (void)b; (void)c;
   return 0;
}
int PGXP_NCLIP_sign(void) { return 0; }
int PGXP_NCLIP_screen_sign(void) { return 0; }
int patch_manager_near_front(const uint8_t *ram, const uint32_t *dr,
      const uint32_t *cr)
{
   (void)ram; (void)dr; (void)cr;
   return 0;
}

int patch_manager_take_winding(uint8_t *ram)
{
   (void)ram;
   return 0;
}
void patch_manager_project_terrain(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc)
{
   (void)ram; (void)instr; (void)vx; (void)rotation; (void)acc;
}
int patch_manager_project_far(void)
{
   return 0;
}
float PGXP_PictureVertex(uint32_t v, float x, float y, float z)
{
   tell(x, y, z, v);
   return z;
}

/* RTPS and RTPT a vertex at a time */
static void one_by_one(uint32_t instr)
{
   const unsigned count = (instr & 0x3F) == 0x30 ? 3 : 1;
   unsigned i;
   DECODE_FIELDS;

   FLAGS = 0;
   for (i = 0; i < count; i++)
   {
      int64_t acc[3], h_div_sz;
      MultiplyMatrixByVector_PT(Matrices_Rot, i, CRVectors_T, sf, lm, acc);
      h_div_sz = Divide(H, Z_FIFO(3));
      TransformXY(h_div_sz, acc, instr);
      if (i == count - 1)
         TransformDQ(h_div_sz);
   }
   if (FLAGS & 0x7f87e000)
      FLAGS |= 1u << 31;
   CR[31] = FLAGS;
}

static uint32_t rng = 1;

static uint32_t rnd(void)
{
   rng ^= rng << 13;
   rng ^= rng >> 17;
   rng ^= rng << 5;
   return rng;
}

/* A word with its interesting values more often than chance has them */
static uint32_t rnd_word(void)
{
   static const uint32_t ends[] = {
      0u, 1u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x80008000u,
      0x7FFF7FFFu, 0x80007FFFu, 0x7FF00000u, 0x7FF00001u, 0x80100000u,
      0x800FFFFFu, 0x7FEFFFFFu, 0x00010000u, 0x0000FFFFu, 0x10001000u
   };
   const uint32_t r = rnd();

   switch (r & 7)
   {
      case 0:
         return ends[(r >> 8) & 15];
      case 1:
         return ends[(r >> 8) & 15] + ((r >> 16) & 7) - 3;
      case 2:
      case 3:
         return (uint32_t)((int32_t)rnd() >> (r >> 27));
      case 4: /* two halves a game would have */
         return ((rnd() & 0x1FFFu) - 0x1000u) << 16
            | (((rnd() & 0x1FFFu) - 0x1000u) & 0xFFFFu);
      default:
         return rnd();
   }
}

static double seconds(void)
{
   return (double)clock() / CLOCKS_PER_SEC;
}

int main(int argc, char **argv)
{
   static const uint32_t ops[] = {
      0x4A280030u, 0x4A180001u, 0x4A280430u, 0x4A200030u, 0x4A180401u
   };
   static const uint32_t modes[] = {
      0, PGXP_MODE_MEMORY | PGXP_MODE_GTE, PGXP_MODE_PATCH,
      PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_DEPTH_NORMALIZATION
         | PGXP_TEXTURE_CORRECTION
   };
   uint32_t regs[65], one[65], many[65];
   unsigned long n, count = argc > 2 ? strtoul(argv[2], NULL, 0) : 4000000ul;
   unsigned long quick = 0;
   unsigned i;

   if (argc > 1)
      rng = (uint32_t)strtoul(argv[1], NULL, 0) * 2654435761u | 1u;
   GTE_Init();
   GTE_Power();

   for (n = 0; n < count; n++)
   {
      const uint32_t op = ops[(rnd() >> 5) % 5];
      for (i = 0; i < 64; i++)
         regs[i] = rnd_word();
      regs[64] = 0;
      /* mostly a scene's: the translation and the screen in their ranges */
      if (rnd() & 0x300)
      {
         for (i = 5; i < 8; i++)
            regs[32 + i] = (uint32_t)((int32_t)rnd() >> 16);
         regs[32 + 24] = (rnd() & 0x3FFu) << 16;
         regs[32 + 25] = (rnd() & 0x1FFu) << 16;
         regs[32 + 26] = rnd() & 0x7FFu;
      }
      widescreen_hack = (rnd() & 0x700) == 0;
      widescreen_hack_aspect_ratio_setting = (int)((rnd() >> 9) % 7);

      gMode = modes[(rnd() >> 9) & 3];
      memset(&told, 0, sizeof(told));
      GTE_PutBack(regs);
      one_by_one(op);
      GTE_Keep(one);
      told_one = told;
      GTE_PutBack(regs);
      if (ProjectVertices(op, (op & 0x3F) == 0x30 ? 3 : 1))
         quick++;
      memset(&told, 0, sizeof(told));
      GTE_PutBack(regs);
      if (GTE_Instruction(op) != ((op & 0x3F) == 0x30 ? 22 : 14))
      {
         printf("[gte_project] command %08x: the time differs: FAIL\n",
               (unsigned)op);
         return 1;
      }
      GTE_Keep(many);
      for (i = 0; i < 65; i++)
         if (one[i] != many[i])
         {
            printf("[gte_project] command %08x, number %lu: register %u is"
                  " %08x, not %08x: FAIL\n", (unsigned)op, n, i,
                  (unsigned)many[i], (unsigned)one[i]);
            return 1;
         }
      if (memcmp(&told, &told_one, sizeof(told)))
      {
         printf("[gte_project] command %08x, number %lu: PGXP is told of"
               " %g %g %g %08x, not %g %g %g %08x: FAIL\n", (unsigned)op, n,
               told.at[0][0], told.at[0][1], told.at[0][2],
               (unsigned)told.word[0], told_one.at[0][0], told_one.at[0][1],
               told_one.at[0][2], (unsigned)told_one.word[0]);
         return 1;
      }
   }
   if (quick < count / 4)
   {
      printf("[gte_project] only %lu of %lu went the way tested: FAIL\n",
            quick, count);
      return 1;
   }
   printf("[gte_project] %lu commands, %lu of them at once: OK\n", count,
         quick);

   if (argc > 3)
   {
      unsigned way;

      for (i = 0; i < 65; i++)
         regs[i] = 0;
      for (i = 0; i < 6; i++)
         regs[i] = 0x00400020u + i * 0x00110007u;
      regs[32] = regs[34] = regs[36] = 0x1000u;
      regs[39] = 0x800u;
      regs[56] = 160u << 16;
      regs[57] = 120u << 16;
      regs[58] = 0x200u;
      widescreen_hack = false;
      for (way = 0; way < 2; way++)
      {
         double t;

         gMode = 0;
         GTE_PutBack(regs);
         t = seconds();
         for (n = 0; n < 20000000ul; n++)
         {
            if (way)
               GTE_Instruction(0x4A280030u);
            else
               one_by_one(0x4A280030u);
         }
         t = seconds() - t;
         printf("[gte_project] %s: %.1f ns\n", way ? "at once" : "one by one",
               t / 20000000.0 * 1e9);
      }
   }
   return 0;
}
