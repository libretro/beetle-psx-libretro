/* The drawing order patch code for the R3000 gives split terrain and two
 * kinds of object (patch_manager/scus94228/geometry.S), from the words the
 * core installs, run here for each version of the program:
 *  - which faces are split, and which of those keep the whole face's place;
 *  - a face's place in the ordering table, in an empty bucket and in one
 *    with packets, and its pieces there when others came in between;
 *  - the texture grid of a close wall and the depth of a lower floor;
 *  - a split quad's priority at an edge with no neighbour;
 *  - an object's offset by its model;
 *  - the mark on the projection of an ordinary and of a scaled corner.
 * A register read right behind its load fails as well, and a write to
 * anywhere a hook has no business in.
 *
 *   cc -std=c89 -Wall -o terrain_order_test terrain_order_test.c
 *   ./terrain_order_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned region;
#define REGION(us, eu, jp) (region == 0 ? (us) : region == 1 ? (eu) : (jp))
#include "../../patch_manager/scus94228/regions.h"
#include "../../patch_manager/scus94228/geometry_code.h"

#define CODE_WORDS (sizeof(spyro_us_geometry_code) / sizeof(uint32_t))
#define NEAR_WORDS (sizeof(spyro_us_near_code) / sizeof(uint32_t))
#define BLOCK      0x200000u

enum
{
   AT = 1, V0, V1, A0, A1, A2, A3, T0, T1, T2, T3, T4, T5, T6, T7,
   S0, S1, S2, S3, S4, S5, S6, S7, T8, T9, K0, K1, GP, SP, FP, RA
};

/* The game's memory, and the patch's from 0x00800000 */
static uint8_t  mem[2][BLOCK];
static uint32_t reg[32], before[32];
static uint32_t gte_z;            /* control register 15 */
static uint32_t gte_command;
static unsigned loading;          /* the register a load has yet to reach */
static uint32_t loaded;
static int      failures, checks;
static const char *what;

/* Where the code may write */
#define SPANS 6
static uint32_t span_lo[SPANS], span_hi[SPANS];
static unsigned spans;

static void check(int ok, const char *text)
{
   checks++;
   if (!ok)
   {
      failures++;
      printf("FAIL version %u, %s: %s\n", region, what, text);
   }
}

static uint8_t *at(uint32_t a)
{
   static uint8_t none[4];
   uint32_t p = a & 0x1fffffffu;
   if (p < BLOCK)
      return mem[0] + p;
   if (p - 0x800000u < BLOCK)
      return mem[1] + (p - 0x800000u);
   check(0, "an address with no memory");
   return none;
}

static uint32_t rd(uint32_t a, unsigned bytes)
{
   const uint8_t *p = at(a);
   uint32_t v = 0;
   if (a & (bytes - 1))
      check(0, "a load that is not aligned");
   while (bytes--)
      v = v << 8 | p[bytes];
   return v;
}

static void wr(uint32_t a, uint32_t v, unsigned bytes)
{
   uint8_t *p = at(a);
   unsigned i;
   if (a & (bytes - 1))
      check(0, "a store that is not aligned");
   for (i = 0; i < bytes; i++, v >>= 8)
      p[i] = (uint8_t)v;
}

static void code_store(uint32_t a, uint32_t v, unsigned bytes)
{
   uint32_t p = a & 0x1fffffffu;
   unsigned i;
   for (i = 0; i < spans; i++)
      if (p >= span_lo[i] && p + bytes <= span_hi[i])
         break;
   if (i == spans)
      check(0, "a store outside the hook's own data");
   wr(a, v, bytes);
}

static void allow(uint32_t a, uint32_t bytes)
{
   span_lo[spans] = a & 0x1fffffffu;
   span_hi[spans] = (a & 0x1fffffffu) + bytes;
   spans++;
}

static uint32_t get(unsigned r)
{
   if (r && r == loading)
      check(0, "a register read before its load is done");
   return reg[r];
}

static void set(unsigned r, uint32_t v)
{
   if (r == loading)
      loading = 0;
   if (r)
      reg[r] = v;
}

/* From pc until the code is left. What is behind the last jump is run as
 * well. Returns where it went. */
