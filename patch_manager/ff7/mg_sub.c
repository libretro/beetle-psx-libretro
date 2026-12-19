/* Final Fantasy VII (SCUS-94163): the submarine (MINI/SUBMAR.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * A tick of the submarine is two fields. Its loop draws the tables of the
 * buffer the tick before built (the buffer's index at SM_IDX), turns to
 * the other buffer and clears its table, runs the tick's logic and then
 * its drawing part (0x800A06C4 .. 0x800A0A18: the camera, the terrain,
 * the vessels, the sonar and the gauges, each routine into the buffer of
 * the index), waits (VSync(2) at 0x800A0B3C), shows the buffer the tick
 * before drew and sets this one's drawing environment. So at that wait
 * the tick before goes on show and this tick is built: the presents up to
 * the next flip are the ones between the two.
 *
 * At the start of the drawing part (mg_fps.S's hook of its first call)
 * the words it draws from (areas below) are kept. At the wait, in one free
 * section that puts the RAM, the scratchpad and the GTE back, for
 * k = 1 .. P-1 (P the presents in the tick's fields): every word of the
 * areas set to the tick before's kept words moved k/P of the way to this
 * tick's (a halfword that moves by a step the drawing can show, not a
 * flag, an index or a jump), the index turned to the other buffer, its
 * table cleared, the drawing part run again as the loop runs it, and the
 * buffer's tables drawn as the loop draws them into a picture slot. The
 * pictures are early (README 5.5): the ones between for the presents
 * before the tick's flip, and the tick's own picture, its buffer as
 * built, for the flip itself. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "mg_addr.h"
#include "ff_between.h"

/* SUBMAR.BIN's code (SC) and data (SD) on each release, from the
 * American disc's address: on a PAL disc five words more before
 * 0x800A18E8, the code and the data after them 20 bytes further on; on
 * the original Japanese release the data moved by part, and the code is
 * laid out apart (sm_draw_part's own, SJ) */
#if defined(MG_PAL)
#define SC(a) ((a) >= 0x800a18e8u ? (a) + 20u : (a))
#define SD(a) SC(a)
#elif defined(MG_JP)
#define SD(a) ((a) >= 0x801b0000u ? (a) + 0x1c010u \
      : (a) >= 0x800b5e00u ? (a) + 0x710u \
      : (a) >= 0x800b0c00u ? (a) - 0x8f0u \
      : (a) >= 0x800aeac0u ? (a) - 0x8c0u \
      : (a) >= 0x800ae900u ? (a) - 0x8c4u \
      : (a) >= 0x800ad910u ? (a) - 0x8bcu : (a) - 0x8acu)
/* an address of the Japanese module's own code */
#define SJ(a) (a)
#else
#define SC(a) (a)
#define SD(a) (a)
#endif

#ifndef FF_FPS_STATE
#error "FF_FPS_STATE: the field part's state, whose first word is the setting"
#endif

/* the presents in a tick's two fields (the setting) */
#define SM_N         (*(volatile u32 *)FF_FPS_STATE)

#define FREE         (*(volatile u32 *)0x1f802068)
#define SM_RESTORE() (FREE = 3)
#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUREAD      (*(volatile u32 *)0x1f801810)
#define GP1          (*(volatile u32 *)0x1f801814)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define VCOUNT       (*(volatile s32 *)MG_K(0x80051568))
#define VSYNC_LAST   (*(volatile s32 *)MG_K(0x800504a8))
#define GPU_QUEUE_IN  (*(volatile u32 *)MG_K(0x80062d04))
#define GPU_QUEUE_OUT (*(volatile u32 *)MG_K(0x80062d08))

extern u32 mg_call_fn;
u32 mg_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
void mg_gte_rt_put(const u32 *from);
void mg_gte_h_put(u32 h);
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define CALL(fn)               GAME(fn, 0, 0, 0, 0)
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)
#define ClearOTagR(a, n)       GAME(MG_K(0x8004418cu), a, n, 0, 0)

