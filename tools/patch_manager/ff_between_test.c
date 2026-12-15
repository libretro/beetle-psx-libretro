/* What the builders of pictures between a game's own share
 * (patch_manager/ff7/ff_between.h), against a model of the core with
 * Stock Time: P presents in F fields, present i beginning i * F / P
 * fields in, and a present that begins before a field showing the
 * picture the display had when it began. For every rate the core offers
 * and flips at every field, even and odd:
 *  - the present a field begins inside, and the first that begins at or
 *    after it, are the model's;
 *  - a flip is seen from the present the builders place it at, and not
 *    from the one before;
 *  - the presents between two flips are slots 1 .. n-1 after the first,
 *    none of them one the game's own picture is shown at;
 *  - a slot is not taken again while the picture put in it is still to
 *    be scanned, the next tick's builder running as soon as it can;
 *  - a present base found at one rate is found again at another, the
 *    setting changed with the game running.
 * And a word between two ticks' is the tick's where either is an address
 * of the console's RAM or scratchpad, so no step part of the way is an
 * address a word cannot be loaded from; other words still move.
 *
 *   cc -std=c89 -pedantic -Wall -o ff_between_test ff_between_test.c
 *   ./ff_between_test */
#include <stdio.h>

typedef unsigned int u32;
typedef int s32;

#include "../../patch_manager/ff7/ff_between.h"

static int failures;

static void check(int ok, const char *what, u32 np, u32 nf, u32 field)
{
   if (!ok)
   {
      if (failures < 20)
         printf("FAIL: %s (%u presents in %u fields, field %u)\n", what,
               np, nf, field);
      failures++;
   }
}

static void check_word(int ok, const char *what, u32 word)
{
   if (!ok)
   {
      if (failures < 20)
         printf("FAIL: %s (0x%08x)\n", what, word);
      failures++;
   }
}

/* the model: present i begins at i * nf / np fields, compared as
 * i * nf against field * np */
static u32 model_in(u32 field, u32 np, u32 nf)
{
   u32 i = 0;
   while ((i + 1) * nf <= field * np)
      i++;
   return i;
}

static u32 model_at(u32 field, u32 np, u32 nf)
{
   u32 i = 0;
   while (i * nf < field * np)
      i++;
   return i;
}

/* the last of the flips (at the fields given) that present i shows: the
 * display it has at the time it begins */
static int model_shows(u32 i, u32 np, u32 nf, const u32 *flips, int n)
{
   int k, shown = -1;
   for (k = 0; k < n; k++)
      if (flips[k] * np <= i * nf)
         shown = k;
   return shown;
}

static void presents(u32 np, u32 nf)
{
   u32 field, step;
   for (field = 0; field < 600; field++)
   {
      check(FF_PRESENT_IN(field, np, nf) == model_in(field, np, nf),
            "the present a field begins inside", np, nf, field);
      check(FF_PRESENT_AT(field, np, nf) == model_at(field, np, nf),
            "the first present at or after a field", np, nf, field);
   }
   /* the game flips every step fields, starting at an even field and at
    * an odd one */
   for (step = 1; step <= 4; step++)
   {
      u32 start;
      for (start = 1; start <= 2; start++)
      {
         u32 flips[64];
         int n = 0, t;
         for (t = 0; t < 64; t++)
            flips[n++] = start + (u32)t * step;
         for (t = 0; t + 1 < n; t++)
         {
            u32 at = FF_PRESENT_AT(flips[t], np, nf), k;
            u32 next = FF_PRESENT_AT(flips[t + 1], np, nf);
            u32 pres = FF_PRESENTS_AFTER(flips[t], step, np, nf);
            check(model_shows(at, np, nf, flips, n) == t,
                  "a flip is seen from its present", np, nf, flips[t]);
            check(!at || model_shows(at - 1, np, nf, flips, n) == t - 1,
                  "the present before a flip shows the picture before",
                  np, nf, flips[t]);
            check(pres == next - at, "the presents between two flips",
                  np, nf, flips[t]);
            if (pres > next - at)
               pres = next - at;
            for (k = 1; k < pres; k++)
               check(model_shows(at + k, np, nf, flips, n) == t,
                     "a slot between two flips shows the first", np, nf,
                     flips[t]);
         }
      }
   }
}

/* Slots: tick t's builder runs at the start of the field before its flip
 * at the soonest, and puts its pictures in the slots for the presents
 * after the flip (no more than four presents to a tick, as the builders
 * take them); no slot may be taken while a picture put in it before is
 * still to be scanned to its end */
