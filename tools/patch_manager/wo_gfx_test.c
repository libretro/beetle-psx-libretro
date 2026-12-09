/* Wipeout's Graphics Enhancements far scenery (patch_manager/scus94301/
 * wo_gfx_scenery.h) on the host.
 *
 * The scenery pass draws every object of the track within reach and in
 * the view that the game's own scenery loop did not draw in the picture,
 * whichever section the camera is in. An object is drawn from afar all
 * the way in: nothing drawn at one distance is left out nearer.
 *
 * - The table of what the game drew: every object put is found, however
 *   many share a slot, up to a full table; an object not put is not
 *   found; putting one twice takes one slot; a cleared table finds none.
 * - The reach: by distance alone, the same in every direction; what is
 *   within reach at one distance is within it at every lesser one, along
 *   any line towards the camera; an object's radius widens it.
 * - An object drawn at a quarter of its scale has its sprites' sizes
 *   quartered with it, every sprite among its other primitives and only
 *   their sizes, and put back as they were; a type it does not know ends
 *   the walk without a write past it.
 * - What the game judges hidden: an object the camera's section's list
 *   leaves out is hidden within that list's reach, in every direction,
 *   and not past it; one the list names never is.
 * - The far track's part of its ring with 8 MiB holds the most a picture
 *   took on the six circuits, so no face is left out from one picture to
 *   the next; the finest band's part holds its.
 *
 *   cc -std=c89 -pedantic -Wall -o wo_gfx_test wo_gfx_test.c && ./wo_gfx_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef int s32;

#include "../../patch_manager/scus94301/wo_gfx_scenery.h"

static int wo_gfx_test_failures;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      wo_gfx_test_failures++;
   }
}

/* objects that all have the same first slot */
static u32 same_slot[64];

static void drawn_test(void)
{
   u32 drawn[WO_GFX_DRAWN_N];
   u32 i, used, ok, a, n = 0;

   for (a = 0x80150000u; n < 64; a += 4)
      if (wo_gfx_drawn_at(a) == wo_gfx_drawn_at(0x80150000u))
         same_slot[n++] = a;

   memset(drawn, 0, sizeof(drawn));
   check(!wo_gfx_drawn_has(drawn, 0x80150000u),
         "an empty table finds nothing");

   /* every one in the same first slot */
   for (i = 0; i < 64; i++)
      wo_gfx_drawn_put(drawn, same_slot[i]);
   ok = 1;
   for (i = 0; i < 64; i++)
      ok &= wo_gfx_drawn_has(drawn, same_slot[i]);
   check(ok, "every object put is found, its first slot shared");
   ok = 1;
   for (i = 0; i < 64; i++)
      ok &= !wo_gfx_drawn_has(drawn, same_slot[i] + 2);
   check(ok, "an object not put is not found");

   wo_gfx_drawn_put(drawn, same_slot[0]);
   for (i = used = 0; i < WO_GFX_DRAWN_N; i++)
      used += drawn[i] != 0;
   check(used == 64, "an object put twice takes one slot");

   /* full */
   for (i = 0; i < WO_GFX_DRAWN_N; i++)
      wo_gfx_drawn_put(drawn, 0x80160000u + 4u * i);
   ok = 1;
   for (i = 0; i < 64; i++)
      ok &= wo_gfx_drawn_has(drawn, same_slot[i]);
   check(ok, "what was put stays found as the table fills");
   for (i = used = 0; i < WO_GFX_DRAWN_N; i++)
      used += wo_gfx_drawn_has(drawn, 0x80160000u + 4u * i);
   check(used == WO_GFX_DRAWN_N - 64, "a full table takes no more");
   check(!wo_gfx_drawn_has(drawn, 0x80170002u),
         "a full table does not find what is not in it");

   memset(drawn, 0, sizeof(drawn));
   check(!wo_gfx_drawn_has(drawn, same_slot[0]),
         "a cleared table finds nothing");
}

