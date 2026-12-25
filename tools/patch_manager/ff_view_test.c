/* The view of a scene that goes along a line from one corner to the other
 * (patch_manager/ff7/ff_view.h), for places all over scenes of many sizes:
 *  - it is the place the numbers without cutting have, to a 64th of a pixel;
 *  - it is less than two and a half pixels from the game's own whole pixels, worked out
 *    here from whole pixels in the game's steps, so it is taken for the same
 *    view;
 *  - a place that goes on a little has its view go on by no more.
 *
 *   cc -std=c89 -pedantic -Wall -o ff_view_test ff_view_test.c -lm
 *   ./ff_view_test */
#include <stdio.h>
#include <math.h>

typedef unsigned int u32;
typedef int s32;

#include "../../patch_manager/ff7/ff_view.h"

static int failures;

static void check(int ok, const char *what, u32 kind, const s32 *view)
{
   if (!ok)
   {
      if (failures < 20)
         printf("FAIL: %s (line %u, from %d %d)\n", what, kind,
               view[0], view[1]);
      failures++;
   }
}

/* the game's: the view in whole pixels, each quotient cut toward zero and
 * then shifted down */
static void game(u32 kind, const s32 *low, const s32 *high, s32 *at)
{
   const s32 dx = high[0] - low[0] - 320;
   const s32 px = low[0] - (at[0] - 160);
   s32 dy, py, on, len, y;
   if (kind == 1)
   {
      dy  = high[1] - low[1] - 240;
      py  = low[1] - (at[1] - 120);
      y   = low[1] + 120;
      len = (dx * dx + dy * dy) >> 8;
   }
   else
   {
      dy  = low[1] - (high[1] - 240);
      py  = high[1] - (at[1] + 120);
      y   = high[1] - 120;
      len = (dx * dx + (low[1] - high[1]) * dy) >> 8;
   }
   on    = -(px * dx + py * dy);
   at[0] = ((on * dx / len) >> 8) + 160 + low[0];
   at[1] = ((on * dy / len) >> 8) + y;
}

static void exact(u32 kind, const s32 *low, const s32 *high, const s32 *view,
      double *at)
{
   const double dx = high[0] - low[0] - 320, dy = high[1] - low[1] - 240;
   const double x  = low[0] + 160;
   const double y  = kind == 1 ? low[1] + 120 : high[1] - 120;
   const double s  = kind == 1 ? dy : -dy;
   const double on = ((view[0] / 4096.0 - x) * dx
         + (view[1] / 4096.0 - y) * s)
      / (dx * dx + (kind == 1 ? dy : dy + 240) * dy);
   at[0] = x + on * dx;
   at[1] = y + on * s;
}

static void scene(u32 kind, s32 lx, s32 ly, s32 hx, s32 hy)
{
   s32 low[2], high[2], from[2], view[2], near_[2], cut[2];
   double at[2];
   s32 i, j, k;
   low[0]  = lx;
   low[1]  = ly;
   high[0] = hx;
   high[1] = hy;
   for (i = 0; i <= 64; i++)
      for (j = 0; j <= 64; j++)
      {
         from[0] = (lx + 160) * 4096 + (hx - lx - 320) * 64 * i;
         from[1] = (ly + 120) * 4096 + (hy - ly - 240) * 64 * j;
         /* (anywhere in the pixel) */
         if (i < 64 && j < 64)
         {
            from[0] += (i * 977 + j * 131) & 4095;
            from[1] += (i * 389 + j * 1511) & 4095;
         }
         for (k = 0; k < 2; k++)
         {
            view[k]  = from[k];
            near_[k] = from[k] + 256;
            cut[k]   = from[k] >> 12;
         }
         ff_view_line(kind, low, high, view);
         ff_view_line(kind, low, high, near_);
         exact(kind, low, high, from, at);
         game(kind, low, high, cut);
         for (k = 0; k < 2; k++)
         {
            check(fabs(view[k] / 4096.0 - at[k]) < 1.0 / 64,
                  "the view on its line", kind, from);
            check(fabs(view[k] / 4096.0 - cut[k]) < 2.5,
                  "the view by the game's own", kind, from);
            check(near_[k] - view[k] <= 384 && view[k] - near_[k] <= 384,
                  "the view goes on with its place", kind, from);
         }
      }
}

int main(void)
{
   u32 kind;
   for (kind = 1; kind <= 2; kind++)
   {
      scene(kind, -400, -208, 400, 192);
      scene(kind, -400, -208, 400, 208);
      scene(kind, -320, -224, 296, 184);
      scene(kind, -200, -150, 200, 150);
      scene(kind, -500, -300, 480, 310);
      scene(kind, -160, -300, 170, 200);
   }
   if (failures)
   {
      printf("ff_view: %d failed\n", failures);
      return 1;
   }
   printf("ff_view: ok\n");
   return 0;
}
