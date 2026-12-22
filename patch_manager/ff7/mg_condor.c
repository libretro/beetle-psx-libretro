/* Final Fantasy VII (SCUS-94163): Fort Condor (MINI/CONDOR.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * A tick of the module (0x800B7AEC) is one field: the present of the
 * tick before (0x800B7874: DrawSync(0), VSync(0), PutDrawEnv, PutDispEnv,
 * DrawOTag of the table the tick before built, the other buffer cleared),
 * the mode's logic, and the one routine that draws every screen into the
 * buffer's table (0x800B9668, called at 0x800B7EA0). The table the present
 * shows is the one of the tick before, so the pictures between the tick
 * before's state and the one before that are both known at this wait.
 *
 * Before the drawing, the words it takes its pictures from (areas below:
 * the units' records, the layers, the scrolls and the models' state) are
 * kept. At the wait, in one free
 * section that puts the RAM, the scratchpad and the GTE back, for
 * k = 1 .. P-1 (P the presents in the tick's fields): every word of the
 * areas is set to the tick before's kept words moved k/P of the way to
 * the kept ones of the tick after (a word that moves by a step the
 * drawing can show, not a flag, an index or a jump), the buffer's table
 * cleared, the game's drawing into it, and its present without the flip
 * into a picture slot. The pictures are early (README 5.5): the ones
 * between for the presents before the flip, and the tick before's own
 * picture, its table as built, for the flip itself, where the game shows
 * the one before that. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "mg_addr.h"

extern const volatile u32 mg_regs[];   /* the registers a hook kept (mg.ld) */
#include "ff_between.h"

#ifndef FF_FPS_STATE
#error "FF_FPS_STATE: the field part's state, whose first word is the setting"
#endif

#define FREE         (*(volatile u32 *)0x1f802068)
#define CD_RESTORE() (FREE = 3)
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
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)

/* the module's: two buffers (a drawing environment, a display one, the
 * table, the primitives), the one being built, the tick count, the mode */
/* CONDOR.BIN on the original Japanese release: 45 words fewer, its code
 * and data 180 bytes lower, 188 from 0x8012B700 on */
#ifdef MG_JP
#define CD(a) ((a) < 0x8012b700u ? (a) - 180u : (a) - 188u)
#else
#define CD(a) (a)
#endif
#define CD_BUF_A     CD(0x8011cbbcu)
#define CD_BUF_B     CD(0x80123578u)
#define CD_BUF_AT    (*(volatile u32 *)CD(0x80129f34u))
#define CD_TICKS     (*(volatile u32 *)CD(0x8012c3ccu))
#define CD_MODE      (*(volatile u32 *)CD(0x8012c3ecu))
#define CD_DRAW      CD(0x800b9668u)

#define CD_MAGIC     0x4d474632u /* "MGF2" */
#define CD_GAP       8
#define CD_STEP_MAX  1024

struct cd_area
{
   u32 at;
   u32 bytes;
};

/* what the drawing reads and changes between ticks: the models' state, the
 * units' records, the layers' records and the scrolls. Each is needed:
 * with one left out a picture of the tick's own words (k = P) is not the
 * tick's picture in some screen */
static const struct cd_area cd_areas[] = {
#if defined(MG_INT)
   /* (the executable's data, 0x9AC lower on the International release,
    * 0x1868 on the original Japanese one) */
   {0x80095c54u, 0x1100u},
#elif defined(MG_JP)
   {0x80094d98u, 0x1100u},
#else
   {0x80096600u, 0x1100u},
#endif
   {CD(0x800be800u), 0x2400u},
   {CD(0x8010b800u), 0x0c00u},
   {CD(0x8012c000u), 0x0700u}
};
#define CD_AREAS (sizeof(cd_areas) / sizeof(cd_areas[0]))
#define CD_WORDS 0x1200u

struct cd_set
{
   u32 mode;
   u32 w[CD_WORDS];
};

