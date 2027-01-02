#include <math.h>
#include "beetle_psx_globals.h"
#include "gpu_uv_phase.h"

/* PGXP precise colour plumbing to the hardware renderers.
 *
 * psx_pgxp_color gates it: off, the rhi receives NULL and unpacks the packed
 * bytes exactly as before, so the shader inputs are bit-identical to the old
 * 8-bit attribute path. On, the per-vertex floats carry the GTE's
 * pre-saturation value, which exceeds 1.0 for over-range lighting; the fp16
 * framebuffer holds it and the display-stage encode maps it above reference
 * white. The buffers are static because the push macros expand inside deep
 * template functions and the pointer only needs to live across the call. */
extern int psx_pgxp_color;
extern int psx_pgxp_fog;

static float gpu_precise_rgb_buf[12];

static INLINE const float *gpu_precise_tri_rgb(const tri_vertex *v)
{
   int i;
   if (!psx_pgxp_color)
      return NULL;
   for (i = 0; i < 3; i++)
   {
      gpu_precise_rgb_buf[i * 3 + 0] = v[i].cf[0];
      gpu_precise_rgb_buf[i * 3 + 1] = v[i].cf[1];
      gpu_precise_rgb_buf[i * 3 + 2] = v[i].cf[2];
   }
   return gpu_precise_rgb_buf;
}

static INLINE const float *gpu_precise_quad_rgb(const tri_vertex *first,
      const tri_vertex *rest)
{
   int i;
   if (!psx_pgxp_color)
      return NULL;
   gpu_precise_rgb_buf[0] = first->cf[0];
   gpu_precise_rgb_buf[1] = first->cf[1];
   gpu_precise_rgb_buf[2] = first->cf[2];
   for (i = 0; i < 3; i++)
   {
      gpu_precise_rgb_buf[3 + i * 3 + 0] = rest[i].cf[0];
      gpu_precise_rgb_buf[3 + i * 3 + 1] = rest[i].cf[1];
      gpu_precise_rgb_buf[3 + i * 3 + 2] = rest[i].cf[2];
   }
   return gpu_precise_rgb_buf;
}

#define PCT_UV_BLOCK 64

struct i_group
{
   uint32_t u, v;
   uint32_t r, g, b;
   /* Perspective-correct texture interpolants.  Used only when the
    * `pct` runtime flag is set on the call to DrawTriangle /
    * DrawSpan (textured + PGXP-on + texture-correction-option-on
    * + all w > 0).  Carries (1/w), (u/w), (v/w) at the current
    * pixel.  Per-pixel U,V are then `(u_over_w / inv_w)` and
    * `(v_over_w / inv_w)`, which produces the same perspective-
    * correct mapping the HW renderers get for free via
    * `gl_Position * w` in primitive.vert.
    *
    * When `pct` is false these fields are simply not touched. */
   float pct_inv_w;
   float pct_u_over_w;
   float pct_v_over_w;
};
typedef struct i_group i_group;

/* What a span's blocks of eight pixels add to an interpolant, made once
 * for the triangle */
typedef struct
{
   uint32_t first[4];   /* the first four pixels: 0, d, 2d, 3d */
   uint32_t four[4];    /* 4d, for the four after */
   uint32_t eight[4];   /* 8d, for the next eight */
} i_steps;

struct i_deltas
{
   uint32_t du_dx, dv_dx;
   uint32_t dr_dx, dg_dx, db_dx;

   uint32_t du_dy, dv_dy;
   uint32_t dr_dy, dg_dy, db_dy;

   /* Per-pixel deltas for the perspective-correct interpolants in
    * `i_group`.  Computed by CalcIDeltas_Persp when the primitive
    * takes the pct path; otherwise left uninitialised since
    * DrawSpan / DrawTriangle won't read them. */
   float d_inv_w_dx,    d_inv_w_dy;
   float d_u_over_w_dx, d_u_over_w_dy;
   float d_v_over_w_dx, d_v_over_w_dy;
   /* Per-primitive UV bounds (the convex hull of the three vertex
    * UVs).  We clamp the recovered U/V to these at every pixel:
    * the rasteriser walks integer pixel positions, but the precise
    * triangle has float edges, so pixels at the very boundary land
    * a fraction outside the precise triangle and extrapolate the
    * perspective interpolants.  Linear extrapolation of u/w then
    * dividing by an inv_w that drifts toward zero produces UV
    * overshoots of many texels - which the &0xFF wrap then turns
    * into completely wrong texels and visible speckles.  Clamping
    * to [min,max] of the input vertex UVs - which is what the HW
    * fragment shader does via clamp_coord(vUV) against vTexLimits -
    * keeps these edge pixels at the closest valid texel. */
   float min_u, max_u, min_v, max_v;
   /* Seed bias of the perspective-correct U/V, in texels. */
   float pct_bias;
   /* (gpu_span_steps) */
   i_steps u, v, r, g, b;
   /* How far on in VRAM, or back, the row drawn after this one is, in
    * pixels. Above 1x it is in other pages of the processor's than this, so
    * that no cache fetches it ahead: gpu_wide_span() asks for it. */
   int32_t row_next;
};
typedef struct i_deltas i_deltas;

static INLINE int64_t MakePolyXFP(uint32_t x)
{
   return ((uint64_t)x << 32) + ((UINT64_C(1) << 32) - (1 << 11));
}

static INLINE int32_t GetPolyXFP_Int(int64_t xfp)
{
   return(xfp >> 32);
}

/*
 * CalcIDeltas - compute per-pixel deltas (du/dx, du/dy, dr/dx,
 * etc.) for the upcoming triangle, given the three vertices.
 *
 * Macro parameters:
 *   SUFFIX        - mangled-name suffix
 *   GOURAUD_LIT   - 0/1 literal: when 1, vertex colours r/g/b
 *                   interpolate across the triangle and the
 *                   corresponding deltas are stored.  When 0 the
 *                   colour is flat across the triangle and the
 *                   delta computations are dropped.
 *   TEXTURED_LIT  - 0/1 literal: when 1, vertex texture coords
 *                   u/v interpolate across the triangle.  Same
 *                   elision when 0.
 *
 * CALCIS computes the cross-product-style "interpolant slope"
 * given two attribute axes.  Returns false if the triangle is
 * degenerate (zero-area), in which case the caller skips the
 * draw.
 *
 * COORD_FBS is the fixed-point shift for screen coordinates;
 * COORD_POST_PADDING is an additional left-shift so the
 * fixed-point result has enough headroom for the per-pixel
 * accumulation in the inner loop.
 */
#define CALCIS(x,y) (((B->x - A->x) * (C->y - B->y)) - ((C->x - B->x) * (B->y - A->y)))
#define DEFINE_CalcIDeltas(SUFFIX, GOURAUD_LIT, TEXTURED_LIT) \
static INLINE bool CalcIDeltas_##SUFFIX(i_deltas *idl, const tri_vertex *A, const tri_vertex *B, const tri_vertex *C, unsigned scale) \
{ \
   int32_t denom = CALCIS(x, y); \
   if (!denom) \
      return false; \
   if (GOURAUD_LIT) \
   { \
      idl->dr_dx = gpu_color_delta(CALCIS(r, y), denom); \
      idl->dr_dy = gpu_color_delta(CALCIS(x, r), denom); \
      idl->dg_dx = gpu_color_delta(CALCIS(g, y), denom); \
      idl->dg_dy = gpu_color_delta(CALCIS(x, g), denom); \
      idl->db_dx = gpu_color_delta(CALCIS(b, y), denom); \
      idl->db_dy = gpu_color_delta(CALCIS(x, b), denom); \
   } \
   if (TEXTURED_LIT) \
   { \
      idl->du_dx = gpu_uv_delta(CALCIS(u, y), denom, scale); \
      idl->du_dy = gpu_uv_delta(CALCIS(x, u), denom, scale); \
      idl->dv_dx = gpu_uv_delta(CALCIS(v, y), denom, scale); \
      idl->dv_dy = gpu_uv_delta(CALCIS(x, v), denom, scale); \
   } \
   return true; \
}

DEFINE_CalcIDeltas(g0_t0, 0, 0)
DEFINE_CalcIDeltas(g0_t1, 0, 1)
DEFINE_CalcIDeltas(g1_t0, 1, 0)
DEFINE_CalcIDeltas(g1_t1, 1, 1)
#undef CALCIS

/*
 * CalcIDeltas_Persp - compute per-pixel deltas for the
 * perspective-correct interpolants (1/w, u/w, v/w) carried in
 * `i_group`.
 *
 * Mirrors CalcIDeltas above but in float and using the precise
 * vertex coords (precise[0]/precise[1], in upscaled-pixel space)
 * for the denominator.  The PGXP-supplied w (precise[2]) is the
 * pre-projection depth; (u/w), (v/w) and (1/w) interpolate
 * linearly in screen space, and per-pixel division of the first
 * two by the third gives the perspective-correct (U,V) that the
 * HW renderers obtain implicitly via `gl_Position * w` in
 * primitive.vert.
 *
 * Returns false on degenerate triangles (zero precise area); the
 * caller falls back to the affine path in that case.  Callers are
 * expected to have already screened for `!invalidW` and `w > 0`.
 */
static INLINE bool CalcIDeltas_Persp(i_deltas *idl,
   const tri_vertex *A, const tri_vertex *B, const tri_vertex *C)
{
   float ax = A->precise[0], ay = A->precise[1];
   float bx = B->precise[0], by = B->precise[1];
   float cx = C->precise[0], cy = C->precise[1];

   float inv_wA = 1.0f / A->precise[2];
   float inv_wB = 1.0f / B->precise[2];
   float inv_wC = 1.0f / C->precise[2];

   float uA = (float)A->u * inv_wA;
   float uB = (float)B->u * inv_wB;
   float uC = (float)C->u * inv_wC;

   float vA = (float)A->v * inv_wA;
   float vB = (float)B->v * inv_wB;
   float vC = (float)C->v * inv_wC;

   /* CALCIS-style cross product, evaluated in float for the
    * denominator and per-attribute slopes.  Reject near-degenerate
    * triangles (precise area essentially zero): the divide would
    * produce huge per-pixel deltas that the inner-loop bounds
    * clamp would have to swallow.  Cheaper to fall back to affine
    * here. */
   float denom = (bx - ax) * (cy - by) - (cx - bx) * (by - ay);
   float inv_denom;
   if (denom > -1e-6f && denom < 1e-6f)
      return false;
   inv_denom = 1.0f / denom;

   /* d(attr)/dx = cross(attr,y) / denom
    * d(attr)/dy = cross(x,attr) / denom */
   idl->d_inv_w_dx    = ((inv_wB - inv_wA) * (cy - by) - (inv_wC - inv_wB) * (by - ay)) * inv_denom;
   idl->d_inv_w_dy    = ((bx - ax) * (inv_wC - inv_wB) - (cx - bx) * (inv_wB - inv_wA)) * inv_denom;
   idl->d_u_over_w_dx = ((uB - uA) * (cy - by) - (uC - uB) * (by - ay)) * inv_denom;
   idl->d_u_over_w_dy = ((bx - ax) * (uC - uB) - (cx - bx) * (uB - uA)) * inv_denom;
   idl->d_v_over_w_dx = ((vB - vA) * (cy - by) - (vC - vB) * (by - ay)) * inv_denom;
   idl->d_v_over_w_dy = ((bx - ax) * (vC - vB) - (cx - bx) * (vB - vA)) * inv_denom;

   /* Convex hull of the input vertex UVs - used at every pixel to
    * clamp the recovered U/V.  Avoids overshoot at edge pixels
    * that rasterise just outside the precise triangle. */
   {
      float u0 = (float)A->u, u1 = (float)B->u, u2 = (float)C->u;
      float v0 = (float)A->v, v1 = (float)B->v, v2 = (float)C->v;
      float min_u = u0, max_u = u0;
      float min_v = v0, max_v = v0;
      if (u1 < min_u) min_u = u1; else if (u1 > max_u) max_u = u1;
      if (u2 < min_u) min_u = u2; else if (u2 > max_u) max_u = u2;
      if (v1 < min_v) min_v = v1; else if (v1 > max_v) max_v = v1;
      if (v2 < min_v) min_v = v2; else if (v2 > max_v) max_v = v2;
      idl->min_u = min_u;
      idl->max_u = max_u;
      idl->min_v = min_v;
      idl->max_v = max_v;
   }
   return true;
}

/*
 * AddIDeltas_DX / AddIDeltas_DY - step the interpolant group
 * `ig` by `count` pixels in screen-X or screen-Y, using the
 * per-pixel deltas from CalcIDeltas above.
 *
 * GOURAUD_LIT / TEXTURED_LIT elide the entire delta-add when the
 * corresponding vertex attribute isn't carried by this primitive.
 *
 * `count` is 1 for the per-pixel inner-loop case; larger values
 * are used by DrawTriangle to skip across clipped regions in a
 * single multiply rather than iterating.  C macros do not support
 * default arguments so callers must always pass `count` explicitly.
 */
#define DEFINE_AddIDeltas_DX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT) \
static INLINE void AddIDeltas_DX_##SUFFIX(i_group *ig, const i_deltas *idl, uint32_t count) \
{ \
   if (TEXTURED_LIT) \
   { \
      ig->u += idl->du_dx * count; \
      ig->v += idl->dv_dx * count; \
   } \
   if (GOURAUD_LIT) \
   { \
      ig->r += idl->dr_dx * count; \
      ig->g += idl->dg_dx * count; \
      ig->b += idl->db_dx * count; \
   } \
}

DEFINE_AddIDeltas_DX(g0_t0, 0, 0)
DEFINE_AddIDeltas_DX(g0_t1, 0, 1)
DEFINE_AddIDeltas_DX(g1_t0, 1, 0)
DEFINE_AddIDeltas_DX(g1_t1, 1, 1)

#define DEFINE_AddIDeltas_DY(SUFFIX, GOURAUD_LIT, TEXTURED_LIT) \
static INLINE void AddIDeltas_DY_##SUFFIX(i_group *ig, const i_deltas *idl, uint32_t count) \
{ \
   if (TEXTURED_LIT) \
   { \
      ig->u += idl->du_dy * count; \
      ig->v += idl->dv_dy * count; \
   } \
   if (GOURAUD_LIT) \
   { \
      ig->r += idl->dr_dy * count; \
      ig->g += idl->dg_dy * count; \
      ig->b += idl->db_dy * count; \
   } \
}

DEFINE_AddIDeltas_DY(g0_t0, 0, 0)
DEFINE_AddIDeltas_DY(g0_t1, 0, 1)
DEFINE_AddIDeltas_DY(g1_t0, 1, 0)
DEFINE_AddIDeltas_DY(g1_t1, 1, 1)

/* The vector span kernels take the specialisation's literals as
 * arguments: they are only specialised where they are inlined */
#if defined(_MSC_VER)
#define GPU_SPAN_INLINE static __forceinline
#elif defined(__GNUC__)
#define GPU_SPAN_INLINE static inline __attribute__((always_inline))
#else
#define GPU_SPAN_INLINE static INLINE
#endif

/*
 * DrawSpan - rasterise one horizontal span of a triangle.
 *
 * Called per scanline by DrawTriangle once the top/bottom edges
 * have been walked to the appropriate y.  `ig` carries the
 * interpolant values at x_start; `idl` carries the per-pixel
 * deltas for stepping across the span.
 *
 * Macro parameters:
 *   SUFFIX        - mangled-name suffix
 *   GOURAUD_LIT   - 0/1: per-vertex colour interpolation enabled
 *   TEXTURED_LIT  - 0/1: texture sampling enabled
 *   BM_VAL        - integer literal blend mode (-1 / 0..3)
 *   BM_TAG        - matching blend tag (BMopaque / BMavg / BMadd /
 *                   BMsub / BMaddq) used in the PlotPixel_<...>
 *                   mangled call
 *   TM_LIT        - 0/1: when 1, texel colour is modulated by the
 *                   shaded vertex colour (PS1 "texture color
 *                   modulation"); when 0, the texel goes to the
 *                   framebuffer unmodified
 *   MO_LIT        - 4 / 8 / 15bpp texel format selector
 *                   (0 / 1 / 2)
 *   ME_LIT        - 0/1: gate writes on destination mask bit
 *
 * Calls PlotPixel (upscale-aware) per fragment; PlotPixel itself
 * is specialised on (BlendMode, MaskEval_TA, textured), and is
 * inlined here so the inner loop is fully fused.
 */

#if defined(__SSE2__) || defined(GPU_HAVE_NEON)
#if defined(__SSE2__)
typedef __m128i gpu_texels;
#else
typedef uint16x8_t gpu_texels;
#endif

/*
 * Eight pixels blended with what is in VRAM, as PlotPixelBlend_* does each:
 * the same packed formulas, widened. pix has bit 15 set where it counts; bit
 * 15 of what comes out does not. An average and the sums stay in 16 bits,
 * the subtraction's borrow has one above them.
 */
GPU_SPAN_INLINE gpu_texels gpu_blend8(gpu_texels pix, gpu_texels bg,
      const int BM_VAL)
{
#if defined(__SSE2__)
   const __m128i v8000 = _mm_set1_epi16((short)0x8000);
   if (BM_VAL == BLEND_MODE_AVERAGE)
   {
      /* Per-channel floor average without a 17-bit sum:
       * a + b = 2 (a & b) + (a ^ b), with each channel's low bit and
       * bit 15 cleared before the shift so no bit crosses a channel. */
      __m128i bgo = _mm_or_si128(bg, v8000);
      __m128i hx  = _mm_srli_epi16(_mm_and_si128(_mm_xor_si128(pix, bgo), _mm_set1_epi16(0x7BDE)), 1);
      return _mm_add_epi16(_mm_and_si128(pix, bgo), hx);
   }
   else if (BM_VAL == BLEND_MODE_ADD || BM_VAL == BLEND_MODE_ADD_FOURTH)
   {
      __m128i b2  = _mm_andnot_si128(v8000, bg);
      __m128i fp  = (BM_VAL == BLEND_MODE_ADD) ? pix
         : _mm_or_si128(_mm_and_si128(_mm_srli_epi16(pix, 2), _mm_set1_epi16(0x1CE7)), v8000);
      __m128i sum = _mm_add_epi16(fp, b2);
      __m128i car = _mm_and_si128(_mm_sub_epi16(sum, _mm_and_si128(_mm_xor_si128(fp, b2),
                  _mm_set1_epi16((short)0x8421))), _mm_set1_epi16((short)0x8420));
      return _mm_or_si128(_mm_sub_epi16(sum, car), _mm_sub_epi16(car, _mm_srli_epi16(car, 5)));
   }
   else
   {
      /* Each channel in its place, no less than 0 */
      const __m128i r = _mm_set1_epi16(0x001F), g = _mm_set1_epi16(0x03E0);
      const __m128i b = _mm_set1_epi16(0x7C00);
      return _mm_or_si128(_mm_or_si128(v8000,
               _mm_subs_epu16(_mm_and_si128(bg, r), _mm_and_si128(pix, r))),
            _mm_or_si128(
               _mm_subs_epu16(_mm_and_si128(bg, g), _mm_and_si128(pix, g)),
               _mm_subs_epu16(_mm_and_si128(bg, b), _mm_and_si128(pix, b))));
   }
#else
   const uint16x8_t v8000 = vdupq_n_u16(0x8000);
   if (BM_VAL == BLEND_MODE_AVERAGE)
   {
      uint16x8_t bgo = vorrq_u16(bg, v8000);
      /* carry-free per-channel average: see the SSE2 arm */
      uint16x8_t hx  = vshrq_n_u16(vandq_u16(veorq_u16(pix, bgo), vdupq_n_u16(0x7BDE)), 1);
      return vaddq_u16(vandq_u16(pix, bgo), hx);
   }
   else if (BM_VAL == BLEND_MODE_ADD || BM_VAL == BLEND_MODE_ADD_FOURTH)
   {
      uint16x8_t b2  = vbicq_u16(bg, v8000);
      uint16x8_t fp  = (BM_VAL == BLEND_MODE_ADD) ? pix
         : vorrq_u16(vandq_u16(vshrq_n_u16(pix, 2), vdupq_n_u16(0x1CE7)), v8000);
      uint16x8_t sum = vaddq_u16(fp, b2);
      uint16x8_t car = vandq_u16(vsubq_u16(sum, vandq_u16(veorq_u16(fp, b2), vdupq_n_u16(0x8421))), vdupq_n_u16(0x8420));
      return vorrq_u16(vsubq_u16(sum, car), vsubq_u16(car, vshrq_n_u16(car, 5)));
   }
   else
   {
      const uint16x8_t r = vdupq_n_u16(0x001F), g = vdupq_n_u16(0x03E0);
      const uint16x8_t b = vdupq_n_u16(0x7C00);
      return vorrq_u16(vorrq_u16(v8000,
               vqsubq_u16(vandq_u16(bg, r), vandq_u16(pix, r))),
            vorrq_u16(vqsubq_u16(vandq_u16(bg, g), vandq_u16(pix, g)),
               vqsubq_u16(vandq_u16(bg, b), vandq_u16(pix, b))));
   }
#endif
}

/* A block of n pixels has the first n lanes: from 8 less that many on */
static const uint16_t gpu_lane_mask[16] =
{
   0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
   0, 0, 0, 0, 0, 0, 0, 0
};

/* What is in VRAM at a block of n pixels, and the n in their place: with bit
 * 15 as MaskSetOR has it, and none where a mask bit keeps what is there. A
 * short block is read and written like a whole one, the lanes past it with
 * what is there, unless that is past the row's end or another thread may
 * read it (see DrawSpanVec_T). */
GPU_SPAN_INLINE gpu_texels gpu_block_read(const uint16_t *at, const int n,
      const bool whole)
{
   uint16_t edge[8];
   int      l;
   if (!whole)
   {
      for (l = 0; l < 8; l++)
         edge[l] = l < n ? at[l] : 0;
      at = edge;
   }
#if defined(__SSE2__)
   return _mm_loadu_si128((const __m128i*)at);
#else
   return vld1q_u16(at);
#endif
}

GPU_SPAN_INLINE void gpu_block_write(uint16_t *at, gpu_texels pix,
      gpu_texels bg, const uint16_t mso, const int n, const bool whole,
      const int ME_LIT)
{
   uint16_t edge[8];
   int      l;
#if defined(__SSE2__)
   __m128i  no = _mm_setzero_si128();
   pix = _mm_or_si128(_mm_and_si128(pix, _mm_set1_epi16(0x7FFF)),
         _mm_set1_epi16((short)mso));
   if (n < 8 && whole)
      no = _mm_andnot_si128(_mm_loadu_si128(
               (const __m128i*)&gpu_lane_mask[8 - n]), _mm_set1_epi16(-1));
   if (ME_LIT)
      no = _mm_or_si128(no, _mm_srai_epi16(bg, 15));
   if (ME_LIT || n < 8)
      pix = _mm_or_si128(_mm_andnot_si128(no, pix), _mm_and_si128(no, bg));
   _mm_storeu_si128((__m128i*)(whole ? at : edge), pix);
#else
   pix = vorrq_u16(vandq_u16(pix, vdupq_n_u16(0x7FFF)), vdupq_n_u16(mso));
   if (ME_LIT)
      pix = vbslq_u16(vcgeq_u16(bg, vdupq_n_u16(0x8000)), bg, pix);
   if (n < 8 && whole)
      pix = vbslq_u16(vld1q_u16(&gpu_lane_mask[8 - n]), pix, bg);
   vst1q_u16(whole ? at : edge, pix);
#endif
   if (!whole)
      for (l = 0; l < n; l++)
         at[l] = edge[l];
}

/* Where a row's whole blocks must end */
#define GPU_ROW_END(gpu) (((gpu)->ov_view || (gpu)->tc_track) ? 0 \
      : (int32_t)(1024 * (gpu)->upscale_factor))

/* A row of one color that takes what is in VRAM: blended, or kept from where
 * a mask bit is set. color has bit 15 set. */
GPU_SPAN_INLINE void gpu_flat_row(const PS_GPU *gpu, uint16_t *row, int32_t x,
      int32_t w, const uint16_t color, const int BM_VAL, const int ME_LIT)
{
   const uint16_t mso    = gpu->MaskSetOR;
   const int32_t row_end = GPU_ROW_END(gpu);
#if defined(__SSE2__)
   const gpu_texels flat = _mm_set1_epi16((short)color);
#else
   const gpu_texels flat = vdupq_n_u16(color);
#endif

   for (; w > 0; w -= 8, x += 8)
   {
      const int  n     = w < 8 ? (int)w : 8;
      const bool whole = n == 8 || x + 8 <= row_end;
      const gpu_texels bg = gpu_block_read(&row[x], n, whole);

      gpu_block_write(&row[x], BM_VAL >= 0 ? gpu_blend8(flat, bg, BM_VAL)
            : flat, bg, mso, n, whole, ME_LIT);
   }
}
#endif /* SSE2 || NEON */

/* The vectorised UV recovery needs a true IEEE single-precision divide so the
 * recovered coordinates are bit-identical to the scalar 1.0f / inv_w.  SSE2 has
 * _mm_div_ps and AArch64 NEON has vdivq_f32; 32-bit ARMv7 NEON has no vector
 * float divide (only the vrecpe_f32 estimate + Newton-Raphson, which is not
 * bit-exact), so ARMv7 falls through to the bit-exact scalar tail below. */
#if defined(__SSE2__) || ((defined(GPU_HAVE_NEON)) && (defined(__aarch64__) || defined(_M_ARM64)))
#define PCT_UV_SIMD 1
#endif

/*
 * Perspective-correct (PGXP texture-correction) UV batch.
 *
 * The textured span's pct path computes, per pixel, the float work
 * 1/inv_w, two multiply-adds, four clamps and two truncations to recover
 * (tex_u, tex_v) before the (scalar, gather-bound) texel fetch.  gcc does
 * not autovectorise that loop at either -O2 or -O3 (the inv_w > eps branch
 * and the clamps defeat it), so it stays scalar even in -O3 builds.  This
 * helper does the same arithmetic four pixels at a time, filling caller
 * scratch arrays that the plot loop then indexes.  The texel fetch / blend
 * / plot stay scalar - only the float coordinate recovery is vectorised.
 *
 * Bit-exactness: the lanes are seeded by the *same* sequential float add
 * chain the scalar path walks (lane k = base stepped k times, not
 * base + k*delta computed by multiply), because float addition is not
 * associative and a multiply-seeded lane can differ in the last bit and
 * flip an integer-truncation boundary.  The per-batch base is likewise
 * advanced by four sequential adds.  Lanes with inv_w <= 1e-6 are written
 * as -1 so the caller takes the affine fallback for them, exactly as the
 * scalar `if (pct && ig.pct_inv_w > 1e-6f)` guard does.
 *
 * Output matches, pixel for pixel, the scalar expression
 *   fu = clamp(u_over_w / inv_w + bias, min_u, max_u); ((int)fu) & 0xFF
 * (and likewise for v), advancing inv_w / u_over_w / v_over_w by their dx
 * deltas each pixel.
 */
