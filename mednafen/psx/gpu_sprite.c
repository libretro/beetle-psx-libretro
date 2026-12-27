/*
 * DrawSprite - rasterise one sprite (axis-aligned textured or
 * flat-shaded rectangle).
 *
 * Sprites use 1x VRAM coordinates (PlotNativePixel rather than
 * the upscale-aware PlotPixel) since they're commonly used for
 * UI overlays where preserving native pixel boundaries matters.
 *
 * Macro parameters:
 *   SUFFIX        - mangled-name suffix (see naming scheme below)
 *   T_LIT         - 1 for textured sprite, 0 for flat fill
 *   BM_VAL        - integer literal blend mode (-1 / 0..3)
 *   BM_TAG        - matching blend tag (BMopaque / BMavg / BMadd /
 *                   BMsub / BMaddq) used in the PlotNativePixel_<...>
 *                   mangled call
 *   TM_LIT        - 1 to modulate texel by vertex colour, 0 to use
 *                   texel verbatim. Forced 0 by SPR_HELPER when not
 *                   textured.
 *   MO_LIT        - 4bpp / 8bpp / 15bpp texture format (0 / 1 / 2)
 *   ME_LIT        - 1 to gate writes on destination mask bit
 *   FX_LIT        - horizontal flip of texture (PS1's GP0(0xE1)
 *                   bit 12)
 *   FY_LIT        - vertical flip of texture (GP0(0xE1) bit 13)
 *
 * The clipping math (ClipX0/ClipY0/ClipX1/ClipY1) handles
 * partial-offscreen sprites; texture coords are advanced into
 * the clipped region before drawing begins so the visible part
 * samples the right texels.
 */

#if defined(__SSE2__) || defined(GPU_HAVE_NEON)
/*
 * Vectorised inner loop for a *flat* (non-textured) sprite fill row
 * at native resolution.  The colour is the constant fill_color (which
 * always carries 0x8000), so this is the non-textured polygon span
 * with zero interpolation and no dither: build is trivial, only the
 * blend / mask-eval / mask-set vary.  Processes the row in SIMD
 * chunks and returns the pixel count consumed; the caller's scalar
 * loop finishes the remainder.
 *
 * Bit-exact with PlotNativePixel_*_T0:
 *   - BM_VAL >= 0: blend fill_color against the framebuffer with the
 *     same SWAR math as PlotPixelBlend_* (AVG/ADD/ADD_FOURTH in 16-bit
 *     lanes 8 px/iter; SUBTRACT in 32-bit lanes 4 px/iter, since its
 *     0x108420 borrow mask has a bit above lane 15);
 *   - ME_LIT: keep the destination word where its 0x8000 bit is set;
 *   - store (pix & 0x7FFF) | MaskSetOR.
 * Caller gates on upscale_factor == 1 (texel_put then reduces to a
 * single vram_put into the native row) and on a contiguous run within
 * [0,1023] (sprite x is clipped to ClipX0..ClipX1, so no x==1024 wrap).
 */
