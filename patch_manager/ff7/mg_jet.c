/* Final Fantasy VII (SCUS-94163): the roller coaster (MINI/JET.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * A tick of the ride is one field. Its loop builds the tick into one of
 * two buffers (the one at JT_BUF_AT): the camera (0x800A1450, from the
 * rotation at JT_CAM_ROT and the place at JT_CAM_POS), the ride
 * (0x800A13AC, 0x800A12EC), the cart (0x800A1B64), the things' pass
 * (0x800A46E8: the crosshair 0x800A3D50, a shot's two beams 0x800A3E58
 * from the guns to the crosshair, then each target and explosion by
 * 0x800A0874 or 0x800A0D78 from its matrix), the sights (0x800A1A64), the
 * gauge and the score into its second table. Its present then waits for
 * the vertical blank (VSync(0) at 0x800A0770), shows the buffer the tick
 * before drew and draws this tick's into the other area. So at that wait
 * the tick before goes on show and this tick is built: the presents up to
 * the next flip are the ones between the two.
 *
 * Each draw of a thing and the beams' draw are kept as the tick makes
 * them (mg_fps.S's hooks). At the wait, in one free section that puts the
 * RAM, the scratchpad and the GTE back, for k = 1 .. P-1 (P the presents
 * in the tick's fields): the camera k/P of the way from the tick before's
 * to this tick's, the other buffer's tables built again by the game's own
 * routines, the crosshair and the beams between the two ticks' places,
 * each thing again from its matrix between the two ticks' (a thing in
 * both by its record and matrix), drawn with this tick's second table
 * into a picture slot. The pictures are early (README 5.5): the ones
 * between for the presents before the flip, and the tick's own picture,
 * its buffer's tables as built, for the flip itself, where the game shows
 * the tick before's. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "mg_addr.h"

extern const volatile u32 mg_regs[];   /* the registers a hook kept (mg.ld) */
#include "ff_between.h"

/* JET.BIN on a PAL disc: six words more at 0x800A7D1C, the code and
 * the data after them 24 bytes further on */
#if defined(MG_PAL)
#define JP(a) ((a) >= 0x800a7d1cu ? (a) + 24u : (a))
#elif defined(MG_JP)
/* and on the original Japanese one: the score's clamp (eight words at
 * 0x800A7088) is not there, the code and the data after it 32 bytes
 * lower */
#define JP(a) ((a) >= 0x800a7088u ? (a) - 32u : (a))
#else
#define JP(a) (a)
#endif

#define FREE         (*(volatile u32 *)0x1f802068)
#define JT_RESTORE() (FREE = 3)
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
extern u32 mg_game_sp;
u32 mg_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
/* a fifth argument: the word at the game's stack + 16 */
#define ARG5         (*(volatile u32 *)(mg_game_sp + 16u))
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearImage(a)          GAME(MG_K(0x80043f6cu), a, 0, 0, 0)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)

/* the ride's */
#define JT_BUF_A     JP(0x800ab898u)
#define JT_BUF_B     JP(0x800bdef4u)
#define JT_BUF_AT    (*(volatile u32 *)JP(0x800d1964u))
#define JT_TICKS     (*(volatile u32 *)JP(0x800d1f38u))
#define JT_DRAWS     (*(volatile u8 *)JP(0x800e25f4u))
#define JT_OT1       0x406cu      /* the ride's table's last entry */
#define JT_OT2       0x4364u      /* the sights' and the score's */
#define JT_DISP      0x5cu        /* a buffer's display environment */
#define JT_POOLS     JP(0x800a7facu)
#define JT_CAMERA    0x800a1450u
#define JT_RIDE_A    0x800a13acu
#define JT_RIDE_B    0x800a12ecu
#define JT_CART      0x800a1b64u
#define JT_CART_ARG  (*(volatile s16 *)JP(0x800b8a88u))
#define JT_SIGHTS    0x800a1a64u
#define JT_BLEND     0x800a2058u  /* how the lights blend: two quads without
                                   * a size, for their texture page */
#define JT_CROSSHAIR 0x800a3d50u
#define JT_BEAMS     0x800a3e58u
#define JT_SIGHT_X   (*(volatile s16 *)JP(0x800e25ecu))
#define JT_SIGHT_Y   (*(volatile s16 *)JP(0x800e25f0u))
#define JT_SHOOTING  (*(volatile u8 *)JP(0x800d1c4cu))
#define JT_GUNS      ((volatile u32 *)JP(0x800b895cu))
#define JT_GUN_WORDS 10u
#define JT_DRAW_A    0x800a0874u
#define JT_DRAW_B    0x800a0d78u
#define JT_CAM_ROT   ((volatile u32 *)JP(0x800ee404u))  /* nine halfwords */
#define JT_CAM_POS   ((volatile u32 *)JP(0x800b83a8u))  /* three words */
#define JT_MAT_WORDS 9u   /* a thing's matrix: a word, nine halfwords, three words */

