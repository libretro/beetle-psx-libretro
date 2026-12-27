/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/*
 MDEC_READ_FIFO(tfr) vs InCounter vs MDEC_DMACanRead() is a bit fragile right now.  Actually, the entire horrible state machine monstrosity is fragile.

 TODO: OutFIFOReady, so <16bpp works right.

 TODO CODE:

  bool InFIFOReady;

  if(FastFIFO_CanWrite(&InFIFO))
  {
   FastFIFO_Write(&InFIFO, V);

   if(InCommand)
   {
    if(InCounter != 0xFFFF)
    {
     InCounter--;

     // This condition when FastFIFO_CanWrite(&InFIFO) != 0 is a bit buggy on real hardware, decoding loop *seems* to be reading too
     // much and pulling garbage from the FIFO.
     if(InCounter == 0xFFFF)
      InFIFOReady = true;
    }

    if(FastFIFO_CanWrite(&InFIFO) == 0)
     InFIFOReady = true;
   }
  }
*/

/* Good test-case games:
 *	Dragon Knight 4(bad disc?)
 *	Final Fantasy 7 intro movie.
 *	GameShark Version 4.0 intro movie; (clever) abuse of DMA channel 0.
 *	SimCity 2000 startup. */


#include <math.h>
#include <stdint.h>
#include <string.h>

#include <boolean.h>
#include <retro_miscellaneous.h>

#include "../mednafen-types.h"
#include "../masmem.h"
#include "../math_ops.h"
#include "../state_helpers.h"

#include "mdec.h"
#include "dma.h"
#include "psx_events.h"
#include "FastFIFO.h"
#include "mdec_idct.h"

#if defined(__SSE2__)
#include <xmmintrin.h>
#include <emmintrin.h>
#endif

/* NEON counterpart to the SSE2 MDEC fast paths (YCbCr->RGB).
 * __ARM_NEON covers AArch64 (mandatory) and 32-bit ARM -mfpu=neon;
 * arm_neon.h supplies the same intrinsics on both.  Only used when
 * __SSE2__ is absent. */
#if !defined(__SSE2__) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
#include <arm_neon.h>
#define MDEC_HAVE_NEON 1
#endif

#if defined(ARCH_POWERPC_ALTIVEC) && defined(HAVE_ALTIVEC_H)
 #include <altivec.h>
#endif

static int32_t ClockCounter;
static unsigned MDRPhase;
static FastFIFO InFIFO;
static FastFIFO OutFIFO;

static int8_t block_y[8][8];
static int8_t block_cb[8][8];	/* [y >> 1][x >> 1] */
static int8_t block_cr[8][8];	/* [y >> 1][x >> 1] */

static uint32_t Control;
static uint32_t Command;
static bool InCommand;

static uint8_t QMatrix[2][64];
static uint32_t QMIndex;

MDFN_ALIGN(16) static int16_t IDCTMatrix[64];
/* IDCTMatrix as the IDCT takes it, rebuilt when that changes */
static mdec_idct_matrix IDCTPrepared;
static bool IDCTStale = true;
static uint32_t IDCTMIndex;

static uint8_t QScale;

MDFN_ALIGN(16) static int16_t Coeff[64];
static uint32_t CoeffIndex;
static uint32_t DecodeWB;

static union
{
 uint32_t pix32[48];
 uint16_t pix16[96];
 uint8_t   pix8[192];
} PixelBuffer;
static uint32_t PixelBufferReadOffset;
static uint32_t PixelBufferCount32;

static uint16_t InCounter;

static uint8_t RAMOffsetY;
static uint8_t RAMOffsetCounter;
static uint8_t RAMOffsetWWS;

static const uint8_t ZigZag[64] =
{
 0x00, 0x08, 0x01, 0x02, 0x09, 0x10, 0x18, 0x11,
 0x0a, 0x03, 0x04, 0x0b, 0x12, 0x19, 0x20, 0x28,
 0x21, 0x1a, 0x13, 0x0c, 0x05, 0x06, 0x0d, 0x14,
 0x1b, 0x22, 0x29, 0x30, 0x38, 0x31, 0x2a, 0x23,
 0x1c, 0x15, 0x0e, 0x07, 0x0f, 0x16, 0x1d, 0x24,
 0x2b, 0x32, 0x39, 0x3a, 0x33, 0x2c, 0x25, 0x1e,
 0x17, 0x1f, 0x26, 0x2d, 0x34, 0x3b, 0x3c, 0x35,
 0x2e, 0x27, 0x2f, 0x36, 0x3d, 0x3e, 0x37, 0x3f,
};

extern int32_t EventCycles;

