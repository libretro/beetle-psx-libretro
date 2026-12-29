/* A model's bones between two ticks' (patch_manager/ff7/ff_bones.h):
 *  - a bone that keeps its rotation, or turns a little, is between the two
 *    ticks', every part of it on the line from one to the other;
 *  - one turned further keeps its size at every fraction: what is between
 *    is never smaller than 0.9 of it any way, whatever the size it is
 *    drawn at;
 *  - with one turned right round, those turned far are the later tick's
 *    and the rest still go between; if one goes far as well, or is put
 *    elsewhere, all are the later tick's, but not where the first bone
 *    goes on as it did;
 *  - the later tick's picture is that tick's bones, word for word;
 *  - how is found once: with it any fraction is what a fresh one gives.
 *
 *   cc -std=c89 -pedantic -Wall -o ff_bones_test ff_bones_test.c -lm
 *   ./ff_bones_test */
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef int s32;

#include "../../patch_manager/ff7/ff_bones.h"

static int failures;

static void check(int ok, const char *what, double a, double b)
{
   if (ok)
      return;
   if (failures++ < 20)
      printf("[ff_bones] FAIL: %s (%g, %g)\n", what, a, b);
}

static int elem(const u32 *bone, u32 j)
{
   return (short)(j & 1 ? bone[j / 2] >> 16 : bone[j / 2]);
}

/* A bone: turned so many degrees about an axis that is none of the
 * matrix's, of a size, at a place */
static void bone(s32 *w, double degrees, double size, s32 x, s32 y, s32 z)
{
   static const double k[3] = {0.48, 0.6, 0.64};
   double c = cos(degrees * 3.14159265358979 / 180);
   double s = sin(degrees * 3.14159265358979 / 180);
   u32 e[9], i, j;
   for (i = 0; i < 3; i++)
      for (j = 0; j < 3; j++)
      {
         double v = (1 - c) * k[i] * k[j];
         if (i == j)
            v += c;
         else
            v += ((j + 3 - i) % 3 == 1 ? -s : s) * k[3 - i - j];
         e[i * 3 + j] = (u32)(s32)floor(v * size * 4096 + 0.5) & 0xffff;
      }
   for (i = 0; i < 4; i++)
      w[i] = (s32)(e[i * 2] | e[i * 2 + 1] << 16);
   w[4] = (s32)(e[8] | 0x12340000u);
   w[5] = x;
   w[6] = y;
   w[7] = z;
}

/* the least of its size each way, of what it is drawn at */
static double least(const u32 *b, double size)
{
   double low = 9;
   u32 i;
   for (i = 0; i < 3; i++)
   {
      double x = elem(b, i), y = elem(b, i + 3), z = elem(b, i + 6);
      double v = sqrt(x * x + y * y + z * z) / (size * 4096);
      if (v < low)
         low = v;
   }
   return low;
}

static int same(const u32 *a, const s32 *b, u32 words)
{
   return !memcmp(a, b, words * 4);
}

int main(void)
{
   static const double sizes[4] = {0.07, 0.5, 1, 7};
   static const s32 still[3] = {0, 0, 0};
   s32 a[32], b[32], went[3];
   u32 out[32], f, i, j, k;
   unsigned char how[4];

   for (k = 0; k < 4; k++)
      for (i = 0; i <= 115; i += 5)
      {
         bone(a, 10, sizes[k], 100, -20, 3000);
         bone(b, 10.0 + i, sizes[k], 120, -20, 2990);
         ff_bones_how(how, a, b, 8, still);
         for (f = 0; f <= 4096; f += 512)
         {
            ff_bones_put(out, a, b, 8, f, how);
            check(least(out, sizes[k]) > 0.9, "a bone shrinks", i, f);
            check((s32)out[5] == 100 + (s32)(20 * f >> 12)
                  && (s32)out[6] == -20
                  && (s32)out[7] == 3000 + ((-10 * (s32)f) >> 12),
                  "its place is not on the way", i, f);
            check(out[4] >> 16 == 0x1234, "a word's other half", i, f);
            if (i <= 30)
               for (j = 0; j < 9; j++)
               {
                  s32 v = elem((u32 *)a, j), w = elem((u32 *)b, j);
                  check(elem(out, j) == v + (((w - v) * (s32)f) >> 12),
                        "a part is not on the line", i, f);
               }
         }
         check(same(out, b, 8), "the later tick's own", i, f);
      }

   /* four: one that hardly turns, one by 50, one by 90 and one right round */
   for (k = 0; k < 4; k++)
      bone(a + k * 8, 0, 1, 0, 0, 1000);
   bone(b, 5, 1, 10, 0, 1000);
   bone(b + 8, 50, 1, 10, 0, 1000);
   bone(b + 16, 90, 1, 10, 0, 1000);
   bone(b + 24, 170, 1, 10, 0, 1000);
   ff_bones_how(how, a, b, 32, still);
   ff_bones_put(out, a, b, 32, 2048, how);
   check(out[5] == 5 && out[13] == 5, "those that turn less stay", 0, 0);
   check(least(out + 8, 1) > 0.9, "one of them shrinks", 0, 0);
   check(same(out + 16, b + 16, 16), "those turned far are the tick's", 0, 0);
   b[8 + 5] = FF_CUT_POSE + 1;
   ff_bones_how(how, a, b, 32, still);
   ff_bones_put(out, a, b, 32, 2048, how);
   check(same(out, b, 32), "another pose", 0, 0);

   /* put elsewhere: a cut, but not where it goes on as before */
   for (k = 0; k < 4; k++)
   {
      bone(b + k * 8, 5, 1, 0, 0, 1000);
      b[k * 8 + 5] = k == 3 ? FF_CUT_BONE + 1 : 0;
   }
   ff_bones_how(how, a, b, 32, still);
   ff_bones_put(out, a, b, 32, 2048, how);
   check(same(out, b, 32), "a bone put elsewhere", 0, 0);
   went[0] = FF_CUT_BONE - FF_ON_BONE + 1;
   went[1] = went[2] = 0;
   ff_bones_how(how, a, b, 32, went);
   ff_bones_put(out, a, b, 32, 2048, how);
   check(out[24 + 5] == (FF_CUT_BONE + 1) / 2, "one that goes on", 0, 0);

   if (failures)
      return 1;
   printf("[ff_bones] all checks passed\n");
   return 0;
}