static INLINE void PCT_UVBatch(int n, float bias,
      float *p_inv_w, float *p_u_over_w, float *p_v_over_w,
      float d_inv_w, float d_u_over_w, float d_v_over_w,
      float min_u, float max_u, float min_v, float max_v,
      int32_t *out_u, int32_t *out_v)
{
   float inv_w     = *p_inv_w;
   float u_over_w  = *p_u_over_w;
   float v_over_w  = *p_v_over_w;
   int   i         = 0;
#if defined(PCT_UV_SIMD)
   int   batch     = n & ~3;
#if defined(__SSE2__)
   const __m128  vbias = _mm_set1_ps(bias);
   const __m128  veps  = _mm_set1_ps(1e-6f);
   const __m128  vmnu  = _mm_set1_ps(min_u);
   const __m128  vmxu  = _mm_set1_ps(max_u);
   const __m128  vmnv  = _mm_set1_ps(min_v);
   const __m128  vmxv  = _mm_set1_ps(max_v);
   const __m128i vmask = _mm_set1_epi32(0xFF);
   const __m128i vsent = _mm_set1_epi32(-1);
   for (; i < batch; i += 4)
   {
      /* Seed four lanes by sequential adds (bit-identical to scalar). */
      float iw0 = inv_w,    iw1 = iw0 + d_inv_w,    iw2 = iw1 + d_inv_w,    iw3 = iw2 + d_inv_w;
      float uo0 = u_over_w, uo1 = uo0 + d_u_over_w, uo2 = uo1 + d_u_over_w, uo3 = uo2 + d_u_over_w;
      float vo0 = v_over_w, vo1 = vo0 + d_v_over_w, vo2 = vo1 + d_v_over_w, vo3 = vo2 + d_v_over_w;
      __m128 iw = _mm_setr_ps(iw0, iw1, iw2, iw3);
      __m128 uo = _mm_setr_ps(uo0, uo1, uo2, uo3);
      __m128 vo = _mm_setr_ps(vo0, vo1, vo2, vo3);
      __m128 inv = _mm_div_ps(_mm_set1_ps(1.0f), iw);
      __m128 fu  = _mm_add_ps(_mm_mul_ps(uo, inv), vbias);
      __m128 fv  = _mm_add_ps(_mm_mul_ps(vo, inv), vbias);
      __m128i iu, iv, ok;
      fu = _mm_min_ps(_mm_max_ps(fu, vmnu), vmxu);
      fv = _mm_min_ps(_mm_max_ps(fv, vmnv), vmxv);
      iu = _mm_and_si128(_mm_cvttps_epi32(fu), vmask);
      iv = _mm_and_si128(_mm_cvttps_epi32(fv), vmask);
      ok = _mm_castps_si128(_mm_cmpgt_ps(iw, veps));
      iu = _mm_or_si128(_mm_and_si128(ok, iu), _mm_andnot_si128(ok, vsent));
      iv = _mm_or_si128(_mm_and_si128(ok, iv), _mm_andnot_si128(ok, vsent));
      _mm_storeu_si128((__m128i *)&out_u[i], iu);
      _mm_storeu_si128((__m128i *)&out_v[i], iv);
      inv_w = iw3 + d_inv_w; u_over_w = uo3 + d_u_over_w; v_over_w = vo3 + d_v_over_w;
   }
#else /* AArch64 NEON (PCT_UV_SIMD set, not SSE2) */
   const float32x4_t vbias = vdupq_n_f32(bias);
   const float32x4_t veps  = vdupq_n_f32(1e-6f);
   const float32x4_t vmnu  = vdupq_n_f32(min_u);
   const float32x4_t vmxu  = vdupq_n_f32(max_u);
   const float32x4_t vmnv  = vdupq_n_f32(min_v);
   const float32x4_t vmxv  = vdupq_n_f32(max_v);
   const int32x4_t   vmask = vdupq_n_s32(0xFF);
   const int32x4_t   vsent = vdupq_n_s32(-1);
   for (; i < batch; i += 4)
   {
      float iw0 = inv_w,    iw1 = iw0 + d_inv_w,    iw2 = iw1 + d_inv_w,    iw3 = iw2 + d_inv_w;
      float uo0 = u_over_w, uo1 = uo0 + d_u_over_w, uo2 = uo1 + d_u_over_w, uo3 = uo2 + d_u_over_w;
      float vo0 = v_over_w, vo1 = vo0 + d_v_over_w, vo2 = vo1 + d_v_over_w, vo3 = vo2 + d_v_over_w;
      float32x4_t iw, uo, vo, inv, fu, fv;
      int32x4_t   iu, iv;
      uint32x4_t  ok;
      float       iwa[4] = { iw0, iw1, iw2, iw3 };
      float       uoa[4] = { uo0, uo1, uo2, uo3 };
      float       voa[4] = { vo0, vo1, vo2, vo3 };
      iw = vld1q_f32(iwa); uo = vld1q_f32(uoa); vo = vld1q_f32(voa);
      /* 1/iw: one Newton-Raphson step after the estimate is not bit-exact
       * with the scalar 1.0f/iw, so use a true divide. */
      inv = vdivq_f32(vdupq_n_f32(1.0f), iw);
      fu  = vaddq_f32(vmulq_f32(uo, inv), vbias);
      fv  = vaddq_f32(vmulq_f32(vo, inv), vbias);
      fu  = vminq_f32(vmaxq_f32(fu, vmnu), vmxu);
      fv  = vminq_f32(vmaxq_f32(fv, vmnv), vmxv);
      iu  = vandq_s32(vcvtq_s32_f32(fu), vmask);
      iv  = vandq_s32(vcvtq_s32_f32(fv), vmask);
      ok  = vcgtq_f32(iw, veps);
      iu  = vbslq_s32(ok, iu, vsent);
      iv  = vbslq_s32(ok, iv, vsent);
      vst1q_s32(&out_u[i], iu);
      vst1q_s32(&out_v[i], iv);
      inv_w = iw3 + d_inv_w; u_over_w = uo3 + d_u_over_w; v_over_w = vo3 + d_v_over_w;
   }
#endif /* SSE2 vs AArch64-NEON loop body */
#endif /* PCT_UV_SIMD (batch decl + loops) */
   /* Scalar tail (and the whole batch on a non-SIMD build). */
   for (; i < n; i++)
   {
      if (inv_w > 1e-6f)
      {
         float inv = 1.0f / inv_w;
         float fu  = u_over_w * inv + bias;
         float fv  = v_over_w * inv + bias;
         if (fu < min_u) fu = min_u; else if (fu > max_u) fu = max_u;
         if (fv < min_v) fv = min_v; else if (fv > max_v) fv = max_v;
         out_u[i] = ((int32_t)fu) & 0xFF;
         out_v[i] = ((int32_t)fv) & 0xFF;
      }
      else
      {
         out_u[i] = -1;
         out_v[i] = -1;
      }
      inv_w += d_inv_w; u_over_w += d_u_over_w; v_over_w += d_v_over_w;
   }
   *p_inv_w = inv_w; *p_u_over_w = u_over_w; *p_v_over_w = v_over_w;
}

/* The coordinates of a span's next n pixels, eight at most */
#if defined(_MSC_VER)
static __declspec(noinline) void
#elif defined(__GNUC__)
static __attribute__((noinline)) void
#else
static void
#endif
gpu_pct_next(i_group *ig, const i_deltas *idl, int n, int32_t *u, int32_t *v)
{
   PCT_UVBatch(n, idl->pct_bias, &ig->pct_inv_w, &ig->pct_u_over_w,
         &ig->pct_v_over_w, idl->d_inv_w_dx, idl->d_u_over_w_dx,
         idl->d_v_over_w_dx, idl->min_u, idl->max_u,
         idl->min_v, idl->max_v, u, v);
}

#if defined(__SSE2__) || defined(GPU_HAVE_NEON)
/*
 * The texels of up to eight pixels of an affine span, 0 for the lanes past
 * n: what GetTexel gives for each in pixel order, with its cache fills and
 * their DrawTimeAvail charges. The coordinates of all eight, their lines and
 * where in the cache each is are made at once; a texel then takes a look at
 * its entry's tag, the same for one in the line before as for any other.
 */
typedef struct
{
#if defined(__SSE2__)
   __m128i u0, u1, v0, v1, du8, dv8;
   __m128i x_and, x_add, y_and, y_add;
#else
   uint32x4_t u0, u1, v0, v1, du8, dv8;
   uint32x4_t x_and, x_add, y_and, y_add;
#endif
   /* The next eight's own coordinates, for the perspective-correct ones: a
    * u of -1 has the affine ones above */
   int32_t pct_u[8], pct_v[8];
   bool    pct;
#ifdef GPU_TABLE_WALK
   /* The 16 colours of 4 bit texels, their low bytes and their high ones,
    * where they are looked up eight at a time (gpu_texel_walk_table) */
#if defined(__SSE2__)
   __m128i clut_lo, clut_hi;
#else
   uint8x8x2_t clut_lo, clut_hi;
#endif
   bool    table, steep;
   bool    wide;     /* sixteen texels are of three lines at most, as a rule */
#endif
} gpu_texel_walk;

/* The next eight pixels' texture coordinates, windowed, and on past them */
#if defined(__SSE2__)
typedef __m128i gpu_lanes4;
#define GPU_WALK_COORDS(t, x0, x1, y0, y1) \
   do { \
      __m128i u0_ = _mm_srli_epi32((t)->u0, 24), u1_ = _mm_srli_epi32((t)->u1, 24); \
      __m128i v0_ = _mm_srli_epi32((t)->v0, 24), v1_ = _mm_srli_epi32((t)->v1, 24); \
      if ((t)->pct) \
      { \
         const __m128i pu0_ = _mm_loadu_si128((const __m128i*)&(t)->pct_u[0]); \
         const __m128i pu1_ = _mm_loadu_si128((const __m128i*)&(t)->pct_u[4]); \
         const __m128i pv0_ = _mm_loadu_si128((const __m128i*)&(t)->pct_v[0]); \
         const __m128i pv1_ = _mm_loadu_si128((const __m128i*)&(t)->pct_v[4]); \
         const __m128i a0_  = _mm_srai_epi32(pu0_, 31), a1_ = _mm_srai_epi32(pu1_, 31); \
         u0_ = _mm_or_si128(_mm_and_si128(a0_, u0_), _mm_andnot_si128(a0_, pu0_)); \
         u1_ = _mm_or_si128(_mm_and_si128(a1_, u1_), _mm_andnot_si128(a1_, pu1_)); \
         v0_ = _mm_or_si128(_mm_and_si128(a0_, v0_), _mm_andnot_si128(a0_, pv0_)); \
         v1_ = _mm_or_si128(_mm_and_si128(a1_, v1_), _mm_andnot_si128(a1_, pv1_)); \
      } \
      (x0) = _mm_add_epi32(_mm_and_si128(u0_, (t)->x_and), (t)->x_add); \
      (x1) = _mm_add_epi32(_mm_and_si128(u1_, (t)->x_and), (t)->x_add); \
      (y0) = _mm_add_epi32(_mm_and_si128(v0_, (t)->y_and), (t)->y_add); \
      (y1) = _mm_add_epi32(_mm_and_si128(v1_, (t)->y_and), (t)->y_add); \
   } while (0)
#define GPU_WALK_ON(t) \
   do { \
      (t)->u0 = _mm_add_epi32((t)->u0, (t)->du8); \
      (t)->u1 = _mm_add_epi32((t)->u1, (t)->du8); \
      (t)->v0 = _mm_add_epi32((t)->v0, (t)->dv8); \
      (t)->v1 = _mm_add_epi32((t)->v1, (t)->dv8); \
   } while (0)
#else
typedef uint32x4_t gpu_lanes4;
#define GPU_WALK_COORDS(t, x0, x1, y0, y1) \
   do { \
      uint32x4_t u0_ = vshrq_n_u32((t)->u0, 24), u1_ = vshrq_n_u32((t)->u1, 24); \
      uint32x4_t v0_ = vshrq_n_u32((t)->v0, 24), v1_ = vshrq_n_u32((t)->v1, 24); \
      if ((t)->pct) \
      { \
         const int32x4_t  pu0_ = vld1q_s32(&(t)->pct_u[0]); \
         const int32x4_t  pu1_ = vld1q_s32(&(t)->pct_u[4]); \
         const uint32x4_t a0_  = vcltq_s32(pu0_, vdupq_n_s32(0)); \
         const uint32x4_t a1_  = vcltq_s32(pu1_, vdupq_n_s32(0)); \
         u0_ = vbslq_u32(a0_, u0_, vreinterpretq_u32_s32(pu0_)); \
         u1_ = vbslq_u32(a1_, u1_, vreinterpretq_u32_s32(pu1_)); \
         v0_ = vbslq_u32(a0_, v0_, vreinterpretq_u32_s32(vld1q_s32(&(t)->pct_v[0]))); \
         v1_ = vbslq_u32(a1_, v1_, vreinterpretq_u32_s32(vld1q_s32(&(t)->pct_v[4]))); \
      } \
      (x0) = vaddq_u32(vandq_u32(u0_, (t)->x_and), (t)->x_add); \
      (x1) = vaddq_u32(vandq_u32(u1_, (t)->x_and), (t)->x_add); \
      (y0) = vaddq_u32(vandq_u32(v0_, (t)->y_and), (t)->y_add); \
      (y1) = vaddq_u32(vandq_u32(v1_, (t)->y_and), (t)->y_add); \
   } while (0)
#define GPU_WALK_ON(t) \
   do { \
      (t)->u0 = vaddq_u32((t)->u0, (t)->du8); \
      (t)->u1 = vaddq_u32((t)->u1, (t)->du8); \
      (t)->v0 = vaddq_u32((t)->v0, (t)->dv8); \
      (t)->v1 = vaddq_u32((t)->v1, (t)->dv8); \
   } while (0)
#endif

/* Four texels' lines and places (gpu_texel_line's index, 16 bytes each) */
#if defined(__SSE2__)
#define GPU_TEXEL_PLACE(l, x, y) \
   do { \
      const __m128i gro_ = _mm_add_epi32(_mm_slli_epi32((y), 10), \
            _mm_and_si128(_mm_srli_epi32((x), 2 - MO_LIT), m10)); \
      const __m128i idx_ = (MO_LIT == 0) \
         ? _mm_or_si128(_mm_and_si128(_mm_slli_epi32(gro_, 2), _mm_set1_epi32(0x3 << 4)), \
               _mm_and_si128(_mm_srli_epi32(gro_, 4), _mm_set1_epi32(0xFC << 4))) \
         : _mm_or_si128(_mm_and_si128(_mm_slli_epi32(gro_, 2), _mm_set1_epi32(0x7 << 4)), \
               _mm_and_si128(_mm_srli_epi32(gro_, 3), _mm_set1_epi32(0xF8 << 4))); \
      const __m128i in_  = (MO_LIT == 0) \
         ? _mm_and_si128(_mm_srli_epi32((x), 1), _mm_set1_epi32(7)) \
         : (MO_LIT == 1) ? _mm_and_si128((x), _mm_set1_epi32(7)) \
         : _mm_and_si128(_mm_slli_epi32((x), 1), _mm_set1_epi32(6)); \
      _mm_storeu_si128((__m128i*)&line[l], _mm_andnot_si128(_mm_set1_epi32(3), gro_)); \
      _mm_storeu_si128((__m128i*)&at[l], _mm_or_si128(idx_, in_)); \
      if (MO_LIT == 0) \
         _mm_storeu_si128((__m128i*)&up[l], \
               _mm_and_si128(_mm_slli_epi32((x), 2), _mm_set1_epi32(4))); \
   } while (0)
#else
#define GPU_TEXEL_PLACE(l, x, y) \
   do { \
      const uint32x4_t gro_ = vaddq_u32(vshlq_n_u32((y), 10), \
            vandq_u32(vshlq_u32((x), sh), m10)); \
      const uint32x4_t idx_ = (MO_LIT == 0) \
         ? vorrq_u32(vandq_u32(vshlq_n_u32(gro_, 2), vdupq_n_u32(0x3 << 4)), \
               vandq_u32(vshrq_n_u32(gro_, 4), vdupq_n_u32(0xFC << 4))) \
         : vorrq_u32(vandq_u32(vshlq_n_u32(gro_, 2), vdupq_n_u32(0x7 << 4)), \
               vandq_u32(vshrq_n_u32(gro_, 3), vdupq_n_u32(0xF8 << 4))); \
      const uint32x4_t in_  = (MO_LIT == 0) \
         ? vandq_u32(vshrq_n_u32((x), 1), vdupq_n_u32(7)) \
         : (MO_LIT == 1) ? vandq_u32((x), vdupq_n_u32(7)) \
         : vandq_u32(vshlq_n_u32((x), 1), vdupq_n_u32(6)); \
      vst1q_u32(&line[l], vbicq_u32(gro_, vdupq_n_u32(3))); \
      vst1q_u32(&at[l], vorrq_u32(idx_, in_)); \
      if (MO_LIT == 0) \
         vst1q_u32(&up[l], vandq_u32(vshlq_n_u32((x), 2), vdupq_n_u32(4))); \
   } while (0)
#endif
typedef char gpu_texel_entry_is_16_bytes[sizeof(PS_GPU_TexCache_t) == 16 ? 1 : -1];

static INLINE void gpu_steps(i_steps *s, const uint32_t d)
{
#if defined(__SSE2__)
   const __m128i d1 = _mm_set1_epi32((int)d);
   const __m128i d2 = _mm_slli_epi32(d1, 1);
   const __m128i d4 = _mm_slli_epi32(d1, 2);
   _mm_storeu_si128((__m128i*)s->first, _mm_add_epi32(_mm_slli_epi64(d1, 32),
            _mm_slli_si128(d2, 8)));
   _mm_storeu_si128((__m128i*)s->four, d4);
   _mm_storeu_si128((__m128i*)s->eight, _mm_slli_epi32(d1, 3));
#else
   static const uint32_t k[4] = { 0, 1, 2, 3 };
   vst1q_u32(s->first, vmulq_n_u32(vld1q_u32(k), d));
   vst1q_u32(s->four, vdupq_n_u32(d * 4u));
   vst1q_u32(s->eight, vdupq_n_u32(d * 8u));
#endif
}

static void gpu_span_steps(i_deltas *idl, const int gouraud,
      const int textured)
{
   if (textured)
   {
      gpu_steps(&idl->u, idl->du_dx);
      gpu_steps(&idl->v, idl->dv_dx);
   }
   if (gouraud)
   {
      gpu_steps(&idl->r, idl->dr_dx);
      gpu_steps(&idl->g, idl->dg_dx);
      gpu_steps(&idl->b, idl->db_dx);
   }
}

/* A row's interpolants from those of the row before, or after it. What is
 * written in one piece here is read in one there: a load of what two stores
 * wrote waits for both. */
typedef char gpu_group_has_uvrg_first[offsetof(i_group, g) == 12
   && offsetof(i_deltas, dg_dy) == offsetof(i_deltas, du_dy) + 12 ? 1 : -1];
GPU_SPAN_INLINE void gpu_row_next(i_group *ig, const i_deltas *idl,
      const int down, const int gouraud)
{
#if defined(__SSE2__)
   const __m128i at = _mm_loadu_si128((const __m128i*)&ig->u);
   const __m128i dy = _mm_loadu_si128((const __m128i*)&idl->du_dy);
   _mm_storeu_si128((__m128i*)&ig->u, down ? _mm_add_epi32(at, dy)
         : _mm_sub_epi32(at, dy));
#else
   const uint32x4_t at = vld1q_u32(&ig->u);
   const uint32x4_t dy = vld1q_u32(&idl->du_dy);
   vst1q_u32(&ig->u, down ? vaddq_u32(at, dy) : vsubq_u32(at, dy));
#endif
   if (gouraud)
      ig->b += down ? idl->db_dy : 0u - idl->db_dy;
}

/* (all four are added) */
GPU_SPAN_INLINE void gpu_rows_start(i_deltas *idl, const int gouraud,
      const int textured)
{
   if (!gouraud)
      idl->dr_dy = idl->dg_dy = 0;
   if (!textured)
      idl->du_dy = idl->dv_dy = 0;
}

GPU_SPAN_INLINE void gpu_group_copy(i_group *ig, const i_group *from, const bool pct)
{
#if defined(__SSE2__)
   _mm_storeu_si128((__m128i*)&ig->u, _mm_loadu_si128((const __m128i*)&from->u));
#else
   vst1q_u32(&ig->u, vld1q_u32(&from->u));
#endif
   ig->b = from->b;
   if (pct)
   {
      ig->pct_inv_w    = from->pct_inv_w;
      ig->pct_u_over_w = from->pct_u_over_w;
      ig->pct_v_over_w = from->pct_v_over_w;
   }
}
#define GPU_ROWS_START(idl, gouraud, textured) gpu_rows_start(idl, gouraud, textured)
#define GPU_ROW_NEXT(ig, idl, down, SUFFIX, gouraud) gpu_row_next(ig, idl, down, gouraud)
#define GPU_GROUP_COPY(ig, from, pct) gpu_group_copy(ig, from, pct)

/* An interpolant's value at each of eight pixels */
#if defined(__SSE2__)
#define GPU_STEP_LOAD(from) _mm_loadu_si128((const __m128i*)(from))
#define GPU_LANES(lo, hi, base, steps) \
   do { \
      (lo) = _mm_add_epi32(_mm_set1_epi32((int)(base)), \
            GPU_STEP_LOAD((steps)->first)); \
      (hi) = _mm_add_epi32((lo), GPU_STEP_LOAD((steps)->four)); \
   } while (0)
#else
#define GPU_STEP_LOAD(from) vld1q_u32(from)
#define GPU_LANES(lo, hi, base, steps) \
   do { \
      (lo) = vaddq_u32(vdupq_n_u32(base), GPU_STEP_LOAD((steps)->first)); \
      (hi) = vaddq_u32((lo), GPU_STEP_LOAD((steps)->four)); \
   } while (0)
#endif

/* What modulating texels by 80h does with a dither: (8 * channel + d) >> 3,
 * no less than 0, which is one less where d (-4..3) is negative and the
 * channel is not 0 */
GPU_SPAN_INLINE gpu_texels gpu_texels_dither(const gpu_texels t,
#if defined(__SSE2__)
      const __m128i d)
{
   const __m128i low = _mm_set1_epi16(0x3DEF); /* all bits but each top one */
   /* a channel's top bit: any of its bits is set */
   const __m128i any = _mm_or_si128(t, _mm_add_epi16(_mm_and_si128(t, low), low));
   return _mm_sub_epi16(t, _mm_and_si128(_mm_srai_epi16(d, 15),
            _mm_and_si128(_mm_srli_epi16(any, 4), _mm_set1_epi16(0x0421))));
}
#else
      const int16x8_t d)
{
   const uint16x8_t low = vdupq_n_u16(0x3DEF);
   const uint16x8_t any = vorrq_u16(t, vaddq_u16(vandq_u16(t, low), low));
   return vsubq_u16(t, vandq_u16(vreinterpretq_u16_s16(vshrq_n_s16(d, 15)),
            vandq_u16(vshrq_n_u16(any, 4), vdupq_n_u16(0x0421))));
}
#endif

#ifdef GPU_TABLE_WALK
/* The CLUT's first 16 colours, their low bytes and their high ones */
#if defined(__SSE2__)
#define GPU_CLUT_BYTES(gpu, lo, hi) \
   do { \
      const __m128i c0_  = _mm_loadu_si128((const __m128i*)&(gpu)->CLUT_Cache[0]); \
      const __m128i c1_  = _mm_loadu_si128((const __m128i*)&(gpu)->CLUT_Cache[8]); \
      const __m128i low_ = _mm_set1_epi16(0xFF); \
      (lo) = _mm_packus_epi16(_mm_and_si128(c0_, low_), _mm_and_si128(c1_, low_)); \
      (hi) = _mm_packus_epi16(_mm_srli_epi16(c0_, 8), _mm_srli_epi16(c1_, 8)); \
   } while (0)
#else
#define GPU_CLUT_BYTES(gpu, lo, hi) \
   do { \
      const uint8x16x2_t c_ = vld2q_u8((const uint8_t*)(gpu)->CLUT_Cache); \
      (lo).val[0] = vget_low_u8(c_.val[0]); \
      (lo).val[1] = vget_high_u8(c_.val[0]); \
      (hi).val[0] = vget_low_u8(c_.val[1]); \
      (hi).val[1] = vget_high_u8(c_.val[1]); \
   } while (0)
#endif
#endif

/* What the rows of a triangle share */
GPU_SPAN_INLINE void gpu_texel_walk_start(const PS_GPU *gpu, gpu_texel_walk *t,
      const i_deltas *idl, const bool pct, const int MO_LIT, const int TRACK)
{
#ifdef GPU_TABLE_WALK
   /* Eight texels are of three lines at most, as a rule, where what the
    * span goes down the texture and across its lines, of 16 texels, 8 or 4,
    * comes to no more than 5/16 of a line a pixel. 8 bit ones, which do not
    * gain by a third, are of two with 3/16. */
   if (!TRACK)
   {
      const uint32_t down   = (idl->dv_dx >> 31) ? 0u - idl->dv_dx : idl->dv_dx;
      const uint32_t across = (idl->du_dx >> 31) ? 0u - idl->du_dx : idl->du_dx;
      t->table = gpu_has_table;
      t->steep = down + (across >> (4 - MO_LIT))
         > (MO_LIT == 1 ? 3u << 20 : 5u << 20);
      t->wide  = down + (across >> (4 - MO_LIT)) <= (5u << 19);
      if (MO_LIT == 0 && t->table)
      {
         GPU_CLUT_BYTES(gpu, t->clut_lo, t->clut_hi);
      }
   }
#endif
   t->du8   = GPU_STEP_LOAD(idl->u.eight);
   t->dv8   = GPU_STEP_LOAD(idl->v.eight);
   t->pct   = pct;
#if defined(__SSE2__)
   t->x_and = _mm_set1_epi32((int)gpu->SUCV.TWX_AND);
   t->x_add = _mm_set1_epi32((int)gpu->SUCV.TWX_ADD);
   t->y_and = _mm_set1_epi32((int)gpu->SUCV.TWY_AND);
   t->y_add = _mm_set1_epi32((int)gpu->SUCV.TWY_ADD);
#else
   t->x_and = vdupq_n_u32(gpu->SUCV.TWX_AND);
   t->x_add = vdupq_n_u32(gpu->SUCV.TWX_ADD);
   t->y_and = vdupq_n_u32(gpu->SUCV.TWY_AND);
   t->y_add = vdupq_n_u32(gpu->SUCV.TWY_ADD);
#endif
}

/* A row's first eight pixels */
GPU_SPAN_INLINE void gpu_texel_walk_row(gpu_texel_walk *t, const i_group *ig,
      const i_deltas *idl)
{
   GPU_LANES(t->u0, t->u1, ig->u, &idl->u);
   GPU_LANES(t->v0, t->v1, ig->v, &idl->v);
}

/* A register's worth of texels is put together in two general ones where
 * those have 64 bits, not in memory: a load of what eight stores wrote
 * waits for all of them */
#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
#define GPU_TEXELS_IN_REGS
#endif

/* One lane's texel, its line in the cache first */
GPU_SPAN_INLINE uint32_t gpu_texel_of(PS_GPU *gpu, const uint32_t line,
      const uint32_t place, const uint32_t up, const int MO_LIT, const int TRACK)
{
   const uint8_t *from = (const uint8_t*)gpu->TexCache + place;

   if (TRACK || gpu->TexCache[place >> 4].Tag != line)
      gpu_texel_line(gpu, line, MO_LIT, TRACK);
   if (MO_LIT == 0)
      return gpu->CLUT_Cache[(*from >> up) & 0xF];
   if (MO_LIT == 1)
      return gpu->CLUT_Cache[*from];
   return *(const uint16_t*)from;
}

#define GPU_TEXEL_OF(l) \
   gpu_texel_of(gpu, line[l], at[l], MO_LIT == 0 ? up[l] : 0, MO_LIT, TRACK)

GPU_SPAN_INLINE gpu_texels gpu_texel_walk_run(PS_GPU *gpu, gpu_texel_walk *t,
      const int n, const int MO_LIT, const int TRACK)
{
   /* The line, and the texel's place in TexCache: 16 bytes an entry, its
    * four halfwords first. With 4 bits a texel also how far up in the byte */
   uint32_t line[8], at[8], up[8];
   int      l;
#ifdef GPU_TEXELS_IN_REGS
   uint64_t half[2];
#else
   uint16_t tex[8];
#endif

   {
#if defined(__SSE2__)
      const __m128i m10 = _mm_set1_epi32(1023);
#else
      const uint32x4_t m10 = vdupq_n_u32(1023);
      const int32x4_t  sh  = vdupq_n_s32(-(2 - MO_LIT));
#endif
      gpu_lanes4 x0, x1, y0, y1;
      GPU_WALK_COORDS(t, x0, x1, y0, y1);
      GPU_TEXEL_PLACE(0, x0, y0);
      GPU_TEXEL_PLACE(4, x1, y1);
      GPU_WALK_ON(t);
   }

#ifdef GPU_TEXELS_IN_REGS
   if (n == 8)
   {
      half[0]  = GPU_TEXEL_OF(0);
      half[0] |= GPU_TEXEL_OF(1) << 16;
      half[0] |= (uint64_t)GPU_TEXEL_OF(2) << 32;
      half[0] |= (uint64_t)GPU_TEXEL_OF(3) << 48;
      half[1]  = GPU_TEXEL_OF(4);
      half[1] |= GPU_TEXEL_OF(5) << 16;
      half[1] |= (uint64_t)GPU_TEXEL_OF(6) << 32;
      half[1] |= (uint64_t)GPU_TEXEL_OF(7) << 48;
   }
   else
   {
      uint64_t acc = 0;
      half[0] = 0;
      half[1] = 0;
      for (l = 0; l < n; l++)
      {
         acc = (acc >> 16) | ((uint64_t)GPU_TEXEL_OF(l) << 48);
         if (l == 3)
            half[0] = acc;
      }
      /* (the lowest lane is the first texel; what fell out is of the half
       * before) */
      if (n & 3)
         half[n >> 2] = acc >> (16 * (4 - (n & 3)));
   }
#else
   for (l = 0; l < n; l++)
      tex[l] = (uint16_t)GPU_TEXEL_OF(l);
   for (; l < 8; l++)
      tex[l] = 0;
#endif
   gpu->last_tex_c = NULL; /* its entry may hold another line now */

#ifdef GPU_TEXELS_IN_REGS
#if defined(__SSE2__)
   return _mm_unpacklo_epi64(_mm_cvtsi64_si128((int64_t)half[0]),
         _mm_cvtsi64_si128((int64_t)half[1]));
#else
   return vcombine_u16(vcreate_u16(half[0]), vcreate_u16(half[1]));
#endif
#elif defined(__SSE2__)
   return _mm_loadu_si128((const __m128i*)tex);
#else
   return vld1q_u16(tex);
#endif
}