void MDEC_Power(void)
{
   ClockCounter = 0;
   MDRPhase = 0;

   FastFIFO_Flush(&InFIFO);
   FastFIFO_Flush(&OutFIFO);

   memset(block_y, 0, sizeof(block_y));
   memset(block_cb, 0, sizeof(block_cb));
   memset(block_cr, 0, sizeof(block_cr));

   Control = 0;
   Command = 0;
   InCommand = false;

   memset(QMatrix, 0, sizeof(QMatrix));
   QMIndex = 0;

   memset(IDCTMatrix, 0, sizeof(IDCTMatrix));
   IDCTMIndex = 0;
   IDCTStale  = true;

   QScale = 0;

   memset(Coeff, 0, sizeof(Coeff));
   CoeffIndex = 0;
   DecodeWB = 0;

   memset(PixelBuffer.pix32, 0, sizeof(PixelBuffer.pix32));
   PixelBufferReadOffset = 0;
   PixelBufferCount32 = 0;

   InCounter = 0;

   RAMOffsetY = 0;
   RAMOffsetCounter = 0;
   RAMOffsetWWS = 0;
}

int MDEC_StateAction(StateMem *sm, int load, int data_only)
{
   static SFORMAT StateRegs[] =
   {
      SFVAR(ClockCounter),
      SFVAR(MDRPhase),

#define SFFIFO32(fifoobj)  SFARRAY32(&fifoobj.data[0], sizeof(fifoobj.data) / sizeof(fifoobj.data[0])),	\
      SFVAR(fifoobj.read_pos),				\
      SFVAR(fifoobj.write_pos),				\
      SFVAR(fifoobj.in_count)

      SFFIFO32(InFIFO),
      SFFIFO32(OutFIFO),
#undef SFFIFO

      SFARRAY(&block_y[0][0], sizeof(block_y) / sizeof(block_y[0][0])),
      SFARRAY(&block_cb[0][0], sizeof(block_cb) / sizeof(block_cb[0][0])),
      SFARRAY(&block_cr[0][0], sizeof(block_cr) / sizeof(block_cr[0][0])),

      SFVAR(Control),
      SFVAR(Command),
      SFVAR(InCommand),

      SFARRAY(&QMatrix[0][0], sizeof(QMatrix) / sizeof(QMatrix[0][0])),
      SFVAR(QMIndex),

      SFARRAY16(&IDCTMatrix[0], sizeof(IDCTMatrix) / sizeof(IDCTMatrix[0])),
      SFVAR(IDCTMIndex),

      SFVAR(QScale),

      SFARRAY16(&Coeff[0], sizeof(Coeff) / sizeof(Coeff[0])),
      SFVAR(CoeffIndex),
      SFVAR(DecodeWB),

      SFARRAY32(&PixelBuffer.pix32[0], sizeof(PixelBuffer.pix32) / sizeof(PixelBuffer.pix32[0])),
      SFVAR(PixelBufferReadOffset),
      SFVAR(PixelBufferCount32),

      SFVAR(InCounter),

      SFVAR(RAMOffsetY),
      SFVAR(RAMOffsetCounter),
      SFVAR(RAMOffsetWWS),

      SFEND
   };

   int ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "MDEC");

   if(load)
   {
      FastFIFO_SaveStatePostLoad(&InFIFO);
      FastFIFO_SaveStatePostLoad(&OutFIFO);
      IDCTStale = true;

      PixelBufferCount32 %= (sizeof(PixelBuffer.pix32) / sizeof(PixelBuffer.pix32[0])) + 1;
   }

   return(ret);
}

static INLINE int8_t Mask9ClampS8(int32_t v)
{
   v = sign_x_to_s32(9, v);

   if(v < -128)
      v = -128;

   if(v > 127)
      v = 127;

   return v;
}

static INLINE void IDCT(const int16_t *in_coeff, int8_t *out_coeff)
{
   if (IDCTStale)
   {
      mdec_idct_prepare(&IDCTPrepared, IDCTMatrix);
      IDCTStale = false;
   }
   mdec_idct(&IDCTPrepared, in_coeff, out_coeff);
}

static INLINE void YCbCr_to_RGB(const int8_t y, const int8_t cb, const int8_t cr, int *r, int *g, int *b)
{
   /* The formula for green is still a bit off(precision/rounding issues when both cb and cr are non-zero). */
   *r = Mask9ClampS8(y + (((359 * cr) + 0x80) >> 8));
   /*g = Mask9ClampS8(y + (((-88 * cb) + (-183 * cr) + 0x80) >> 8)); */
   *g = Mask9ClampS8(y + ((((-88 * cb) &~ 0x1F) + ((-183 * cr) &~ 0x07) + 0x80) >> 8));
   *b = Mask9ClampS8(y + (((454 * cb) + 0x80) >> 8));

   *r ^= 0x80;
   *g ^= 0x80;
   *b ^= 0x80;
}

static INLINE uint16_t RGB_to_RGB555(uint8_t r, uint8_t g, uint8_t b)
{
   r = (r + 4) >> 3;
   g = (g + 4) >> 3;
   b = (b + 4) >> 3;

   if(r > 0x1F)
      r = 0x1F;

   if(g > 0x1F)
      g = 0x1F;

   if(b > 0x1F)
      b = 0x1F;

   return((r << 0) | (g << 5) | (b << 10));
}