static uint32_t run(uint32_t pc)
{
   uint32_t next = pc + 4;
   unsigned steps;
   loading     = 0;
   gte_command = 0;
   memcpy(before, reg, sizeof(before));
   for (steps = 0; steps < 20000; steps++)
   {
      uint32_t w, after = next + 4;
      uint32_t simm, s, t;
      unsigned op, rs, rt, rd_, sh;
      unsigned had = 0, had_reg = 0;
      uint32_t had_value = 0;

      if (pc - SPYRO_GEOMETRY_CODE >= 4 * CODE_WORDS &&
            pc - SPYRO_NEAR_CODE >= 4 * NEAR_WORDS)
      {
         if (loading)
            reg[loading] = loaded;
         loading = 0;
         return pc;
      }
      w    = rd(pc, 4);
      op   = w >> 26;
      rs   = w >> 21 & 31;
      rt   = w >> 16 & 31;
      rd_  = w >> 11 & 31;
      sh   = w >> 6 & 31;
      simm = (w & 0xffffu) | (w & 0x8000u ? 0xffff0000u : 0);

      switch (op)
      {
         case 0x00:
            switch (w & 63)
            {
               case 0x00: set(rd_, get(rt) << sh); break;
               case 0x02: set(rd_, get(rt) >> sh); break;
               case 0x03:
                  t = get(rt);
                  set(rd_, t >> sh | (t >> 31 && sh ? ~0u << (32 - sh) : 0));
                  break;
               case 0x04: s = get(rs); set(rd_, get(rt) << (s & 31)); break;
               case 0x21: s = get(rs); set(rd_, s + get(rt)); break;
               case 0x23: s = get(rs); set(rd_, s - get(rt)); break;
               case 0x24: s = get(rs); set(rd_, s & get(rt)); break;
               case 0x25: s = get(rs); set(rd_, s | get(rt)); break;
               case 0x26: s = get(rs); set(rd_, s ^ get(rt)); break;
               case 0x2a:
                  s = get(rs) ^ 0x80000000u;
                  set(rd_, s < (get(rt) ^ 0x80000000u));
                  break;
               case 0x2b: s = get(rs); set(rd_, s < get(rt)); break;
               default:   check(0, "an instruction this does not know"); return 0;
            }
            break;
         case 0x01:
            s = get(rs) >> 31;
            if (rt > 1)
            {
               check(0, "an instruction this does not know");
               return 0;
            }
            if (s != rt)
               after = next + (simm << 2);
            break;
         case 0x02:
            after = (next & 0xf0000000u) | (w & 0x3ffffffu) << 2;
            break;
         case 0x04: s = get(rs); if (s == get(rt)) after = next + (simm << 2); break;
         case 0x05: s = get(rs); if (s != get(rt)) after = next + (simm << 2); break;
         case 0x06: s = get(rs); if (!s || s >> 31) after = next + (simm << 2); break;
         case 0x07: s = get(rs); if (s && !(s >> 31)) after = next + (simm << 2); break;
         case 0x09: set(rt, get(rs) + simm); break;
         case 0x0a:
            set(rt, (get(rs) ^ 0x80000000u) < (simm ^ 0x80000000u));
            break;
         case 0x0b: set(rt, get(rs) < simm); break;
         case 0x0c: set(rt, get(rs) & (w & 0xffffu)); break;
         case 0x0d: set(rt, get(rs) | (w & 0xffffu)); break;
         case 0x0e: set(rt, get(rs) ^ (w & 0xffffu)); break;
         case 0x0f: set(rt, w << 16); break;
         case 0x12:
            if (rs & 16)
               gte_command = w;
            else if (rs == 2 && (rd_ == 15 || rd_ == 26))
            {
               had = 1; had_reg = rt; had_value = rd_ == 15 ? gte_z : 256;
            }
            else
            {
               check(0, "an instruction this does not know");
               return 0;
            }
            break;
         case 0x23: had = 1; had_reg = rt; had_value = rd(get(rs) + simm, 4); break;
         case 0x24: had = 1; had_reg = rt; had_value = rd(get(rs) + simm, 1); break;
         case 0x25: had = 1; had_reg = rt; had_value = rd(get(rs) + simm, 2); break;
         case 0x28: s = get(rs); code_store(s + simm, get(rt), 1); break;
         case 0x29: s = get(rs); code_store(s + simm, get(rt), 2); break;
         case 0x2b: s = get(rs); code_store(s + simm, get(rt), 4); break;
         default:
            check(0, "an instruction this does not know");
            return 0;
      }
      if (loading)
         reg[loading] = loaded;
      loading = had ? had_reg : 0;
      loaded  = had_value;
      pc      = next;
      next    = after;
   }
   check(0, "the code does not end");
   return 0;
}

/* Every register but these is as it was */
static void kept(const unsigned *changed, unsigned n)
{
   unsigned i, k;
   for (i = 1; i < 32; i++)
   {
      for (k = 0; k < n && changed[k] != i; k++);
      if (k == n && reg[i] != before[i])
      {
         char text[48];
         sprintf(text, "register %u is not as it was", i);
         check(0, text);
      }
   }
}

static void fresh(void)
{
   const uint32_t *code = region == 0 ? spyro_us_geometry_code
         : region == 1 ? spyro_eu_geometry_code : spyro_jp_geometry_code;
   const uint32_t *near_code = region == 0 ? spyro_us_near_code
         : region == 1 ? spyro_eu_near_code : spyro_jp_near_code;
   unsigned i;
   memset(mem, 0, sizeof(mem));
   for (i = 0; i < CODE_WORDS; i++)
      wr(SPYRO_GEOMETRY_CODE + 4 * i, code[i], 4);
   for (i = 0; i < NEAR_WORDS; i++)
      wr(SPYRO_NEAR_CODE + 4 * i, near_code[i], 4);
   for (i = 1; i < 32; i++)
      reg[i] = 0x11110000u + i * 0x101u;
   reg[0] = 0;
   spans  = 0;
   gte_z  = 0;
}

/* ------------------------------------------------ terrain faces */

#define BUCKETS 0x80100000u   /* pairs: the last packet, the first */
#define STATUS  0x80120000u   /* a byte for each face, 0x2000 of them */
#define QUEUE   0x80130000u
#define XY(x, y) (((uint32_t)(y) & 0xffffu) << 16 | ((uint32_t)(x) & 0xffffu))

static void face_start(void)
{
   fresh();
   wr(SPYRO_GEOMETRY_PARAM, 1u << 30, 4);
   allow(BUCKETS, 0x4000);
   allow(STATUS, 0x2000);
   allow(QUEUE, 0x1000);
   allow(SPYRO_ARENA_FIRST, SPYRO_ARENA_SECOND - SPYRO_ARENA_FIRST);
   /* What an earlier picture left there */
   memset(at(SPYRO_ARENA_FIRST), 0x5a, 0x1000);
   reg[GP] = QUEUE;
   reg[FP] = SPYRO_ARENA_FIRST;
   reg[S4] = BUCKETS;
   reg[T9] = 0x00123400u;
}

/* A face of this priority and depth at the hook, its corners on screen */
static void face_set(unsigned face, unsigned priority, unsigned depth)
{
   reg[A1] = XY(10, 20);
   reg[A2] = XY(100, 20);
   reg[T0] = XY(10, 90);
   reg[A3] = XY(100, 90);
   reg[T5] = priority << 3;
   reg[T2] = depth << 7;
   reg[AT] = reg[V0] = reg[V1] = reg[A0] = depth << 5;
   reg[T1] = 0;
   reg[S1] = 0x80140010u + 16 * face;
   reg[S6] = STATUS + face + 1;
}

static uint32_t bucket(unsigned priority, unsigned depth)
{
   return BUCKETS + 8 * (4 * priority + depth);
}

/* What the game does with a packet at the cursor: the link before it gets
 * its address, and it is the last one */
static void append(uint32_t pair, uint32_t words)
{
   uint32_t last = rd(pair, 4);
   if (last)
      wr(last, (rd(last, 4) & 0xff000000u) | (reg[FP] & 0xffffffu), 4);
   else
      wr(pair + 4, reg[FP], 4);
   wr(pair, reg[FP], 4);
   reg[FP] += 4 + 4 * words;
}

