/* Final Fantasy VII (SCUS-94163): the snowboard (MINI/SNOBO.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * The snowboard's loop (0x800A04B4): the pad, the tick's start (0x800A1670:
 * the other of two buffers, its table cleared), the mode's function
 * (*0x800DD748; 0x800A0820 while racing: logic, the terrain 0x800A212C, the
 * sky 0x800AAB88, the display), the queue of objects the mode function
 * built (0x80101194, 0x2C bytes each: the object's matrix in the view's
 * space, then what it is) drawn by 0x800AAE98, and the present
 * (0x800A16F0): DrawSync(0), VSync(0 or 2: one or two fields a tick),
 * PutDrawEnv, PutDispEnv, DrawOTag. The display it flips to is the area of
 * the tick before, so state t is seen from the flip after the wait of tick
 * t+1 and the presents between the flip after tick t's wait and tick t+1's
 * are the ones between state t-1 and state t: both are known at tick t's
 * wait, where this code is entered (mg_fps.S).
 *
 * Before the queue is drawn, the tick's view (0x801027F4: a matrix and a
 * place) and its queue are kept. At the wait, in one free section that puts
 * the RAM, the scratchpad and the GTE back, for k = 1 .. P-1 (P the
 * presents in the tick's fields): the view and every queued matrix k/P of
 * the way from the tick before's to this tick's, the buffer's table
 * cleared, the same drawing into it by the game's routines (terrain, sky,
 * display, queue) and the game's present without its flip into a
 * picture slot. The pictures are early (README 5.5): the ones between for
 * the presents before the tick's flip, and the tick's own picture, its
 * buffer as built, for the flip itself. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "mg_addr.h"
#include "ff_between.h"

#ifndef FF_FPS_STATE
#error "FF_FPS_STATE: the field part's state, whose first word is the setting"
#endif

#define FREE         (*(volatile u32 *)0x1f802068)
#define SB_RESTORE() (FREE = 3)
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
u32 mg_scratch_call4(u32 fn, u32 a0, u32 a1, u32 a2);
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)

/* the snowboard's. The European module is a rearranged build of the same
 * code: its functions and variables are each found by matching the
 * function's body (masked of addresses) and the addresses its code
 * builds, which is what the second column of each is */
#if defined(MG_PAL)
#define SBC(n, p, j) (p)
#define SBD(n, p, j) (p)
#elif defined(MG_JP)
/* the third column: the original Japanese release's, its code where the
 * American one has it but for a word or three either way, its data
 * 0x2BCC on */
#define SBC(n, p, j) (j)
#define SBD(n, p, j) (j)
#else
#define SBC(n, p, j) (n)
#define SBD(n, p, j) (n)
#endif
#define SB_MODE_FN   (*(volatile u32 *)SBD(0x800dd748, 0x800dd7e8, 0x800e0314))
#define SB_RACING    SBC(0x800a0820u, 0x800a0820u, 0x800a0820u)
#define SB_BUFFER    (*(volatile u32 *)SBD(0x800dd74c, 0x800dd7ec, 0x800e0318))
#define SB_OT        (*(volatile u32 *)SBD(0x80102794, 0x80102834, 0x80105360))
#define SB_PRIMS     (*(volatile u32 *)SBD(0x80102798, 0x80102838, 0x80105364))
#define SB_CAMERA_AT SBD(0x801027f4u, 0x80102894u, 0x801053c0u)
#define SB_CAMERA    ((volatile u32 *)SB_CAMERA_AT)
#define SB_QUEUE     ((volatile u32 *)SBD(0x80101194, 0x80101234, 0x80103d60))
#define SB_COUNT     (*(volatile s16 *)SBD(0x80102954, 0x801029f0, 0x80105520))
#define SB_SEGMENT   (*(volatile s16 *)SBD(0x801027c4, 0x80102864, 0x80105390))
#define SB_ORIGIN    ((volatile u32 *)SBD(0x8010284c, 0x801028ec, 0x80105418))  /* three words */
#define SB_SKY       (*(volatile s16 *)SBD(0x801028f4, 0x80102994, 0x801054c0))
#define SB_COURSE    (*(volatile u32 *)SBD(0x801028d4, 0x80102974, 0x801054a0))
#define SB_CLOCK_ON  (*(volatile u8 *)SBD(0x801027a4, 0x80102844, 0x80105370))
#define SB_SPRAY     (*(volatile u16 *)SBD(0x800dba84, 0x800dd7c8, 0x800de650))
#define SB_PLAYER    SBD(0x800db1f8u, 0x800dcf3cu, 0x800dddc4u)
#define SB_VIEWER    SBD(0x800db1d4u, 0x800dcf18u, 0x800ddda0u)
#define SB_SCRATCH   0x1f800000u
#define SB_DRAWENV(i) (SBD(0x800bfd8cu, 0x800bfe28u, 0x800bfd80u) + (i) * 0x5cu)
#define SB_OT_AT(i)   (SBD(0x800f7750u, 0x800f77f0u, 0x800fa31cu) + (i) * 0x4000u)
#define SB_PRIMS_AT(i) (SBD(0x800dd750u, 0x800dd7f0u, 0x800e031cu) + (i) * 0xd000u)

