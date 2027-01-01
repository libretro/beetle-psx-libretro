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
 *
 * The texture is flipped in x and y by GP0(0xE1) bits 12 and 13
 * (SpriteFlip).
 *
 * The clipping math (ClipX0/ClipY0/ClipX1/ClipY1) handles
 * partial-offscreen sprites; texture coords are advanced into
 * the clipped region before drawing begins so the visible part
 * samples the right texels.
 */

/* A row of a flat sprite at the console's resolution: how much of it is
 * drawn here. fill_color has bit 15 set. */
GPU_SPAN_INLINE int sprite_fill_row(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, uint16_t fill_color, const int BM_VAL, const int ME_LIT)
{
   if (w <= 0)
      return 0;
   if (BM_VAL < 0 && !ME_LIT)
      gpu_fill_span(GPU_NATIVE_ROW(gpu, y, x, w) + x, w,
            (fill_color & 0x7FFF) | gpu->MaskSetOR);
   else
#if defined(__SSE2__) || defined(GPU_HAVE_NEON)
      gpu_flat_row(gpu, GPU_NATIVE_ROW(gpu, y, x, w), x, w, fill_color,
            BM_VAL, ME_LIT);
#else
      return 0;
#endif
   return w;
}

/* With the band lanes built, each with the variant they draw with (_tk).
 * A sprite routine is one of the drawing routines (gpu_raster.h: compiled
 * in its gpu_draw_<n>.c, declared in gpu.c). */
#define GPU_SPR_PROTO(SUFFIX) \
   GPU_DRAW_LOCAL void DrawSprite_##SUFFIX(PS_GPU *gpu, int32_t x_arg, int32_t y_arg, \
         int32_t w, int32_t h, uint8_t u_arg, uint8_t v_arg, uint32_t color, \
         uint32_t clut_offset);
#ifdef GPU_DRAW_PART
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0) \
   DEFINE_DrawSpriteX(SUFFIX##_tk, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 1)
#else
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0)
#endif
#else
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   GPU_SPR_PROTO(SUFFIX) GPU_SPR_PROTO(SUFFIX##_tk)
#else
#define DEFINE_DrawSprite(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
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

/* The texels of a textured sprite's row by the lines of the texture cache
 * they are in, which are the same ones in every row: after 256 columns they
 * come again, so a longer row is taken 256 at a time. */
#define SPR_COLUMNS 256
#define SPR_ALONG 1   /* its texels are read one after the other, at 1x */
typedef struct
{
   int      n;                       /* columns */
   int      lines;                   /* changes of the line */
   uint16_t line[SPR_COLUMNS];       /* the line's place in a row of VRAM, a
                                      * multiple of 4, and SPR_ALONG */
   uint16_t first[SPR_COLUMNS + 1];  /* the first column in it, and the end */
   uint8_t  texel[SPR_COLUMNS + 16]; /* which of the line's texels (and
                                      * what is read past the last) */
} sprite_columns;

/* n columns: the first drawn has texture coordinate u and is past columns
 * to the right of the sprite's own first */
static void sprite_columns_set(const PS_GPU *gpu, sprite_columns *cols,
      uint8_t u, int32_t u_inc, bool odd, int32_t past, int32_t n,
      const int mo)
{
   const uint32_t in_line = (16u >> mo) - 1;
   uint32_t prev          = ~0u;
   int32_t  i;
   if (n > SPR_COLUMNS)
      n = SPR_COLUMNS;
   cols->n     = n;
   cols->lines = 0;
   for (i = 0; i < n; i++, u += u_inc)
   {
      uint32_t at, line;
      if (odd && ((past + i) & 1))   /* see SPR_ODD_TEXEL */
      {
         at = ((uint8_t)(u - 1) & gpu->SUCV.TWX_AND) + gpu->SUCV.TWX_ADD;
         if ((at + 1) & in_line)
            at++;
      }
      else
         at = (u & gpu->SUCV.TWX_AND) + gpu->SUCV.TWX_ADD;
      line           = (at >> (2 - mo)) & 1023 & ~3u;
      cols->texel[i] = (uint8_t)(at & in_line);
      if (line == prev)
      {
         if (cols->texel[i] != cols->texel[i - 1] + 1)
            cols->line[cols->lines - 1] &= ~SPR_ALONG;
      }
      else
      {
         prev                       = line;
         cols->line[cols->lines]    = (uint16_t)(line | SPR_ALONG);
         cols->first[cols->lines++] = (uint16_t)i;
      }
   }
   cols->first[cols->lines] = (uint16_t)n;
}

#if defined(GPU_DRAW_PART) && (defined(__SSE2__) || defined(GPU_HAVE_NEON))
/* Four pixels from a general register (a fortified memcpy is a call here) */
#if defined(__SSE2__)
#define GPU_PUT_4(at, four) \
   _mm_storel_epi64((__m128i*)(at), _mm_cvtsi64_si128((int64_t)(four)))
#define GPU_PUT_8(at, low, high) \
   _mm_storeu_si128((__m128i*)(at), _mm_unpacklo_epi64( \
            _mm_cvtsi64_si128((int64_t)(low)), \
            _mm_cvtsi64_si128((int64_t)(high))))
#else
#define GPU_PUT_4(at, four) vst1_u16((at), vcreate_u16(four))
#define GPU_PUT_8(at, low, high) \
   vst1q_u16((at), vcombine_u16(vcreate_u16(low), vcreate_u16(high)))
#endif

/* The colors of the next four texels of a line, 4 or 8 bits each */
#define SPR_COLOR(word, n) \
   ((uint64_t)gpu->CLUT_Cache[((word) >> ((n) * (4 << MO_LIT))) \
      & ((1u << (4 << (MO_LIT & 1))) - 1)])
#define SPR_FOUR(word) (SPR_COLOR(word, 0) | (SPR_COLOR(word, 1) << 16) \
      | (SPR_COLOR(word, 2) << 32) | (SPR_COLOR(word, 3) << 48))