static INLINE int DrawSpriteFillVec(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, uint16_t fill_color, const int BM_VAL, const int ME_LIT)
{
   uint16_t      *row  = GPU_NATIVE_ROW(gpu, y, x, w);
   const uint16_t mso  = gpu->MaskSetOR;
   const int      step = (BM_VAL == BLEND_MODE_SUBTRACT) ? 4 : 8;
   int32_t        done = 0;
#if defined(__SSE2__)
   const __m128i  FP    = _mm_set1_epi16((short)fill_color);
   const __m128i  v7FFF = _mm_set1_epi16(0x7FFF);
   const __m128i  v8000 = _mm_set1_epi16((short)0x8000);
   const __m128i  vmso  = _mm_set1_epi16((short)mso);

   for (; done + step <= w; done += step)
   {
      const int32_t bx = x + done;
      __m128i pix = FP, bg = _mm_loadu_si128((const __m128i*)&row[bx]), out;

      if (BM_VAL == BLEND_MODE_AVERAGE)
      {
         __m128i bgo = _mm_or_si128(bg, v8000);
         /* carry-free per-channel average, as in DrawSpanVec_NT */
         __m128i hx  = _mm_srli_epi16(_mm_and_si128(_mm_xor_si128(pix, bgo), _mm_set1_epi16(0x7BDE)), 1);
         pix = _mm_add_epi16(_mm_and_si128(pix, bgo), hx);
      }
      else if (BM_VAL == BLEND_MODE_ADD)
      {
         __m128i b2  = _mm_andnot_si128(v8000, bg);
         __m128i sum = _mm_add_epi16(pix, b2);
         __m128i car = _mm_and_si128(_mm_sub_epi16(sum, _mm_and_si128(_mm_xor_si128(pix, b2), _mm_set1_epi16((short)0x8421))), _mm_set1_epi16((short)0x8420));
         pix = _mm_or_si128(_mm_sub_epi16(sum, car), _mm_sub_epi16(car, _mm_srli_epi16(car, 5)));
      }
      else if (BM_VAL == BLEND_MODE_ADD_FOURTH)
      {
         __m128i b2  = _mm_andnot_si128(v8000, bg);
         __m128i fp2 = _mm_or_si128(_mm_and_si128(_mm_srli_epi16(pix, 2), _mm_set1_epi16(0x1CE7)), v8000);
         __m128i sum = _mm_add_epi16(fp2, b2);
         __m128i car = _mm_and_si128(_mm_sub_epi16(sum, _mm_and_si128(_mm_xor_si128(fp2, b2), _mm_set1_epi16((short)0x8421))), _mm_set1_epi16((short)0x8420));
         pix = _mm_or_si128(_mm_sub_epi16(sum, car), _mm_sub_epi16(car, _mm_srli_epi16(car, 5)));
      }
      else if (BM_VAL == BLEND_MODE_SUBTRACT)
      {
         __m128i z   = _mm_setzero_si128();
         __m128i m84 = _mm_set1_epi32(0x108420), m80 = _mm_set1_epi32(0x8000);
         __m128i fp32 = _mm_unpacklo_epi16(pix, z);
         __m128i bg32 = _mm_unpacklo_epi16(bg, z);
         __m128i bgo  = _mm_or_si128(bg32, m80);
         __m128i fpc  = _mm_andnot_si128(m80, fp32);
         __m128i diff = _mm_add_epi32(_mm_sub_epi32(bgo, fpc), m84);
         __m128i xr   = _mm_and_si128(_mm_xor_si128(bgo, fpc), m84);
         __m128i bor  = _mm_and_si128(_mm_sub_epi32(diff, xr), m84);
         __m128i res  = _mm_and_si128(_mm_sub_epi32(diff, bor), _mm_sub_epi32(bor, _mm_srli_epi32(bor, 5)));
         res = _mm_and_si128(res, _mm_set1_epi32(0xFFFF));
         pix = _mm_add_epi16(_mm_packs_epi32(_mm_sub_epi32(res, _mm_set1_epi32(0x8000)), z), _mm_set1_epi16((short)0x8000));
      }

      out = _mm_or_si128(_mm_and_si128(pix, v7FFF), vmso);
      if (ME_LIT)
      {
         __m128i keep = _mm_srai_epi16(bg, 15);
         out = _mm_or_si128(_mm_and_si128(keep, bg), _mm_andnot_si128(keep, out));
      }
      if (step == 8)
         _mm_storeu_si128((__m128i*)&row[bx], out);
      else
         _mm_storel_epi64((__m128i*)&row[bx], out);
   }
#else /* GPU_HAVE_NEON */
   const uint16x8_t FP    = vdupq_n_u16(fill_color);
   const uint16x8_t v7FFF = vdupq_n_u16(0x7FFF);
   const uint16x8_t v8000 = vdupq_n_u16(0x8000);
   const uint16x8_t vmso  = vdupq_n_u16(mso);

   for (; done + step <= w; done += step)
   {
      const int32_t bx = x + done;
      uint16x8_t pix = FP, bg = vld1q_u16(&row[bx]), out;

      if (BM_VAL == BLEND_MODE_AVERAGE)
      {
         uint16x8_t bgo = vorrq_u16(bg, v8000);
         /* carry-free per-channel average, as in DrawSpanVec_NT */
         uint16x8_t hx  = vshrq_n_u16(vandq_u16(veorq_u16(pix, bgo), vdupq_n_u16(0x7BDE)), 1);
         pix = vaddq_u16(vandq_u16(pix, bgo), hx);
      }
      else if (BM_VAL == BLEND_MODE_ADD)
      {
         uint16x8_t b2  = vbicq_u16(bg, v8000);
         uint16x8_t sum = vaddq_u16(pix, b2);
         uint16x8_t car = vandq_u16(vsubq_u16(sum, vandq_u16(veorq_u16(pix, b2), vdupq_n_u16(0x8421))), vdupq_n_u16(0x8420));
         pix = vorrq_u16(vsubq_u16(sum, car), vsubq_u16(car, vshrq_n_u16(car, 5)));
      }
      else if (BM_VAL == BLEND_MODE_ADD_FOURTH)
      {
         uint16x8_t b2  = vbicq_u16(bg, v8000);
         uint16x8_t fp2 = vorrq_u16(vandq_u16(vshrq_n_u16(pix, 2), vdupq_n_u16(0x1CE7)), v8000);
         uint16x8_t sum = vaddq_u16(fp2, b2);
         uint16x8_t car = vandq_u16(vsubq_u16(sum, vandq_u16(veorq_u16(fp2, b2), vdupq_n_u16(0x8421))), vdupq_n_u16(0x8420));
         pix = vorrq_u16(vsubq_u16(sum, car), vsubq_u16(car, vshrq_n_u16(car, 5)));
      }
      else if (BM_VAL == BLEND_MODE_SUBTRACT)
      {
         uint32x4_t m84 = vdupq_n_u32(0x108420), m80 = vdupq_n_u32(0x8000);
         uint32x4_t fp32 = vmovl_u16(vget_low_u16(pix));
         uint32x4_t bg32 = vmovl_u16(vget_low_u16(bg));
         uint32x4_t bgo  = vorrq_u32(bg32, m80);
         uint32x4_t fpc  = vbicq_u32(fp32, m80);
         uint32x4_t diff = vaddq_u32(vsubq_u32(bgo, fpc), m84);
         uint32x4_t xr   = vandq_u32(veorq_u32(bgo, fpc), m84);
         uint32x4_t bor  = vandq_u32(vsubq_u32(diff, xr), m84);
         uint32x4_t res  = vandq_u32(vsubq_u32(diff, bor), vsubq_u32(bor, vshrq_n_u32(bor, 5)));
         pix = vcombine_u16(vmovn_u32(res), vdup_n_u16(0));
      }

      out = vorrq_u16(vandq_u16(pix, v7FFF), vmso);
      if (ME_LIT)
      {
         uint16x8_t keep = vcgeq_u16(bg, v8000);
         out = vbslq_u16(keep, bg, out);
      }
      if (step == 8)
         vst1q_u16(&row[bx], out);
      else
         vst1_u16(&row[bx], vget_low_u16(out));
   }
#endif
   return done;
}
#else /* SSE2 || NEON */
/* Scalar-only build (e.g. baseline i686): no vector fast path. The
 * caller treats the return value as the number of pixels consumed by
 * the vector path and lets the scalar loop finish the remainder, so
 * returning zero hands the whole run to the scalar loop. */
static INLINE int DrawSpriteFillVec(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, uint16_t fill_color, const int BM_VAL, const int ME_LIT)
{
   return 0;
}
#endif /* SSE2 || NEON */

/* With the band lanes built, each with the variant they draw with (_tk).
 * A sprite routine is one of the drawing routines (gpu_raster.h: compiled
 * in its gpu_draw_<n>.c, declared in gpu.c). */
#define GPU_SPR_PROTO(SUFFIX) \
   GPU_DRAW_LOCAL void DrawSprite_##SUFFIX(PS_GPU *gpu, int32_t x_arg, int32_t y_arg, \
         int32_t w, int32_t h, uint8_t u_arg, uint8_t v_arg, uint32_t color, \
         uint32_t clut_offset);
#ifdef GPU_DRAW_PART
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT) \
   DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT, 0) \
   DEFINE_DrawSpriteX(SUFFIX##_tk, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT, 1)
#else
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT) \
   DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT, 0)
#endif
#else
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT) \
   GPU_SPR_PROTO(SUFFIX) GPU_SPR_PROTO(SUFFIX##_tk)
#else
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT) \
   GPU_SPR_PROTO(SUFFIX)
#endif
#endif

/* The console draws a sprite two pixels at a time, counted from its first
 * column, drawn or not. The second gets the texel after the first one's
 * (u here), without the texture window, or the same one if the next is in
 * another line of the texture cache. That shows if the sprite starts at an
 * odd texel and is not flipped (nugget, tests/gpu/rect-flip). */
