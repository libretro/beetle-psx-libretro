/* Final Fantasy VII (SCUS-94163): the motorcycle (MINI/HIGHWAY.BIN), its
 * pictures between ticks, built as free work and presented by the core.
 *
 * The motorcycle builds a tick's picture into one of two packet buffers
 * (0x800C4C4C, 0x800E8FAC; the one being built at 0x80110A90), then
 * DrawSync(0), VSync(2) (0x800A0288) and the flip that shows the area the
 * buffer before it drew in, then has the GPU draw this buffer. So state t
 * is seen from flip t+1, and the presents between flip t and flip t+1 are
 * the ones between state t-1 and state t: both are known when tick t's
 * drawing is done, before its last routine (0x800AB738, which moves the
 * view on for the next tick), where this code is entered (mg_fps.S),
 * before flip t.
 *
 * What it draws a tick with:
 *  - the view: its place (0x800B41C8, three words) and its rotation (the
 *    matrix *0x801163E8), which every object's drawing reads;
 *  - the riders' and the bike's bodies: models (36-byte entries from
 *    *0x800BD658) whose bones the tick's logic leaves in the view's space
 *    at *(entry + 0x20), drawn by 0x800B12B0 into primitives of their own
 *    (two halves, by the flip byte 0x800B43BC) linked into the buffer's
 *    table at *0x800B43C0;
 *  - the riders' bikes' other parts and the effects: objects drawn by
 *    0x800A2ADC from the riders' and the effects' logic, which steps them
 *    as it draws them;
 *  - the road, the scenery and the lights from the view and the course
 *    (0x800A057C, 0x800AD47C); a message (0x800AE6B4); the score
 *    (0x800A34A4 or 0x800AEB88).
 * mg_fps.S keeps every call of 0x800B12B0 and 0x800A2ADC as the tick makes
 * it: its arguments, the object's matrix and its parent's, and the GTE,
 * whose lights and colours the riders' drawing leaves set for the next.
 * In one free section that puts the RAM, the scratchpad and the GTE back,
 * for k = 1 .. N-1 (N the presents in a tick of two fields): the view, the
 * bones and the objects' matrices k/N of the way from tick t-1's to tick
 * t's, the tick's own buffer cleared as the game clears it, the same
 * drawing into it (the kept calls again, each with its GTE) and the game's
 * present without its flip into a picture slot. The pictures are early
 * (README 5.5): the ones between for the presents before the tick's flip,
 * and the tick's own picture, its buffer as built, for the flip itself. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;

#include "mg_addr.h"

extern const volatile u32 mg_regs[];   /* the registers a hook kept (mg.ld) */
#include "ff_between.h"

/* this module's addresses on a PAL disc: its code has 5 words
 * more before them */
#ifdef MG_PAL
#define MG_A(a) ((a) < 0x800a3850u ? (a) : (a) + 0x14u)
#else
#define MG_A(a) (a)
#endif

#ifndef FF_FPS_STATE
#error "FF_FPS_STATE: the field part's state, whose first word is the setting"
#endif
/* the setting: presents in two fields (the FPS Unlock patch's) */
#define MG_N         (*(volatile u32 *)FF_FPS_STATE)