/* the submarine's */
#define SM_IDX       (*(volatile s16 *)SD(0x800ad3b8u))   /* the buffer built */
#define SM_OT_FIRST  (*(volatile s16 *)SD(0x800ad3bau))   /* its table's first entry drawn */
#define SM_FLAGS     (*(volatile u32 *)SD(0x800ad388u))   /* parts of the screen left out */
#define SM_OT(i)     (SD(0x801b730cu) + (u32)(i) * 0x1800u)
#define SM_OT_N      0x600u
#define SM_TAB2(i)   (SD(0x801c5700u) + (u32)(i) * 0x240u)
#define SM_TAB3      SD(0x801bcf58u)
#define SM_TAB4      SD(0x801bcf08u)
#define SM_DRAWENV(i) (SD(0x800b5e5cu) + (u32)(i) * 92u)
#define SM_DISPENV(i) (SD(0x800b5f14u) + (u32)(i) * 20u)
#define SM_CAM_RT    ((const u32 *)SD(0x800f5f4cu))        /* the GTE's rotation and translation */
#define SM_H         (*(volatile u32 *)SD(0x800ad40cu))   /* the projection's distance */
#define SM_TERRAIN_OT SD(0x801ba348u)                    /* + index * 5600 */
#define SM_SHAKE_X   (*(volatile u16 *)SD(0x800ad978u))
#define SM_SHAKE_Y   (*(volatile u16 *)SD(0x800ad97au))
#define SM_SHAKE_AT  ((volatile u16 *)SD(0x800ad3c8u))
#define SM_BASE_X(i) (*(volatile u16 *)(SD(0x800ad3c0u) + (u32)(i) * 2u))
#define SM_BASE_Y(i) (*(volatile u16 *)(SD(0x800ad3c4u) + (u32)(i) * 2u))

#define SM_MAGIC     0x4d475332u /* "MGS2" */
#define SM_GAP       8
#define SM_STEP_MAX  1024

struct sm_area
{
   u32 at;
   u32 bytes;
};

/* what the drawing part reads that a tick moves: the game's variables,
 * the camera, the vessels and the view's matrix */
#define SM_AREA(a, b) {SD(a), SD(b) - SD(a)}
static const struct sm_area sm_areas[] = {
   SM_AREA(0x800ad380u, 0x800ae000u),
   SM_AREA(0x800ae880u, 0x800aec00u),
   SM_AREA(0x800b08e0u, 0x800b0d00u),
   SM_AREA(0x800c2fc0u, 0x800c3c00u),
   SM_AREA(0x800f5f40u, 0x800f5f80u)
};
#define SM_AREAS (sizeof(sm_areas) / sizeof(sm_areas[0]))
#ifdef MG_JP
#define SM_WORDS 0x817u
#else
#define SM_WORDS 0x828u
#endif

struct sm_set
{
   u32 w[SM_WORDS];
};

struct sm_state
{
   u32 magic;
   u32 cur;
   u32 have_prev;
   s32 last_vcount;
   u32 kept;
   u32 builds;
   u32 pictures;
   u32 refused;
   u32 show_failed;
   u32 late;        /* pictures between left out: their present gone by */
   u32 less;        /* the tick's pictures a present later (README 5.5) */
   u32 present_base;
   u32 base_known;
   u32 flip;
   u32 estate[6];
   u32 req[4];
   u32 test_frac;
   struct sm_set set[2];
};

extern struct sm_state mg_sm;
typedef char sm_state_fits[sizeof(struct sm_state) <= 0x12000 ? 1 : -1];
#define sm mg_sm

static u32 sm_words(void)
{
   u32 i, n = 0;
   for (i = 0; i < SM_AREAS; i++)
      n += sm_areas[i].bytes / 4;
   return n;
}

static void sm_start(void)
{
   if (sm.magic != SM_MAGIC)
   {
      u32 *w = (u32 *)&sm, i;
      for (i = 0; i < sizeof(sm) / 4; i++)
         w[i] = 0;
      sm.magic = SM_MAGIC;
#ifdef MG_TEST_FRAC
      sm.test_frac = MG_TEST_FRAC;
#endif
   }
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 sm_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = sm.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

static void sm_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   sm.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      sm.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   sm.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void sm_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = sm.estate[i];
}