/* One of each for all the spans, which call it for every eight pixels */
#if defined(_MSC_VER)
#define GPU_TEXEL_WALK static __declspec(noinline) gpu_texels
#elif defined(__GNUC__)
#define GPU_TEXEL_WALK static __attribute__((noinline)) gpu_texels
#else
#define GPU_TEXEL_WALK static gpu_texels
#endif
#define DEFINE_gpu_texel_walk(SUFFIX, MO_LIT, TRACK_LIT) \
GPU_TEXEL_WALK gpu_texel_walk_##SUFFIX(PS_GPU *gpu, gpu_texel_walk *t, int n) \
{ \
   return gpu_texel_walk_run(gpu, t, n, MO_LIT, TRACK_LIT); \
}
DEFINE_gpu_texel_walk(MO0, 0, 0)
DEFINE_gpu_texel_walk(MO1, 1, 0)
DEFINE_gpu_texel_walk(MO2, 2, 0)
#ifdef GPU_HAVE_THREAD
DEFINE_gpu_texel_walk(MO0_tk, 0, 1)
DEFINE_gpu_texel_walk(MO1_tk, 1, 1)
DEFINE_gpu_texel_walk(MO2_tk, 2, 1)
#endif

#ifdef GPU_TABLE_WALK
/* gpu_texel_walk_MO0() with the colours looked up eight at a time. The bytes
 * the texels are in come from the cache one by one, each from any line. */
GPU_TABLE_TARGET GPU_TEXEL_WALK gpu_texel_walk_steep(PS_GPU *gpu,
      gpu_texel_walk *t, int n)
{
   enum { MO_LIT = 0 };
   uint32_t line[8], at[8], up[8];
   uint64_t bytes = 0;
   gpu_lanes4 x0, x1, y0, y1;
   int      l;
#if defined(__SSE2__)
   const __m128i m10 = _mm_set1_epi32(1023), m4 = _mm_set1_epi8(0xF);
   const __m128i one = _mm_set1_epi32(1);
   __m128i  b, odd;
#else
   const uint32x4_t m10 = vdupq_n_u32(1023), one = vdupq_n_u32(1);
   const int32x4_t  sh  = vdupq_n_s32(-2);
   uint8x8_t b, odd;
#endif

   GPU_WALK_COORDS(t, x0, x1, y0, y1);
   GPU_TEXEL_PLACE(0, x0, y0);
   GPU_TEXEL_PLACE(4, x1, y1);
   GPU_WALK_ON(t);
   (void)up;
#define GPU_TEXEL_BYTE(l) \
   do { \
      if (gpu->TexCache[at[l] >> 4].Tag != line[l]) \
         gpu_texel_line(gpu, line[l], 0, 0); \
      bytes |= (uint64_t)((const uint8_t*)gpu->TexCache)[at[l]] << (8 * (l)); \
   } while (0)
   if (n == 8)
   {
      GPU_TEXEL_BYTE(0);
      GPU_TEXEL_BYTE(1);
      GPU_TEXEL_BYTE(2);
      GPU_TEXEL_BYTE(3);
      GPU_TEXEL_BYTE(4);
      GPU_TEXEL_BYTE(5);
      GPU_TEXEL_BYTE(6);
      GPU_TEXEL_BYTE(7);
   }
   else
      for (l = 0; l < n; l++)
         GPU_TEXEL_BYTE(l);
#undef GPU_TEXEL_BYTE
   gpu->last_tex_c = NULL; /* its entry may hold another line now */

   /* Which half of the byte, then its colour */
#if defined(__SSE2__)
   odd = _mm_packs_epi32(_mm_cmpeq_epi32(_mm_and_si128(x0, one), one),
         _mm_cmpeq_epi32(_mm_and_si128(x1, one), one));
   odd = _mm_packs_epi16(odd, odd);
   b   = _mm_loadl_epi64((const __m128i*)&bytes);
   b   = _mm_and_si128(m4, _mm_or_si128(_mm_andnot_si128(odd, b),
            _mm_and_si128(odd, _mm_srli_epi16(b, 4))));
   return _mm_and_si128(_mm_loadu_si128((const __m128i*)&gpu_lane_mask[8 - n]),
         _mm_unpacklo_epi8(_mm_shuffle_epi8(t->clut_lo, b),
            _mm_shuffle_epi8(t->clut_hi, b)));
#else
   odd = vmovn_u16(vcombine_u16(vmovn_u32(vtstq_u32(x0, one)),
            vmovn_u32(vtstq_u32(x1, one))));
   b   = vcreate_u8(bytes);
   b   = vbsl_u8(odd, vshr_n_u8(b, 4), vand_u8(b, vdup_n_u8(0xF)));
   return vandq_u16(vld1q_u16(&gpu_lane_mask[8 - n]),
         vorrq_u16(vmovl_u8(vtbl2_u8(t->clut_lo, b)),
            vshll_n_u8(vtbl2_u8(t->clut_hi, b), 8)));
#endif
}

/* The entry of the third line of eight texels, or NULL where two of the three
 * have one entry and take each other's place */
GPU_SPAN_INLINE const struct TexCache_t *gpu_texel_third(PS_GPU *gpu,
      const uint32_t first, const uint32_t last, const uint32_t mid,
      const int MO_LIT)
{
   const uint32_t i0 = gpu_texel_index(first, MO_LIT);
   const uint32_t i1 = gpu_texel_index(last, MO_LIT);
   const uint32_t i2 = gpu_texel_index(mid, MO_LIT);

   if (i0 == i1 || i0 == i2 || i1 == i2)
      return NULL;
   return gpu_texel_line(gpu, mid, MO_LIT, 0);
}

/* gpu_texel_walk_MO0() with the texels, and then their colours, looked up
 * eight at a time: a line of the cache is 16 texels, and the CLUT 16 colours
 * of two bytes, each what one byte shuffle picks from. For texels of the
 * first one's line, the last one's and one more, all in the cache at once; what else
 * there is that function does. */
GPU_TABLE_TARGET GPU_TEXEL_WALK gpu_texel_walk_table(PS_GPU *gpu,
      gpu_texel_walk *t, int n)
{
   uint32_t line[8];
   uint32_t first, last;
   const struct TexCache_t *c0, *c1, *c2 = NULL;
   int      l;
#if defined(__SSE2__)
   const __m128i m10 = _mm_set1_epi32(1023), three = _mm_set1_epi32(3);
   const __m128i m4  = _mm_set1_epi8(0xF);
   const __m128i on  = _mm_loadu_si128((const __m128i*)&gpu_lane_mask[8 - n]);
   __m128i u0, u1, v0, v1, l0, l1, w, is0, is1, is2, at, b, texel;

   GPU_WALK_COORDS(t, u0, u1, v0, v1);
   l0 = _mm_andnot_si128(three, _mm_add_epi32(_mm_slli_epi32(v0, 10),
            _mm_and_si128(_mm_srli_epi32(u0, 2), m10)));
   l1 = _mm_andnot_si128(three, _mm_add_epi32(_mm_slli_epi32(v1, 10),
            _mm_and_si128(_mm_srli_epi32(u1, 2), m10)));
   _mm_storeu_si128((__m128i*)&line[0], l0);
   _mm_storeu_si128((__m128i*)&line[4], l1);
   first = line[0];
   last  = line[n - 1];
   w     = _mm_set1_epi32((int)first);
   is0   = _mm_packs_epi32(_mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w));
   w     = _mm_set1_epi32((int)last);
   is1   = _mm_packs_epi32(_mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w));
   is2   = _mm_andnot_si128(_mm_or_si128(is0, is1), on);
   l     = _mm_movemask_epi8(is2);
   if (MDFN_UNLIKELY(l))
   {
      const uint32_t mid = line[compat_ctz((unsigned)l) >> 1];
      w = _mm_set1_epi32((int)mid);
      if (_mm_movemask_epi8(_mm_andnot_si128(_mm_packs_epi32(
                     _mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w)), is2))
            || !(c2 = gpu_texel_third(gpu, first, last, mid, 0)))
         return gpu_texel_walk_steep(gpu, t, n);
   }
#else
   const uint32x4_t m10 = vdupq_n_u32(1023), three = vdupq_n_u32(3);
   const uint16x8_t on  = vld1q_u16(&gpu_lane_mask[8 - n]);
   uint32x4_t u0, u1, v0, v1, l0, l1, w;
   uint16x8_t is0, is1, is2;
   uint8x8_t  at, b, texel;
   uint8x8x2_t of;
   uint64_t left;

   GPU_WALK_COORDS(t, u0, u1, v0, v1);
   l0 = vbicq_u32(vaddq_u32(vshlq_n_u32(v0, 10), vandq_u32(vshrq_n_u32(u0, 2), m10)), three);
   l1 = vbicq_u32(vaddq_u32(vshlq_n_u32(v1, 10), vandq_u32(vshrq_n_u32(u1, 2), m10)), three);
   vst1q_u32(&line[0], l0);
   vst1q_u32(&line[4], l1);
   first = line[0];
   last  = line[n - 1];
   w     = vdupq_n_u32(first);
   is0   = vcombine_u16(vmovn_u32(vceqq_u32(l0, w)), vmovn_u32(vceqq_u32(l1, w)));
   w     = vdupq_n_u32(last);
   is1   = vcombine_u16(vmovn_u32(vceqq_u32(l0, w)), vmovn_u32(vceqq_u32(l1, w)));
   is2   = vbicq_u16(on, vorrq_u16(is0, is1));
   left  = vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(is2)), 0);
   if (left)
   {
      uint32_t mid;
      for (l = 1; !((left >> (8 * l)) & 1); l++);
      mid = line[l];
      w   = vdupq_n_u32(mid);
      if (vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(vbicq_u16(is2,
                        vcombine_u16(vmovn_u32(vceqq_u32(l0, w)),
                           vmovn_u32(vceqq_u32(l1, w)))))), 0)
            || !(c2 = gpu_texel_third(gpu, first, last, mid, 0)))
         return gpu_texel_walk_steep(gpu, t, n);
   }
#endif
   c0 = gpu_texel_line(gpu, first, 0, 0);
   c1 = c0;
   if (last != first)
   {
      /* (one entry for both: each takes the other's place) */
      if (c0 == &gpu->TexCache[gpu_texel_index(last, 0)])
         return gpu_texel_walk_steep(gpu, t, n);
      c1 = gpu_texel_line(gpu, last, 0, 0);
   }
   gpu->last_tex_c = NULL; /* its entry may hold another line now */

   GPU_WALK_ON(t);
#if defined(__SSE2__)
   /* The texel's place in its line; one of 80h and more picks 0 */
   at    = _mm_and_si128(_mm_packs_epi32(u0, u1), _mm_set1_epi16(0xF));
   b     = _mm_loadl_epi64((const __m128i*)c0->Data);
   b     = _mm_unpacklo_epi8(_mm_and_si128(b, m4),
         _mm_and_si128(_mm_srli_epi16(b, 4), m4));
   texel = _mm_shuffle_epi8(b, _mm_packs_epi16(_mm_or_si128(at,
               _mm_andnot_si128(is0, _mm_set1_epi16(-128))), at));
   b     = _mm_loadl_epi64((const __m128i*)c1->Data);
   b     = _mm_unpacklo_epi8(_mm_and_si128(b, m4),
         _mm_and_si128(_mm_srli_epi16(b, 4), m4));
   texel = _mm_or_si128(texel, _mm_shuffle_epi8(b, _mm_packs_epi16(_mm_or_si128(at,
                  _mm_andnot_si128(is1, _mm_set1_epi16(-128))), at)));
   if (c2)
   {
      b     = _mm_loadl_epi64((const __m128i*)c2->Data);
      b     = _mm_unpacklo_epi8(_mm_and_si128(b, m4),
            _mm_and_si128(_mm_srli_epi16(b, 4), m4));
      texel = _mm_or_si128(texel, _mm_shuffle_epi8(b, _mm_packs_epi16(_mm_or_si128(at,
                     _mm_andnot_si128(is2, _mm_set1_epi16(-128))), at)));
   }
   return _mm_and_si128(on, _mm_unpacklo_epi8(
            _mm_shuffle_epi8(t->clut_lo, texel), _mm_shuffle_epi8(t->clut_hi, texel)));
#else
   at    = vand_u8(vmovn_u16(vcombine_u16(vmovn_u32(u0), vmovn_u32(u1))), vdup_n_u8(0xF));
   b     = vld1_u8((const uint8_t*)c0->Data);
   of    = vzip_u8(vand_u8(b, vdup_n_u8(0xF)), vshr_n_u8(b, 4));
   texel = vand_u8(vtbl2_u8(of, at), vmovn_u16(is0));
   b     = vld1_u8((const uint8_t*)c1->Data);
   of    = vzip_u8(vand_u8(b, vdup_n_u8(0xF)), vshr_n_u8(b, 4));
   texel = vorr_u8(texel, vand_u8(vtbl2_u8(of, at), vmovn_u16(is1)));
   if (c2)
   {
      b     = vld1_u8((const uint8_t*)c2->Data);
      of    = vzip_u8(vand_u8(b, vdup_n_u8(0xF)), vshr_n_u8(b, 4));
      texel = vorr_u8(texel, vand_u8(vtbl2_u8(of, at), vmovn_u16(is2)));
   }
   return vandq_u16(on, vorrq_u16(vmovl_u8(vtbl2_u8(t->clut_lo, texel)),
            vshll_n_u8(vtbl2_u8(t->clut_hi, texel), 8)));
#endif
}

/* The same for texels of 8 and 16 bits: two lines of those are the 16 bytes
 * a shuffle picks from, and a line between them takes another. 8 bit ones' colours are then looked up one by one. */
GPU_TABLE_TARGET GPU_SPAN_INLINE gpu_texels gpu_texel_walk_lines(PS_GPU *gpu,
      gpu_texel_walk *t, const int n, const int MO_LIT)
{
   uint32_t line[8];
   int      l;
   uint32_t first, last;
   const struct TexCache_t *c0, *c1, *c2 = NULL;
#if defined(__SSE2__)
   const __m128i m10 = _mm_set1_epi32(1023), three = _mm_set1_epi32(3);
   const __m128i on  = _mm_loadu_si128((const __m128i*)&gpu_lane_mask[8 - n]);
   __m128i u0, u1, v0, v1, l0, l1, w, is0, is1, is2, at, two;

   GPU_WALK_COORDS(t, u0, u1, v0, v1);
   l0 = _mm_andnot_si128(three, _mm_add_epi32(_mm_slli_epi32(v0, 10),
            _mm_and_si128(_mm_srli_epi32(u0, 2 - MO_LIT), m10)));
   l1 = _mm_andnot_si128(three, _mm_add_epi32(_mm_slli_epi32(v1, 10),
            _mm_and_si128(_mm_srli_epi32(u1, 2 - MO_LIT), m10)));
   _mm_storeu_si128((__m128i*)&line[0], l0);
   _mm_storeu_si128((__m128i*)&line[4], l1);
   first = line[0];
   last  = line[n - 1];
   w     = _mm_set1_epi32((int)first);
   is0   = _mm_packs_epi32(_mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w));
   w     = _mm_set1_epi32((int)last);
   is1   = _mm_packs_epi32(_mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w));
   is2   = _mm_andnot_si128(_mm_or_si128(is0, is1), on);
   l     = _mm_movemask_epi8(is2);
   if (MO_LIT == 1 && l)
      return gpu_texel_walk_MO1(gpu, t, n);
   if (MDFN_UNLIKELY(l))
   {
      const uint32_t mid = line[compat_ctz((unsigned)l) >> 1];
      w = _mm_set1_epi32((int)mid);
      if (_mm_movemask_epi8(_mm_andnot_si128(_mm_packs_epi32(
                     _mm_cmpeq_epi32(l0, w), _mm_cmpeq_epi32(l1, w)), is2))
            || !(c2 = gpu_texel_third(gpu, first, last, mid, 2)))
         return gpu_texel_walk_MO2(gpu, t, n);
   }
#else
   const uint32x4_t m10 = vdupq_n_u32(1023), three = vdupq_n_u32(3);
   const int32x4_t  sh  = vdupq_n_s32(-(2 - MO_LIT));
   const uint16x8_t on  = vld1q_u16(&gpu_lane_mask[8 - n]);
   uint32x4_t u0, u1, v0, v1, l0, l1, w;
   uint16x8_t is0, is1, is2, at;
   uint8x8x2_t two;
   uint8x8_t texels;
   uint64_t left;

   GPU_WALK_COORDS(t, u0, u1, v0, v1);
   l0 = vbicq_u32(vaddq_u32(vshlq_n_u32(v0, 10), vandq_u32(vshlq_u32(u0, sh), m10)), three);
   l1 = vbicq_u32(vaddq_u32(vshlq_n_u32(v1, 10), vandq_u32(vshlq_u32(u1, sh), m10)), three);
   vst1q_u32(&line[0], l0);
   vst1q_u32(&line[4], l1);
   first = line[0];
   last  = line[n - 1];
   w     = vdupq_n_u32(first);
   is0   = vcombine_u16(vmovn_u32(vceqq_u32(l0, w)), vmovn_u32(vceqq_u32(l1, w)));
   w     = vdupq_n_u32(last);
   is1   = vcombine_u16(vmovn_u32(vceqq_u32(l0, w)), vmovn_u32(vceqq_u32(l1, w)));
   is2   = vbicq_u16(on, vorrq_u16(is0, is1));
   left  = vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(is2)), 0);
   if (MO_LIT == 1 && left)
      return gpu_texel_walk_MO1(gpu, t, n);
   if (left)
   {
      uint32_t mid;
      for (l = 1; !((left >> (8 * l)) & 1); l++);
      mid = line[l];
      w   = vdupq_n_u32(mid);
      if (vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(vbicq_u16(is2,
                        vcombine_u16(vmovn_u32(vceqq_u32(l0, w)),
                           vmovn_u32(vceqq_u32(l1, w)))))), 0)
            || !(c2 = gpu_texel_third(gpu, first, last, mid, 2)))
         return gpu_texel_walk_MO2(gpu, t, n);
   }
#endif
   c0 = gpu_texel_line(gpu, first, MO_LIT, 0);
   c1 = c0;
   if (last != first)
   {
      /* (one entry for both: each takes the other's place) */
      if (c0 == &gpu->TexCache[gpu_texel_index(last, MO_LIT)])
         return (MO_LIT == 1) ? gpu_texel_walk_MO1(gpu, t, n)
            : gpu_texel_walk_MO2(gpu, t, n);
      c1 = gpu_texel_line(gpu, last, MO_LIT, 0);
   }
   gpu->last_tex_c = NULL; /* its entry may hold another line now */

   GPU_WALK_ON(t);
#if defined(__SSE2__)
   /* The texel's place in the two lines */
   two = _mm_unpacklo_epi64(_mm_loadl_epi64((const __m128i*)c0->Data),
         _mm_loadl_epi64((const __m128i*)c1->Data));
   at  = _mm_and_si128(_mm_packs_epi32(u0, u1), _mm_set1_epi16(MO_LIT == 1 ? 7 : 3));
   if (MO_LIT == 2)
      at = _mm_add_epi16(at, at);
   at  = _mm_or_si128(at, _mm_andnot_si128(is0, _mm_set1_epi16(8)));
   if (MO_LIT == 2)
   {
      /* (both bytes of each) */
      at = _mm_or_si128(at, _mm_slli_epi16(at, 8));
      at  = _mm_add_epi16(at, _mm_set1_epi16(0x100));
      two = _mm_shuffle_epi8(two, at);
      if (c2)
         two = _mm_or_si128(_mm_andnot_si128(is2, two), _mm_and_si128(is2,
                  _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)c2->Data),
                     _mm_and_si128(at, _mm_set1_epi8(7)))));
      return _mm_and_si128(on, two);
   }
   at  = _mm_packs_epi16(at, at);
   two = _mm_shuffle_epi8(two, at);
   if (c2)
   {
      is2 = _mm_packs_epi16(is2, is2);
      two = _mm_or_si128(_mm_andnot_si128(is2, two), _mm_and_si128(is2,
               _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)c2->Data),
                  _mm_and_si128(at, _mm_set1_epi8(7)))));
   }
#else
   two.val[0] = vld1_u8((const uint8_t*)c0->Data);
   two.val[1] = vld1_u8((const uint8_t*)c1->Data);
   at  = vandq_u16(vcombine_u16(vmovn_u32(u0), vmovn_u32(u1)),
         vdupq_n_u16(MO_LIT == 1 ? 7 : 3));
   if (MO_LIT == 2)
      at = vaddq_u16(at, at);
   at  = vorrq_u16(at, vbicq_u16(vdupq_n_u16(8), is0));
   if (MO_LIT == 2)
   {
      const uint8x16_t both = vreinterpretq_u8_u16(vaddq_u16(
               vorrq_u16(at, vshlq_n_u16(at, 8)), vdupq_n_u16(0x100)));
      uint16x8_t texel = vreinterpretq_u16_u8(vcombine_u8(
               vtbl2_u8(two, vget_low_u8(both)),
               vtbl2_u8(two, vget_high_u8(both))));
      if (c2)
      {
         const uint8x8_t  c  = vld1_u8((const uint8_t*)c2->Data);
         const uint8x16_t in = vandq_u8(both, vdupq_n_u8(7));
         texel = vbslq_u16(is2, vreinterpretq_u16_u8(vcombine_u8(
                     vtbl1_u8(c, vget_low_u8(in)), vtbl1_u8(c, vget_high_u8(in)))),
               texel);
      }
      return vandq_u16(on, texel);
   }
   texels = vtbl2_u8(two, vmovn_u16(at));
   if (c2)
      texels = vbsl_u8(vmovn_u16(is2), vtbl1_u8(vld1_u8((const uint8_t*)c2->Data),
               vand_u8(vmovn_u16(at), vdup_n_u8(7))), texels);
#endif
   {
      const uint16_t *clut = gpu->CLUT_Cache;
#ifdef GPU_TEXELS_IN_REGS
#if defined(__SSE2__)
      const uint64_t b = (uint64_t)_mm_cvtsi128_si64(two);
#else
      const uint64_t b = vget_lane_u64(vreinterpret_u64_u8(texels), 0);
#endif
      const uint64_t lo = clut[b & 0xFF] | ((uint32_t)clut[(b >> 8) & 0xFF] << 16)
         | ((uint64_t)clut[(b >> 16) & 0xFF] << 32)
         | ((uint64_t)clut[(b >> 24) & 0xFF] << 48);
      const uint64_t hi = clut[(b >> 32) & 0xFF]
         | ((uint32_t)clut[(b >> 40) & 0xFF] << 16)
         | ((uint64_t)clut[(b >> 48) & 0xFF] << 32)
         | ((uint64_t)clut[b >> 56] << 48);
#if defined(__SSE2__)
      return _mm_and_si128(on, _mm_unpacklo_epi64(
               _mm_cvtsi64_si128((int64_t)lo), _mm_cvtsi64_si128((int64_t)hi)));
#else
      return vandq_u16(on, vcombine_u16(vcreate_u16(lo), vcreate_u16(hi)));
#endif
#else
      uint8_t  b[8];
      uint16_t tex[8];
#if defined(__SSE2__)
      _mm_storel_epi64((__m128i*)b, two);
#else
      vst1_u8(b, texels);
#endif
      for (l = 0; l < 8; l++)
         tex[l] = clut[b[l]];
#if defined(__SSE2__)
      return _mm_and_si128(on, _mm_loadu_si128((const __m128i*)tex));
#else
      return vandq_u16(on, vld1q_u16(tex));
#endif
#endif
   }
}
GPU_TABLE_TARGET GPU_TEXEL_WALK gpu_texel_walk_lines_MO1(PS_GPU *gpu,
      gpu_texel_walk *t, int n)
{
   return gpu_texel_walk_lines(gpu, t, n, 1);
}
GPU_TABLE_TARGET GPU_TEXEL_WALK gpu_texel_walk_lines_MO2(PS_GPU *gpu,
      gpu_texel_walk *t, int n)
{
   return gpu_texel_walk_lines(gpu, t, n, 2);
}
#endif

GPU_SPAN_INLINE gpu_texels gpu_texel_walk_next(PS_GPU *gpu, gpu_texel_walk *t,
      const int n, const int MO_LIT, const int TRACK)
{
#ifdef GPU_HAVE_THREAD
   if (TRACK)
      return (MO_LIT == 0) ? gpu_texel_walk_MO0_tk(gpu, t, n)
         : (MO_LIT == 1) ? gpu_texel_walk_MO1_tk(gpu, t, n)
         : gpu_texel_walk_MO2_tk(gpu, t, n);
#else
   (void)TRACK;
#endif
#ifdef GPU_TABLE_WALK
   if (MO_LIT == 0 && t->table)
      return t->steep ? gpu_texel_walk_steep(gpu, t, n)
         : gpu_texel_walk_table(gpu, t, n);
   if (MO_LIT != 0 && t->table && !t->steep)
      return (MO_LIT == 1) ? gpu_texel_walk_lines_MO1(gpu, t, n)
         : gpu_texel_walk_lines_MO2(gpu, t, n);
#endif
   return (MO_LIT == 0) ? gpu_texel_walk_MO0(gpu, t, n)
      : (MO_LIT == 1) ? gpu_texel_walk_MO1(gpu, t, n)
      : gpu_texel_walk_MO2(gpu, t, n);
}

#ifdef GPU_WIDE_SPANS
/* Sixteen pixels at a time: n of a span, a multiple of that, modulated by the
 * colour that starts at c. They are DrawSpanVec_T()'s from their texels on,
 * or gpu_shaded_row()'s, without texels. In gpu.c for all drawing files. */
typedef struct
{
   uint32_t c[3], d[3];    /* red, green and blue, and a pixel's step */
   const int16_t *dither;  /* for the first pixel, and on from there */
   uint32_t dither_at, dither_mask;
   uint16_t set;           /* MaskSetOR */
   int32_t  row_next;      /* i_deltas' */
} gpu_wide;

typedef void (*gpu_wide_fn)(uint16_t *row, const uint16_t *texels, int32_t n,
      const gpu_wide *s);
/* What a pixel is: the colour, a texel modulated by it, or the texel */
enum { GPU_WIDE_SHADED = 0, GPU_WIDE_MODULATED, GPU_WIDE_RAW };
/* by that, the blend mode + 1, and the mask test */
extern GPU_DRAW_LOCAL const gpu_wide_fn gpu_wide_fns[3][5][2];
#ifdef GPU_TABLE_WALK
GPU_DRAW_LOCAL void gpu_wide_walk_MO0(PS_GPU *gpu, gpu_texel_walk *t, uint16_t *out, int32_t n, i_group *ig, const i_deltas *idl);
GPU_DRAW_LOCAL void gpu_wide_walk_MO1(PS_GPU *gpu, gpu_texel_walk *t, uint16_t *out, int32_t n, i_group *ig, const i_deltas *idl);
GPU_DRAW_LOCAL void gpu_wide_walk_MO2(PS_GPU *gpu, gpu_texel_walk *t, uint16_t *out, int32_t n, i_group *ig, const i_deltas *idl);
#endif
static const int16_t gpu_wide_plain[16] = { 0 }; /* no dither */
/* Texels are taken so many ahead of their pixels */
#define GPU_WIDE_TEXELS 128
/* (fewer pixels than that are drawn no sooner so) */
#define GPU_WIDE_LEAST 9