#define FREE         (*(volatile u32 *)0x1f802068)
#define MG_RESTORE() (FREE = 3)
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
void mg_gte_get(u32 *to);
void mg_gte_put(const u32 *from);
#define GAME(fn, a0, a1, a2, a3) \
   (mg_call_fn = (fn), mg_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define DrawSync(a)            GAME(MG_K(0x80043dd8u), a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(MG_K(0x800443b0u), a, 0, 0, 0)
#define DrawOTag(a)            GAME(MG_K(0x8004433cu), a, 0, 0, 0)
#define ClearImage(a, r, g, b) GAME(MG_K(0x80043f6cu), a, r, g, b)
#define ClearOTag(a, n)        GAME(MG_K(0x80044244u), a, n, 0, 0)

/* the motorcycle's */
#define GB_BUF       (*(volatile u32 *)MG_A(0x80110a90))
#define GB_VIEW_POS  ((volatile s32 *)MG_A(0x800b41c8))
#define GB_VIEW_MAT  (*(volatile u32 *)MG_A(0x801163e8))
#define GB_HUD_MODE  (*(volatile u8 *)MG_A(0x800bc4d4))
#define GB_MESSAGE   (*(volatile u8 *)MG_A(0x800bc4dc))
/* the riders' gauges, five of ten bytes: how much one still glows after a
 * hit, 8 less with each time it is drawn, and its rider's blink */
#define GB_GAUGES    ((volatile u8 *)MG_A(0x8011004c))
#define GB_GAUGE_DRAW MG_A(0x800aece4u)
#define GB_NO_PARENT MG_A(0x8010eb90u)
#define GB_OBJECT    MG_A(0x800a2adcu)
#define GB_MODEL_DRAW MG_A(0x800b12b0u)

#define MG_MAGIC     0x4d474232u /* "MGB2" */
#define MG_GAP       8           /* fields between two waits that are still
                                  * neighbouring ticks */
#define MG_MODELS    24
#define MG_POOL      (0x3000 / 4)
#define MG_PARTS     40
#define MG_CUT_POS   (1 << 16)   /* the view's or an object's place */
#define MG_CUT_BONE  2048        /* a bone's translation */
#define MG_CUT_TURN  (2 * 4096 * 4096)  /* trace(A'B) of 1 + 2 cos 60 deg */
#define MG_PIC_W     368

/* What the tick's last routine (0x800AB738) changes that its drawing
 * reads: the view and what goes with it, the table's layer, the matrices
 * it works the view's out in; kept before it runs, put back for the
 * pictures between (address, words) */
static const u32 mg_last_at[][2] = {
   {MG_A(0x800b41c8u), 0x58 / 4}, {MG_A(0x800bd558u), 0x38 / 4},
   {MG_A(0x8010ea2cu), 0x258 / 4}, {MG_A(0x8010fd40u), 0x40 / 4},
   {MG_A(0x80110bc4u), 0x1c / 4}
};
#define MG_LAST_WORDS ((0x58 + 0x38 + 0x258 + 0x40 + 0x1c) / 4)

/* a body as drawn (0x800B12B0, in the order the tick draws them): its
 * entry, its bones kept (count 0: not drawn, or none kept), the GTE as
 * the game had it at the call */
struct mg_model
{
   u32 entry;
   u32 bones;     /* where its bones are */
   u32 count;     /* its bones */
   u32 at;        /* where in the set's pool */
   u32 gte[64];
};

/* a part as drawn: the call's arguments, the object's matrix (rotation,
 * translation: 8 words from +4) and its parent's (0 for none) */
struct mg_part
{
   u32 obj, a2, a3, parent;
   u32 effect;    /* drawn by the effects (0x800B01AC), not a rider */
   u32 m[8];
   u32 pm[8];
   u32 gte[64];
};

struct mg_set
{
   s32 pos[3];
   u32 mat_at;
   u32 mat[8];
   u32 models;
   struct mg_model model[MG_MODELS];
   u32 parts;
   struct mg_part part[MG_PARTS];
   u32 pool_used;
   u32 pool[MG_POOL];
};

struct mg_state
{
   u32 magic;
   u32 cur;        /* the set the last wait filled */
   u32 rec;        /* the set the tick being built keeps its parts in */
   u32 have_prev;
   s32 last_vcount;
   u32 builds;
   u32 pictures;
   u32 refused;
   u32 show_failed;
   u32 present_base;
   u32 base_known;
   u32 flip;
   u32 late;        /* pictures between left out: their present gone by */
   u32 less;        /* the tick's pictures a present later (see mg_gb_build) */
   u32 pic_y;
   u32 parts_lost;
   u32 estate[6];
   u32 req[4];
   u32 test_frac;  /* test builds: nonzero, every picture between at this
                    * fraction (4096: the tick's own state) */
   u32 kept;       /* the tick's state was kept (mg_gb_keep) */
   u32 last[MG_LAST_WORDS]; /* what 0x800AB738 changes, as the drawing had
                             * it */
   struct mg_set set[2];
#ifdef MG_PROBE
   /* the test: the RAM's digest at every wait, before anything is done */
   u32 probe_at;
   u32 probe[256][2];
#endif
};

extern struct mg_state mg_gb;
/* mg.ld: the state from 0x8086C000 to 0x8087E000, the stack above */
typedef char mg_state_fits[sizeof(struct mg_state) <= 0x12000 ? 1 : -1];
#define mg mg_gb

/* ---- helpers ------------------------------------------------------- */
static s32 mg_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 mg_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

static void mg_copy(volatile u32 *to, const volatile u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static void mg_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

/* Rotation in the first 18 bytes of 5 words (s16), translation in the 3
 * words after (off: where they start): a 3x3 that turned more than 60
 * degrees, or a translation that jumped, is b's */
static void mg_mat_lerp(volatile u32 *out, const u32 *a, const u32 *b,
      u32 off, s32 cut, u32 f)
{
   s32 dot = 0;
   u32 j;
   for (j = 0; j < 9; j++)
   {
      s32 ea = (short)(j & 1 ? a[j / 2] >> 16 : a[j / 2]);
      s32 eb = (short)(j & 1 ? b[j / 2] >> 16 : b[j / 2]);
      dot += ea * eb;
   }
   for (j = 0; j < 3; j++)
      if (mg_abs((s32)b[off + j] - (s32)a[off + j]) > cut)
         dot = 0;
   if (dot < MG_CUT_TURN)
   {
      for (j = 0; j < 5; j++)
         out[j] = b[j];
      for (j = 0; j < 3; j++)
         out[off + j] = b[off + j];
      return;
   }
   for (j = 0; j < 5; j++)
   {
      s32 lo = mg_lerp((short)a[j], (short)b[j], f);
      s32 hi = mg_lerp((s32)a[j] >> 16, (s32)b[j] >> 16, f);
      /* the word's upper half past the ninth element is kept */
      if (j == 4)
         hi = (s32)b[j] >> 16;
      out[j] = ((u32)hi << 16) | ((u32)lo & 0xffff);
   }
   for (j = 0; j < 3; j++)
      out[off + j] = (u32)mg_lerp((s32)a[off + j], (s32)b[off + j], f);
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 mg_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = mg.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* The present the flip after this wait shows at: the field VSync(2)
 * waits for (two from the last wait, one from now at the least) at the
 * core's P presents in F fields; the present a field begins at is the
 * least of (present - field * P / F) seen while ticks follow each other;
 * the flip is seen from the first present that begins at or after its
 * field (one that begins before shows the picture before, whole) */
static u32 mg_flip_present(void)
{
   u32 r = PICTURE_PORT, p = r & 0xffffffu, np = (r >> 24) & 15u,
       nf = r >> 28, base;
   s32 v = VCOUNT, until = VSYNC_LAST + 2;
   if (!nf || !np)
      return 0;
   if (until - v < 1)
      until = v + 1;
   base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
   if (!mg.have_prev
         || !FF_BASE_STANDS(mg.base_known, mg.present_base, base, np, nf))
      mg.present_base = base;
   mg.base_known = FF_RATE(np, nf);
   return (mg.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
}

/* ---- the GPU's drawing settings, put back as they were -------------- */
static void mg_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   mg.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      mg.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   mg.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void mg_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = mg.estate[i];
}

/* ---- a tick's state ------------------------------------------------- */
/* The tick before's body of the same entry: the same place in the order
 * the ticks draw them, as a rule */
static const struct mg_model *mg_find(const struct mg_set *s, u32 i,
      u32 entry)
{
   u32 j;
   if (i < s->models && s->model[i].entry == entry)
      return &s->model[i];
   for (j = 0; j < s->models; j++)
      if (s->model[j].entry == entry)
         return &s->model[j];
   return 0;
}

static void mg_keep(struct mg_set *s)
{
   u32 i, mat = GB_VIEW_MAT;
   for (i = 0; i < 3; i++)
      s->pos[i] = GB_VIEW_POS[i];
   s->mat_at = mat;
   mg_copy(s->mat, (const volatile u32 *)mat, 8);
   s->pool_used = 0;
   for (i = 0; i < s->models; i++)
   {
      struct mg_model *m = &s->model[i];
      u32 e = m->entry, c = *(volatile u8 *)(e + 2),
          b = *(volatile u32 *)(e + 0x20);
      m->count = 0;
      if (!*(volatile u8 *)e || !b || !c || s->pool_used + c * 8 > MG_POOL)
         continue;
      m->bones = b;
      m->count = c;
      m->at    = s->pool_used;
      mg_copy(&s->pool[m->at], (const volatile u32 *)b, c * 8);
      s->pool_used += c * 8;
   }
}

/* From mg_fps.S at a body's drawing, free code: the call and the GTE */
void mg_gb_keep_model(void)
{
   const volatile u32 *r = mg_regs;
   struct mg_set *s = &mg.set[mg.rec & 1];
   struct mg_model *m;
   if (mg.magic != MG_MAGIC || s->models >= MG_MODELS)
      return;
   m = &s->model[s->models++];
   m->entry = r[4];
   m->count = 0;
   mg_gte_get(m->gte);
}

/* From mg_fps.S at a rider's part's drawing, free code, every register
 * kept: the call and the object's matrices as the tick draws them */
void mg_gb_keep_part(void)
{
   const volatile u32 *r = mg_regs;
   struct mg_set *s = &mg.set[mg.rec & 1];
   struct mg_part *p;
   u32 obj = r[5], parent;
   if (mg.magic != MG_MAGIC)
      return;
   if (s->parts >= MG_PARTS)
   {
      mg.parts_lost++;
      return;
   }
   p = &s->part[s->parts++];
   p->obj = obj;
   p->a2 = r[6];
   p->a3 = r[7];
   p->effect = r[31] == MG_A(0x800b059cu);
   mg_gte_get(p->gte);
   mg_copy(p->m, (const volatile u32 *)(obj + 4), 8);
   parent = *(volatile u32 *)(obj + 0x24);
   p->parent = parent == GB_NO_PARENT ? 0 : parent;
   if (p->parent)
      mg_copy(p->pm, (const volatile u32 *)(p->parent + 4), 8);
}

/* ---- a picture between ---------------------------------------------- */
static void mg_between_state(u32 f)
{
   const struct mg_set *sa = &mg.set[mg.cur ^ 1], *sb = &mg.set[mg.cur];
   u32 i, j;
   /* the view */
   for (j = 0; j < 3; j++)
      if (mg_abs(sb->pos[j] - sa->pos[j]) > MG_CUT_POS)
         break;
   if (j == 3)
      for (j = 0; j < 3; j++)
         GB_VIEW_POS[j] = mg_lerp(sa->pos[j], sb->pos[j], f);
   if (sa->mat_at == sb->mat_at)
      mg_mat_lerp((volatile u32 *)sb->mat_at, sa->mat, sb->mat, 5, 0x7fffffff,
            f);
   /* the bodies' bones */
   for (i = 0; i < sb->models; i++)
   {
      const struct mg_model *mb = &sb->model[i];
      const struct mg_model *ma = mg_find(sa, i, mb->entry);
      volatile u32 *out = (volatile u32 *)mb->bones;
      const u32 *ps;
      if (!mb->count || !ma || ma->count != mb->count
            || ma->bones != mb->bones)
         continue;
      ps = *(const u32 **)(mb->entry + 0x1c);
      for (j = 0; j < mb->count; j++)
         if (ps[j] >> 24)   /* the bones the game writes */
            mg_mat_lerp(out + j * 8, &sa->pool[ma->at + j * 8],
                  &sb->pool[mb->at + j * 8], 5, MG_CUT_BONE, f);
   }
}

/* the riders' parts (effect 0) or the effects' (1), as the tick drew
 * them */
static void mg_between_parts(u32 buf, u32 f, u32 effect)
{
   const struct mg_set *sa = &mg.set[mg.cur ^ 1], *sb = &mg.set[mg.cur];
   u32 i, j;
   for (i = 0; i < sb->parts; i++)
   {
      const struct mg_part *pb = &sb->part[i], *pa = 0;
      if (pb->effect != effect)
         continue;
      /* the tick before's call of the same object: the same place in the
       * order, as a rule */
      if (i < sa->parts && sa->part[i].obj == pb->obj
            && sa->part[i].a2 == pb->a2)
         pa = &sa->part[i];
      else
         for (j = 0; j < sa->parts; j++)
            if (sa->part[j].obj == pb->obj && sa->part[j].a2 == pb->a2)
            {
               pa = &sa->part[j];
               break;
            }
      if (pa)
      {
         mg_mat_lerp((volatile u32 *)(pb->obj + 4), pa->m, pb->m, 5,
               MG_CUT_POS, f);
         if (pb->parent && pa->parent == pb->parent)
            mg_mat_lerp((volatile u32 *)(pb->parent + 4), pa->pm, pb->pm, 5,
                  MG_CUT_POS, f);
      }
      else
      {
         mg_copy((volatile u32 *)(pb->obj + 4), pb->m, 8);
         if (pb->parent)
            mg_copy((volatile u32 *)(pb->parent + 4), pb->pm, 8);
      }
      mg_gte_put(pb->gte);
      GAME(GB_OBJECT, buf, pb->obj, pb->a2, pb->a3);
   }
}

/* The game's present of the tick's buffer, without its flip, into the
 * slot of the present at (which carries a hold, if any) */
static u32 mg_picture(u32 at)
{
   u32 buf = GB_BUF, slot = at & 7u;
   const short *env = (const short *)buf;
   mg.pic_y = (u32)env[1] >= 240 ? 240 : 0;
   if (!mg_req(PIC_SAVE, slot, 0, mg.pic_y, MG_PIC_W, 240, 0))
   {
      mg.refused++;
      return 0;
   }
   PutDrawEnv(buf);
   ClearImage(buf, 0, 0, 0);
   DrawOTag(buf + 0x5084);
   DrawOTag(buf + 0x4094);
   DrawOTag(buf + 0x94);
   DrawSync(0);
   if (!mg_req(PIC_SHOW, slot, 0, mg.pic_y, MG_PIC_W, 240, at))
      mg.show_failed++;
   mg.pictures++;
   return 1;
}

/* The tick's own buffer cleared as the loop clears it, the tick's drawing
 * into it from the state as it now is (the view and bones between), then
 * the game's present without its flip into picture k. Not the other
 * buffer: the GPU may still be drawing it, from the game's own drawing
 * after the last flip. The section puts this one back */
static u32 mg_between(u32 at, u32 f)
{
   const struct mg_set *sb = &mg.set[mg.cur];
   u32 buf = GB_BUF, i;
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   mg_between_state(f);
   ClearOTag(buf + 0x98, 0x1000);
   ClearOTag(buf + 0x5038, 0x14);
   ClearOTag(buf + 0x70, 0xa);
   GAME(MG_A(0x800a3aa0u), buf + 0x5088, 0, 0, 0);
   /* the riders: their parts, then the bodies (0x800AFC28's last loop) */
   mg_between_parts(buf, f, 0);
   for (i = 0; i < sb->models; i++)
   {
      mg_gte_put(sb->model[i].gte);
      GAME(GB_MODEL_DRAW, sb->model[i].entry, 0, 0, 0);
   }
   if (GB_MESSAGE)
      GB_MESSAGE = (u8)GAME(MG_A(0x800ae6b4u), buf, 0, 0, 0);
   GAME(MG_A(0x800a057cu), buf, 0, 0, 0);
   GAME(MG_A(0x800ad47cu), buf, 0, 0, 0);
   mg_between_parts(buf, f, 1);
   if (GB_HUD_MODE == 1)
      GAME(MG_A(0x800a34a4u), buf, 0, 0, 0);
   else
      /* what 0x800AEB88 draws, without its step: the glow as the tick's own
       * picture has it */
      for (i = 0; i < 5; i++)
      {
         u32 glow = GB_GAUGES[i * 10];
         GAME(GB_GAUGE_DRAW, buf, i, glow ? glow + 8 : 0,
               GB_GAUGES[i * 10 + 1]);
      }
   return mg_picture(at);
}


/* From mg_fps.S before the tick's last routine, free code: the tick's
 * state as its drawing had it */
void mg_gb_keep(void)
{
   s32 v = VCOUNT;
   u32 i, j, w = 0;
   if (mg.magic != MG_MAGIC)
   {
      mg_zero((u32 *)&mg, sizeof(mg) / 4);
      mg.magic = MG_MAGIC;
#ifdef MG_TEST_FRAC
      mg.test_frac = MG_TEST_FRAC;
#endif
   }
#ifdef MG_PROBE
   {
      const volatile u32 *r = (const volatile u32 *)0x80000000u;
      u32 h = 2166136261u, *l = mg.probe[mg.probe_at++ & 255];
      for (i = 0; i < 0x200000u / 4; i++)
         h = (h ^ r[i]) * 16777619u;
      l[0] = (u32)v;
      l[1] = h;
   }
#endif
   if (v - mg.last_vcount > MG_GAP || v - mg.last_vcount <= 0)
      mg.have_prev = 0;
   mg.last_vcount = v;
   /* the calls the tick made are in rec: that set is this tick's */
   mg.cur = mg.rec & 1;
   mg_keep(&mg.set[mg.cur]);
   for (i = 0; i < sizeof(mg_last_at) / sizeof(mg_last_at[0]); i++)
      for (j = 0; j < mg_last_at[i][1]; j++)
         mg.last[w++] = *(volatile u32 *)(mg_last_at[i][0] + 4 * j);
   mg.kept = 1;
}

static void mg_last_put(void)
{
   u32 i, j, w = 0;
   for (i = 0; i < sizeof(mg_last_at) / sizeof(mg_last_at[0]); i++)
      for (j = 0; j < mg_last_at[i][1]; j++)
         *(volatile u32 *)(mg_last_at[i][0] + 4 * j) = mg.last[w++];
}

/* From mg_fps.S at the tick's VSync(2), the GPU done with the tick before,
 * in a free section opened with 2, on patch memory's stack */
void mg_gb_build(void)
{
   u32 n = MG_N, k, p = PICTURE_PORT & 0xffffffu;
   if (mg.magic != MG_MAGIC || !mg.kept)
      return;
   mg.kept = 0;
   mg.flip = mg_flip_present();
   /* Early (README 5.5): the tick's own picture, the buffer its build
    * made, at the tick's flip, where the game shows the tick before's;
    * the ones between in the presents before it (one whose present has
    * gone by is left out). The tick's own is held to the next tick's
    * first, should those come late */
   if (!mg.have_prev)
      mg.less = 0;
   if (mg.have_prev && mg.flip && n >= 2)
   {
      /* where the tick's work is done too late for the first of them (a
       * rate with two presents to the field), all of the tick's pictures
       * are a present later from then on, evenly, and no picture is
       * dropped every tick */
      u32 shift = n;
      if (mg.less || (((mg.flip + 1 - n) - p) & 0xffffffu) >= 0x800000u)
      {
         mg.less = 1;
         shift   = n - 1;
      }
      mg_estate_keep();
      for (k = 1; k < n; k++)
      {
         u32 at = (mg.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            mg.late++;
            continue;
         }
         MG_RESTORE();
         mg_last_put();
         if (!mg_between(at, mg.test_frac ? mg.test_frac : (k << 12) / n))
            break;
      }
      if (k == n)
      {
         MG_RESTORE();
         GPU_QUEUE_OUT = GPU_QUEUE_IN;
         mg_picture(((mg.flip + n - shift) & 0xffffffu) | (n - 1u) << 24);
      }
      MG_RESTORE();
      mg_estate_put();
   }
   mg.have_prev = 1;
   mg.builds++;
   /* the next tick keeps its calls in the other set */
   mg.rec = mg.cur ^ 1;
   mg.set[mg.rec].parts = 0;
   mg.set[mg.rec].models = 0;
}
