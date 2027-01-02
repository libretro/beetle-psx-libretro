/* The MDEC's IDCT: two 1-D passes over an 8x8 block through the matrix the
 * scale table command loads.  Self-contained so tools/mdec_idct can test
 * it against the plain sums.
 *
 * The console's circuit (its multipliers were traced from the chip, see
 * github.com/emu-russia/psxcpu) multiplies 13 bits by 12 and adds up eight
 * products in 17 bits, each without its lowest 7:
 *
 *   pass 1  coefficients of 12 bits by the matrix's 13; the sum's upper 13
 *           bits go on
 *   pass 2  those by the matrix's upper 12 bits; the sum's upper 10 are
 *           halved, rounded up, and saturated to 8
 *
 * Pictures a console decoded come out of this to the bit.
 *
 * Each product losing its bits is the same as the sum of whole products
 * less the sum of what they lose, which is what the vector arms add up.
 * They compute a row's eight sums at once and skip rows of zeros, which
 * most coefficient blocks are mostly made of. */
#ifndef __MDFN_PSX_MDEC_IDCT_H
#define __MDFN_PSX_MDEC_IDCT_H

#include <stdint.h>
#include <string.h>

#include <retro_inline.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#define MDEC_IDCT_SSE2 1
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define MDEC_IDCT_NEON 1
#endif

/* The matrix as each of the passes uses it, rebuilt from the loaded one
 * (mdec_idct_prepare) when that changes.  SSE2: for each pair of columns
 * u, u + 1 and each half of the rows, the pairs (m[x][u], m[x][u + 1]) of
 * four rows x.  NEON: the transposed matrix, a row per column u. */
typedef struct mdec_idct_matrix
{
#if defined(MDEC_IDCT_SSE2)
   __m128i pairs[2][8];
#elif defined(MDEC_IDCT_NEON)
   int16x8_t cols[2][8];
#else
   int16_t m[2][64];
#endif
} mdec_idct_matrix;

static INLINE void mdec_idct_prepare(mdec_idct_matrix *p, const int16_t *m)
{
   unsigned n;
   for (n = 0; n < 2; n++)
   {
#if defined(MDEC_IDCT_SSE2)
      unsigned k, h, i;
      for (k = 0; k < 4; k++)
         for (h = 0; h < 2; h++)
         {
            int16_t v[8];
            for (i = 0; i < 4; i++)
            {
               v[i * 2 + 0] = (int16_t)(m[(h * 4 + i) * 8 + k * 2 + 0] >> n);
               v[i * 2 + 1] = (int16_t)(m[(h * 4 + i) * 8 + k * 2 + 1] >> n);
            }
            p->pairs[n][k * 2 + h] = _mm_loadu_si128((const __m128i *)v);
         }
#elif defined(MDEC_IDCT_NEON)
      unsigned u, x;
      for (u = 0; u < 8; u++)
      {
         int16_t v[8];
         for (x = 0; x < 8; x++)
            v[x] = (int16_t)(m[x * 8 + u] >> n);
         p->cols[n][u] = vld1q_s16(v);
      }
#else
      unsigned i;
      for (i = 0; i < 64; i++)
         p->m[n][i] = (int16_t)(m[i] >> n);
#endif
   }
}

#if defined(MDEC_IDCT_SSE2)
/* What four of a row's values, two at a time in b0 and b1, add to the
 * eight sums: lo has 0..3.  q has the matrix for them. */
#define MDEC_IDCT_HALF(q, b0, b1, lo, hi) \
   do { \
      const __m128i lost_ = _mm_set1_epi16(0x7F); \
      const __m128i one_ = _mm_set1_epi16(1); \
      (lo) = _mm_sub_epi32( \
            _mm_add_epi32(_mm_madd_epi16((q)[0], (b0)), \
                          _mm_madd_epi16((q)[2], (b1))), \
            _mm_madd_epi16(one_, _mm_add_epi16( \
                  _mm_and_si128(_mm_mullo_epi16((q)[0], (b0)), lost_), \
                  _mm_and_si128(_mm_mullo_epi16((q)[2], (b1)), lost_)))); \
      (hi) = _mm_sub_epi32( \
            _mm_add_epi32(_mm_madd_epi16((q)[1], (b0)), \
                          _mm_madd_epi16((q)[3], (b1))), \
            _mm_madd_epi16(one_, _mm_add_epi16( \
                  _mm_and_si128(_mm_mullo_epi16((q)[1], (b0)), lost_), \
                  _mm_and_si128(_mm_mullo_epi16((q)[3], (b1)), lost_)))); \
   } while (0)

/* The eight sums of a row with the matrix's rows, the upper bits of the 17
 * that there are of each (down: 19 leaves 13, 22 leaves 10).  Most rows
 * have nothing in their last four (all: whether this one may). */
