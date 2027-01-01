/* The texture cache's timing along a triangle's rows
 * (mednafen/psx/gpu_texel_time.h) against a look at every texel: the time,
 * the line of the last texel and the cache after each row, for rows of
 * random lengths, places and steps at each texel depth, with texture windows
 * and without. And a sprite's rows the same way: either way round, from odd
 * places, and wider than a texture. */
#include <stdio.h>
#include <string.h>
#include "../../mednafen/psx/gpu_texel_time.h"

static uint32_t seed = 0x2545F491;

static uint32_t rnd(void)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return seed;
}

/* A step: none, a fraction of a texel, some, or anything; and now and then
 * one whose rows of the texture end at a texel */
static uint32_t rnd_step(void)
{
   uint32_t step = rnd();

   switch (rnd() % 6)
   {
      case 0:
         return 0;
      case 1:
         step &= 0xFFFFF;
         break;
      case 2:
         step &= 0xFFFFFF;
         break;
      case 3:
         step &= 0xFFFFFFF;
         break;
      case 4:
         step = 1u << (rnd() % 29);
         break;
      default:
         return step;
   }
   step &= ~0xFFFu;
   return (rnd() & 1) ? 0u - step : step;
}

#define DEFINE_ROWS(TM) \
static int rows_##TM(uint32_t *tags, uint32_t *ref, uint32_t *last) \
{ \
   struct timing_walk t; \
   const uint32_t du  = rnd_step(); \
   const uint32_t dv  = rnd_step(); \
   const uint32_t tww = (rnd() & 1) ? rnd() & 31 : 0; \
   const uint32_t twh = (rnd() & 1) ? rnd() & 31 : 0; \
   const uint32_t twx_and = ~(tww << 3); \
   const uint32_t twy_and = ~(twh << 3); \
   const uint32_t twx_add = ((rnd() & tww) << 3) \
      + (((rnd() & 15) << 6) << (2 - (TM))); \
   const uint32_t twy_add = ((rnd() & twh) << 3) + ((rnd() & 1) << 8); \
   int32_t  time = 0; \
   unsigned row; \
   timing_walk_begin(&t, tags, *last, du, dv, twx_and, twx_add, twy_and, \
         twy_add, TM); \
   for (row = 0; row < 8; row++) \
   { \
      const int32_t w = 1 + (int32_t)(rnd() & ((rnd() & 3) ? 63 : 1023)); \
      const uint32_t part = (rnd() & 3) ? 0xFFFFF000u : 0xFF000000u; \
      const uint32_t u = rnd() & part; \
      const uint32_t v = (rnd() & part) - ((rnd() & 7) ? 0 : 0x1000); \
      int32_t k; \
      for (k = 0; k < w; k++) \
      { \
         const uint32_t x = ((((u + (uint32_t)k * du) >> 24) & twx_and) \
               + twx_add) >> (2 - (TM)); \
         const uint32_t y = (((v + (uint32_t)k * dv) >> 24) & twy_and) \
               + twy_add; \
         const uint32_t line = (y * 1024 + (x & 1023)) & ~3u; \
         const uint32_t idx  = TIMING_LINE_IDX(line, TM); \
         if (ref[idx] != line) \
            time += 4; \
         ref[idx] = line; \
         *last    = line; \
      } \
      timing_walk_row(&t, u, v, w, TM); \
      if (t.time != time || t.last != *last \
            || memcmp(tags, ref, 256 * sizeof(*tags))) \
      { \
         printf("[gpu_texel_time] depth %d, %ld texels from %08lx %08lx by " \
               "%08lx %08lx, window %02lx %02lx: %ld, not %ld: FAIL\n", TM, \
               (long)w, (unsigned long)u, (unsigned long)v, \
               (unsigned long)du, (unsigned long)dv, (unsigned long)tww, \
               (unsigned long)twh, (long)t.time, (long)time); \
         return 0; \
      } \
   } \
   return 1; \
}

