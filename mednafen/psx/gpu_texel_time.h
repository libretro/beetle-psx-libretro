#ifndef __MDFN_PSX_GPU_TEXEL_TIME_H
#define __MDFN_PSX_GPU_TEXEL_TIME_H

#include <stdint.h>
#include <boolean.h>
#include <retro_inline.h>

/* (GPU_HAVE_NEON comes with its header, from who includes this) */
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#if !defined(MDFN_UNLIKELY)
#if defined(__GNUC__)
#define MDFN_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define MDFN_UNLIKELY(x) (x)
#endif
#endif

#if defined(_MSC_VER)
#define TIMING_INLINE static __forceinline
#elif defined(__GNUC__)
#define TIMING_INLINE static __inline__ __attribute__((always_inline))
#else
#define TIMING_INLINE static INLINE
#endif

/* The texture cache entry a cache line maps to */
#define TIMING_LINE_IDX(line, TM_VAL) (((TM_VAL) == 0) \
   ? ((((line) >> 2) & 0x3) | (((line) >> 8) & 0xFC)) \
   : ((((line) >> 2) & 0x7) | (((line) >> 7) & 0xF8)))

/* The texture cache's timing along the rows of a triangle: what is the same
 * for all of them, kept out of the GPU's state, whose words the tags could
 * be any of as far as the compiler knows; and what they come to so far.
 *
 * The texels' coordinates step linearly in 8.24 fixed point: texel k of a
 * row is at ((u + k * du) >> 24, (v + k * dv) >> 24), as an affine polygon
 * span steps. The cache lines are worked out eight at a time and the tags
 * checked where the line changes, or a row of the texture at a time. */
struct timing_walk
{
#if defined(__SSE2__)
   __m128i lane_u, lane_v, du4, dv4, xa, xd, ya, yd, line;
#elif defined(GPU_HAVE_NEON)
   uint32x4_t lane_u, lane_v, du4, dv4, xa, xd, ya, yd, line;
#endif
   uint32_t *tags;
   uint32_t du, dv;
   uint32_t twx_and, twx_add, twy_and, twy_add;
   uint32_t last;       /* the line of the texel before (last_timing_line) */
   int32_t  time;       /* the time taken */
   bool     dense;      /* a line change on most texels */
   bool     by_rows;    /* less than a line a texel across and none skipped
                         * down, and no texture window across: the texture's
                         * rows come one after another, and each is line
                         * after line */
   uint32_t across;     /* du and dv without their signs, */
   uint32_t down;
   uint32_t across_inv; /* and all ones where that was less than 0 */
   uint32_t down_inv;
   uint32_t row_texels; /* 2^24 over down, the texels to a row, and what is */
   uint32_t row_rest;   /* left of it */
};