/* (At an upscale, not ALONG, a line comes from VRAM a texel at a time, and
 * reading it whole right after that is no faster.) */
/* The first n texels of a row, eight of 0 after them: what GetTexel gives
 * for each in pixel order, with its cache fills and their charges */
GPU_SPAN_INLINE void sprite_row_read(PS_GPU *gpu, const sprite_columns *cols,
      uint8_t v, int n, uint16_t *tex, const int MO_LIT, const int TRACK,
      const int ALONG)
{
   const uint32_t row   = ((v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD) << 10;
   const PS_GPU_TexCache_t *c = (const PS_GPU_TexCache_t*)gpu->last_tex_c;
   uint32_t       last  = c ? gpu->last_tex_line : ~0u;
   int            i     = 0, k;
   for (k = 0; i < n; k++)
   {
      const uint32_t line = row + (cols->line[k] & ~SPR_ALONG);
      const int      end  = cols->first[k + 1] < n ? cols->first[k + 1] : n;
      if (line != last)
      {
         c    = gpu_texel_line(gpu, line, MO_LIT, TRACK);
         last = line;
      }
#ifdef GPU_TEXELS_IN_REGS
      if (ALONG && (cols->line[k] & SPR_ALONG))
      {
         /* as they are in the line, four at a time */
         uint64_t word;
         memcpy(&word, c->Data, sizeof(word));
         word >>= (uint32_t)cols->texel[i] * (4u << MO_LIT);
         for (; end - i >= 8 && MO_LIT < 2; i += 8)
         {
            /* (stored whole, as they are read next) */
            uint64_t low = SPR_FOUR(word), high;
            word >>= 16 << MO_LIT;
            high   = SPR_FOUR(word);
            word   = (MO_LIT == 0) ? word >> 16 : 0;
            GPU_PUT_8(&tex[i], low, high);
         }
         for (; end - i >= 4; i += 4)
         {
            const uint64_t four = (MO_LIT == 2) ? word : SPR_FOUR(word);
            word = (MO_LIT == 0) ? word >> 16 : (MO_LIT == 1) ? word >> 32 : 0;
            GPU_PUT_4(&tex[i], four);
         }
         for (; i < end; i++)
         {
            tex[i] = (MO_LIT == 0) ? gpu->CLUT_Cache[word & 0xF]
               : (MO_LIT == 1) ? gpu->CLUT_Cache[word & 0xFF]
               : (uint16_t)word;
            word >>= 4 << MO_LIT;
         }
         continue;
      }
#endif
      if (MO_LIT == 0)
      {
         /* the line's 16 halves of a byte, a byte each */
         uint8_t each[16];
#if defined(__SSE2__)
         const __m128i m0F = _mm_set1_epi8(0x0F);
         const __m128i two = _mm_loadl_epi64((const __m128i*)c->Data);
         _mm_storeu_si128((__m128i*)each, _mm_unpacklo_epi8(
                  _mm_and_si128(two, m0F),
                  _mm_and_si128(_mm_srli_epi16(two, 4), m0F)));
#else
         const uint8x8_t   two = vreinterpret_u8_u16(vld1_u16(c->Data));
         const uint8x8x2_t zip = vzip_u8(vand_u8(two, vdup_n_u8(0x0F)),
               vshr_n_u8(two, 4));
         vst1q_u8(each, vcombine_u8(zip.val[0], zip.val[1]));
#endif
         for (; i < end; i++)
            tex[i] = gpu->CLUT_Cache[each[cols->texel[i]]];
      }
      else if (MO_LIT == 1)
      {
         const uint8_t *each = (const uint8_t*)c->Data;
         for (; i < end; i++)
            tex[i] = gpu->CLUT_Cache[each[cols->texel[i]]];
      }
      else
      {
         for (; i < end; i++)
            tex[i] = c->Data[cols->texel[i]];
      }
   }
   gpu->last_tex_line = last;
   gpu->last_tex_c    = (void*)c;
   for (i = 0; i < 8; i++)
      tex[n + i] = 0;
}

#ifdef GPU_TABLE_WALK
/* The same for texels of 4 bits, sixteen at a time, in any order: which of
 * the line's 16, and which of the 16 colours that is, are looked up by byte
 * shuffles (gpu_texel_walk_table) */
GPU_TABLE_TARGET static NO_INLINE void sprite_row_table(PS_GPU *gpu,
      const sprite_columns *cols, uint8_t v, int n, uint16_t *tex,
      const int track)
{
   const uint32_t row   = ((v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD) << 10;
   const PS_GPU_TexCache_t *c = (const PS_GPU_TexCache_t*)gpu->last_tex_c;
   uint32_t       last  = c ? gpu->last_tex_line : ~0u;
   int            i     = 0, k;
#if defined(__SSE2__)
   const __m128i m4      = _mm_set1_epi8(0xF);
   __m128i       clut_lo, clut_hi;
   GPU_CLUT_BYTES(gpu, clut_lo, clut_hi);
#else
   uint8x8x2_t   clut_lo, clut_hi;
   GPU_CLUT_BYTES(gpu, clut_lo, clut_hi);
#endif
   for (k = 0; i < n; k++)
   {
      const uint32_t line = row + (cols->line[k] & ~SPR_ALONG);
      const int      end  = cols->first[k + 1] < n ? cols->first[k + 1] : n;
      if (line != last)
      {
         c    = gpu_texel_line(gpu, line, 0, track);
         last = line;
      }
      {
#if defined(__SSE2__)
         __m128i each = _mm_loadl_epi64((const __m128i*)c->Data);
         each = _mm_unpacklo_epi8(_mm_and_si128(each, m4),
               _mm_and_si128(_mm_srli_epi16(each, 4), m4));
         for (; i < end; i += 16)
         {
            const __m128i at = _mm_shuffle_epi8(each,
                  _mm_loadu_si128((const __m128i*)&cols->texel[i]));
            const __m128i lo = _mm_shuffle_epi8(clut_lo, at);
            const __m128i hi = _mm_shuffle_epi8(clut_hi, at);
            _mm_storeu_si128((__m128i*)&tex[i], _mm_unpacklo_epi8(lo, hi));
            _mm_storeu_si128((__m128i*)&tex[i + 8], _mm_unpackhi_epi8(lo, hi));
         }
#else
         const uint8x8_t   two  = vld1_u8((const uint8_t*)c->Data);
         const uint8x8x2_t each = vzip_u8(vand_u8(two, vdup_n_u8(0xF)),
               vshr_n_u8(two, 4));
         for (; i < end; i += 8)
         {
            const uint8x8_t at = vtbl2_u8(each, vld1_u8(&cols->texel[i]));
            vst1q_u16(&tex[i], vorrq_u16(vmovl_u8(vtbl2_u8(clut_lo, at)),
                     vshll_n_u8(vtbl2_u8(clut_hi, at), 8)));
         }
#endif
      }
      i = end;
   }
   gpu->last_tex_line = last;
   gpu->last_tex_c    = (void*)c;
   for (i = 0; i < 8; i++)
      tex[n + i] = 0;
}
#endif

/* Native pixels of a row at an upscale, each over its whole block */
static void sprite_row_put(const PS_GPU *gpu, uint16_t *dest,
      const uint16_t *pix, const uint8_t *wrote, int n)
{
   const unsigned scale = gpu->upscale_factor;
   int i = 0;
   /* eight at a time to both rows of a block of four, those not written
    * with what is there */
   for (; scale == 2 && n - i >= 8; i += 8)
   {
      uint16_t *at    = dest + (unsigned)i * 2;
      uint16_t *under = at + gpu->vram_pitch;
#if defined(__SSE2__)
      const __m128i eight = _mm_loadu_si128((const __m128i*)&pix[i]);
      const __m128i none  = _mm_cmpeq_epi8(_mm_loadl_epi64(
               (const __m128i*)&wrote[i]), _mm_setzero_si128());
      const __m128i no    = _mm_unpacklo_epi8(none, none);
      const int     kept  = _mm_movemask_epi8(no);
      __m128i       lo    = _mm_unpacklo_epi16(eight, eight);
      __m128i       hi    = _mm_unpackhi_epi16(eight, eight);
      if (kept == 0xFFFF)
         continue;
      if (kept)
      {
         const __m128i nl = _mm_unpacklo_epi16(no, no);
         const __m128i nh = _mm_unpackhi_epi16(no, no);
         const __m128i l1 = _mm_and_si128(nl, _mm_loadu_si128((const __m128i*)under));
         const __m128i h1 = _mm_and_si128(nh, _mm_loadu_si128((const __m128i*)(under + 8)));
         const __m128i l0 = _mm_and_si128(nl, _mm_loadu_si128((const __m128i*)at));
         const __m128i h0 = _mm_and_si128(nh, _mm_loadu_si128((const __m128i*)(at + 8)));
         lo = _mm_andnot_si128(nl, lo);
         hi = _mm_andnot_si128(nh, hi);
         _mm_storeu_si128((__m128i*)under, _mm_or_si128(lo, l1));
         _mm_storeu_si128((__m128i*)(under + 8), _mm_or_si128(hi, h1));
         lo = _mm_or_si128(lo, l0);
         hi = _mm_or_si128(hi, h0);
      }
      else
      {
         _mm_storeu_si128((__m128i*)under, lo);
         _mm_storeu_si128((__m128i*)(under + 8), hi);
      }
      _mm_storeu_si128((__m128i*)at, lo);
      _mm_storeu_si128((__m128i*)(at + 8), hi);
#else
      const uint16x8_t   eight = vld1q_u16(&pix[i]);
      const uint8x8_t    w8    = vld1_u8(&wrote[i]);
      const uint16x8_t   wr    = vtstq_u16(vmovl_u8(w8), vmovl_u8(w8));
      const uint16x8x2_t two   = vzipq_u16(eight, eight);
      const uint16x8x2_t mask  = vzipq_u16(wr, wr);
      vst1q_u16(under, vbslq_u16(mask.val[0], two.val[0], vld1q_u16(under)));
      vst1q_u16(under + 8, vbslq_u16(mask.val[1], two.val[1], vld1q_u16(under + 8)));
      vst1q_u16(at, vbslq_u16(mask.val[0], two.val[0], vld1q_u16(at)));
      vst1q_u16(at + 8, vbslq_u16(mask.val[1], two.val[1], vld1q_u16(at + 8)));
#endif
   }
   /* Each colour to all the rows of its block, and no row copied to the next:
    * that reads in wide pieces what was just written in narrow ones */
   if (scale == 2)
   {
      for (; i < n; i++)
         if (wrote[i])
         {
            const uint32_t two = pix[i] * 0x10001u;
            uint16_t *at = dest + (unsigned)i * 2;
            memcpy(at, &two, sizeof(two));
            memcpy(at + gpu->vram_pitch, &two, sizeof(two));
         }
      return;
   }
   for (; i < n; i++)
   {
      uint16_t *at = dest + (unsigned)i * scale;
      unsigned  dx, dy;
#if defined(__SSE2__)
      const __m128i all = _mm_set1_epi16((short)pix[i]);
#else
      const uint16x8_t all = vdupq_n_u16(pix[i]);
#endif
      if (!wrote[i])
         continue;
      if (scale == 4)
      {
         /* two of them in a register, most often */
         if (i + 1 < n && wrote[i + 1])
         {
#if defined(__SSE2__)
            const __m128i both = _mm_unpacklo_epi64(all, _mm_set1_epi16((short)pix[i + 1]));
            for (dy = 0; dy < 4; dy++, at += gpu->vram_pitch)
               _mm_storeu_si128((__m128i*)at, both);
#else
            const uint16x8_t both = vcombine_u16(vget_low_u16(all), vdup_n_u16(pix[i + 1]));
            for (dy = 0; dy < 4; dy++, at += gpu->vram_pitch)
               vst1q_u16(at, both);
#endif
            i++;
         }
         else
            for (dy = 0; dy < 4; dy++, at += gpu->vram_pitch)
#if defined(__SSE2__)
               _mm_storel_epi64((__m128i*)at, all);
#else
               vst1_u16(at, vget_low_u16(all));
#endif
      }
      else
         for (dy = 0; dy < scale; dy++, at += gpu->vram_pitch)
            for (dx = 0; dx < scale; dx += 8)
#if defined(__SSE2__)
               _mm_storeu_si128((__m128i*)(at + dx), all);
#else
               vst1q_u16(at + dx, all);
#endif
   }
}

/* A flat sprite's row at an upscale: each native pixel's color over its whole
 * block, blended with and masked by what the block's first one is */
GPU_SPAN_INLINE bool sprite_flat_row(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t w, const uint16_t fill_color, const int BM_VAL, const int ME_LIT)
{
   const unsigned scale = gpu->upscale_factor;
   uint16_t *row = gpu->vram + (uint32_t)(y & 511) * gpu->native_row_stride
      + (uint32_t)x * scale;
   if (gpu->ov_view)
      return false;
   if (BM_VAL < 0 && !ME_LIT)
   {
      unsigned i;
      for (i = 0; i < scale; i++, row += gpu->vram_pitch)
         gpu_fill_span(row, (unsigned)w * scale,
               (fill_color & 0x7FFF) | gpu->MaskSetOR);
      return true;
   }
   while (w > 0)
   {
      const int n = w < SPR_COLUMNS ? (int)w : SPR_COLUMNS;
      uint16_t  pix[SPR_COLUMNS];
      uint8_t   wrote[SPR_COLUMNS];
      int       i;
      for (i = 0; i < n; i++)
      {
         pix[i]   = row[(unsigned)i * scale];
         wrote[i] = (uint8_t)(!ME_LIT || !(pix[i] & 0x8000));
      }
      gpu_flat_row(gpu, pix, 0, n, fill_color, BM_VAL, ME_LIT);
      sprite_row_put(gpu, row, pix, wrote, n);
      row += (unsigned)n * scale;
      w   -= n;
   }
   return true;
}

/* A row's texels to VRAM: one for all depths, flips and lanes. x + w is
 * 1024 at most, and nothing in the row is in the sprite's texture. */
GPU_SPAN_INLINE void sprite_row_draw(PS_GPU *gpu, int32_t x, int32_t y,
      int32_t n, const uint16_t *tex, uint32_t color,
      const int BM_VAL, const int TM_LIT, const int ME_LIT)
{
   i_group  ig;
   uint16_t pix[SPR_COLUMNS];
   uint8_t  wrote[SPR_COLUMNS];
   uint16_t *row;
   ig.r = color << 24;
   ig.g = (color >> 8) << 24;
   ig.b = (color >> 16) << 24;
   if (gpu->upscale_factor == 1)
   {
      row = GPU_NATIVE_ROW(gpu, y, x, n);
      DrawSpanVec_T(gpu, row, 0, x, n, &ig, NULL, false, 0, TM_LIT, 2, 0,
            BM_VAL, ME_LIT, 0, NULL, tex, NULL);
      return;
   }
   row = gpu->vram + (uint32_t)(y & 511) * gpu->native_row_stride
      + (uint32_t)x * gpu->upscale_factor;
   if (BM_VAL >= 0 || ME_LIT)
   {
      const unsigned scale = gpu->upscale_factor;
      int32_t i;
      for (i = 0; i < n; i++)
         pix[i] = row[(uint32_t)i * scale];
   }
   else
      memset(pix, 0, sizeof(pix));
   DrawSpanVec_T(gpu, pix, 0, 0, n, &ig, NULL, false, 0, TM_LIT, 2, 0,
         BM_VAL, ME_LIT, 0, NULL, tex, wrote);
   sprite_row_put(gpu, row, pix, wrote, n);
}

#define DEFINE_sprite_row(BM_VAL, BM_TAG, TM_LIT, ME_LIT) \
static NO_INLINE void sprite_row_##BM_TAG##_TM##TM_LIT##_ME##ME_LIT(PS_GPU *gpu, \
      int32_t x, int32_t y, int32_t n, const uint16_t *tex, uint32_t color) \
{ \
   sprite_row_draw(gpu, x, y, n, tex, color, BM_VAL, TM_LIT, ME_LIT); \
}
#define DEFINE_sprite_rows(TM_LIT) \
   DEFINE_sprite_row(-1, BMopaque, TM_LIT, 0) \
   DEFINE_sprite_row(-1, BMopaque, TM_LIT, 1) \
   DEFINE_sprite_row( 0, BMavg,    TM_LIT, 0) \
   DEFINE_sprite_row( 0, BMavg,    TM_LIT, 1) \
   DEFINE_sprite_row( 1, BMadd,    TM_LIT, 0) \
   DEFINE_sprite_row( 1, BMadd,    TM_LIT, 1) \
   DEFINE_sprite_row( 2, BMsub,    TM_LIT, 0) \
   DEFINE_sprite_row( 2, BMsub,    TM_LIT, 1) \
   DEFINE_sprite_row( 3, BMaddq,   TM_LIT, 0) \
   DEFINE_sprite_row( 3, BMaddq,   TM_LIT, 1)
GPU_DRAW_SLICE_1(DEFINE_sprite_rows(0))
GPU_DRAW_SLICE_3(DEFINE_sprite_rows(1))

#define SPR_ROW(T_LIT, BM_TAG, TM_LIT, ME_LIT) SPR_ROW_T##T_LIT(BM_TAG, TM_LIT, ME_LIT)
#define SPR_ROW_T0(BM_TAG, TM_LIT, ME_LIT) NULL
#define SPR_ROW_T1(BM_TAG, TM_LIT, ME_LIT) sprite_row_##BM_TAG##_TM##TM_LIT##_ME##ME_LIT

/* A textured row that does not read what it writes */
GPU_SPAN_INLINE bool sprite_row(PS_GPU *gpu, const sprite_columns *cols,
      int32_t x, int32_t y, int32_t w, uint8_t v, uint32_t color,
      const int MO_LIT, const int TRACK,
      void (*draw)(PS_GPU*, int32_t, int32_t, int32_t, const uint16_t*, uint32_t))
{
   uint16_t tex[SPR_COLUMNS + 16];
   if (gpu->ov_view && gpu->upscale_factor > 1)
      return false;
   while (w > 0)
   {
      const int n = w < cols->n ? w : cols->n;
#ifdef GPU_TABLE_WALK
      if (MO_LIT == 0 && gpu_has_table)
         sprite_row_table(gpu, cols, v, n, tex, TRACK);
      else
#endif
      if (gpu->upscale_factor == 1)
         sprite_row_read(gpu, cols, v, n, tex, MO_LIT, TRACK, 1);
      else
         sprite_row_read(gpu, cols, v, n, tex, MO_LIT, TRACK, 0);
      draw(gpu, x, y, n, tex, color);
      x += n;
      w -= n;
   }
   return true;
}
#else
#define SPR_ROW(T_LIT, BM_TAG, TM_LIT, ME_LIT) NULL
#define sprite_row(gpu, cols, x, y, w, v, color, MO_LIT, TRACK, draw) false
#define sprite_flat_row(gpu, x, y, w, fill_color, BM_VAL, ME_LIT) false
#endif

/* TRACK_LIT: drawn by a lane drawing bands, its rows and its texture
 * cache reads stamped (gpu.h, tc_pos) */
#define DEFINE_DrawSpriteX(SUFFIX, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, TRACK_LIT) \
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
   const bool flip_x = (gpu->SpriteFlip & 0x1000) != 0; \
   const bool odd = (T_LIT) && !flip_x && (u_arg & 1); \
   sprite_columns cols; \
   /*printf("[GPU] Sprite: x=%d, y=%d, w=%d, h=%d\n", x_arg, y_arg, w, h);*/ \
   if (T_LIT) \
   { \
      u = u_arg; \
      v = v_arg; \
      if (flip_x) \
      { \
         u_inc = -1; \
         u |= 1; \
      } \
      if (gpu->SpriteFlip & 0x2000) \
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
   if ((T_LIT) && x_bound > x_start && y_bound > y_start) \
      sprite_columns_set(gpu, &cols, u, u_inc, odd, x_start - x_arg, \
            x_bound - x_start, (MO_LIT)); \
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
         /* Rows are drawn eight pixels at a time; the run is within \
          * [ClipX0,ClipX1] so it never crosses the x==1024 VRAM wrap. */ \
         if (!(T_LIT) && gpu->upscale_factor == 1) \
         { \
            int _vn = sprite_fill_row(gpu, x_start, y, x_bound - x_start, \
                  fill_color, (BM_VAL), (ME_LIT)); \
            x = x_start + _vn; \
         } \
         else if (!(T_LIT) && x_bound > x_start && sprite_flat_row(gpu, \
                  x_start, y, x_bound - x_start, fill_color, (BM_VAL), (ME_LIT))) \
            x = x_bound; \
         /* (all its texels are of one row) */ \
         if ((T_LIT) && x_bound > x_start \
               && (uint32_t)(y & 511) == (v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD \
               && gpu_reads_itself(gpu, y, \
                  x_start, x_bound - x_start, (MO_LIT))) \
         { \
            DrawSpriteRowHeld(gpu, x_start, y, x_bound - x_start, u, u_inc, \
                  v, odd, (x_start - x_arg) & 1, color, (TM_LIT), (MO_LIT), \
                  (BM_VAL), (ME_LIT), (TRACK_LIT)); \
            x = x_bound; \
         } \
         if ((T_LIT) && x < x_bound && sprite_row(gpu, &cols, x, y, \
                  x_bound - x, v, color, MO_LIT, TRACK_LIT, \
                  SPR_ROW(T_LIT, BM_TAG, TM_LIT, ME_LIT))) \
            x = x_bound; \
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

/* DRAWSPRITE_BMGROUP emits the 10 (blend mode * mask test) routines of a
 * texturing, modulation and texture depth: 70 in all. */

/* What DrawSprite charges DrawTimeAvail, drawing nothing: the same rows,
 * clipping and line skipping, and for a textured sprite the same texels
 * through the native timing tags.  The emulation thread's half of a sprite
 * while the GPU thread draws it; inline, where the rasterizer does not
 * charge (gpu_set_role), the texels alone (rows false), which DrawSprite
 * else charges through the texture cache it draws from.  mo is the texture mode, -1 untextured. */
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
   /* In an interlaced picture each row is asked about */
   const bool interlaced = (gpu->DisplayMode & 0x24) == 0x24;
   uint16_t lines[TIMING_SPRITE_MOST];
   uint32_t line   = 0;
   int32_t  misses = 0, row_time = 0, time = 0;
   int      count  = 0;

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
   if (x_bound <= x_start || y_bound <= y_start)
      return;
   if (rows)
   {
      row_time = x_bound - x_start;
      if (blend_or_mask)
         row_time += (((x_bound + 1) & ~1) - (x_start & ~1)) >> 1;
   }
   if (mo >= 0)
      count = timing_sprite_lines(lines, u, u_inc, odd, x_start - x_arg,
            x_bound - x_start, gpu->SUCV.TWX_AND, gpu->SUCV.TWX_ADD, mo);

   /* (a line that was the last one read has its tag) */
   for (y = y_start; y < y_bound; y++, v += v_inc)
   {
      if (interlaced && DfeWouldSkip(gpu, y))
         continue;
      time += row_time;
      if (mo < 0)
         continue;
      line = ((v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD) << 10;
      switch (mo)
      {
         case 0:
            misses += timing_sprite_row(gpu->TexCacheTimingTag, line, lines,
                  count, 0);
            break;
         case 1:
            misses += timing_sprite_row(gpu->TexCacheTimingTag, line, lines,
                  count, 1);
            break;
         default:
            misses += timing_sprite_row(gpu->TexCacheTimingTag, line, lines,
                  count, 2);
            break;
      }
      gpu->last_timing_line = line + lines[count - 1];
   }
   gpu->DrawTimeAvail -= time + misses * 4;
}

#define DRAWSPRITE_BMGROUP(TX, TM, MO) \
   DEFINE_DrawSprite(T##TX##_BMopaque_TM##TM##_MO##MO##_ME0, TX, -1, BMopaque, TM, MO, 0) \
   DEFINE_DrawSprite(T##TX##_BMopaque_TM##TM##_MO##MO##_ME1, TX, -1, BMopaque, TM, MO, 1) \
   DEFINE_DrawSprite(T##TX##_BMavg_TM##TM##_MO##MO##_ME0, TX,  0, BMavg, TM, MO, 0) \
   DEFINE_DrawSprite(T##TX##_BMavg_TM##TM##_MO##MO##_ME1, TX,  0, BMavg, TM, MO, 1) \
   DEFINE_DrawSprite(T##TX##_BMadd_TM##TM##_MO##MO##_ME0, TX,  1, BMadd, TM, MO, 0) \
   DEFINE_DrawSprite(T##TX##_BMadd_TM##TM##_MO##MO##_ME1, TX,  1, BMadd, TM, MO, 1) \
   DEFINE_DrawSprite(T##TX##_BMsub_TM##TM##_MO##MO##_ME0, TX,  2, BMsub, TM, MO, 0) \
   DEFINE_DrawSprite(T##TX##_BMsub_TM##TM##_MO##MO##_ME1, TX,  2, BMsub, TM, MO, 1) \
   DEFINE_DrawSprite(T##TX##_BMaddq_TM##TM##_MO##MO##_ME0, TX,  3, BMaddq, TM, MO, 0) \
   DEFINE_DrawSprite(T##TX##_BMaddq_TM##TM##_MO##MO##_ME1, TX,  3, BMaddq, TM, MO, 1)

GPU_DRAW_SLICE_1(DRAWSPRITE_BMGROUP(0, 0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_BMGROUP(1, 0, 0))
GPU_DRAW_SLICE_1(DRAWSPRITE_BMGROUP(1, 0, 1))
GPU_DRAW_SLICE_1(DRAWSPRITE_BMGROUP(1, 0, 2))
GPU_DRAW_SLICE_3(DRAWSPRITE_BMGROUP(1, 1, 0))
GPU_DRAW_SLICE_3(DRAWSPRITE_BMGROUP(1, 1, 1))
GPU_DRAW_SLICE_3(DRAWSPRITE_BMGROUP(1, 1, 2))

/* The commands are gpu.c's */
#ifndef GPU_DRAW_PART

/*
 * Command_DrawSprite - top-level GP0 sprite command handler.
 *
 * Parses the GP0 command buffer for position, dimensions, colour,
 * and texture coords, then dispatches to the appropriate DrawSprite
 * specialisation.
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
 * When the requested vertex colour is exactly mid-grey, the
 * texel-colour modulation collapses to identity and the cheaper
 * routine without it is taken.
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
/* The sprite routines of a drawing mode, raw or modulated:
 * a mode without modulation has its raw routine in both places */
#define SPR_PAIR_TM0(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT) \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT), \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT)
#define SPR_PAIR_TM1(TK, T_LIT, BM_TAG, MO_LIT, ME_LIT) \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT), \
   SPR_FN(TK, DrawSprite_T##T_LIT##_##BM_TAG##_TM1_MO##MO_LIT##_ME##ME_LIT)
#ifdef GPU_HAVE_THREAD
#define SPR_TABLE(T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   { SPR_PAIR_TM##TM_LIT(0, T_LIT, BM_TAG, MO_LIT, ME_LIT), \
     SPR_PAIR_TM##TM_LIT(1, T_LIT, BM_TAG, MO_LIT, ME_LIT) }
#else
#define SPR_TABLE(T_LIT, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   { SPR_PAIR_TM##TM_LIT(0, T_LIT, BM_TAG, MO_LIT, ME_LIT), NULL, NULL }
#endif

/* The handler's body, once per size and texturing: the blend mode,
 * texture modulation, texture depth and mask test only pick the sprite
 * routine and are passed on, so they are arguments, with the mode's
 * routines (SPR_TABLE: without and with modulation, then their tracked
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
   /* the modulated texture's mid-grey shortcut, and \
    * for a lane drawing bands the variant that stamps its rows and \
    * texture cache reads */ \
   { \
      const unsigned mod  = (spr_tm && color != 0x808080) ? 1 : 0; \
      if (gpu->tc_track && spr_draw[2]) \
      { \
         gpu->tc_draw += 0x10000; \
         gpu->tc_row   = 0; \
         spr_draw[2 + mod](gpu, x, y, w, h, u, v, color, clut); \
      } \
      else \
         spr_draw[mod](gpu, x, y, w, h, u, v, color, clut); \
   } \
}

#define DEFINE_Command_DrawSprite(SUFFIX, S_LIT, T_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
static void Command_DrawSprite_##SUFFIX(PS_GPU *gpu, const uint32_t *cb) \
{ \
   static const gpu_draw_sprite_fn spr_draw[4] = \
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