DEFINE_ROWS(0)
DEFINE_ROWS(1)
DEFINE_ROWS(2)

#define DEFINE_SPRITE(TM) \
static int sprite_##TM(uint32_t *tags, uint32_t *ref) \
{ \
   uint16_t lines[TIMING_SPRITE_MOST + 1]; \
   const bool flip    = (rnd() & 3) == 0; \
   const uint8_t u    = (uint8_t)(rnd() | (flip ? 1 : 0)); \
   const bool odd     = !flip && (rnd() & 1); \
   const int32_t skew = (int32_t)(rnd() & 1023); \
   const int32_t w    = 1 + (int32_t)((rnd() & 3) ? rnd() & 31 \
         : rnd() % TIMING_SPRITE_MOST); \
   const uint32_t tww = (rnd() & 1) ? rnd() & 31 : 0; \
   const uint32_t twx_and = ~(tww << 3); \
   const uint32_t twx_add = ((rnd() & tww) << 3) \
      + (((rnd() & 15) << 6) << (2 - (TM))) + ((rnd() & 7) ? 0 : 8); \
   const uint32_t in_line = (16u >> (TM)) - 1; \
   int count; \
   unsigned row; \
   lines[TIMING_SPRITE_MOST] = 0xA5A5; \
   count = timing_sprite_lines(lines, u, flip ? -1 : 1, odd, skew, w, \
         twx_and, twx_add, TM); \
   for (row = 0; row < 4; row++) \
   { \
      const uint32_t y = (rnd() & 511) << 10; \
      int32_t misses   = 0, k; \
      uint32_t last    = 0; \
      for (k = 0; k < w; k++) \
      { \
         const uint8_t at = (uint8_t)(u + (flip ? -k : k)); \
         uint32_t x; \
         uint32_t line, idx; \
         if (odd && ((skew + k) & 1)) \
         { \
            x = ((uint8_t)(at - 1) & twx_and) + twx_add; \
            if ((x + 1) & in_line) \
               x++; \
         } \
         else \
            x = (at & twx_and) + twx_add; \
         line     = y + ((x >> (2 - (TM))) & 1023 & ~3u); \
         idx      = TIMING_LINE_IDX(line, TM); \
         misses  += ref[idx] != line; \
         ref[idx] = line; \
         last     = line; \
      } \
      k = timing_sprite_row(tags, y, lines, count, TM); \
      if (k != misses || y + lines[count - 1] != last \
            || lines[TIMING_SPRITE_MOST] != 0xA5A5 \
            || memcmp(tags, ref, 256 * sizeof(*tags))) \
      { \
         printf("[gpu_texel_time] depth %d, a sprite's %ld texels from %u%s," \
               " window %02lx: %ld lines, not %ld: FAIL\n", TM, (long)w, \
               (unsigned)u, flip ? " back" : odd ? ", odd" : "", \
               (unsigned long)tww, (long)k, (long)misses); \
         return 0; \
      } \
   } \
   return 1; \
}

DEFINE_SPRITE(0)
DEFINE_SPRITE(1)
DEFINE_SPRITE(2)

int main(void)
{
   uint32_t tags[3][256], ref[3][256], last[3];
   unsigned i;

   memset(tags, 0xFF, sizeof(tags));
   memset(ref, 0xFF, sizeof(ref));
   memset(last, 0xFF, sizeof(last));
   for (i = 0; i < 400000; i++)
      if (     !rows_0(tags[0], ref[0], &last[0])
            || !rows_1(tags[1], ref[1], &last[1])
            || !rows_2(tags[2], ref[2], &last[2]))
         return 1;
   for (i = 0; i < 400000; i++)
      if (     !sprite_0(tags[0], ref[0])
            || !sprite_1(tags[1], ref[1])
            || !sprite_2(tags[2], ref[2]))
         return 1;
   printf("[gpu_texel_time] OK\n");
   return 0;
}