TIMING_INLINE void timing_walk_begin(struct timing_walk *t, uint32_t *tags,
      const uint32_t last, const uint32_t du, const uint32_t dv,
      const uint32_t twx_and, const uint32_t twx_add, const uint32_t twy_and,
      const uint32_t twy_add, const int TM_VAL)
{
   const uint32_t adu = ((int32_t)du < 0) ? 0u - du : du;
   const uint32_t adv = ((int32_t)dv < 0) ? 0u - dv : dv;

   t->tags     = tags;
   t->du       = du;
   t->dv       = dv;
   t->twx_and  = twx_and;
   t->twx_add  = twx_add;
   t->twy_and  = twy_and;
   t->twy_add  = twy_add;
   t->last     = last;
   t->time     = 0;
   /* half a texel down or half a cache line across per pixel */
   t->dense    = adv >= (1u << 23) || adu >= (1u << (27 - TM_VAL));
   t->by_rows    = adu < (1u << (28 - TM_VAL)) && adv < (1u << 24)
      && (t->twx_and & 0xFF) == 0xFF;
   t->across     = adu;
   t->down       = adv;
   t->across_inv = 0u - (du >> 31);
   t->down_inv   = 0u - (dv >> 31);
   t->row_texels = adv ? (1u << 24) / adv : 0;
   t->row_rest   = (1u << 24) - t->row_texels * adv;
#if defined(__SSE2__)
   t->lane_u = _mm_set_epi32((int)(du * 3u), (int)(du * 2u), (int)du, 0);
   t->lane_v = _mm_set_epi32((int)(dv * 3u), (int)(dv * 2u), (int)dv, 0);
   t->du4    = _mm_set1_epi32((int)(du * 4u));
   t->dv4    = _mm_set1_epi32((int)(dv * 4u));
   t->xa     = _mm_set1_epi32((int)t->twx_and);
   t->xd     = _mm_set1_epi32((int)t->twx_add);
   t->ya     = _mm_set1_epi32((int)t->twy_and);
   t->yd     = _mm_set1_epi32((int)t->twy_add);
   t->line   = _mm_set1_epi32(1020);
#elif defined(GPU_HAVE_NEON)
   {
      static const uint32_t lane[4] = { 0, 1, 2, 3 };
      t->lane_u = vmulq_n_u32(vld1q_u32(lane), du);
      t->lane_v = vmulq_n_u32(vld1q_u32(lane), dv);
   }
   t->du4    = vdupq_n_u32(du * 4u);
   t->dv4    = vdupq_n_u32(dv * 4u);
   t->xa     = vdupq_n_u32(t->twx_and);
   t->xd     = vdupq_n_u32(t->twx_add);
   t->ya     = vdupq_n_u32(t->twy_and);
   t->yd     = vdupq_n_u32(t->twy_add);
   t->line   = vdupq_n_u32(1020);
#endif
}

/* The cache line of the texel at u, v */
#define TIMING_GRO_LINE(t, u, v, TM_VAL) \
   (((((v) & (t)->twy_and) + (t)->twy_add) << 10) \
    + (((((u) & (t)->twx_and) + (t)->twx_add) >> (2 - (TM_VAL))) & 1020u))

/* Those of the eight texels from u, v (8.24) on */
#if defined(__SSE2__)
#define TIMING_SPAN_LINES(t, u, v, TM_VAL, lines) \
   do { \
      __m128i uu_ = _mm_add_epi32(_mm_set1_epi32((int)(u)), (t)->lane_u); \
      __m128i vv_ = _mm_add_epi32(_mm_set1_epi32((int)(v)), (t)->lane_v); \
      int h_; \
      for (h_ = 0; h_ < 2; h_++) \
      { \
         __m128i fx_ = _mm_add_epi32(_mm_and_si128(_mm_srli_epi32(uu_, 24), (t)->xa), (t)->xd); \
         __m128i fy_ = _mm_add_epi32(_mm_and_si128(_mm_srli_epi32(vv_, 24), (t)->ya), (t)->yd); \
         fx_ = _mm_and_si128(_mm_srli_epi32(fx_, 2 - (TM_VAL)), (t)->line); \
         _mm_storeu_si128((__m128i*)&(lines)[h_ * 4], \
               _mm_add_epi32(_mm_slli_epi32(fy_, 10), fx_)); \
         uu_ = _mm_add_epi32(uu_, (t)->du4); \
         vv_ = _mm_add_epi32(vv_, (t)->dv4); \
      } \
   } while (0)