#define JT_THINGS    24
#define JT_CUT_T     0x4000       /* further apart between ticks: a cut */
#define JT_CUT_M     2048
#define JT_CUT_XY    64
#define JT_GAP       8
#define JT_MAGIC     0x4d474a32u  /* "MGJ2" */

struct jt_draw
{
   u32 fn;
   u32 mat;       /* the matrix's address */
   u32 idx;
   u32 a3;
   u32 rec;       /* the thing's record */
   u32 m[JT_MAT_WORDS];
};

struct jt_shot
{
   s32 x;
   s32 y;
   u32 shooting;
   u32 guns[JT_GUN_WORDS];
};

struct jt_set
{
   u32 nd;
   u32 have_shot;
   u32 rot[5];
   u32 pos[3];
   struct jt_shot shot;
   struct jt_draw d[JT_THINGS];
};

struct jt_state
{
   u32 magic;
   u32 cur;
   u32 have_prev;
   u32 last_tick;
   s32 last_vcount;
   s32 last_until;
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
   struct jt_set set[2];
};

extern struct jt_state mg_jt;
typedef char jt_state_fits[sizeof(struct jt_state) <= 0x12000 ? 1 : -1];
#define jt mg_jt

static void jt_copy(volatile u32 *to, const volatile u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static s32 jt_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 jt_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f + 2048) >> 12);
}

/* halfwords h0 .. h0+n-1 f of the way from a's to b's into to; 0 (to
 * untouched) when two are further apart than a tick turns */
static int jt_halves(volatile u32 *to, const u32 *a, const u32 *b, u32 h0,
      u32 n, u32 f)
{
   u32 i;
   for (i = h0; i < h0 + n; i++)
      if (jt_abs(((const s16 *)b)[i] - ((const s16 *)a)[i]) > JT_CUT_M)
         return 0;
   for (i = h0; i < h0 + n; i++)
      ((volatile s16 *)to)[i] = (s16)jt_lerp(((const s16 *)a)[i],
            ((const s16 *)b)[i], f);
   return 1;
}

static int jt_words(volatile u32 *to, const u32 *a, const u32 *b, u32 w0,
      u32 n, u32 f)
{
   u32 i;
   for (i = w0; i < w0 + n; i++)
      if (jt_abs((s32)b[i] - (s32)a[i]) > JT_CUT_T)
         return 0;
   for (i = w0; i < w0 + n; i++)
      to[i] = (u32)jt_lerp((s32)a[i], (s32)b[i], f);
   return 1;
}

static void jt_start(void)
{
   if (jt.magic != JT_MAGIC)
   {
      u32 *w = (u32 *)&jt, i;
      for (i = 0; i < sizeof(jt) / 4; i++)
         w[i] = 0;
      jt.magic = JT_MAGIC;
#ifdef MG_TEST_FRAC
      jt.test_frac = MG_TEST_FRAC;
#endif
   }
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 jt_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = jt.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

static void jt_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   jt.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      jt.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   jt.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void jt_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = jt.estate[i];
}

/* ---- the tick's draws (mg_fps.S's hooks, free code) ----------------- */
/* a draw of a thing: its arguments (the record the fifth) and its matrix */
static void jt_keep(u32 fn)
{
   const volatile u32 *r = mg_regs;
   struct jt_set *s;
   u32 mat = r[5];
   jt_start();
   s = &jt.set[jt.cur & 1];
   if (s->nd < JT_THINGS && mat >= 0x80010000u && mat < 0x801ffff0u)
   {
      struct jt_draw *d = &s->d[s->nd++];
      d->fn  = fn;
      d->mat = mat;
      d->idx = r[6];
      d->a3  = r[7];
      d->rec = ARG5;
      jt_copy(d->m, (const volatile u32 *)mat, JT_MAT_WORDS);
   }
}

void mg_jt_keep_a(void)
{
   jt_keep(JT_DRAW_A);
}

void mg_jt_keep_b(void)
{
   jt_keep(JT_DRAW_B);
}

/* the beams' draw: the crosshair's place, the shot and the guns' places
 * as the tick draws them */