/* ---- the tick's state (mg_fps.S's hook, free code) ------------------ */
/* At the start of the drawing part: the words it draws from */
void mg_sm_keep(void)
{
   struct sm_set *s;
   u32 i, j, n = 0;
   sm_start();
   s = &sm.set[sm.cur & 1];
   for (i = 0; i < SM_AREAS; i++)
   {
      const volatile u32 *p = (const volatile u32 *)sm_areas[i].at;
      for (j = 0; j < sm_areas[i].bytes / 4; j++)
         s->w[n++] = p[j];
   }
   sm.kept = 1;
}

/* a halfword the drawing can show moving: a step of two or more and not
 * past what one tick moves a thing */
static u32 sm_move(u32 a, u32 b, u32 f)
{
   s32 d = (s32)(s16)(b - a);
   if (d >= -1 && d <= 1)
      return b;
   if (d < -SM_STEP_MAX || d > SM_STEP_MAX)
      return b;
   return (a + (u32)((d * (s32)f) >> 12)) & 0xffffu;
}

/* the screen's shake: the drawing area of buffer i moved by it */
static void sm_shake(u32 i)
{
   u16 sx = SM_SHAKE_X, sy = SM_SHAKE_Y;
   volatile u16 *env = (volatile u16 *)SM_DRAWENV(i);
   SM_SHAKE_AT[0] = sx;
   SM_SHAKE_AT[1] = sy;
   env[4] = (u16)(SM_BASE_X(i) + sx);
   env[5] = (u16)(SM_BASE_Y(i) + SM_SHAKE_AT[1]);
}

/* The drawing part as the loop runs it (0x800A06C4 .. 0x800A0A18 on the
 * American disc), into the buffer of the index */
#ifdef MG_JP
/* the original Japanese release's (0x800A0684 .. 0x800A09D0): the same
 * steps, the shading of the sea one routine where the American disc has
 * two */