static uint32_t packet(uint32_t pair, uint32_t words)
{
   uint32_t p = reg[FP];
   wr(p, words << 24, 4);
   append(pair, words);
   return p;
}

static const struct piece_hook
{
   uint32_t pc, resume;
   unsigned pair, tag;
} pieces[4] = {
   {SPYRO_QUAD_EDGE,      0x80027d4cu, T3, V1},
   {SPYRO_QUAD_PIECE,     0x80027ef8u, T0, V1},
   {SPYRO_TRIANGLE_EDGE,  0x800283acu, T3, V1},
   {SPYRO_TRIANGLE_PIECE, 0x8002854cu, A0, V0}
};

static uint32_t links_of(unsigned face, int triangle)
{
   uint32_t pc;
   unsigned changed[3];
   changed[0] = S3; changed[1] = T3; changed[2] = T6;
   reg[T5] = STATUS + face;
   reg[S0] = 0x12345655u;
   pc = run(triangle ? SPYRO_TRIANGLE_LINKS : SPYRO_QUAD_LINKS);
   check(pc == (triangle ? SPYRO_TERRAIN(0x80028274u)
            : SPYRO_TERRAIN(0x80027c04u)), "the face goes on");
   check(reg[T6] == 0x55u, "the texture number is as the game has it");
   kept(changed, 3);
   return reg[S3];
}

static uint32_t piece(unsigned hook, uint32_t links, uint32_t pair)
{
   const struct piece_hook *h = &pieces[hook];
   uint32_t p = reg[FP], pc;
   unsigned changed[2];
   int own = links && !(links >> 31);
   changed[0]  = h->pair;
   changed[1]  = h->tag;
   reg[S3]     = links;
   reg[h->pair] = pair;
   reg[h->tag] = 9u << 24;
   pc = run(h->pc);
   check(pc == SPYRO_TERRAIN(h->resume) + (own ? 4 : 0),
         "a piece goes on where its tag is written");
   check(rd(p, 4) >> 24 == 9, "a piece keeps its length");
   check(reg[h->pair] == (own ? links : pair), "a piece goes to its own place");
   kept(changed, 2);
   append(reg[h->pair], 9);
   return p;
}

/* The bucket from its first packet to its last is these */
static void order_is(uint32_t pair, const uint32_t *want, unsigned n)
{
   uint32_t p = rd(pair + 4, 4) & 0xffffffu;
   unsigned i;
   for (i = 0; i < n; i++)
   {
      if (p != (want[i] & 0xffffffu))
      {
         check(0, "packets are in the order of their faces");
         return;
      }
      p = rd(p, 4) & 0xffffffu;
   }
   check(!p, "the bucket ends at its last packet");
   check((rd(pair, 4) & 0xffffffu) == (want[n - 1] & 0xffffffu),
         "the bucket's last packet is its last");
}

static void choice_test(void)
{
   static const struct
   {
      const char *name;
      uint32_t a1, a2, t0, a3, t5, param, mode;
      int exit[2];     /* quad, triangle: 0 whole, 1 split, 2 in its place */
   } cases[] = {
      {"a face on screen", XY(10, 20), XY(100, 20), XY(10, 90), XY(100, 90),
         0x10, 1u << 30, 0, {2, 2}},
      {"a face that is not to be split", XY(10, 20), XY(100, 20), XY(10, 90),
         XY(100, 90), 0x50, 1u << 30, 0, {0, 0}},
      {"no perspective correction", XY(10, 20), XY(100, 20), XY(10, 90),
         XY(100, 90), 0x10, 0, 0, {1, 1}},
      {"the first priority", XY(10, 20), XY(100, 20), XY(10, 90),
         XY(100, 90), 0x08, 1u << 30, 0, {1, 1}},
      {"a film", XY(10, 20), XY(100, 20), XY(10, 90), XY(100, 90),
         0x10, 1u << 30, 14, {1, 1}},
      {"1023 wide", XY(-500, 20), XY(523, 20), XY(-500, 90), XY(523, 90),
         0x10, 1u << 30, 0, {2, 2}},
      {"1024 wide", XY(-500, 20), XY(524, 20), XY(-500, 90), XY(524, 90),
         0x10, 1u << 30, 0, {1, 1}},
      {"511 high", XY(10, -200), XY(100, -200), XY(10, 311), XY(100, 311),
         0x10, 1u << 30, 0, {2, 2}},
      {"512 high", XY(10, -200), XY(100, -200), XY(10, 312), XY(100, 312),
         0x10, 1u << 30, 0, {1, 1}},
      {"the left end of the screen's range", XY(-1024, 20), XY(-900, 20),
         XY(-1000, 90), XY(-900, 90), 0x10, 1u << 30, 0, {1, 1}},
      {"one short of it", XY(-1023, 20), XY(-900, 20), XY(-1000, 90),
         XY(-900, 90), 0x10, 1u << 30, 0, {2, 2}},
      {"the lower end of the screen's range", XY(10, 900), XY(100, 900),
         XY(10, 1000), XY(100, 1023), 0x10, 1u << 30, 0, {1, 1}},
      {"a quad's own corner at the end", XY(600, 20), XY(700, 20),
         XY(1023, 90), XY(700, 90), 0x10, 1u << 30, 0, {1, 2}}
   };
   unsigned i, tri;
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (tri = 0; tri < 2; tri++)
      {
         uint32_t pc, want;
         int kind = cases[i].exit[tri];
         what = cases[i].name;
         face_start();
         face_set(5, 2, 3);
         reg[A1] = cases[i].a1;
         reg[A2] = cases[i].a2;
         reg[T0] = cases[i].t0;
         reg[A3] = cases[i].a3;
         reg[T5] = cases[i].t5;
         wr(SPYRO_GEOMETRY_PARAM, cases[i].param, 4);
         wr(SPYRO_MODE, cases[i].mode, 4);
         pc = run(tri ? SPYRO_TRIANGLE : SPYRO_QUAD);
         if (kind == 2)
            want = SPYRO_TERRAIN(0x80026b74u);
         else if (kind == 1)
            want = tri ? SPYRO_TERRAIN(0x8002728cu) : SPYRO_TERRAIN(0x80026d3cu);
         else
            want = tri ? SPYRO_TERRAIN(0x80027310u) : SPYRO_TERRAIN(0x80026db8u);
         check(pc == want, tri ? "a triangle's way" : "a quad's way");
         check(rd(STATUS + 5, 1) == (kind == 2 ? 6u : 0u), "the face's status");
         if (kind != 2)
         {
            unsigned changed[] = {T3, T4, T2};
            check(reg[T3] == (reg[T9] & 1), "what the game's delay slot left");
            check(reg[FP] == SPYRO_ARENA_FIRST && reg[GP] == QUEUE,
                  "nothing is queued");
            /* The first priority has already committed to a split.
             * Its two queues no longer need the summed depth. */
            kept(changed, !tri && cases[i].t5 == 8 ? 3 : 2);
         }
      }
}