static void slots(u32 np, u32 nf)
{
   u32 step, start;
   for (step = 1; step <= 4; step++)
      for (start = 1; start <= 2; start++)
      {
         u32 held[8];   /* the present each slot's picture is for, +1 */
         int t;
         for (t = 0; t < 8; t++)
            held[t] = 0;
         for (t = 1; t < 64; t++)
         {
            u32 u = start + (u32)t * step, at = FF_PRESENT_AT(u, np, nf);
            u32 pres = FF_PRESENTS_AFTER(u, step, np, nf), k;
            u32 now = (u - 1) * np;  /* the builder's time, in nf parts */
            if (pres > 4)   /* the builders make none past 4 */
               continue;
            for (k = 1; k < pres; k++)
            {
               u32 sl = FF_SLOT(at, k);
               /* the picture held ends at present held, in nf parts */
               check(!held[sl] || held[sl] * nf <= now,
                     "a slot is free when a builder takes it", np, nf, u);
               held[sl] = at + k + 1;
            }
         }
      }
}

/* A rate changed with the game running: presents counted at np0/nf0 up to
 * field sw, at np1/nf1 after it. A builder each field keeps the least
 * (present - FF_PRESENT_IN) as its base while FF_BASE_STANDS; from the
 * first field after the change on, base + FF_PRESENT_AT is the present
 * a flip is seen from */
static void rates(u32 np0, u32 nf0, u32 np1, u32 nf1)
{
   u32 sw, v, kept = 0, known = 0;
   for (sw = 20; sw <= 40; sw += 20)
      for (v = 0; v < sw + 60; v++)
      {
         u32 p, base;
         if (v <= sw)
            p = model_in(v, np0, nf0);
         else
            p = model_in(sw, np0, nf0) + model_in(v - sw, np1, nf1);
         if (v <= sw)
         {
            base = p - FF_PRESENT_IN(v, np0, nf0);
            if (!FF_BASE_STANDS(known, kept, base, np0, nf0))
               kept = base;
            known = FF_RATE(np0, nf0);
            continue;
         }
         base = p - FF_PRESENT_IN(v, np1, nf1);
         if (!FF_BASE_STANDS(known, kept, base, np1, nf1))
            kept = base;
         known = FF_RATE(np1, nf1);
         check(kept + FF_PRESENT_AT(v + 1, np1, nf1)
               == model_in(sw, np0, nf0) + model_at(v + 1 - sw, np1, nf1),
               "a flip after a change of rate is placed at the new one",
               np1, nf1, v);
      }
}

/* a halfword's step part of the way, as the area builders take it */
static u32 move(u32 a, u32 b, u32 f)
{
   s32 d = (s32)(short)(b - a);
   if (d >= -1 && d <= 1)
      return b;
   if (d < -1024 || d > 1024)
      return b;
   return (a + (u32)((d * (s32)f) >> 12)) & 0xffffu;
}

static u32 word_between(u32 wa, u32 wb, u32 f)
{
   if (FF_POINTER(wa) || FF_POINTER(wb))
      wa = wb;
   return move(wa & 0xffffu, wb & 0xffffu, f)
      | move(wa >> 16, wb >> 16, f) << 16;
}

static void pointers(void)
{
   static const u32 ptr[] = {
      0x800b2a9cu, 0x800b2aa4u, 0x80000000u, 0x801ffffcu, 0x807ffff0u,
      0xa000e290u, 0x1f800000u, 0x1f8003fcu
   };
   static const u32 not_ptr[] = {
      0x000036b0u, 0x00000b66u, 0xffe3009du, 0x00020000u, 0xffb20094u,
      0x80800000u, 0x1f801070u, 0x00000000u
   };
   static const u32 frac[] = { 1365, 2048, 2730, 1024, 3072 };
   unsigned i, k;
   for (i = 0; i < sizeof(ptr) / sizeof(ptr[0]); i++)
   {
      check_word(FF_POINTER(ptr[i]), "an address of RAM or scratchpad",
            ptr[i]);
      for (k = 0; k < sizeof(frac) / sizeof(frac[0]); k++)
      {
         u32 b = ptr[i] + 8u, w = word_between(ptr[i], b, frac[k]);
         check_word(w == b, "a pointer between two ticks is the tick's",
               ptr[i]);
         check_word(!(w & 3u),
               "a pointer between two ticks can be loaded from", ptr[i]);
      }
   }
   for (i = 0; i < sizeof(not_ptr) / sizeof(not_ptr[0]); i++)
      check_word(!FF_POINTER(not_ptr[i]), "not an address", not_ptr[i]);
   /* other words still move part of the way */
   check_word(word_between(0x00100010u, 0x00400040u, 2048) == 0x00280028u,
         "a word that is no address moves", 0x00100010u);
}

int main(void)
{
   presents(1, 1);
   presents(2, 1);
   presents(3, 2);
   presents(5, 2);
   presents(4, 1);
   slots(1, 1);
   slots(2, 1);
   slots(3, 2);
   slots(5, 2);
   slots(4, 1);
   {
      static const u32 r[5][2] = { {1, 1}, {2, 1}, {3, 2}, {5, 2}, {4, 1} };
      unsigned i, j;
      for (i = 0; i < 5; i++)
         for (j = 0; j < 5; j++)
            if (i != j)
               rates(r[i][0], r[i][1], r[j][0], r[j][1]);
   }
   pointers();
   if (failures)
   {
      printf("ff_between: %d failed\n", failures);
      return 1;
   }
   printf("ff_between: ok\n");
   return 0;
}