#if defined(__SSE2__) || defined(MDEC_HAVE_NEON)
/*
 * Vectorised YCbCr->RGB for one 8-pixel row of an MDEC macroblock.
 * by[0..7] is luma (one per pixel); cb[0..3]/cr[0..3] are chroma (one
 * per two pixels, i.e. the x>>1 subsampling).  Two output variants
 * match the scalar EncodeImage 24bpp and 16bpp arms bit-for-bit.
 *
 * Per-pixel scalar reference (YCbCr_to_RGB):
 *   r = M9(y + ((359*cr + 0x80) >> 8))                          ^ 0x80
 *   g = M9(y + (((-88*cb &~ 0x1F) + (-183*cr &~ 0x07) + 0x80) >> 8)) ^ 0x80
 *   b = M9(y + ((454*cb + 0x80) >> 8))                          ^ 0x80
 * with M9(v) = clamp(sign9(v), -128, 127), sign9(v) the low 9 bits of
 * v interpreted signed.  The chroma products overflow int16 (454*127
 * > 32767), so the multiplies and the >>8 run in 32-bit lanes (split
 * into low/high halves); results pack back to 16-bit for M9 (a
 * 16-bit (v<<7)>>7 reproduces sign9 exactly for the actual operand
 * range, which is within +/-512) and the channel assembly.  ^0x80
 * maps the signed [-128,127] result into the [0,255] byte domain.
 *
 * Two pixels share their chroma, so what it adds to them is worked out
 * once for both.
 */
#if defined(__SSE2__)
#define MDEC_M9(v) _mm_min_epi16(_mm_max_epi16( \
   _mm_srai_epi16(_mm_slli_epi16(v, 7), 7), _mm_set1_epi16(-128)), _mm_set1_epi16(127))
/* a and b by turns, 16 bits each, as a constant */
#define MDEC_PAIR(a, b) _mm_set1_epi32((int)(((uint32_t)(uint16_t)(b) << 16) | (uint16_t)(a)))

static INLINE void mdec_ycbcr_row(const int8_t *by, const int8_t *cb,
      const int8_t *cr, __m128i *R_out, __m128i *G_out, __m128i *B_out)
{
   const __m128i zero = _mm_setzero_si128();
   const __m128i one  = _mm_set1_epi16(1);
   const __m128i Y    = _mm_srai_epi16(_mm_unpacklo_epi8(zero,
            _mm_loadl_epi64((const __m128i*)by)), 8);
   int32_t cb4, cr4;
   __m128i CB, CR, r, g, b;

   memcpy(&cb4, cb, 4);
   memcpy(&cr4, cr, 4);
   CB = _mm_srai_epi16(_mm_unpacklo_epi8(zero, _mm_cvtsi32_si128(cb4)), 8);
   CR = _mm_srai_epi16(_mm_unpacklo_epi8(zero, _mm_cvtsi32_si128(cr4)), 8);

   /* What each of the four adds to its two pixels: products in 32 bits,
    * the rounding a product with 1 */
   r = _mm_madd_epi16(_mm_unpacklo_epi16(CR, one), MDEC_PAIR(359, 0x80));
   b = _mm_madd_epi16(_mm_unpacklo_epi16(CB, one), MDEC_PAIR(454, 0x80));
   g = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(
               _mm_andnot_si128(_mm_set1_epi16(0x1F), _mm_mullo_epi16(CB, _mm_set1_epi16(-88))),
               _mm_andnot_si128(_mm_set1_epi16(0x07), _mm_mullo_epi16(CR, _mm_set1_epi16(-183)))),
            one), _mm_set1_epi32(0x80));
   r = _mm_srai_epi32(r, 8);
   g = _mm_srai_epi32(g, 8);
   b = _mm_srai_epi32(b, 8);
   r = _mm_packs_epi32(r, r);
   g = _mm_packs_epi32(g, g);
   b = _mm_packs_epi32(b, b);

   r = _mm_add_epi16(Y, _mm_unpacklo_epi16(r, r));
   g = _mm_add_epi16(Y, _mm_unpacklo_epi16(g, g));
   b = _mm_add_epi16(Y, _mm_unpacklo_epi16(b, b));
   *R_out = MDEC_M9(r);
   *G_out = MDEC_M9(g);
   *B_out = MDEC_M9(b);
}

/* Four pixels of 32 bits, to 12 bytes */
static INLINE __m128i mdec_pack24(const __m128i p)
{
   const __m128i m = _mm_set_epi32(0, 0x00FFFFFF, 0, 0x00FFFFFF);
   const __m128i v = _mm_or_si128(_mm_and_si128(p, m),
         _mm_slli_epi64(_mm_and_si128(_mm_srli_epi64(p, 32), m), 24));
   return _mm_or_si128(_mm_move_epi64(v),
         _mm_slli_si128(_mm_srli_si128(v, 8), 6));
}