static void place_test(void)
{
   unsigned hook, full;
   for (full = 0; full < 2; full++)
      for (hook = 0; hook < 4; hook++)
      {
         /* The faces at either end of the table the links are in */
         const unsigned face[2] = {0x0000u, 0x1fffu};
         uint32_t pair = bucket(2, 3), want[9], links[2], tag[2], other;
         uint32_t first = 0, middle = 0, last;
         unsigned changed[5], n = 0, i;
         int tri = hook >= 2;

         what = full ? "a bucket with packets" : "an empty bucket";
         face_start();
         if (full)
            first = packet(pair, 7);
         changed[0] = T1; changed[1] = T2; changed[2] = T3;
         changed[3] = T4; changed[4] = T9;
         for (i = 0; i < 2; i++)
         {
            uint32_t queue = reg[GP];
            tag[i] = reg[FP];
            face_set(face[i], 2, 3);
            reg[T1] = (i + 1) << 6;
            check(run(tri ? SPYRO_TRIANGLE : SPYRO_QUAD)
                  == SPYRO_TERRAIN(0x80026b74u), "the face is queued");
            check(reg[FP] == tag[i] + 4 && !(rd(tag[i], 4) >> 24),
                  "its place is a tag with no words");
            check(rd(STATUS + face[i], 1) == 6, "its place is marked");
            check(reg[GP] == queue + (i ? 4 : 8), "the queue has the sector once");
            if (!i)
               check(rd(queue, 4) == 0x00123400u >> 2, "the sector is queued");
            check(rd(reg[GP] - 4, 4) == 0x80140000u + 16 * face[i]
                  + ((i + 1) << 2) + (tri ? 2u : 0u),
                  "the face is queued with its shape");
            before[GP] = reg[GP];
            before[FP] = reg[FP];
            kept(changed, 5);
            if (!i)
               middle = packet(pair, 7);
         }
         last = packet(pair, 7);

         /* Before any piece the faces' places are in the list */
         if (full)
            want[n++] = first;
         want[n++] = tag[0];
         want[n++] = middle;
         want[n++] = tag[1];
         want[n++] = last;
         order_is(pair, want, n);
         n = 0;

         for (i = 0; i < 2; i++)
         {
            links[i] = links_of(face[i], tri);
            check(links[i] >= (SPYRO_ARENA_FIRST & 0x1fffffffu) + SPYRO_ARENA_SIZE
                  && links[i] + 8 <= (SPYRO_ARENA_SECOND & 0x1fffffffu),
                  "the links are between the two arenas");
         }
         if (full)
            want[n++] = first;
         /* The second face's pieces first: each has its own place */
         other      = piece(hook, links[1], bucket(0, 1));
         want[n++]  = piece(hook, links[0], bucket(0, 1));
         want[n++]  = piece(hook ^ 1, links[0], bucket(0, 1));
         want[n++]  = tag[0];
         want[n++]  = middle;
         want[n++]  = other;
         want[n++]  = piece(hook, links[1], bucket(0, 1));
         want[n++]  = tag[1];
         want[n++]  = last;
         order_is(pair, want, n);
         check(!rd(bucket(0, 1), 4), "no piece is at its own depth");
      }

   what = "a piece with a depth of its own";
   for (hook = 0; hook < 4; hook++)
   {
      uint32_t pair = bucket(0, 1), want[3];
      unsigned status;
      face_start();
      for (status = 0; status < 6; status++)
      {
         wr(STATUS + 9, status, 1);
         check(!links_of(9, hook >= 2), "only a marked face has links");
      }
      want[0] = piece(hook, 0, pair);
      want[1] = piece(hook, 0x80140000u, pair); /* an older state's s3 */
      want[2] = piece(hook, 0, pair);
      order_is(pair, want, 3);
   }
}

/* ----------------------------------------------- an open edge */

#define FACE     0x80110000u
#define VERTICES 0x80111000u
#define VERTEX(x, y, z) ((uint32_t)(x) << 21 | (uint32_t)(y) << 10 | (uint32_t)(z))

/* A lower tile with the next priority can reach in front of a
 * higher one. The test uses opposite corners at equal offsets. */
static void floor_test(void)
{
   unsigned i, j;
   const unsigned corner[] = {AT, V0, V1, A0};
   what = "a floor under a raised platform";
   for (i = 0; i < 4; i++)
      for (j = 0; j < 3; j++)
      {
         uint32_t pc;
         face_start();
         face_set(5, j == 2 ? 3 : 2, 24);
         reg[corner[i]] += j ? 224 : 223;
         reg[corner[i ^ 2]] -= j ? 224 : 223;
         pc = run(SPYRO_QUAD);
         check(pc == (j == 1 ? SPYRO_TERRAIN(0x80026d3cu)
                     : SPYRO_TERRAIN(0x80026b74u)), "depth of the far piece");
         check(rd(STATUS + 5, 1) == (j == 1 ? 0u : 6u), "the reserved link");
      }
}