static void sm_draw_part(void)
{
   u32 i = (u32)SM_IDX & 1u, fl;
   CALL(SJ(0x800a1bc0u));
   mg_gte_h_put(SM_H);
   CALL(SJ(0x800a8970u));
   *(volatile u16 *)SD(0x800aea9au) = *(volatile u16 *)SD(0x800ae8e6u);
   *(volatile u16 *)SD(0x800aea9cu) = *(volatile u16 *)SD(0x800ae8e8u);
   *(volatile u16 *)SD(0x800aea90u) = (u16)(*(volatile s32 *)SD(0x800ae8d0u) >> 12);
   *(volatile u16 *)SD(0x800aea92u) = (u16)(*(volatile s32 *)SD(0x800ae8d4u) >> 12);
   *(volatile u16 *)SD(0x800aea94u) = (u16)(*(volatile s32 *)SD(0x800ae8d8u) >> 12);
   *(volatile u16 *)SD(0x800aea98u) = *(volatile u16 *)SD(0x800ae8e4u);
   GAME(SJ(0x800ab578u), SM_TERRAIN_OT + i * 5600u, *(volatile u32 *)SD(0x800ae980u),
         *(volatile u16 *)SD(0x800ae8e6u), *(volatile u16 *)SD(0x800ae8e8u));
   if (!(SM_FLAGS & 3u))
      CALL(SJ(0x800a8094u));
   mg_gte_rt_put(SM_CAM_RT);
   if (!(SM_FLAGS & 1u))
      CALL(SJ(0x800a3160u));
   CALL(SJ(0x800a1f74u));
   CALL(SJ(0x800aad44u));
   CALL(SJ(0x800a32a0u));
   mg_gte_rt_put(SM_CAM_RT);
   if (!(SM_FLAGS & 3u))
      CALL(SJ(0x800a36ccu));
   CALL(SJ(0x800a42b8u));
   CALL(SJ(0x800a4580u));
   CALL(SJ(0x800a4400u));
   *(volatile u32 *)SM_TAB2(i) = 0x00ffffffu;
   if (!(SM_FLAGS & 2u))
      CALL(SJ(0x800a47e4u));
   if (!(SM_FLAGS & 3u))
      CALL(SJ(0x800a99fcu));
   CALL(SJ(0x800a9f40u));
   CALL(SJ(0x800abb28u));
   CALL(SJ(0x800a119cu));
   if (!(SM_FLAGS & 1u))
      CALL(SJ(0x800a6e7cu));
   sm_shake(i);
   fl = SM_FLAGS;
   if (!(fl & 1u))
   {
      if (!(fl & 2u))
      {
         CALL(SJ(0x800a6fd0u));
         CALL(SJ(0x800a7288u));
      }
      CALL(SJ(0x800a6594u));
   }
   ClearOTagR(SM_TAB3, 8);
   if (!(SM_FLAGS & 2u))
      CALL(SJ(0x800a63ecu));
}
#else
static void sm_draw_part(void)
{
   u32 i = (u32)SM_IDX & 1u, fl;
   CALL(SC(0x800a1be8u));
   mg_gte_h_put(SM_H);
   CALL(SC(0x800a9130u));
   *(volatile u16 *)SD(0x800aea9au) = *(volatile u16 *)SD(0x800ae8e6u);
   *(volatile u16 *)SD(0x800aea9cu) = *(volatile u16 *)SD(0x800ae8e8u);
   *(volatile u16 *)SD(0x800aea90u) = (u16)(*(volatile s32 *)SD(0x800ae8d0u) >> 12);
   *(volatile u16 *)SD(0x800aea92u) = (u16)(*(volatile s32 *)SD(0x800ae8d4u) >> 12);
   *(volatile u16 *)SD(0x800aea94u) = (u16)(*(volatile s32 *)SD(0x800ae8d8u) >> 12);
   *(volatile u16 *)SD(0x800aea98u) = *(volatile u16 *)SD(0x800ae8e4u);
   GAME(SC(0x800abd4cu), SM_TERRAIN_OT + i * 5600u, *(volatile u32 *)SD(0x800ae980u),
         *(volatile u16 *)SD(0x800ae8e6u), *(volatile u16 *)SD(0x800ae8e8u));
   fl = SM_FLAGS;
   if (!(fl & 3u))
   {
      CALL(SC(0x800a832cu));
      CALL(SC(0x800a8944u));
   }
   mg_gte_rt_put(SM_CAM_RT);
   if (!(SM_FLAGS & 1u))
      CALL(SC(0x800a3188u));
   CALL(SC(0x800a1f9cu));
   CALL(SC(0x800ab518u));
   CALL(SC(0x800a32c8u));
   mg_gte_rt_put(SM_CAM_RT);
   if (!(SM_FLAGS & 3u))
      CALL(SC(0x800a36f4u));
   CALL(SC(0x800a435cu));
   CALL(SC(0x800a4624u));
   CALL(SC(0x800a44a4u));
   *(volatile u32 *)SM_TAB2(i) = 0x00ffffffu;
   if (!(SM_FLAGS & 2u))
      CALL(SC(0x800a4914u));
   if (!(SM_FLAGS & 3u))
      CALL(SC(0x800aa1d0u));
   CALL(SC(0x800aa714u));
   CALL(SC(0x800ac2fcu));
   CALL(SC(0x800a11c4u));
   if (!(SM_FLAGS & 1u))
      CALL(SC(0x800a7060u));
   sm_shake(i);
   fl = SM_FLAGS;
   if (!(fl & 1u))
   {
      if (!(fl & 2u))
      {
         CALL(SC(0x800a71b4u));
         CALL(SC(0x800a7468u));
      }
      CALL(SC(0x800a6778u));
   }
   ClearOTagR(SM_TAB3, 8);
   if (!(SM_FLAGS & 2u))
      CALL(SC(0x800a65d0u));
}
#endif

/* ---- a picture between ---------------------------------------------- */
/* own: the tick's own picture, the buffer its drawing part built, drawn
 * as the loop draws it after the wait */