#define SB_MAGIC     0x4d474e32u /* "MGN2" */
#define SB_GAP       8
#define SB_ENTRIES   64
#define SB_WORDS     11
#define SB_CUT_T     2048
#define SB_CUT_M     2048
#define SB_ROT_MAX   4160

struct sb_set
{
   u32 cam[8];
   s32 count;
   s32 segment;
   u32 origin[3];
   u32 e[SB_ENTRIES][SB_WORDS];
};

struct sb_state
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
   struct sb_set set[2];
   u32 haze;        /* the GTE's IR0 before the queue is drawn: an object's
                     * drawing takes what is there for its depth's */
#ifdef MG_PROBE
   u32 probe_at;
   u32 probe[256][2];
#endif
};

extern struct sb_state mg_sb;
typedef char sb_state_fits[sizeof(struct sb_state) <= 0x12000 ? 1 : -1];
#define sb mg_sb

static s32 sb_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 sb_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

static void sb_copy(volatile u32 *to, const volatile u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static void sb_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

static int sb_rot_ok(const u32 *m)
{
   u32 i;
   for (i = 0; i < 9; i++)
      if (sb_abs(((const s16 *)m)[i]) > SB_ROT_MAX)
         return 0;
   return 1;
}

/* rotation: nine halfwords of 4096 for one in 5 words; translation: the 3
 * words after */
static void sb_mat_lerp(volatile u32 *to, const u32 *a, const u32 *b, u32 f,
      int rotation)
{
   u32 i;
   if (rotation)
   {
      if (!sb_rot_ok(a) || !sb_rot_ok(b))
         return;
      for (i = 0; i < 9; i++)
         if (sb_abs(((const s16 *)b)[i] - ((const s16 *)a)[i]) > SB_CUT_M)
            return;
   }
   for (i = 5; i < 8; i++)
      if (sb_abs((s32)b[i] - (s32)a[i]) > SB_CUT_T)
         return;
   if (rotation)
      for (i = 0; i < 9; i += 2)
      {
         s32 lo = sb_lerp(((const s16 *)a)[i], ((const s16 *)b)[i], f);
         s32 hi = i + 1 < 9 ? sb_lerp(((const s16 *)a)[i + 1],
               ((const s16 *)b)[i + 1], f) : (s32)(b[4] >> 16);
         to[i >> 1] = ((u32)lo & 0xffff) | ((u32)hi << 16);
      }
   for (i = 5; i < 8; i++)
      to[i] = (u32)sb_lerp((s32)a[i], (s32)b[i], f);
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 sb_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = sb.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

static void sb_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   sb.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      sb.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   sb.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void sb_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = sb.estate[i];
}

/* ---- the tick's state ----------------------------------------------- */
/* From mg_fps.S before the queue is drawn (0x800A04FC), free code: the
 * view and the queue the tick made */
void mg_sb_keep(void)
{
   struct sb_set *s;
   s32 n, v = VCOUNT;
   if (sb.magic != SB_MAGIC)
   {
      sb_zero((u32 *)&sb, sizeof(sb) / 4);
      sb.magic = SB_MAGIC;
#ifdef MG_TEST_FRAC
      sb.test_frac = MG_TEST_FRAC;
#endif
   }
#ifdef MG_PROBE
   {
      const volatile u32 *r = (const volatile u32 *)0x80000000u;
      u32 h = 2166136261u, *l = sb.probe[sb.probe_at++ & 255], i;
      for (i = 0; i < 0x200000u / 4; i++)
         h = (h ^ r[i]) * 16777619u;
      l[0] = (u32)v;
      l[1] = h;
   }
#endif
   sb.kept = 0;
   __asm__ volatile ("mfc2 %0, $8\n\tnop" : "=r"(sb.haze));
   if (SB_MODE_FN != SB_RACING)
   {
      sb.have_prev = 0;
      return;
   }
   (void)v;
   s = &sb.set[sb.cur & 1];
   n = SB_COUNT;
   if (n < 0 || n > SB_ENTRIES)
   {
      sb.have_prev = 0;
      return;
   }
   sb_copy(s->cam, SB_CAMERA, 8);
   s->count = n;
   s->segment = SB_SEGMENT;
   sb_copy(s->origin, SB_ORIGIN, 3);
   sb_copy(&s->e[0][0], SB_QUEUE, (u32)n * SB_WORDS);
   sb.kept = 1;
}

/* ---- a picture between ---------------------------------------------- */
/* own: the tick's own picture, the buffer its loop built, drawn as the
 * present draws it after the wait */
static u32 sb_between(u32 at, u32 f, u32 own)
{
   const struct sb_set *sa = &sb.set[sb.cur ^ 1], *sb_ = &sb.set[sb.cur];
   u32 idx = SB_BUFFER & 1u, env = SB_DRAWENV(idx), i, j, slot, y, w, h;
   u32 cam[8], course;
   const short *e = (const short *)env;
   u32 a2;

   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   if (!own)
   {
      /* the view */
      sb_copy(cam, sb_->cam, 8);
      if (sa->segment == sb_->segment && sa->origin[0] == sb_->origin[0]
            && sa->origin[1] == sb_->origin[1]
            && sa->origin[2] == sb_->origin[2])
         sb_mat_lerp(cam, sa->cam, sb_->cam, f, 1);
      sb_copy(SB_CAMERA, cam, 8);
      /* the queue: the same object in the tick before, the same place in
       * the order as a rule */
      for (i = 0; i < (u32)sb_->count; i++)
      {
         const u32 *eb = sb_->e[i], *ea = 0;
         u32 out[SB_WORDS];
         for (j = 0; j < SB_WORDS; j++)
            out[j] = eb[j];
         if ((s32)i < sa->count && sa->e[i][8] == eb[8] && sa->e[i][9] == eb[9]
               && sa->e[i][10] == eb[10])
            ea = sa->e[i];
         else
            for (j = 0; (s32)j < sa->count; j++)
               if (sa->e[j][8] == eb[8] && sa->e[j][9] == eb[9]
                     && sa->e[j][10] == eb[10])
               {
                  ea = sa->e[j];
                  break;
               }
         if (ea && sa->segment == sb_->segment)
         {
            u32 type = eb[8] & 0xffffu;
            if (type == 0)
               sb_mat_lerp(out, ea, eb, f, 1);
            else if (type == 1)
               sb_mat_lerp(out, ea, eb, f, 0);
         }
         sb_copy(&SB_QUEUE[i * SB_WORDS], out, SB_WORDS);
      }
      SB_COUNT = (s16)sb_->count;
      /* the buffer cleared as the tick's start clears it */
      SB_OT = SB_OT_AT(idx);
      SB_PRIMS = SB_PRIMS_AT(idx);
      ClearOTag(SB_OT_AT(idx), 0x1000);
      /* the tick's drawing: the terrain, the sky, the display, the queue */
      course = *(volatile u8 *)(*(volatile u32 *)(SB_COURSE + 0x10)
            + (u32)(s32)SB_SEGMENT);
      a2 = course + 1;
      GAME(SBC(0x800a212cu, 0x800a2130u, 0x800a212cu), 0, 1, a2, 0);
      if (SB_SKY)
         GAME(SBC(0x800a18c4u, 0x800a18ccu, 0x800a18c4u), 0, 0, 0, 0);
      /* the snow behind the board: its picture is of a count this drawing
       * adds one to, and has once for the tick */
      SB_SPRAY--;
      if (SB_SKY)
         GAME(SBC(0x800aab88u, 0x800bfb7cu, 0x800aab7cu), SB_VIEWER, SB_CAMERA_AT, SB_SCRATCH, (u32)(s32)SB_SKY);
      GAME(SBC(0x800a5e80u, 0x800a5e84u, 0x800a5e84u), 0, 0, 0, 0);
      /* the display's clock is read anew each time it is drawn, while this
       * is set: the tick's own time, not that of this drawing, which can be
       * a field on (the next picture's would be before it) */
      SB_CLOCK_ON = 0;
      GAME(SBC(0x800a1978u, 0x800a1980u, 0x800a1978u), 0, 0, 0, 0);
      GAME(SBC(0x800a633cu, 0x800a63b8u, 0x800a6340u), 0, 0, 0, 0);
      GAME(SBC(0x800a1a68u, 0x800a1a6cu, 0x800a1a68u), 0, 0, 0, 0);
      __asm__ volatile ("mtc2 %0, $8\n\tnop\n\tnop" : : "r"(sb.haze));
      SB_PRIMS = mg_scratch_call4(SBC(0x800aae98u, 0x800a6578u, 0x800aae8cu), 0x80180000u, SB_OT, SB_PRIMS);
   }
   /* the present */
   y = (u32)e[1] & 0xffffu;
   w = (u32)e[2] & 0xffffu;
   h = (u32)e[3] & 0xffffu;
   slot = at & 7u;
   if (!sb_req(PIC_SAVE, slot, 0, y, w, h, 0))
   {
      sb.refused++;
      return 0;
   }
   PutDrawEnv(env);
   DrawOTag(SB_OT_AT(idx) + 0x3ffcu);
   DrawSync(0);
   if (!sb_req(PIC_SHOW, slot, 0, y, w, h, at))
      sb.show_failed++;
   sb.pictures++;
   return 1;
}

/* From mg_fps.S at the present's VSync (0x800A1710), after its DrawSync(0),
 * in a free section opened with 2, on patch memory's stack: $a0 (mode) is
 * the wait's argument */
void mg_sb_build(void)
{
   const volatile u32 *r = (const volatile u32 *)0x80868000u;  /* mg_regs */
   u32 mode = r[4], np, nf, rr = PICTURE_PORT, p = rr & 0xffffffu, base, k;
   u32 pres = 0, n;
   s32 v = VCOUNT, until, f;
   np = (rr >> 24) & 15u;
   nf = rr >> 28;
   if (sb.magic != SB_MAGIC)
      return;
   until = VSYNC_LAST + (s32)(mode ? mode : 1);
   if (until - v < 1)
      until = v + 1;
   if (v - sb.last_vcount > SB_GAP || v - sb.last_vcount <= 0)
      sb.have_prev = 0;
   sb.last_vcount = v;
   if (!sb.kept)
   {
      sb.last_until = until;
      sb.have_prev = 0;
      return;
   }
   sb.kept = 0;
   f = until - sb.last_until;
   sb.last_until = until;
   if (nf && np)
   {
      base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
      if (!sb.have_prev
            || !FF_BASE_STANDS(sb.base_known, sb.present_base, base, np, nf))
         sb.present_base = base;
      sb.base_known = FF_RATE(np, nf);
      sb.flip = (sb.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
      if (f > 0)
         pres = FF_PRESENTS_AFTER(until, f, np, nf);
   }
   if (!sb.have_prev)
      sb.less = 0;
   /* Early (README 5.5): the tick before is on show from the flip before,
    * so the pictures between it and this tick are for the n - 1 presents
    * from there to this tick's flip, and the tick's own picture for the
    * flip, held over the presents of its fields. Where the tick's work is
    * done too late for the first of them, all are a present later from
    * then on, evenly */
   n = (sb.flip - sb.last_flip) & 0xffffffu;
   if (sb.have_prev && sb.flip && pres >= 1 && pres <= 4 && n >= 1 && n <= 4)
   {
      u32 shift = n;
      if (sb.less || (n > 1
               && (((sb.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u))
      {
         sb.less = 1;
         shift   = n - 1;
      }
      sb_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (sb.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            sb.late++;
            continue;
         }
         SB_RESTORE();
         if (!sb_between(at, sb.test_frac ? sb.test_frac : (k << 12) / n, 0))
            break;
      }
      /* the tick's own picture, its buffer as built */
      if (k == n)
      {
         SB_RESTORE();
         sb_between(((sb.flip + n - shift) & 0xffffffu) | (pres - 1u) << 24,
               4096, 1);
      }
      SB_RESTORE();
      sb_estate_put();
   }
   sb.last_flip = sb.flip;
   sb.have_prev = 1;
   sb.builds++;
   sb.cur = (sb.cur & 1) ^ 1;
}