void mg_jt_keep_beams(void)
{
   struct jt_set *s;
   jt_start();
   s = &jt.set[jt.cur & 1];
   s->shot.x        = JT_SIGHT_X;
   s->shot.y        = JT_SIGHT_Y;
   s->shot.shooting = JT_SHOOTING;
   jt_copy(s->shot.guns, JT_GUNS, JT_GUN_WORDS);
   s->have_shot = 1;
}

/* ---- a picture between ---------------------------------------------- */
/* the crosshair and the beams into buffer q, f of the way from the tick
 * before's places to this tick's */
static void jt_sight(u32 q, u32 f)
{
   const struct jt_set *sa = &jt.set[jt.cur ^ 1], *sb = &jt.set[jt.cur];
   const struct jt_shot *a = &sa->shot, *b = &sb->shot;
   if (sb->have_shot)
   {
      JT_SIGHT_X  = (s16)b->x;
      JT_SIGHT_Y  = (s16)b->y;
      JT_SHOOTING = (u8)b->shooting;
      jt_copy(JT_GUNS, b->guns, JT_GUN_WORDS);
      if (sa->have_shot && jt_abs(b->x - a->x) < JT_CUT_XY
            && jt_abs(b->y - a->y) < JT_CUT_XY)
      {
         u32 t[JT_GUN_WORDS];
         JT_SIGHT_X = (s16)jt_lerp(a->x, b->x, f);
         JT_SIGHT_Y = (s16)jt_lerp(a->y, b->y, f);
         jt_copy(t, b->guns, JT_GUN_WORDS);
         if (jt_halves(t, a->guns, b->guns, 0, JT_GUN_WORDS * 2, f))
            jt_copy(JT_GUNS, t, JT_GUN_WORDS);
      }
   }
   GAME(JT_CROSSHAIR, q, 0, 0, 0);
   if (sb->have_shot)
      GAME(JT_BEAMS, 0, 0, 0, 0);
}

/* each thing again into buffer q from its matrix f of the way from the
 * tick before's to this tick's */
static void jt_things(u32 q, u32 f)
{
   const struct jt_set *sa = &jt.set[jt.cur ^ 1], *sb = &jt.set[jt.cur];
   u32 i, j;
   for (i = 0; i < sb->nd; i++)
   {
      const struct jt_draw *b = &sb->d[i];
      volatile u32 *m = (volatile u32 *)b->mat;
      for (j = 0; j < sa->nd; j++)
         if (sa->d[j].mat == b->mat && sa->d[j].rec == b->rec
               && sa->d[j].fn == b->fn)
            break;
      jt_copy(m, b->m, JT_MAT_WORDS);
      if (j < sa->nd)
      {
         /* rotation: halfwords 2..10; place: words 6..8 */
         u32 t[JT_MAT_WORDS];
         jt_copy(t, b->m, JT_MAT_WORDS);
         if (jt_halves(t, sa->d[j].m, b->m, 2, 9, f)
               && jt_words(t, sa->d[j].m, b->m, 6, 3, f))
            jt_copy(m, t, JT_MAT_WORDS);
      }
      ARG5 = b->rec;
      GAME(b->fn, q, b->mat, b->idx, b->a3);
   }
}

/* own: the tick's own picture, the buffer its loop built, drawn as the
 * loop draws it after the wait */