static void reach_test(void)
{
   static const s32 dirs[][3] = {
      {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
      {3, 4, 0}, {-3, 0, 4}, {2, -2, 1}, {-1, 2, -2}, {6, 3, -2}
   };
   const s32 reach = 41000 * WO_GFX_REACH;
   unsigned d;
   s32 r;

   check(wo_gfx_reach_in(0, 0, 0, 0), "the camera's place is within reach");
   for (d = 0; d < sizeof(dirs) / sizeof(dirs[0]); d++)
   {
      s32 len2 = dirs[d][0] * dirs[d][0] + dirs[d][1] * dirs[d][1]
         + dirs[d][2] * dirs[d][2];
      s32 len = 1, step, at, last = 1;
      int monotone = 1;
      while ((len + 1) * (len + 1) <= len2)
         len++;
      step = 64 / len;
      /* along the line, out past the reach: in, then out, never in again */
      for (at = 0; at < 2 * reach / 64; at++)
      {
         s32 k = at * step;
         u32 in = wo_gfx_reach_in(dirs[d][0] * k, dirs[d][1] * k,
               dirs[d][2] * k, 0);
         if (in && !last)
            monotone = 0;
         last = (s32)in;
      }
      check(monotone, "within reach nearer wherever within it further");
      check(!last, "out of reach past it");
      /* the reach is the same every way, to the rounding of its units */
      {
         s32 k = (reach - 256) / len, k2 = (reach + 256) / len;
         check(wo_gfx_reach_in(dirs[d][0] * k, dirs[d][1] * k,
                  dirs[d][2] * k, 0)
               && !wo_gfx_reach_in(dirs[d][0] * k2, dirs[d][1] * k2,
                  dirs[d][2] * k2, 0),
               "the reach is the same in every direction");
      }
   }
   for (r = 0; r <= 20000; r += 5000)
      check(wo_gfx_reach_in(reach + r - 128, 0, 0, r)
            && !wo_gfx_reach_in(reach + r + 256, 0, 0, r),
            "an object's radius widens the reach by itself");
}

static void put16(unsigned char *p, int v)
{
   p[0] = (unsigned char)v;
   p[1] = (unsigned char)(v >> 8);
}

static int get16(const unsigned char *p)
{
   return (short)(p[0] | (p[1] << 8));
}

static void sprite_test(void)
{
   /* a textured triangle, a hanging sprite, a Gouraud quad, a standing
    * sprite, a spline, then a type the game has not */
   static const int types[] = { 6, 11, 7, 10, 20, 9 };
   unsigned char prims[512], was[512];
   u32 size[WO_GFX_SPRITES];
   unsigned i, at = 0, spr[2], ns = 0;
   for (i = 0; i < sizeof(prims); i++)
      prims[i] = (unsigned char)(i * 37 + 11);
   for (i = 0; i < 6; i++)
   {
      put16(prims + at, types[i]);
      if (types[i] == 10 || types[i] == 11)
      {
         spr[ns++] = at;
         put16(prims + at + 6, 1200 + 100 * (int)i);
         put16(prims + at + 8, 2603 + (int)i);
      }
      if (types[i] == 9)
         break;
      at += wo_gfx_prim_bytes[types[i]];
   }
   memcpy(was, prims, sizeof(prims));
   wo_gfx_sprite_sizes(prims, 6, size, 2, 0);
   check(get16(prims + spr[0] + 6) == 1300 / 4
         && get16(prims + spr[0] + 8) == 2604 / 4
         && get16(prims + spr[1] + 6) == 1500 / 4
         && get16(prims + spr[1] + 8) == 2606 / 4,
         "each sprite's size is quartered");
   for (i = 0; i < sizeof(prims); i++)
      if (prims[i] != was[i]
            && !((i >= spr[0] + 6 && i < spr[0] + 10)
               || (i >= spr[1] + 6 && i < spr[1] + 10)))
         break;
   check(i == sizeof(prims), "nothing but the sprites' sizes is written");
   wo_gfx_sprite_sizes(prims, 6, size, 2, 1);
   check(!memcmp(prims, was, sizeof(prims)),
         "the sizes are put back as they were");
}

static void hidden_test(void)
{
   /* a list reaching 40,000 units (units of 64, squared) */
   const u32 reach2 = (40000 >> 6) * (40000 >> 6);
   check(wo_gfx_obj_hidden(0, 20000, 0, 0, reach2),
         "left out within its list's reach: hidden");
   check(wo_gfx_obj_hidden(0, 0, -30000, 20000, reach2),
         "hidden in any direction within the reach");
   check(!wo_gfx_obj_hidden(1, 20000, 0, 0, reach2),
         "named by the list: not hidden");
   check(!wo_gfx_obj_hidden(0, 50000, 0, 0, reach2)
         && !wo_gfx_obj_hidden(0, 0, 30000, 30000, reach2),
         "past the list's reach: the list says nothing of it");
   check(!wo_gfx_obj_hidden(0, 0x7fffffff, 0, 0, reach2)
         && !wo_gfx_obj_hidden(0, -0x7fffffff, 0, 0, 0xffffffffu),
         "far past it, however far, not hidden");
   check(!wo_gfx_obj_hidden(0, 1000, 0, 0, 0),
         "a list that names nothing near hides nothing past its middle");
}

static void ring_test(void)
{
   check(WO_GFX_BIG_FAR_RING_N / 3 >= 4000 + 1300 + 1300,
         "the far track's part holds the most the far and middle bands "
         "took, with room for the sections the game's lists skip");
   check(WO_GFX_BIG_RING_N / 4 >= 600,
         "the finest band's part holds the most a picture took");
}

int main(void)
{
   drawn_test();
   reach_test();
   sprite_test();
   hidden_test();
   ring_test();
   if (wo_gfx_test_failures)
   {
      printf("wo_gfx: %d failed\n", wo_gfx_test_failures);
      return 1;
   }
   printf("wo_gfx: ok\n");
   return 0;
}