#ifndef GPU_DRAW_PART
#define GPU_WIDE_AND(a, b) _mm256_and_si256(a, b)
#define GPU_WIDE_OR(a, b)  _mm256_or_si256(a, b)
/* gpu_blend8() */
GPU_WIDE_TARGET GPU_SPAN_INLINE __m256i gpu_blend16(const __m256i pix,
      const __m256i bg, const int BM_VAL)
{
   const __m256i v8000 = _mm256_set1_epi16((short)0x8000);
   if (BM_VAL == BLEND_MODE_AVERAGE)
   {
      const __m256i bgo = GPU_WIDE_OR(bg, v8000);
      return _mm256_add_epi16(GPU_WIDE_AND(pix, bgo), _mm256_srli_epi16(
               GPU_WIDE_AND(_mm256_xor_si256(pix, bgo), _mm256_set1_epi16(0x7BDE)), 1));
   }
   else if (BM_VAL == BLEND_MODE_ADD || BM_VAL == BLEND_MODE_ADD_FOURTH)
   {
      const __m256i b2  = _mm256_andnot_si256(v8000, bg);
      const __m256i fp  = (BM_VAL == BLEND_MODE_ADD) ? pix
         : GPU_WIDE_OR(GPU_WIDE_AND(_mm256_srli_epi16(pix, 2), _mm256_set1_epi16(0x1CE7)), v8000);
      const __m256i sum = _mm256_add_epi16(fp, b2);
      const __m256i car = GPU_WIDE_AND(_mm256_sub_epi16(sum, GPU_WIDE_AND(_mm256_xor_si256(fp, b2),
                  _mm256_set1_epi16((short)0x8421))), _mm256_set1_epi16((short)0x8420));
      return GPU_WIDE_OR(_mm256_sub_epi16(sum, car), _mm256_sub_epi16(car, _mm256_srli_epi16(car, 5)));
   }
   else
   {
      const __m256i r = _mm256_set1_epi16(0x001F), g = _mm256_set1_epi16(0x03E0);
      const __m256i b = _mm256_set1_epi16(0x7C00);
      return GPU_WIDE_OR(GPU_WIDE_OR(v8000,
               _mm256_subs_epu16(GPU_WIDE_AND(bg, r), GPU_WIDE_AND(pix, r))),
            GPU_WIDE_OR(
               _mm256_subs_epu16(GPU_WIDE_AND(bg, g), GPU_WIDE_AND(pix, g)),
               _mm256_subs_epu16(GPU_WIDE_AND(bg, b), GPU_WIDE_AND(pix, b))));
   }
}

GPU_WIDE_TARGET GPU_SPAN_INLINE void gpu_wide_span(uint16_t *row,
      const uint16_t *texels, int32_t n, const gpu_wide *s, const int KIND,
      const int BM_VAL, const int ME_LIT)
{
   /* Packed, the eights of two registers go together by halves */
   const __m256i  place0 = _mm256_setr_epi32(0, 1, 2, 3, 8, 9, 10, 11);
   const __m256i  four   = _mm256_set1_epi32(4);
   const __m256i  m1F    = _mm256_set1_epi16(0x1F);
   const __m256i  v8000  = _mm256_set1_epi16((short)0x8000);
   const __m256i  zero   = _mm256_setzero_si256();
   const __m256i  set    = _mm256_set1_epi16((short)s->set);
   const __m256i  sr     = _mm256_set1_epi32((int)s->d[0]);
   const __m256i  sg     = _mm256_set1_epi32((int)s->d[1]);
   const __m256i  sb     = _mm256_set1_epi32((int)s->d[2]);
   const __m256i  r16    = _mm256_slli_epi32(sr, 4);
   const __m256i  g16    = _mm256_slli_epi32(sg, 4);
   const __m256i  b16    = _mm256_slli_epi32(sb, 4);
   __m256i        r0 = _mm256_add_epi32(_mm256_set1_epi32((int)s->c[0]), _mm256_mullo_epi32(sr, place0));
   __m256i        g0 = _mm256_add_epi32(_mm256_set1_epi32((int)s->c[1]), _mm256_mullo_epi32(sg, place0));
   __m256i        b0 = _mm256_add_epi32(_mm256_set1_epi32((int)s->c[2]), _mm256_mullo_epi32(sb, place0));
   __m256i        r1 = _mm256_add_epi32(r0, _mm256_mullo_epi32(sr, four));
   __m256i        g1 = _mm256_add_epi32(g0, _mm256_mullo_epi32(sg, four));
   __m256i        b1 = _mm256_add_epi32(b0, _mm256_mullo_epi32(sb, four));
   uint32_t       at = s->dither_at;

   for (; n > 0; n -= 16, row += 16)
   {
      const __m256i bg = _mm256_loadu_si256((const __m256i*)row);
      const __m256i d  = _mm256_loadu_si256((const __m256i*)&s->dither[at & s->dither_mask]);
      __m256i t = v8000, no = zero, pix, r, g, b;
      _mm_prefetch((const char*)(row + s->row_next), _MM_HINT_T0);

      if (KIND != GPU_WIDE_SHADED)
      {
         t  = _mm256_loadu_si256((const __m256i*)texels);
         no = _mm256_cmpeq_epi16(t, zero);
         texels += 16;
      }
      pix = t;
      if (KIND != GPU_WIDE_RAW)
      {
         r = _mm256_packus_epi32(_mm256_srli_epi32(r0, 24), _mm256_srli_epi32(r1, 24));
         g = _mm256_packus_epi32(_mm256_srli_epi32(g0, 24), _mm256_srli_epi32(g1, 24));
         b = _mm256_packus_epi32(_mm256_srli_epi32(b0, 24), _mm256_srli_epi32(b1, 24));
         if (KIND == GPU_WIDE_MODULATED)
         {
            r = _mm256_srli_epi16(_mm256_mullo_epi16(GPU_WIDE_AND(t, m1F), r), 4);
            g = _mm256_srli_epi16(_mm256_mullo_epi16(GPU_WIDE_AND(_mm256_srli_epi16(t, 5), m1F), g), 4);
            b = _mm256_srli_epi16(_mm256_mullo_epi16(GPU_WIDE_AND(_mm256_srli_epi16(t, 10), m1F), b), 4);
         }
         r = _mm256_min_epi16(_mm256_max_epi16(_mm256_srai_epi16(_mm256_add_epi16(r, d), 3), zero), m1F);
         g = _mm256_min_epi16(_mm256_max_epi16(_mm256_srai_epi16(_mm256_add_epi16(g, d), 3), zero), m1F);
         b = _mm256_min_epi16(_mm256_max_epi16(_mm256_srai_epi16(_mm256_add_epi16(b, d), 3), zero), m1F);
         pix = GPU_WIDE_OR(GPU_WIDE_AND(t, v8000), GPU_WIDE_OR(r,
                  GPU_WIDE_OR(_mm256_slli_epi16(g, 5), _mm256_slli_epi16(b, 10))));
         r0 = _mm256_add_epi32(r0, r16);
         r1 = _mm256_add_epi32(r1, r16);
         g0 = _mm256_add_epi32(g0, g16);
         g1 = _mm256_add_epi32(g1, g16);
         b0 = _mm256_add_epi32(b0, b16);
         b1 = _mm256_add_epi32(b1, b16);
      }
      /* blend where the shaded pixel carries the semi-transparency bit */
      if (BM_VAL >= 0 && KIND == GPU_WIDE_SHADED)
         pix = gpu_blend16(pix, bg, BM_VAL);
      else if (BM_VAL >= 0)
         pix = _mm256_blendv_epi8(pix, gpu_blend16(pix, bg, BM_VAL),
               _mm256_srai_epi16(pix, 15));
      if (KIND == GPU_WIDE_SHADED)
         pix = _mm256_andnot_si256(v8000, pix);
      pix = GPU_WIDE_OR(pix, set);
      if (ME_LIT)
         no = GPU_WIDE_OR(_mm256_srai_epi16(bg, 15), no);
      _mm256_storeu_si256((__m256i*)row, (KIND != GPU_WIDE_SHADED || ME_LIT)
            ? _mm256_blendv_epi8(pix, bg, no) : pix);
      at += 16;
   }
   _mm256_zeroupper();
}

#ifdef GPU_TABLE_WALK
/* gpu_texel_walk_table() and gpu_texel_walk_lines() for n texels, sixteen at a
 * time, with 0 for those past the n in the last of them. What is not of three
 * lines those do. ig has the perspective-correct coordinates, or is NULL. */
GPU_WIDE_TARGET GPU_SPAN_INLINE void gpu_wide_walk(PS_GPU *gpu,
      gpu_texel_walk *t, uint16_t *out, int32_t n, i_group *ig,
      const i_deltas *idl, const int MO_LIT)
{
   /* (packing two registers leaves their halves by turns) */
   static const uint8_t lane[16] = { 0, 1, 2, 3, 8, 9, 10, 11, 4, 5, 6, 7, 12, 13, 14, 15 };
   const __m256i m10   = _mm256_set1_epi32(1023), three = _mm256_set1_epi32(3);
   const __m256i x_and = _mm256_broadcastsi128_si256(t->x_and);
   const __m256i x_add = _mm256_broadcastsi128_si256(t->x_add);
   const __m256i y_and = _mm256_broadcastsi128_si256(t->y_and);
   const __m256i y_add = _mm256_broadcastsi128_si256(t->y_add);

   for (; n > 0; n -= 16, out += 16)
   {
      const __m256i du = _mm256_broadcastsi128_si256(t->du8);
      const __m256i dv = _mm256_broadcastsi128_si256(t->dv8);
      __m256i u0 = _mm256_inserti128_si256(_mm256_castsi128_si256(t->u0), t->u1, 1);
      __m256i v0 = _mm256_inserti128_si256(_mm256_castsi128_si256(t->v0), t->v1, 1);
      __m256i u1 = _mm256_add_epi32(u0, du), v1 = _mm256_add_epi32(v0, dv);
      const __m256i un0 = _mm256_add_epi32(u1, du), vn0 = _mm256_add_epi32(v1, dv);
      __m256i l0, l1, w, is0, is2, at, two, texel;
      uint32_t line[16];
      uint32_t first, last;
      const struct TexCache_t *c0, *c1, *c2 = NULL;
      __m256i  off = _mm256_setzero_si256(); /* past the n */
      unsigned left;
      int32_t  pu[16], pv[16];

      u0 = _mm256_srli_epi32(u0, 24);
      u1 = _mm256_srli_epi32(u1, 24);
      v0 = _mm256_srli_epi32(v0, 24);
      v1 = _mm256_srli_epi32(v1, 24);
      if (ig)
      {
         /* (a u of -1 has the affine ones: GPU_WALK_COORDS) */
         __m256i a, b;
         if (n > 8)
         {
            gpu_pct_next(ig, idl, 8, pu, pv);
            gpu_pct_next(ig, idl, (n < 16) ? (int)n - 8 : 8, &pu[8], &pv[8]);
         }
         else
            gpu_pct_next(ig, idl, (int)n, pu, pv);
         a  = _mm256_loadu_si256((const __m256i*)&pu[0]);
         b  = _mm256_loadu_si256((const __m256i*)&pu[8]);
         v0 = _mm256_blendv_epi8(_mm256_loadu_si256((const __m256i*)&pv[0]), v0, _mm256_srai_epi32(a, 31));
         v1 = _mm256_blendv_epi8(_mm256_loadu_si256((const __m256i*)&pv[8]), v1, _mm256_srai_epi32(b, 31));
         u0 = _mm256_blendv_epi8(a, u0, _mm256_srai_epi32(a, 31));
         u1 = _mm256_blendv_epi8(b, u1, _mm256_srai_epi32(b, 31));
      }
      u0 = _mm256_add_epi32(GPU_WIDE_AND(u0, x_and), x_add);
      u1 = _mm256_add_epi32(GPU_WIDE_AND(u1, x_and), x_add);
      v0 = _mm256_add_epi32(GPU_WIDE_AND(v0, y_and), y_add);
      v1 = _mm256_add_epi32(GPU_WIDE_AND(v1, y_and), y_add);
      l0 = _mm256_andnot_si256(three, _mm256_add_epi32(_mm256_slli_epi32(v0, 10),
               GPU_WIDE_AND(_mm256_srli_epi32(u0, 2 - MO_LIT), m10)));
      l1 = _mm256_andnot_si256(three, _mm256_add_epi32(_mm256_slli_epi32(v1, 10),
               GPU_WIDE_AND(_mm256_srli_epi32(u1, 2 - MO_LIT), m10)));
      first = (uint32_t)_mm_cvtsi128_si32(_mm256_castsi256_si128(l0));
      if (n >= 16)
         last = (uint32_t)_mm_extract_epi32(_mm256_extracti128_si256(l1, 1), 3);
      else
      {
         _mm256_storeu_si256((__m256i*)&line[0], l0);
         _mm256_storeu_si256((__m256i*)&line[8], l1);
         last = line[n - 1];
         off  = _mm256_cmpgt_epi16(_mm256_setr_epi16(0, 1, 2, 3, 8, 9, 10, 11,
                     4, 5, 6, 7, 12, 13, 14, 15), _mm256_set1_epi16((short)(n - 1)));
      }
      w     = _mm256_set1_epi32((int)first);
      is0   = _mm256_packs_epi32(_mm256_cmpeq_epi32(l0, w), _mm256_cmpeq_epi32(l1, w));
      w     = _mm256_set1_epi32((int)last);
      is2   = GPU_WIDE_OR(GPU_WIDE_OR(is0, off), _mm256_packs_epi32(_mm256_cmpeq_epi32(l0, w),
               _mm256_cmpeq_epi32(l1, w)));
      left  = ~(unsigned)_mm256_movemask_epi8(is2);
      c0    = NULL;
      if (!left)
      {
         /* (one entry for both: each takes the other's place) */
         if (last == first || gpu_texel_index(last, MO_LIT) != gpu_texel_index(first, MO_LIT))
            c0 = gpu_texel_line(gpu, first, MO_LIT, 0);
      }
      else
      {
         uint32_t mid;
         _mm256_storeu_si256((__m256i*)&line[0], l0);
         _mm256_storeu_si256((__m256i*)&line[8], l1);
         mid = line[lane[compat_ctz(left) >> 1]];
         w   = _mm256_set1_epi32((int)mid);
         if (_mm256_movemask_epi8(GPU_WIDE_OR(is2, _mm256_packs_epi32(
                        _mm256_cmpeq_epi32(l0, w), _mm256_cmpeq_epi32(l1, w)))) == -1
               && (c2 = gpu_texel_third(gpu, first, last, mid, MO_LIT)))
            c0 = gpu_texel_line(gpu, first, MO_LIT, 0);
      }
      if (!c0)
      {
         int i;
         for (i = 0; i < 16; i += 8)
         {
            const int k = (n - i < 8) ? (int)(n - i) : 8;
            if (ig && k > 0)
            {
               memcpy(t->pct_u, &pu[i], sizeof(t->pct_u));
               memcpy(t->pct_v, &pv[i], sizeof(t->pct_v));
            }
            _mm_storeu_si128((__m128i*)&out[i], (k <= 0) ? _mm_setzero_si128()
                  : (MO_LIT == 0) ? gpu_texel_walk_steep(gpu, t, k)
                  : (MO_LIT == 1) ? gpu_texel_walk_MO1(gpu, t, k)
                  : gpu_texel_walk_MO2(gpu, t, k));
         }
         continue;
      }
      c1 = (last != first) ? gpu_texel_line(gpu, last, MO_LIT, 0) : c0;
      t->u0 = _mm256_castsi256_si128(un0);
      t->u1 = _mm256_extracti128_si256(un0, 1);
      t->v0 = _mm256_castsi256_si128(vn0);
      t->v1 = _mm256_extracti128_si256(vn0, 1);

      at = _mm256_packs_epi32(u0, u1);
      if (MO_LIT == 2)
      {
         /* The texel's place in the two lines, both bytes of it */
         at    = GPU_WIDE_AND(at, _mm256_set1_epi16(3));
         at    = GPU_WIDE_OR(_mm256_add_epi16(at, at),
               _mm256_andnot_si256(is0, _mm256_set1_epi16(8)));
         at    = _mm256_add_epi16(GPU_WIDE_OR(at, _mm256_slli_epi16(at, 8)),
               _mm256_set1_epi16(0x100));
         two   = _mm256_broadcastsi128_si256(_mm_unpacklo_epi64(
                  _mm_loadl_epi64((const __m128i*)c0->Data),
                  _mm_loadl_epi64((const __m128i*)c1->Data)));
         texel = _mm256_shuffle_epi8(two, at);
         if (c2)
            texel = _mm256_blendv_epi8(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
                           _mm_loadl_epi64((const __m128i*)c2->Data)),
                        GPU_WIDE_AND(at, _mm256_set1_epi8(7))), texel, is2);
      }
      else if (MO_LIT == 1)
      {
         /* The texel's place in the two lines, then its colour, those one by
          * one */
         const uint16_t *clut = gpu->CLUT_Cache;
         const __m256i   high = _mm256_set1_epi16(-256);
         uint16_t        b[16];
         int             i;
         at    = GPU_WIDE_AND(at, _mm256_set1_epi16(7));
         two   = _mm256_broadcastsi128_si256(_mm_unpacklo_epi64(
                  _mm_loadl_epi64((const __m128i*)c0->Data),
                  _mm_loadl_epi64((const __m128i*)c1->Data)));
         texel = _mm256_shuffle_epi8(two, GPU_WIDE_OR(high, GPU_WIDE_OR(at,
                     _mm256_andnot_si256(is0, _mm256_set1_epi16(8)))));
         if (c2)
            texel = _mm256_blendv_epi8(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
                           _mm_loadl_epi64((const __m128i*)c2->Data)),
                        GPU_WIDE_OR(high, at)), texel, is2);
         _mm256_storeu_si256((__m256i*)b, _mm256_permute4x64_epi64(texel, 0xD8));
         for (i = 0; i < 16; i++)
            out[i] = clut[b[i]];
         if (n < 16)
            for (i = (int)n; i < 16; i++)
               out[i] = 0;
         continue;
      }
      else
      {
         /* Two texels a byte: the byte's place in the two lines, then the
          * half of it, then its colour */
         const __m256i x    = at;
         const __m256i high = _mm256_set1_epi16(-256), m4 = _mm256_set1_epi16(0xF);
         at    = GPU_WIDE_AND(_mm256_srli_epi16(x, 1), _mm256_set1_epi16(7));
         two   = _mm256_broadcastsi128_si256(_mm_unpacklo_epi64(
                  _mm_loadl_epi64((const __m128i*)c0->Data),
                  _mm_loadl_epi64((const __m128i*)c1->Data)));
         texel = _mm256_shuffle_epi8(two, GPU_WIDE_OR(high, GPU_WIDE_OR(at,
                     _mm256_andnot_si256(is0, _mm256_set1_epi16(8)))));
         if (c2)
            texel = _mm256_blendv_epi8(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
                           _mm_loadl_epi64((const __m128i*)c2->Data)),
                        GPU_WIDE_OR(high, at)), texel, is2);
         at    = _mm256_cmpeq_epi16(GPU_WIDE_AND(x, _mm256_set1_epi16(1)),
               _mm256_setzero_si256());
         at    = GPU_WIDE_AND(_mm256_blendv_epi8(_mm256_srli_epi16(texel, 4), texel, at), m4);
         texel = GPU_WIDE_OR(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(t->clut_lo),
                  GPU_WIDE_OR(at, high)),
               _mm256_slli_epi16(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(t->clut_hi),
                     GPU_WIDE_OR(at, high)), 8));
      }
      _mm256_storeu_si256((__m256i*)out, _mm256_permute4x64_epi64(
               _mm256_andnot_si256(off, texel), 0xD8));
   }
   gpu->last_tex_c = NULL; /* its entry may hold another line now */
   _mm256_zeroupper();
}
#define DEFINE_gpu_wide_walk(MO_LIT) \
GPU_WIDE_TARGET GPU_DRAW_LOCAL NO_INLINE void gpu_wide_walk_MO##MO_LIT(PS_GPU *gpu, \
      gpu_texel_walk *t, uint16_t *out, int32_t n, i_group *ig, const i_deltas *idl) \
{ \
   if (ig) \
      gpu_wide_walk(gpu, t, out, n, ig, idl, MO_LIT); \
   else \
      gpu_wide_walk(gpu, t, out, n, NULL, idl, MO_LIT); \
}
DEFINE_gpu_wide_walk(0)
DEFINE_gpu_wide_walk(1)
DEFINE_gpu_wide_walk(2)
#endif