static u32 jt_between(u32 at, u32 f, u32 own)
{
   const struct jt_set *sa = &jt.set[jt.cur ^ 1], *sb = &jt.set[jt.cur];
   u32 cur = JT_BUF_AT, q = own ? cur : cur == JT_BUF_A ? JT_BUF_B : JT_BUF_A;
   u32 rot[5], pos[3], slot, x, y, w, h, n;
   const volatile short *e;

   /* the slot is the display area q's drawing area lies in: of the two
    * buffers' display environments, the one whose lines hold its first.
    * Kept aside before the game's routines run, whose VRAM writes the
    * slot then puts back too */
   e = (const volatile short *)q;
   x = (u32)e[0] & 0xffffu;
   y = (u32)e[1] & 0xffffu;
   w = (u32)e[2] & 0xffffu;
   h = (u32)e[3] & 0xffffu;
   for (n = 0; n < 2; n++)
   {
      const volatile short *d = (const volatile short *)
         ((n ? JT_BUF_B : JT_BUF_A) + JT_DISP);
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
   if (!jt_req(PIC_SAVE, slot, x, y, w, h, 0))
   {
      jt.refused++;
      return 0;
   }
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   if (!own)
   {
      jt_copy(rot, sb->rot, 5);
      jt_copy(pos, sb->pos, 3);
      if (jt_halves(rot, sa->rot, sb->rot, 0, 9, f))
         jt_copy(JT_CAM_ROT, rot, 5);
      if (jt_words(pos, sa->pos, sb->pos, 0, 3, f))
         jt_copy(JT_CAM_POS, pos, 3);
      JT_BUF_AT = q;
      ClearOTag(q + 0x70u, 0x1000);
      ClearOTag(q + 0x4098u, 0xb4);
      GAME(JT_POOLS, q + 0x4368u, 0, 0, 0);
      GAME(JT_CAMERA, 0, 0, 0, 0);
      GAME(JT_RIDE_A, 0, 0, 0, 0);
      GAME(JT_RIDE_B, 0, 0, 0, 0);
      ARG5 = 0;
      GAME(JT_CART, q, (s32)JT_CART_ARG, 5, 0x28);
      jt_sight(q, f);
      jt_things(q, f);
      GAME(JT_SIGHTS, 0, 0, 0, 0);
      GAME(JT_BLEND, 0, 0, 0, 0);
      JT_BUF_AT = cur;
   }
   PutDrawEnv(q);
   ClearImage(q);
   if (JT_DRAWS)
   {
      DrawOTag(q + JT_OT1);
      DrawOTag(cur + JT_OT2);
   }
   DrawSync(0);
   if (!jt_req(PIC_SHOW, slot, x, y, w, h, at))
      jt.show_failed++;
   jt.pictures++;
   return 1;
}

/* From mg_fps.S at the present's VSync(0) (0x800A0770), after its
 * DrawSync(0), in a free section opened with 2, on patch memory's stack */
void mg_jt_build(void)
{
   u32 np, nf, rr = PICTURE_PORT, p = rr & 0xffffffu, base, k, n, pres = 0;
   u32 cur = JT_BUF_AT, tick = JT_TICKS;
   struct jt_set *s;
   s32 v = VCOUNT, until, f;
   np = (rr >> 24) & 15u;
   nf = rr >> 28;
   jt_start();
   s = &jt.set[jt.cur & 1];
   jt_copy(s->rot, JT_CAM_ROT, 5);
   jt_copy(s->pos, JT_CAM_POS, 3);
   until = VSYNC_LAST + 1;
   if (until - v < 1)
      until = v + 1;
   if (v - jt.last_vcount > JT_GAP || v - jt.last_vcount <= 0
         || tick != jt.last_tick + 1u
         || (cur != JT_BUF_A && cur != JT_BUF_B))
      jt.have_prev = 0;
   jt.last_vcount = v;
   jt.last_tick = tick;
   f = until - jt.last_until;
   jt.last_until = until;
   if (nf && np)
   {
      base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
      if (!jt.have_prev
            || !FF_BASE_STANDS(jt.base_known, jt.present_base, base, np, nf))
         jt.present_base = base;
      jt.base_known = FF_RATE(np, nf);
      jt.flip = (jt.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
      if (f > 0)
         pres = FF_PRESENTS_AFTER(until, f, np, nf);
   }
   if (!jt.have_prev)
      jt.less = 0;
   /* Early (README 5.5): the tick before is on show from the flip before,
    * so the pictures between it and this tick are for the n - 1 presents
    * from there to this tick's flip, and the tick's own picture for the
    * flip, held over the presents of its field. Where the tick's work is
    * done too late for the first of them, all are a present later from
    * then on, evenly */
   n = (jt.flip - jt.last_flip) & 0xffffffu;
   if (jt.have_prev && jt.flip && pres >= 1 && pres <= 4 && n >= 1 && n <= 4)
   {
      u32 shift = n;
      if (jt.less || (n > 1
               && (((jt.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u))
      {
         jt.less = 1;
         shift   = n - 1;
      }
      jt_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (jt.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            jt.late++;
            continue;
         }
         JT_RESTORE();
         if (!jt_between(at, jt.test_frac ? jt.test_frac : (k << 12) / n, 0))
            break;
      }
      /* the tick's own picture, its buffer as built */
      if (k == n)
      {
         JT_RESTORE();
         jt_between(((jt.flip + n - shift) & 0xffffffu) | (pres - 1u) << 24,
               4096, 1);
      }
      JT_RESTORE();
      jt_estate_put();
   }
   jt.last_flip = jt.flip;
   jt.have_prev = 1;
   jt.builds++;
   jt.cur = (jt.cur & 1) ^ 1;
   s = &jt.set[jt.cur];
   s->nd = 0;
   s->have_shot = 0;
}