static void wall_test(void)
{
   const unsigned wall[] = {
      VERTEX(20, 30, 40), VERTEX(50, 30, 40),
      VERTEX(50, 30, 60), VERTEX(20, 30, 60)
   };
   const unsigned changed[] = {AT, V0, V1, A0, T2, T3, T4};
   unsigned i, j;
   what = "four texture tiles on a near wall";
   for (i = 0; i < 8; i++)
   {
      uint32_t pc;
      int split = i < 2 || i == 7;
      face_start();
      reg[S1] = FACE + 16;
      reg[T9] = 0x80120003u;
      reg[T7] = VERTICES + 16;
      reg[T1] = i == 2 ? 16 : 0;
      reg[T2] = i == 3 ? 515 : 516;
      reg[T5] = i == 7 ? 0x40 : 0;
      reg[AT] = reg[V0] = reg[V1] = reg[A0] = 129;
      if (i == 3)
         reg[A0] = 128;
      if (i == 4 || i == 7)
         wr(SPYRO_GEOMETRY_PARAM, 0, 4);
      wr(0x80120014u, 4, 1);
      for (j = 0; j < 4; j++)
      {
         wr(FACE + j, (i + j) & 3, 1);
         wr(VERTICES + 4 * j, wall[j], 4);
      }
      if (i == 5)
         wr(VERTICES, VERTEX(20, 30, 41), 4);
      if (i == 6)
         wr(VERTICES, VERTEX(20, 31, 40), 4);
      pc = run(SPYRO_CLOSE_QUAD);
      check(pc == (split ? SPYRO_TERRAIN(0x80026d3cu)
                  : SPYRO_TERRAIN(0x80026d80u)), "which queue");
      if (split)
         check(reg[T3] == 1, "the sector is already in the queue");
      kept(changed, 7);
   }
}

/* Run both sides of the near cutoff. The game's branch has already
 * rejected zero depth and leaves the four-corner sum in t2. */
static void wall_grid_test(void)
{
   static const struct
   {
      const char *name;
      unsigned height, rotation, open, mode;
      int tapered, perspective, fine_detail, fine_near;
   } cases[] = {
      {"joined wall",       128, 0, 0,  0, 0, 1, 1, 1},
      {"rotated wall",      128, 1, 0,  0, 0, 1, 1, 1},
      {"first edge open",   128, 0, 1,  0, 0, 1, 0, 0},
      {"second edge open",  128, 0, 2,  0, 0, 1, 0, 0},
      {"third edge open",   128, 0, 3,  0, 0, 1, 0, 0},
      {"fourth edge open",  128, 0, 4,  0, 0, 1, 0, 0},
      {"movie",             128, 0, 0, 14, 0, 1, 0, 0},
      {"tapered wall",      128, 0, 0,  0, 1, 1, 1, 1},
      {"affine",            128, 0, 0,  0, 0, 0, 0, 1},
      {"low ledge",          23, 0, 0,  0, 0, 1, 0, 0},
      {"short of a bucket",  31, 0, 0,  0, 0, 1, 0, 0},
      {"one bucket",         32, 1, 0,  0, 0, 1, 1, 1}
   };
   const unsigned changed[] = {AT, V0, V1, A0, T2, T3, T4};
   unsigned i, j, near;

   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (near = 0; near < 2; near++)
      {
         unsigned open = cases[i].open;
         unsigned top = 40 + cases[i].height;
         int fine = near ? cases[i].fine_near : cases[i].fine_detail;
         uint32_t pc;
         what = cases[i].name;
         face_start();
         reg[S1] = FACE + 16;
         reg[T9] = 0x80120003u;
         reg[T7] = VERTICES + 16;
         reg[T1] = 0;
         reg[T2] = near ? 4 * 319 : 4 * 320;
         reg[AT] = reg[V0] = reg[V1] = reg[A0] = reg[T2] / 4;
         reg[T5] = open == 1 ? 0xffe00008u : open == 2 ? 0x108u : 0xffe00108u;
         wr(FACE + 12, reg[T5], 4);
         wr(FACE + 8, open == 3 ? 0xffe00000u :
               open == 4 ? 0x100u : 0xffe00100u, 4);
         wr(SPYRO_MODE, cases[i].mode, 4);
         wr(SPYRO_GEOMETRY_PARAM, (unsigned)cases[i].perspective << 30, 4);
         wr(0x80120014u, 4, 1);
         for (j = 0; j < 4; j++)
            wr(FACE + j, (j + cases[i].rotation) & 3, 1);
         wr(VERTICES, VERTEX(20, 30, 40), 4);
         wr(VERTICES + 4, VERTEX(50, 30, 40), 4);
         wr(VERTICES + 8, VERTEX(50, 30, top), 4);
         wr(VERTICES + 12, VERTEX(20, 30, top - cases[i].tapered), 4);
         pc = run(near ? SPYRO_CLOSE_QUAD : SPYRO_QUAD);
         check(pc == (fine ? SPYRO_TERRAIN(0x80026d80u)
                           : SPYRO_TERRAIN(0x80026d3cu)), "which texture grid");
         kept(changed, 7);
      }
}

/* A tapered bank at ordinary priority. At the boundary the shorter
 * upright limits how far either end can lean. */
static void bank_test(void)
{
   unsigned turn, lean, near;
   what = "a sloping wall at priority zero";
   for (turn = 0; turn < 4; turn++)
      for (lean = 47; lean <= 48; lean++)
         for (near = 0; near < 2; near++)
         {
            unsigned i;
            uint32_t pc;
            face_start();
            face_set(0, 0, 10);
            reg[S1] = FACE + 16;
            reg[T9] = 0x80120003u;
            reg[T7] = VERTICES + 16;
            reg[T5] = 0xffe00100u;
            wr(FACE + 12, reg[T5], 4);
            wr(FACE + 8, 0xffe00100u, 4);
            wr(0x80120014u, 4, 1);
            for (i = 0; i < 4; i++)
               wr(FACE + i, (i + turn) & 3, 1);
            wr(VERTICES, VERTEX(100, 30, 40), 4);
            wr(VERTICES + 4, VERTEX(300, 30, 40), 4);
            wr(VERTICES + 8, VERTEX(283, 30, 135), 4);
            wr(VERTICES + 12, VERTEX(100 - lean, 30, 168), 4);
            pc = run(near ? SPYRO_CLOSE_QUAD : SPYRO_QUAD);
            check(pc == (near || lean == 47 ? SPYRO_TERRAIN(0x80026d80u)
                        : SPYRO_TERRAIN(0x80026b74u)), "wall or ordinary detail");
            check(reg[T5] == 0xffe00100u, "original face flags");
            if (!near && lean == 48)
               check(reg[FP] > SPYRO_ARENA_FIRST, "reserved the normal depth");
         }
}