static u32 sm_between(u32 at, u32 f, u32 own)
{
   const struct sm_set *sa = &sm.set[sm.cur ^ 1], *sc = &sm.set[sm.cur];
   u32 cur = (u32)SM_IDX & 1u, q = own ? cur : cur ^ 1u, i, j, n = 0, slot,
       x, y, w, h;
   const volatile short *e;

   /* the slot is the display area q's drawing area lies in: of the two
    * buffers' display environments, the one whose lines hold its first */
   e = (const volatile short *)SM_DRAWENV(q);
   x = (u32)e[0] & 0xffffu;
   y = (u32)e[1] & 0xffffu;
   w = (u32)e[2] & 0xffffu;
   h = (u32)e[3] & 0xffffu;
   for (i = 0; i < 2; i++)
   {
      const volatile short *d = (const volatile short *)SM_DISPENV(i);
      u32 dy = (u32)d[1] & 0xffffu, dh = (u32)d[3] & 0xffffu;
      if (dy <= y && y < dy + dh)
      {
         x = (u32)d[0] & 0xffffu;
         y = dy;
         w = (u32)d[2] & 0xffffu;
         h = dh;
         break;
      }
   }
   slot = at & 7u;
   if (!sm_req(PIC_SAVE, slot, x, y, w, h, 0))
   {
      sm.refused++;
      return 0;
   }
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   for (i = 0; !own && i < SM_AREAS; i++)
   {
      volatile u16 *p = (volatile u16 *)sm_areas[i].at;
      for (j = 0; j < sm_areas[i].bytes / 4; j++, n++)
      {
         u32 wa = sa->w[n], wb = sc->w[n];
         /* a pointer is the tick's: one part of the way can be an
          * address the console cannot load from */
         if (FF_POINTER(wa) || FF_POINTER(wb))
            wa = wb;
         p[j * 2]     = (u16)sm_move(wa & 0xffffu, wb & 0xffffu, f);
         p[j * 2 + 1] = (u16)sm_move(wa >> 16, wb >> 16, f);
      }
   }
   if (!own)
   {
      SM_IDX = (s16)q;
      ClearOTag(SM_OT(q), SM_OT_N);
      sm_draw_part();
   }
   PutDrawEnv(SM_DRAWENV(q));
   DrawOTag(SM_OT(q) + (u32)(s32)SM_OT_FIRST * 4u);
   DrawOTag(SM_TAB2(q));
   DrawOTag(SM_TAB3);
   DrawOTag(SM_TAB4);
   DrawSync(0);
   if (!sm_req(PIC_SHOW, slot, x, y, w, h, at))
      sm.show_failed++;
   sm.pictures++;
   return 1;
}

static u32 sm_flip_present(void)
{
   u32 r = PICTURE_PORT, p = r & 0xffffffu, np = (r >> 24) & 15u,
       nf = r >> 28, base;
   s32 v = VCOUNT, until = VSYNC_LAST + 2;
   if (!nf || !np)
      return 0;
   if (until - v < 1)
      until = v + 1;
   base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
   if (!sm.have_prev
         || !FF_BASE_STANDS(sm.base_known, sm.present_base, base, np, nf))
      sm.present_base = base;
   sm.base_known = FF_RATE(np, nf);
   return (sm.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
}

/* From mg_fps.S at the loop's VSync(2) (0x800A0B3C), after its
 * DrawSync(0), in a free section opened with 2, on patch memory's stack */
void mg_sm_build(void)
{
   u32 n = SM_N, k, p = PICTURE_PORT & 0xffffffu;
   s32 v = VCOUNT;
   sm_start();
   if (v - sm.last_vcount > SM_GAP || v - sm.last_vcount <= 0 || !sm.kept)
      sm.have_prev = 0;
   sm.last_vcount = v;
   sm.flip = sm_flip_present();
   if (!sm.have_prev)
      sm.less = 0;
   if (sm.have_prev && sm.flip && n >= 2 && n <= 4
         && sm_words() == SM_WORDS)
   {
      /* Early (README 5.5): the pictures between are for the presents
       * before the tick's flip and the tick's own picture for the flip,
       * held to the next tick's first. Where the tick's work is done too
       * late for the first of them, all are a present later from then
       * on, evenly */
      u32 shift = n;
      if (sm.less || (((sm.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u)
      {
         sm.less = 1;
         shift   = n - 1;
      }
      sm_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (sm.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            sm.late++;
            continue;
         }
         SM_RESTORE();
         if (!sm_between(at, sm.test_frac ? sm.test_frac : (k << 12) / n, 0))
            break;
      }
      /* the tick's own picture, its buffer as built */
      if (k == n)
      {
         SM_RESTORE();
         sm_between(((sm.flip + n - shift) & 0xffffffu)
               | (n - 1u) << 24, 4096, 1);
      }
      SM_RESTORE();
      sm_estate_put();
   }
   sm.have_prev = sm.kept;
   sm.kept = 0;
   sm.builds++;
   sm.cur = (sm.cur & 1) ^ 1;
}