struct cd_state
{
   u32 magic;
   u32 cur;
   u32 have_prev;
   s32 last_vcount;
   s32 last_until;
   u32 kept;
   u32 builds;
   u32 pictures;
   u32 refused;
   u32 show_failed;
   u32 late;        /* pictures between left out: their present gone by */
   u32 less;        /* the tick's pictures a present later (README 5.5) */
   u32 last_flip;   /* the flip before's present */
   u32 present_base;
   u32 base_known;
   u32 flip;
   u32 estate[6];
   u32 req[4];
   u32 test_frac;
   struct cd_set set[2];
#ifdef MG_PROBE
   u32 probe_at;
   u32 probe[256][2];
#endif
};

extern struct cd_state mg_cd;
typedef char cd_state_fits[sizeof(struct cd_state) <= 0x12000 ? 1 : -1];
#define cd mg_cd

static void cd_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

static u32 cd_words(void)
{
   u32 i, n = 0;
   for (i = 0; i < CD_AREAS; i++)
      n += cd_areas[i].bytes / 4;
   return n;
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 cd_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = cd.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

static void cd_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   cd.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      cd.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   cd.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void cd_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = cd.estate[i];
}

/* ---- the tick's state ----------------------------------------------- */
/* From mg_fps.S before the drawing (0x800B7EA0), free code: the words
 * the drawing takes its pictures from */
void mg_cd_keep(void)
{
   struct cd_set *s;
   u32 i, j, n = 0;
   if (cd.magic != CD_MAGIC)
   {
      cd_zero((u32 *)&cd, sizeof(cd) / 4);
      cd.magic = CD_MAGIC;
#ifdef MG_TEST_FRAC
      cd.test_frac = MG_TEST_FRAC;
#endif
   }
#ifdef MG_PROBE
   {
      const volatile u32 *r = (const volatile u32 *)0x80000000u;
      u32 h = 2166136261u, *l = cd.probe[cd.probe_at++ & 255], q;
      for (q = 0; q < 0x200000u / 4; q++)
         h = (h ^ r[q]) * 16777619u;
      l[0] = (u32)VCOUNT;
      l[1] = h;
   }
#endif
   s = &cd.set[cd.cur & 1];
   s->mode = CD_MODE;
   for (i = 0; i < CD_AREAS; i++)
   {
      const volatile u32 *p = (const volatile u32 *)cd_areas[i].at;
      for (j = 0; j < cd_areas[i].bytes / 4; j++)
         s->w[n++] = p[j];
   }
   if (cd.have_prev && cd.set[(cd.cur & 1) ^ 1].mode != s->mode)
      cd.have_prev = 0;
   cd.kept = 1;
}

/* a halfword the drawing can show moving: a step of two or more and not
 * past what one tick moves a thing */
static u32 cd_move(u32 a, u32 b, u32 f)
{
   s32 d = (s32)(s16)(b - a);
   if (d >= -1 && d <= 1)
      return b;
   if (d < -CD_STEP_MAX || d > CD_STEP_MAX)
      return b;
   return (a + (u32)((d * (s32)f) >> 12)) & 0xffffu;
}

/* ---- a picture between ---------------------------------------------- */
/* own: the picture of the table as the tick before built it, drawn as
 * the present draws it after the wait */