static INLINE void EncodeRow24(const int8_t *by, const int8_t *cb,
      const int8_t *cr, uint8_t rgb_xor, uint8_t *out)
{
   __m128i R, G, B;
   __m128i flip = _mm_set1_epi16((short)(0x80 ^ rgb_xor));
   __m128i rg, bx, lo, hi;
   mdec_ycbcr_row(by, cb, cr, &R, &G, &B);
   R  = _mm_xor_si128(_mm_and_si128(R, _mm_set1_epi16(0xFF)), flip);
   G  = _mm_xor_si128(_mm_and_si128(G, _mm_set1_epi16(0xFF)), flip);
   B  = _mm_xor_si128(_mm_and_si128(B, _mm_set1_epi16(0xFF)), flip);
   rg = _mm_or_si128(R, _mm_slli_epi16(G, 8));
   bx = B;
   lo = mdec_pack24(_mm_unpacklo_epi16(rg, bx));
   hi = mdec_pack24(_mm_unpackhi_epi16(rg, bx));
   _mm_storeu_si128((__m128i*)out, _mm_or_si128(lo, _mm_slli_si128(hi, 12)));
   _mm_storel_epi64((__m128i*)(out + 16), _mm_srli_si128(hi, 4));
}

static INLINE void EncodeRow16(const int8_t *by, const int8_t *cb,
      const int8_t *cr, uint16_t pixel_xor, uint16_t *out)
{
   __m128i R, G, B, r5, g5, b5, pix;
   __m128i o80 = _mm_set1_epi16(0x80), four=_mm_set1_epi16(4), m1F=_mm_set1_epi16(0x1F);
   mdec_ycbcr_row(by, cb, cr, &R, &G, &B);
   R = _mm_add_epi16(R, o80); G = _mm_add_epi16(G, o80); B = _mm_add_epi16(B, o80);
   r5 = _mm_min_epi16(_mm_srli_epi16(_mm_add_epi16(R, four), 3), m1F);
   g5 = _mm_min_epi16(_mm_srli_epi16(_mm_add_epi16(G, four), 3), m1F);
   b5 = _mm_min_epi16(_mm_srli_epi16(_mm_add_epi16(B, four), 3), m1F);
   pix = _mm_or_si128(r5, _mm_or_si128(_mm_slli_epi16(g5, 5), _mm_slli_epi16(b5, 10)));
   pix = _mm_xor_si128(pix, _mm_set1_epi16((short)pixel_xor));
   _mm_storeu_si128((__m128i*)out, pix);
}
#undef MDEC_PAIR
#undef MDEC_M9

#else /* MDEC_HAVE_NEON */
#define MDEC_M9(v) vminq_s16(vmaxq_s16( \
   vshrq_n_s16(vshlq_n_s16(v, 7), 7), vdupq_n_s16(-128)), vdupq_n_s16(127))

static INLINE void mdec_ycbcr_row(const int8_t *by, const int8_t *cb,
      const int8_t *cr, int16x8_t *R_out, int16x8_t *G_out, int16x8_t *B_out)
{
   const int16x8_t Y = vmovl_s8(vld1_s8(by));
   int8_t  c8[8];
   int16x8_t C;
   int16x4_t CB, CR, r, g, b;
   int16x4x2_t d;

   memcpy(&c8[0], cb, 4);
   memcpy(&c8[4], cr, 4);
   C  = vmovl_s8(vld1_s8(c8));
   CB = vget_low_s16(C);
   CR = vget_high_s16(C);

   /* What each of the four adds to its two pixels */
   r = vrshrn_n_s32(vmull_n_s16(CR, 359), 8);
   b = vrshrn_n_s32(vmull_n_s16(CB, 454), 8);
   g = vrshrn_n_s32(vaddl_s16(
            vbic_s16(vmul_n_s16(CB, -88), vdup_n_s16(0x1F)),
            vbic_s16(vmul_n_s16(CR, -183), vdup_n_s16(0x07))), 8);
   d = vzip_s16(r, r);
   *R_out = MDEC_M9(vaddq_s16(Y, vcombine_s16(d.val[0], d.val[1])));
   d = vzip_s16(g, g);
   *G_out = MDEC_M9(vaddq_s16(Y, vcombine_s16(d.val[0], d.val[1])));
   d = vzip_s16(b, b);
   *B_out = MDEC_M9(vaddq_s16(Y, vcombine_s16(d.val[0], d.val[1])));
}

static INLINE void EncodeRow24(const int8_t *by, const int8_t *cb,
      const int8_t *cr, uint8_t rgb_xor, uint8_t *out)
{
   int16x8_t R, G, B;
   int16x8_t flip = vdupq_n_s16((int16_t)(0x80 ^ rgb_xor));
   uint8x8x3_t rgb;
   mdec_ycbcr_row(by, cb, cr, &R, &G, &B);
   R = veorq_s16(vandq_s16(R, vdupq_n_s16(0xFF)), flip);
   G = veorq_s16(vandq_s16(G, vdupq_n_s16(0xFF)), flip);
   B = veorq_s16(vandq_s16(B, vdupq_n_s16(0xFF)), flip);
   rgb.val[0] = vqmovun_s16(R);
   rgb.val[1] = vqmovun_s16(G);
   rgb.val[2] = vqmovun_s16(B);
   vst3_u8(out, rgb);
}