#define DEFINE_gpu_wide_fn(NAME, KIND, BM_VAL, ME_LIT) \
GPU_WIDE_TARGET static NO_INLINE void NAME(uint16_t *row, \
      const uint16_t *texels, int32_t n, const gpu_wide *s) \
{ \
   gpu_wide_span(row, texels, n, s, KIND, BM_VAL, ME_LIT); \
}
#define DEFINE_gpu_wide(BM_VAL, TAG) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_shaded_ME0,    GPU_WIDE_SHADED,    BM_VAL, 0) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_shaded_ME1,    GPU_WIDE_SHADED,    BM_VAL, 1) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_modulated_ME0, GPU_WIDE_MODULATED, BM_VAL, 0) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_modulated_ME1, GPU_WIDE_MODULATED, BM_VAL, 1) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_raw_ME0,       GPU_WIDE_RAW,       BM_VAL, 0) \
DEFINE_gpu_wide_fn(gpu_wide_##TAG##_raw_ME1,       GPU_WIDE_RAW,       BM_VAL, 1)
DEFINE_gpu_wide(-1, opaque)
DEFINE_gpu_wide(BLEND_MODE_AVERAGE, avg)
DEFINE_gpu_wide(BLEND_MODE_ADD, add)
DEFINE_gpu_wide(BLEND_MODE_SUBTRACT, sub)
DEFINE_gpu_wide(BLEND_MODE_ADD_FOURTH, addq)
#define GPU_WIDE_FNS(KIND) { \
   { gpu_wide_opaque_##KIND##_ME0, gpu_wide_opaque_##KIND##_ME1 }, \
   { gpu_wide_avg_##KIND##_ME0,    gpu_wide_avg_##KIND##_ME1 }, \
   { gpu_wide_add_##KIND##_ME0,    gpu_wide_add_##KIND##_ME1 }, \
   { gpu_wide_sub_##KIND##_ME0,    gpu_wide_sub_##KIND##_ME1 }, \
   { gpu_wide_addq_##KIND##_ME0,   gpu_wide_addq_##KIND##_ME1 } }
GPU_DRAW_LOCAL const gpu_wide_fn gpu_wide_fns[3][5][2] =
{
   GPU_WIDE_FNS(shaded),
   GPU_WIDE_FNS(modulated),
   GPU_WIDE_FNS(raw)
};
#endif /* GPU_DRAW_PART */
#endif

/* A span that steps a texel a pixel within one row of the texture, as flat
 * pictures at the console's size do, goes through whole lines of the texture
 * cache. Their texels go to buf as they are, in front of the span's first one
 * too, so that each line's go to whole places. Returns where that one is,
 * with 16 of 0 after the last of the n, no more than GPU_ALONG_TEXELS. */
#define GPU_ALONG_TEXELS 128
#define GPU_ALONG_BUFFER (16 + GPU_ALONG_TEXELS + 16 + 16)

GPU_SPAN_INLINE const uint16_t *gpu_texels_along(PS_GPU *gpu, uint16_t *buf,
      const uint32_t u, const uint32_t v, const int32_t n, const int MO_LIT)
{
   const uint32_t in_line = (16u >> MO_LIT) - 1;
   const uint32_t row     = ((v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD) << 10;
   const uint16_t *clut   = gpu->CLUT_Cache;
   uint16_t *const first  = buf + (u & in_line);
   uint16_t *const end    = first + n;
   uint16_t *to           = buf;
   uint32_t at            = u & ~in_line;

   do
   {
      const uint32_t line = row + (((((at & 0xFF) + gpu->SUCV.TWX_ADD)
                  >> (2 - MO_LIT))) & 1020u);
      const struct TexCache_t *c = gpu_texel_line(gpu, line, MO_LIT, 0);

      if (MO_LIT == 2)
         memcpy(to, c->Data, sizeof(c->Data));
      else if (MO_LIT == 1)
      {
         const uint8_t *b = (const uint8_t*)c->Data;
         int k;
         for (k = 0; k < 8; k++)
#ifdef MSB_FIRST
            to[k] = clut[b[k ^ 1]];
#else
            to[k] = clut[b[k]];
#endif
      }
      else
      {
         int k;
         for (k = 0; k < 16; k++)
            to[k] = clut[(c->Data[k >> 2] >> ((k & 3) * 4)) & 0xF];
      }
      to += in_line + 1;
      at += in_line + 1;
   } while (to < end);
   gpu->last_tex_c = NULL; /* its entry may hold another line now */
   memset(end, 0, 16 * sizeof(*end));
   return first;
}
static NO_INLINE const uint16_t *gpu_texels_along_MO0(PS_GPU *gpu, uint16_t *buf,
      uint32_t u, uint32_t v, int32_t n)
{
   return gpu_texels_along(gpu, buf, u, v, n, 0);
}
static NO_INLINE const uint16_t *gpu_texels_along_MO1(PS_GPU *gpu, uint16_t *buf,
      uint32_t u, uint32_t v, int32_t n)
{
   return gpu_texels_along(gpu, buf, u, v, n, 1);
}
static NO_INLINE const uint16_t *gpu_texels_along_MO2(PS_GPU *gpu, uint16_t *buf,
      uint32_t u, uint32_t v, int32_t n)
{
   return gpu_texels_along(gpu, buf, u, v, n, 2);
}
#ifdef GPU_TABLE_WALK
/* gpu_texels_along() for texels of 4 bits, a line's 16 looked up at once */
GPU_TABLE_TARGET static NO_INLINE const uint16_t *gpu_texels_along_table(
      PS_GPU *gpu, uint16_t *buf, uint32_t u, uint32_t v, int32_t n)
{
   const uint32_t row    = ((v & gpu->SUCV.TWY_AND) + gpu->SUCV.TWY_ADD) << 10;
   uint16_t *const first = buf + (u & 15);
   uint16_t *const end   = first + n;
   uint16_t *to          = buf;
   uint32_t at           = u & ~15u;
#if defined(__SSE2__)
   const __m128i m4      = _mm_set1_epi8(0xF);
   __m128i clut_lo, clut_hi;
#else
   uint8x8x2_t clut_lo, clut_hi;
#endif
   GPU_CLUT_BYTES(gpu, clut_lo, clut_hi);

   do
   {
      const uint32_t line = row + ((((at & 0xFF) + gpu->SUCV.TWX_ADD) >> 2) & 1020u);
      const struct TexCache_t *c = gpu_texel_line(gpu, line, 0, 0);
      {
#if defined(__SSE2__)
         const __m128i two = _mm_loadl_epi64((const __m128i*)c->Data);
         const __m128i b   = _mm_unpacklo_epi8(_mm_and_si128(two, m4),
               _mm_and_si128(_mm_srli_epi16(two, 4), m4));
         const __m128i lo  = _mm_shuffle_epi8(clut_lo, b);
         const __m128i hi  = _mm_shuffle_epi8(clut_hi, b);
         _mm_storeu_si128((__m128i*)&to[0], _mm_unpacklo_epi8(lo, hi));
         _mm_storeu_si128((__m128i*)&to[8], _mm_unpackhi_epi8(lo, hi));
#else
         const uint8x8_t   two = vld1_u8((const uint8_t*)c->Data);
         const uint8x8x2_t b   = vzip_u8(vand_u8(two, vdup_n_u8(0xF)),
               vshr_n_u8(two, 4));
         int h;
         for (h = 0; h < 2; h++)
         {
            uint8x8x2_t c8;
            c8.val[0] = vtbl2_u8(clut_lo, b.val[h]);
            c8.val[1] = vtbl2_u8(clut_hi, b.val[h]);
            vst2_u8((uint8_t*)&to[h * 8], c8);
         }
#endif
      }
      to += 16;
      at += 16;
   } while (to < end);
   gpu->last_tex_c = NULL; /* its entry may hold another line now */
   memset(end, 0, 16 * sizeof(*end));
   return first;
}
#endif
GPU_SPAN_INLINE const uint16_t *gpu_texels_along_any(PS_GPU *gpu,
      uint16_t *buf, const uint32_t u, const uint32_t v, const int32_t n,
      const int MO_LIT)
{
#ifdef GPU_TABLE_WALK
   if (MO_LIT == 0 && gpu_has_table)
      return gpu_texels_along_table(gpu, buf, u, v, n);
#endif
   return (MO_LIT == 0) ? gpu_texels_along_MO0(gpu, buf, u, v, n)
      : (MO_LIT == 1) ? gpu_texels_along_MO1(gpu, buf, u, v, n)
      : gpu_texels_along_MO2(gpu, buf, u, v, n);
}

/*
 * Vectorised inner loop for the *textured* span, affine or perspective-
 * corrected, at every upscale factor.  Returns the pixels consumed: all of
 * them, or 0 without vectors, where the macro's scalar loop draws it.
 *
 * Texels are fetched one at a time, in pixel order (gpu_texel_walk_next),
 * so the emulated texture cache and its DrawTimeAvail charges see exactly
 * the scalar sequence.  The last block may be short: its lanes past the
 * span's end have texel 0 and are neither read nor written.  Eight fetched
 * texels are then modulated, dithered, blended, mask-tested and written in
 * place in the VRAM row:
 *   - modulation: ((texel channel * colour) >> 4 + dither) >> 3, clamped
 *     to 0..31, which is what DitherLUT[y][v][x] tabulates (with the
 *     dither offset 0 when dithering is off: DitherLUT[2][v][3]);
 *   - transparent texels (0x0000) are not written;
 *   - blending applies only where the shaded pixel has bit 15 set, as
 *     PlotPixel's `fore_pix & 0x8000` test, with the same packed
 *     formulas for each (gpu_blend8);
 *   - the source mask bit is kept and MaskSetOR is ORed in.
 *
 * The scalar loop writes pixel i before it fetches texel i + 1; fetching
 * a block first is the same only when no fetch can read a pixel this span
 * writes.  The caller has drawn one that may by DrawSpanHeld.
 *
 * A sprite's row (gpu_sprite.c) has its texels already, eight past its end
 * being 0, and has made that test. wrote, unless NULL, gets a byte for each
 * pixel, 0 where it is not written.
 *
 * GOURAUD_LIT/TM_LIT/MO_LIT/DITHER_ON/BM_VAL/ME_LIT are literal ints from
 * the macro, so this specialises per call site.
 */
GPU_SPAN_INLINE int DrawSpanVec_T(PS_GPU *gpu, uint16_t *row,
      unsigned dither_y, int32_t x, int32_t w,
      i_group *igp, const i_deltas *idl, const bool pct,
      const int GOURAUD_LIT, const int TM_LIT, const int MO_LIT,
      const int DITHER_ON, const int BM_VAL, const int ME_LIT,
      const int TRACK, gpu_texel_walk *walk, const uint16_t *texels,
      uint8_t *wrote)
{
   const uint16_t mso  = gpu->MaskSetOR;
   const int16_t *dither_row = gpu_dither_wide[dither_y];
   const int32_t  dither_at  = 4 * gpu->dither_scale - 1;
   const int32_t  row_end = GPU_ROW_END(gpu);
   int32_t        done = 0;
   int            l;
   /* The colour that leaves a texel as it is, but for the dither */
   const bool     plain = TM_LIT && !GOURAUD_LIT && (igp->r >> 24) == 0x80
      && (igp->g >> 24) == 0x80 && (igp->b >> 24) == 0x80;
#if defined(__SSE2__)
   __m128i        r0, r1, g0, g1, b0, b1, d;
#else
   uint32x4_t     r0, r1, g0, g1, b0, b1;
   int16x8_t      d;
#endif

   /* (w counts where the span is long: below 2^13 no product wraps) */
   const bool     along = !TRACK && !texels && !pct
      && idl->du_dx == (1u << 24) && idl->dv_dx + (1u << 18) < (1u << 19)
      && (gpu->SUCV.TWX_AND & 0xFF) == 0xFF
      && !(gpu->SUCV.TWX_ADD & ((16u >> MO_LIT) - 1)) && w < (1 << 13)
      && !((igp->v ^ (igp->v + idl->dv_dx * (uint32_t)(w - 1))) >> 24);
   uint16_t       along_buf[GPU_ALONG_BUFFER];
   const uint16_t *along_at = NULL;
   int32_t        along_from;

   if (!texels && !along)
      gpu_texel_walk_row(walk, igp, idl);
#ifdef GPU_WIDE_SPANS
   if (!texels && w >= GPU_WIDE_LEAST && gpu_has_wide)
   {
      const gpu_wide_fn draw = gpu_wide_fns[(TM_LIT && (DITHER_ON || !plain))
         ? GPU_WIDE_MODULATED : GPU_WIDE_RAW][BM_VAL + 1][ME_LIT];
      /* The last sixteen may be short: texels past the span's end are 0,
       * and what is there is written back, where that may be (see whole) */
      const int32_t     all  = (x + ((w + 15) & ~15) <= row_end)
         ? (w + 15) & ~15 : w & ~15;
      uint16_t          t[GPU_WIDE_TEXELS];
      gpu_wide          s;

      s.set         = mso;
      s.row_next    = idl->row_next;
      s.dither      = DITHER_ON ? dither_row : gpu_wide_plain;
      s.dither_mask = DITHER_ON ? (uint32_t)dither_at : 0;
      s.d[0]        = GOURAUD_LIT ? idl->dr_dx : 0;
      s.d[1]        = GOURAUD_LIT ? idl->dg_dx : 0;
      s.d[2]        = GOURAUD_LIT ? idl->db_dx : 0;
      while (done < all)
      {
         const int32_t n = (all - done < GPU_WIDE_TEXELS) ? all - done
            : GPU_WIDE_TEXELS;
         const int32_t in = (w - done < n) ? w - done : n;
         int32_t       i  = 0;
         const uint16_t *from = t;
         if (along)
         {
            from = gpu_texels_along_any(gpu, along_buf,
                  (igp->u >> 24) + (uint32_t)done, igp->v >> 24, in, MO_LIT);
            i    = n;
         }
#ifdef GPU_TABLE_WALK
         else if (!TRACK && walk->wide)
         {
            i_group *const ig = pct ? igp : NULL;
            if (MO_LIT == 0)
               gpu_wide_walk_MO0(gpu, walk, t, in, ig, idl);
            else if (MO_LIT == 1)
               gpu_wide_walk_MO1(gpu, walk, t, in, ig, idl);
            else
               gpu_wide_walk_MO2(gpu, walk, t, in, ig, idl);
            i = n;
         }
#endif
         for (; i < in; i += 8)
         {
            const int k = (in - i < 8) ? (int)(in - i) : 8;
            if (pct)
               gpu_pct_next(igp, idl, k, walk->pct_u, walk->pct_v);
            _mm_storeu_si128((__m128i*)&t[i],
                  gpu_texel_walk_next(gpu, walk, k, MO_LIT, TRACK));
         }
         if (i < n)
            _mm_storeu_si128((__m128i*)&t[i], _mm_setzero_si128());
         s.c[0]      = igp->r + s.d[0] * (uint32_t)done;
         s.c[1]      = igp->g + s.d[1] * (uint32_t)done;
         s.c[2]      = igp->b + s.d[2] * (uint32_t)done;
         s.dither_at = (uint32_t)(x + done);
         draw(&row[x + done], from, n, &s);
         done += n;
      }
      if (done >= w)
         return w;
      igp->r += s.d[0] * (uint32_t)done;
      igp->g += s.d[1] * (uint32_t)done;
      igp->b += s.d[2] * (uint32_t)done;
   }
#endif
   if (TM_LIT)
   {
      if (GOURAUD_LIT)
      {
         GPU_LANES(r0, r1, igp->r, &idl->r);
         GPU_LANES(g0, g1, igp->g, &idl->g);
         GPU_LANES(b0, b1, igp->b, &idl->b);
      }
      else
      {
#if defined(__SSE2__)
         r0 = r1 = _mm_set1_epi32((int)igp->r);
         g0 = g1 = _mm_set1_epi32((int)igp->g);
         b0 = b1 = _mm_set1_epi32((int)igp->b);
#else
         r0 = r1 = vdupq_n_u32(igp->r);
         g0 = g1 = vdupq_n_u32(igp->g);
         b0 = b1 = vdupq_n_u32(igp->b);
#endif
      }
      /* The dither pattern, four pixels long at a dither scale of 1, is the
       * same in every block up to 2 */
#if defined(__SSE2__)
      d = DITHER_ON ? _mm_loadu_si128((const __m128i*)&dither_row[(x + done) & dither_at])
         : _mm_setzero_si128();
#else
      d = DITHER_ON ? vld1q_s16(&dither_row[x & dither_at]) : vdupq_n_s16(0);
#endif
   }

   along_from = done;
   for (; done < w; done += 8)
   {
      const int32_t bx = x + done;
      const int     n  = (w - done < 8) ? (int)(w - done) : 8;
      /* A short block is written like a whole one, the lanes past it with
       * what is there, unless that is past the row's end or another thread
       * may read it: the band lanes go by the rectangles drawn */
      const bool    whole = n == 8 || bx + 8 <= row_end;
      gpu_texels    t;
      uint16_t      edge[8];

      if (pct)
         gpu_pct_next(igp, idl, n, walk->pct_u, walk->pct_v);
      if (texels)
#if defined(__SSE2__)
         t = _mm_loadu_si128((const __m128i*)&texels[done]);
#else
         t = vld1q_u16(&texels[done]);
#endif
      else if (along)
      {
         const int32_t k = (done - along_from) & (GPU_ALONG_TEXELS - 1);
         if (!k)
            along_at = gpu_texels_along_any(gpu, along_buf,
                  (igp->u >> 24) + (uint32_t)done, igp->v >> 24,
                  (w - done < GPU_ALONG_TEXELS) ? w - done : GPU_ALONG_TEXELS,
                  MO_LIT);
#if defined(__SSE2__)
         t = _mm_loadu_si128((const __m128i*)&along_at[k]);
#else
         t = vld1q_u16(&along_at[k]);
#endif
      }
      else
         t = gpu_texel_walk_next(gpu, walk, n, MO_LIT, TRACK);
      if (TM_LIT && DITHER_ON && done && dither_at > 7)
#if defined(__SSE2__)
         d = _mm_loadu_si128((const __m128i*)&dither_row[bx & dither_at]);
#else
         d = vld1q_s16(&dither_row[bx & dither_at]);
#endif
      if (!whole && (BM_VAL >= 0 || ME_LIT))
      {
         for (l = 0; l < 8; l++)
            edge[l] = l < n ? row[bx + l] : 0;
      }
#if defined(__SSE2__)
      {
         const __m128i v8000 = _mm_set1_epi16((short)0x8000);
         const __m128i zero  = _mm_setzero_si128();
         __m128i bg  = zero;
         __m128i pix = t;
         __m128i no  = _mm_cmpeq_epi16(t, zero); /* not written */
         if (whole)
            bg = _mm_loadu_si128((const __m128i*)&row[bx]);
         else if (BM_VAL >= 0 || ME_LIT)
            bg = _mm_loadu_si128((const __m128i*)edge);
         if (plain)
         {
            if (DITHER_ON)
               pix = gpu_texels_dither(t, d);
         }
         else if (TM_LIT)
         {
            const __m128i m1F = _mm_set1_epi16(0x1F);
            const __m128i cr8 = _mm_packs_epi32(_mm_srli_epi32(r0, 24), _mm_srli_epi32(r1, 24));
            const __m128i cg8 = _mm_packs_epi32(_mm_srli_epi32(g0, 24), _mm_srli_epi32(g1, 24));
            const __m128i cb8 = _mm_packs_epi32(_mm_srli_epi32(b0, 24), _mm_srli_epi32(b1, 24));
            __m128i ir = _mm_srli_epi16(_mm_mullo_epi16(_mm_and_si128(t, m1F),
                     cr8), 4);
            __m128i ig = _mm_srli_epi16(_mm_mullo_epi16(_mm_and_si128(_mm_srli_epi16(t, 5), m1F),
                     cg8), 4);
            __m128i ib = _mm_srli_epi16(_mm_mullo_epi16(_mm_and_si128(_mm_srli_epi16(t, 10), m1F),
                     cb8), 4);
            ir = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(ir, d), 3), zero), m1F);
            ig = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(ig, d), 3), zero), m1F);
            ib = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(ib, d), 3), zero), m1F);
            pix = _mm_or_si128(_mm_and_si128(t, v8000),
                  _mm_or_si128(ir, _mm_or_si128(_mm_slli_epi16(ig, 5), _mm_slli_epi16(ib, 10))));
         }
         if (BM_VAL >= 0)
         {
            const __m128i bl = gpu_blend8(pix, bg, BM_VAL);
            /* blend where the shaded pixel carries the semi-transparency bit */
            {
               __m128i semi = _mm_srai_epi16(pix, 15);
               pix = _mm_or_si128(_mm_and_si128(semi, bl), _mm_andnot_si128(semi, pix));
            }
         }
         pix = _mm_or_si128(pix, _mm_set1_epi16((short)mso));
         if (ME_LIT)
            no = _mm_or_si128(_mm_srai_epi16(bg, 15), no);
         if (wrote)
            _mm_storel_epi64((__m128i*)&wrote[done],
                  _mm_andnot_si128(_mm_packs_epi16(no, no), _mm_set1_epi8(-1)));
         if (whole)
            _mm_storeu_si128((__m128i*)&row[bx],
                  _mm_or_si128(_mm_andnot_si128(no, pix), _mm_and_si128(no, bg)));
         else
         {
            const int keep = _mm_movemask_epi8(no);
            _mm_storeu_si128((__m128i*)edge, pix);
            for (l = 0; l < n; l++)
               if (!((keep >> (l * 2)) & 1))
                  row[bx + l] = edge[l];
         }
      }
#else /* GPU_HAVE_NEON */
      {
         const uint16x8_t v8000 = vdupq_n_u16(0x8000);
         uint16x8_t bg  = vdupq_n_u16(0);
         uint16x8_t pix = t;
         uint16x8_t wr  = vtstq_u16(t, t); /* 0xFFFF where the texel is non-zero */
         if (whole)
            bg = vld1q_u16(&row[bx]);
         else if (BM_VAL >= 0 || ME_LIT)
            bg = vld1q_u16(edge);
         if (plain)
         {
            if (DITHER_ON)
               pix = gpu_texels_dither(t, d);
         }
         else if (TM_LIT)
         {
            const uint16x8_t m1F = vdupq_n_u16(0x1F);
            const int16x8_t  z   = vdupq_n_s16(0), s1F = vdupq_n_s16(0x1F);
            const uint16x8_t cr8 = vcombine_u16(vshrn_n_u32(vshrq_n_u32(r0, 8), 16), vshrn_n_u32(vshrq_n_u32(r1, 8), 16));
            const uint16x8_t cg8 = vcombine_u16(vshrn_n_u32(vshrq_n_u32(g0, 8), 16), vshrn_n_u32(vshrq_n_u32(g1, 8), 16));
            const uint16x8_t cb8 = vcombine_u16(vshrn_n_u32(vshrq_n_u32(b0, 8), 16), vshrn_n_u32(vshrq_n_u32(b1, 8), 16));
            uint16x8_t ir = vshrq_n_u16(vmulq_u16(vandq_u16(t, m1F), cr8), 4);
            uint16x8_t ig = vshrq_n_u16(vmulq_u16(vandq_u16(vshrq_n_u16(t, 5), m1F), cg8), 4);
            uint16x8_t ib = vshrq_n_u16(vmulq_u16(vandq_u16(vshrq_n_u16(t, 10), m1F), cb8), 4);
            ir = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(ir), d), 3), z), s1F));
            ig = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(ig), d), 3), z), s1F));
            ib = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(ib), d), 3), z), s1F));
            pix = vorrq_u16(vandq_u16(t, v8000),
                  vorrq_u16(ir, vorrq_u16(vshlq_n_u16(ig, 5), vshlq_n_u16(ib, 10))));
         }
         if (BM_VAL >= 0)
         {
            const uint16x8_t bl = gpu_blend8(pix, bg, BM_VAL);
            pix = vbslq_u16(vcgeq_u16(pix, v8000), bl, pix);
         }
         pix = vorrq_u16(pix, vdupq_n_u16(mso));
         if (ME_LIT)
            wr = vbicq_u16(wr, vcgeq_u16(bg, v8000));
         if (wrote)
            vst1_u8(&wrote[done], vmovn_u16(wr));
         if (whole)
            vst1q_u16(&row[bx], vbslq_u16(wr, pix, bg));
         else
         {
            uint16_t put[8];
            vst1q_u16(put, wr);
            vst1q_u16(edge, pix);
            for (l = 0; l < n; l++)
               if (put[l])
                  row[bx + l] = edge[l];
         }
      }
#endif
      if (GOURAUD_LIT && TM_LIT)
      {
#if defined(__SSE2__)
         const __m128i dr8 = GPU_STEP_LOAD(idl->r.eight);
         const __m128i dg8 = GPU_STEP_LOAD(idl->g.eight);
         const __m128i db8 = GPU_STEP_LOAD(idl->b.eight);
         r0 = _mm_add_epi32(r0, dr8);
         r1 = _mm_add_epi32(r1, dr8);
         g0 = _mm_add_epi32(g0, dg8);
         g1 = _mm_add_epi32(g1, dg8);
         b0 = _mm_add_epi32(b0, db8);
         b1 = _mm_add_epi32(b1, db8);
#else
         r0 = vaddq_u32(r0, GPU_STEP_LOAD(idl->r.eight));
         r1 = vaddq_u32(r1, GPU_STEP_LOAD(idl->r.eight));
         g0 = vaddq_u32(g0, GPU_STEP_LOAD(idl->g.eight));
         g1 = vaddq_u32(g1, GPU_STEP_LOAD(idl->g.eight));
         b0 = vaddq_u32(b0, GPU_STEP_LOAD(idl->b.eight));
         b1 = vaddq_u32(b1, GPU_STEP_LOAD(idl->b.eight));
#endif
      }
   }
   return w;
}

/*
 * A shaded row without a texture, eight pixels at a time: colors as in
 * DrawSpanVec_T, dithered as DitherLUT has it.
 */
GPU_SPAN_INLINE void gpu_shaded_row(const PS_GPU *gpu, uint16_t *row,
      const unsigned dither_y, int32_t x, int32_t w, const i_group *igp,
      const i_deltas *idl, const bool dither, const int BM_VAL,
      const int ME_LIT)
{
   const uint16_t mso     = gpu->MaskSetOR;
   const int32_t  row_end = GPU_ROW_END(gpu);
   const int16_t *dither_row = gpu_dither_wide[dither_y];
   const int32_t  dither_at  = 4 * gpu->dither_scale - 1;
#if defined(__SSE2__)
   __m128i        r0, r1, g0, g1, b0, b1, d = _mm_setzero_si128();
#else
   uint32x4_t     r0, r1, g0, g1, b0, b1;
   int16x8_t      d = vdupq_n_s16(0);
#endif

#ifdef GPU_WIDE_SPANS
   if (w >= 32 && gpu_has_wide)
   {
      const int32_t all = w & ~15;
      gpu_wide      s;
      s.c[0]        = igp->r;
      s.c[1]        = igp->g;
      s.c[2]        = igp->b;
      s.d[0]        = idl->dr_dx;
      s.d[1]        = idl->dg_dx;
      s.d[2]        = idl->db_dx;
      s.set         = mso;
      s.row_next    = idl->row_next;
      s.dither      = dither ? dither_row : gpu_wide_plain;
      s.dither_at   = (uint32_t)x;
      s.dither_mask = dither ? (uint32_t)dither_at : 0;
      gpu_wide_fns[GPU_WIDE_SHADED][BM_VAL + 1][ME_LIT](&row[x], NULL, all, &s);
      if (all == w)
         return;
      x += all;
      w -= all;
      GPU_LANES(r0, r1, igp->r + idl->dr_dx * (uint32_t)all, &idl->r);
      GPU_LANES(g0, g1, igp->g + idl->dg_dx * (uint32_t)all, &idl->g);
      GPU_LANES(b0, b1, igp->b + idl->db_dx * (uint32_t)all, &idl->b);
   }
   else
#endif
   {
      GPU_LANES(r0, r1, igp->r, &idl->r);
      GPU_LANES(g0, g1, igp->g, &idl->g);
      GPU_LANES(b0, b1, igp->b, &idl->b);
   }
   for (; w > 0; w -= 8, x += 8)
   {
      const int  n     = w < 8 ? (int)w : 8;
      const bool whole = n == 8 || x + 8 <= row_end;
      const bool reads = BM_VAL >= 0 || ME_LIT || (n < 8 && whole);
      gpu_texels pix, bg;

      if (dither)
#if defined(__SSE2__)
         d = _mm_loadu_si128((const __m128i*)&dither_row[x & dither_at]);
#else
         d = vld1q_s16(&dither_row[x & dither_at]);
#endif
#if defined(__SSE2__)
      {
         const __m128i zero = _mm_setzero_si128(), m1F = _mm_set1_epi16(0x1F);
         __m128i r = _mm_packs_epi32(_mm_srli_epi32(r0, 24), _mm_srli_epi32(r1, 24));
         __m128i g = _mm_packs_epi32(_mm_srli_epi32(g0, 24), _mm_srli_epi32(g1, 24));
         __m128i b = _mm_packs_epi32(_mm_srli_epi32(b0, 24), _mm_srli_epi32(b1, 24));
         if (dither)
         {
            r = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(r, d), 3), zero), m1F);
            g = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(g, d), 3), zero), m1F);
            b = _mm_min_epi16(_mm_max_epi16(_mm_srai_epi16(_mm_add_epi16(b, d), 3), zero), m1F);
         }
         else
         {
            r = _mm_srli_epi16(r, 3);
            g = _mm_srli_epi16(g, 3);
            b = _mm_srli_epi16(b, 3);
         }
         pix = _mm_or_si128(_mm_or_si128(r, _mm_set1_epi16((short)0x8000)),
               _mm_or_si128(_mm_slli_epi16(g, 5), _mm_slli_epi16(b, 10)));
         bg  = reads ? gpu_block_read(&row[x], n, whole) : zero;
         r0  = _mm_add_epi32(r0, GPU_STEP_LOAD(idl->r.eight));
         r1  = _mm_add_epi32(r1, GPU_STEP_LOAD(idl->r.eight));
         g0  = _mm_add_epi32(g0, GPU_STEP_LOAD(idl->g.eight));
         g1  = _mm_add_epi32(g1, GPU_STEP_LOAD(idl->g.eight));
         b0  = _mm_add_epi32(b0, GPU_STEP_LOAD(idl->b.eight));
         b1  = _mm_add_epi32(b1, GPU_STEP_LOAD(idl->b.eight));
      }
#else
      {
         const int16x8_t z = vdupq_n_s16(0), s1F = vdupq_n_s16(0x1F);
         uint16x8_t r = vcombine_u16(vshrn_n_u32(vshrq_n_u32(r0, 8), 16), vshrn_n_u32(vshrq_n_u32(r1, 8), 16));
         uint16x8_t g = vcombine_u16(vshrn_n_u32(vshrq_n_u32(g0, 8), 16), vshrn_n_u32(vshrq_n_u32(g1, 8), 16));
         uint16x8_t b = vcombine_u16(vshrn_n_u32(vshrq_n_u32(b0, 8), 16), vshrn_n_u32(vshrq_n_u32(b1, 8), 16));
         if (dither)
         {
            r = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(r), d), 3), z), s1F));
            g = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(g), d), 3), z), s1F));
            b = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vshrq_n_s16(vaddq_s16(vreinterpretq_s16_u16(b), d), 3), z), s1F));
         }
         else
         {
            r = vshrq_n_u16(r, 3);
            g = vshrq_n_u16(g, 3);
            b = vshrq_n_u16(b, 3);
         }
         pix = vorrq_u16(vorrq_u16(r, vdupq_n_u16(0x8000)),
               vorrq_u16(vshlq_n_u16(g, 5), vshlq_n_u16(b, 10)));
         bg  = reads ? gpu_block_read(&row[x], n, whole) : vdupq_n_u16(0);
         r0  = vaddq_u32(r0, GPU_STEP_LOAD(idl->r.eight));
         r1  = vaddq_u32(r1, GPU_STEP_LOAD(idl->r.eight));
         g0  = vaddq_u32(g0, GPU_STEP_LOAD(idl->g.eight));
         g1  = vaddq_u32(g1, GPU_STEP_LOAD(idl->g.eight));
         b0  = vaddq_u32(b0, GPU_STEP_LOAD(idl->b.eight));
         b1  = vaddq_u32(b1, GPU_STEP_LOAD(idl->b.eight));
      }
#endif
      if (BM_VAL >= 0)
         pix = gpu_blend8(pix, bg, BM_VAL);
      gpu_block_write(&row[x], pix, bg, mso, n, whole, ME_LIT);
   }
}
#define GPU_SPANS_IN_SIMD 1
#define GPU_SPAN_STEPS(idl, gouraud, textured) gpu_span_steps(idl, gouraud, textured)
/* A row without a texture, all of it */
#define GPU_ROW_NT(gpu, row, dither_y, x, w, ig, idl, GOURAUD_LIT, BM_VAL, ME_LIT) \
   do { \
      if (GOURAUD_LIT) \
         gpu_shaded_row(gpu, row, dither_y, x, w, ig, idl, \
               DitherEnabled(gpu), BM_VAL, ME_LIT); \
      else \
         gpu_flat_row(gpu, row, x, w, (uint16_t)(0x8000 | ((ig)->r >> 27) \
                  | (((ig)->g >> 27) << 5) | (((ig)->b >> 27) << 10)), \
               BM_VAL, ME_LIT); \
      return; \
   } while (0)
#else /* SSE2 || NEON */
#define GPU_SPANS_IN_SIMD 0
#define GPU_SPAN_STEPS(idl, gouraud, textured) ((void)0)
#define GPU_ROWS_START(idl, gouraud, textured) ((void)0)
typedef struct { int unused; } gpu_texel_walk;
#define gpu_texel_walk_start(gpu, t, idl, pct, mo, track) ((void)0)
#define GPU_ROW_NEXT(ig, idl, down, SUFFIX, gouraud) \
   AddIDeltas_DY_##SUFFIX(ig, idl, (down) ? 1 : (uint32_t)-1)
#define GPU_GROUP_COPY(ig, from, pct) (*(ig) = *(from))
#define GPU_ROW_NT(gpu, row, dither_y, x, w, ig, idl, GOURAUD_LIT, BM_VAL, ME_LIT) ((void)0)
GPU_SPAN_INLINE int DrawSpanVec_T(PS_GPU *gpu, uint16_t *row,
      unsigned dither_y, int32_t x, int32_t w,
      i_group *igp, const i_deltas *idl, const bool pct,
      const int GOURAUD_LIT, const int TM_LIT, const int MO_LIT,
      const int DITHER_ON, const int BM_VAL, const int ME_LIT,
      const int TRACK, gpu_texel_walk *walk, const uint16_t *texels,
      uint8_t *wrote)
{
   return 0;
}
#endif /* SSE2 || NEON */

#ifdef PCT_UV_SIMD
#undef PCT_UV_SIMD
#endif

/* Texture coordinates of the span's current pixel, perspective-correct or
 * affine, shared by the drawing loops. Uses the DrawSpan locals ig, idl,
 * pct, w and the pct block state. */
#define DRAWSPAN_TEX_UV() \
         if (pct) \
         { \
            /* Pull the perspective-correct UV from the SIMD-precomputed \
             * block, refilling it when exhausted.  PCT_UVBatch advances \
             * ig.pct_* by exactly the per-pixel scalar chain and encodes \
             * the per-pixel inv_w > eps decision in its output: a -1 \
             * entry means that pixel's inv_w was <= eps, so fall through \
             * to the affine path for it (matching the old scalar guard \
             * `pct && ig.pct_inv_w > 1e-6f`).  Because the batch consumes \
             * ig.pct_*, the per-pixel advance at the loop bottom is \
             * skipped for the pct path. */ \
            int32_t pu, pv; \
            if (pct_idx == 0) \
            { \
               int remain = (int)w; \
               int blk    = (remain < PCT_UV_BLOCK) ? remain : PCT_UV_BLOCK; \
               float bias = idl->pct_bias; \
               PCT_UVBatch(blk, bias, &ig.pct_inv_w, &ig.pct_u_over_w, \
                     &ig.pct_v_over_w, idl->d_inv_w_dx, idl->d_u_over_w_dx, \
                     idl->d_v_over_w_dx, idl->min_u, idl->max_u, \
                     idl->min_v, idl->max_v, pct_u_buf, pct_v_buf); \
               pct_idx = blk; \
               pct_pos = 0; \
            } \
            pu = pct_u_buf[pct_pos]; \
            pv = pct_v_buf[pct_pos]; \
            pct_pos++; \
            pct_idx--; \
            if (pu >= 0) \
            { \
               tex_u = pu; \
               tex_v = pv; \
            } \
            else \
            { \
               tex_u = ig.u >> (COORD_FBS + COORD_POST_PADDING); \
               tex_v = ig.v >> (COORD_FBS + COORD_POST_PADDING); \
            } \
         } \
         else \
         { \
            tex_u = ig.u >> (COORD_FBS + COORD_POST_PADDING); \
            tex_v = ig.v >> (COORD_FBS + COORD_POST_PADDING); \
         }

/* What the rows of a triangle share, made once for it */
typedef struct
{
   int32_t clipx0, clipx1;    /* the drawing area's columns, upscaled */
   bool    may_read_itself;   /* its texture page is in the drawing area */
   bool    kept;              /* what follows the walk is the cache's */
   gpu_texel_walk walk;
   struct TexCache_t cache[256];
   uint64_t          cache_pos[256];
} gpu_tri;

/* If texels from (u0, v0) to (u1, v1), any numbers that wrap at 256, have
 * part of their cache lines among the w pixels from x of row y. The row is
 * one of the texture page's. */