/* The last whole-face test still needs the original four depths
 * for fog if the packed vertices turn out to belong to a floor. */
static void far_wall_test(void)
{
   static const struct
   {
      const char *name;
      unsigned width, height, last_z, flags, mode, detail;
   } cases[] = {
      {"wall",           42, 60, 2200,    0, 0, 1},
      {"last depth",     17, 33, 4095,    8, 0, 1},
      {"flag overflow",  42, 60, 4096,    0, 0, 0},
      {"edge on",        16, 60, 2200,    0, 0, 0},
      {"one texel",      42, 32, 2200,    0, 0, 0},
      {"no split",       42, 60, 2200, 0x80, 0, 0},
      {"no detail",      42, 60, 2200, 0x40, 0, 0},
      {"higher priority",42, 60, 2200,   16, 0, 0},
      {"movie",          42, 60, 2200,    0,14, 0}
   };
   const unsigned z[] = {AT, V0, V1, A0};
   const unsigned xy[] = {A1, A2, A3, T0};
   unsigned i, turn, k, floor;

   what = "near depth";
   face_start();
   reg[T2] = 8191;
   reg[T5] = 0xc0;
   check(run(SPYRO_FAR_QUAD) == SPYRO_TERRAIN(0x80026d0cu) &&
         reg[T3] == 0x80, "native no-split test");

   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (turn = 0; turn < 4; turn++)
         for (floor = 0; floor < 2; floor++)
         {
            int detail = !floor && cases[i].detail;
            uint32_t pc;
            what = cases[i].name;
            face_start();
            reg[S1] = FACE + 16;
            reg[S5] = 0x8000;
            reg[T7] = VERTICES + 16;
            reg[T8] = 0x80150000u;
            reg[T9] = 0x80120003u;
            reg[T5] = 0xffe00100u | cases[i].flags;
            reg[T2] = 0;
            wr(FACE + 12, reg[T5], 4);
            wr(FACE + 8, 0xffe00115u, 4);
            wr(0x80120014u, 4, 1);
            wr(SPYRO_MODE, cases[i].mode, 4);
            for (k = 0; k < 4; k++)
            {
               unsigned j = (k + turn) & 3;
               unsigned x = k == 1 || k == 2 ? cases[i].width : 0;
               unsigned y = k >= 2 ? cases[i].height : 0;
               reg[xy[j]] = XY(x - 10, y - 5);
               reg[z[j]] = k == 3 ? cases[i].last_z : 2090 + k;
               reg[T2] += reg[z[j]];
               wr(FACE + 3 - j, k, 1);
               wr(reg[T8] + k * 2, reg[z[j]], 2);
               wr(VERTICES + k * 4, VERTEX(100 + x, 30 + (floor ? y : 0),
                        floor ? 40 : 40 + y), 4);
            }
            if (!i && !turn && !floor)
            {
               reg[S5] = reg[T2] + 16383;
               check(run(SPYRO_FAR_QUAD) == SPYRO_TERRAIN(0x80026db8u),
                     "fog uses whole face");
               reg[S5]++;
               wr(FACE + 8, 0xffe00195u, 4);
               check(run(SPYRO_FAR_QUAD) == SPYRO_TERRAIN(0x80026db8u),
                     "preserve texture flag");
               wr(FACE + 8, 0xffe00115u, 4);
               wr(SPYRO_GEOMETRY_PARAM, 0, 4);
               check(run(SPYRO_FAR_QUAD) == SPYRO_TERRAIN(0x80026db8u),
                     "perspective correction off");
               wr(SPYRO_GEOMETRY_PARAM, 1u << 30, 4);
            }
            pc = run(SPYRO_FAR_QUAD);
            check(pc == (detail ? SPYRO_TERRAIN(0x80026d80u)
                        : SPYRO_TERRAIN(0x80026db8u)), "wall or whole face");
            if (!detail)
               for (k = 0; k < 4; k++)
                  check(reg[z[k]] == before[z[k]], "original fog depth");
            check(reg[T5] == before[T5], "original priority and flags");
         }
}

static void check_readers(uint32_t start, uint32_t head)
{
   reg[AT] = start + 0x200;
   check(run(SPYRO_QUEUE_QUADS) == SPYRO_TERRAIN(0x8002858cu) &&
         reg[RA] == head && reg[AT] == start + 0x200, "quad list and scratch cursor");
   reg[RA] = start - 0x1e00;
   check(run(SPYRO_QUEUE_TRIS) == SPYRO_TERRAIN(0x80029500u) &&
         reg[RA] == head, "triangle list");
}

static void close_list_test(void)
{
   const uint32_t start = REGION(0x80071af4u, 0x80078098u, 0x8007b968u);
   const uint32_t extra = SPYRO_ARENA_SECOND + SPYRO_ARENA_SIZE;
   unsigned tri, count, i;
   what = "a close list next to the ordinary list";
   for (tri = 0; tri < 2; tri++)
      for (count = 124; count <= 126; count++)
      {
         const uint32_t append = tri ? SPYRO_QUEUE_TRI : SPYRO_QUEUE_QUAD;
         const uint32_t sector = tri ? 0x800272e0u : 0x80026d8cu;
         const uint32_t entry = tri ? 0x800272ecu : 0x80026d98u;
         uint32_t head = count == 124 ? start : extra;
         fresh();
         allow(start, 512);
         allow(extra, 65536);
         for (i = 0; i < count; i++)
            wr(start + 4 * i, i + 1, 4);
         wr(start + 512, 0x12345678u, 4);
         wr(extra, 0xdeadbeefu, 4);
         check_readers(start, start);
         reg[SP] = start + count * 4;
         reg[T3] = 0;
         check(run(append) == SPYRO_TERRAIN(sector), "new sector");
         check(reg[SP] == head + count * 4, "current cursor");
         for (i = 0; i < count && rd(head + 4 * i, 4) == i + 1; i++);
         check(i == count, "all queued faces in order");
         wr(reg[SP], 0x20030000u, 4);
         wr(reg[SP] + 4, FACE, 4);
         reg[SP] += 8;
         wr(reg[SP], 0, 4);
         check_readers(start, head);
         reg[T3] = 2;
         check(run(append) == SPYRO_TERRAIN(entry), "same sector");
         check(reg[SP] == extra + (count + 2) * 4, "append to the same list");
         check(rd(start + 512, 4) == 0x12345678u, "ordinary list unchanged");
         /* An empty draw has no first append to clear the previous marker. */
         wr(start, 0, 4);
         check_readers(start, start);
         reg[SP] = start;
         reg[T3] = 0;
         check(run(append) == SPYRO_TERRAIN(sector), "first sector on a new draw");
         wr(start, 0x20040000u, 4);
         wr(start + 4, 0, 4);
         check_readers(start, start);
      }
}