static INLINE void EncodeRow16(const int8_t *by, const int8_t *cb,
      const int8_t *cr, uint16_t pixel_xor, uint16_t *out)
{
   int16x8_t R, G, B, r5, g5, b5, pix;
   int16x8_t o80=vdupq_n_s16(0x80), four=vdupq_n_s16(4), m1F=vdupq_n_s16(0x1F);
   mdec_ycbcr_row(by, cb, cr, &R, &G, &B);
   R = vaddq_s16(R, o80); G = vaddq_s16(G, o80); B = vaddq_s16(B, o80);
   r5 = vminq_s16(vshrq_n_s16(vaddq_s16(R, four), 3), m1F);
   g5 = vminq_s16(vshrq_n_s16(vaddq_s16(G, four), 3), m1F);
   b5 = vminq_s16(vshrq_n_s16(vaddq_s16(B, four), 3), m1F);
   pix = vorrq_s16(r5, vorrq_s16(vshlq_n_s16(g5, 5), vshlq_n_s16(b5, 10)));
   pix = veorq_s16(pix, vdupq_n_s16((int16_t)pixel_xor));
   vst1q_u16(out, vreinterpretq_u16_s16(pix));
}
#undef MDEC_M9
#endif
#endif /* SSE2 || NEON */

static void EncodeImage(const unsigned ybn)
{

   PixelBufferCount32 = 0;

   switch((Command >> 27) & 0x3)
   {
      case 0:	/* 4bpp */
         {
            const uint8_t us_xor = (Command & (1U << 26)) ? 0x00 : 0x88;
            uint8_t* pix_out = PixelBuffer.pix8;
            int y, x;

            for(y = 0; y < 8; y++)
            {
               for(x = 0; x < 8; x += 2)
               {
                  int v0 = block_y[y][x + 0] + 8;
                  int v1 = block_y[y][x + 1] + 8;
                  uint8_t p0 = (uint8_t)(v0 > 127 ? 127 : v0);
                  uint8_t p1 = (uint8_t)(v1 > 127 ? 127 : v1);

                  *pix_out = ((p0 >> 4) | (p1 & 0xF0)) ^ us_xor;
                  pix_out++;
               }
            }
            PixelBufferCount32 = 8;
         }
         break;


      case 1:	/* 8bpp */
         {
            const uint8_t us_xor = (Command & (1U << 26)) ? 0x00 : 0x80;
            uint8_t* pix_out = PixelBuffer.pix8;
            int y, x;

            for(y = 0; y < 8; y++)
            {
               for(x = 0; x < 8; x++)
               {
                  *pix_out = (uint8_t)block_y[y][x] ^ us_xor;
                  pix_out++;
               }
            }
            PixelBufferCount32 = 16;
         }
         break;

      case 2:	/* 24bpp */
         {
            const uint8_t rgb_xor = (Command & (1U << 26)) ? 0x80 : 0x00;
            uint8_t* pix_out = PixelBuffer.pix8;
            int y;

            for(y = 0; y < 8; y++)
            {
               const int8_t* by = &block_y[y][0];
               const int8_t* cb = &block_cb[(y >> 1) | ((ybn & 2) << 1)][(ybn & 1) << 2];
               const int8_t* cr = &block_cr[(y >> 1) | ((ybn & 2) << 1)][(ybn & 1) << 2];

#if defined(__SSE2__) || defined(MDEC_HAVE_NEON)
               EncodeRow24(by, cb, cr, rgb_xor, pix_out);
               pix_out += 24;
#else
               int x;
               for(x = 0; x < 8; x++)
               {
                  int r, g, b;

                  YCbCr_to_RGB(by[x], cb[x >> 1], cr[x >> 1], &r, &g, &b);

                  pix_out[0] = r ^ rgb_xor;
                  pix_out[1] = g ^ rgb_xor;
                  pix_out[2] = b ^ rgb_xor;
                  pix_out += 3;
               }
#endif
            }
            PixelBufferCount32 = 48;
         }
         break;

      case 3:	/* 16bpp */
         {
            uint16_t pixel_xor = ((Command & 0x02000000) ? 0x8000 : 0x0000) | ((Command & (1U << 26)) ? 0x4210 : 0x0000);
            uint16_t* pix_out = PixelBuffer.pix16;
            int y;

            for(y = 0; y < 8; y++)
            {
               const int8_t* by = &block_y[y][0];
               const int8_t* cb = &block_cb[(y >> 1) | ((ybn & 2) << 1)][(ybn & 1) << 2];
               const int8_t* cr = &block_cr[(y >> 1) | ((ybn & 2) << 1)][(ybn & 1) << 2];

#if defined(__SSE2__) || defined(MDEC_HAVE_NEON)
               /* Native 128-bit store; the SSE2/NEON targets are all
                * little-endian, matching the scalar StoreU16_LE. */
               EncodeRow16(by, cb, cr, pixel_xor, pix_out);
               pix_out += 8;
#else
               int x;
               for(x = 0; x < 8; x++)
               {
                  int r, g, b;

                  YCbCr_to_RGB(by[x], cb[x >> 1], cr[x >> 1], &r, &g, &b);

                  StoreU16_LE(pix_out, pixel_xor ^ RGB_to_RGB555(r, g, b));
                  pix_out++;
               }
#endif
            }
            PixelBufferCount32 = 32;
         }
         break;

   }
}