static bool gpu_texels_reach(const PS_GPU *gpu, const uint32_t y,
      const uint32_t x, const uint32_t w, const int64_t u0, const int64_t u1,
      const int64_t v0, const int64_t v1, const int mo)
{
   uint32_t at, n;
   if ((int64_t)((y - gpu->SUCV.TWY_ADD - (uint32_t)v0) & 255) > v1 - v0)
      return false;
   if ((u0 ^ u1) & ~(int64_t)255)
      return true;
   at = ((gpu->SUCV.TWX_ADD + (uint32_t)(u0 & 255)) >> (2 - mo)) & ~3u;
   n  = (((gpu->SUCV.TWX_ADD + (uint32_t)(u1 & 255)) >> (2 - mo)) | 3u) + 1 - at;
   return ((x - at) & 1023) < n || ((at - x) & 1023) < w;
}

/* If a span that goes where its texture page is, w pixels from ig on and
 * native_w from native_x of row y, takes texels from there as well, as far
 * as its first and last coordinates tell. */
static NO_INLINE bool gpu_span_reads_itself(const PS_GPU *gpu, const uint32_t y,
      const uint32_t native_x, const uint32_t native_w, const i_group *ig,
      const i_deltas *idl, const int32_t w, const bool pct, const int mo)
{
   int64_t u0 = ig->u, v0 = ig->v, u1, v1, t;

   if (~gpu->SUCV.TWX_AND || ~gpu->SUCV.TWY_AND) /* a texture window */
      return true;
   u1 = u0 + (int64_t)(int32_t)idl->du_dx * (w - 1);
   v1 = v0 + (int64_t)(int32_t)idl->dv_dx * (w - 1);
   if (u1 < u0)
   {
      t  = u0;
      u0 = u1;
      u1 = t;
   }
   if (v1 < v0)
   {
      t  = v0;
      v0 = v1;
      v1 = t;
   }
   if (gpu_texels_reach(gpu, y, native_x, native_w, u0 >> 24, u1 >> 24,
            v0 >> 24, v1 >> 24, mo))
      return true;
   /* Perspective-correct ones are somewhere between the vertices' */
   return pct && gpu_texels_reach(gpu, y, native_x, native_w,
         (int64_t)idl->min_u - 1, (int64_t)idl->max_u + 1,
         (int64_t)idl->min_v - 1, (int64_t)idl->max_v + 1, mo);
}

/* A scaled row other than the native one's first takes what the texture
 * cache has, but leaves it as it is where the triangle is drawn over its
 * texture page (gpu_held_row): the lines that it reads are not in the
 * cache when the triangle, or another, has drawn over them. */
static NO_INLINE void gpu_tri_keep_cache(const PS_GPU *gpu, gpu_tri *tri)
{
   memcpy(tri->cache, gpu->TexCache, sizeof(tri->cache));
   if (gpu->tc_track)
      memcpy(tri->cache_pos, gpu->tc_pos, sizeof(tri->cache_pos));
   tri->kept = true;
}

static NO_INLINE void gpu_tri_put_cache(PS_GPU *gpu, const gpu_tri *tri)
{
   memcpy(gpu->TexCache, tri->cache, sizeof(tri->cache));
   if (gpu->tc_track)
      memcpy(gpu->tc_pos, tri->cache_pos, sizeof(tri->cache_pos));
}
/* Shorter spans are drawn sooner than that is done */
#define GPU_KEEP_CACHE_PIXELS 64

GPU_SPAN_INLINE void gpu_tri_start(const PS_GPU *gpu, gpu_tri *tri,
      const i_deltas *idl, const bool pct, const int32_t scale, const int textured,
      const int MO_LIT, const int TRACK)
{
   tri->clipx0 = gpu->ClipX0 * scale;
   tri->clipx1 = gpu->ClipX1 * scale;
   tri->kept   = false;
   if (textured)
   {
      const int32_t top = (int32_t)gpu->SUCV.TWY_ADD;
      tri->may_read_itself = gpu->ClipY1 > 511
         || (gpu->ClipY1 >= top && gpu->ClipY0 <= top + 255
               && gpu_reads_itself(gpu, gpu->SUCV.TWY_ADD, gpu->ClipX0,
                  gpu->ClipX1 - gpu->ClipX0 + 1, MO_LIT));
      gpu_texel_walk_start(gpu, &tri->walk, idl, pct, MO_LIT, TRACK);
   }
}

/* A textured span that may read what it writes, pixel by pixel, with the
 * writes held back (gpu_common.h) */
static NO_INLINE void DrawSpanHeld(PS_GPU *gpu, uint16_t *row,
      uint32_t native_y, int32_t scaled_row, unsigned dither_y, int32_t x, int32_t w,
      const i_group *start, const i_deltas *idl, const bool pct, int gouraud,
      int tm, int mo, int bm, int me, int track)
{
   i_group  ig = *start;
   gpu_held held;
   uint32_t i;
   int32_t  pct_u_buf[PCT_UV_BLOCK];
   int32_t  pct_v_buf[PCT_UV_BLOCK];
   int      pct_idx   = 0;
   int      pct_pos   = 0;
   const bool dither  = DitherEnabled(gpu);
   gpu_held_row scaled;

   scaled.offset = (uint32_t)scaled_row * gpu->vram_pitch;
   scaled.start  = gpu_span_native_coord(gpu, x);
   scaled.width  = gpu_span_native_coord(gpu, x + w - 1) - scaled.start + 1;
   scaled.start += native_y << 10;
   scaled.line   = ~0u;
   gpu_held_start(&held, mo, bm, me, gpu->upscale_factor);
   row += x;
   do
   {
      int32_t  tex_u, tex_v;
      uint16_t fbw;

      if (held.count == held.step + held.ahead)
      {
         for (i = 0; i < held.step; i++)
            if (held.drawn[i])
               GPU_HELD_PLOT(PlotPixel, bm, me, (gpu, row + i, held.pix[i]));
         row += held.step;
         gpu_held_drop(&held, held.step);
      }

      DRAWSPAN_TEX_UV();
      fbw = (scaled_row && !gpu->ov_view)
         ? gpu_held_row_texel(gpu, &scaled, tex_u, tex_v, mo)
         : gpu_held_texel(gpu, tex_u, tex_v, mo, track);
      held.drawn[held.count] = fbw != 0;
      if (fbw && tm)
      {
         uint8_t *dither_offset = dither
            ? &gpu->DitherLUT[dither_y][0][gpu_dither_columns[x]]
            : &gpu->DitherLUT[2][0][3];
         fbw = ModTexel(dither_offset, fbw,
               ig.r >> (COORD_FBS + COORD_POST_PADDING),
               ig.g >> (COORD_FBS + COORD_POST_PADDING),
               ig.b >> (COORD_FBS + COORD_POST_PADDING));
      }
      held.pix[held.count++] = fbw;
      x++;
      ig.u += idl->du_dx;
      ig.v += idl->dv_dx;
      if (gouraud)
      {
         ig.r += idl->dr_dx;
         ig.g += idl->dg_dx;
         ig.b += idl->db_dx;
      }
   } while (--w > 0);
   for (i = 0; i < held.count; i++)
      if (held.drawn[i])
         GPU_HELD_PLOT(PlotPixel, bm, me, (gpu, row + i, held.pix[i]));
}

#define DEFINE_DrawSpanX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, TRACK_LIT) \
static INLINE void DrawSpan_##SUFFIX(PS_GPU *gpu, int y, int32_t wrapped_y, unsigned native_y, const int32_t x_start, const int32_t x_bound, const i_group *at_row, const i_deltas *idl, gpu_tri *tri, const bool pct) \
{ \
   i_group ig; \
   int32_t clipx0; \
   int32_t clipx1; \
   int32_t x_ig_adjust; \
   int32_t w; \
   int32_t x; \
   uint16_t *row; \
   unsigned dither_y; \
   const int32_t scale = (int32_t)gpu->upscale_factor; \
   /* pct UV precompute scratch.  Only used on the textured perspective- \
    * correct path; PCT_UV_BLOCK pixels are SIMD-computed at a time and the \
    * plot loop reads them back.  pct_idx counts down the pixels remaining \
    * in the current block (0 forces a refill).  Kept on stack, fixed size \
    * regardless of span width / upscale. */ \
   int32_t pct_u_buf[PCT_UV_BLOCK]; \
   int32_t pct_v_buf[PCT_UV_BLOCK]; \
   int     pct_idx = 0; \
   int     pct_pos = 0; \
   if (LineSkipTest(gpu, native_y)) \
      return; \
   clipx0 = tri->clipx0; \
   clipx1 = tri->clipx1; \
   x_ig_adjust = x_start; \
   w = x_bound - x_start; \
   /*int32 x = x_start;*/ \
   x = gpu_wrap_draw_coord(x_start, scale); \
   /* The 'bool dither = DitherEnabled(gpu)' from the original was \
    * never read - all uses fall through to direct DitherEnabled() \
    * calls.  Dropped to silence -Wunused-but-set-variable. */ \
   if (x < clipx0) \
   { \
      int32_t delta = clipx0 - x; \
      x_ig_adjust += delta; \
      x += delta; \
      w -= delta; \
   } \
   if ((x + w) > (clipx1 + 1)) \
      w = clipx1 + 1 - x; \
   if (w <= 0) \
      return; \
   /*printf("%d %d %d %d\n", x, w, ClipX0, ClipX1);*/ \
   GPU_GROUP_COPY(&ig, at_row, (TEXTURED_LIT) && pct); \
   AddIDeltas_DX_g##GOURAUD_LIT##_t##TEXTURED_LIT(&ig, idl, x_ig_adjust); \
   /* Step the perspective-correct interpolants to the clipped start \
    * pixel.  Affine UV is stepped above by AddIDeltas_DX/DY; for the \
    * pct path we step the float (1/w, u/w, v/w) the same way.  When \
    * the pct flag is off, idl's pct fields are not initialised, so \
    * the loads are conditional on `pct`. */ \
   if (TEXTURED_LIT && pct) \
   { \
      ig.pct_inv_w    += idl->d_inv_w_dx    * (float)x_ig_adjust + idl->d_inv_w_dy    * (float)y; \
      ig.pct_u_over_w += idl->d_u_over_w_dx * (float)x_ig_adjust + idl->d_u_over_w_dy * (float)y; \
      ig.pct_v_over_w += idl->d_v_over_w_dx * (float)x_ig_adjust + idl->d_v_over_w_dy * (float)y; \
   } \
   /* Else gpu_tri_time has: above a scale of 1, and where lines are \
    * drawn that the hardware skips */ \
   if (GPU_RASTER_CHARGES(gpu)) { \
      if ((GOURAUD_LIT) || (TEXTURED_LIT)) \
         gpu->DrawTimeAvail -= w * 2; \
      else if (((BM_VAL) >= 0) || (ME_LIT)) \
         gpu->DrawTimeAvail -= w + ((w + 1) >> 1); \
      else \
         gpu->DrawTimeAvail -= w; \
   } \
   if (wrapped_y >= 512 * scale) \
      wrapped_y -= 512 * scale; \
   row = GPU_SPAN_ROW(gpu, wrapped_y, x, w); \
   dither_y = (gpu->dither_scale == 1 ? (unsigned)wrapped_y : native_y) & 3; \
   /* Flat opaque spans can write the same word without reading VRAM. */ \
   if (!(TEXTURED_LIT) && !(GOURAUD_LIT) && (BM_VAL) < 0 && !(ME_LIT)) \
   { \
      const unsigned color_shift = COORD_FBS + COORD_POST_PADDING + 3; \
      const uint16_t color = (ig.r >> color_shift) | ((ig.g >> color_shift) << 5) \
         | ((ig.b >> color_shift) << 10) | gpu->MaskSetOR; \
      gpu_fill_span(row + x, w, color); \
      return; \
   } \
   /* The clipped span is contiguous in its destination row. */ \
   if (!(TEXTURED_LIT)) \
   { \
      GPU_ROW_NT(gpu, row, dither_y, x, w, &ig, idl, \
            GOURAUD_LIT, BM_VAL, ME_LIT); \
   } \
   /* Textured spans: texels fetched in order, the rest of the pixel \
    * pipeline in SIMD (DrawSpanVec_T).  Those that may read what they \
    * write have a loop of their own. */ \
   if (TEXTURED_LIT) \
   { \
      int32_t _vt; \
      bool _keep = false; \
      if (tri->may_read_itself) \
      { \
         const uint32_t _nx = gpu_span_native_coord(gpu, x); \
         const uint32_t _nw = gpu_span_native_coord(gpu, x + w - 1) - _nx + 1; \
         if (gpu_reads_itself(gpu, native_y, _nx, _nw, (MO_LIT))) \
         { \
            _keep = wrapped_y % scale != 0 && !gpu->ov_view; \
            if ((_keep && w < GPU_KEEP_CACHE_PIXELS) \
                  || !GPU_SPANS_IN_SIMD \
                  || gpu_span_reads_itself(gpu, native_y & 511, _nx, _nw, \
                     &ig, idl, w, pct, (MO_LIT))) \
            { \
               if (wrapped_y % scale == 0 || gpu->ov_view) \
                  tri->kept = false; \
               DrawSpanHeld(gpu, row, native_y & 511, wrapped_y % scale, \
                     dither_y, x, w, &ig, idl, pct, (GOURAUD_LIT), (TM_LIT), \
                     (MO_LIT), (BM_VAL), (ME_LIT), (TRACK_LIT)); \
               return; \
            } \
         } \
         if (!_keep) \
            tri->kept = false; \
         else if (!tri->kept) \
            gpu_tri_keep_cache(gpu, tri); \
      } \
      _vt = DrawSpanVec_T(gpu, row, dither_y, x, w, &ig, idl, pct, (GOURAUD_LIT), \
            (TM_LIT), (MO_LIT), DitherEnabled(gpu), (BM_VAL), (ME_LIT), \
            (TRACK_LIT), &tri->walk, NULL, NULL); \
      if (_keep) \
         gpu_tri_put_cache(gpu, tri); \
      if (_vt == w) \
         return; \
   } \
   do \
   { \
      const uint32_t r = ig.r >> (COORD_FBS + COORD_POST_PADDING); \
      const uint32_t g = ig.g >> (COORD_FBS + COORD_POST_PADDING); \
      const uint32_t b = ig.b >> (COORD_FBS + COORD_POST_PADDING); \
      uint32_t dither_x = gpu_dither_columns[x]; \
      uint32_t pixel_dither_y = dither_y; \
      /*assert(x >= ClipX0 && x <= ClipX1);*/ \
      if (TEXTURED_LIT) \
      { \
         int32_t tex_u, tex_v; \
         uint16_t fbw; \
         /* Perspective-correct sampling.  Three guards: \
          * (1) inv_w > eps - very small inv_w corresponds to a \
          *     vertex at huge w (effectively at infinity), where \
          *     1/inv_w explodes; fall through to the affine path. \
          * (2) clamp recovered U/V to the convex hull of the three \
          *     vertex UVs.  Critical: the rasteriser walks integer \
          *     pixel positions, but the precise triangle has float \
          *     edges, so pixels at the very boundary land a \
          *     fraction outside the precise triangle and linearly \
          *     extrapolate u/w, v/w, 1/w.  Dividing the \
          *     extrapolated u/w by an inv_w that drifts toward \
          *     zero produces UV values many texels outside the \
          *     vertex range, which the &0xFF wrap below would turn \
          *     into completely wrong texels (visible speckles).  \
          *     The HW fragment shader does the same clamp via \
          *     clamp_coord(vUV) against vTexLimits. \
          * (3) AND with 0xFF on the int result, matching the PSX \
          *     UV byte domain and the affine path's natural uint32 \
          *     wrap; this also turns small negatives produced by \
          *     the rounding bias near vertex U/V=0 into the \
          *     correct 0 (clamp(.,0,max) + +0.5 bias = 0..max+0.5, \
          *     int cast = 0..max, AND = same; for negative inputs \
          *     pre-clamp, the clamp brings them to 0 anyway). \
          * The bias matches the affine seed (gpu_uv_seed). */ \
         DRAWSPAN_TEX_UV(); \
         fbw = GPU_GETTEXEL(MO_LIT, TRACK_LIT)(gpu, tex_u, tex_v); \
         if (fbw) \
         { \
            if (TM_LIT) \
            { \
               uint8_t *dither_offset; \
               if (!DitherEnabled(gpu)) \
               { \
                  dither_x = 3; \
                  pixel_dither_y = 2; \
               } \
               dither_offset = &gpu->DitherLUT[pixel_dither_y][0][dither_x]; \
               fbw = ModTexel(dither_offset, fbw, r, g, b); \
            } \
            PlotPixel_##BM_TAG##_ME##ME_LIT##_T1(gpu, row + x, fbw); \
         } \
      } \
      else \
      { \
         uint16_t pix = 0x8000; \
         if ((GOURAUD_LIT) && DitherEnabled(gpu)) \
         { \
            pix |= gpu->DitherLUT[pixel_dither_y][r][dither_x] << 0; \
            pix |= gpu->DitherLUT[pixel_dither_y][g][dither_x] << 5; \
            pix |= gpu->DitherLUT[pixel_dither_y][b][dither_x] << 10; \
         } \
         else \
         { \
            pix |= (r >> 3) << 0; \
            pix |= (g >> 3) << 5; \
            pix |= (b >> 3) << 10; \
         } \
         PlotPixel_##BM_TAG##_ME##ME_LIT##_T0(gpu, row + x, pix); \
      } \
      x++; \
      AddIDeltas_DX_g##GOURAUD_LIT##_t##TEXTURED_LIT(&ig, idl, 1); \
      /* ig.pct_* are advanced by PCT_UVBatch, not here. */ \
   } while (MDFN_LIKELY(--w > 0)); \
}

