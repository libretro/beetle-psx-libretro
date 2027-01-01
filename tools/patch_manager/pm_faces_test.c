/* The faces of a model PATCH_MANAGER_FACES_PORT draws
 * (patch_manager/patch_manager_faces.c), on the host with the core's GTE,
 * on models made at random with every flag a call can have:
 *  - what it leaves in memory and in the GTE, summed over all of them, is
 *    what the code it stands for leaves, which this was taken from;
 *  - every page written to was told of before;
 *  - where values are followed, each word of a packet but its first is told
 *    of with what is in memory, a corner's with the place its corner had
 *    and a register's with the register's, and nothing else changes;
 *  - while PGXP is on, a corner placed once for its faces leaves of each
 *    place on the screen, in memory and in the processor's registers, what
 *    the GTE's for every face do, and as many vertices counted;
 *  - a request it cannot do (memory that is not lent, a count or an address
 *    no list has) changes nothing at all.
 *
 *   cc -std=gnu99 -O2 -I../../libretro-common/include -I../../mednafen \
 *      -I../.. -o pm_faces_test pm_faces_test.c \
 *      ../../patch_manager/patch_manager_faces.c -lm
 *   ./pm_faces_test [models] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../mednafen/psx/gte.c"
#include "../../patch_manager/patch_manager_faces.h"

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
/* What PGXP has of a place: where it truly is, and the how manyth */
typedef struct shadow
{
   float    at[3];
   uint32_t word, count;
} shadow_t;
static shadow_t sxy[3], cpu[4], packets[0x3000 / 4];
static uint32_t pushed;
void PGXP_pushSXYZ2f(float x, float y, float z, uint32_t v)
{
   sxy[0] = sxy[1];
   sxy[1] = sxy[2];
   sxy[2].at[0] = x;
   sxy[2].at[1] = y;
   sxy[2].at[2] = z;
   sxy[2].word  = v;
   sxy[2].count = pushed++;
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
   (void)v; (void)x; (void)y;
   return z;
}

#define MEM_BYTES 0x80000u
#define LIST      0x20000u
#define BASE      0x10000u
#define TABLE     0x30000u
#define PACKETS   0x60000u
#define REQ       0x7F000u
/* what the code this stands for leaves after MODELS models */
#define MODELS    20000u
#define SUM       0x44624B7Du

static uint8_t  mem[MEM_BYTES], was[MEM_BYTES];
static uint32_t told[MEM_BYTES >> 17], refuse_past = MEM_BYTES;
static uint32_t seed = 1;
static int      failures;

static uint32_t rnd(void)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return seed;
}

static void put(uint32_t a, uint32_t v)
{
   mem[a]     = (uint8_t)v;
   mem[a + 1] = (uint8_t)(v >> 8);
   mem[a + 2] = (uint8_t)(v >> 16);
   mem[a + 3] = (uint8_t)(v >> 24);
}

static uint32_t get(uint32_t a)
{
   return mem[a] | ((uint32_t)mem[a + 1] << 8) | ((uint32_t)mem[a + 2] << 16)
      | ((uint32_t)mem[a + 3] << 24);
}

static uint8_t *lend(void *user, uint32_t address, uint32_t bytes)
{
   const uint32_t a = address & 0x1FFFFFFFu;
   (void)user;
   return a < refuse_past && bytes <= refuse_past - a ? mem + a : NULL;
}

static void told_of(void *user, uint32_t address)
{
   const uint32_t page = (address & 0x1FFFFFFFu) >> 12;
   (void)user;
   told[page >> 5] |= 1u << (page & 31);
}

/* What follows the values: the corners read, and the words told of */
static uint32_t places[4];
static uint8_t  words_told[MEM_BYTES / 4];

static void moved(void *user, unsigned corner, unsigned reg, uint32_t value)
{
   (void)user;
   if (corner > 3 || reg < 12 || reg > 14 || GTE_ReadDR(reg) != value)
   {
      printf("FAIL: a corner is read that is not there\n");
      failures++;
      return;
   }
   places[corner] = value;
}

static void stored(void *user, unsigned from, uint32_t address,
      uint32_t value)
{
   const uint32_t a = address & 0x1FFFFFFFu;
   (void)user;
   if (       (a & 3) || a >= MEM_BYTES || get(a) != value
         || (from < 4 && places[from] != value)
         || (from >= 4 && from != PM_FACES_NONE
            && GTE_ReadDR(from - PM_FACES_REG) != value))
   {
      printf("FAIL: a word is told of that is not what it was\n");
      failures++;
      return;
   }
   words_told[a >> 2] = 1;
}