#elif defined(GPU_HAVE_NEON)
#define TIMING_SPAN_LINES(t, u, v, TM_VAL, lines) \
   do { \
      uint32x4_t uu_ = vaddq_u32(vdupq_n_u32(u), (t)->lane_u); \
      uint32x4_t vv_ = vaddq_u32(vdupq_n_u32(v), (t)->lane_v); \
      int h_; \
      for (h_ = 0; h_ < 2; h_++) \
      { \
         uint32x4_t fx_ = vaddq_u32(vandq_u32(vshrq_n_u32(uu_, 24), (t)->xa), (t)->xd); \
         uint32x4_t fy_ = vaddq_u32(vandq_u32(vshrq_n_u32(vv_, 24), (t)->ya), (t)->yd); \
         fx_ = vandq_u32(vshlq_u32(fx_, vdupq_n_s32(-(2 - (TM_VAL)))), (t)->line); \
         vst1q_u32(&(lines)[h_ * 4], vaddq_u32(vshlq_n_u32(fy_, 10), fx_)); \
         uu_ = vaddq_u32(uu_, (t)->du4); \
         vv_ = vaddq_u32(vv_, (t)->dv4); \
      } \
   } while (0)
#else
#define TIMING_SPAN_LINES(t, u, v, TM_VAL, lines) \
   do { \
      int h_; \
      for (h_ = 0; h_ < 8; h_++) \
         (lines)[h_] = TIMING_GRO_LINE(t, ((u) + (uint32_t)h_ * (t)->du) >> 24, \
               ((v) + (uint32_t)h_ * (t)->dv) >> 24, TM_VAL); \
   } while (0)
#endif

/* Bit k of the result is set where lines[k] differs from the line before
 * it, prev for k = 0. */
#if defined(__SSE2__)
#define TIMING_SPAN_CHANGES(lines, prev, mask) \
   do { \
      const __m128i l0_ = _mm_loadu_si128((const __m128i*)&(lines)[0]); \
      const __m128i l1_ = _mm_loadu_si128((const __m128i*)&(lines)[4]); \
      const __m128i p0_ = _mm_or_si128(_mm_slli_si128(l0_, 4), \
            _mm_cvtsi32_si128((int)(prev))); \
      const __m128i p1_ = _mm_or_si128(_mm_slli_si128(l1_, 4), \
            _mm_srli_si128(l0_, 12)); \
      (mask) = 0xFFu ^ (uint32_t)(_mm_movemask_ps(_mm_castsi128_ps( \
               _mm_cmpeq_epi32(l0_, p0_))) \
            | (_mm_movemask_ps(_mm_castsi128_ps( \
               _mm_cmpeq_epi32(l1_, p1_))) << 4)); \
   } while (0)
#elif defined(GPU_HAVE_NEON)
#define TIMING_SPAN_CHANGES(lines, prev, mask) \
   do { \
      static const uint32_t b0_[4] = { 1, 2, 4, 8 }; \
      static const uint32_t b1_[4] = { 16, 32, 64, 128 }; \
      const uint32x4_t l0_ = vld1q_u32(&(lines)[0]); \
      const uint32x4_t l1_ = vld1q_u32(&(lines)[4]); \
      const uint32x4_t e0_ = vceqq_u32(l0_, \
            vextq_u32(vdupq_n_u32(prev), l0_, 3)); \
      const uint32x4_t e1_ = vceqq_u32(l1_, vextq_u32(l0_, l1_, 3)); \
      const uint32x4_t b_  = vorrq_u32(vandq_u32(e0_, vld1q_u32(b0_)), \
            vandq_u32(e1_, vld1q_u32(b1_))); \
      const uint32x2_t s_  = vorr_u32(vget_low_u32(b_), vget_high_u32(b_)); \
      (mask) = 0xFFu ^ (vget_lane_u32(s_, 0) | vget_lane_u32(s_, 1)); \
   } while (0)
#else
#define TIMING_SPAN_CHANGES(lines, prev, mask) \
   do { \
      uint32_t p_ = (prev); \
      int k_; \
      (mask) = 0; \
      for (k_ = 0; k_ < 8; k_++) \
      { \
         (mask) |= (uint32_t)((lines)[k_] != p_) << k_; \
         p_ = (lines)[k_]; \
      } \
   } while (0)
#endif

