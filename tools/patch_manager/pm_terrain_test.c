/* The land PATCH_MANAGER_TERRAIN_PORT draws
 * (patch_manager/patch_manager_terrain.c), on the host, from a file made
 * here (flat tiles, each block's with its own texture) and a
 * stand-in for the console's memory:
 *  - land is drawn as far as asked, past what is near, and ends where the
 *    round world ends;
 *  - the packets are in the ordering table once each, the furthest drawn
 *    first, with what was in it, the game's own packets of the land left
 *    out of it and as they were;
 *  - it is the same place on either side of where the world's ends meet;
 *  - the other blocks of the file are drawn from their step of the story
 *    on;
 *  - with too little room the nearest is drawn;
 *  - a wider picture has its corners by the scale of the screen;
 *  - what stands on the land goes down as far as the land;
 *  - the line the sea ends at is where the land drawn ends;
 *  - a file that is not whole, or none, draws nothing and says so.
 *
 *   cc -std=c89 -Wall -o pm_terrain_test pm_terrain_test.c \
 *      ../../patch_manager/patch_manager_terrain.c \
 *      ../../patch_manager/patch_manager_unpack.c
 *   ./pm_terrain_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patch_manager/patch_manager.h"
#include "../../patch_manager/patch_manager_terrain.h"

#define MEM       0x200000u
#define BLOCK     0xB800u
#define FILE_SIZE (69u * BLOCK)
#define REQ       0x1000u
#define VIEW      0x1100u
#define SHIFT     0x1120u
#define TABLE     0x2000u
#define ENTRIES   4096u
#define TEXTURES  0x7000u
#define OWN       0x8000u
#define BUFFER    0x20000u
#define END       0xFFFFFFu
#define SKY       2500u

static uint8_t mem[MEM], file[FILE_SIZE];
static int failures, reads, no_disc;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      failures++;
   }
}

static uint32_t rd32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static uint32_t rd(void *user, uint32_t a)
{
   (void)user;
   return a < MEM ? rd32(mem + a) : 0;
}

static void wr(void *user, uint32_t a, uint32_t v)
{
   (void)user;
   if (a < MEM)
      wr32(mem + a, v);
}

static uint8_t *lend(void *user, uint32_t a, uint32_t bytes)
{
   (void)user;
   return a < MEM && bytes <= MEM - a ? mem + a : NULL;
}

static int disc(void *user, uint32_t sector, uint32_t bytes, uint8_t *to)
{
   (void)user;
   reads++;
   if (no_disc || bytes > FILE_SIZE)
      return 0;
   memcpy(to, file, bytes);
   if (sector == 2)
      to[0] = to[1] = 0xFF;      /* a file with an offset that is none */
   return 1;
}

static const pm_terrain_mem_t m = { rd, wr, lend, NULL, disc, NULL };

/* a tile: 8 by 8 squares of two triangles, texture its own, up high */
static void tile(uint8_t *block, unsigned n, unsigned texture, int up)
{
   static uint8_t raw[4 + 128 * 12 + 81 * 16];
   uint8_t *p = raw, *q;
   unsigned i, k, x, z, at = 64u + n * 0xB00u;
   memset(raw, 0, sizeof(raw));
   raw[0] = 128;
   raw[2] = 81;
   p += 4;
   for (z = 0; z < 8; z++)
      for (x = 0; x < 8; x++)
         for (i = 0; i < 2; i++, p += 12)
         {
            unsigned a = z * 9 + x;
            p[0]  = (uint8_t)(i ? a + 10 : a);
            p[1]  = (uint8_t)(i ? a : a + 10);
            p[2]  = (uint8_t)(i ? a + 1 : a + 9);
            p[4]  = 8;
            p[7]  = 40;
            p[10] = (uint8_t)texture;
            p[11] = (uint8_t)(texture >> 8);
         }
   for (z = 0; z < 9; z++)
      for (x = 0; x < 9; x++, p += 8)
      {
         p[1] = (uint8_t)(x * 4);
         p[2] = (uint8_t)up;
         p[3] = (uint8_t)(up >> 8);
         p[5] = (uint8_t)(z * 4);
      }
   for (i = 0; i < 81; i++, p += 8)
      p[3] = 0x10;
   wr32(block + n * 4, at);
   /* packed as the format has it, so that 16 fit in a block */
   q = block + at + 4;
   for (i = 0; i < sizeof(raw); )
   {
      uint8_t *flags = q++;
      *flags = 0;
      for (k = 0; k < 8 && i < sizeof(raw); k++)
      {
         unsigned best = 0, from = 0, j, l;
         for (j = i > 4000 ? i - 4000 : 0; j < i; j++)
         {
            for (l = 0; l < 18 && i + l < sizeof(raw)
                  && raw[j + l] == raw[i + l]; l++)
               ;
            if (l > best)
            {
               best = l;
               from = j;
            }
         }
         if (best >= 3)
         {
            unsigned w = (from + 0xFEEu) & 0xFFFu;
            *q++ = (uint8_t)w;
            *q++ = (uint8_t)((w >> 4 & 0xF0u) | (best - 3));
            i   += best;
         }
         else
         {
            *flags |= (uint8_t)(1u << k);
            *q++    = raw[i++];
         }
      }
   }
   wr32(block + at, (uint32_t)(q - (block + at + 4)));
   if (q > block + at + 0xB00u)
   {
      printf("FAIL: the test's tile is too large\n");
      exit(1);
   }
}