/* With the band lanes built, each with the variant they draw with (_tk) */
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawSpan(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawSpanX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0) \
   DEFINE_DrawSpanX(SUFFIX##_tk, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 1)
#else
#define DEFINE_DrawSpan(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawSpanX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0)
#endif

/* DRAWSPAN_T0_BMGROUP and DRAWSPAN_T1_BMGROUP emit the 10
 * (BlendMode * MaskEval) specs for given outer parameters.
 *   T0 (non-textured): TM/MO collapse to 0; only Gouraud varies
 *      across the 2 outer-group calls.
 *   T1 (textured)    : full TM (2) * MO (3) cross product. */

#define DRAWSPAN_T0_BMGROUP(G) \
   DEFINE_DrawSpan(g##G##_t0_BMopaque_TM0_MO0_ME0, G, 0, -1, BMopaque, 0, 0, 0) \
   DEFINE_DrawSpan(g##G##_t0_BMopaque_TM0_MO0_ME1, G, 0, -1, BMopaque, 0, 0, 1) \
   DEFINE_DrawSpan(g##G##_t0_BMavg_TM0_MO0_ME0,    G, 0,  0, BMavg,    0, 0, 0) \
   DEFINE_DrawSpan(g##G##_t0_BMavg_TM0_MO0_ME1,    G, 0,  0, BMavg,    0, 0, 1) \
   DEFINE_DrawSpan(g##G##_t0_BMadd_TM0_MO0_ME0,    G, 0,  1, BMadd,    0, 0, 0) \
   DEFINE_DrawSpan(g##G##_t0_BMadd_TM0_MO0_ME1,    G, 0,  1, BMadd,    0, 0, 1) \
   DEFINE_DrawSpan(g##G##_t0_BMsub_TM0_MO0_ME0,    G, 0,  2, BMsub,    0, 0, 0) \
   DEFINE_DrawSpan(g##G##_t0_BMsub_TM0_MO0_ME1,    G, 0,  2, BMsub,    0, 0, 1) \
   DEFINE_DrawSpan(g##G##_t0_BMaddq_TM0_MO0_ME0,   G, 0,  3, BMaddq,   0, 0, 0) \
   DEFINE_DrawSpan(g##G##_t0_BMaddq_TM0_MO0_ME1,   G, 0,  3, BMaddq,   0, 0, 1)

#define DRAWSPAN_T1_BMGROUP(G, TM, MO) \
   DEFINE_DrawSpan(g##G##_t1_BMopaque_TM##TM##_MO##MO##_ME0, G, 1, -1, BMopaque, TM, MO, 0) \
   DEFINE_DrawSpan(g##G##_t1_BMopaque_TM##TM##_MO##MO##_ME1, G, 1, -1, BMopaque, TM, MO, 1) \
   DEFINE_DrawSpan(g##G##_t1_BMavg_TM##TM##_MO##MO##_ME0,    G, 1,  0, BMavg,    TM, MO, 0) \
   DEFINE_DrawSpan(g##G##_t1_BMavg_TM##TM##_MO##MO##_ME1,    G, 1,  0, BMavg,    TM, MO, 1) \
   DEFINE_DrawSpan(g##G##_t1_BMadd_TM##TM##_MO##MO##_ME0,    G, 1,  1, BMadd,    TM, MO, 0) \
   DEFINE_DrawSpan(g##G##_t1_BMadd_TM##TM##_MO##MO##_ME1,    G, 1,  1, BMadd,    TM, MO, 1) \
   DEFINE_DrawSpan(g##G##_t1_BMsub_TM##TM##_MO##MO##_ME0,    G, 1,  2, BMsub,    TM, MO, 0) \
   DEFINE_DrawSpan(g##G##_t1_BMsub_TM##TM##_MO##MO##_ME1,    G, 1,  2, BMsub,    TM, MO, 1) \
   DEFINE_DrawSpan(g##G##_t1_BMaddq_TM##TM##_MO##MO##_ME0,   G, 1,  3, BMaddq,   TM, MO, 0) \
   DEFINE_DrawSpan(g##G##_t1_BMaddq_TM##TM##_MO##MO##_ME1,   G, 1,  3, BMaddq,   TM, MO, 1)

DRAWSPAN_T0_BMGROUP(0)
DRAWSPAN_T0_BMGROUP(1)

DRAWSPAN_T1_BMGROUP(0, 0, 0)
DRAWSPAN_T1_BMGROUP(0, 0, 1)
DRAWSPAN_T1_BMGROUP(0, 0, 2)
DRAWSPAN_T1_BMGROUP(0, 1, 0)
DRAWSPAN_T1_BMGROUP(0, 1, 1)
DRAWSPAN_T1_BMGROUP(0, 1, 2)
DRAWSPAN_T1_BMGROUP(1, 0, 0)
DRAWSPAN_T1_BMGROUP(1, 0, 1)
DRAWSPAN_T1_BMGROUP(1, 0, 2)
DRAWSPAN_T1_BMGROUP(1, 1, 0)
DRAWSPAN_T1_BMGROUP(1, 1, 1)
DRAWSPAN_T1_BMGROUP(1, 1, 2)

/* One of a triangle's two halves, from a vertex's row up or down to
 * another's: the left and right edges, and what they step by per row */
typedef struct
{
   uint64_t x_coord[2];
   uint64_t x_step[2];
   int32_t  y_coord;
   int32_t  y_bound;
   bool     dec_mode;
} gpu_tripart;

/* Calculates the "core" vertex based on the unsorted input vertices, and
 * sorts the vertices by Y. */
GPU_SPAN_INLINE unsigned gpu_tri_sort(tri_vertex *vertices)
{
   unsigned cvtemp = 0;
   if (vertices[1].x <= vertices[0].x)
   {
      if (vertices[2].x <= vertices[1].x)
         cvtemp = (1 << 2);
      else
         cvtemp = (1 << 1);
   }
   else if (vertices[2].x < vertices[0].x)
      cvtemp = (1 << 2);
   else
      cvtemp = (1 << 0);
   if (vertices[2].y < vertices[1].y)
   {
      vertex_swap(tri_vertex, vertices[2], vertices[1]);
      cvtemp = ((cvtemp >> 1) & 0x2) | ((cvtemp << 1) & 0x4) | (cvtemp & 0x1);
   }
   if (vertices[1].y < vertices[0].y)
   {
      vertex_swap(tri_vertex, vertices[1], vertices[0]);
      cvtemp = ((cvtemp >> 1) & 0x1) | ((cvtemp << 1) & 0x2) | (cvtemp & 0x4);
   }
   if (vertices[2].y < vertices[1].y)
   {
      vertex_swap(tri_vertex, vertices[2], vertices[1]);
      cvtemp = ((cvtemp >> 1) & 0x2) | ((cvtemp << 1) & 0x4) | (cvtemp & 0x1);
   }
   return cvtemp >> 1;
}

/* The two halves of a sorted triangle that has a height, in the order the
 * hardware draws them */
GPU_SPAN_INLINE void gpu_tri_edges(gpu_tripart *tripart,
      const tri_vertex *vertices, const unsigned core_vertex)
{
   int64_t  base_coord;
   int64_t  base_step;
   int64_t  bound_coord_us;
   int64_t  bound_coord_ls;
   bool     right_facing;
   unsigned vo = 0;
   unsigned vp = 0;
   base_coord = MakePolyXFP(vertices[0].x);
   base_step  = gpu_edge_step((vertices[2].x - vertices[0].x), (vertices[2].y - vertices[0].y));
   if (vertices[1].y == vertices[0].y)
   {
      bound_coord_us = 0;
      right_facing = (bool)(vertices[1].x > vertices[0].x);
   }
   else
   {
      bound_coord_us = gpu_edge_step((vertices[1].x - vertices[0].x), (vertices[1].y - vertices[0].y));
      right_facing = (bool)(bound_coord_us > base_step);
   }
   if (vertices[2].y == vertices[1].y)
      bound_coord_ls = 0;
   else
      bound_coord_ls = gpu_edge_step((vertices[2].x - vertices[1].x), (vertices[2].y - vertices[1].y));
   if (core_vertex)
      vo = 1;
   if (core_vertex == 2)
      vp = 3;
   {
      gpu_tripart *tp = &tripart[vo];
      tp->y_coord = vertices[0 ^ vo].y;
      tp->y_bound = vertices[1 ^ vo].y;
      tp->x_coord[right_facing] = MakePolyXFP(vertices[0 ^ vo].x);
      tp->x_step[right_facing] = bound_coord_us;
      tp->x_coord[!right_facing] = base_coord + ((vertices[vo].y - vertices[0].y) * base_step);
      tp->x_step[!right_facing] = base_step;
      tp->dec_mode = vo;
   }
   {
      gpu_tripart *tp = &tripart[vo ^ 1];
      tp->y_coord = vertices[1 ^ vp].y;
      tp->y_bound = vertices[2 ^ vp].y;
      tp->x_coord[right_facing] = MakePolyXFP(vertices[1 ^ vp].x);
      tp->x_step[right_facing] = bound_coord_ls;
      tp->x_coord[!right_facing] = base_coord + ((vertices[1 ^ vp].y - vertices[0].y) * base_step);
      tp->x_step[!right_facing] = base_step;
      tp->dec_mode = vp;
   }
}

/*
 * DrawTriangle - rasterise one triangle.
 *
 * Walks the top and bottom edges to compute scanline x ranges,
 * then calls DrawSpan once per scanline.  Macro parameters
 * pass through verbatim from Command_DrawPolygon below; see
 * DrawSpan above for their semantics.
 *
 * The "core_vertex" selection picks which of the three vertices
 * is the apex (highest or lowest y) and which two form the base.
 * This affects subpixel-correct edge walking on PS1 hardware
 * where the rasterisation order of the three triangle vertices
 * is observable in some games' rendering.
 */
#define DEFINE_DrawTriangleX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, TRACK_LIT) \
GPU_DRAW_LOCAL NO_INLINE void DrawTriangle_##SUFFIX(PS_GPU *gpu, tri_vertex *vertices, const bool pct) \
{ \
   i_deltas idl; \
   gpu_tri  tri; \
   unsigned core_vertex; \
   const int32_t scale = (int32_t)gpu->upscale_factor; \
   int32_t clipy0 = gpu->ClipY0 * scale; \
   int32_t clipy1 = gpu->ClipY1 * scale; \
   bool pct_local = pct; \
   i_group ig; \
   unsigned i; \
   gpu_tripart tripart[2]; \
   core_vertex = gpu_tri_sort(vertices); \
   /* 0-height, abort out. */ \
   if (vertices[0].y == vertices[2].y) \
      return; \
   if (!CalcIDeltas_g##GOURAUD_LIT##_t##TEXTURED_LIT(&idl, &vertices[0], &vertices[1], &vertices[2], (int32_t)gpu->upscale_factor)) \
      return; \
   /* Perspective-correct UV deltas - only when the caller said this \
    * primitive is eligible (textured + PGXP-on + texture-correction \
    * + all w > 0).  CalcIDeltas_Persp uses the precise float verts, \
    * which can degenerate even when the integer ones don't (e.g. all \
    * three projected to the same float coord); fall back to affine \
    * in that case. */ \
   if (TEXTURED_LIT && pct_local) \
   { \
      if (!CalcIDeltas_Persp(&idl, &vertices[0], &vertices[1], &vertices[2])) \
         pct_local = false; \
   } \
   /* [0] should be top vertex, [2] should be bottom vertex, [1] should be off to the side vertex. */ \
   if (TEXTURED_LIT) \
   { \
      ig.u = gpu_uv_seed(vertices[core_vertex].u, (int32_t)gpu->upscale_factor, \
            gpu->may_be_2d, gpu->off_u != 0); \
      ig.v = gpu_uv_seed(vertices[core_vertex].v, (int32_t)gpu->upscale_factor, \
            gpu->may_be_2d, gpu->off_v != 0); \
      idl.pct_bias = gpu_uv_pct_bias((int32_t)gpu->upscale_factor, gpu->may_be_2d); \
      if (pct_local) \
      { \
         /* Seed the perspective interpolants at the core vertex (origin \
          * for the per-pixel DX/DY stepping that DrawSpan does), then \
          * subtract the core vertex's screen-space offset so that \
          * adding (x_ig_adjust, y) inside DrawSpan resolves to the \
          * value at that pixel.  Use the *float* precise[0]/precise[1] \
          * coords for the anchor, not the integer vertices[].x/y - the \
          * (u_corevertex * inv_w_corevertex) seed value is the function \
          * value at the precise float position, and any sub-pixel drift \
          * between precise[0]/precise[1] and the integer vertices.x/y \
          * (which was clobbered to (int)precise[0] earlier) would \
          * otherwise propagate into a UV error of delta * fract(precise) \
          * per pixel.  CalcIDeltas_Persp uses the same precise floats for \
          * the denominator, so this keeps the screen-space math fully \
          * consistent. */ \
         float inv_w = 1.0f / vertices[core_vertex].precise[2]; \
         ig.pct_inv_w    = inv_w; \
         ig.pct_u_over_w = (float)vertices[core_vertex].u * inv_w; \
         ig.pct_v_over_w = (float)vertices[core_vertex].v * inv_w; \
         ig.pct_inv_w    -= idl.d_inv_w_dx    * vertices[core_vertex].precise[0] \
                          + idl.d_inv_w_dy    * vertices[core_vertex].precise[1]; \
         ig.pct_u_over_w -= idl.d_u_over_w_dx * vertices[core_vertex].precise[0] \
                          + idl.d_u_over_w_dy * vertices[core_vertex].precise[1]; \
         ig.pct_v_over_w -= idl.d_v_over_w_dx * vertices[core_vertex].precise[0] \
                          + idl.d_v_over_w_dy * vertices[core_vertex].precise[1]; \
      } \
   } \
   ig.r = (COORD_MF_INT(vertices[core_vertex].r) + (1 << (COORD_FBS - 1))) << COORD_POST_PADDING; \
   ig.g = (COORD_MF_INT(vertices[core_vertex].g) + (1 << (COORD_FBS - 1))) << COORD_POST_PADDING; \
   ig.b = (COORD_MF_INT(vertices[core_vertex].b) + (1 << (COORD_FBS - 1))) << COORD_POST_PADDING; \
   AddIDeltas_DX_g##GOURAUD_LIT##_t##TEXTURED_LIT(&ig, &idl, -vertices[core_vertex].x); \
   AddIDeltas_DY_g##GOURAUD_LIT##_t##TEXTURED_LIT(&ig, &idl, -vertices[core_vertex].y); \
   GPU_ROWS_START(&idl, (GOURAUD_LIT), (TEXTURED_LIT)); \
   if (((TEXTURED_LIT) || (GOURAUD_LIT)) ) \
      GPU_SPAN_STEPS(&idl, (GOURAUD_LIT), (TEXTURED_LIT)); \
   gpu_tri_start(gpu, &tri, &idl, pct_local, scale, (TEXTURED_LIT), (MO_LIT), \
         (TRACK_LIT)); \
   gpu_tri_edges(tripart, vertices, core_vertex); \
   for (i = 0; i < 2; i++) \
   { \
      int32_t yi = tripart[i].y_coord; \
      int32_t yb = tripart[i].y_bound; \
      uint64_t lc = tripart[i].x_coord[0]; \
      uint64_t ls = tripart[i].x_step[0]; \
      uint64_t rc = tripart[i].x_coord[1]; \
      uint64_t rs = tripart[i].x_step[1]; \
      /* The interpolants at each row's x of 0 (the perspective-correct \
       * ones are the triangle's: a span steps them itself) */ \
      i_group at_row = ig; \
      if (yi != yb) \
         AddIDeltas_DY_g##GOURAUD_LIT##_t##TEXTURED_LIT(&at_row, &idl, yi); \
      idl.row_next = tripart[i].dec_mode ? -(int32_t)gpu->vram_pitch \
         : (int32_t)gpu->vram_pitch; \
      if (tripart[i].dec_mode) \
      { \
         while (MDFN_LIKELY(yi > yb)) \
         { \
            int32_t y; \
            unsigned native_y; \
            yi--; \
            lc -= ls; \
            rc -= rs; \
            GPU_ROW_NEXT(&at_row, &idl, 0, g##GOURAUD_LIT##_t##TEXTURED_LIT, GOURAUD_LIT); \
            y = gpu_wrap_draw_coord(yi, scale); \
            if (y < clipy0) \
               break; \
            if (y > clipy1) \
            { \
               if (GPU_RASTER_CHARGES(gpu)) \
                  gpu->DrawTimeAvail -= 2; \
               continue; \
            } \
            native_y = gpu_span_native_coord(gpu, (unsigned)y); \
            if ((TRACK_LIT) && !gpu_band_row(gpu, yi == y ? (int32_t)native_y : gpu_unscale_coord(yi, scale))) \
               continue; \
            DrawSpan_##SUFFIX(gpu, yi, y, native_y, GetPolyXFP_Int(lc), GetPolyXFP_Int(rc), &at_row, &idl, &tri, pct_local); \
         } \
      } \
      else \
      { \
         while (MDFN_LIKELY(yi < yb)) \
         { \
            int32_t y = gpu_wrap_draw_coord(yi, scale); \
            unsigned native_y; \
            if (y > clipy1) \
               break; \
            if (y < clipy0) \
            { \
               if (GPU_RASTER_CHARGES(gpu)) \
                  gpu->DrawTimeAvail -= 2; \
               goto skipit_##SUFFIX; \
            } \
            native_y = gpu_span_native_coord(gpu, (unsigned)y); \
            if ((TRACK_LIT) && !gpu_band_row(gpu, yi == y ? (int32_t)native_y : gpu_unscale_coord(yi, scale))) \
               goto skipit_##SUFFIX; \
            DrawSpan_##SUFFIX(gpu, yi, y, native_y, GetPolyXFP_Int(lc), GetPolyXFP_Int(rc), &at_row, &idl, &tri, pct_local); \
            skipit_##SUFFIX: ; \
            yi++; \
            lc += ls; \
            rc += rs; \
            GPU_ROW_NEXT(&at_row, &idl, 1, g##GOURAUD_LIT##_t##TEXTURED_LIT, GOURAUD_LIT); \
         } \
      } \
   } \
}

/* A drawing mode's triangle is one of the drawing routines (gpu_raster.h:
 * compiled in its gpu_draw_<n>.c, declared in gpu.c) */
#ifdef GPU_DRAW_PART
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawTriangle(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawTriangleX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0) \
   DEFINE_DrawTriangleX(SUFFIX##_tk, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 1)
#else
#define DEFINE_DrawTriangle(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   DEFINE_DrawTriangleX(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, 0)
#endif
#else
#ifdef GPU_HAVE_THREAD
#define DEFINE_DrawTriangle(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   GPU_DRAW_LOCAL void DrawTriangle_##SUFFIX(PS_GPU *gpu, tri_vertex *vertices, const bool pct); \
   GPU_DRAW_LOCAL void DrawTriangle_##SUFFIX##_tk(PS_GPU *gpu, tri_vertex *vertices, const bool pct);
#else
#define DEFINE_DrawTriangle(SUFFIX, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT) \
   GPU_DRAW_LOCAL void DrawTriangle_##SUFFIX(PS_GPU *gpu, tri_vertex *vertices, const bool pct);
#endif
#endif

#define DRAWTRI_T0_BMGROUP(G) \
   DEFINE_DrawTriangle(g##G##_t0_BMopaque_TM0_MO0_ME0, G, 0, -1, BMopaque, 0, 0, 0) \
   DEFINE_DrawTriangle(g##G##_t0_BMopaque_TM0_MO0_ME1, G, 0, -1, BMopaque, 0, 0, 1) \
   DEFINE_DrawTriangle(g##G##_t0_BMavg_TM0_MO0_ME0,    G, 0,  0, BMavg,    0, 0, 0) \
   DEFINE_DrawTriangle(g##G##_t0_BMavg_TM0_MO0_ME1,    G, 0,  0, BMavg,    0, 0, 1) \
   DEFINE_DrawTriangle(g##G##_t0_BMadd_TM0_MO0_ME0,    G, 0,  1, BMadd,    0, 0, 0) \
   DEFINE_DrawTriangle(g##G##_t0_BMadd_TM0_MO0_ME1,    G, 0,  1, BMadd,    0, 0, 1) \
   DEFINE_DrawTriangle(g##G##_t0_BMsub_TM0_MO0_ME0,    G, 0,  2, BMsub,    0, 0, 0) \
   DEFINE_DrawTriangle(g##G##_t0_BMsub_TM0_MO0_ME1,    G, 0,  2, BMsub,    0, 0, 1) \
   DEFINE_DrawTriangle(g##G##_t0_BMaddq_TM0_MO0_ME0,   G, 0,  3, BMaddq,   0, 0, 0) \
   DEFINE_DrawTriangle(g##G##_t0_BMaddq_TM0_MO0_ME1,   G, 0,  3, BMaddq,   0, 0, 1)

#define DRAWTRI_T1_BMGROUP(G, TM, MO) \
   DEFINE_DrawTriangle(g##G##_t1_BMopaque_TM##TM##_MO##MO##_ME0, G, 1, -1, BMopaque, TM, MO, 0) \
   DEFINE_DrawTriangle(g##G##_t1_BMopaque_TM##TM##_MO##MO##_ME1, G, 1, -1, BMopaque, TM, MO, 1) \
   DEFINE_DrawTriangle(g##G##_t1_BMavg_TM##TM##_MO##MO##_ME0,    G, 1,  0, BMavg,    TM, MO, 0) \
   DEFINE_DrawTriangle(g##G##_t1_BMavg_TM##TM##_MO##MO##_ME1,    G, 1,  0, BMavg,    TM, MO, 1) \
   DEFINE_DrawTriangle(g##G##_t1_BMadd_TM##TM##_MO##MO##_ME0,    G, 1,  1, BMadd,    TM, MO, 0) \
   DEFINE_DrawTriangle(g##G##_t1_BMadd_TM##TM##_MO##MO##_ME1,    G, 1,  1, BMadd,    TM, MO, 1) \
   DEFINE_DrawTriangle(g##G##_t1_BMsub_TM##TM##_MO##MO##_ME0,    G, 1,  2, BMsub,    TM, MO, 0) \
   DEFINE_DrawTriangle(g##G##_t1_BMsub_TM##TM##_MO##MO##_ME1,    G, 1,  2, BMsub,    TM, MO, 1) \
   DEFINE_DrawTriangle(g##G##_t1_BMaddq_TM##TM##_MO##MO##_ME0,   G, 1,  3, BMaddq,   TM, MO, 0) \
   DEFINE_DrawTriangle(g##G##_t1_BMaddq_TM##TM##_MO##MO##_ME1,   G, 1,  3, BMaddq,   TM, MO, 1)

GPU_DRAW_SLICE_0(DRAWTRI_T0_BMGROUP(0))
GPU_DRAW_SLICE_2(DRAWTRI_T0_BMGROUP(1))

GPU_DRAW_SLICE_0(DRAWTRI_T1_BMGROUP(0, 0, 0))
GPU_DRAW_SLICE_0(DRAWTRI_T1_BMGROUP(0, 0, 1))
GPU_DRAW_SLICE_0(DRAWTRI_T1_BMGROUP(0, 0, 2))
GPU_DRAW_SLICE_1(DRAWTRI_T1_BMGROUP(0, 1, 0))
GPU_DRAW_SLICE_1(DRAWTRI_T1_BMGROUP(0, 1, 1))
GPU_DRAW_SLICE_1(DRAWTRI_T1_BMGROUP(0, 1, 2))
GPU_DRAW_SLICE_2(DRAWTRI_T1_BMGROUP(1, 0, 0))
GPU_DRAW_SLICE_2(DRAWTRI_T1_BMGROUP(1, 0, 1))
GPU_DRAW_SLICE_2(DRAWTRI_T1_BMGROUP(1, 0, 2))
GPU_DRAW_SLICE_3(DRAWTRI_T1_BMGROUP(1, 1, 0))
GPU_DRAW_SLICE_3(DRAWTRI_T1_BMGROUP(1, 1, 1))
GPU_DRAW_SLICE_3(DRAWTRI_T1_BMGROUP(1, 1, 2))

#ifndef GPU_DRAW_PART

/* What the hardware's time for a row of a triangle depends on: its texture's
 * depth, or without a texture whether it is shaded, only blended or tested
 * against the mask bit, or none of those */
#define TRI_TIME_TM0     0
#define TRI_TIME_TM1     1
#define TRI_TIME_TM2     2
#define TRI_TIME_SHADED  3
#define TRI_TIME_BLENDED 4
#define TRI_TIME_PLAIN   5

GPU_SPAN_INLINE void gpu_tri_time_row(struct timing_walk *walk,
      const int32_t clipx0, const int32_t clipx1, const int32_t x_start,
      const int32_t x_bound, uint32_t u, uint32_t v, const i_deltas *idl,
      const int kind)
{
   int32_t w = x_bound - x_start;
   int32_t x = gpu_wrap_draw_coord(x_start, 1);
   int32_t skipped = 0;

   if (x < clipx0)
   {
      skipped = clipx0 - x;
      x      += skipped;
      w      -= skipped;
   }
   if (x + w > clipx1 + 1)
      w = clipx1 + 1 - x;
   if (w <= 0)
      return;
   walk->time += (kind == TRI_TIME_PLAIN) ? w
      : (kind == TRI_TIME_BLENDED) ? w + ((w + 1) >> 1) : w * 2;
   if (kind <= TRI_TIME_TM2)
   {
      u += idl->du_dx * (uint32_t)(x_start + skipped);
      v += idl->dv_dx * (uint32_t)(x_start + skipped);
      timing_walk_row(walk, u, v, w, kind);
   }
}

/* The time the hardware takes for a triangle, and what it leaves in the
 * texture cache, with nothing drawn: what DrawTriangle charges at 1x. For
 * triangles that are drawn upscaled, by another thread or by a hardware
 * renderer. */
GPU_SPAN_INLINE void gpu_tri_time(PS_GPU *gpu, const tri_vertex *drawn, const int kind)
{
   const uint32_t scale  = gpu->upscale_factor;
   /* In an interlaced picture each row is asked about */
   const bool interlaced = (gpu->DisplayMode & 0x24) == 0x24;
   tri_vertex  vertices[3];
   gpu_tripart tripart[2];
   i_deltas    idl;
   struct timing_walk walk;
   const int32_t clipx0 = gpu->ClipX0, clipx1 = gpu->ClipX1;
   const int32_t clipy0 = gpu->ClipY0, clipy1 = gpu->ClipY1;
   uint32_t    u = 0, v = 0;
   unsigned    core_vertex, i;

   for (i = 0; i < 3; i++)
   {
      vertices[i].x = (scale == 1) ? drawn[i].x : gpu_unscale_coord(drawn[i].x, scale);
      vertices[i].y = (scale == 1) ? drawn[i].y : gpu_unscale_coord(drawn[i].y, scale);
      vertices[i].u = drawn[i].u;
      vertices[i].v = drawn[i].v;
   }
   core_vertex = gpu_tri_sort(vertices);
   if (vertices[0].y == vertices[2].y)
      return;
   if (kind <= TRI_TIME_TM2)
   {
      const tri_vertex *core = &vertices[core_vertex];
      if (!CalcIDeltas_g0_t1(&idl, &vertices[0], &vertices[1], &vertices[2], 1))
         return;
      u = gpu_uv_seed(core->u, 1, gpu->may_be_2d, gpu->off_u != 0)
         - idl.du_dx * (uint32_t)core->x - idl.du_dy * (uint32_t)core->y;
      v = gpu_uv_seed(core->v, 1, gpu->may_be_2d, gpu->off_v != 0)
         - idl.dv_dx * (uint32_t)core->x - idl.dv_dy * (uint32_t)core->y;
   }
   else if (!CalcIDeltas_g0_t0(&idl, &vertices[0], &vertices[1], &vertices[2], 1))
      return;
   gpu_tri_edges(tripart, vertices, core_vertex);
   if (kind <= TRI_TIME_TM2)
      timing_walk_begin(&walk, gpu->TexCacheTimingTag, gpu->last_timing_line,
            idl.du_dx, idl.dv_dx, gpu->SUCV.TWX_AND, gpu->SUCV.TWX_ADD,
            gpu->SUCV.TWY_AND, gpu->SUCV.TWY_ADD, kind);
   else
      walk.time = 0;

   for (i = 0; i < 2; i++)
   {
      const gpu_tripart *tp = &tripart[i];
      const bool     up   = tp->dec_mode;
      const uint64_t ls   = up ? 0u - tp->x_step[0] : tp->x_step[0];
      const uint64_t rs   = up ? 0u - tp->x_step[1] : tp->x_step[1];
      uint64_t lc   = tp->x_coord[0];
      uint64_t rc   = tp->x_coord[1];
      int32_t  yi   = tp->y_coord;
      int32_t  rows = up ? yi - tp->y_bound : tp->y_bound - yi;

      /* Upwards, the row of the vertex itself is not one */
      if (up)
      {
         yi--;
         lc += ls;
         rc += rs;
      }
      for (; rows > 0; rows--, yi += up ? -1 : 1, lc += ls, rc += rs)
      {
         const int32_t y = gpu_wrap_draw_coord(yi, 1);
         uint32_t row_u = 0, row_v = 0;

         /* Rows before the drawing area take time; the first one past it
          * is the end */
         if (up ? y < clipy0 : y > clipy1)
            break;
         if (up ? y > clipy1 : y < clipy0)
         {
            walk.time += 2;
            continue;
         }
         if (interlaced && DfeWouldSkip(gpu, (unsigned)y))
            continue;
         if (kind <= TRI_TIME_TM2)
         {
            row_u = u + idl.du_dy * (uint32_t)yi;
            row_v = v + idl.dv_dy * (uint32_t)yi;
         }
         gpu_tri_time_row(&walk, clipx0, clipx1, GetPolyXFP_Int(lc), GetPolyXFP_Int(rc),
               row_u, row_v, &idl, kind);
      }
   }
   if (kind <= TRI_TIME_TM2)
      gpu->last_timing_line = walk.last;
   gpu->DrawTimeAvail -= walk.time;
}

#define DEFINE_gpu_tri_time(KIND) \
static NO_INLINE void gpu_tri_time_##KIND(PS_GPU *gpu, const tri_vertex *drawn) \
{ \
   gpu_tri_time(gpu, drawn, TRI_TIME_##KIND); \
}

DEFINE_gpu_tri_time(TM0)
DEFINE_gpu_tri_time(TM1)
DEFINE_gpu_tri_time(TM2)
DEFINE_gpu_tri_time(SHADED)
DEFINE_gpu_tri_time(BLENDED)
DEFINE_gpu_tri_time(PLAIN)

#define POLY_TIMING_WALK(gpu, vertices, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, MO_LIT, ME_LIT) \
   do \
   { \
      if ((TEXTURED_LIT) && (MO_LIT) == 0) \
         gpu_tri_time_TM0((gpu), (vertices)); \
      else if ((TEXTURED_LIT) && (MO_LIT) == 1) \
         gpu_tri_time_TM1((gpu), (vertices)); \
      else if (TEXTURED_LIT) \
         gpu_tri_time_TM2((gpu), (vertices)); \
      else if (GOURAUD_LIT) \
         gpu_tri_time_SHADED((gpu), (vertices)); \
      else if ((BM_VAL) >= 0 || (ME_LIT)) \
         gpu_tri_time_BLENDED((gpu), (vertices)); \
      else \
         gpu_tri_time_PLAIN((gpu), (vertices)); \
   } while (0)

/* A triangle the Line Render enhancement adds is drawn, but the hardware
 * never draws it: what it charges and what it leaves in the texture cache
 * are put back, and timing does not walk it. */
static NO_INLINE void gpu_line_added_begin(PS_GPU *g, int32_t *time)
{
   *time = g->DrawTimeAvail;
   memcpy(g->TexCache_line, g->TexCache, sizeof(g->TexCache_line));
   if (g->tc_track)
      memcpy(g->tc_pos_line, g->tc_pos, sizeof(g->tc_pos_line));
}

static NO_INLINE void gpu_line_added_end(PS_GPU *g, int32_t time)
{
   g->DrawTimeAvail = time;
   memcpy(g->TexCache, g->TexCache_line, sizeof(g->TexCache));
   if (g->tc_track)
      memcpy(g->tc_pos, g->tc_pos_line, sizeof(g->tc_pos));
   g->last_tex_line = ~0U;
   g->last_tex_c    = NULL;
}

/* The native rows and columns a triangle can draw, for the lanes */
static NO_INLINE void gpu_fp_poly(PS_GPU *g, const tri_vertex *v)
{
   const unsigned scale = g->upscale_factor;
   int32_t x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
   unsigned k;
   for (k = 1; k < 3; k++)
   {
      if (v[k].x < x0) x0 = v[k].x;
      if (v[k].x > x1) x1 = v[k].x;
      if (v[k].y < y0) y0 = v[k].y;
      if (v[k].y > y1) y1 = v[k].y;
   }
   gpu_fp_write(g, gpu_unscale_coord(x0, scale), gpu_unscale_coord(y0, scale),
         gpu_unscale_coord(x1, scale), gpu_unscale_coord(y1, scale), true);
}

/* Forward declarations for the helper functions defined in
 * gpu_polygon_sub.c.  Since gpu_polygon.c is now itself plain C
 * (textually included into gpu.c, also plain C as of stage 5),
 * these are simple C-linkage forward declarations. */
void Calc_UVOffsets_Adjust_Verts(PS_GPU *gpu, tri_vertex *vertices, unsigned count);
void Reset_UVLimits(PS_GPU *gpu);
void Extend_UVLimits(PS_GPU *gpu, tri_vertex *vertices, unsigned count);
void Finalise_UVLimits(PS_GPU *gpu);
bool Hack_FindLine(PS_GPU *gpu, tri_vertex* vertices, tri_vertex* outVertices);
bool Hack_ForceLine(PS_GPU *gpu, tri_vertex* vertices, tri_vertex* outVertices);

/* No runtime switch on BlendMode / TexMode_TA / TexMult / MaskEval is
 * needed since every parameter is a literal in the macro context.*/
extern int psx_pgxp_2d_tol;

/*
 * Command_DrawPolygon - top-level GP0 polygon command handler.
 *
 * Parses the GP0 command buffer for vertex/colour/uv data,
 * applies the drawing-offset, optionally consults PGXP for
 * subpixel-precision projection, then walks one or two triangles
 * (a triangle for numvertices==3, two tris for numvertices==4).
 *
 * Macro parameters:
 *   SUFFIX        - mangled-name suffix encoding all dimensions
 *   NV_LIT        - 3 or 4: numvertices
 *   GOURAUD_LIT   - 0/1: per-vertex colour
 *   TEXTURED_LIT  - 0/1: texture sampling
 *   BM_VAL        - integer literal blend mode (-1 / 0..3)
 *   BM_TAG        - matching blend tag (BMopaque / BMavg / BMadd /
 *                   BMsub / BMaddq) used in the DrawTriangle_<...>
 *                   mangled call
 *   TM_LIT        - 0/1: texel-colour modulation flag
 *   MO_LIT        - 0/1/2: 4 / 8 / 15bpp texture format
 *   ME_LIT        - 0/1: mask-bit gate
 *   PGXP_LIT      - 0/1: PGXP subpixel-precision path
 *
 * Reached from the GP0 dispatch via:
 *   Commands[0x20..0x3F].fn[] (GPU_CMD_FNS)
 *     -> G_Command_DrawPolygon (PGXP runtime gate, in gpu.cpp)
 *       -> Command_DrawPolygon (this body)
 *         -> DrawTriangle_<...> (per triangle, mangled-name call)
 *           -> DrawSpan_<...> (per scanline)
 *             -> PlotPixel_<...> (per pixel)
 *
 * Every layer is fully macro-specialised, so the entire chain
 * reduces to direct calls under -O2 since all parameters are
 * compile-time literals in the macro context.
 */
/* Flat untextured and raw-texture polygons bypass the dither unit. */
#define POLYGON_DITHER_ENABLED(gpu, textured, modulated, gouraud) \
   (DitherEnabled(gpu) && ((textured) ? (modulated) : (gouraud)))

/* A triangle of one drawing mode (DrawTriangle_*), and its variant that
 * stamps rows and texture cache reads (_tk, with the GPU thread) */
typedef void (*gpu_draw_tri_fn)(PS_GPU *gpu, tri_vertex *vertices, const bool pct);
/* A textured one's also for the colours that make less of it: the same at
 * each vertex, and the one that leaves the texels as they are */
typedef struct
{
   gpu_draw_tri_fn draw, draw_tk;
   gpu_draw_tri_fn flat, flat_tk;
   gpu_draw_tri_fn raw,  raw_tk;
} gpu_draw_tris;
#ifdef GPU_HAVE_THREAD
#define GPU_DRAW_TRIS(NAME) NAME, NAME##_tk
#else
#define GPU_DRAW_TRIS(NAME) NAME, NULL
#endif

static INLINE bool gpu_tri_one_color(const tri_vertex *v, const int gouraud)
{
   return !gouraud || (v[0].r == v[1].r && v[0].g == v[1].g && v[0].b == v[1].b
         && v[0].r == v[2].r && v[0].g == v[2].g && v[0].b == v[2].b);
}

/* The handler's body, once per vertex count, shading, texturing and PGXP:
 * the blend mode, texture modulation, texture depth and mask test only
 * pick the triangle drawn and are passed on, so they are arguments. */
#define DEFINE_Command_DrawPolygon_body(NV_LIT, GOURAUD_LIT, TEXTURED_LIT, PGXP_LIT) \
static NO_INLINE void Command_DrawPolygon_NV##NV_LIT##_G##GOURAUD_LIT##_T##TEXTURED_LIT##_PG##PGXP_LIT( \
      PS_GPU *gpu, const uint32_t *cb, const int poly_bm, const int poly_tm, \
      const int poly_mo, const int poly_me, const gpu_draw_tris *tris) \
{ \
   tri_vertex     vertices[3]; \
   const uint32_t *baseCB = cb; \
   const unsigned cb0     = cb[0]; \
   uint32_t       clut    = 0; \
   unsigned       sv      = 0; \
   bool           invalidW = false; \
   unsigned       v; \
   uint16_t       clut_x, clut_y; \
   tri_vertex     lineVertices[3]; \
   bool           lineFound = false; \
   bool           lineAdded = false; \
   /*uint32_t tpage = 0;*/ \
   vertices[0].x          = 0; \
   vertices[0].y          = 0; \
   vertices[0].u          = 0; \
   vertices[0].v          = 0; \
   vertices[0].r          = 0; \
   vertices[0].g          = 0; \
   vertices[0].b          = 0; \
   vertices[0].precise[0] = 0.0f; \
   vertices[0].precise[1] = 0.0f; \
   vertices[0].precise[2] = 0.0f; \
   vertices[1].x          = 0; \
   vertices[1].y          = 0; \
   vertices[1].u          = 0; \
   vertices[1].v          = 0; \
   vertices[1].r          = 0; \
   vertices[1].g          = 0; \
   vertices[1].b          = 0; \
   vertices[1].precise[0] = 0.0f; \
   vertices[1].precise[1] = 0.0f; \
   vertices[1].precise[2] = 0.0f; \
   vertices[2].x          = 0; \
   vertices[2].y          = 0; \
   vertices[2].u          = 0; \
   vertices[2].v          = 0; \
   vertices[2].r          = 0; \
   vertices[2].g          = 0; \
   vertices[2].b          = 0; \
   vertices[2].precise[0] = 0.0f; \
   vertices[2].precise[1] = 0.0f; \
   vertices[2].precise[2] = 0.0f; \
   /* Base timing is approximate, and could be improved. */ \
   if (NV_LIT == 4 && gpu->InCmd == INCMD_QUAD) \
      gpu->DrawTimeAvail -= (28 + 18); \
   else \
      gpu->DrawTimeAvail -= (64 + 18); \
   if (GOURAUD_LIT && TEXTURED_LIT) \
      gpu->DrawTimeAvail -= 150 * 3; \
   else if (GOURAUD_LIT) \
      gpu->DrawTimeAvail -= 96 * 3; \
   else if (TEXTURED_LIT) \
      gpu->DrawTimeAvail -= 60 * 3; \
   /* if entire previous quad was rejected reset flags */ \
   if (gpu->killQuadPart == 3) \
      gpu->killQuadPart = 0; \
   if (NV_LIT == 4) \
   { \
      if (gpu->InCmd == INCMD_QUAD) \
      { \
         memcpy(&vertices[0], &gpu->InQuad_F3Vertices[1], 2 * sizeof(tri_vertex)); \
         clut     = gpu->InQuad_clut; \
         invalidW = gpu->InQuad_invalidW || \
            gpu->InQuad_projection != (PGXP_LIT ? PGXP_ProjectionMode() : 0); \
         sv       = 2; \
      } \
   } \
   /* else memset(vertices, 0, sizeof(vertices)); */ \
   for (v = sv; v < 3; v++) \
   { \
      int32_t x, y; \
      if (v == 0 || GOURAUD_LIT) \
      { \
         uint32_t raw_color = (*cb & 0xFFFFFF); \
         const PGXP_value *pgxp_col = NULL; \
         const PGXP_fog *pgxp_fog = NULL; \
         const int32_t raw_r = (int32_t)(raw_color & 0xFF); \
         const int32_t raw_g = (int32_t)((raw_color >> 8) & 0xFF); \
         const int32_t raw_b = (int32_t)(raw_color >> 16); \
         vertices[v].r = raw_r; \
         vertices[v].g = raw_g; \
         vertices[v].b = raw_b; \
         /* Renderer slice: recover the GTE's pre-saturation colour where \
          * the shadow is accepted (v==0 covers the flat/command word, \
          * whose CD byte the GTE carries). The accept rule guarantees a \
          * refused or absent shadow degrades to the architectural bytes, \
          * so the miss path below is today's picture exactly. */ \
         /* One accept per word; the shadow and its cue are lent. */ \
         if (PGXP_LIT && GPU_ON_EMU_THREAD(gpu) && psx_pgxp_color) \
         { \
            pgxp_col = PGXP_AcceptColor(cb - baseCB, cb); \
            if (pgxp_col && psx_pgxp_fog) \
               pgxp_fog = PGXP_FogOf(pgxp_col); \
         } \
         if (pgxp_fog) \
         { \
            /* Depth cue recovered: redo the console's mix HERE, per vertex,
             * in float, and hand the rasterizer the finished colour. Two
             * shipped models were measured wrong before this one. Mixing in
             * linearised light breaks against a black far colour (Silent
             * Hill: FC = 0, t -> 1): the console scales by (1 - t), the
             * linear round-trip by (1 - t)^(1/2.2) -- 2-3.5x too bright
             * across the whole fade, which reads as no fog at all.
             * Deferring a gamma-domain mix to the fragment shader is wrong
             * by interpolation ORDER: the console lerps the mixed colour
             * affinely, while a shader mixes interpolated (pre, t) per
             * fragment, and the bilinear pre*t cross-term bows each quad
             * interior a few counts against its neighbour -- alternating
             * diagonal splits render that as a checkerboard on Silent
             * Hill's pavement. Mix-then-interpolate in float matches the
             * console's order and appearance exactly, minus only the 5-bit
             * requantisation banding, which is the point of the feature.
             * Hit and miss vertices agree to within quantisation by
             * construction. */ \
            /* Floor at zero AFTER the mix: the GTE's pre-saturation
             * lighting underflows below zero routinely (a negative MAC
             * requantizes to the architectural 0 byte, so the accept rule
             * passes it), and a negative vertex colour on the fp16 target
             * is anti-light. The mix itself runs on the unfloored values
             * the console used, so the reconstruction stays exact.
             * Over-WHITE survives where t is small; under-zero is not
             * light. */ \
            { int _fch; float _fmix; \
              for (_fch = 0; _fch < 3; _fch++) \
              { \
                 _fmix = pgxp_fog->pre[_fch] + pgxp_fog->t * (pgxp_fog->fc[_fch] - pgxp_fog->pre[_fch]); \
                 vertices[v].cf[_fch] = (_fmix > 0.0f ? _fmix : 0.0f) / 255.0f; \
              } \
            } \
         } \
         else if (pgxp_col) \
         { \
            vertices[v].cf[0] = (pgxp_col->x > 0.0f ? pgxp_col->x : 0.0f) / 255.0f; \
            vertices[v].cf[1] = (pgxp_col->y > 0.0f ? pgxp_col->y : 0.0f) / 255.0f; \
            vertices[v].cf[2] = (pgxp_col->z > 0.0f ? pgxp_col->z : 0.0f) / 255.0f; \
         } \
         else \
         { \
            vertices[v].cf[0] = (float)raw_r / 255.0f; \
            vertices[v].cf[1] = (float)raw_g / 255.0f; \
            vertices[v].cf[2] = (float)raw_b / 255.0f; \
         } \
         cb++; \
      } \
      else \
      { \
         vertices[v].r = vertices[0].r; \
         vertices[v].g = vertices[0].g; \
         vertices[v].b = vertices[0].b; \
         vertices[v].cf[0] = vertices[0].cf[0]; \
         vertices[v].cf[1] = vertices[0].cf[1]; \
         vertices[v].cf[2] = vertices[0].cf[2]; \
      } \
      x = sign_x_to_s32(11, ((int16_t)(*cb & 0xFFFF))); \
      y = sign_x_to_s32(11, ((int16_t)(*cb >> 16))); \
      vertices[v].x = (x + gpu->OffsX) * gpu->upscale_factor; \
      vertices[v].y = (y + gpu->OffsY) * gpu->upscale_factor; \
      if (PGXP_LIT) \
      { \
         OGLVertex vert; \
         gpu_pgxp_vertex(gpu, cb - baseCB, cb, &vert); \
         vertices[v].precise[0] = ((vert.x + (float)gpu->OffsX) * gpu->upscale_factor); \
         vertices[v].precise[1] = ((vert.y + (float)gpu->OffsY) * gpu->upscale_factor); \
         vertices[v].precise[2] = vert.w; \
         if (!vert.valid_w || vert.w <= 0.0) \
            invalidW = true; \
      } \
      else \
      { \
         vertices[v].precise[0] = vertices[v].x; \
         vertices[v].precise[1] = vertices[v].y; \
         invalidW = true; \
      } \
      cb++; \
      if (TEXTURED_LIT) \
      { \
         vertices[v].u = (*cb & 0xFF); \
         vertices[v].v = (*cb >> 8) & 0xFF; \
         if (v == 0) \
         { \
            clut = ((*cb >> 16) & 0xFFFF) << 4; \
            if (poly_mo == 0) \
               Update_CLUT_Cache_TM0(gpu, (*cb >> 16) & 0xFFFF); \
            else if (poly_mo == 1) \
               Update_CLUT_Cache_TM1(gpu, (*cb >> 16) & 0xFFFF); \
            else \
               Update_CLUT_Cache_TM2(gpu, (*cb >> 16) & 0xFFFF); \
         } \
         cb++; \
      } \
   } \
   /* iCB: If any vertices lack w components then set all to 1 */ \
   if (invalidW) \
      for (v = 0; v < 3; v++) \
      { \
         /* lacking w component tends to mean degenerate coordinates */ \
         /* set to non-pgxp value if difference is too great */ \
         if (PGXP_LIT && psx_pgxp_2d_tol >= 0) \
         { \
            float tol = (float)((unsigned)psx_pgxp_2d_tol * gpu->upscale_factor); \
            if ( \
               fabsf(vertices[v].precise[0] - (float)vertices[v].x) > tol || \
               fabsf(vertices[v].precise[1] - (float)vertices[v].y) > tol \
            ) \
            { \
               vertices[v].precise[0] = vertices[v].x; \
               vertices[v].precise[1] = vertices[v].y; \
            } \
         } \
         vertices[v].precise[2] = 1.f; \
      } \
   if (PGXP_LIT && gpu_polygon_watch && GPU_ON_EMU_THREAD(gpu)) \
      gpu_polygon_watch(gpu, vertices, invalidW); \
   /* Retain vertices before applying UV adjustments. */ \
   if (NV_LIT == 4 && gpu->InCmd != INCMD_QUAD) \
      memcpy(&gpu->InQuad_F3Vertices[1], &vertices[1], sizeof(tri_vertex) * 2); \
   /* Classify the quad using the same fallback coordinates sent to the RHI. */ \
   if (NV_LIT == 4 && gpu->InCmd == INCMD_QUAD) \
   { \
      if (invalidW) \
      { \
         if (PGXP_LIT && psx_pgxp_2d_tol >= 0) \
         { \
            float tol = (float)((unsigned)psx_pgxp_2d_tol * gpu->upscale_factor); \
            if ( \
               fabsf(gpu->InQuad_F3Vertices[0].precise[0] - (float)gpu->InQuad_F3Vertices[0].x) > tol || \
               fabsf(gpu->InQuad_F3Vertices[0].precise[1] - (float)gpu->InQuad_F3Vertices[0].y) > tol \
            ) \
            { \
               gpu->InQuad_F3Vertices[0].precise[0] = gpu->InQuad_F3Vertices[0].x; \
               gpu->InQuad_F3Vertices[0].precise[1] = gpu->InQuad_F3Vertices[0].y; \
            } \
         } \
         /* Apply the unit-depth fallback to the retained first vertex too. */ \
         gpu->InQuad_F3Vertices[0].precise[2] = 1.f; \
      } \
   } \
   /* Calculate UV corrections and one-pixel vertex adjustments. */ \
   if (TEXTURED_LIT) \
      Calc_UVOffsets_Adjust_Verts(gpu, vertices, NV_LIT); \
   if (NV_LIT == 4) \
   { \
      if (gpu->InCmd == INCMD_QUAD) \
      { \
         gpu->InCmd = INCMD_NONE; \
      } \
      else \
      { \
         gpu->InCmd = INCMD_QUAD; \
         gpu->InCmd_CC = cb0 >> 24; \
         memcpy(&gpu->InQuad_F3Vertices[0], &vertices[0], sizeof(tri_vertex)); \
         gpu->InQuad_clut = clut; \
         gpu->InQuad_invalidW = invalidW; \
         gpu->InQuad_projection = (PGXP_LIT ? PGXP_ProjectionMode() : 0); \
      } \
   } \
   if (abs(vertices[2].y - vertices[0].y) >= (512 * gpu->upscale_factor) || \
       abs(vertices[2].y - vertices[1].y) >= (512 * gpu->upscale_factor) || \
       abs(vertices[1].y - vertices[0].y) >= (512 * gpu->upscale_factor)) \
   { \
      if (NV_LIT == 4) \
         gpu->killQuadPart |= (gpu->InCmd == INCMD_QUAD) ? 1 : 2; \
      /* hardware renderer still needs to render first triangle */ \
      if ((rhi_intf_is_type() == RHI_SOFTWARE) || (gpu->killQuadPart != 2)) \
         return; \
   } \
   if (abs(vertices[2].x - vertices[0].x) >= (1024 * gpu->upscale_factor) || \
       abs(vertices[2].x - vertices[1].x) >= (1024 * gpu->upscale_factor) || \
       abs(vertices[1].x - vertices[0].x) >= (1024 * gpu->upscale_factor)) \
   { \
      if (NV_LIT == 4) \
         gpu->killQuadPart |= (gpu->InCmd == INCMD_QUAD) ? 1 : 2; \
      /* hardware renderer still needs to render first triangle */ \
      if ((rhi_intf_is_type() == RHI_SOFTWARE) || (gpu->killQuadPart != 2)) \
         return; \
   } \
   clut_x = (clut & (0x3f << 4)); \
   clut_y = (clut >> 10) & 0x1ff; \
   /* Line Render: store second triangle vertices (software renderer modifies originals) */ \
   /* Used to loop drawing code to draw second triangle (avoids second inline call) */ \
   do \
   { \
      enum blending_modes blend_mode = BLEND_MODE_AVERAGE; \
      /* The vertices the hardware gets, which timing walks */ \
      tri_vertex  walk_vertices[3]; \
      tri_vertex *walk = vertices; \
      if (((PGXP_LIT) && rhi_intf_is_type() == RHI_SOFTWARE) \
            || ((TEXTURED_LIT) && (NV_LIT == 3) && line_render_mode == 2)) \
      { \
         memcpy(walk_vertices, vertices, sizeof(walk_vertices)); \
         walk = walk_vertices; \
      } \
      if (TEXTURED_LIT) \
      { \
         if (poly_tm) \
            blend_mode = BLEND_MODE_SUBTRACT; \
         else \
            blend_mode = BLEND_MODE_ADD; \
      } \
      /* Line Renderer: Detect triangles that would resolve as lines at x1 scale and create second triangle to make quad */ \
      if ((line_render_mode != 0) && (!lineFound) && (NV_LIT == 3) && (TEXTURED_LIT)) \
      { \
         if (line_render_mode == 1) \
            lineFound = Hack_FindLine(gpu, vertices, lineVertices);  /* Default enabled */ \
         else if (line_render_mode == 2) \
            lineFound = Hack_ForceLine(gpu, vertices, lineVertices); /* Aggressive mode enabled (causes more artifacts) */ \
         else \
            lineFound = false; \
      } \
      else \
         lineFound = false; \
      if (rhi_intf_is_type() == RHI_OPENGL || rhi_intf_is_type() == RHI_VULKAN) \
      { \
         Reset_UVLimits(gpu); \
         if ((NV_LIT == 4) && (!gpu->killQuadPart)) \
         { \
            if (gpu->InCmd == INCMD_NONE) \
            { \
               /* We have 4 quad vertices, we can push that at once */ \
               tri_vertex *first = &gpu->InQuad_F3Vertices[0]; \
               Extend_UVLimits(gpu, first, 1); \
               Extend_UVLimits(gpu, vertices, 3); \
               Finalise_UVLimits(gpu); \
               if (GPU_ON_EMU_THREAD(gpu)) \
               rhi_intf_push_quad(first->precise[0], \
                  first->precise[1], \
                  first->precise[2], \
                  vertices[0].precise[0], \
                  vertices[0].precise[1], \
                  vertices[0].precise[2], \
                  vertices[1].precise[0], \
                  vertices[1].precise[1], \
                  vertices[1].precise[2], \
                  vertices[2].precise[0], \
                  vertices[2].precise[1], \
                  vertices[2].precise[2], \
                  ((uint32_t)first->r) | ((uint32_t)first->g << 8) | ((uint32_t)first->b << 16), \
                  ((uint32_t)vertices[0].r) | ((uint32_t)vertices[0].g << 8) | ((uint32_t)vertices[0].b << 16), \
                  ((uint32_t)vertices[1].r) | ((uint32_t)vertices[1].g << 8) | ((uint32_t)vertices[1].b << 16), \
                  ((uint32_t)vertices[2].r) | ((uint32_t)vertices[2].g << 8) | ((uint32_t)vertices[2].b << 16), \
                  gpu_precise_quad_rgb(first, vertices), \
                  first->u + gpu->off_u, first->v + gpu->off_v, \
                  vertices[0].u + gpu->off_u, vertices[0].v + gpu->off_v, \
                  vertices[1].u + gpu->off_u, vertices[1].v + gpu->off_v, \
                  vertices[2].u + gpu->off_u, vertices[2].v + gpu->off_v, \
                  gpu->min_u, gpu->min_v, \
                  gpu->max_u, gpu->max_v, \
                  gpu->TexPageX, gpu->TexPageY, \
                  clut_x, clut_y, \
                  blend_mode, \
                  2 - (poly_mo), \
                  POLYGON_DITHER_ENABLED(gpu, TEXTURED_LIT, poly_tm, GOURAUD_LIT), \
                  (poly_bm), \
                  (poly_me), \
                  gpu->MaskSetOR != 0, \
                  false, \
                  gpu->may_be_2d, \
                  (uint32_t)gpu->off_u | ((uint32_t)gpu->off_v << 16)); \
            } \
         } \
         else \
         { \
            tri_vertex *verts; \
            /* Only need to render first triangle that we skipped */ \
            if (gpu->killQuadPart == 2) \
               verts = &gpu->InQuad_F3Vertices[0]; \
            else \
               verts = &vertices[0]; \
            Extend_UVLimits(gpu, verts, 3); \
            Finalise_UVLimits(gpu); \
            /* Push a single triangle */ \
            if (GPU_ON_EMU_THREAD(gpu)) \
            rhi_intf_push_triangle(verts[0].precise[0], \
               verts[0].precise[1], \
               verts[0].precise[2], \
               verts[1].precise[0], \
               verts[1].precise[1], \
               verts[1].precise[2], \
               verts[2].precise[0], \
               verts[2].precise[1], \
               verts[2].precise[2], \
               ((uint32_t)verts[0].r) | ((uint32_t)verts[0].g << 8) | ((uint32_t)verts[0].b << 16), \
               ((uint32_t)verts[1].r) | ((uint32_t)verts[1].g << 8) | ((uint32_t)verts[1].b << 16), \
               ((uint32_t)verts[2].r) | ((uint32_t)verts[2].g << 8) | ((uint32_t)verts[2].b << 16), \
               gpu_precise_tri_rgb(verts), \
               verts[0].u + gpu->off_u, verts[0].v + gpu->off_v, \
               verts[1].u + gpu->off_u, verts[1].v + gpu->off_v, \
               verts[2].u + gpu->off_u, verts[2].v + gpu->off_v, \
               gpu->min_u, gpu->min_v, \
               gpu->max_u, gpu->max_v, \
               gpu->TexPageX, gpu->TexPageY, \
               clut_x, clut_y, \
               blend_mode, \
               2 - (poly_mo), \
               POLYGON_DITHER_ENABLED(gpu, TEXTURED_LIT, poly_tm, GOURAUD_LIT), \
               (poly_bm), \
               (poly_me), \
               gpu->MaskSetOR != 0, \
               gpu->may_be_2d, \
               (uint32_t)gpu->off_u | ((uint32_t)gpu->off_v << 16)); \
            if (gpu->killQuadPart == 2) \
            { \
               gpu->killQuadPart = 0; \
               return; \
            } \
            gpu->killQuadPart = 0; \
         } \
      } \
      if (rhi_intf_is_type() == RHI_SOFTWARE) \
      { \
         if (PGXP_LIT) \
         { \
            uint32_t i; \
            for (i = 0; i < 3; ++i) \
            { \
               vertices[i].x = vertices[i].precise[0]; \
               vertices[i].y = vertices[i].precise[1]; \
            } \
         } \
      } \
      { \
         /* Perspective-correct texturing for the SW rasteriser. \
          * Eligible when this primitive came in through the PGXP \
          * path with valid w (precise[2] still carries the real \
          * GTE-derived value; invalidW forces it to 1, which would \
          * collapse the perspective math to affine but more \
          * expensively), is textured, and the user enabled the \
          * "PGXP Perspective Correct Texturing" core option. \
          * With PGXP_LIT or TEXTURED_LIT 0 at compile time the \
          * whole expression folds to false. */ \
         bool pct = (PGXP_LIT) && (TEXTURED_LIT) \
                    && !invalidW \
                    && PGXP_texture_correction_enabled(); \
         const bool sw = GPU_HAS_SW(gpu); \
         /* Timing from the native walk, drawing on whichever instance \
          * draws: see GPU_RASTER_CHARGES.  Without a software renderer \
          * nothing draws, and the walk charges what drawing would. \
          * Free code's drawing takes no time (GPU_FREE_TIME): no walk. */ \
         if (!lineAdded \
               && (gpu->role == GPU_ROLE_FRONT || GPU_RASTER_WALKS(gpu) || !sw) \
               && !(gpu == &GPU && GPU_FreeLane())) \
            POLY_TIMING_WALK(gpu, walk, GOURAUD_LIT, TEXTURED_LIT, poly_bm, poly_mo, poly_me); \
         if (sw) \
         { \
            if (GPU_FP(gpu)) \
               gpu_fp_poly(gpu, vertices); \
            if (GPU_TOUCHES_VRAM(gpu)) \
            { \
               int32_t time_before = 0; \
               gpu_draw_tri_fn poly_draw    = tris->draw; \
               gpu_draw_tri_fn poly_draw_tk = tris->draw_tk; \
               if ((TEXTURED_LIT) && (!poly_tm || gpu_tri_one_color(vertices, (GOURAUD_LIT)))) \
               { \
                  poly_draw    = tris->flat; \
                  poly_draw_tk = tris->flat_tk; \
                  if (vertices[0].r == 0x80 && vertices[0].g == 0x80 \
                        && vertices[0].b == 0x80 && !DitherEnabled(gpu)) \
                  { \
                     poly_draw    = tris->raw; \
                     poly_draw_tk = tris->raw_tk; \
                  } \
               } \
               if (lineAdded) \
                  gpu_line_added_begin(gpu, &time_before); \
               if (gpu->tc_track && poly_draw_tk) \
               { \
                  gpu->tc_draw += 0x10000; \
                  gpu->tc_row   = 0; \
                  poly_draw_tk(gpu, vertices, pct); \
               } \
               else \
                  poly_draw(gpu, vertices, pct); \
               if (lineAdded) \
                  gpu_line_added_end(gpu, time_before); \
            } \
         } \
      } \
      /* Line Render: Overwrite vertices with those of the second triangle */ \
      if ((lineFound) && (NV_LIT == 3) && (TEXTURED_LIT)) \
      { \
         memcpy(&vertices[0], &lineVertices[0], 3 * sizeof(tri_vertex)); \
         lineAdded = true; \
      } \
   } while (lineFound); \
}

#define DEFINE_Command_DrawPolygon(SUFFIX, NV_LIT, GOURAUD_LIT, TEXTURED_LIT, BM_VAL, BM_TAG, TM_LIT, MO_LIT, ME_LIT, PGXP_LIT) \
static void Command_DrawPolygon_##SUFFIX(PS_GPU *gpu, const uint32_t *cb) \
{ \
   static const gpu_draw_tris tris = { \
      GPU_DRAW_TRIS(DrawTriangle_g##GOURAUD_LIT##_t##TEXTURED_LIT##_##BM_TAG##_TM##TM_LIT##_MO##MO_LIT##_ME##ME_LIT), \
      GPU_DRAW_TRIS(DrawTriangle_g0_t##TEXTURED_LIT##_##BM_TAG##_TM##TM_LIT##_MO##MO_LIT##_ME##ME_LIT), \
      GPU_DRAW_TRIS(DrawTriangle_g0_t##TEXTURED_LIT##_##BM_TAG##_TM0_MO##MO_LIT##_ME##ME_LIT) \
   }; \
   Command_DrawPolygon_NV##NV_LIT##_G##GOURAUD_LIT##_T##TEXTURED_LIT##_PG##PGXP_LIT(gpu, cb, \
         BM_VAL, TM_LIT, MO_LIT, ME_LIT, &tris); \
}

/* CMD_DRAWPOLY_T0_BMGROUP and CMD_DRAWPOLY_T1_BMGROUP emit the
 * 10 (BlendMode * MaskEval) specs for given outer parameters,
 * keeping the explicit-instantiation list short. */

#define CMD_DRAWPOLY_T0_BMGROUP(RAWNV, RAWG, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMopaque_TM0_MO0_ME0_PG##RAWPG, RAWNV, RAWG, 0, -1, BMopaque, 0, 0, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMopaque_TM0_MO0_ME1_PG##RAWPG, RAWNV, RAWG, 0, -1, BMopaque, 0, 0, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMavg_TM0_MO0_ME0_PG##RAWPG, RAWNV, RAWG, 0,  0, BMavg,    0, 0, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMavg_TM0_MO0_ME1_PG##RAWPG, RAWNV, RAWG, 0,  0, BMavg,    0, 0, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMadd_TM0_MO0_ME0_PG##RAWPG, RAWNV, RAWG, 0,  1, BMadd,    0, 0, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMadd_TM0_MO0_ME1_PG##RAWPG, RAWNV, RAWG, 0,  1, BMadd,    0, 0, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMsub_TM0_MO0_ME0_PG##RAWPG, RAWNV, RAWG, 0,  2, BMsub,    0, 0, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMsub_TM0_MO0_ME1_PG##RAWPG, RAWNV, RAWG, 0,  2, BMsub,    0, 0, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMaddq_TM0_MO0_ME0_PG##RAWPG, RAWNV, RAWG, 0,  3, BMaddq,   0, 0, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T0_BMaddq_TM0_MO0_ME1_PG##RAWPG, RAWNV, RAWG, 0,  3, BMaddq,   0, 0, 1, RAWPG)

#define CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, TM, MO, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMopaque_TM##TM##_MO##MO##_ME0_PG##RAWPG, RAWNV, RAWG, 1, -1, BMopaque, TM, MO, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMopaque_TM##TM##_MO##MO##_ME1_PG##RAWPG, RAWNV, RAWG, 1, -1, BMopaque, TM, MO, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMavg_TM##TM##_MO##MO##_ME0_PG##RAWPG, RAWNV, RAWG, 1,  0, BMavg,    TM, MO, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMavg_TM##TM##_MO##MO##_ME1_PG##RAWPG, RAWNV, RAWG, 1,  0, BMavg,    TM, MO, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMadd_TM##TM##_MO##MO##_ME0_PG##RAWPG, RAWNV, RAWG, 1,  1, BMadd,    TM, MO, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMadd_TM##TM##_MO##MO##_ME1_PG##RAWPG, RAWNV, RAWG, 1,  1, BMadd,    TM, MO, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMsub_TM##TM##_MO##MO##_ME0_PG##RAWPG, RAWNV, RAWG, 1,  2, BMsub,    TM, MO, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMsub_TM##TM##_MO##MO##_ME1_PG##RAWPG, RAWNV, RAWG, 1,  2, BMsub,    TM, MO, 1, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMaddq_TM##TM##_MO##MO##_ME0_PG##RAWPG, RAWNV, RAWG, 1,  3, BMaddq,   TM, MO, 0, RAWPG) \
   DEFINE_Command_DrawPolygon(NV##RAWNV##_G##RAWG##_T1_BMaddq_TM##TM##_MO##MO##_ME1_PG##RAWPG, RAWNV, RAWG, 1,  3, BMaddq,   TM, MO, 1, RAWPG)

/* CMD_DRAWPOLY_BMGROUP_ALL emits all 70 (10 non-textured + 60
 * textured) specs for one (NV, G, PG) combination. */
#define CMD_DRAWPOLY_BMGROUP_ALL(RAWNV, RAWG, RAWPG) \
   CMD_DRAWPOLY_T0_BMGROUP(RAWNV, RAWG, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 0, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 1, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 0, 2, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 0, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 1, RAWPG) \
   CMD_DRAWPOLY_T1_BMGROUP(RAWNV, RAWG, 1, 2, RAWPG)

/* The 16 bodies, then the 560 entries of the command table:
 *   2 NV * 2 G * 2 PG * 70 (BM cross) = 560 */
#define CMD_DRAWPOLY_BODIES(RAWNV, RAWG, RAWPG) \
   DEFINE_Command_DrawPolygon_body(RAWNV, RAWG, 0, RAWPG) \
   DEFINE_Command_DrawPolygon_body(RAWNV, RAWG, 1, RAWPG)
CMD_DRAWPOLY_BODIES(3, 0, 0)
CMD_DRAWPOLY_BODIES(3, 0, 1)
CMD_DRAWPOLY_BODIES(3, 1, 0)
CMD_DRAWPOLY_BODIES(3, 1, 1)
CMD_DRAWPOLY_BODIES(4, 0, 0)
CMD_DRAWPOLY_BODIES(4, 0, 1)
CMD_DRAWPOLY_BODIES(4, 1, 0)
CMD_DRAWPOLY_BODIES(4, 1, 1)
CMD_DRAWPOLY_BMGROUP_ALL(3, 0, 0)
CMD_DRAWPOLY_BMGROUP_ALL(3, 0, 1)
CMD_DRAWPOLY_BMGROUP_ALL(3, 1, 0)
CMD_DRAWPOLY_BMGROUP_ALL(3, 1, 1)
CMD_DRAWPOLY_BMGROUP_ALL(4, 0, 0)
CMD_DRAWPOLY_BMGROUP_ALL(4, 0, 1)
CMD_DRAWPOLY_BMGROUP_ALL(4, 1, 0)
CMD_DRAWPOLY_BMGROUP_ALL(4, 1, 1)

#undef POLYGON_DITHER_ENABLED
#undef COORD_POST_PADDING
#undef COORD_FBS
#undef COORD_MF_INT
#endif /* GPU_DRAW_PART */