/* Each packet from a on to end: its words but the first told of */
static int packets_told(uint32_t a, uint32_t end)
{
   while (a < end)
   {
      uint32_t i, n = mem[a + 3];
      for (i = 1; i <= n; i++)
         if (!words_told[(a >> 2) + i])
            return 0;
      a += 4 * (n + 1);
   }
   return a == end;
}

static uint32_t sum(uint32_t s, const uint8_t *p, uint32_t n)
{
   while (n--)
      s = (s ^ *p++) * 16777619u;
   return s;
}

/* Where a face's corner is: mostly one of 64, now and then one CORNER_FAR from it,
 * or halfway to the next */
#define CORNER_FAR 0x2000u
static uint32_t corner_at(void)
{
   const uint32_t v = rnd() >> 9;
   return (v & 63) * 8 + ((v & 0x1C0) ? 0 : CORNER_FAR) + ((v & 0xE00) ? 0 : 4);
}

/* A model with up to 12 faces of each kind, the GTE set up to look at it,
 * and the request to draw it */
static void model(void)
{
   static const uint8_t bytes[4] = { 16, 20, 20, 24 };
   uint32_t a = LIST, i, k, n;
   uint32_t flags = rnd() & 0x1F8u, tint = rnd();

   for (i = 0; i < 2 * 64; i++)
   {
      const uint32_t at = BASE + 8 * (i & 63) + (i >> 6) * CORNER_FAR;
      put(at, ((rnd() >> 8) % 900 - 450) << 16
            | (((rnd() >> 8) % 1200 - 600) & 0xFFFFu));
      put(at + 4, ((rnd() >> 8) % 900 - 450) & 0xFFFFu);
   }
   for (k = 0; k < 4; k++)
   {
      n = (rnd() >> 7) % 13;
      put(a, (k & 1) ? n : n | (rnd() & 0xFFFF0000u));
      for (a += 4; n; n--, a += bytes[k])
      {
         for (i = 8; i < bytes[k]; i += 4)
            put(a + i, rnd());
         put(a, corner_at() | corner_at() << 16);
         put(a + 4, corner_at() | ((k & 1) ? corner_at() : rnd()) << 16);
      }
   }
   for (i = 0; i < 32; i++)
      GTE_WriteCR(i, rnd());
   for (i = 0; i < 32; i++)
      if (i != 15 && i != 28 && i < 30)
         GTE_WriteDR(i, rnd());
   /* turned little, before the screen */
   GTE_WriteCR(0, 0x0E00 | (rnd() & 0x3FF) << 16);
   GTE_WriteCR(1, (rnd() & 0x3FF) | (rnd() & 0x3FF) << 16);
   GTE_WriteCR(2, 0x0E00 | (rnd() & 0x3FF) << 16);
   GTE_WriteCR(3, (rnd() & 0x3FF) | (rnd() & 0x3FF) << 16);
   GTE_WriteCR(4, 0x0E00);
   GTE_WriteCR(5, (rnd() >> 8) % 800 - 400);
   GTE_WriteCR(6, (rnd() >> 8) % 600 - 300);
   GTE_WriteCR(7, (rnd() >> 8) % 3000);
   /* now and then so far that a sum could leave the accumulators */
   if (!(rnd() & 0x1F00))
      GTE_WriteCR(7, 0x7FFFFFFF);
   GTE_WriteCR(24, 160 << 16);
   GTE_WriteCR(25, 83 << 16);
   GTE_WriteCR(26, 512);
   GTE_WriteCR(29, 0x155);
   GTE_WriteCR(30, 0x100);
   if (rnd() & 0x100)
      tint &= 0xFFFF0000u;
   if (rnd() & 0x100)
      tint &= 0xFFFF0FFFu;
   put(REQ + 4 * PM_FACES_OP, 1);
   put(REQ + 4 * PM_FACES_LIST, 0x80000000u | LIST);
   /* (across the end of a page, mostly) */
   put(REQ + 4 * PM_FACES_TABLE, 0x80000000u | (TABLE + (rnd() & 0xFFCu)));
   put(REQ + 4 * PM_FACES_SHIFT, 2 + (rnd() >> 9 & 3));
   put(REQ + 4 * PM_FACES_AT, 0x80000000u | (PACKETS + (rnd() & 0xFFCu)));
   put(REQ + 4 * PM_FACES_FLAGS, flags);
   put(REQ + 4 * PM_FACES_UV, rnd() & 0xFFFFu);
   put(REQ + 4 * PM_FACES_TINT, tint);
   put(REQ + 4 * PM_FACES_PAGE, rnd() & 0xFFFFu);
   put(REQ + 4 * PM_FACES_CLUT, rnd() & 0xFFFF0000u);
   put(REQ + 4 * PM_FACES_BASE, 0x80000000u | BASE);
   put(REQ + 4 * PM_FACES_TURNED, rnd() & 0x100 ? 0xFFFFFFFFu : 0);
   put(REQ + 4 * PM_FACES_ALL, rnd() & 0xFFFFu);
   put(REQ + 4 * PM_FACES_SHOWN, rnd() & 0xFFFFu);
}

