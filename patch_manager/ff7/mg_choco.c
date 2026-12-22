/* Final Fantasy VII (SCUS-94163): the chocobo race (MINI/CHOCOBO.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * The race builds a tick's picture into one of two packet buffers (0x800F5074
 * is the one being built): the course's primitives, the bones of each model
 * (0x800AF11C sets them in the camera's space) and the models drawn from
 * them (0x800AE534), then waits for the tick's end (VSync(2), 0x800A0C80),
 * draws the head-up display into the same buffer and presents it. The
 * display it flips to at the wait is the area of the tick before, so state
 * t is seen from the flip after the wait of tick t+1, and the presents
 * between the flip after the wait of tick t and the one after tick t+1's
 * are the ones between state t-1 and state t: both are known at tick t's
 * wait, which is where this code is entered (mg_fps.S).
 *
 * At the wait, in one free section that puts the RAM, the scratchpad and
 * the GTE back, for k = 1 .. N-1 (N the presents in a tick of two fields):
 * the camera (0x800B7544, a matrix and a place) and every bone the tick set
 * k/N of the way from the tick before's to this tick's, the tick's own
 * buffer cleared as the race clears it, the course, the models and the
 * head-up display (with the count one on, as the race draws it after the
 * wait) drawn into it by the race's own routines, and the race's present
 * without its flip into a picture slot. The pictures are early (README
 * 5.5): the ones between for the presents before the tick's flip, and the
 * tick's own picture, its buffer as built with the head-up display drawn
 * into it, for the flip itself.
 * mg_fps.S keeps each entry the tick passed to 0x800AF11C. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "mg_addr.h"

extern const volatile u32 mg_regs[];   /* the registers a hook kept (mg.ld) */
#include "ff_between.h"

/* this module's addresses on a PAL disc: its code has 5 words
 * more before them */
#if defined(MG_PAL)
#define MG_A(a) ((a) < 0x800a19fcu ? (a) : (a) + 0x14u)
#elif defined(MG_INT)
/* and on the International one: 0x8C0 bytes more of code before the
 * course's draws, 0x9B8 before the rest of it, its data 0x95C on */
#define MG_A(a) ((a) < 0x800a1700u ? (a) : (a) < 0x800a3500u ? (a) + 0x8c0u \
      : (a) < 0x800b2700u ? (a) + 0x9b8u : (a) + 0x95cu)
#elif defined(MG_JP)
/* and on the original Japanese one (disc 2's FIELD/CHOCOBO.BIN): a build
 * with its routines a word or twenty either way, each found by the
 * race's own calls of it, and its data 28 or 32 bytes lower */
#define MG_A(a) ((a) == 0x800a2984u ? 0x800a2980u \
      : (a) == 0x800a2afcu ? 0x800a2af8u \
      : (a) == 0x800ae534u ? 0x800ae584u \
      : (a) == 0x800a8ae8u ? 0x800a8abcu \
      : (a) >= 0x800f5000u ? (a) - 32u \
      : (a) == 0x800b75ccu ? (a) - 32u \
      : (a) >= 0x800b7000u ? (a) - 28u : (a))
#else
#define MG_A(a) (a)
#endif

#ifndef FF_FPS_STATE
#error "FF_FPS_STATE: the field part's state, whose first word is the setting"
#endif
#define CH_N         (*(volatile u32 *)FF_FPS_STATE)

#define FREE         (*(volatile u32 *)0x1f802068)
#define CH_RESTORE() (FREE = 3)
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
void mg_scratch_call(u32 fn);
void mg_gte_rt_put(const u32 *from);
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearImage(a, r, g, b) GAME(MG_K(0x80043f6cu), a, r, g, b)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)
#define ClearOTagR(a, n)       GAME(MG_K(0x8004418cu), a, n, 0, 0)