static u32 cd_between(u32 at, u32 f, u32 own)
{
   const struct cd_set *sa = &cd.set[cd.cur ^ 1], *sc = &cd.set[cd.cur];
   u32 buf = CD_BUF_AT, env, i, j, n = 0, slot, x, y, w, h;
   const short *e;

   env = (CD_TICKS & 1u) ? CD_BUF_A : CD_BUF_B;
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   if (!own)
   {
      for (i = 0; i < CD_AREAS; i++)
      {
         volatile u16 *p = (volatile u16 *)cd_areas[i].at;
         for (j = 0; j < cd_areas[i].bytes / 4; j++, n++)
         {
            u32 wa = sa->w[n], wb = sc->w[n];
            /* a pointer is the tick's: one part of the way can be an
             * address the console cannot load from */
            if (FF_POINTER(wa) || FF_POINTER(wb))
               wa = wb;
            p[j * 2]     = (u16)cd_move(wa & 0xffffu, wb & 0xffffu, f);
            p[j * 2 + 1] = (u16)cd_move(wa >> 16, wb >> 16, f);
         }
      }
      ClearOTag(buf + 0x70u, 0x1000);
      GAME(CD_DRAW, 0, 0, 0, 0);
   }
   /* the area the environment draws into: what the other one's display
    * environment shows */
   e = (const short *)((env == CD_BUF_A ? CD_BUF_B : CD_BUF_A) + 0x5cu);
   x = (u32)e[0] & 0xffffu;
   y = (u32)e[1] & 0xffffu;
   w = (u32)e[2] & 0xffffu;
   h = (u32)e[3] & 0xffffu;
   slot = at & 7u;
   if (!cd_req(PIC_SAVE, slot, x, y, w, h, 0))
   {
      cd.refused++;
      return 0;
   }
   PutDrawEnv(env);
   DrawOTag(buf + 0x406cu);
   DrawSync(0);
   if (!cd_req(PIC_SHOW, slot, x, y, w, h, at))
      cd.show_failed++;
   cd.pictures++;
   return 1;
}

/* From mg_fps.S at the present's VSync(0) (0x800B7978), after its
 * DrawSync(0), in a free section opened with 2, on patch memory's stack:
 * $a0 (mode) is the wait's argument */
void mg_cd_build(void)
{
   const volatile u32 *r = mg_regs;
   u32 mode = r[4], np, nf, rr = PICTURE_PORT, p = rr & 0xffffffu, base, k;
   u32 pres = 0, n;
   s32 v = VCOUNT, until, f;
   np = (rr >> 24) & 15u;
   nf = rr >> 28;
   if (cd.magic != CD_MAGIC)
      return;
   until = VSYNC_LAST + (s32)(mode ? mode : 1);
   if (until - v < 1)
      until = v + 1;
   if (v - cd.last_vcount > CD_GAP || v - cd.last_vcount <= 0)
      cd.have_prev = 0;
   cd.last_vcount = v;
   if (!cd.kept)
   {
      cd.last_until = until;
      cd.have_prev = 0;
      return;
   }
   cd.kept = 0;
   f = until - cd.last_until;
   cd.last_until = until;
   if (nf && np)
   {
      base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
      if (!cd.have_prev
            || !FF_BASE_STANDS(cd.base_known, cd.present_base, base, np, nf))
         cd.present_base = base;
      cd.base_known = FF_RATE(np, nf);
      cd.flip = (cd.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
      if (f > 0)
         pres = FF_PRESENTS_AFTER(until, f, np, nf);
   }
   if (!cd.have_prev)
      cd.less = 0;
   /* Early (README 5.5): the picture before is on show from the flip
    * before, so the pictures between it and the table's are for the
    * n - 1 presents from there to this flip, and the table's own picture
    * for the flip, held over the presents of its field. Where the work is
    * done too late for the first of them, all are a present later from
    * then on, evenly */
   n = (cd.flip - cd.last_flip) & 0xffffffu;
   if (cd.have_prev && cd.flip && pres >= 1 && pres <= 4 && n >= 1 && n <= 4
         && cd_words() == CD_WORDS)
   {
      u32 shift = n;
      if (cd.less || (n > 1
               && (((cd.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u))
      {
         cd.less = 1;
         shift   = n - 1;
      }
      cd_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (cd.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            cd.late++;
            continue;
         }
         CD_RESTORE();
         if (!cd_between(at, cd.test_frac ? cd.test_frac : (k << 12) / n, 0))
            break;
      }
      /* the table's own picture, as built */
      if (k == n)
      {
         CD_RESTORE();
         cd_between(((cd.flip + n - shift) & 0xffffffu) | (pres - 1u) << 24,
               4096, 1);
      }
      CD_RESTORE();
      cd_estate_put();
   }
   cd.last_flip = cd.flip;
   cd.have_prev = 1;
   cd.builds++;
   cd.cur = (cd.cur & 1) ^ 1;
}