static shadow_t *shadow_of(uint32_t address)
{
   const uint32_t a = (address & 0x1FFFFFFFu) - PACKETS;
   return a < sizeof(packets) / sizeof(packets[0]) * 4 ? &packets[a / 4]
      : &packets[0];
}

/* The places followed from the GTE, as a game's own code is */
static void moved_shadow(void *user, unsigned corner, unsigned reg,
      uint32_t value)
{
   (void)user; (void)value;
   cpu[corner] = sxy[reg - 12];
}

static void stored_shadow(void *user, unsigned from, uint32_t address,
      uint32_t value)
{
   (void)user; (void)value;
   if (from < 4)
      *shadow_of(address) = cpu[from];
   else
      memset(shadow_of(address), 0, sizeof(shadow_t));
}

static void corner_shadow(void *user, unsigned nth, uint32_t address,
      const gte_place_t *place, uint32_t count)
{
   shadow_t *s = address ? shadow_of(address) : &cpu[nth];
   (void)user;
   memcpy(s->at, place->precise, sizeof(s->at));
   s->word  = place->xy;
   s->count = pushed + count;
}

static void counted(void *user, uint32_t corners)
{
   (void)user;
   pushed += corners;
}

/* One model with each face's corners through the GTE, and with each placed
 * once */
static void both_ways(pm_faces_mem_t *m)
{
   static uint8_t  first[MEM_BYTES];
   static shadow_t sxy_was[3], cpu_was[4], was_packets[0x3000 / 4];
   uint32_t gte[65], gte_first[65], pushed_was = pushed, pushed_first;
   model();
   memcpy(was, mem, sizeof(mem));
   memcpy(sxy_was, sxy, sizeof(sxy));
   memcpy(cpu_was, cpu, sizeof(cpu));
   memset(packets, 0, sizeof(packets));
   GTE_Keep(gte);
   gMode     = PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION;
   m->moved  = moved_shadow;
   m->stored = stored_shadow;
   m->whole  = 1;
   pm_faces_run(m, 0x80000000u | REQ);
   GTE_Keep(gte_first);
   memcpy(first, mem, sizeof(mem));
   memcpy(was_packets, packets, sizeof(packets));
   {
      shadow_t cpu_first[4], sxy_first[3];
      memcpy(cpu_first, cpu, sizeof(cpu));
      memcpy(sxy_first, sxy, sizeof(sxy));
      pushed_first = pushed;

      GTE_PutBack(gte);
      memcpy(mem, was, sizeof(mem));
      memcpy(sxy, sxy_was, sizeof(sxy));
      memcpy(cpu, cpu_was, sizeof(cpu));
      memset(packets, 0, sizeof(packets));
      pushed     = pushed_was;
      m->whole   = 0;
      m->corner  = corner_shadow;
      m->counted = counted;
      pm_faces_run(m, 0x80000000u | REQ);
      GTE_Keep(gte);
      if (       memcmp(first, mem, sizeof(mem))
            || memcmp(gte, gte_first, sizeof(gte)))
      {
         printf("FAIL: a model is drawn otherwise with PGXP\n");
         failures++;
      }
      if (       memcmp(was_packets, packets, sizeof(packets))
            || memcmp(cpu_first, cpu, sizeof(cpu))
            || memcmp(sxy_first, sxy, sizeof(sxy)) || pushed != pushed_first)
      {
         printf("FAIL: PGXP has other places of corners placed once\n");
         failures++;
      }
   }
   gMode      = 0;
   m->moved   = NULL;
   m->stored  = NULL;
   m->corner  = NULL;
   m->counted = NULL;
}