/* the race's */
#define BG_DRAW      MG_A(0x800a2984u)   /* the background (scratchpad stack) */
#define COURSE_DRAW  MG_A(0x800a2afcu)   /* the course (scratchpad stack) */
#define MODEL_DRAW   MG_A(0x800ae534u)
#define HUD_DRAW     MG_A(0x800a8ae8u)   /* the display (scratchpad stack) */
#define BUF          (*(volatile u32 *)MG_A(0x800f5074))
#define QUEUED       (*(volatile s32 *)MG_A(0x800f5078))
#define QUEUE(i)     (*(volatile u32 *)(MG_A(0x800f50a0u) + 4u * (u32)(i)))
#define TICKS        (*(volatile u32 *)MG_A(0x800b7538))
#define CAMERA       ((volatile u32 *)MG_A(0x800b7544))
#define COURSES      (*(volatile u32 *)MG_A(0x800b7500))
#define LEADER       (*(volatile s32 *)MG_A(0x800b753c))
#define BIRD(i)      (MG_A(0x800b75ccu) + (u32)(i) * 0xa4u)
#define DRAWENV(b)   ((b) + 0x1ea70u)

#define CH_MAGIC     0x4d474332u /* "MGC2" */
#define CH_GAP       8           /* fields between two waits that are still
                                  * neighbouring ticks */
#define CH_ENTRIES   16
#define CH_BONES     32
#define CH_POOL      (CH_ENTRIES * CH_BONES * 8)
/* further apart than this between two ticks is a cut, not a move */
#define CH_CUT_T     2048
#define CH_CUT_M     2048
#define CH_ROT_MAX   4160

struct ch_entry
{
   u32 out;       /* the first bone's matrix */
   u32 bones;
   u32 at;        /* words into the set's pool */
};

struct ch_set
{
   u32 rec[CH_ENTRIES];   /* the entries the tick passed to 0x800AF11C */
   u32 nrec;
   struct ch_entry e[CH_ENTRIES];
   u32 ne;
   u32 cam[8];
   u32 pool[CH_POOL];
};

struct ch_state
{
   u32 magic;
   u32 cur;        /* the set the tick being built keeps its entries in */
   u32 have_prev;
   s32 last_vcount;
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
   u32 test_frac;  /* test builds: nonzero, every picture between at this
                    * fraction (4096: the tick's own state) */
   struct ch_set set[2];
#ifdef MG_PROBE
   u32 probe_at;
   u32 probe[256][2];
#endif
};

extern struct ch_state mg_ch;
/* mg.ld: the state from 0x8086C000 to 0x8087E000, the stack above */
typedef char ch_state_fits[sizeof(struct ch_state) <= 0x12000 ? 1 : -1];
#define ch mg_ch

static s32 ch_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 ch_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