#define MDEC_IDCT_ROW(q, r, all, down, lo, hi) \
   do { \
      const __m128i b0_ = _mm_shuffle_epi32((r), 0x00); \
      const __m128i b1_ = _mm_shuffle_epi32((r), 0x55); \
      MDEC_IDCT_HALF((q), b0_, b1_, (lo), (hi)); \
      if (all) \
      { \
         const __m128i b2_ = _mm_shuffle_epi32((r), 0xAA); \
         const __m128i b3_ = _mm_shuffle_epi32((r), 0xFF); \
         __m128i lo_, hi_; \
         MDEC_IDCT_HALF((q) + 4, b2_, b3_, lo_, hi_); \
         (lo) = _mm_add_epi32((lo), lo_); \
         (hi) = _mm_add_epi32((hi), hi_); \
      } \
      (lo) = _mm_srai_epi32(_mm_slli_epi32((lo), 8), (down)); \
      (hi) = _mm_srai_epi32(_mm_slli_epi32((hi), 8), (down)); \
   } while (0)

static INLINE void mdec_idct(const mdec_idct_matrix *p,
      const int16_t *in, int8_t *out)
{
   const __m128i zero = _mm_setzero_si128();
   __m128i t[8];
   unsigned i, all = 0;

   /* Pass 1: a row of sums for each row of coefficients. What one of the
    * last four gives is in the last four of all the rows pass 2 takes. */
   for (i = 0; i < 8; i++)
   {
      const __m128i r = _mm_srai_epi16(
            _mm_load_si128((const __m128i *)&in[i * 8]), 3);
      const unsigned empty = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi16(r, zero));
      if (empty == 0xFFFF)
         t[i] = zero;
      else
      {
         __m128i lo, hi;
         MDEC_IDCT_ROW(p->pairs[0], r, empty < 0xFF00, 19, lo, hi);
         all |= i & 4;
         t[i] = _mm_packs_epi32(lo, hi);   /* fits: no saturation */
      }
   }

   /* Transposed, the rows pass 2 takes */
   {
      const __m128i a0 = _mm_unpacklo_epi16(t[0], t[1]);
      const __m128i a1 = _mm_unpackhi_epi16(t[0], t[1]);
      const __m128i a2 = _mm_unpacklo_epi16(t[2], t[3]);
      const __m128i a3 = _mm_unpackhi_epi16(t[2], t[3]);
      const __m128i a4 = _mm_unpacklo_epi16(t[4], t[5]);
      const __m128i a5 = _mm_unpackhi_epi16(t[4], t[5]);
      const __m128i a6 = _mm_unpacklo_epi16(t[6], t[7]);
      const __m128i a7 = _mm_unpackhi_epi16(t[6], t[7]);
      const __m128i b0 = _mm_unpacklo_epi32(a0, a2);
      const __m128i b1 = _mm_unpackhi_epi32(a0, a2);
      const __m128i b2 = _mm_unpacklo_epi32(a1, a3);
      const __m128i b3 = _mm_unpackhi_epi32(a1, a3);
      const __m128i b4 = _mm_unpacklo_epi32(a4, a6);
      const __m128i b5 = _mm_unpackhi_epi32(a4, a6);
      const __m128i b6 = _mm_unpacklo_epi32(a5, a7);
      const __m128i b7 = _mm_unpackhi_epi32(a5, a7);
      t[0] = _mm_unpacklo_epi64(b0, b4);
      t[1] = _mm_unpackhi_epi64(b0, b4);
      t[2] = _mm_unpacklo_epi64(b1, b5);
      t[3] = _mm_unpackhi_epi64(b1, b5);
      t[4] = _mm_unpacklo_epi64(b2, b6);
      t[5] = _mm_unpackhi_epi64(b2, b6);
      t[6] = _mm_unpacklo_epi64(b3, b7);
      t[7] = _mm_unpackhi_epi64(b3, b7);
   }

   /* Pass 2: halved, and saturated to 8 bits */
   for (i = 0; i < 8; i += 2)
   {
      const __m128i one = _mm_set1_epi16(1);
      __m128i lo0, hi0, lo1, hi1, w0, w1;
      MDEC_IDCT_ROW(p->pairs[1], t[i], all, 22, lo0, hi0);
      MDEC_IDCT_ROW(p->pairs[1], t[i + 1], all, 22, lo1, hi1);
      w0  = _mm_srai_epi16(_mm_add_epi16(_mm_packs_epi32(lo0, hi0), one), 1);
      w1  = _mm_srai_epi16(_mm_add_epi16(_mm_packs_epi32(lo1, hi1), one), 1);
      _mm_storeu_si128((__m128i *)&out[i * 8], _mm_packs_epi16(w0, w1));
   }
}
#undef MDEC_IDCT_ROW
#undef MDEC_IDCT_HALF