static pm_terrain_gte_t gte;
static uint32_t swing = 0xFFFFFFFFu;

/* what the run made: the packets in the table, in the GPU's order */
static struct
{
   unsigned packets, others, own, textures[128];
   int ordered, whole;
   int top, left, right;
} seen;

static uint32_t run(int32_t x, int32_t z, int32_t far_out, uint32_t room,
      uint32_t story)
{
   uint32_t w[PM_TERRAIN_WORDS], i, a, drawn;
   int last = -0x8000, all = 0;
   memset(mem + BUFFER, 0, MEM - BUFFER);
   for (i = 0; i < ENTRIES; i++)
      wr32(mem + TABLE + i * 4, i ? TABLE + (i - 1) * 4 : END);
   /* the sky, far, and something near; two packets of the game's own of
    * the land in one entry, before what it had */
   wr32(mem + 0x7F00, TABLE + (SKY - 1) * 4);
   wr32(mem + TABLE + SKY * 4, 0x7F00);
   wr32(mem + 0x7F10, TABLE + 9 * 4);
   wr32(mem + TABLE + 10 * 4, 0x7F10);
   for (i = 0; i < 4; i++)
      wr32(mem + OWN + i * 40 + 4, 0x34000000u);
   wr32(mem + OWN, 0x09000000u | rd32(mem + TABLE + 10 * 4));
   wr32(mem + OWN + 40, 0x09000000u | OWN);
   wr32(mem + TABLE + 10 * 4, OWN + 40);
   wr32(mem + OWN + 80, 0x09000000u | rd32(mem + TABLE + 700 * 4));
   wr32(mem + TABLE + 700 * 4, OWN + 80);
   for (i = 0; i < 512; i++)
      wr32(mem + TEXTURES + i * 4, i << 16 | (0x4000u + i));
   /* seen along the land from 3000 up, a bit down */
   memset(mem + VIEW, 0, 64);
   {
      static const int16_t r[9] = {4096, 0, 0, 0, -3996, 900, 0, -900, -3996};
      for (i = 0; i < 9; i++)
      {
         mem[VIEW + i * 2]     = (uint8_t)r[i];
         mem[VIEW + i * 2 + 1] = (uint8_t)((uint16_t)r[i] >> 8);
      }
   }
   wr32(mem + SHIFT + 4, 2927);
   wr32(mem + SHIFT + 8, 659);
   memset(w, 0, sizeof(w));
   w[PM_TERRAIN_OP]       = PATCH_MANAGER_TERRAIN_DRAW;
   w[PM_TERRAIN_SECTOR]   = 1;
   w[PM_TERRAIN_BYTES]    = FILE_SIZE;
   w[PM_TERRAIN_STORY]    = story;
   w[PM_TERRAIN_X]        = (uint32_t)x;
   w[PM_TERRAIN_Z]        = (uint32_t)z;
   w[PM_TERRAIN_VIEW]     = 0x80000000u | VIEW;
   w[PM_TERRAIN_SHIFT]    = 0x80000000u | SHIFT;
   w[PM_TERRAIN_TABLE]    = 0x80000000u | TABLE;
   w[PM_TERRAIN_TEXTURES] = 0x80000000u | TEXTURES;
   w[PM_TERRAIN_BUFFER]   = 0x80000000u | BUFFER;
   w[PM_TERRAIN_ROOM]     = room;
   w[PM_TERRAIN_OWN]      = 0x80000000u | OWN;
   w[PM_TERRAIN_OWN_END]  = 0x80000000u | (OWN + 160);
   w[PM_TERRAIN_FAR]      = (uint32_t)far_out;
   w[PM_TERRAIN_BEND]     = 20000;
   w[PM_TERRAIN_ROUND]    = 1000;
   w[PM_TERRAIN_SWING]    = swing;
   w[PM_TERRAIN_SWING_AT] = 0x7F41;
   w[PM_TERRAIN_SWING_X]  = 60;
   w[PM_TERRAIN_SWING_Y]  = 4095;
   for (i = 0; i < PM_TERRAIN_WORDS; i++)
      wr32(mem + REQ + i * 4, w[i]);
   if (!pm_terrain_run(&m, &gte, 0x80000000u | REQ))
      return 0;
   drawn = rd32(mem + REQ + PM_TERRAIN_DRAWN * 4);
   memset(&seen, 0, sizeof(seen));
   seen.ordered = seen.whole = 1;
   seen.top  = seen.left = 0x7fff;
   seen.right = -0x8000;
   for (a = TABLE + (ENTRIES - 1) * 4, i = 0; a != END && i < 100000; i++)
   {
      uint32_t link = rd32(mem + a);
      if (a >= BUFFER && a < BUFFER + room)
      {
         int k, low = -0x8000;
         for (k = 0; k < 3; k++)
         {
            uint32_t xy = rd32(mem + a + 8 + k * 12);
            int px = (int16_t)(xy & 0xFFFF), py = (int16_t)(xy >> 16);
            if (py < seen.top)
               seen.top = py;
            if (px < seen.left)
               seen.left = px;
            if (px > seen.right)
               seen.right = px;
            if (py > low)
               low = py;
         }
         /* (the land is flat: nearer is lower) */
         if (all > 30 && low < last - 40)
            seen.ordered = 0;
         last = low > last ? low : last;
         all++;
         seen.whole &= link >> 24 == 9 && mem[a + 7] == 0x34;
         seen.textures[(rd32(mem + a + 24) >> 16) & 127]++;
         seen.packets++;
      }
      else if (a >= OWN && a < OWN + 160)
         seen.own++;
      else if (a < TABLE || a >= TABLE + ENTRIES * 4)
         seen.others++;
      a = link & END;
   }
   seen.whole &= a == END && seen.packets == drawn;
   return drawn;
}