static void ch_copy(volatile u32 *to, const volatile u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static void ch_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

/* A matrix of the race's: nine rotation halfwords of 4096 for one, a
 * spare halfword, three translation words */
static int ch_rot_ok(const u32 *m)
{
   u32 i;
   for (i = 0; i < 9; i++)
   {
      s32 v = ((const s16 *)m)[i];
      if (ch_abs(v) > CH_ROT_MAX)
         return 0;
   }
   return 1;
}

static void ch_mat_lerp(volatile u32 *to, const u32 *a, const u32 *b, u32 f)
{
   u32 i;
   if (!ch_rot_ok(a) || !ch_rot_ok(b))
      return;
   for (i = 0; i < 9; i++)
      if (ch_abs(((const s16 *)b)[i] - ((const s16 *)a)[i]) > CH_CUT_M)
         return;
   for (i = 5; i < 8; i++)
      if (ch_abs((s32)b[i] - (s32)a[i]) > CH_CUT_T)
         return;
   for (i = 0; i < 9; i += 2)
   {
      s32 lo = ch_lerp(((const s16 *)a)[i], ((const s16 *)b)[i], f);
      s32 hi = i + 1 < 9 ? ch_lerp(((const s16 *)a)[i + 1],
            ((const s16 *)b)[i + 1], f) : (s32)(b[4] >> 16);
      to[i >> 1] = ((u32)lo & 0xffff) | ((u32)hi << 16);
   }
   for (i = 5; i < 8; i++)
      to[i] = (u32)ch_lerp((s32)a[i], (s32)b[i], f);
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 ch_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = ch.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* The present the flip after this wait shows at: the field VSync(2) waits
 * for (two from the last wait, one from now at the least) at the core's P
 * presents in F fields; the present a field begins at is the least of
 * (present - field * P / F) seen while ticks follow each other; the flip
 * is seen from the first present that begins at or after its field (one
 * that begins before shows the picture before, whole) */
static u32 ch_flip_present(void)
{
   u32 r = PICTURE_PORT, p = r & 0xffffffu, np = (r >> 24) & 15u,
       nf = r >> 28, base;
   s32 v = VCOUNT, until = VSYNC_LAST + 2;
   if (!nf || !np)
      return 0;
   if (until - v < 1)
      until = v + 1;
   base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
   if (!ch.have_prev
         || !FF_BASE_STANDS(ch.base_known, ch.present_base, base, np, nf))
      ch.present_base = base;
   ch.base_known = FF_RATE(np, nf);
   return (ch.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
}

/* ---- the GPU's drawing settings, put back as they were -------------- */
static void ch_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   ch.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      ch.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   ch.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void ch_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = ch.estate[i];
}

/* ---- a tick's state ------------------------------------------------- */
/* From mg_fps.S at every call of 0x800AF11C, free code, every register
 * kept: the entry the tick sets the bones of */
void mg_ch_keep_entry(void)
{
   const volatile u32 *r = mg_regs;
   struct ch_set *s = &ch.set[ch.cur & 1];
   if (ch.magic != CH_MAGIC || s->nrec >= CH_ENTRIES)
      return;
   s->rec[s->nrec++] = r[4];
}

/* The camera and the bones this tick's build left */
static void ch_keep(struct ch_set *s)
{
   u32 i, at = 0, n = 0;
   ch_copy(s->cam, CAMERA, 8);
   for (i = 0; i < s->nrec; i++)
   {
      u32 e = s->rec[i], out, bones, j;
      if (e < 0x80010000u || e >= 0x801ffff0u)
         continue;
      /* the matrices after the root's: as many as the entry's parts less
       * the root (what follows is the models' primitives) */
      out   = *(volatile u32 *)(e + 0x20) + 0x20;
      bones = *(volatile u8 *)(e + 2);
      if (out < 0x80010000u || out >= 0x801ff000u || bones < 2)
         continue;
      bones--;
      if (bones > CH_BONES)
         bones = CH_BONES;
      for (j = 0; j < n; j++)
         if (s->e[j].out == out)
            break;
      if (j < n || at + bones * 8 > CH_POOL)
         continue;
      s->e[n].out   = out;
      s->e[n].bones = bones;
      s->e[n].at    = at;
      ch_copy(&s->pool[at], (volatile u32 *)out, bones * 8);
      at += bones * 8;
      n++;
   }
   s->ne = n;
}

static void ch_bones_between(const struct ch_set *a, const struct ch_set *b,
      u32 f)
{
   u32 i, j, k;
   for (i = 0; i < b->ne; i++)
   {
      const struct ch_entry *e = &b->e[i];
      for (j = 0; j < a->ne; j++)
         if (a->e[j].out == e->out && a->e[j].bones == e->bones)
            break;
      if (j == a->ne)
         continue;
      for (k = 0; k < e->bones; k++)
         ch_mat_lerp((volatile u32 *)(e->out + 32 * k),
               &a->pool[a->e[j].at + 8 * k], &b->pool[e->at + 8 * k], f);
   }
}

/* ---- a picture between ---------------------------------------------- */
/* The tick's own buffer cleared as the race clears it, the course, the
 * models and the head-up display drawn from the state as it now is (the
 * camera and the bones between), then the race's present without its flip
 * into picture k. The section puts the buffer back */
/* own: the tick's own picture, the buffer as the tick built it, the
 * head-up display drawn into it as the race does after the wait */
static u32 ch_between(u32 at, u32 f, u32 own)
{
   const struct ch_set *sa = &ch.set[ch.cur ^ 1], *sb = &ch.set[ch.cur];
   u32 buf = BUF, env = DRAWENV(buf), i, cam[8], slot, y, w, h;
   volatile u8 *c;
   s32 n;
   const short *e = (const short *)env;

   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   c = (volatile u8 *)(COURSES + (u32)*(volatile s16 *)BIRD(LEADER) * 24u);
   if (!own)
   {
      ch_copy(cam, sb->cam, 8);
      ch_mat_lerp(cam, sa->cam, sb->cam, f);
      ch_copy(CAMERA, cam, 8);
      ch_bones_between(sa, sb, f);
      ClearOTag(buf, 0x1000);
      mg_gte_rt_put(cam);
      if (c[0x17] & 1)
      {
         /* the background's table is a reverse one, as the race clears it */
         ClearOTagR(buf + 0x1c7e8u, 4);
         mg_scratch_call(BG_DRAW);
      }
      if (c[0x17] & 2)
      {
         volatile u32 *pr = (volatile u32 *)(buf + 0x1e350u);
         volatile u32 *o  = (volatile u32 *)(buf + 0x28u);
         volatile u8 *rgb = (volatile u8 *)(buf + 0x1e354u);
         rgb[0] = c[0x14];
         rgb[1] = c[0x15];
         rgb[2] = c[0x16];
         *pr = (*pr & 0xff000000u) | (*o & 0x00ffffffu);
         *o  = (*o & 0xff000000u) | ((u32)pr & 0x00ffffffu);
      }
      mg_gte_rt_put(cam);
      mg_scratch_call(COURSE_DRAW);
      n = QUEUED;
      for (i = 0; (s32)i < n && i < 32; i++)
         GAME(MODEL_DRAW, QUEUE(i), 0, 0, 0);
   }
   /* the display, as the race draws it after the wait: the count one on */
   TICKS = TICKS + 1;
   mg_scratch_call(HUD_DRAW);
   /* the present */
   y = (u32)e[1] & 0xffffu;
   w = (u32)e[2] & 0xffffu;
   h = (u32)e[3] & 0xffffu;
   slot = at & 7u;
   if (!ch_req(PIC_SAVE, slot, 0, y, w, h, 0))
   {
      ch.refused++;
      return 0;
   }
   PutDrawEnv(env);
   ClearImage(env, c[0x14], c[0x15], c[0x16]);
   if (c[0x17] & 1)
      DrawOTag(buf + 0x1c7e8u);
   DrawOTag(buf + 0x3ffcu);
   DrawSync(0);
   if (!ch_req(PIC_SHOW, slot, 0, y, w, h, at))
      ch.show_failed++;
   ch.pictures++;
   return 1;
}

/* From mg_fps.S at the race's VSync(2) (0x800A0C80), in a free section
 * opened with 2, on patch memory's stack, every register kept */
void mg_ch_build(void)
{
   u32 n, k, p = PICTURE_PORT & 0xffffffu;
   s32 v = VCOUNT;
   struct ch_set *s;
   if (ch.magic != CH_MAGIC)
   {
      ch_zero((u32 *)&ch, sizeof(ch) / 4);
      ch.magic = CH_MAGIC;
#ifdef MG_TEST_FRAC
      ch.test_frac = MG_TEST_FRAC;
#endif
   }
#ifdef MG_PROBE
   {
      const volatile u32 *r = (const volatile u32 *)0x80000000u;
      u32 h = 2166136261u, *l = ch.probe[ch.probe_at++ & 255], i;
      for (i = 0; i < 0x200000u / 4; i++)
         h = (h ^ r[i]) * 16777619u;
      l[0] = (u32)v;
      l[1] = h;
   }
#endif
   n = CH_N;
   if (v - ch.last_vcount > CH_GAP || v - ch.last_vcount <= 0)
      ch.have_prev = 0;
   ch.last_vcount = v;
   s = &ch.set[ch.cur & 1];
   ch_keep(s);
   ch.flip = ch_flip_present();
   if (!ch.have_prev)
      ch.less = 0;
   if (ch.have_prev && ch.flip && n >= 2 && n <= 4)
   {
      /* Early (README 5.5): the pictures between are for the presents
       * before the tick's flip and the tick's own picture for the flip,
       * held to the next tick's first. Where the tick's work is done too
       * late for the first of them, all are a present later from then
       * on, evenly */
      u32 shift = n;
      if (ch.less || (((ch.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u)
      {
         ch.less = 1;
         shift   = n - 1;
      }
      DrawSync(0);
      ch_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (ch.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            ch.late++;
            continue;
         }
         CH_RESTORE();
         if (!ch_between(at, ch.test_frac ? ch.test_frac : (k << 12) / n, 0))
            break;
      }
      /* the tick's own picture, its buffer as built */
      if (k == n)
      {
         CH_RESTORE();
         ch_between(((ch.flip + n - shift) & 0xffffffu) | (n - 1u) << 24,
               4096, 1);
      }
      CH_RESTORE();
      ch_estate_put();
   }
   ch.have_prev = 1;
   ch.builds++;
   /* the next tick keeps its entries in the other set */
   ch.cur = (ch.cur & 1) ^ 1;
   ch.set[ch.cur].nrec = 0;
   ch.set[ch.cur].ne = 0;
}