/* Where a block's coefficient goes. With a quantiser scale of 0 they come
 * in the matrix's own order, row by row, not in zigzag. */
static INLINE uint32_t CoeffPos(uint32_t index)
{
   if (!QScale)
      return ((index & 7) << 3) | (index >> 3);
   return ZigZag[index];
}

static INLINE void WriteImageData(uint16_t V, int32_t* eat_cycles)
{
   const uint32_t qmw = (bool)(DecodeWB < 2);


   if(!CoeffIndex)
   {
      if(V == 0xFE00)
      {
         return;
      }

      QScale = V >> 10;

      {
         /* No QScale here, but 0 means no quantisation at all */
         int q = QScale ? QMatrix[qmw][0] : 0;
         int ci = sign_10_to_s16(V & 0x3FF);
         int tmp;

         if(q != 0)
            tmp = (int32_t)((uint32_t)(ci * q) << 4) + (ci ? ((ci < 0) ? 8 : -8) : 0);
         else
            tmp = (uint32_t)(ci * 2) << 4;

         /* Not sure if it should be 0x3FFF or 0x3FF0 or maybe 0x3FF8? */
         { int _v = tmp; if (_v < -0x4000) _v = -0x4000; if (_v > 0x3FFF) _v = 0x3FFF; Coeff[ZigZag[0]] = _v; }
         CoeffIndex++;
      }
   }
   else
   {
      if(V == 0xFE00)
      {
         while(CoeffIndex < 64)
            Coeff[CoeffPos(CoeffIndex++)] = 0;
      }
      else
      {
         uint32_t rlcount = V >> 10;
         uint32_t i;

         for(i = 0; i < rlcount && CoeffIndex < 64; i++)
         {
            Coeff[CoeffPos(CoeffIndex)] = 0;
            CoeffIndex++;
         }

         if(CoeffIndex < 64)
         {
            int q = QScale * QMatrix[qmw][CoeffIndex];
            int ci = sign_10_to_s16(V & 0x3FF);
            int tmp;

            if(q != 0)
               tmp = (int32_t)((uint32_t)((ci * q) >> 3) << 4) + (ci ? ((ci < 0) ? 8 : -8) : 0);
            else
               tmp = (uint32_t)(ci * 2) << 4;

            /* Not sure if it should be 0x3FFF or 0x3FF0 or maybe 0x3FF8? */
            { int _v = tmp; if (_v < -0x4000) _v = -0x4000; if (_v > 0x3FFF) _v = 0x3FFF; Coeff[CoeffPos(CoeffIndex)] = _v; }
            CoeffIndex++;
         }
      }
   }

   if(CoeffIndex == 64)
   {
      CoeffIndex = 0;


      switch(DecodeWB)
      {
         case 0:
            IDCT(Coeff, &block_cr[0][0]);
            break;
         case 1:
            IDCT(Coeff, &block_cb[0][0]);
            break;
         case 2:
         case 3:
         case 4:
         case 5:
            IDCT(Coeff, &block_y[0][0]);
            break;
      }

      /* Timing in the actual PS1 MDEC is complex due to (apparent) pipelining, but the average when decoding a large number of blocks is
       * about 512. */
      *eat_cycles += 512;

      if(DecodeWB >= 2)
         EncodeImage((DecodeWB + 4) % 6);

      DecodeWB++;
      if(DecodeWB == (((Command >> 27) & 2) ? 6 : 3))
         DecodeWB = ((Command >> 27) & 2) ? 0 : 2;
   }
}