static uint32_t bent(int32_t x, int32_t z)
{
   wr32(mem + REQ, PATCH_MANAGER_TERRAIN_BEND);
   wr32(mem + REQ + PM_TERRAIN_X * 4, (uint32_t)x);
   wr32(mem + REQ + PM_TERRAIN_Z * 4, (uint32_t)z);
   check(pm_terrain_run(&m, &gte, REQ), "the bend is answered");
   return rd32(mem + REQ + PM_TERRAIN_DRAWN * 4);
}

int main(void)
{
   const uint32_t room = 0x7F000u;
   uint32_t n, far_n, own;
   unsigned b, t, left;
   int top;

   for (b = 0; b < 69; b++)
      for (t = 0; t < 16; t++)
         tile(file + b * BLOCK, t, b, 0);
   gte.ofx    = 160 << 16;
   gte.ofy    = 120 << 16;
   gte.h      = 400;
   gte.aspect = 0x10000;
   for (b = 0; b < 3; b++)
   {
      gte.light[b * 4]  = 4096;
      gte.colour[b * 4] = 2000;
      gte.back[b]       = 800;
   }

   check(pm_terrain_ops() == 14u, "the ops there are");
   n     = run(100000, 100000, 24000, room, 0);
   top   = seen.top;
   check(n > 100, "land is drawn");
   far_n = run(100000, 100000, 120000, room, 0);
   check(far_n > n * 2 && seen.top < top, "and far out, further up");
   check(seen.whole, "each packet is in the table once, and whole");
   check(seen.ordered, "the furthest is drawn first");
   check(seen.others == 2, "what was in the table is in it still");
   check(seen.own == 0, "the game's own packets are not");
   for (own = 0, b = 0; b < 4; b++)
      own += mem[OWN + b * 40 + 7] == 0x34 && (b == 3
            || mem[OWN + b * 40 + 3] == 9);
   check(own == 4, "and are as the game made them");
   check(reads == 1, "the file is read once");
   check(rd32(mem + REQ) == (0x80000000u | PATCH_MANAGER_TERRAIN_DRAW)
         && rd32(mem + REQ + PM_TERRAIN_LEFT * 4) == 0, "it says it was done");
   /* the line the sea ends at is the one the land's furthest is on */
   wr32(mem + REQ, PATCH_MANAGER_TERRAIN_HORIZON);
   check(pm_terrain_run(&m, &gte, REQ), "the end of the sea is answered");
   top = (int32_t)rd32(mem + REQ + PM_TERRAIN_DRAWN * 4);
   check(top >= seen.top - 1 && top <= seen.top + 1,
         "and is where the land ends");
   top = seen.top;
   /* what is past the end of the round world is not drawn */
   check(run(100000, 100000, 140000, room, 0) < far_n + far_n / 4,
         "the land ends where the world goes down");

   n = run(4 * 8192 + 100, 20 * 8192 + 100, 100000, room, 0);
   check(run(100, 20 * 8192 + 100, 100000, room, 0) == n && n > 1000,
         "the land goes on over the world's edge");

   /* the block at 5, 5 is number 50, and 63 from the first step on */
   n = run(5 * 32768 + 16000, 5 * 32768 + 26000, 100000, room, 0);
   check(seen.textures[50] && !seen.textures[63], "the block as it begins");
   n = run(5 * 32768 + 16000, 5 * 32768 + 26000, 100000, room, 1);
   check(!seen.textures[50] && seen.textures[63], "and the story on");

   n = run(100000, 100000, 120000, 100 * 40, 0);
   left = rd32(mem + REQ + PM_TERRAIN_LEFT * 4);
   check(n == 100 && left + n == far_n && seen.whole && seen.top > top + 20,
         "with too little room the nearest is drawn");

   run(100000, 100000, 60000, room, 0);
   b = seen.packets;
   gte.aspect = 0x8000;
   run(100000, 100000, 60000, room, 0);
   check(seen.packets > b + b / 3, "a wider picture has more land in it");
   gte.aspect = 0x10000;

   /* a point of the tile seen swung: the corners at it are elsewhere */
   {
      static uint8_t was[0x20000];
      unsigned moved = 0;
      run(100000, 100000, 60000, room, 0);
      memcpy(was, mem + BUFFER, sizeof(was));
      swing = 100000 / 8192 | (uint32_t)(100000 / 8192 - 1) << 16;
      wr32(mem + 0x7F40, 0xFF002800u);   /* points 40 and 0 */
      n = run(100000, 100000, 60000, room, 0);
      for (t = 0; t < n; t++)
         for (b = 0; b < 3; b++)
            moved += rd32(was + t * 40 + 8 + b * 12)
               != rd32(mem + BUFFER + t * 40 + 8 + b * 12);
      check(moved >= 4 && moved <= 24, "points that swing are where they are");
      swing = 0xFFFFFFFFu;
   }

   check(bent(5000, -9000) == 0, "what is near is not bent");
   n = bent(0, -60000);
   check(n > 1500 && n < 1700, "what is far is, by the square of its way");
   check(bent(0, -100000) > n * 3, "further the more");

   /* another file, and one that is not whole */
   wr32(mem + REQ, PATCH_MANAGER_TERRAIN_DRAW);
   wr32(mem + REQ + PM_TERRAIN_SECTOR * 4, 2);
   n = rd32(mem + TABLE);
   check(!pm_terrain_run(&m, &gte, REQ) && !(rd32(mem + REQ) >> 31)
         && rd32(mem + TABLE) == n, "a file that is not whole draws nothing");
   no_disc = 1;
   wr32(mem + REQ + PM_TERRAIN_SECTOR * 4, 1);
   check(!pm_terrain_run(&m, &gte, REQ), "no disc draws nothing");
   wr32(mem + REQ, 9);
   check(!pm_terrain_run(&m, &gte, REQ), "an op there is not does nothing");
   pm_terrain_free();
   if (failures)
   {
      printf("pm_terrain: %d failures\n", failures);
      return 1;
   }
   printf("pm_terrain: ok\n");
   return 0;
}
