/* Regression test for the software rasteriser's upscaled U/V sampling
 * (mednafen/psx/gpu_uv_phase.h), the seed and slope DrawTriangle uses.
 *
 * Sub-pixels sample at their top-left corner and step by the per-pixel
 * slope from the seed, exactly as DrawSpan walks a span. Checked:
 *
 *  - 2D (sprite phase): every 1:1 span, forward and flipped, on either
 *    axis, at every width and upscale factor, samples on each sub-pixel
 *    the texel its native pixel samples. A native half-texel seed shifts
 *    these sprites by half a pixel and bleeds the texel past the edge;
 *  - 3D phase: integer magnifications keep native texel phase on every
 *    sub-pixel, and both phases equal the native seed at 1x;
 *  - slope: an upscaled triangle's slope is exactly the native slope
 *    divided by the scale within fixed-point rounding, up to the largest
 *    triangle the decoder keeps.
 *    Truncating at native precision, or int32 products, breaks this;
 *  - Gouraud: a colour slope equals the exact 64-bit quotient for every
 *    cross product and area a triangle reaches at 1x..16x; an int32
 *    product overflows from 4x (UBSan stops the sanitized build).
 *
 * Build and run: tools/uv_phase/run.sh */

#include <stdio.h>
#include <stdlib.h>

#include "mednafen/psx/gpu_uv_phase.h"

#define MAX_SCALE 16

static unsigned failures = 0;

static void fail(const char *what, unsigned scale, int a, int b, int w,
      int sub, unsigned want, unsigned got)
{
   if (failures < 16)
      fprintf(stderr, "FAIL %s scale=%u u %d->%d width=%d sub-pixel %d: "
            "native texel %u, got %u\n", what, scale, a, b, w, sub, want, got);
   failures++;
}

static unsigned texel(uint32_t u)
{
   return (u >> (COORD_FBS + COORD_POST_PADDING)) & 0xffu;
}

/* Slope of the attribute along the span axis for the right triangle
 * (0,0,a) (w,0,b) (0,h,a), scaled by the given factor, as CALCIS computes it.
 * The cross axis is the same expression with x and y exchanged. */
static uint32_t span_delta(int a, int b, int w, unsigned scale)
{
   const int32_t ws = (int32_t)w * scale;
   const int32_t hs = (int32_t)8 * scale;
   const int32_t cis = (b - a) * hs;
   const int32_t denom = ws * hs;
   return gpu_uv_delta(cis, denom, scale);
}

static void check_span(const char *what, int a, int b, int w,
      unsigned scale, bool sprite_phase, bool flipped)
{
   const uint32_t nd = span_delta(a, b, w, 1);
   const uint32_t nseed = gpu_uv_seed(a, 1, sprite_phase, flipped);
   const uint32_t d = span_delta(a, b, w, scale);
   const uint32_t seed = gpu_uv_seed(a, scale, sprite_phase, flipped);
   int x;
   for (x = 0; x < (w * scale); x++)
   {
      unsigned want = texel(nseed + nd * (uint32_t)(x / scale));
      unsigned got = texel(seed + d * (uint32_t)x);
      if (got != want)
      {
         fail(what, scale, a, b, w, x, want, got);
         return;
      }
   }
}

static void check_sprites(void)
{
   unsigned scale;
   for (scale = 1; scale <= MAX_SCALE; scale++)
   {
      int w;
      for (w = 1; w <= 255; w++)
      {
         int u0;
         for (u0 = 0; u0 + w <= 255; u0 += 37)
         {
            check_span("2d forward", u0, u0 + w, w, scale, true, false);
            check_span("2d flipped", u0 + w, u0, w, scale, true, true);
         }
      }
   }
}

static void check_magnified(void)
{
   unsigned scale;
   for (scale = 1; scale <= MAX_SCALE; scale++)
   {
      int m;
      for (m = 2; m <= 8; m *= 2)
      {
         int w;
         for (w = m; w <= 255; w += m)
            check_span("3d magnified", 0, w / m, w, scale, false, false);
      }
   }
}

static void check_native_seed(void)
{
   int u;
   for (u = 0; u < 256; u++)
   {
      uint32_t want = (uint32_t)(COORD_MF_INT(u) + (1 << (COORD_FBS - 1)))
            << COORD_POST_PADDING;
      if (gpu_uv_seed(u, 1, true, true) != want ||
          gpu_uv_seed(u, 1, true, false) != want ||
          gpu_uv_seed(u, 1, false, false) != want)
         fail("native seed", 1, u, u, 0, 0, texel(want),
               texel(gpu_uv_seed(u, 1, true, true)));
   }
}

/* CALCIS for an arbitrary triangle, as the decoder evaluates it. */
static int32_t calcis(const int32_t *x, const int32_t *y)
{
   return ((x[1] - x[0]) * (y[2] - y[1])) - ((x[2] - x[1]) * (y[1] - y[0]));
}

static void check_slope_case(const int32_t *px, const int32_t *py,
      const int32_t *pu)
{
   int32_t denom0 = calcis(px, py);
   int32_t cis0 = calcis(pu, py);
   uint32_t native;
   unsigned scale;
   if (!denom0)
      return;
   native = gpu_uv_delta(cis0, denom0, 1);
   for (scale = 1; scale <= MAX_SCALE; scale++)
   {
      int32_t x[3], y[3];
      int i;
      uint32_t got;
      for (i = 0; i < 3; i++)
      {
         x[i] = px[i] * scale;
         y[i] = py[i] * scale;
      }
      got = gpu_uv_delta(calcis(pu, y), calcis(x, y), scale);
      /* Signed fixed-point truncation can lose at most scale - 1 units. */
      if ((uint32_t)(got * scale - native) >= scale &&
            (uint32_t)(native - got * scale) >= scale)
      {
         fail("slope", scale, pu[0], pu[1], px[1] - px[0], 0,
               (unsigned)(native >> 12), (unsigned)((got * scale) >> 12));
         return;
      }
   }
}