/* The lowest set bit's index, for a bit of an 8-bit mask */
#define TIMING_LOW_BIT(m) \
   ("\0\1\2\4\7\3\6\5"[((((m) & (0u - (m))) * 0x17u) & 0xFFu) >> 5])

/* A row of w texels. Only those whose line differs from the one before look
 * the tag up, and the tag is written whether it was the same or not: which
 * it is follows no pattern, and a store costs less than a branch guessed
 * wrong. Where lines change on most texels every one is checked without
 * branching; else the changed ones only.
 *
 * A row that skips no line of the texture needs no look at its texels: it
 * goes through the texture's rows one after another, how many is known ahead,
 * and the first and the last texel in each have the lines it goes through
 * there, seldom more than theirs. A line that was checked is found when it is
 * again. (So is the line of the texel before, if that is the first's: the
 * tags go when what they are indexed by changes.) */
TIMING_INLINE void timing_walk_row(struct timing_walk *t, uint32_t u,
      uint32_t v, int32_t w, const int TM_VAL)
{
   uint32_t *const tags = t->tags;
   uint32_t last   = t->last;
   int32_t  misses = 0;

#define TIMING_CHECK(l) \
   do { \
      const uint32_t idx_ = TIMING_LINE_IDX(l, TM_VAL); \
      misses    += tags[idx_] != (l); \
      tags[idx_] = (l); \
   } while (0)

   if (t->by_rows)
   {
      const uint32_t part = (v ^ t->down_inv) & 0xFFFFFFu;
      uint32_t row  = v >> 24;
      uint32_t from = 0;               /* the first texel in the row */
      uint32_t next = 0;               /* and the one in the next, */
      uint32_t over = 0;               /* so far into that */
      /* the rows to go after this one */
      uint32_t rows = (uint32_t)(((uint64_t)t->down * (uint32_t)(w - 1)
               + part) >> 24);

      if (rows)
      {
         next = ((1u << 24) - part + t->down - 1) / t->down;
         over = part + next * t->down - (1u << 24);
      }
      for (;;)
      {
         const uint32_t y    = ((row & t->twy_and) + t->twy_add) << 10;
         const uint32_t to   = rows ? next - 1 : (uint32_t)w - 1;
         const uint32_t u0   = u + from * t->du;
         const uint32_t u1   = u + to * t->du;
         uint32_t line       = y + ((((u0 >> 24) + t->twx_add)
                  >> (2 - TM_VAL)) & 1020u);
         /* the lines after its first texel's */
         uint32_t lines      = (uint32_t)((((u0 ^ t->across_inv)
                     & ((1u << (28 - TM_VAL)) - 1))
                  + (uint64_t)t->across * (to - from)) >> (28 - TM_VAL));

         last = y + ((((u1 >> 24) + t->twx_add) >> (2 - TM_VAL)) & 1020u);
         if (MDFN_UNLIKELY(lines > 1))
         {
            uint32_t at = u0 >> 24;
            TIMING_CHECK(line);
            do
            {
               at   = (at + ((16u >> TM_VAL) ^ t->across_inv)
                     - t->across_inv) & 0xFF;
               line = y + (((at + t->twx_add) >> (2 - TM_VAL)) & 1020u);
               TIMING_CHECK(line);
            } while (--lines);
         }
         else
         {
            /* both looked up before either is written: they are the same or
             * have tags of their own */
            const uint32_t i0 = TIMING_LINE_IDX(line, TM_VAL);
            const uint32_t i1 = TIMING_LINE_IDX(last, TM_VAL);
            misses  += (tags[i0] != line)
               + ((tags[i1] != last) & (int32_t)lines);
            tags[i0] = line;
            tags[i1] = last;
         }
         if (!rows--)
            break;
         {
            const uint32_t more = 0u - (uint32_t)(t->row_rest > over);
            from  = next;
            next += t->row_texels - more;
            over += (t->down & more) - t->row_rest;
            row   = (row + (t->down_inv | 1u)) & 0xFF;
         }
      }
   }
   else for (; w > 0; w -= 8, u += t->du * 8u, v += t->dv * 8u)
   {
      uint32_t lines[8], mask;
      const int32_t n = (w < 8) ? w : 8;

      TIMING_SPAN_LINES(t, u, v, TM_VAL, lines);
      TIMING_SPAN_CHANGES(lines, last, mask);
      mask &= (1u << n) - 1u;
      if (t->dense)
      {
         int32_t k;
         for (k = 0; k < n; k++)
         {
            const uint32_t line = lines[k];
            const uint32_t idx  = TIMING_LINE_IDX(line, TM_VAL);
            const uint32_t was  = tags[idx];
            const uint32_t d    = (was ^ line) & (0u - ((mask >> k) & 1u));
            misses   += (d != 0);
            tags[idx] = was ^ d;
         }
      }
      else
      {
         while (mask)
         {
            const uint32_t line = lines[(int)TIMING_LOW_BIT(mask)];
            const uint32_t idx  = TIMING_LINE_IDX(line, TM_VAL);
            mask     &= mask - 1u;
            misses   += tags[idx] != line;
            tags[idx] = line;
         }
      }
      last = lines[n - 1];
   }
   t->last  = last;
   t->time += misses * 4;
#undef TIMING_CHECK
}

