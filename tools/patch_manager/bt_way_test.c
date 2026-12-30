/* The way of a battle model's bone between two frames
 * (patch_manager/ff7/bt_way.h), kept once a frame, against each number
 * worked out again for every picture (bt_s16pair):
 *  - for poses of every kind, with a frame before them and without, at
 *    every fraction, all four words are the same;
 *  - at the end it is the frame's own, angles as it writes them;
 *  - a pose written the other way round does not turn;
 *  - with the pose cut, the angles are the frame's and the place moves.
 *
 *   cc -std=c89 -pedantic -Wall -o bt_way_test bt_way_test.c
 *   ./bt_way_test */
#include <stdio.h>

typedef unsigned int u32;
typedef int s32;
typedef short s16;

#include "../../patch_manager/ff7/ff_between.h"
#include "../../patch_manager/ff7/bt_way.h"

static int failures;
static u32 seed = 1;

static void check(int ok, const char *what, u32 a, u32 b)
{
   if (!ok && failures++ < 20)
      printf("[bt_way] FAIL: %s (%x, %x)\n", what, a, b);
}

static u32 rnd(u32 n)
{
   seed = seed * 1103515245u + 12345u;
   return (seed >> 16) % n;
}

static u32 two(u32 h, u32 l)
{
   return h << 16 | (l & 0xffffu);
}

static u32 near_to(u32 w, u32 by)
{
   return two((w >> 16) + rnd(2 * by + 1) - by, w + rnd(2 * by + 1) - by);
}

static u32 plain(const u32 *z, const u32 *a, const u32 *b, u32 f, u32 *o)
{
   const u32 hz = z != 0;
   u32 at[3], zt[3];
   if (!hz)
      z = a;
   bt_turn(a, b, at);
   bt_turn(z, at, zt);
   o[0] = bt_s16pair(zt[1], at[1], b[1], f, 1, hz);
   o[1] = (b[2] & 0xffff0000u)
      | (bt_s16pair(zt[2], at[2], b[2], f, 1, hz) & 0xffffu);
   o[2] = bt_s16pair(z[3], a[3], b[3], f, 0, hz);
   o[3] = (b[4] & 0xffff0000u)
      | (bt_s16pair(z[4], a[4], b[4], f, 0, hz) & 0xffffu);
   return bt_abs(bt_wrap((s16)b[1] - (s16)at[1])) > BT_CUT_POSE
      || bt_abs(bt_wrap(((s32)b[1] >> 16) - ((s32)at[1] >> 16)))
         > BT_CUT_POSE
      || bt_abs(bt_wrap((s16)b[2] - (s16)at[2])) > BT_CUT_POSE;
}

int main(void)
{
   static const u32 steps[6] = {0, 3, 200, 900, 2200, 6000};
   struct bt_way w;
   u32 z[5], a[5], b[5], o[4], q[4], n, i, k, f, cut, moved = 0, cuts = 0;
   for (n = 0; n < 200000; n++)
   {
      u32 turn = steps[rnd(5)], go = steps[rnd(6)], hz = rnd(4);
      for (i = 1; i < 5; i++)
      {
         u32 by = i < 3 ? turn : go;
         a[i] = i < 3 ? two(rnd(4096), rnd(8192) - 2048)
            : two(rnd(12000) - 6000, rnd(12000) - 6000);
         b[i] = near_to(a[i], by);
         z[i] = rnd(3) ? two(2 * (a[i] >> 16) - (b[i] >> 16),
               2 * a[i] - b[i]) : near_to(a[i], by);
      }
      if (!rnd(4))
      {
         /* the same angles written the other way */
         b[1] = two((b[1] >> 16) + 2048, 2048 - b[1]);
         b[2] += 2048;
      }
      cut = bt_way_make(&w, hz ? z : 0, a, b);
      for (k = 0; k <= 8; k++)
      {
         f = k * 512;
         check(plain(hz ? z : 0, a, b, f, q) == cut, "whether it is cut", n, f);
         bt_way_put(o, &w, b, f, w.move);
         for (i = 0; i < 4; i++)
            check(o[i] == q[i], "a word", o[i], q[i]);
         if (k == 8)
            for (i = 0; i < 4; i++)
               check(o[i] == b[i + 1], "the frame's own", o[i], b[i + 1]);
         bt_way_put(o, &w, b, f, w.move & ~BT_WAY_TURNS);
         check(o[0] == b[1] && o[1] == b[2] && o[2] == q[2] && o[3] == q[3],
               "a pose cut", n, f);
      }
      moved += w.move != 0;
      cuts  += cut;
   }
   check(moved > 100000 && cuts > 1000, "too few of a kind", moved, cuts);

   a[1] = two(300, 100);
   a[2] = 50;
   a[3] = a[4] = 0;
   b[1] = two(300 + 2048, 2048 - 100);
   b[2] = 50 + 2048;
   b[3] = b[4] = 0;
   check(!bt_way_make(&w, 0, a, b) && !w.move, "the other way round",
         w.move, 0);

   if (failures)
      return 1;
   printf("[bt_way] all checks passed\n");
   return 0;
}