static void check_slopes(void)
{
   /* Largest extents the decoder keeps: x spans < 1024, y spans < 512. */
   static const int32_t big_x[3] = { 0, 1023, 0 };
   static const int32_t big_y[3] = { 0, 0, 511 };
   static const int32_t big_u[3] = { 0, 255, 0 };
   static const int32_t big_ur[3] = { 255, 0, 255 };
   unsigned seed = 12345u;
   int n;
   check_slope_case(big_x, big_y, big_u);
   check_slope_case(big_x, big_y, big_ur);
   for (n = 0; n < 200000; n++)
   {
      int32_t x[3], y[3], u[3];
      int i;
      for (i = 0; i < 3; i++)
      {
         seed = seed * 1103515245u + 12345u;
         x[i] = (int32_t)((seed >> 8) % 1024u);
         seed = seed * 1103515245u + 12345u;
         y[i] = (int32_t)((seed >> 8) % 512u);
         seed = seed * 1103515245u + 12345u;
         u[i] = (int32_t)((seed >> 8) & 0xffu);
      }
      check_slope_case(x, y, u);
   }
}

/* The reference: the cross product times 4096, divided exactly. */
static uint32_t color_reference(int32_t cross, int32_t area)
{
   return (uint32_t)((int64_t)cross * (1 << COORD_FBS) / area)
      << COORD_POST_PADDING;
}

static void check_color(int32_t cross, int32_t area, unsigned scale)
{
   const uint32_t want = color_reference(cross, area);
   const uint32_t got  = gpu_color_delta(cross, area);
   if (got != want)
   {
      if (failures < 16)
         fprintf(stderr, "FAIL gouraud scale=%u cross %ld area %ld: "
               "want %08lx, got %08lx\n", scale, (long)cross, (long)area,
               (unsigned long)want, (unsigned long)got);
      failures++;
   }
}

/* An edge's step, and U/V's slope at 1x, against whole numbers divided: the
 * quotients next to a whole number are those that could be rounded over */
static void check_divide(void)
{
   uint32_t seed = 1;
   long n;
   int32_t dx, dy;
   for (dy = 1; dy <= 511 * 16; dy += (dy < 1100) ? 1 : 37)
      for (dx = -1023 * 16; dx <= 1023 * 16; dx += (dy < 1100) ? 13 : 57)
      {
         int64_t want = (int64_t)dx * ((int64_t)1 << 32);
         if (want < 0)
            want -= dy - 1;
         if (want > 0)
            want += dy - 1;
         want /= dy;
         if (gpu_edge_step(dx, dy) != want)
         {
            if (failures < 16)
               fprintf(stderr, "FAIL edge step %ld / %ld\n", (long)dx, (long)dy);
            failures++;
         }
      }
   for (n = 0; n < 4000000; n++)
   {
      int32_t area, near_whole, cross;
      seed  = seed * 1664525u + 1013904223u;
      area  = (int32_t)((seed >> 11) >> (seed & 15)) + 1;
      seed  = seed * 1664525u + 1013904223u;
      cross = (int32_t)(seed >> 13) - (1 << 18);
      /* (one short of a whole number of areas, or it, or one more) */
      near_whole = (int32_t)((int64_t)cross / area * area) + (int32_t)(n % 3) - 1;
      if (near_whole > -(1 << 18) && near_whole < (1 << 18) && (n & 1))
         cross = near_whole;
      if (gpu_uv_delta(cross, (n & 2) ? -area : area, 1)
            != color_reference(cross, (n & 2) ? -area : area))
      {
         if (failures < 16)
            fprintf(stderr, "FAIL slope %ld / %ld\n", (long)cross, (long)area);
         failures++;
      }
   }
}

static void check_gouraud(void)
{
   unsigned scale;
   for (scale = 1; scale <= 16; scale++)
   {
      /* CALCIS(r, y): colour spans up to 255 times y spans up to 511
       * scaled pixels, two terms; the area is twice the scaled triangle */
      const int32_t cross_max = 2 * 255 * 511 * (int32_t)scale;
      const int32_t area_max  = 2 * 1023 * 511 * (int32_t)(scale * scale);
      static const int32_t frac[] = { 1, 3, 7, 64, 255, 4096, 65536 };
      unsigned i, j;
      for (i = 0; i < sizeof(frac) / sizeof(frac[0]); i++)
      {
         const int32_t cross = cross_max / frac[i];
         for (j = 0; j < sizeof(frac) / sizeof(frac[0]); j++)
         {
            const int32_t area = area_max / frac[j];
            if (area < 1)
               continue;
            check_color(cross, area, scale);
            check_color(-cross, area, scale);
            check_color(cross, -area, scale);
         }
      }
      check_color(cross_max, 1, scale);
      check_color(-cross_max, 1, scale);
   }
}

int main(void)
{
   check_native_seed();
   check_sprites();
   check_magnified();
   check_slopes();
   check_gouraud();
   check_divide();
   if (failures)
   {
      fprintf(stderr, "uv_phase: %u failure(s)\n", failures);
      return EXIT_FAILURE;
   }
   printf("uv_phase: all checks passed\n");
   return EXIT_SUCCESS;
}