#define SPR_ODD_TEXEL(fbw, gpu, u, v, MO_LIT, TRACK_LIT) \
   SPR_ODD_READ(gpu, u, MO_LIT, \
         fbw = GPU_GETTEXEL(MO_LIT, TRACK_LIT)(gpu, (u), (v)))
#define SPR_ODD_READ(gpu, u, MO_LIT, READ) \
do { \
   const uint32_t next_ = (((u) & (gpu)->SUCV.TWX_AND) \
         + (gpu)->SUCV.TWX_ADD + 1) & (15 >> (MO_LIT)); \
   if (next_) \
      (gpu)->SUCV.TWX_ADD++; \
   READ; \
   if (next_) \
      (gpu)->SUCV.TWX_ADD--; \
} while (0)

#ifdef GPU_DRAW_PART
/* The row of a textured sprite that may read what it writes, with the writes
 * held back (gpu_common.h) */
static NO_INLINE void DrawSpriteRowHeld(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, uint8_t u, int32_t u_inc, uint8_t v, bool odd, bool second,
      uint32_t color, int tm, int mo, int bm, int me, int track)
{
   gpu_held held;
   uint32_t i;

   gpu_held_start(&held, mo, bm, me, 1);
   do
   {
      uint16_t fbw;
      if (held.count == held.step + held.ahead)
      {
         for (i = 0; i < held.step; i++)
            if (held.drawn[i])
               GPU_HELD_PLOT(PlotNativePixel, bm, me,
                     (gpu, x + i, y, held.pix[i]));
         x += held.step;
         gpu_held_drop(&held, held.step);
      }
      if (odd && second)
         SPR_ODD_READ(gpu, (uint8_t)(u - 1), mo,
               fbw = gpu_held_texel(gpu, (uint8_t)(u - 1), v, mo, track));
      else
         fbw = gpu_held_texel(gpu, u, v, mo, track);
      held.drawn[held.count] = fbw != 0;
      if (fbw && tm)
      {
         uint8_t *dither_offset = &gpu->DitherLUT[2][0][3];
         fbw = ModTexel(dither_offset, fbw, (color & 0xFF),
               ((color >> 8) & 0xFF), ((color >> 16) & 0xFF));
      }
      held.pix[held.count++] = fbw;
      second                 = !second;
      u                     += u_inc;
   } while (--w > 0);
   for (i = 0; i < held.count; i++)
      if (held.drawn[i])
         GPU_HELD_PLOT(PlotNativePixel, bm, me, (gpu, x + i, y, held.pix[i]));
}
#endif

/* TRACK_LIT: drawn by a lane drawing bands, its rows and its texture
 * cache reads stamped (gpu.h, tc_pos) */
#define DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, FX_LIT, FY_LIT, TRACK_LIT) \
GPU_DRAW_LOCAL void DrawSprite_##SUFFIX(PS_GPU *gpu, int32_t x_arg, int32_t y_arg, int32_t w, int32_t h, \
      uint8_t u_arg, uint8_t v_arg, uint32_t color, uint32_t clut_offset) \
{ \
   uint8_t  u = 0, v = 0; \
   const int32_t r          = color & 0xFF; \
   const int32_t g          = (color >> 8) & 0xFF; \
   const int32_t b          = (color >> 16) & 0xFF; \
   const uint16_t fill_color = 0x8000 | ((r >> 3) << 0) | ((g >> 3) << 5) | ((b >> 3) << 10); \
   int32_t v_inc            = 1; \
   int32_t u_inc            = 1; \
   int32_t x_start          = x_arg; \
   int32_t x_bound          = x_arg + w; \
   int32_t y_start          = y_arg; \
   int32_t y_bound          = y_arg + h; \
   int32_t  y; \
   /* see SPR_ODD_TEXEL */ \
   const bool odd = (T_LIT) && !(FX_LIT) && (u_arg & 1); \
   /*printf("[GPU] Sprite: x=%d, y=%d, w=%d, h=%d\n", x_arg, y_arg, w, h);*/ \
   if (T_LIT) \
   { \
      u = u_arg; \
      v = v_arg; \
      /* if(FlipX || FlipY || (u & 1) || (v & 1) || ((TexMode_TA == 0) && ((u & 3) || (v & 3)))) */ \
      /*    fprintf(stderr, "Flippy: %d %d 0x%02x 0x%02x\n", FX_LIT, FY_LIT, u, v); */ \
      if (FX_LIT) \
      { \
         u_inc = -1; \
         u |= 1; \
      } \
      if (FY_LIT) \
         v_inc = -1; \
   } \
   if (x_start < gpu->ClipX0) \
   { \
      if (T_LIT) \
         u += (gpu->ClipX0 - x_start) * u_inc; \
      x_start = gpu->ClipX0; \
   } \
   if (y_start < gpu->ClipY0) \
   { \
      if (T_LIT) \
         v += (gpu->ClipY0 - y_start) * v_inc; \
      y_start = gpu->ClipY0; \
   } \
   if (x_bound > (gpu->ClipX1 + 1)) \
      x_bound = gpu->ClipX1 + 1; \
   if (y_bound > (gpu->ClipY1 + 1)) \
      y_bound = gpu->ClipY1 + 1; \
   /* HeightMode && !dfe && ((y & 1) == ((DisplayFB_YStart + !field_atvs) & 1)) && !DisplayOff */ \
   /* printf("%d:%d, %d, %d ---- heightmode=%d displayfb_ystart=%d field_atvs=%d displayoff=%d\n", w, h, scanline, dfe, HeightMode, DisplayFB_YStart, field_atvs, DisplayOff); */ \
   for (y = y_start; MDFN_LIKELY(y < y_bound); y++) \
   { \
      uint8_t u_r = 0; \
      int32_t x; \
      if (T_LIT) \
         u_r = u; \
      if (!LineSkipTest(gpu, y) && (!(TRACK_LIT) || gpu_band_row(gpu, y))) \
      { \
         if (y_bound > y_start && x_bound > x_start \
               && !DfeWouldSkip(gpu, y)) \
         { \
            /* Note(TODO): From tests on a PS1, even a 0-width sprite */ \
            /* takes up time to "draw" proportional to its height. */ \
            int32_t suck_time = /* 8 + */ (x_bound - x_start); \
            if (((BM_VAL) >= 0) || (ME_LIT)) \
               suck_time += (((x_bound + 1) & ~1) - (x_start & ~1)) >> 1; \
            gpu->DrawTimeAvail -= suck_time; \
         } \
         x = x_start; \
         /* Native-res flat-fill fast path.  Textured sprites and any \
          * upscale stay scalar; the run is within [ClipX0,ClipX1] so \
          * it never crosses the x==1024 VRAM wrap. */ \
         if (!(T_LIT) && gpu->upscale_factor == 1) \
         { \
            int _vn = DrawSpriteFillVec(gpu, x_start, y, x_bound - x_start, \
                  fill_color, (BM_VAL), (ME_LIT)); \
            x = x_start + _vn; \
         } \
         if ((T_LIT) && x_bound > x_start && gpu_reads_itself(gpu, y, \
                  x_start, x_bound - x_start, (MO_LIT))) \
         { \
            DrawSpriteRowHeld(gpu, x_start, y, x_bound - x_start, u, u_inc, \
                  v, odd, (x_start - x_arg) & 1, color, (TM_LIT), (MO_LIT), \
                  (BM_VAL), (ME_LIT), (TRACK_LIT)); \
            x = x_bound; \
         } \
         for (; MDFN_LIKELY(x < x_bound); x++) \
         { \
            if (T_LIT) \
            { \
               uint16_t fbw; \
               if (odd && ((x - x_arg) & 1)) \
                  SPR_ODD_TEXEL(fbw, gpu, (uint8_t)(u_r - 1), v, MO_LIT, TRACK_LIT); \
               else \
                  fbw = GPU_GETTEXEL(MO_LIT, TRACK_LIT)(gpu, u_r, v); \
               if (fbw) \
               { \
                  if (TM_LIT) \
                  { \
                     uint8_t *dither_offset = &gpu->DitherLUT[2][0][3]; \
                     fbw = ModTexel(dither_offset, fbw, r, g, b); \
                  } \
                  PlotNativePixel_##BM_TAG##_ME##ME_LIT##_T1(gpu, x, y, fbw); \
               } \
            } \
            else \
               PlotNativePixel_##BM_TAG##_ME##ME_LIT##_T0(gpu, x, y, fill_color); \
            if (T_LIT) \
               u_r += u_inc; \
         } \
      } \
      if (T_LIT) \
         v += v_inc; \
   } \
}