static void edge_test(void)
{
   /* The corners of the edge, then two more of the sector's */
   static const struct
   {
      const char *name;
      uint32_t v[4];
      uint32_t floor;
      unsigned priority;
      int closed, drops;
   } cases[] = {
      {"a riser", {VERTEX(5, 5, 100), VERTEX(5, 5, 140),
         VERTEX(9, 9, 1), VERTEX(9, 9, 2)}, 0x7fffffffu, 1, 0, 1},
      {"a riser with every neighbour", {VERTEX(5, 5, 100), VERTEX(5, 5, 140),
         VERTEX(9, 9, 1), VERTEX(9, 9, 2)}, 0, 1, 1, 0},
      {"a riser of another priority", {VERTEX(5, 5, 100), VERTEX(5, 5, 140),
         VERTEX(9, 9, 1), VERTEX(9, 9, 2)}, 0, 2, 0, 0},
      {"a tread, lower then higher", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 60), VERTEX(8, 5, 140)}, 0, 1, 0, 1},
      {"a tread, higher then lower", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 140), VERTEX(8, 5, 60)}, 0, 1, 0, 1},
      {"a tread just over the ground", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 60), VERTEX(8, 5, 140)}, 4 * (1000 + 400) - 1, 1, 0, 1},
      {"a tread at the ground", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 60), VERTEX(8, 5, 140)}, 4 * (1000 + 400), 1, 0, 0},
      {"level ground", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 9, 100), VERTEX(8, 9, 100)}, 0, 1, 0, 0},
      {"lower at both ends", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 60), VERTEX(8, 5, 60)}, 0, 1, 0, 0},
      {"higher at both ends", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 140), VERTEX(8, 5, 140)}, 0, 1, 0, 0},
      {"lower and higher at one end", {VERTEX(5, 5, 100), VERTEX(8, 5, 100),
         VERTEX(5, 5, 60), VERTEX(5, 5, 140)}, 0, 1, 0, 0},
      {"lower and higher away from the edge", {VERTEX(5, 5, 100),
         VERTEX(8, 5, 100), VERTEX(5, 9, 60), VERTEX(8, 9, 140)}, 0, 1, 0, 0},
      {"lower at one end, higher away from it", {VERTEX(5, 5, 100),
         VERTEX(8, 5, 100), VERTEX(5, 5, 60), VERTEX(8, 9, 140)}, 0, 1, 0, 0},
      {"higher at one end, lower away from it", {VERTEX(5, 5, 100),
         VERTEX(8, 5, 100), VERTEX(5, 5, 140), VERTEX(8, 9, 60)}, 0, 1, 0, 0},
      {"a slope", {VERTEX(5, 5, 100), VERTEX(8, 5, 120),
         VERTEX(5, 5, 60), VERTEX(8, 5, 140)}, 0, 1, 0, 0},
      {"an edge of no length", {VERTEX(5, 5, 100), VERTEX(5, 5, 100),
         VERTEX(5, 5, 60), VERTEX(5, 5, 140)}, 0, 1, 0, 0}
   };
   static const unsigned changed[10] = {V0, V1, A0, A1, A2, A3, T4, T5, T6, S1};
   unsigned i, k, edge;
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (edge = 0; edge < 4; edge++)
      {
         /* Neighbours of edges 2 and 1, then of 0 and 3 */
         uint32_t side[4], low = cases[i].priority << 3 | 0x45u, pc;
         what = cases[i].name;
         fresh();
         for (k = 0; k < 4; k++)
            side[k] = k == edge && !cases[i].closed ? 0 : 0x801u + k;
         reg[S0] = side[2] << 20 | side[1] << 8 | 0x7fu;
         reg[S1] = side[0] << 20 | side[3] << 8 | low;
         reg[S3] = FACE;
         reg[S4] = VERTICES;
         reg[S5] = VERTICES + 24;
         reg[T5] = 0x12345678u;
         reg[T9] = 500;
         gte_z   = 1500;
         wr(VERTICES, VERTEX(70, 70, 100), 4);
         wr(VERTICES + 20, VERTEX(71, 70, 100), 4);
         for (k = 0; k < 4; k++)
            wr(VERTICES + 4 + 4 * k, cases[i].v[k], 4);
         /* The tread test checks the heights of all four corners.
          * The neighbours above and below the edge are separate. */
         wr(FACE + ((edge + 2) & 3), 0, 1);
         wr(FACE + ((edge + 3) & 3), 5, 1);
         wr(FACE + edge, 1, 1);
         wr(FACE + ((edge + 1) & 3), 2, 1);
         wr(SPYRO_PLAYER + 0xa0, cases[i].floor, 4);
         pc = run(SPYRO_SPLIT_ORDER);
         check(pc == SPYRO_TERRAIN(0x80027bdcu), "the face goes on");
         check(reg[S1] == (before[S1] ^ (cases[i].drops ? 8u : 0u)),
               cases[i].drops ? "its pieces have their own depths"
               : "its priority stays");
         check(reg[T5] == 0x01234567u, "the instruction the hook is over");
         kept(changed, 10);

         if (cases[i].drops && cases[i].v[0] != cases[i].v[1] &&
               !((cases[i].v[0] ^ cases[i].v[1]) & 1023u))
         {
            /* A wall above a portal can share the same edge. */
            memcpy(reg, before, sizeof(reg));
            wr(VERTICES, VERTEX(70, 70, 140), 4);
            run(SPYRO_SPLIT_ORDER);
            check(reg[S1] == before[S1], "a wall keeps its priority");
         }
      }
}