void MDEC_Run(int32_t clocks)
{
   static const unsigned MDRPhaseBias = 0 + 1;

   ClockCounter += clocks;

   if(ClockCounter > EventCycles)
      ClockCounter = EventCycles;

   switch(MDRPhase + MDRPhaseBias)
   {
      for(;;)
      {
         InCommand = false;
         { { case 1: if(!(InFIFO.in_count)) { MDRPhase = 2 - MDRPhaseBias - 1; return; } }; Command = FastFIFO_Read(&InFIFO); };
         InCommand = true;
         { ClockCounter -= (1); { case 3: if(!(ClockCounter > 0)) { MDRPhase = 4 - MDRPhaseBias - 1; return; } }; };


         /*
          *
          * */
         if(((Command >> 29) & 0x7) == 1)
         {
            InCounter = Command & 0xFFFF;
            FastFIFO_Flush(&OutFIFO);
            /*OutBuffer.Flush(); */

            PixelBufferCount32 = 0;
            CoeffIndex = 0;

            if((Command >> 27) & 2)
               DecodeWB = 0;
            else
               DecodeWB = 2;

            switch((Command >> 27) & 0x3)
            {
               case 0:
               case 1: RAMOffsetWWS = 0; break;
               case 2: RAMOffsetWWS = 6; break;
               case 3: RAMOffsetWWS = 4; break;
            }
            RAMOffsetY = 0;
            RAMOffsetCounter = RAMOffsetWWS;

            InCounter--;
            do
            {
               uint32_t tfr;
               int32_t need_eat; /* = 0; */

               { { case 5: if(!(InFIFO.in_count)) { MDRPhase = 6 - MDRPhaseBias - 1; return; } }; tfr = FastFIFO_Read(&InFIFO); };
               InCounter--;


               need_eat = 0;
               PixelBufferCount32 = 0;
               WriteImageData(tfr, &need_eat);
               WriteImageData(tfr >> 16, &need_eat);

               { ClockCounter -= (need_eat); { case 7: if(!(ClockCounter > 0)) { MDRPhase = 8 - MDRPhaseBias - 1; return; } }; };

               PixelBufferReadOffset = 0;

               while(PixelBufferReadOffset < PixelBufferCount32)
               {
                  uint32_t room;
                  case 9:
                  room = FastFIFO_CanWrite(&OutFIFO);
                  if(!room)
                  {
                     MDRPhase = 10 - MDRPhaseBias - 1;
                     return;
                  }
                  /* (a bad state may have it past the end) */
                  if(PixelBufferReadOffset >= PixelBufferCount32)
                     break;
                  if(room > PixelBufferCount32 - PixelBufferReadOffset)
                     room = PixelBufferCount32 - PixelBufferReadOffset;
                  while(room--)
                     FastFIFO_Write(&OutFIFO, LoadU32_LE(&PixelBuffer.pix32[PixelBufferReadOffset++]));
               }
            } while(InCounter != 0xFFFF);
         }
         /*
          *
          * */
         else if(((Command >> 29) & 0x7) == 2)
         {
            QMIndex = 0;
            InCounter = 0x10 + ((Command & 0x1) ? 0x10 : 0x00);

            InCounter--;
            do
            {
               uint32_t tfr;
               int i;

               { { case 11: if(!(InFIFO.in_count)) { MDRPhase = 12 - MDRPhaseBias - 1; return; } }; tfr = FastFIFO_Read(&InFIFO); };
               InCounter--;


               for(i = 0; i < 4; i++)
               {
                  QMatrix[QMIndex >> 6][QMIndex & 0x3F] = (uint8_t)tfr;
                  QMIndex = (QMIndex + 1) & 0x7F;
                  tfr >>= 8;
               }
            } while(InCounter != 0xFFFF);
         }
         /*
          *
          * */
         else if(((Command >> 29) & 0x7) == 3)
         {
            IDCTMIndex = 0;
            InCounter = 0x20;

            InCounter--;
            do
            {
               uint32_t tfr;
               unsigned i;

               { { case 13: if(!(InFIFO.in_count)) { MDRPhase = 14 - MDRPhaseBias - 1; return; } }; tfr = FastFIFO_Read(&InFIFO); };
               InCounter--;

               for(i = 0; i < 2; i++)
               {
                  IDCTMatrix[((IDCTMIndex & 0x7) << 3) | ((IDCTMIndex >> 3) & 0x7)] = (int16_t)(tfr & 0xFFFF) >> 3;
                  IDCTStale = true;
                  IDCTMIndex = (IDCTMIndex + 1) & 0x3F;

                  tfr >>= 16;
               }
            } while(InCounter != 0xFFFF);
         }
         else
         {
            InCounter = Command & 0xFFFF;
         }
      } /* end for(;;) */
   }
}

void MDEC_DMAWrite(uint32_t V)
{
   if(!FastFIFO_CanWrite(&InFIFO))
      return;

   FastFIFO_Write(&InFIFO, V);
   MDEC_Run(0);
}

uint32_t MDEC_DMARead(uint32_t* offs)
{
   uint32_t V = 0;

   *offs = 0;

   if(MDFN_LIKELY(OutFIFO.in_count))
   {
      V = FastFIFO_Read(&OutFIFO);

      *offs = (RAMOffsetY & 0x7) * RAMOffsetWWS;

      if(RAMOffsetY & 0x08)
      {
         *offs = (*offs - RAMOffsetWWS*7);
      }

      RAMOffsetCounter--;
      if(!RAMOffsetCounter)
      {
         RAMOffsetCounter = RAMOffsetWWS;
         RAMOffsetY++;
      }

      MDEC_Run(0);
   }

   return(V);
}

uint32_t MDEC_DMAWriteWords(const uint32_t *src, uint32_t n)
{
   uint32_t i;

   /* (the decoder takes a word when it is ready for it, however many more
    * there are behind) */
   if (n > FastFIFO_CanWrite(&InFIFO))
      n = FastFIFO_CanWrite(&InFIFO);
   for (i = 0; i < n; i++)
      FastFIFO_Write(&InFIFO, LoadU32_LE(&src[i]));
   if (n)
      MDEC_Run(0);
   return n;
}