/* DRAWSPRITE_T0_BMGROUP and DRAWSPRITE_T1_BMGROUP emit the 10
 * (BlendMode * MaskEval) specs for the given outer parameters,
 * keeping the explicit-instantiation list short.  Together they
 * produce all 250 unique-by-parameter DrawSprite specialisations
 * the dispatch table may reach.  For T0 each of the 4 FX/FY
 * combinations references the same body (FX/FY are only consulted
 * inside `if (T_LIT)` which is dead code), but each named
 * specialisation must exist so the SpriteFlip switch in
 * Command_DrawSprite has a callable target. */

/* A row of a sprite that starts at an odd texel, through the timing tags:
 * the texels DrawSprite reads, x of them past its first column */
#define DEFINE_TimingOdd(MO_LIT) \
static void TimingOdd_TM##MO_LIT(PS_GPU *gpu, uint8_t u, uint8_t v, \
      int32_t x, int32_t w) \
{ \
   for (; w > 0; w--, x++, u++) \
   { \
      if (x & 1) \
         SPR_ODD_READ(gpu, (uint8_t)(u - 1), MO_LIT, \
               TimingTexel_TM##MO_LIT(gpu, (uint8_t)(u - 1), v)); \
      else \
         TimingTexel_TM##MO_LIT(gpu, u, v); \
   } \
}
DEFINE_TimingOdd(0)
DEFINE_TimingOdd(1)
DEFINE_TimingOdd(2)

/* What DrawSprite charges DrawTimeAvail, drawing nothing: the same rows,
 * clipping and line skipping, and for a textured sprite the same texels
 * through the native timing tags.  The emulation thread's half of a sprite
 * while the GPU thread draws it; inline at an upscale, the texels alone
 * (rows false), which DrawSprite charges at 1x through the texture cache
 * it draws from.  mo is the texture mode, -1 untextured. */
static void SpriteTiming(PS_GPU *gpu, int32_t x_arg, int32_t y_arg,
      int32_t w, int32_t h, uint8_t u_arg, uint8_t v_arg, int mo,
      bool blend_or_mask, bool rows)
{
   uint8_t u       = u_arg, v = v_arg;
   int32_t u_inc   = 1, v_inc = 1;
   int32_t x_start = x_arg, x_bound = x_arg + w;
   int32_t y_start = y_arg, y_bound = y_arg + h;
   int32_t y;
   /* see SPR_ODD_TEXEL */
   const bool odd  = mo >= 0 && (u_arg & 1) && !(gpu->SpriteFlip & 0x1000);

   if (mo >= 0)
   {
      if (gpu->SpriteFlip & 0x1000)
      {
         u_inc = -1;
         u    |= 1;
      }
      if (gpu->SpriteFlip & 0x2000)
         v_inc = -1;
   }
   if (x_start < gpu->ClipX0)
   {
      if (mo >= 0)
         u += (gpu->ClipX0 - x_start) * u_inc;
      x_start = gpu->ClipX0;
   }
   if (y_start < gpu->ClipY0)
   {
      if (mo >= 0)
         v += (gpu->ClipY0 - y_start) * v_inc;
      y_start = gpu->ClipY0;
   }
   if (x_bound > (gpu->ClipX1 + 1))
      x_bound = gpu->ClipX1 + 1;
   if (y_bound > (gpu->ClipY1 + 1))
      y_bound = gpu->ClipY1 + 1;

   for (y = y_start; y < y_bound; y++)
   {
      if (!LineSkipTest(gpu, y))
      {
         if (rows && x_bound > x_start && !DfeWouldSkip(gpu, y))
         {
            int32_t suck_time = x_bound - x_start;
            if (blend_or_mask)
               suck_time += (((x_bound + 1) & ~1) - (x_start & ~1)) >> 1;
            gpu->DrawTimeAvail -= suck_time;
         }
         if (odd && x_bound > x_start)
         {
            const int32_t past = x_start - x_arg, n = x_bound - x_start;
            switch (mo)
            {
               case 0:  TimingOdd_TM0(gpu, u, v, past, n); break;
               case 1:  TimingOdd_TM1(gpu, u, v, past, n); break;
               default: TimingOdd_TM2(gpu, u, v, past, n); break;
            }
         }
         else if (mo >= 0 && x_bound > x_start)
         {
            /* u steps by u_inc in the top byte, wrapping as a uint8_t */
            const uint32_t uf  = (uint32_t)u << 24;
            const uint32_t vf  = (uint32_t)v << 24;
            const uint32_t duf = (uint32_t)u_inc << 24;
            switch (mo)
            {
               case 0:  TimingSpan_TM0(gpu, uf, vf, duf, 0, x_bound - x_start); break;
               case 1:  TimingSpan_TM1(gpu, uf, vf, duf, 0, x_bound - x_start); break;
               default: TimingSpan_TM2(gpu, uf, vf, duf, 0, x_bound - x_start); break;
            }
         }
      }
      if (mo >= 0)
         v += v_inc;
   }
}

#define DRAWSPRITE_T0_BMGROUP(FX, FY) \
   DEFINE_DrawSprite(T0_BMopaque_TM0_MO0_ME0_FX##FX##_FY##FY, 0, -1, BMopaque, 0, 0, 0, FX, FY) \
   DEFINE_DrawSprite(T0_BMopaque_TM0_MO0_ME1_FX##FX##_FY##FY, 0, -1, BMopaque, 0, 0, 1, FX, FY) \
   DEFINE_DrawSprite(T0_BMavg_TM0_MO0_ME0_FX##FX##_FY##FY,    0,  0, BMavg,    0, 0, 0, FX, FY) \
   DEFINE_DrawSprite(T0_BMavg_TM0_MO0_ME1_FX##FX##_FY##FY,    0,  0, BMavg,    0, 0, 1, FX, FY) \
   DEFINE_DrawSprite(T0_BMadd_TM0_MO0_ME0_FX##FX##_FY##FY,    0,  1, BMadd,    0, 0, 0, FX, FY) \
   DEFINE_DrawSprite(T0_BMadd_TM0_MO0_ME1_FX##FX##_FY##FY,    0,  1, BMadd,    0, 0, 1, FX, FY) \
   DEFINE_DrawSprite(T0_BMsub_TM0_MO0_ME0_FX##FX##_FY##FY,    0,  2, BMsub,    0, 0, 0, FX, FY) \
   DEFINE_DrawSprite(T0_BMsub_TM0_MO0_ME1_FX##FX##_FY##FY,    0,  2, BMsub,    0, 0, 1, FX, FY) \
   DEFINE_DrawSprite(T0_BMaddq_TM0_MO0_ME0_FX##FX##_FY##FY,   0,  3, BMaddq,   0, 0, 0, FX, FY) \
   DEFINE_DrawSprite(T0_BMaddq_TM0_MO0_ME1_FX##FX##_FY##FY,   0,  3, BMaddq,   0, 0, 1, FX, FY)

#define DRAWSPRITE_T1_BMGROUP(TM, MO, FX, FY) \
   DEFINE_DrawSprite(T1_BMopaque_TM##TM##_MO##MO##_ME0_FX##FX##_FY##FY, 1, -1, BMopaque, TM, MO, 0, FX, FY) \
   DEFINE_DrawSprite(T1_BMopaque_TM##TM##_MO##MO##_ME1_FX##FX##_FY##FY, 1, -1, BMopaque, TM, MO, 1, FX, FY) \
   DEFINE_DrawSprite(T1_BMavg_TM##TM##_MO##MO##_ME0_FX##FX##_FY##FY,    1,  0, BMavg,    TM, MO, 0, FX, FY) \
   DEFINE_DrawSprite(T1_BMavg_TM##TM##_MO##MO##_ME1_FX##FX##_FY##FY,    1,  0, BMavg,    TM, MO, 1, FX, FY) \
   DEFINE_DrawSprite(T1_BMadd_TM##TM##_MO##MO##_ME0_FX##FX##_FY##FY,    1,  1, BMadd,    TM, MO, 0, FX, FY) \
   DEFINE_DrawSprite(T1_BMadd_TM##TM##_MO##MO##_ME1_FX##FX##_FY##FY,    1,  1, BMadd,    TM, MO, 1, FX, FY) \
   DEFINE_DrawSprite(T1_BMsub_TM##TM##_MO##MO##_ME0_FX##FX##_FY##FY,    1,  2, BMsub,    TM, MO, 0, FX, FY) \
   DEFINE_DrawSprite(T1_BMsub_TM##TM##_MO##MO##_ME1_FX##FX##_FY##FY,    1,  2, BMsub,    TM, MO, 1, FX, FY) \
   DEFINE_DrawSprite(T1_BMaddq_TM##TM##_MO##MO##_ME0_FX##FX##_FY##FY,   1,  3, BMaddq,   TM, MO, 0, FX, FY) \
   DEFINE_DrawSprite(T1_BMaddq_TM##TM##_MO##MO##_ME1_FX##FX##_FY##FY,   1,  3, BMaddq,   TM, MO, 1, FX, FY)

GPU_DRAW_SLICE_1(DRAWSPRITE_T0_BMGROUP(0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T0_BMGROUP(0, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T0_BMGROUP(1, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T0_BMGROUP(1, 1))

GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 0, 0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 0, 0, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 0, 1, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 0, 1, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 1, 0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 1, 0, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 1, 1, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 1, 1, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 2, 0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 2, 0, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 2, 1, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_T1_BMGROUP(0, 2, 1, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 0, 0, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 0, 0, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 0, 1, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 0, 1, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 1, 0, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 1, 0, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 1, 1, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 1, 1, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 2, 0, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 2, 0, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 2, 1, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_T1_BMGROUP(1, 2, 1, 1))

/* The commands are gpu.c's */
#ifndef GPU_DRAW_PART

/*
 * Command_DrawSprite - top-level GP0 sprite command handler.
 *
 * Parses the GP0 command buffer for position, dimensions, colour,
 * and texture coords, then dispatches to the appropriate DrawSprite
 * specialisation based on the runtime SpriteFlip register
 * (GP0(0xE1) bits 12-13).
 *
 * Macro parameters:
 *   SUFFIX        - mangled-name suffix (see naming scheme below)
 *   S_LIT         - sprite size class (see SPR_HELPER family in
 *                   gpu_common.h):
 *                     0 = variable, w/h come from extra GP0 word
 *                     1 = 1x1
 *                     2 = 8x8
 *                     3 = 16x16
 *   T_LIT         - 1 if sprite samples from texture page
 *   BM_VAL        - integer literal blend mode (-1 / 0..3)
 *   BM_TAG        - matching blend tag (BMopaque / BMavg / ...)
 *   TM_LIT        - texel-colour modulation flag (forced 0 when
 *                   not textured)
 *   MO_LIT        - 4 / 8 / 15bpp texture format (0 / 1 / 2)
 *   ME_LIT        - mask-bit gate
 *
 * The runtime switch on `gpu->SpriteFlip & 0x3000` selects one
 * of four DrawSprite specialisations (FlipX x FlipY). The
 * surrounding `if (!TM_LIT || color == 0x808080)` handles the
 * "neutral colour" optimisation: when the requested vertex
 * colour is exactly mid-grey, the texel-colour modulation
 * collapses to identity, so we route to the cheaper
 * TexMult=0 specialisation. Compiles to a single arm when
 * TM_LIT is 0 (always picks TM=0 path).
 *
 * Reached from the GP0 dispatch via Commands[0x60..0x7F].
 */

/* A sprite's texture coordinates for the hardware renderers: at its edges,
 * and the first and last texel it shows. */
typedef struct
{
   uint16_t u[2], v[2];
   uint16_t u_min, u_max, v_min, v_max;
   uint32_t bias;   /* what u[] and v[] have on top, as for a polygon */
} sprite_uv;

static INLINE void SpriteAxisUV(uint16_t *edge, uint16_t *first,
      uint16_t *last, int32_t t, int32_t size, bool flip, int32_t bias)
{
   if (!flip)
   {
      edge[0] = t;
      edge[1] = t + size;
      *first  = t;
      *last   = t + size - 1; /* sampling should not quite reach the edge */
      return;
   }
   /* Counts down, and round from 0 to 255: no lower than 0 here. Between
    * the edges the renderers round down, which is a texel on when counting
    * down, but for where they take the pixel's corner. */
   while (t < size)
      t   += 256;
   edge[0] = t + bias;
   edge[1] = t + bias - size;
   *first  = t - size + 1;
   *last   = t;
}

static INLINE void SpriteUV(sprite_uv *uv, uint8_t u, uint8_t v,
      int32_t w, int32_t h, uint32_t flip)
{
   const bool    flip_u = (flip & 0x1000) != 0;
   const bool    flip_v = (flip & 0x2000) != 0;
   const int32_t bias   = !rhi_intf_on_console_grid();
   SpriteAxisUV(uv->u, &uv->u_min, &uv->u_max, flip_u ? u | 1 : u, w,
         flip_u, bias);
   SpriteAxisUV(uv->v, &uv->v_min, &uv->v_max, v, h, flip_v, bias);
   uv->bias = (flip_u ? bias : 0) | ((uint32_t)(flip_v ? bias : 0) << 16);
}

/* The optional rhi_intf_push_quad() backend hook is factored out
 * since it conditionally compiles based on backend availability.
 *
 * The hook does the (clut_x, clut_y) bit-extraction itself rather
 * than taking them as args; this keeps the variables out of the
 * caller entirely so the empty-hook build (no GL/GLES/Vulkan) does
 * not declare two locals just to drop them. */
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
#define GPU_SPR_RHI_PUSH_HOOK(gpu, x, y, w, h, u, v, color, clut, T_LIT, TM_LIT, MO_LIT, BM_VAL, ME_LIT) \
   do { \
      enum blending_modes blend_mode = BLEND_MODE_AVERAGE; \
      if (T_LIT) \
      { \
         if (TM_LIT) \
            blend_mode = BLEND_MODE_SUBTRACT; \
         else \
            blend_mode = BLEND_MODE_ADD; \
      } \
      if (GPU_ON_EMU_THREAD(gpu) \
            && (rhi_intf_is_type() == RHI_OPENGL || rhi_intf_is_type() == RHI_VULKAN)) \
      { \
         sprite_uv uv; \
         SpriteUV(&uv, (u), (v), (w), (h), (T_LIT) ? (gpu)->SpriteFlip : 0); \
         rhi_intf_push_quad(  (x),                    /* p0x */ \
                              (y),                    /* p0y */ \
                              1, \
                              (x) + (w),              /* p1x */ \
                              (y),                    /* p1y */ \
                              1, \
                              (x),                    /* p2x */ \
                              (y) + (h),              /* p2y */ \
                              1, \
                              (x) + (w),              /* p3x */ \
                              (y) + (h),              /* p3y */ \
                              1, \
                              (color), (color), (color), (color), \
                              /* Sprites keep architectural colour: their
                               * colour is the flat command word, and the
                               * GTE lighting the precise path recovers
                               * lives in gouraud polygons. */ \
                              NULL, \
                              uv.u[0],     uv.v[0], \
                              uv.u[1],     uv.v[0], \
                              uv.u[0],     uv.v[1], \
                              uv.u[1],     uv.v[1], \
                              uv.u_min,    uv.v_min, \
                              uv.u_max,    uv.v_max, \
                              (gpu)->TexPageX, \
                              (gpu)->TexPageY, \
                              (uint16_t)((clut) & (0x3f << 4)), \
                              (uint16_t)(((clut) >> 10) & 0x1ff), \
                              blend_mode, \
                              2 - (MO_LIT), \
                              DitherEnabled(gpu), \
                              (BM_VAL), \
                              (ME_LIT), \
                              (gpu)->MaskSetOR != 0, \
                              true, true, uv.bias); \
      } \
   } while (0)
#else
#define GPU_SPR_RHI_PUSH_HOOK(gpu, x, y, w, h, u, v, color, clut, T_LIT, TM_LIT, MO_LIT, BM_VAL, ME_LIT) ((void)0)
#endif

/* A piece of a textured sprite to the hardware renderer */
static NO_INLINE void sprite_piece(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, int32_t h, uint8_t u, uint8_t v, uint32_t color,
      uint32_t clut, int spr_tm, int spr_mo, int spr_bm, int spr_me)
{
   GPU_SPR_RHI_PUSH_HOOK(gpu, x, y, w, h, u, v, color, clut, 1, spr_tm, spr_mo, spr_bm, spr_me);
}

/* A sprite that starts at an odd texel to the hardware renderer, in runs of
 * texels one after the other (gpu_sprite_odd_column) */
static NO_INLINE void sprite_odd_start(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, int32_t h, uint8_t u, uint8_t v, uint32_t color,
      uint32_t clut, int spr_tm, int spr_mo, int spr_bm, int spr_me)
{
   const unsigned line = 16u >> spr_mo;
   int32_t from = 0, i;
   unsigned first = gpu_sprite_odd_column(gpu, u, 0, line), last = first;
   if (gpu->tww)
      rhi_intf_set_tex_window(0, gpu->twh, 0, gpu->twy);
   for (i = 1; i <= w; i++)
   {
      const unsigned next = i < w ? gpu_sprite_odd_column(gpu, u, i, line) : 0;
      if (i < w && next == last + 1)
      {
         last = next;
         continue;
      }
      sprite_piece(gpu, x + from, y, i - from, h, (uint8_t)first, v, color,
            clut, spr_tm, spr_mo, spr_bm, spr_me);
      from  = i;
      first = last = next;
   }
   if (gpu->tww)
      rhi_intf_set_tex_window(gpu->tww, gpu->twh, gpu->twx, gpu->twy);
}

/* A sprite routine (DrawSprite_*) */
typedef void (*gpu_draw_sprite_fn)(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, int32_t h, uint8_t u, uint8_t v, uint32_t color,
      uint32_t clut);
#define SPR_FN(TK, n)  SPR_FN_##TK(n)
#define SPR_FN_0(n)    n
#define SPR_FN_1(n)    n##_tk
/* The sprite routines of a drawing mode by flip, then raw or modulated:
 * a mode without modulation has its raw routine in both places */
#define SPR_PAIR_TM0(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, F) \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT##_##F), \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT##_##F)
#define SPR_PAIR_TM1(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, F) \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT##_##F), \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM1_MO##MO_LIT##_ME##ME_LIT##_##F)
#define SPR_TABLE_(TK, T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   SPR_PAIR_TM##TM_LIT(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, FX0_FY0), \
   SPR_PAIR_TM##TM_LIT(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, FX1_FY0), \
   SPR_PAIR_TM##TM_LIT(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, FX0_FY1), \
   SPR_PAIR_TM##TM_LIT(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT, FX1_FY1)
#ifdef GPU_HAVE_THREAD
#define SPR_TABLE(T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   { SPR_TABLE_(0, T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT), \
     SPR_TABLE_(1, T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) }
#else
#define SPR_TABLE(T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   { SPR_TABLE_(0, T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT), \
     NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }
#endif

/* The handler's body, once per size and texturing: the blend mode,
 * texture modulation, texture depth and mask test only pick the sprite
 * routine and are passed on, so they are arguments, with the mode's
 * routines (SPR_TABLE: 8 by flip and modulation, then their tracked
 * variants). */
#define DEFINE_Command_DrawSprite_body(S_LIT, T_LIT) \
static NO_INLINE void Command_DrawSprite_S##S_LIT##_T##T_LIT(PS_GPU *gpu, \
      const uint32_t *cb, const int spr_bm, const int spr_tm, \
      const int spr_mo, const int spr_me, const gpu_draw_sprite_fn *spr_draw) \
{ \
   int32_t x, y; \
   int32_t w, h; \
   uint8_t  u    = 0, v = 0; \
   uint32_t color = 0; \
   uint32_t clut  = 0; \
   gpu->DrawTimeAvail -= 16;                /* FIXME, correct time. */ \
   color = *cb & 0x00FFFFFF; \
   cb++; \
   x = sign_x_to_s32(11, (*cb & 0xFFFF)); \
   y = sign_x_to_s32(11, (*cb >> 16)); \
   cb++; \
   if (T_LIT) \
   { \
      u    = *cb & 0xFF; \
      v    = (*cb >> 8) & 0xFF; \
      clut = ((*cb >> 16) & 0xFFFF) << 4; \
      if (spr_mo == 0) \
         Update_CLUT_Cache_TM0(gpu, (*cb >> 16) & 0xFFFF); \
      else if (spr_mo == 1) \
         Update_CLUT_Cache_TM1(gpu, (*cb >> 16) & 0xFFFF); \
      else \
         Update_CLUT_Cache_TM2(gpu, (*cb >> 16) & 0xFFFF); \
      cb++; \
   } \
   switch (S_LIT) \
   { \
      default: \
      case 0:  w = (*cb & 0x3FF); h = (*cb >> 16) & 0x1FF; cb++; break; \
      case 1:  w = 1;             h = 1;                          break; \
      case 2:  w = 8;             h = 8;                          break; \
      case 3:  w = 16;            h = 16;                         break; \
   } \
   x = sign_x_to_s32(11, x + gpu->OffsX); \
   y = sign_x_to_s32(11, y + gpu->OffsY); \
   if ((T_LIT) && (u & 1) && w && !(gpu->SpriteFlip & 0x1000) \
         && GPU_ON_EMU_THREAD(gpu) \
         && rhi_intf_repeats_texels(spr_bm >= 0 || spr_me)) \
      sprite_odd_start(gpu, x, y, w, h, u, v, color, clut, spr_tm, spr_mo, spr_bm, spr_me); \
   else \
      GPU_SPR_RHI_PUSH_HOOK(gpu, x, y, w, h, u, v, color, clut, T_LIT, spr_tm, spr_mo, spr_bm, spr_me); \
   /* Timing without drawing: on the emulation thread for the GPU thread, \
    * and without a software renderer, where nothing draws */ \
   if (gpu->role == GPU_ROLE_FRONT || !GPU_HAS_SW(gpu)) \
   { \
      if (GPU_FP(gpu)) \
         gpu_fp_write(gpu, x, y, x + w - 1, y + h - 1, true); \
      SpriteTiming(gpu, x, y, w, h, u, v, (T_LIT) ? (spr_mo) : -1, \
            ((spr_bm) >= 0) || (spr_me), true); \
      return; \
   } \
   if ((T_LIT) && GPU_RASTER_WALKS(gpu)) \
      SpriteTiming(gpu, x, y, w, h, u, v, (spr_mo), false, false); \
   /* flipped in x and y, the modulated texture's mid-grey shortcut, and \
    * for a lane drawing bands the variant that stamps its rows and \
    * texture cache reads */ \
   { \
      const unsigned flip = (gpu->SpriteFlip >> 12) & 3; \
      const unsigned mod  = (spr_tm && color != 0x808080) ? 1 : 0; \
      if (gpu->tc_track && spr_draw[8]) \
      { \
         gpu->tc_draw += 0x10000; \
         gpu->tc_row   = 0; \
         spr_draw[8 + flip * 2 + mod](gpu, x, y, w, h, u, v, color, clut); \
      } \
      else \
         spr_draw[flip * 2 + mod](gpu, x, y, w, h, u, v, color, clut); \
   } \
}

#define DEFINE_Command_DrawSprite(SUFFIX, S_LIT, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
static void Command_DrawSprite_##SUFFIX(PS_GPU *gpu, const uint32_t *cb) \
{ \
   static const gpu_draw_sprite_fn spr_draw[16] = \
      SPR_TABLE(T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT); \
   Command_DrawSprite_S##S_LIT##_T##T_LIT(gpu, cb, BM_VAL, TM_LIT, MO_LIT, \
         ME_LIT, spr_draw); \
}

DEFINE_Command_DrawSprite_body(0, 0)
DEFINE_Command_DrawSprite_body(0, 1)
DEFINE_Command_DrawSprite_body(1, 0)
DEFINE_Command_DrawSprite_body(1, 1)
DEFINE_Command_DrawSprite_body(2, 0)
DEFINE_Command_DrawSprite_body(2, 1)
DEFINE_Command_DrawSprite_body(3, 0)
DEFINE_Command_DrawSprite_body(3, 1)

/* CMD_DRAWSPRITE_T0_BMGROUP and CMD_DRAWSPRITE_T1_BMGROUP emit the
 * 10 (BlendMode * MaskEval) specs for given outer parameters.
 * S is the numeric raw_size literal (0..3); the tag fragment in the
 * mangled name is S##S. */

#define CMD_DRAWSPRITE_T0_BMGROUP(RAW) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMopaque_TM0_MO0_ME0, RAW, 0, -1, BMopaque, 0, 0, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMopaque_TM0_MO0_ME1, RAW, 0, -1, BMopaque, 0, 0, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMavg_TM0_MO0_ME0,    RAW, 0,  0, BMavg,    0, 0, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMavg_TM0_MO0_ME1,    RAW, 0,  0, BMavg,    0, 0, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMadd_TM0_MO0_ME0,    RAW, 0,  1, BMadd,    0, 0, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMadd_TM0_MO0_ME1,    RAW, 0,  1, BMadd,    0, 0, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMsub_TM0_MO0_ME0,    RAW, 0,  2, BMsub,    0, 0, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMsub_TM0_MO0_ME1,    RAW, 0,  2, BMsub,    0, 0, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMaddq_TM0_MO0_ME0,   RAW, 0,  3, BMaddq,   0, 0, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T0_BMaddq_TM0_MO0_ME1,   RAW, 0,  3, BMaddq,   0, 0, 1)

#define CMD_DRAWSPRITE_T1_BMGROUP(RAW, TM, MO) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMopaque_TM##TM##_MO##MO##_ME0, RAW, 1, -1, BMopaque, TM, MO, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMopaque_TM##TM##_MO##MO##_ME1, RAW, 1, -1, BMopaque, TM, MO, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMavg_TM##TM##_MO##MO##_ME0,    RAW, 1,  0, BMavg,    TM, MO, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMavg_TM##TM##_MO##MO##_ME1,    RAW, 1,  0, BMavg,    TM, MO, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMadd_TM##TM##_MO##MO##_ME0,    RAW, 1,  1, BMadd,    TM, MO, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMadd_TM##TM##_MO##MO##_ME1,    RAW, 1,  1, BMadd,    TM, MO, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMsub_TM##TM##_MO##MO##_ME0,    RAW, 1,  2, BMsub,    TM, MO, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMsub_TM##TM##_MO##MO##_ME1,    RAW, 1,  2, BMsub,    TM, MO, 1) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMaddq_TM##TM##_MO##MO##_ME0,   RAW, 1,  3, BMaddq,   TM, MO, 0) \
   DEFINE_Command_DrawSprite(S##RAW##_T1_BMaddq_TM##TM##_MO##MO##_ME1,   RAW, 1,  3, BMaddq,   TM, MO, 1)

/* Emit all 280 Command_DrawSprite specialisations: 4 raw_size *
 * (10 non-textured + 60 textured) = 4 * 70 = 280. */

CMD_DRAWSPRITE_T0_BMGROUP(0)
CMD_DRAWSPRITE_T1_BMGROUP(0, 0, 0)
CMD_DRAWSPRITE_T1_BMGROUP(0, 0, 1)
CMD_DRAWSPRITE_T1_BMGROUP(0, 0, 2)
CMD_DRAWSPRITE_T1_BMGROUP(0, 1, 0)
CMD_DRAWSPRITE_T1_BMGROUP(0, 1, 1)
CMD_DRAWSPRITE_T1_BMGROUP(0, 1, 2)

CMD_DRAWSPRITE_T0_BMGROUP(1)
CMD_DRAWSPRITE_T1_BMGROUP(1, 0, 0)
CMD_DRAWSPRITE_T1_BMGROUP(1, 0, 1)
CMD_DRAWSPRITE_T1_BMGROUP(1, 0, 2)
CMD_DRAWSPRITE_T1_BMGROUP(1, 1, 0)
CMD_DRAWSPRITE_T1_BMGROUP(1, 1, 1)
CMD_DRAWSPRITE_T1_BMGROUP(1, 1, 2)

CMD_DRAWSPRITE_T0_BMGROUP(2)
CMD_DRAWSPRITE_T1_BMGROUP(2, 0, 0)
CMD_DRAWSPRITE_T1_BMGROUP(2, 0, 1)
CMD_DRAWSPRITE_T1_BMGROUP(2, 0, 2)
CMD_DRAWSPRITE_T1_BMGROUP(2, 1, 0)
CMD_DRAWSPRITE_T1_BMGROUP(2, 1, 1)
CMD_DRAWSPRITE_T1_BMGROUP(2, 1, 2)

CMD_DRAWSPRITE_T0_BMGROUP(3)
CMD_DRAWSPRITE_T1_BMGROUP(3, 0, 0)
CMD_DRAWSPRITE_T1_BMGROUP(3, 0, 1)
CMD_DRAWSPRITE_T1_BMGROUP(3, 0, 2)
CMD_DRAWSPRITE_T1_BMGROUP(3, 1, 0)
CMD_DRAWSPRITE_T1_BMGROUP(3, 1, 1)
CMD_DRAWSPRITE_T1_BMGROUP(3, 1, 2)
#endif /* GPU_DRAW_PART */