/* ---------------------------------------- objects, projections */

static void ramp_test(void)
{
   static const struct
   {
      unsigned rise, run, twist, priority, drops;
   } cases[] = {
      {57, 100, 0, 1, 1}, {32, 32, 0, 1, 1}, {31, 100, 0, 1, 0},
      {57, 56, 0, 1, 0}, {57, 100, 1, 1, 0}, {57, 100, 0, 2, 0}
   };
   const unsigned changed[] = {V0, V1, A0, A1, A2, A3, T4, T5, T6, S1, S3};
   unsigned i, turn, k;
   what = "a joined ramp";
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (turn = 0; turn < 4; turn++)
      {
         unsigned top = 10 + cases[i].rise;
         face_start();
         reg[S0] = 0xffe00127u;
         reg[S1] = 0xffe00100u | cases[i].priority << 3;
         reg[S3] = FACE;
         reg[S4] = VERTICES;
         reg[S5] = VERTICES + 16;
         reg[T5] = 0x12345678u;
         for (k = 0; k < 4; k++)
            wr(FACE + k, (k + turn) & 3, 1);
         wr(VERTICES, VERTEX(100, 100, 10), 4);
         wr(VERTICES + 4, VERTEX(200, 110, top), 4);
         wr(VERTICES + 8, VERTEX(110 + cases[i].run, 210, top + cases[i].twist), 4);
         wr(VERTICES + 12, VERTEX(110, 200, 10), 4);
         check(run(SPYRO_SPLIT_ORDER) == SPYRO_TERRAIN(0x80027bdcu), "resume drawing");
         check(reg[S1] == (before[S1] ^ (cases[i].drops << 3)), "ramp priority");
         check(reg[T5] == 0x01234567u, "preserve shifted flags");
         check(reg[S3] == (cases[i].drops ? 0xffffffffu : FACE), "mark only ramps");
         kept(changed, 11);

         /* Carry that result through the actual link and packet hooks.
          * One bucket breaks a tie with grass. Never enter bucket zero. */
         wr(STATUS, 2, 1);
         links_of(0, 0);
         for (k = 0; k < 2; k++)
         {
            const struct piece_hook *h = &pieces[k];
            unsigned depth;
            for (depth = 0; depth < 3; depth++)
            {
               unsigned pair = depth * 8;
               reg[h->pair] = pair;
               reg[h->tag] = (k ? 12u : 9u) << 24;
               check(run(h->pc) == SPYRO_TERRAIN(h->resume), "ordinary packet");
               if (cases[i].drops && depth > 1)
                  pair -= 8;
               check(reg[h->pair] == pair, "depth of the ramp piece");
               check(rd(reg[FP], 4) == (k ? 12u : 9u) << 24, "DMA tag");
            }
         }
      }
}

static void object_test(void)
{
   static const struct
   {
      unsigned model, offset;
      uint32_t adds;
   } cases[] = {
      {331, 0, 4}, {332, 0, 4}, {333, 0, 4}, {330, 0, 0}, {334, 0, 0},
      {331, 4, 0}, {333, 0xfc, 0}, {250, 0, 5}, {250, 4, 1}, {250, 8, 0},
      {250, 0xfc, 0}, {249, 0, 0}, {251, 0, 0}, {0, 0, 0}, {0xffff, 0, 0}
   };
   static const unsigned changed[2] = {A0, A2};
   unsigned i, list, blend;
   what = "an object";
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
      for (list = 0; list < 2; list++)
         for (blend = 0; blend < 2; blend++)
         {
            uint32_t pc, want;
            fresh();
            reg[SP] = 0x801f0000u;
            wr(reg[SP] + 0x36, cases[i].model, 2);
            reg[A0] = 0x00001234u;
            reg[A1] = blend << 8;
            reg[T3] = (uint32_t)cases[i].offset << 24 | 0x00abcdefu;
            pc   = run(list ? SPYRO_PAD_ALT : SPYRO_PAD);
            want = list ? (blend ? 0x80020bd0u : 0x80020c3cu)
                  : (blend ? 0x8001f424u : 0x8001f490u);
            check(pc == SPYRO_MODEL(want), "it goes on as it was to");
            check(reg[A0] == (0x1234u | (blend ? 0 : cases[i].adds << 16)),
                  "its offset is its model's");
            kept(changed, blend ? 1 : 2);
         }
}

static void projection_test(void)
{
   static const uint32_t hook[4][2] = {
      {SPYRO_PROJECT_0, 0x80027a6cu}, {SPYRO_PROJECT_1, 0x80028188u},
      {SPYRO_PROJECT_2, 0x80028c5cu}, {SPYRO_PROJECT_3, 0x800299b8u}
   };
   unsigned i, scaled;
   what = "a projection";
   for (i = 0; i < 4; i++)
      for (scaled = 0; scaled < 2; scaled++)
      {
         fresh();
         reg[A2] = scaled;
         check(run(hook[i][0]) == SPYRO_TERRAIN(hook[i][1]), "it goes on");
         /* PATCH_MANAGER_RTPS_CLOSE_X16, PATCH_MANAGER_RTPS_TERRAIN */
         check(gte_command == (scaled ? 0x4a1800c1u : 0x4a180081u),
               "the command has the mark of its units");
         kept(NULL, 0);
      }
}

int main(void)
{
   for (region = 0; region < 3; region++)
   {
      choice_test();
      place_test();
      floor_test();
      wall_test();
      wall_grid_test();
      bank_test();
      far_wall_test();
      close_list_test();
      edge_test();
      ramp_test();
      object_test();
      projection_test();
   }
   if (failures)
   {
      printf("terrain_order: %d of %d checks failed\n", failures, checks);
      return 1;
   }
   printf("terrain_order: ok (%d checks)\n", checks);
   return 0;
}