uint32_t MDEC_DMAReadWords(uint32_t *ram, uint32_t mask, uint32_t addr,
      uint32_t n, uint32_t *first, uint32_t *last)
{
   uint32_t i, low = UINT32_MAX, high = 0;

   if (n > OutFIFO.in_count)
      n = OutFIFO.in_count;

   /* A read may have the decoder go on, to a command that drops the words
    * not read yet: not while it only has a block's pixels to put in their
    * place, or waits for its clock or for input */
   if (MDRPhase + 1 == 9)
   {
      if (PixelBufferReadOffset >= PixelBufferCount32)
         return 0;
      if (n > PixelBufferCount32 - PixelBufferReadOffset)
         n = PixelBufferCount32 - PixelBufferReadOffset;
   }
   else if (!MDEC_IsBlocked() && ClockCounter > 0)
      return 0;

   for (i = 0; i < n; i++)
   {
      uint32_t offs = (RAMOffsetY & 0x7) * RAMOffsetWWS, at;

      if (RAMOffsetY & 0x08)
         offs -= RAMOffsetWWS * 7;
      RAMOffsetCounter--;
      if (!RAMOffsetCounter)
      {
         RAMOffsetCounter = RAMOffsetWWS;
         RAMOffsetY++;
      }

      at = (addr + ((i + offs) << 2)) & mask;
      StoreU32_LE(&ram[at >> 2], FastFIFO_Read(&OutFIFO));
      if (at < low)
         low = at;
      if (at > high)
         high = at;
   }
   if (n)
   {
      *first = low;
      *last  = high;
      MDEC_Run(0);
   }
   return n;
}

bool MDEC_IsBlocked(void)
{
   /* MDRPhase holds the resume case minus one (see MDRPhaseBias). */
   switch(MDRPhase + 1)
   {
      case 1:
      case 5:
      case 11:
      case 13:
         return InFIFO.in_count == 0;
      case 9:
         return !FastFIFO_CanWrite(&OutFIFO);
      default:
         return false;
   }
}

bool MDEC_DMACanWrite(void)
{
 return((FastFIFO_CanWrite(&InFIFO) >= 0x20) && (Control & (1U << 30)) && InCommand && InCounter != 0xFFFF);
}

bool MDEC_DMACanRead(void)
{
 return((OutFIFO.in_count >= 0x20) && (Control & (1U << 29)));
}

void MDEC_Write(const int32_t timestamp, uint32_t A, uint32_t V)
{
   /* Input or a reset: the decoder needs DMA's cadence again. */
   DMA_NoteActivity();
   if(PSX_AnyEventVirtual())
      PSX_WakeVirtual(true);

   if(A & 4)
   {
      if(V & 0x80000000) /* Reset? */
      {
         MDRPhase = 0;
         InCounter = 0;
         Command = 0;
         InCommand = false;

         PixelBufferCount32 = 0;
         ClockCounter = 0;
         QMIndex = 0;
         IDCTMIndex = 0;

         QScale = 0;

         memset(Coeff, 0, sizeof(Coeff));
         CoeffIndex = 0;
         DecodeWB = 0;

         FastFIFO_Flush(&InFIFO);
         FastFIFO_Flush(&OutFIFO);
      }
      Control = V & 0x7FFFFFFF;
   }
   else
   {
      if(FastFIFO_CanWrite(&InFIFO))
      {
         FastFIFO_Write(&InFIFO, V);

         if(!InCommand)
         {
            if(ClockCounter < 1)
               ClockCounter = 1;
         }
         MDEC_Run(0);
      }
   }
}

/* The processor reads a word that is still being decoded: the console holds
 * the read until it is there. The time goes by for the processor; what the
 * decoder was given ahead of its own clock here it is not given again when
 * that catches up. */
static void MDEC_WaitForData(int32_t *timestamp)
{
   int32_t waited = 0;

   PSX_SetEventNT(PSX_EVENT_DMA, DMA_Update(*timestamp));
   while (!OutFIFO.in_count && InCommand && !MDEC_IsBlocked())
   {
      const int32_t clocks = ClockCounter < 1 ? 1 - ClockCounter : 1;
      waited += clocks;
      MDEC_Run(clocks);
   }
   if (!waited)
      return;
   ClockCounter -= waited;
   overclock_device_to_cpu(&waited);
   *timestamp += waited;
}

uint32_t MDEC_Read(int32_t *timestamp, uint32_t A)
{
 uint32_t ret = 0;

 /* Draining the output FIFO can unblock the decoder. */
 if(!(A & 4))
 {
    DMA_NoteActivity();
    if(PSX_AnyEventVirtual())
       PSX_WakeVirtual(true);
 }

 if(A & 4)
 {
  ret = 0;

  ret |= (OutFIFO.in_count == 0) << 31;
  ret |= (FastFIFO_CanWrite(&InFIFO) == 0) << 30;
  ret |= InCommand << 29;

  ret |= MDEC_DMACanWrite() << 28;
  ret |= MDEC_DMACanRead() << 27;

  ret |= ((Command >> 25) & 0xF) << 23;

  /* Needs refactoring elsewhere to work right: ret |= ((DecodeWB + 4) % 6) << 16; */

  ret |= InCounter & 0xFFFF;
 }
 else
 {
  if(!OutFIFO.in_count && InCommand)
   MDEC_WaitForData(timestamp);
  if(OutFIFO.in_count)
   ret = FastFIFO_Read(&OutFIFO);
 }


 return(ret);
}