static void refused(const pm_faces_mem_t *m, const char *what)
{
   uint32_t before[65], after[65];
   memcpy(was, mem, sizeof(mem));
   GTE_Keep(before);
   if (pm_faces_run(m, 0x80000000u | REQ))
   {
      printf("FAIL: %s is done\n", what);
      failures++;
   }
   GTE_Keep(after);
   if (memcmp(was, mem, sizeof(mem)) || memcmp(before, after, sizeof(before)))
   {
      printf("FAIL: %s changes something\n", what);
      failures++;
   }
}

#ifndef FACES_RUN
#define FACES_RUN(m) pm_faces_run((m), 0x80000000u | REQ)
#endif

int main(int argc, char **argv)
{
   uint32_t models = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : MODELS;
   uint32_t s = 2166136261u, i, j, all = 0, shown = 0, gte[65];
   static const uint32_t wide = 1;
   pm_faces_mem_t m;
   m.lend  = lend;
   m.write = told_of;
   m.user  = NULL;
   m.corner  = NULL;
   m.counted = NULL;
   m.whole   = 0;
   patch_manager_widescreen_word = &wide;
   GTE_Init();
   GTE_Power();
   for (i = 0; i < models && !failures; i++)
   {
      model();
      /* a third of them in a wider picture */
      patch_manager_widescreen_scale = i % 3 == 2 ? 49152 : 0;
      all   -= get(REQ + 4 * PM_FACES_ALL);
      shown -= get(REQ + 4 * PM_FACES_SHOWN);
      memcpy(was, mem, sizeof(mem));
      memset(told, 0, sizeof(told));
      memset(words_told, 0, sizeof(words_told));
      j        = get(REQ + 4 * PM_FACES_AT) & 0x1FFFFFFFu;
      m.moved  = (i & 1) ? moved : NULL;
      m.stored = (i & 1) ? stored : NULL;
      if (!FACES_RUN(&m))
      {
         printf("FAIL: model %lu is not done\n", (unsigned long)i);
         failures++;
      }
      if ((i & 1) && !packets_told(j,
               get(REQ + 4 * PM_FACES_AT) & 0x1FFFFFFFu))
      {
         printf("FAIL: a packet's word is not told of\n");
         failures++;
      }
      all   += get(REQ + 4 * PM_FACES_ALL);
      shown += get(REQ + 4 * PM_FACES_SHOWN);
      for (j = 0; j < REQ >> 12; j++)
         if (!(told[j >> 5] >> (j & 31) & 1)
               && memcmp(was + (j << 12), mem + (j << 12), 0x1000))
         {
            printf("FAIL: page %lx is written untold\n", (unsigned long)j);
            failures++;
         }
      GTE_Keep(gte);
      for (j = 0; j < 65; j++)
         s = (s ^ gte[j]) * 16777619u;
      s = sum(s, mem + TABLE, 0x10000u);
      s = sum(s, mem + PACKETS, 0x3000u);
      s = sum(s, mem + REQ, PM_FACES_WORDS * 4);
   }
   if (models == MODELS && s != SUM)
   {
      printf("FAIL: the faces drawn: %08lx, not %08lx\n", (unsigned long)s,
            (unsigned long)SUM);
      failures++;
   }
   if (shown < all / 20 || shown > all - all / 20)
   {
      printf("FAIL: %lu of %lu triangles drawn\n", (unsigned long)shown,
            (unsigned long)all);
      failures++;
   }

   for (i = 0; i < models / 4 && !failures; i++)
   {
      patch_manager_widescreen_scale = i % 3 == 2 ? 49152 : 0;
      both_ways(&m);
   }

   model();
   put(REQ, 2);
   refused(&m, "an op there is not");
   model();
   put(LIST, 0xFFFFu);
   refused(&m, "a count below nothing");
   model();
   put(REQ + 4 * PM_FACES_AT, 0x80000002u | PACKETS);
   refused(&m, "a packet between words");
   model();
   put(LIST, 5);
   put(REQ + 4 * PM_FACES_AT, 0x80000000u | (MEM_BYTES - 16));
   refused(&m, "packets past the memory");
   model();
   put(REQ + 4 * PM_FACES_TABLE, 0x1F800000u);
   refused(&m, "a table that is not lent");
   model();
   put(REQ + 4 * PM_FACES_BASE, 0x80000100u);
   refused(&m, "corners that may lie before the memory");
   if (failures)
      return 1;
   printf("pm_faces: ok (%lu models, %lu of %lu triangles drawn, %08lx)\n",
         (unsigned long)models, (unsigned long)shown, (unsigned long)all,
         (unsigned long)s);
   return 0;
}