/* The widest a sprite is, and so the most lines one of its rows goes through */
#define TIMING_SPRITE_MOST 1024

/* The cache lines a sprite's row of n texels goes through, by their place in
 * a row of VRAM (a multiple of 4), from texture coordinate u on: every row's
 * are the same. odd: each second one from skew on is the texel before it, or
 * the one before that (SPR_ODD_TEXEL in gpu_sprite.c). Returns how many. */
static INLINE int timing_sprite_lines(uint16_t *lines, uint8_t u,
      const int32_t u_inc, const bool odd, const int32_t skew,
      const int32_t n, const uint32_t twx_and, const uint32_t twx_add,
      const int tm)
{
   const uint32_t in_line = (16u >> tm) - 1;
   int32_t i;
   int count = 0;

   if (!odd && u_inc == 1 && (twx_and & 0xFF) == 0xFF && !(twx_add & in_line))
   {
      /* one after another, from the next on whole ones, and after 256
       * texels from the first again */
      uint32_t at = u;
      for (i = -(int32_t)(at & in_line); i < n; i += in_line + 1)
      {
         lines[count++] = (uint16_t)((((at & 0xFF) + twx_add) >> (2 - tm))
               & 1020);
         at += in_line + 1;
      }
   }
   else
   {
      uint32_t prev = ~0u;
      for (i = 0; i < n; i++, u += u_inc)
      {
         uint32_t at, line;
         if (odd && ((skew + i) & 1))
         {
            at = ((uint8_t)(u - 1) & twx_and) + twx_add;
            if ((at + 1) & in_line)
               at++;
         }
         else
            at = (u & twx_and) + twx_add;
         line = (at >> (2 - tm)) & 1020;
         if (line != prev)
            lines[count++] = (uint16_t)line;
         prev = line;
      }
   }
   return count;
}

/* A row of them, y << 10 where the texture is: the lines that were not there */
TIMING_INLINE int32_t timing_sprite_row(uint32_t *tags, const uint32_t row,
      const uint16_t *lines, const int count, const int TM_VAL)
{
   /* (the row's part of what TIMING_LINE_IDX gives, and the line's) */
   const uint32_t down = TIMING_LINE_IDX(row, TM_VAL);
   int32_t misses = 0;
   int k;

   for (k = 0; k < count; k++)
   {
      const uint32_t line = row + lines[k];
      const uint32_t idx  = down | TIMING_LINE_IDX((uint32_t)lines[k], TM_VAL);
      misses    += tags[idx] != line;
      tags[idx]  = line;
   }
   return misses;
}

#endif