#elif defined(MDEC_IDCT_NEON)
/* (the same) */
#define MDEC_IDCT_ROW(q, r, down, lo, hi) \
   do { \
      const int16x4_t rl_ = vget_low_s16(r); \
      const int16x4_t rh_ = vget_high_s16(r); \
      const int16x8_t lost_ = vdupq_n_s16(0x7F); \
      int16x8_t less_ = vandq_s16(vmulq_lane_s16((q)[0], rl_, 0), lost_); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[1], rl_, 1), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[2], rl_, 2), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[3], rl_, 3), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[4], rh_, 0), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[5], rh_, 1), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[6], rh_, 2), lost_)); \
      less_ = vaddq_s16(less_, vandq_s16(vmulq_lane_s16((q)[7], rh_, 3), lost_)); \
      (lo) = vmull_lane_s16(vget_low_s16((q)[0]), rl_, 0); \
      (hi) = vmull_lane_s16(vget_high_s16((q)[0]), rl_, 0); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[1]), rl_, 1); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[1]), rl_, 1); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[2]), rl_, 2); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[2]), rl_, 2); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[3]), rl_, 3); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[3]), rl_, 3); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[4]), rh_, 0); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[4]), rh_, 0); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[5]), rh_, 1); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[5]), rh_, 1); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[6]), rh_, 2); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[6]), rh_, 2); \
      (lo) = vmlal_lane_s16((lo), vget_low_s16((q)[7]), rh_, 3); \
      (hi) = vmlal_lane_s16((hi), vget_high_s16((q)[7]), rh_, 3); \
      (lo) = vsubw_s16((lo), vget_low_s16(less_)); \
      (hi) = vsubw_s16((hi), vget_high_s16(less_)); \
      (lo) = vshrq_n_s32(vshlq_n_s32((lo), 8), (down)); \
      (hi) = vshrq_n_s32(vshlq_n_s32((hi), 8), (down)); \
   } while (0)

static INLINE void mdec_idct(const mdec_idct_matrix *p,
      const int16_t *in, int8_t *out)
{
   int16_t t[64];
   unsigned i;

   /* Pass 1, stored transposed */
   for (i = 0; i < 8; i++)
   {
      const int16x8_t r = vshrq_n_s16(vld1q_s16(&in[i * 8]), 3);
      int16x8_t       v;
      if (!(vgetq_lane_u64(vreinterpretq_u64_s16(r), 0)
               | vgetq_lane_u64(vreinterpretq_u64_s16(r), 1)))
         v = vdupq_n_s16(0);
      else
      {
         int32x4_t lo, hi;
         MDEC_IDCT_ROW(p->cols[0], r, 19, lo, hi);
         v = vcombine_s16(vmovn_s32(lo), vmovn_s32(hi));
      }
      t[0 * 8 + i] = vgetq_lane_s16(v, 0);
      t[1 * 8 + i] = vgetq_lane_s16(v, 1);
      t[2 * 8 + i] = vgetq_lane_s16(v, 2);
      t[3 * 8 + i] = vgetq_lane_s16(v, 3);
      t[4 * 8 + i] = vgetq_lane_s16(v, 4);
      t[5 * 8 + i] = vgetq_lane_s16(v, 5);
      t[6 * 8 + i] = vgetq_lane_s16(v, 6);
      t[7 * 8 + i] = vgetq_lane_s16(v, 7);
   }

   /* Pass 2: halved, and saturated to 8 bits */
   for (i = 0; i < 8; i++)
   {
      int32x4_t lo, hi;
      const int16x8_t r = vld1q_s16(&t[i * 8]);
      MDEC_IDCT_ROW(p->cols[1], r, 22, lo, hi);
      vst1_s8(&out[i * 8], vqrshrn_n_s16(
               vcombine_s16(vmovn_s32(lo), vmovn_s32(hi)), 1));
   }
}
#undef MDEC_IDCT_ROW

#else
/* (the same, of a row with one of the matrix's) */
static INLINE int32_t mdec_idct_sum(const int16_t *m, const int16_t *r)
{
   uint32_t sum = 0;
   unsigned u;
   for (u = 0; u < 8; u++)
      sum += (uint32_t)((m[u] * r[u]) >> 7);
   return (int32_t)(sum << 15) >> 15;
}

static INLINE void mdec_idct(const mdec_idct_matrix *p,
      const int16_t *in, int8_t *out)
{
   int16_t  t[64];
   unsigned col, x;

   for (col = 0; col < 8; col++)
   {
      int16_t r[8];
      for (x = 0; x < 8; x++)
         r[x] = (int16_t)(in[col * 8 + x] >> 3);
      for (x = 0; x < 8; x++)
         t[x * 8 + col] = (int16_t)(mdec_idct_sum(&p->m[0][x * 8], r) >> 4);
   }
   for (col = 0; col < 8; col++)
      for (x = 0; x < 8; x++)
      {
         const int32_t v = ((mdec_idct_sum(&p->m[1][x * 8], &t[col * 8]) >> 7) + 1) >> 1;
         out[col * 8 + x] = (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);
      }
}
#endif

#endif
