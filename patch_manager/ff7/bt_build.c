/* Final Fantasy VII (SCUS-94163): the battle's pictures between its 3D
 * frames, built in the frame's wait as free work, for the core to present
 * (PATCH_MANAGER_PICTURE_PORT).
 *
 * The battle builds frame k into one of two buffer structs (B_k), waits
 * (DrawSync, VSync(L), L fields a frame), flips; at the next field its
 * vertical blank callback draws B_k's chain into the drawing area of the
 * other struct and shows the area frame k-1 was drawn into. So frame k-1
 * is on show from the field after frame k's wait until the field after
 * frame k+1's, and the presents between are the ones between frame k-1
 * and frame k, both of which are known when frame k's wait begins. The
 * pictures are early (README 5.5): the ones between frame k-1 and frame k
 * for the presents before frame k's flip, where the game has frame k-2 on
 * show, and frame k's own picture, its chain as built, for the flip
 * itself, where the game shows frame k-1: every 3D picture a frame of
 * the battle's sooner.
 *
 * During the build the draws that are pure drawing are recorded as the
 * game makes them (bt_fps.S, bt_hook): the stage, every actor's skeleton
 * and parts, every shadow; for each, the stack pointer it ran at, the
 * pool range its packets took and its inputs (the camera, the actor's
 * bones: angles and places). At the end of the wait, in one free section
 * that puts the RAM, the scratchpad and the GTE back at its close (opened
 * with 2, put back with 3 between pictures), for picture j of the N
 * presents of the frame:
 *  - the struct's tables are linked as the callback will link them, and
 *    frame k's own packets of those draws are taken out of its chain (the
 *    links to change are found once a frame, then only written again);
 *  - the camera and every actor's bones are put j/N of the way from frame
 *    k-1's to frame k's, and the same draws are run again, from the same
 *    stack pointers, into the other struct's tables (cleared: they hold
 *    frame k-1's drawn chain), their packets in the pool past frame k's;
 *  - each entry's new packets are put into frame k's same entry where the
 *    draw's own were: after the packets the frame made later than it (the
 *    pool is handed out in order, so they lie past the draw's), before the
 *    rest. The chain is the frame's own but for those draws;
 *  - the chain is drawn as the callback would draw it, into a picture slot,
 *    for its present. The rows below the 3D area are the
 *    menu's, which the callback draws on show every field: the slot does
 *    not cover them.
 * A draw whose inputs are those of frame k-1 is not run again: its own
 * packets stand. Every other packet (effects, numbers, cursors) is paired
 * with frame k-1's made at the same place (an effect's by the parts call
 * that made it, whose ends a hook on the parts draw's return gives) and
 * put j/N of the way between them. */
#include "ff_addr.h"
#include "ff_between.h"

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#define FREE         (*(volatile u32 *)0x1f802068)
#define BT_RESTORE() (FREE = 3)
#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUREAD      (*(volatile u32 *)0x1f801810)
#define GP1          (*(volatile u32 *)0x1f801814)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE     1u
#define PIC_SHOW     2u
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)

/* the battle (BATTLE.X) */
#define B_PTR        (*(volatile u32 *)FA_B_PTR)  /* the struct built */
#define B_IDX        (*(volatile u32 *)FA_B_IDX)
#define B_COUNTER    (*(volatile u32 *)FA_B_COUNTER)  /* frames, 0..255 */
#define B_LEN        (*(volatile u8 *)FA_B_LEN)   /* VSync(L) */
#define B_NOCLEAR    (*(volatile u8 *)FA_B_NOCLEAR)
#define B_POOLP      (*(volatile u32 *)FA_B_POOLP)
#define B_CAM        ((volatile u32 *)FA_B_CAM)
#define B_S0         FA_B_S0
#define B_SSIZE      0x40f4u
#define B_HEAD       0x40e0u
#define B_DISP       0x5cu
#define B_POOL0      FA_B_POOL0
#define B_POOL1      FA_B_POOL1
#define B_POOLSZ     0x1c000u
/* Patch memory the field's builder takes for its stacks while the field
 * runs (ff_fps.ld: past its state, below 0x80838000) and the test bench
 * for its pictures; while a battle runs nothing else is there */
#define BT_ALT       0x80820000u
#define BT_ALT_END   0x80840000u

/* an actor's look and state (ff_addr.h): what its draw reads of them, the
 * tint above all, the game can step once the actor is drawn (one that is
 * beaten turns red and fades) */
#define B_LOOK(n)    ((volatile u32 *)(FA_B_LOOK + (n) * 0xb9cu))
#define B_STATE(n)   ((volatile u32 *)(FA_B_STATE + (n) * 0x74u))
#define FN_STAGE     FA_B_FN_STAGE
#define FN_ACTOR     FA_B_FN_ACTOR
#define FN_SHADOW    FA_B_FN_SHADOW
#define FN_LINKOT    FA_B_FN_LINKOT
#define BT_OT_END    FA_OT_END    /* the library's terminating node */
#define BT_END_WALK  0x4000u      /* the nodes of a table's end entry */

#define BT_DRAWS     160u
#define BT_SNAP      12000u
#define BT_LOOK_W    82u   /* to the end of its parts' addresses */
#define BT_STATE_W   16u
#define BT_PRE_W     (66u + BT_LOOK_W + BT_STATE_W)   /* a draw's words
                            * before its RotMatrix records */
#define BT_ACTORS    10u
#define BT_PARTS     10u   /* a stage's parts: in the place of a look */
#define BT_PARTS_W   (BT_PARTS * 4u)
#define BT_LIGHT_W   2u    /* a stage's light: its colour, then how much */
#define BT_SHAKES_W  2u
#define BT_CUT_TURN  512   /* a part turned further, or moved further: the */
#define BT_CUT_PASS  2048  /* new place (it went back to its start) */
#define BT_EDITS     6144u
#define BT_PAIRS     4096u
#define BT_EMITS     256u
#define BT_OUT       1024u
#define BT_OL        2048u   /* a frame's other packets kept for the next */
#define BT_OO        256u
#define BT_PMAP      (B_POOLSZ / 4 / 32)
#define BT_ENTRIES   4129u   /* the entries of the frame's seven tables */
#define BT_TOUCH     1024u   /* entries a picture's packets may go into */
#define BT_CUT_XY    96
#define BT_FACES     256u    /* pairs bt_pair_faces looks at */
#define BT_STILL     8u      /* corners moved so far in all: it stands */
#define BT_NONE      0xffffffffu
#define BT_F_BENT    1u
#define BT_F_CHANGED 2u
#define BT_BENT      16u     /* a corner's move otherwise than the first's */
#define BT_CUT_FACE  96u     /* a face's corners moved further in all */
#define BT_SLOTS     16u
#define BT_FIT       8u
#define BT_PIC_W     368u
#define BT_MAGIC     0x42544235u   /* "BTB5" */
#define BT_CUT_TR    1024          /* a place moved further: the new one */
#define BT_CUT_CAM   4096          /* the camera moved further: a cut */
#define BT_CUT_ROT   1024          /* a camera element turned further */

struct bt_draw
{
   u32 kind;      /* 0 stage, 1 actor, 2 shadow */
   u32 arg;
   u32 lo, hi;    /* its packets in the pool */
   u32 sp;        /* the game's stack pointer at the call */
   u32 snap;      /* an actor's: its RotMatrix calls at snap[], 5 words each */
   u32 nrot;
};

/* A frame's draws, as the build made them */
struct bt_rec
{
   u32 valid;
   u32 counter;
   u32 ptr;
   u32 ndraws;
   u32 nsnap;
   u32 pool_lo, pool_end; /* its pool, as the wait found it */
   u32 cam[8];
   u32 gte[32];        /* the GTE's control registers at the first draw */
   struct bt_draw d[BT_DRAWS];
   u32 snap[BT_SNAP];
   u32 nemit;
   u32 emit_end[BT_EMITS]; /* each parts call's packet end, in call order */
   /* its other packets (no draw's), found in its own tables at its build
    * while they are linked, in pool order, and outside the pools in the
    * chain's order: the next frame pairs its own with these (by then the
    * game has cleared these tables, the packets themselves stand) */
   u32 nol, noo;
   u32 ol[BT_OL];
   u32 oo[BT_OO];
};

/* In patch memory at bt (bt_fps.ld); the first words are bt_fps.S's */
struct bt_state
{
   u32 sp, ra, a0, kind, v0, fn, csp, cra, gsp, build, wsp;
   u32 magic;
   u32 cur;            /* the record being filled */
   u32 present_base;
   u32 base_known;
   u32 last_vcount;
   u32 test_frac;      /* tests: nonzero, every picture between at this
                        * fraction (4096: the frame's own state) */
   u32 slot_present[BT_SLOTS];
   u32 slot_used;
   u32 estate[6];
   u32 req[4];
   u32 nedits;
   u32 edit[BT_EDITS][2];
   u32 nl[BT_DRAWS], nh[BT_DRAWS]; /* the draws again: their packets */
   u32 rm_n, rm_lo[BT_DRAWS], rm_hi[BT_DRAWS];
   /* draws whose inputs are frame k-1's (camera, GTE, pose): frame k's own
    * packets stand for every picture; all of frame k's draws' packets */
   u32 skip[BT_DRAWS], skipped, redrawn;
   u32 krm_n, krm_lo[BT_DRAWS], krm_hi[BT_DRAWS];
   u32 gpu_busy, dma_stuck, in_build, pending, pending_kind;
   u32 rot_rp, rot_rk, rot_p, rot_d;  /* the actor draw being redrawn */
   u32 rot_rpp, rot_pp;               /* and frame k-2's, or 0 */
   u32 rot_i, rot_f;
   /* the frames' other packets, paired in the order they were made */
   u32 npairs, unpaired_k, unpaired_p, pairs_full, sig_loose, nb_kept;
   u32 pair[BT_PAIRS][2];           /* frame k's packet, frame k-1's */
   u32 map[2][BT_PMAP];             /* chain members of each pool */
   u32 list[2][BT_PAIRS];
   u32 nout[2], out[2][BT_OUT];      /* packets outside the pools */
   u32 nua, nub, ua[BT_OUT], ub[BT_OUT], ua2[BT_OUT], ub2[BT_OUT];
   u32 nnew, newk[BT_OUT];          /* frame k's new packets */
   u32 ca[BT_PAIRS], cb[BT_PAIRS], call_groups;
   u32 fa[BT_EMITS], fb[BT_EMITS], na_[BT_EMITS], nb_[BT_EMITS];
   u32 se[BT_EMITS], so[BT_EMITS];
   u32 prm_n, prm_lo[BT_DRAWS], prm_hi[BT_DRAWS];
   /* bt_splice's place in each entry of frame k's tables, found once a
    * frame: the build it was found in, the draw's key, the node */
   u32 sc_build[BT_ENTRIES], sc_key[BT_ENTRIES], sc_cur[BT_ENTRIES];
   /* bt_splice: the scratch struct's tables for PATCH_MANAGER_CHAIN_PORT,
    * and the entries a picture's packets went into */
   u32 tabs[14], walk_fail, touch[BT_TOUCH];
   /* counters, for tests */
   u32 alt;            /* where the pictures' packets go: 0 past frame k's */
   u32 cuts, builds, pictures, refused, show_failed, no_room, no_slot, no_prev,
       mismatch, edits_full, nodes, last_n, last_flip, alts;
   u32 late;           /* pictures between left out: their present gone by */
   u32 less;           /* the frame's pictures so many presents later
                        * (README 5.5) */
   u32 own_failed;
   u32 fit;            /* frames in a row that needed less than less */
   u32 sooner;         /* times less went down */
   u32 faces;          /* faces that changed partners (bt_pair_faces) */
   /* the callback's list of the hands over the 3D (bt_hand_find): the
    * word of its index, its two tables; 0 not looked for, 1 not found */
   u32 hand_idx, hand_tab, hands;
   struct bt_rec rec[3];   /* frames k-2, k-1 and k (rec[cur]) */
   /* PATCH_MANAGER_CHAIN_PORT's request and the draws' bounds bt_splice
    * gives it */
   u32 creq[20];
   u32 kb[BT_DRAWS];
};

extern struct bt_state bt;
/* the state and the stack below 0x808ff000 (bt_fps.ld) keep to the
 * battle's patch memory: 0x80888000 .. 0x80900000 */
typedef char bt_state_fits[sizeof(struct bt_state) <= 0x808f8000u - 0x80888000u
   ? 1 : -1];

u32 bt_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
#define GAME(f_, a0, a1, a2, a3) \
   (bt.fn = (f_), bt_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))

static void bt_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

static s32 bt_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 bt_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

/* The GTE's control registers (cop2 control 0..31) */
#define CFC2(n, v) __asm__ volatile ("cfc2 %0, $" #n "\n\tnop" : "=r"(v))
#define CTC2(n, v) __asm__ volatile ("ctc2 %0, $" #n "\n\tnop" : : "r"(v))
#define GTE_ALL(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) \
   X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) \
   X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31)

static void bt_gte_keep(u32 *g)
{
#define KEEP(n) CFC2(n, g[n]);
   GTE_ALL(KEEP)
#undef KEEP
}

#define MFC2(n, v) __asm__ volatile ("mfc2 %0, $" #n "\n\tnop" : "=r"(v))
#define MTC2(n, v) __asm__ volatile ("mtc2 %0, $" #n "\n\tnop" : : "r"(v))

static void bt_gted_keep(u32 *g)
{
#define KEEPD(n) MFC2(n, g[n]);
   GTE_ALL(KEEPD)
#undef KEEPD
}

static void bt_gted_put(const u32 *g)
{
   /* not 15 (SXYP pushes the screen FIFO), 28/29 (IRGB/ORGB: 28 sets
    * IR1..3, written by 9..11 already), 31 (LZCR, read only) */
#define PUTD(n) if (n != 15 && n != 28 && n != 29 && n != 31) MTC2(n, g[n]);
   GTE_ALL(PUTD)
#undef PUTD
}

static void bt_gte_put(const u32 *g)
{
#define PUT(n) CTC2(n, g[n]);
   GTE_ALL(PUT)
#undef PUT
}

static void bt_init(void)
{
   if (bt.magic == BT_MAGIC)
      return;
   bt_zero(&bt.cur, (sizeof(bt) - ((u32)&bt.cur - (u32)&bt)) / 4);
   bt.magic = BT_MAGIC;
   bt.build = 1;
}

/* ---- the build's draws (bt_fps.S, bt_hook) -------------------------- */

static const u32 bt_fns[3] = { FN_STAGE, FN_ACTOR, FN_SHADOW };
/* bt_fps.S's hooks: the kind of each */
static const u8 bt_kinds[7] = { 0, 1, 1, 2, 2, 3, 3 };

/* bt_fps.S: the game's registers at a hook, by number (32 hi, 33 lo) */
extern u32 bt_regs2[34];

/* An angle's step the short way round */
static s32 bt_wrap(s32 d)
{
   return ((d + 2048) & 4095) - 2048;
}

/* A value part f of the way from frame k-1's (a) to frame k's (b), eased
 * (FF_EASE) with frame k-2's (z) where hz: angles the short way round,
 * places not eased from a step past BT_CUT_TR */
static s32 bt_s16one(s32 z, s32 a, s32 b, u32 f, u32 angles, u32 hz)
{
   s32 d1, d2;
   if (angles)
   {
      d2 = bt_wrap(b - a);
      d1 = hz ? bt_wrap(a - z) : 0;
   }
   else
   {
      d2 = b - a;
      d1 = hz && bt_abs(a - z) <= BT_CUT_TR ? a - z : 0;
   }
   return a + FF_EASE(d1, d2, f);
}

/* Two s16s of a word so: places that moved past BT_CUT_TR jump to b's */
static u32 bt_s16pair(u32 z, u32 a, u32 b, u32 f, u32 angles, u32 hz)
{
   s32 al = (s16)a, bl = (s16)b, ah = (s32)a >> 16, bh = (s32)b >> 16, l, h;
   if (!angles
         && (bt_abs(bl - al) > BT_CUT_TR || bt_abs(bh - ah) > BT_CUT_TR))
      return b;
   l = bt_s16one((s16)z, al, bl, f, angles, hz);
   h = bt_s16one((s32)z >> 16, ah, bh, f, angles, hz);
   return ((u32)h << 16) | ((u32)l & 0xffffu);
}

/* An actor's RotMatrix (bt_fps.S hooks 5 and 6: the root's and each
 * bone's, inside the actor's draw, after its animation has set them): the
 * bone's angles and place (+0x20 .. +0x2f of its struct, $a1) kept in the
 * frame's record as the build draws, or put between frame k-1's and frame
 * k's while a picture is drawn */
static void bt_rot(void)
{
   volatile u32 *o = (volatile u32 *)(bt_regs2[5] + 0x20u);
   if (bt.in_build)
   {
      const struct bt_rec *rp = (const struct bt_rec *)bt.rot_rp;
      const struct bt_rec *rk = (const struct bt_rec *)bt.rot_rk;
      const struct bt_draw *p = (const struct bt_draw *)bt.rot_p;
      const struct bt_draw *d = (const struct bt_draw *)bt.rot_d;
      u32 i = bt.rot_i++;
      const u32 *a, *b;
      if (!d || i >= d->nrot)
      {
         return;
      }
      b = &rk->snap[d->snap + 5 * i];
      if (!p || i >= p->nrot || b[0] != bt_regs2[5])
      {
         return;
      }
      a = &rp->snap[p->snap + 5 * i];
      if (a[0] != b[0])
      {
         return;
      }
      {
         const struct bt_rec  *rz = (const struct bt_rec *)bt.rot_rpp;
         const struct bt_draw *q  = (const struct bt_draw *)bt.rot_pp;
         const u32 *z = (rz && q && i < q->nrot) ? &rz->snap[q->snap + 5 * i]
            : a;
         const u32 hz = z != a && z[0] == a[0];
         if (!hz)
            z = a;
         o[0] = bt_s16pair(z[1], a[1], b[1], bt.rot_f, 1, hz);
         o[1] = (b[2] & 0xffff0000u) | (bt_s16pair(z[2], a[2], b[2], bt.rot_f, 1, hz) & 0xffffu);
         o[2] = bt_s16pair(z[3], a[3], b[3], bt.rot_f, 0, hz);
         o[3] = (b[4] & 0xffff0000u) | (bt_s16pair(z[4], a[4], b[4], bt.rot_f, 0, hz) & 0xffffu);
      }
      return;
   }
   if (bt.pending && (bt.pending_kind == 1 || bt.pending_kind == 2))
   {
      struct bt_rec *r = &bt.rec[bt.cur];
      struct bt_draw *d = &r->d[r->ndraws];
      u32 *k;
      if (!r->valid || r->ndraws >= BT_DRAWS || r->nsnap + 5 > BT_SNAP)
         return;
      k = &r->snap[r->nsnap];
      k[0] = bt_regs2[5];
      k[1] = o[0];
      k[2] = o[1];
      k[3] = o[2];
      k[4] = o[3];
      r->nsnap += 5;
      d->nrot++;
   }
}

/* Actor n's look and state into k, or from there */
static void bt_look(u32 *k, u32 n, u32 put)
{
   volatile u32 *l = B_LOOK(n), *s = B_STATE(n);
   u32 i;
   if (n >= BT_ACTORS)
      return;
   for (i = 0; i < BT_LOOK_W; i++)
      if (put)
         l[i] = k[i];
      else
         k[i] = l[i];
   for (i = 0; i < BT_STATE_W; i++)
      if (put)
         s[i] = k[BT_LOOK_W + i];
      else
         k[BT_LOOK_W + i] = s[i];
}

/* The stage's parts (a wheel's turn, the walls that pass a lift, a train's
 * shaking) are a step on each time it is drawn, and its light is stepped
 * after: their angles and places, the light and the shaking's counts, as
 * its draw is called, into k */
#define B_PART(n) ((volatile u32 *)(FA_B_PARTS + (n) * 0x34u))
#define B_SHAKES  ((volatile u32 *)FA_B_SHAKES)
#define B_LIGHT   ((volatile u32 *)FA_B_LIGHT)

static u32 bt_rgb(u32 a, u32 b, u32 f);

static void bt_parts_keep(u32 *k)
{
   u32 n, i;
   for (n = 0; n < BT_PARTS; n++)
      for (i = 0; i < 4; i++)
         *k++ = B_PART(n)[i];
   for (i = 0; i < BT_LIGHT_W; i++)
      *k++ = B_LIGHT[i];
   for (i = 0; i < BT_SHAKES_W; i++)
      *k++ = B_SHAKES[i];
}

/* And there for a picture f of the way from frame k-1's (a, or 0) to frame
 * k's (b): the draw takes them its step on, as it did in both */
static void bt_parts_put(const u32 *a, const u32 *b, u32 f)
{
   u32 n, i;
   for (n = 0; n < BT_PARTS; n++)
      for (i = 0; i < 8; i++)
      {
         const s16 *hb = (const s16 *)&b[n * 4];
         s32 v = hb[i], d;
         if (a)
         {
            d = v - ((const s16 *)&a[n * 4])[i];
            if (i < 4)
               d = bt_wrap(d);
            if (bt_abs(d) <= (i < 4 ? BT_CUT_TURN : BT_CUT_PASS))
               v = v - d + bt_lerp(0, d, f);
         }
         ((volatile s16 *)B_PART(n))[i] = (s16)v;
      }
   b += BT_PARTS_W;
   B_LIGHT[0] = a ? bt_rgb(a[BT_PARTS_W], b[0], f) : b[0];
   B_LIGHT[1] = b[1];
   for (i = 0; i < BT_SHAKES_W; i++)
      B_SHAKES[i] = b[BT_LIGHT_W + i];
}

void bt_pre(u32 n)
{
   struct bt_rec *r;
   struct bt_draw *d;
   u32 c = B_COUNTER, kind, a0 = bt_regs2[4];

   bt_init();
   if (n == 5 || n == 6)
   {
      bt_rot();
      return;
   }
   if (bt.in_build)
      return;
   kind = bt_kinds[n];
   bt.pending = 0;
   r = &bt.rec[bt.cur];
   if (!r->valid || r->counter != c)
   {
      bt.cur = bt.cur == 2 ? 0 : bt.cur + 1;
      r = &bt.rec[bt.cur];
      r->valid = 1;
      r->counter = c;
      r->ptr = B_PTR;
      r->ndraws = 0;
      r->nsnap = 0;
      r->nemit = 0;
      r->nol = 0;
      r->noo = 0;
   }
   if (r->ndraws >= BT_DRAWS)
   {
      r->valid = 0;
      return;
   }
   if (!r->ndraws)
   {
      u32 i;
      for (i = 0; i < 8; i++)
         r->cam[i] = B_CAM[i];
      bt_gte_keep(r->gte);
   }
   d = &r->d[r->ndraws];
   d->kind = kind;
   d->arg = a0;
   d->lo = B_POOLP;
   d->hi = d->lo;
   d->sp = bt_regs2[29];
   d->nrot = 0;
   {
      /* the GTE as the draw is called (control, data) */
      u32 *k = &r->snap[r->nsnap];
      if (r->nsnap + BT_PRE_W > BT_SNAP)
      {
         r->valid = 0;
         return;
      }
      k[0] = bt_regs2[5];
      k[1] = bt_regs2[6];
      bt_gte_keep(k + 2);
      bt_gted_keep(k + 34);
      if (kind)
         bt_look(k + 66, a0, 0);
      else
         bt_parts_keep(k + 66);
      r->nsnap += BT_PRE_W;
   }
   d->snap = r->nsnap;
   bt.pending = 1;
   bt.pending_kind = kind;
}

/* At the draw routine's return (kind k): the draw that bt_pre began, if
 * this is its return (the routine's calls from elsewhere and from the
 * pictures' own drawing are not draws of the build) */
void bt_post(u32 k)
{
   struct bt_rec *r = &bt.rec[bt.cur];
   if (k == 4)
   {
      /* a parts call of an effect's (not inside a recorded draw): where
       * its packets end, to know which call each packet came from */
      if (!bt.in_build && !bt.pending && r->valid
            && r->counter == B_COUNTER && r->nemit < BT_EMITS)
         r->emit_end[r->nemit++] = bt_regs2[2] & 0xffffffu;
      return;
   }
   if (bt.in_build || !bt.pending || bt.pending_kind != k)
      return;
   bt.pending = 0;
   if (!r->valid || r->ndraws >= BT_DRAWS)
      return;
   r->d[r->ndraws].hi = B_POOLP;
   r->ndraws++;
}


/* ---- the picture slots ---------------------------------------------- */

static u32 bt_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = bt.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* A slot not waiting for a present still to come */
static s32 bt_slot(u32 now)
{
   u32 s;
   for (s = 0; s < BT_SLOTS; s++)
      if (!(bt.slot_used & (1u << s))
            || (s32)((bt.slot_present[s] - now) << 8) < 0)
         return (s32)s;
   return -1;
}

/* ---- the GPU's drawing settings, put back as they were -------------- */

static void bt_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   bt.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      bt.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   bt.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void bt_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = bt.estate[i];
}

/* ---- drawing, straight to the GPU (the library's calls would queue the
 * work behind the game's when its lane is busy) ---------------------- */

#define D2_MADR (*(volatile u32 *)0x1f8010a0)
#define D2_BCR  (*(volatile u32 *)0x1f8010a4)
#define D2_CHCR (*(volatile u32 *)0x1f8010a8)

/* PutDrawEnv's settings: drawing area, offset, texture window, page */
static void bt_drawenv(u32 env)
{
   const volatile s16 *r = (const volatile s16 *)env;
   const volatile u8 *e = (const volatile u8 *)env;
   s32 x = r[0], y = r[1], w = r[2], h = r[3];
   u32 tw = 0;
   GP0 = 0xe3000000u | ((u32)y & 0x3ffu) << 10 | ((u32)x & 0x3ffu);
   GP0 = 0xe4000000u | ((u32)(y + h - 1) & 0x3ffu) << 10
      | ((u32)(x + w - 1) & 0x3ffu);
   GP0 = 0xe5000000u | ((u32)r[5] & 0x7ffu) << 11 | ((u32)r[4] & 0x7ffu);
   if (r[8] || r[9])
      tw = ((u32)(((u8)r[7] >> 3) & 0x1f) << 15) | ((u32)(((u8)r[6] >> 3) & 0x1f) << 10)
         | ((u32)((u8)(-r[9]) >> 3 & 0x1f) << 5) | ((u32)((u8)(-r[8]) >> 3) & 0x1f);
   GP0 = 0xe2000000u | tw;
   GP0 = 0xe1000000u | (((const volatile u16 *)env)[10] & 0x9ffu)
      | (u32)(e[0x16] != 0) << 9 | (u32)(e[0x17] != 0) << 10;
}

/* ClearImage of the drawing area in the env's colour */
static void bt_fill(u32 env)
{
   const volatile s16 *r = (const volatile s16 *)env;
   const volatile u8 *e = (const volatile u8 *)env;
   GP0 = 0x02000000u | (u32)e[0x1b] << 16 | (u32)e[0x1a] << 8 | e[0x19];
   GP0 = ((u32)r[1] & 0x3ffu) << 16 | ((u32)r[0] & 0x3f0u);
   GP0 = ((u32)r[3] & 0x1ffu) << 16 | (((u32)r[2] + 15) & 0x7f0u);
}

/* The chain from head, by the linked-list DMA; free work finishes it at
 * once */
static void bt_dma(u32 head)
{
   GP1 = 0x04000002u;
   D2_MADR = head & 0xffffffu;
   D2_BCR = 0;
   D2_CHCR = 0x01000401u;
   {
      u32 k;
      for (k = 0; k < 0x10000u && (D2_CHCR & 0x01000000u); k++)
         ;
      if (k == 0x10000u)
         bt.dma_stuck++;
   }
}

/* ---- the chain ------------------------------------------------------ */

#define LINK(a)    (*(volatile u32 *)(0x80000000u | (a)))
#define NEXT(a)    (LINK(a) & 0xffffffu)

/* PATCH_MANAGER_CHAIN_PORT (patch_manager.h): the core walks and links
 * the lists on the host. Its request is bt.creq; what it writes there and
 * into the arrays named is read after the port's write */
#define BT_CHAIN_MOVE  2u
#define BT_CHAIN_DROP  3u
#define BT_CHAIN_MARK  4u
#define BT_CHAIN_HEADS 5u
#define CREQ ((volatile u32 *)bt.creq)
static void bt_chain(void)
{
   __asm__ volatile ("" : : : "memory");
   *(volatile u32 *)0x1F802084u = (u32)bt.creq;
   __asm__ volatile ("" : : : "memory");
}

/* The frame's draws' pool ranges, merged (bt.rm_*) */
#define rm_n  bt.rm_n
#define rm_lo bt.rm_lo
#define rm_hi bt.rm_hi

static void bt_ranges_of(const struct bt_rec *r, u32 *n, u32 *rl, u32 *rh,
      const u32 *skip)
{
   u32 i, j, m = 0;
   /* in address order (draws in the pool are; an effect's own buffer is
    * not), touching ones joined */
   for (i = 0; i < r->ndraws; i++)
   {
      u32 lo = r->d[i].lo & 0xffffffu, hi = r->d[i].hi & 0xffffffu;
      if (hi <= lo || (skip && skip[i]))
         continue;
      for (j = m; j && rl[j - 1] > lo; j--)
      {
         rl[j] = rl[j - 1];
         rh[j] = rh[j - 1];
      }
      rl[j] = lo;
      rh[j] = hi;
      m++;
   }
   *n = 0;
   for (i = 0; i < m; i++)
   {
      if (*n && rh[*n - 1] >= rl[i])
      {
         if (rh[i] > rh[*n - 1])
            rh[*n - 1] = rh[i];
      }
      else
      {
         rl[*n] = rl[i];
         rh[*n] = rh[i];
         (*n)++;
      }
   }
}
#define bt_ranges(rk) bt_ranges_of((rk), &rm_n, rm_lo, rm_hi, bt.skip)

/* The tables linked as the callback links them after the flip */
static void bt_link(void)
{
   B_IDX ^= 1;
   GAME(FN_LINKOT, 0, 0, 0, 0);
}

/* Frame k's packets of the recorded draws out of its chain, the links
 * changed kept (bt.edit) to be written again after a put-back */
static void bt_unlink(u32 head)
{
   CREQ[0] = BT_CHAIN_DROP;
   CREQ[1] = head & 0xffffffu;
   CREQ[2] = rm_n;
   CREQ[3] = (u32)rm_lo;
   CREQ[4] = (u32)rm_hi;
   CREQ[5] = (u32)bt.edit;
   CREQ[6] = BT_EDITS;
   CREQ[7] = 0x40000u;
   bt_chain();
   bt.nodes = CREQ[8];
   bt.nedits = CREQ[9];
   bt.edits_full += CREQ[10];
}

static void bt_relink(void)
{
   u32 i;
   for (i = 0; i < bt.nedits; i++)
      LINK(bt.edit[i][0]) = bt.edit[i][1];
}

/* The tables a frame clears (the frame routine 0x800b7fdc): offset,
 * entries, 1 for the reversed kind */
static const u32 bt_tables[7][3] = {
   {0x40a4u, 0x10u, 1}, {0x4070u, 2, 0}, {0x4078u, 2, 0},
   {0x70u, 0x1000u, 1}, {0x4080u, 9, 1}, {0x40e4u, 2, 0}, {0x40ecu, 2, 0}
};

/* A word of one of the scratch struct's tables */
static u32 bt_table_word(u32 s, u32 a)
{
   u32 t;
   for (t = 0; t < 7; t++)
      if (a - ((s + bt_tables[t][0]) & 0xffffffu) < 4 * bt_tables[t][1])
         return 1;
   return 0;
}

/* The scratch struct's tables as the game's frame routine leaves them,
 * before the pictures' draws: every entry its cleared link, the end of
 * each table the link its chain leaves by (to the next table or the
 * library's end). The draws link into them as the game's frame does into
 * its own: a draw that places its packets among those already in an
 * entry finds only the pictures' own there, never the frame before's,
 * and the entries the pictures' packets went into are those whose head is
 * one of them */
static void bt_clear(u32 s)
{
   u32 t, e;
   for (t = 0; t < 7; t++)
   {
      const u32 lo = (s + bt_tables[t][0]) & 0xffffffu, n = bt_tables[t][1],
            rev = bt_tables[t][2], end = rev ? lo : lo + 4 * (n - 1);
      u32 w = LINK(end) & 0xffffffu, k;
      for (k = 0; k < BT_END_WALK && w != (BT_OT_END & 0xffffffu)
            && !bt_table_word(s, w); k++)
         w = LINK(w) & 0xffffffu;
      if (k == BT_END_WALK)
         continue;
      LINK(end) = (LINK(end) & 0xff000000u) | w;
      for (e = 0; e < n; e++)
      {
         const u32 a = lo + 4 * e;
         if (a == end)
            continue;
         LINK(a) = (LINK(a) & 0xff000000u) | (rev ? a - 4 : a + 4);
      }
   }
}

/* The scratch struct's table word of entry g (the seven tables in turn) */
static u32 bt_entry_word(u32 s, u32 g, u32 *off)
{
   u32 t;
   for (t = 0; t < 6 && g >= bt_tables[t][1]; t++)
      g -= bt_tables[t][1];
   *off = bt_tables[t][0] + 4 * g;
   return s + *off;
}

/* The new packets of an entry of the scratch struct s put into the frame's
 * struct b at the place of the draw that made them: past the packets
 * made later than the draw (the pool's beyond its own, and those outside
 * the pool: effects' own buffers), up to the entry's end (a table of the
 * struct). Frame k's chain is the same for every picture (put back
 * between them): the first place in an entry is found once */
static void bt_splice_entry(const struct bt_rec *rk, u32 g, u32 h, u32 cur,
      u32 tlo, u32 nlo, u32 nhi, u32 klo, u32 khi)
{
   CREQ[0] = BT_CHAIN_MOVE;
   CREQ[1] = h;
   CREQ[2] = nlo;
   CREQ[3] = nhi;
   CREQ[4] = cur;
   CREQ[5] = tlo;
   CREQ[6] = B_SSIZE;
   CREQ[7] = klo;
   CREQ[8] = khi;
   CREQ[9] = (u32)bt.nl;
   CREQ[10] = (u32)bt.kb;
   CREQ[11] = rk->ndraws;
   CREQ[12] = bt.sc_key[g];
   CREQ[13] = bt.sc_cur[g];
   CREQ[14] = bt.sc_build[g] == bt.builds;
   bt_chain();
   if (CREQ[18])
   {
      bt.sc_build[g] = bt.builds;
      bt.sc_key[g] = CREQ[15];
      bt.sc_cur[g] = CREQ[16];
   }
}

/* The pictures' new packets, nlo..nhi: the entries of the scratch
 * struct s they went into are those whose head is one of them (its
 * tables were cleared for the draws), and each of those is spliced. 0 if
 * there are more such entries than the list holds (then nothing is
 * spliced) */
static u32 bt_splice(const struct bt_rec *rk, u32 s, u32 b, u32 nlo, u32 nhi,
      u32 klo, u32 khi)
{
   u32 n, i, tlo = b & 0xffffffu;
   for (i = 0; i < 7; i++)
   {
      bt.tabs[2 * i]     = (s + bt_tables[i][0]) & 0xffffffu;
      bt.tabs[2 * i + 1] = bt_tables[i][1];
   }
   CREQ[0] = BT_CHAIN_HEADS;
   CREQ[1] = nlo;
   CREQ[2] = nhi;
   CREQ[3] = (u32)bt.tabs;
   CREQ[4] = 7;
   CREQ[5] = (u32)bt.touch;
   CREQ[6] = BT_TOUCH;
   bt_chain();
   n = CREQ[7];
   if (!CREQ[8])
   {
      bt.walk_fail++;
      return 0;
   }
   for (i = 0; i < rk->ndraws; i++)
      bt.kb[i] = rk->d[i].hi & 0xffffffu;
   for (i = 0; i < n; i++)
   {
      u32 g = bt.touch[i], off,
          h = LINK(bt_entry_word(s, g, &off) & 0xffffffu) & 0xffffffu;
      bt_splice_entry(rk, g, h, (b + off) & 0xffffffu, tlo, nlo, nhi, klo,
            khi);
   }
   return 1;
}

/* ---- the inputs between two frames ---------------------------------- */

/* The camera's matrix (3x3 of s16 in 5 words) and place (3 words) */
/* Whether the camera cut from frame k-1's to frame k's: moved or turned
 * further than the game moves it from frame to frame */
static u32 bt_cut(const u32 *a, const u32 *b)
{
   u32 i;
   for (i = 5; i < 8; i++)
      if (bt_abs((s32)b[i] - (s32)a[i]) > BT_CUT_CAM)
         return 1;
   for (i = 0; i < 5; i++)
   {
      s32 al = (s16)a[i], bl = (s16)b[i], ah = (s32)a[i] >> 16,
          bh = (s32)b[i] >> 16;
      if (bt_abs(bl - al) > BT_CUT_ROT || bt_abs(bh - ah) > BT_CUT_ROT)
         return 1;
   }
   return 0;
}

/* The camera part f of the way from frame k-1's (a) to frame k's (b),
 * eased with frame k-2's (z) where there is one and no cut from it */
static void bt_camera(const u32 *z, const u32 *a, const u32 *b, u32 f)
{
   u32 i;
   const u32 hz = z && !bt_cut(z, a);
   if (!hz)
      z = a;
   for (i = 0; i < 5; i++)
      B_CAM[i] = (b[i] & (i == 4 ? 0xffff0000u : 0))
         | (bt_s16pair(z[i], a[i], b[i], f, 0, hz)
            & (i == 4 ? 0xffffu : 0xffffffffu));
   for (i = 5; i < 8; i++)
      B_CAM[i] = (u32)((s32)a[i] + FF_EASE(hz ? (s32)a[i] - (s32)z[i] : 0,
               (s32)b[i] - (s32)a[i], f));
}

/* frame k-1's draw that frame k's draw i matches: same kind and actor */
static const struct bt_draw *bt_match(const struct bt_rec *rp,
      const struct bt_rec *rk, u32 i)
{
   const struct bt_draw *d = &rk->d[i];
   u32 j;
   if (i < rp->ndraws && rp->d[i].kind == d->kind && rp->d[i].arg == d->arg)
      return &rp->d[i];
   for (j = 0; j < rp->ndraws; j++)
      if (rp->d[j].kind == d->kind && rp->d[j].arg == d->arg)
         return &rp->d[j];
   return 0;
}


/* ---- the frame's other packets (effects, numbers, cursors): each of
 * frame k's paired with frame k-1's made at the same place in the order
 * of making (the pool is handed out in order), and put between ------- */

/* The members of a chain that lie in a pool and are no draw's, marked */
static void bt_mark(u32 head, u32 lo, u32 hi, u32 *map, u32 rn,
      const u32 *rl, const u32 *rh, u32 *out, u32 *nout)
{
   CREQ[0] = BT_CHAIN_MARK;
   CREQ[1] = head & 0xffffffu;
   CREQ[2] = lo;
   CREQ[3] = hi;
   CREQ[4] = (u32)map;
   CREQ[5] = BT_PMAP;
   CREQ[6] = rn;
   CREQ[7] = (u32)rl;
   CREQ[8] = (u32)rh;
   CREQ[9] = B_S0 & 0xffffffu;
   CREQ[10] = 2 * B_SSIZE;
   CREQ[11] = B_POOL0 & 0xffffffu;
   CREQ[12] = 2 * B_POOLSZ;
   CREQ[13] = (u32)out;
   CREQ[14] = BT_OUT;
   CREQ[15] = 0x40000u;
   bt_chain();
   *nout = CREQ[16];
}

/* The marked packets, in pool order */
static u32 bt_order(const u32 *map, u32 lo, u32 *list)
{
   u32 i, n = 0;
   for (i = 0; i < BT_PMAP; i++)
   {
      u32 w = map[i], b;
      for (b = 0; w; b++, w >>= 1)
         if (w & 1)
         {
            if (n < BT_PAIRS)
               list[n++] = lo + ((i * 32 + b) << 2);
            w &= ~1u;
         }
   }
   return n;
}

/* What makes two packets the same thing: length, first command, and the
 * texture words of a textured polygon or sprite */
static u32 bt_sig(u32 a)
{
   const volatile u32 *q = (const volatile u32 *)(0x80000000u | a);
   u32 len = q[0] >> 24, c = len ? q[1] >> 24 : 0, s = len | c << 8;
   if (bt.sig_loose)
      return s;
   if (len >= 3 && (c & 0xe4) == 0x24)        /* textured polygon */
      s ^= q[3] & 0xffff0000u;
   else if (len >= 3 && (c & 0xe4) == 0x64)   /* textured sprite */
      s ^= q[3] & 0xffff0000u;
   return s;
}

#define BT_LOOK 8
/* Two lists aligned in order: equal signatures paired, the nearest match
 * ahead in either list taken past the ones between (kept in bt.ua / bt.ub
 * for a looser pass when keep is set) */
static void bt_keep_u(u32 keep, u32 *n, u32 *l, u32 v)
{
   if (keep && *n < BT_OUT)
      l[(*n)++] = v;
}

static void bt_pair(u32 na, const u32 *la, u32 nb, const u32 *lb, u32 keep)
{
   u32 i = 0, j = 0, d;
   while (i < na && j < nb)
   {
      u32 sa = bt_sig(la[i]), sb = bt_sig(lb[j]), hit = 0;
      if (sa == sb)
      {
         if (bt.npairs < BT_PAIRS)
         {
            bt.pair[bt.npairs][0] = lb[j];
            bt.pair[bt.npairs][1] = la[i];
            bt.npairs++;
         }
         i++;
         j++;
         continue;
      }
      for (d = 1; d <= BT_LOOK && !hit; d++)
      {
         if (j + d < nb && bt_sig(lb[j + d]) == sa)
         {
            while (d--)
               bt_keep_u(keep, &bt.nub, bt.ub, lb[j++]);
            hit = 1;
         }
         else if (i + d < na && bt_sig(la[i + d]) == sb)
         {
            while (d--)
               bt_keep_u(keep, &bt.nua, bt.ua, la[i++]);
            hit = 1;
         }
      }
      if (!hit)
      {
         bt_keep_u(keep, &bt.nua, bt.ua, la[i++]);
         bt_keep_u(keep, &bt.nub, bt.ub, lb[j++]);
      }
   }
   while (j < nb)
      bt_keep_u(keep, &bt.nub, bt.ub, lb[j++]);
   while (i < na)
      bt_keep_u(keep, &bt.nua, bt.ua, la[i++]);
}

/* Strict (same texture words) first, then what is left by length and
 * command alone, both in order */
static void bt_pair2(u32 na, const u32 *la, u32 nb, const u32 *lb)
{
   u32 before = bt.npairs, i, n1, n2;
   bt.nua = bt.nub = 0;
   bt.sig_loose = 0;
   bt_pair(na, la, nb, lb, 1);
   n1 = bt.nua;
   n2 = bt.nub;
   for (i = 0; i < n1; i++)
      bt.ua2[i] = bt.ua[i];
   for (i = 0; i < n2; i++)
      bt.ub2[i] = bt.ub[i];
   bt.nua = bt.nub = 0;
   bt.sig_loose = 1;
   bt_pair(n1, bt.ua2, n2, bt.ub2, 1);
   bt.sig_loose = 0;
   /* frame k's packets frame k-1 had nothing for: new this frame */
   for (i = 0; i < bt.nub && bt.nnew < BT_OUT; i++)
      bt.newk[bt.nnew++] = bt.ub[i];
   bt.unpaired_k += nb - (bt.npairs - before);
   bt.unpaired_p += na - (bt.npairs - before);
}

static u32 bt_xy(u32 a, u32 b, u32 f)
{
   s32 ax = (s16)a, ay = (s32)a >> 16, bx = (s16)b, by = (s32)b >> 16;
   if (bt_abs(bx - ax) > BT_CUT_XY || bt_abs(by - ay) > BT_CUT_XY)
      return b;
   return ((u32)bt_lerp(ay, by, f) << 16) | ((u32)bt_lerp(ax, bx, f) & 0xffffu);
}

static u32 bt_rgb(u32 a, u32 b, u32 f)
{
   u32 o = b & 0xff000000u, k;
   for (k = 0; k < 24; k += 8)
      o |= ((u32)bt_lerp((s32)(a >> k & 0xff), (s32)(b >> k & 0xff), f)
            & 0xffu) << k;
   return o;
}

/* Packet b (frame k's, in place) f of the way from a (frame k-1's): the
 * places and colours of every primitive in it */
static void bt_lerp_packet(u32 pa, u32 pb, u32 f)
{
   const volatile u32 *a = (const volatile u32 *)(0x80000000u | pa);
   volatile u32 *b = (volatile u32 *)(0x80000000u | pb);
   u32 len = b[0] >> 24, i = 1;
   while (i <= len)
   {
      u32 c = b[i] >> 24, v, nv, k;
      if ((a[i] >> 24) != c)
         return;
      if ((c & 0xe0) == 0x20)
      {
         u32 g = c & 0x10, t = c & 4;
         nv = c & 8 ? 4 : 3;
         if (i + nv * (1 + (t != 0) + (g != 0)) - (g != 0) > len)
            return;
         b[i] = bt_rgb(a[i], b[i], f);
         k = i + 1;
         for (v = 0; v < nv; v++)
         {
            if (v && g)
            {
               b[k] = bt_rgb(a[k], b[k], f);
               k++;
            }
            b[k] = bt_xy(a[k], b[k], f);
            k++;
            if (t)
               k++;
         }
         i = k;
      }
      else if ((c & 0xe0) == 0x60)
      {
         u32 t = c & 4, sz = (c >> 3) & 3;
         k = i + 2 + (t != 0) + (sz == 0);
         if (k - 1 > len)
            return;
         b[i] = bt_rgb(a[i], b[i], f);
         b[i + 1] = bt_xy(a[i + 1], b[i + 1], f);
         i = k;
      }
      else if ((c & 0xe0) == 0x40 && !(c & 8))
      {
         u32 g = c & 0x10;
         k = i + (g ? 4 : 3);
         if (k - 1 > len)
            return;
         b[i] = bt_rgb(a[i], b[i], f);
         b[i + 1] = bt_xy(a[i + 1], b[i + 1], f);
         if (g)
            b[i + 2] = bt_rgb(a[i + 2], b[i + 2], f);
         b[k - 1] = bt_xy(a[k - 1], b[k - 1], f);
         i = k;
      }
      else if ((c & 0xe0) == 0xe0 || c == 0)
         i++;
      else
         return;   /* lines of many points, fills, copies: as they are */
   }
}

static void bt_lerp_rest(u32 f)
{
   u32 i;
   for (i = 0; i < bt.npairs; i++)
      bt_lerp_packet(bt.pair[i][1], bt.pair[i][0], f);
   /* a packet new in frame k (bt.newk) is drawn as frame k's in every
    * picture: many effects make their packets anew every frame, and held
    * back those would be in only part of each frame's pictures */
}

/* ---- packets of the effects' parts calls: grouped by call (the first
 * call end above the packet), paired call for call: in order where the
 * call made as many, else each of frame k's with the nearest of the same
 * kind among frame k-1's; the rest by the general alignment ----------- */

/* A frame's call ends in address order, with their call numbers */
static u32 bt_ends_sort(const struct bt_rec *r, u32 *e, u32 *o)
{
   u32 i, j, n = r->nemit;
   for (i = 0; i < n; i++)
   {
      u32 v = r->emit_end[i];
      for (j = i; j && e[j - 1] > v; j--)
      {
         e[j] = e[j - 1];
         o[j] = o[j - 1];
      }
      e[j] = v;
      o[j] = i;
   }
   return n;
}

/* Each listed packet's call (the first end above it), 0xffffffff none;
 * the list is in address order, so one walk */
static void bt_calls(const struct bt_rec *r, u32 n, const u32 *l, u32 *c,
      u32 *first, u32 *count)
{
   u32 i, k = 0, ne = bt_ends_sort(r, bt.se, bt.so);
   for (i = 0; i < BT_EMITS; i++)
      count[i] = 0;
   for (i = 0; i < n; i++)
   {
      while (k < ne && bt.se[k] <= l[i])
         k++;
      c[i] = k < ne ? bt.so[k] : 0xffffffffu;
      if (c[i] != 0xffffffffu)
      {
         if (!count[c[i]])
            first[c[i]] = i;
         count[c[i]]++;
      }
   }
}

static u32 bt_xy0(u32 a)
{
   const volatile u32 *q = (const volatile u32 *)(0x80000000u | a);
   return (q[0] >> 24) >= 2 ? q[2] : 0;
}

static void bt_pair_one(u32 pk, u32 pp)
{
   if (bt.npairs < BT_PAIRS)
   {
      bt.pair[bt.npairs][0] = pk;
      bt.pair[bt.npairs][1] = pp;
      bt.npairs++;
   }
}

static void bt_pair_calls(const struct bt_rec *rp, const struct bt_rec *rk,
      u32 *na, u32 *la, u32 *nb, u32 *lb)
{
   u32 i, j, c, ra = 0, rb = 0;
   bt_calls(rp, *na, la, bt.ca, bt.fa, bt.na_);
   bt_calls(rk, *nb, lb, bt.cb, bt.fb, bt.nb_);
   for (c = 0; c < rk->nemit && c < rp->nemit; c++)
   {
      u32 ka = bt.na_[c], kb = bt.nb_[c], fa = bt.fa[c], fb = bt.fb[c];
      if (!ka || !kb)
         continue;
      bt.call_groups++;
      if (ka == kb)
      {
         /* packets of one call are next to each other in address order */
         for (j = 0; j < kb; j++)
         {
            bt_pair_one(lb[fb + j], la[fa + j]);
            bt.ca[fa + j] = bt.cb[fb + j] = 0xfffffffeu;
         }
         continue;
      }
      bt.sig_loose = 1;
      for (j = fb; j < fb + kb; j++)
      {
         u32 sb = bt_sig(lb[j]), xb = bt_xy0(lb[j]), best = 0xffffffffu,
             bi = 0;
         s32 bx = (s16)xb, by = (s32)xb >> 16;
         for (i = fa; i < fa + ka; i++)
         {
            u32 xa, d;
            if (bt.ca[i] != c || bt_sig(la[i]) != sb)
               continue;
            xa = bt_xy0(la[i]);
            d = (u32)(bt_abs((s16)xa - bx) + bt_abs(((s32)xa >> 16) - by));
            if (d < best)
            {
               best = d;
               bi = i;
            }
         }
         if (best <= BT_CUT_XY)
         {
            bt_pair_one(lb[j], la[bi]);
            bt.ca[bi] = 0xfffffffeu;
         }
         bt.cb[j] = 0xfffffffeu;
      }
      bt.sig_loose = 0;
      for (i = fa; i < fa + ka; i++)
         bt.ca[i] = 0xfffffffeu;
   }
   /* what no call took goes to the general alignment */
   for (i = 0; i < *na; i++)
      if (bt.ca[i] == 0xffffffffu)
         la[ra++] = la[i];
   for (j = 0; j < *nb; j++)
      if (bt.cb[j] == 0xffffffffu)
         lb[rb++] = lb[j];
   *na = ra;
   *nb = rb;
}

/* ---- a solid's faces (ice, crystals): made in another order from frame
 * to frame as it turns, so that a face paired by its place in the order
 * is put between two others and stretched across the thing ------------ */

/* A polygon's places into v (four words, a triangle's last 0); 0: not one */
static u32 bt_corners(u32 at, u32 *v)
{
   const volatile u32 *q = (const volatile u32 *)(0x80000000u | at);
   u32 len = q[0] >> 24, c = len ? q[1] >> 24 : 0, nv, step, i;
   if ((c & 0xe0) != 0x20)
      return 0;
   nv   = c & 8 ? 4 : 3;
   step = 1 + ((c & 4) != 0) + ((c & 0x10) != 0);
   if (2 + (nv - 1) * step + ((c & 4) != 0) > len)
      return 0;
   v[3] = 0;
   for (i = 0; i < nv; i++)
      v[i] = q[2 + i * step];
   return nv;
}

/* How far a's corners are from b's in all, or least, whichever is less */
static u32 bt_apart(const u32 *a, const u32 *b, u32 least)
{
   u32 i, d = 0;
   for (i = 0; i < 4 && d < least; i++)
      d += (u32)(bt_abs((s16)a[i] - (s16)b[i])
            + bt_abs(((s32)a[i] >> 16) - ((s32)b[i] >> 16)));
   return d < least ? d : least;
}

/* The most a corner moves otherwise than the first */
static u32 bt_bent(const u32 *a, const u32 *b, u32 nv)
{
   s32 x = (s16)b[0] - (s16)a[0], y = ((s32)b[0] >> 16) - ((s32)a[0] >> 16);
   u32 i, m = 0;
   for (i = 1; i < nv; i++)
   {
      u32 d = (u32)(bt_abs((s16)b[i] - (s16)a[i] - x)
            + bt_abs(((s32)b[i] >> 16) - ((s32)a[i] >> 16) - y));
      if (d > m)
         m = d;
   }
   return m;
}

/* How far the middle moves */
static u32 bt_moved(const u32 *a, const u32 *b, u32 nv)
{
   s32 x = 0, y = 0;
   u32 i;
   for (i = 0; i < nv; i++)
   {
      x += (s16)b[i] - (s16)a[i];
      y += ((s32)b[i] >> 16) - ((s32)a[i] >> 16);
   }
   return (u32)(bt_abs(x) + bt_abs(y)) / nv;
}

/* One to look at: its corners in frame k-1 and frame k, its pair (none:
 * frame k-1's that nothing of frame k's took) and k-1's packet */
static u32 bt_face(u32 n, u32 pair, u32 pp, u32 pk)
{
   u32 *a = &bt.ca[n * 4], *b = &bt.cb[n * 4], nv = bt_corners(pp, a), bent;
   if (!nv)
      return n;
   bt.ua2[n] = 0;
   bt.ub2[n] = 0;
   if (pk)
   {
      if (bt_corners(pk, b) != nv)
         return n;
      bent = bt_bent(a, b, nv) > BT_BENT;
      bt.ua2[n] = bt_apart(a, b, 0x7fffffffu);
      if (!bent && bt.ua2[n] <= BT_STILL)
         return n;
      bt.ub2[n] = bent ? BT_F_BENT : 0;
   }
   bt.ua[n] = pair;
   bt.ub[n] = bt_sig(pp);
   bt.fa[n] = pp;
   return n + 1;
}

/* Whether half the pairs of a kind or more stand where they did (smoke,
 * whose pieces change their picture and not their place) */
static u32 bt_kind_stands(u32 sig)
{
   u32 i, still = 0, n = 0;
   for (i = 0; i < bt.npairs && i < 512; i++)
   {
      const volatile u32 *a = (const volatile u32 *)(0x80000000u | bt.pair[i][1]);
      const volatile u32 *b = (const volatile u32 *)(0x80000000u | bt.pair[i][0]);
      if (bt_sig(bt.pair[i][1]) != sig)
         continue;
      n++;
      if (a[2] == b[2])
         still++;
   }
   return still * 2 >= n;
}

/* The pairs that change their shape more than BT_BENT, those that move at
 * all, and what frame k-1 has left over: two of a kind change partners
 * where that brings the corners nearer in all, until none does; one that
 * keeps its shape only for a partner that stands where it does (a row of
 * a kind moves on by its own order). One still bent far from its place, or
 * far from it where its kind stands still, is new this frame. bt.ca, bt.cb
 * and bt.fa are done with: the corners, the packets */
static void bt_pair_faces(const struct bt_rec *rp)
{
   u32 i, j, n = 0, more, pass;
   for (i = 0; i < bt.npairs && n < BT_FACES; i++)
      n = bt_face(n, i, bt.pair[i][1], bt.pair[i][0]);
   if (!n)
      return;
   /* the ones left over */
   bt_zero(bt.map[0], BT_PMAP);
   for (i = 0; i < bt.npairs; i++)
   {
      u32 o = (bt.pair[i][1] - rp->pool_lo) >> 2;
      if (o < BT_PMAP * 32)
         bt.map[0][o >> 5] |= 1u << (o & 31);
   }
   for (i = 0; i < rp->nol && n < BT_FACES; i++)
   {
      u32 o = (rp->ol[i] - rp->pool_lo) >> 2;
      if (o < BT_PMAP * 32 && !(bt.map[0][o >> 5] >> (o & 31) & 1u))
         n = bt_face(n, BT_NONE, rp->ol[i], 0);
   }
   for (pass = 0, more = n > 1; more && pass < 32; pass++)
   {
      more = 0;
      for (i = 0; i + 1 < n; i++)
      {
         if (bt.ua[i] == BT_NONE)
            break;                  /* (they are the last) */
         for (j = i + 1; j < n; j++)
         {
            u32 now, d, e = 0, k, t;
            if (bt.ub[i] != bt.ub[j])
               continue;
            now = bt.ua2[i] + bt.ua2[j];
            if (!now)
               continue;
            d = bt_apart(&bt.ca[j * 4], &bt.cb[i * 4], now);
            if (d >= now || (d > BT_STILL && !(bt.ub2[i] & BT_F_BENT)))
               continue;
            if (bt.ua[j] != BT_NONE)
            {
               e = bt_apart(&bt.ca[i * 4], &bt.cb[j * 4], now - d);
               if (d + e >= now
                     || (e > BT_STILL && !(bt.ub2[j] & BT_F_BENT)))
                  continue;
            }
            bt.ua2[i]  = d;
            bt.ua2[j]  = e;
            bt.ub2[i] |= BT_F_CHANGED;
            bt.ub2[j] |= BT_F_CHANGED;
            for (k = 0; k < 4; k++)
            {
               t = bt.ca[i * 4 + k];
               bt.ca[i * 4 + k] = bt.ca[j * 4 + k];
               bt.ca[j * 4 + k] = t;
            }
            t        = bt.fa[i];
            bt.fa[i] = bt.fa[j];
            bt.fa[j] = t;
            bt.faces++;
            more = 1;
         }
      }
   }
   for (i = 0; i < n && bt.ua[i] != BT_NONE; i++)
   {
      u32 *p = bt.pair[bt.ua[i]];
      const u32 *a = &bt.ca[i * 4], *b = &bt.cb[i * 4];
      u32 nv = bt_corners(p[0], &bt.fb[0]), off = bt_bent(a, b, nv);
      p[1] = bt.fa[i];
      if (bt.ua2[i] > BT_CUT_FACE)
      {
         u32 moved = bt_moved(a, b, nv);
         if ((off > BT_BENT && ((bt.ub2[i] & BT_F_CHANGED)
                     || (moved > 24 && off * 2 > moved)))
               || (nv == 4 && moved > 12 && bt_kind_stands(bt.ub[i])))
            p[1] = p[0];
      }
   }
}

/* ---- a picture between ---------------------------------------------- */


/* Whether frame k's draw d had frame k-1's inputs (its match p): the
 * camera, the GTE's control registers as it began, and for a model or a
 * shadow every RotMatrix call's angles and place. Then it would draw its
 * own packets again at every picture, and those stand */
static u32 bt_same(const struct bt_rec *rp, const struct bt_rec *rk,
      const struct bt_draw *p, const struct bt_draw *d)
{
   const u32 *a, *b;
   u32 i;
   if (!p || d->kind > 2 || d->hi == d->lo || p->nrot != d->nrot)
      return 0;
   for (i = 0; i < 8; i++)
      if (rp->cam[i] != rk->cam[i])
         return 0;
   a = &rp->snap[p->snap - BT_PRE_W + 2];
   b = &rk->snap[d->snap - BT_PRE_W + 2];
   for (i = 0; i < 32; i++)
      if (a[i] != b[i])
         return 0;
   if (!d->kind)
      for (i = 64; i < 64 + BT_PARTS_W + BT_LIGHT_W; i++)
         if (a[i] != b[i])
            return 0;
   a = &rp->snap[p->snap];
   b = &rk->snap[d->snap];
   for (i = 0; i < 5 * d->nrot; i++)
      if (a[i] != b[i])
         return 0;
   return 1;
}

static void bt_hand(void);

static u32 bt_between(const struct bt_rec *rpp, const struct bt_rec *rp,
      const struct bt_rec *rk, u32 f, u32 slot, u32 present, u32 klo, u32 khi)
{
   u32 b = rk->ptr, s = b == B_S0 ? B_S0 + B_SSIZE : B_S0;
   u32 nlo, nhi, i, x, y, w, h;
   const volatile s16 *disp = (const volatile s16 *)(b + B_DISP);
   const volatile s16 *clip = (const volatile s16 *)s;

   if (bt.alt)
      B_POOLP = bt.alt;
   nlo = B_POOLP;
   B_PTR = s;
   bt_gte_put(rk->gte);
   if (rp)
      bt_camera(rpp ? rpp->cam : 0, rp->cam, rk->cam, f);
   for (i = 0; i < rk->ndraws; i++)
   {
      const struct bt_draw *d = &rk->d[i];
      const struct bt_draw *p = rp ? bt_match(rp, rk, i) : 0;
      if ((d->hi == d->lo && d->kind != 0) || bt.skip[i])
      {
         /* drew nothing in the frame: nothing again (but the stage, which
          * makes the view matrix the models are drawn with, whether or not
          * it draws) */
         bt.nl[i] = bt.nh[i] = B_POOLP & 0xffffffu;
         continue;
      }
      bt.rot_rp = (u32)rp;
      bt.rot_rk = (u32)rk;
      bt.rot_rpp = (u32)rpp;
      bt.rot_pp = rpp && p ? (u32)bt_match(rpp, rk, i) : 0;
      bt.rot_p = (u32)p;
      bt.rot_d = d->kind == 1 || d->kind == 2 ? (u32)d : 0;
      bt.rot_i = 0;
      bt.rot_f = f;
      bt.nl[i] = B_POOLP & 0xffffffu;
      bt.gsp = d->sp;
      {
         if (d->kind)
            bt_look((u32 *)&rk->snap[d->snap - BT_PRE_W + 66], d->arg, 1);
         else
            bt_parts_put(p ? &rp->snap[p->snap - BT_PRE_W + 66] : 0,
                  &rk->snap[d->snap - BT_PRE_W + 66], f);
         bt_gted_put(&rk->snap[d->snap - BT_PRE_W + 34]);
         bt_gte_put(&rk->snap[d->snap - BT_PRE_W + 2]);
         GAME(bt_fns[d->kind], d->arg, 0, 0, 0);
      }
      bt.nh[i] = B_POOLP & 0xffffffu;
   }
   B_PTR = b;
   nhi = B_POOLP & 0xffffffu;
   bt.gsp = bt.wsp;
   bt_lerp_rest(f);
   if (!bt_splice(rk, s, b, nlo & 0xffffffu, nhi, klo, khi))
      return 0;

   x = (u32)disp[0];
   y = (u32)disp[1];
   /* as wide as the core's scan takes a line from VRAM (the display
    * range shows 350 of its pixels): the slot must cover the line whole */
   w = (u32)disp[2] < BT_PIC_W ? BT_PIC_W : (u32)disp[2];
   h = (u32)(clip[1] + clip[3] - disp[1]);
   if (h > (u32)disp[3])
      h = (u32)disp[3];
   if (!bt_req(PIC_SAVE, slot, x, y, w, h, 0))
   {
      bt.refused++;
      return 0;
   }
   {
   bt_drawenv(s);
   if (!B_NOCLEAR)
      bt_fill(s);
   }
   bt_dma(b + B_HEAD);
   bt_hand();
   if (!bt_req(PIC_SHOW, slot, x, y, w, h, present))
   {
      bt.show_failed++;
      return 0;
   }
   bt.slot_used |= 1u << slot;
   bt.slot_present[slot] = present;
   bt.pictures++;
   return 1;
}

/* The hands that point at a target lie over the 3D, and are not the
 * frame's: every field the callback draws them on the buffer on show
 * from a list of its own (two tables of two entries, one a field), each
 * hand as three steps under drawing environments of their own: what was
 * under the last one put back, what is under this one kept, the hand. A
 * picture covers the 3D's rows, so it has to have the hands in it: the
 * last field's, drawn from that list's packets where the environment is
 * the buffer's (as wide as the 3D, not a hand's rectangle). The list's
 * place is read from the callback's code, where it clears the table:
 * li a1, 2 / lui a0 / lw a0 (the index) / lui s1 / addiu s1 (the tables)
 * / sll a0, a0, 4. Not found: no early pictures (bt_build_frame). */
static void bt_hand_find(void)
{
   const volatile u32 *c = (const volatile u32 *)FA_B_WAIT_RET;
   u32 i;
   bt.hand_idx = 1;
   for (i = 0; i < 0x200u; i++)
      if (c[i] == 0x34050002u && (c[i + 1] >> 16) == 0x3c04u
            && (c[i + 2] >> 16) == 0x8c84u && (c[i + 3] >> 16) == 0x3c11u
            && (c[i + 4] >> 16) == 0x2631u && c[i + 5] == 0x00042100u)
      {
         bt.hand_idx = (c[i + 1] << 16) + (u32)(s32)(s16)c[i + 2];
         bt.hand_tab = (c[i + 3] << 16) + (u32)(s32)(s16)c[i + 4];
         return;
      }
}

static void bt_hand(void)
{
   u32 a, k, j, wide = 0;
   if (bt.hand_idx < 2)
      return;
   a = bt.hand_tab + (*(const volatile u32 *)bt.hand_idx & 1u) * 16u;
   for (k = 0; k < 48; k++)
   {
      u32 v = *(const volatile u32 *)a, len = v >> 24;
      const volatile u32 *w = (const volatile u32 *)(a + 4);
      if (len >= 5 && len <= 6 && (w[0] >> 24) == 0xe3u)
      {
         /* a drawing environment: the buffer's if its clip is as wide as
          * the 3D */
         u32 x0 = w[0] & 0x3ffu, x1 = w[1] & 0x3ffu;
         wide = (w[1] >> 24) == 0xe4u && x1 - x0 >= 255u;
         for (j = 0; wide && j < len; j++)
            if ((w[j] >> 24) >= 0xe1u && (w[j] >> 24) <= 0xe5u)
               GP0 = w[j];
      }
      else if (wide && len >= 3 && len <= 4 && (w[0] >> 26) == 0x19u)
      {
         /* a sprite under it: a hand */
         for (j = 0; j < len; j++)
            GP0 = w[j];
         bt.hands++;
      }
      a = 0x80000000u | (v & 0xffffffu);
      /* the list's packets are the callback's own, beside its tables */
      if (a < bt.hand_tab || a >= bt.hand_tab + 0x1000u)
         break;
   }
}

/* Frame k's own picture: its chain as built, the tables linked, drawn as
 * the callback will draw it after the flip */
static u32 bt_own(const struct bt_rec *rk, u32 slot, u32 present, u32 hold)
{
   u32 b = rk->ptr, s = b == B_S0 ? B_S0 + B_SSIZE : B_S0;
   u32 x, y, w, h;
   const volatile s16 *disp = (const volatile s16 *)(b + B_DISP);
   const volatile s16 *clip = (const volatile s16 *)s;

   x = (u32)disp[0];
   y = (u32)disp[1];
   w = (u32)disp[2] < BT_PIC_W ? BT_PIC_W : (u32)disp[2];
   h = (u32)(clip[1] + clip[3] - disp[1]);
   if (h > (u32)disp[3])
      h = (u32)disp[3];
   if (!bt_req(PIC_SAVE, slot, x, y, w, h, 0))
   {
      bt.refused++;
      return 0;
   }
   bt_drawenv(s);
   if (!B_NOCLEAR)
      bt_fill(s);
   bt_dma(b + B_HEAD);
   bt_hand();
   if (!bt_req(PIC_SHOW, slot, x, y, w, h, present | hold << 24))
   {
      bt.show_failed++;
      return 0;
   }
   bt.slot_used |= 1u << slot;
   bt.slot_present[slot] = (present + hold) & 0xffffffu;
   bt.pictures++;
   return 1;
}

/* ---- from bt_fps.S at the start of the frame's wait, in a section opened
 * with 2, on patch memory's stack */
static void bt_build_frame(void)
{
   const struct bt_rec *rk, *rp, *rpp;
   u32 r, p, np, nf, n, flip, base, j, len, klo, khi, b, ni, shift, drawn = 0;
   u32 first = 1, cut;
   s32 v = VCOUNT;

   rk = &bt.rec[bt.cur];
   rp = &bt.rec[bt.cur == 0 ? 2 : bt.cur - 1];
   rpp = &bt.rec[bt.cur == 2 ? 0 : bt.cur + 1];
   b = B_PTR;
   if (!rk->valid || rk->counter != B_COUNTER || rk->ptr != b
         || !rk->ndraws)
      return;
   bt.rec[bt.cur].pool_lo = (B_IDX ? B_POOL1 : B_POOL0) & 0xffffffu;
   bt.rec[bt.cur].pool_end = B_POOLP & 0xffffffu;
   if (!rp->valid || ((rk->counter - rp->counter) & 0xffu) != 1 || rp->ptr == b)
   {
      bt.no_prev++;
      rp = 0;
   }
   if (!rp || !rpp->valid || ((rk->counter - rpp->counter) & 0xffu) != 2)
      rpp = 0;
   r = PICTURE_PORT;
   p = r & 0xffffffu;
   np = (r >> 24) & 15u;
   nf = r >> 28;
   len = B_LEN;
   if (!np || !nf || !len)
      return;
   n = len * np / nf;
   bt.last_n = n;
   if (n < 2)
      return;
   /* the present each field begins at: the least seen while frames
    * follow each other */
   base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
   if (!FF_BASE_STANDS(bt.base_known, bt.present_base, base, np, nf)
         || (u32)(v - (s32)bt.last_vcount) > 16u)
      bt.present_base = base;
   bt.base_known = FF_RATE(np, nf);
   bt.last_vcount = (u32)v;
   /* the wait's VSync(L) returns at field max(last + L, now + 1); the
    * flip is seen at the field after it */
   {
      s32 until = *(volatile s32 *)FA_VSYNC_LAST + (s32)len;
      if (until - v < 1)
         until = v + 1;
      flip = (bt.present_base + FF_PRESENT_AT(until + 1, np, nf)) & 0xffffffu;
   }
   ni = (flip - bt.last_flip) & 0xffffffu;
   bt.last_flip = flip;
   /* the game's lane still drawing (the vertical blank callback can start
    * its menu list after the wait's DrawSync): no pictures this frame,
    * nothing of free work can wait for it */
   if ((D2_CHCR & 0x01000000u) || !(GPUSTAT & 0x04000000u))
   {
      bt.gpu_busy++;
      return;
   }
   /* Early (README 5.5): frame k-1 is on show from the flip before (its
    * own picture, or the game's at this flip), so the pictures between
    * it and frame k are for the ni - 1 presents from the flip before to
    * this one, and frame k's own for the flip, held over the presents of
    * its fields. Where the frame is built too late for the first of
    * them, all are as many presents later as that takes from then on,
    * evenly (the battle's frame is long in the building: a field and
    * more of its four) */
   if (!bt.hand_idx)
      bt_hand_find();
   if (!rp)
      bt.less = bt.fit = 0;
   if (!rp || ni < 2 || ni > 15 || bt.hand_idx < 2)
      ni = n;
   {
      u32 gone = (p - (flip + 1 - ni)) & 0xffffffu;
      if (gone >= 0x800000u)
         gone = 0;
      if (gone > bt.less)
         bt.less = gone;
      if (bt.less > ni - 1)
         bt.less = ni - 1;
      /* and a present sooner again after BT_FIT frames in a row that
       * needed less than that: this frame's first picture between,
       * whose present the frame before's own picture has, is left out */
      if (gone < bt.less)
         bt.fit++;
      else
         bt.fit = 0;
      if (bt.fit >= BT_FIT)
      {
         bt.less--;
         bt.fit = 0;
         first  = 2;
         bt.sooner++;
      }
   }
   shift = ni - bt.less;
   /* the hands' list not found (bt_hand_find): the pictures between
    * after the flip, as before early, and the game's own at it */
   if (bt.hand_idx < 2)
      shift = 0;
   bt.gsp = bt.wsp;
   bt_estate_keep();
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   /* frame k's own picture first: without it the game shows frame k-1
    * at the flip, and no picture between may have gone before that */
   cut = rp && bt_cut(rp->cam, rk->cam);
   if (bt.hand_idx >= 2)
   {
      s32 slot = bt_slot(p);
      u32 ok = 0;
      j = ni;
      /* a cut has nothing between: the new view is on show for the
       * presents of the pictures between too, as long as the game has it
       * (a flash of one frame) */
      if (cut)
         for (j = first; j < ni && ((flip + j - shift - p) & 0xffffffu)
               >= 0x800000u; j++)
            ;
      if (slot >= 0)
      {
         u32 hold = n - 1 + ni - j;
         bt_link();
         ok = bt_own(rk, (u32)slot, (flip + j - shift) & 0xffffffu,
               hold > 15 ? 15 : hold);
      }
      else
         bt.no_slot++;
      BT_RESTORE();
      GPU_QUEUE_OUT = GPU_QUEUE_IN;
      bt.gsp = bt.wsp;
      if (!ok)
      {
         bt.own_failed++;
         goto out;
      }
   }
   if (!rp)
      goto out;

   klo = (B_IDX ? B_POOL1 : B_POOL0) & 0xffffffu;
   khi = B_POOLP & 0xffffffu;
   {
      /* room for the draws again past the frame's packets */
      u32 need = 0, i;
      for (i = 0; i < rk->ndraws; i++)
         need += rk->d[i].hi - rk->d[i].lo;
      bt.alt = 0;
      if (khi + need + need / 4 + 0x400u > klo + B_POOLSZ)
      {
         /* past the frame's packets there is not room: the pictures'
          * packets go to patch memory the field's stacks take while the
          * field runs (BT_ALT), which no battle reads */
         if (need + need / 4 + 0x400u > BT_ALT_END - BT_ALT)
         {
            bt.no_room++;
            goto out;
         }
         bt.alt = BT_ALT;
         bt.alts++;
      }
   }
   if (cut)
   {
      bt.cuts++;
      goto out;
   }
   bt.builds++;
   {
      u32 i;
      for (i = 0; i < rk->ndraws; i++)
      {
         bt.skip[i] = bt_same(rp, rk, bt_match(rp, rk, i), &rk->d[i]);
         if (bt.skip[i])
            bt.skipped++;
         else
            bt.redrawn++;
      }
   }
   bt_ranges(rk);
   bt_link();
   bt_unlink(b + B_HEAD);
   /* frame k's other packets (no draw's), its tables linked, in pool
    * order and, outside the pools, in the chain's: kept for the next
    * frame, which pairs its own with them (by then the game has cleared
    * these tables; the packets stand until this pool's next frame) */
   {
      struct bt_rec *w = &bt.rec[bt.cur];
      u32 i, nb;
      bt_ranges_of(rk, &bt.krm_n, bt.krm_lo, bt.krm_hi, 0);
      bt_mark(b + B_HEAD, w->pool_lo, w->pool_end, bt.map[1], bt.krm_n,
            bt.krm_lo, bt.krm_hi, bt.out[1], &bt.nout[1]);
      nb = bt_order(bt.map[1], w->pool_lo, bt.list[1]);
      w->nol = nb < BT_OL ? nb : BT_OL;
      for (i = 0; i < w->nol; i++)
         w->ol[i] = bt.list[1][i];
      w->noo = bt.nout[1] < BT_OO ? bt.nout[1] : BT_OO;
      for (i = 0; i < w->noo; i++)
         w->oo[i] = bt.out[1][i];
      bt.nb_kept = nb;
   }
   bt.npairs = 0;
   bt.nnew = 0;
   bt.unpaired_k = bt.unpaired_p = 0;
   if (rp->pool_end > rp->pool_lo && rp->pool_lo != klo)
   {
      u32 na, nb = bt.nb_kept, i;
      na = rp->nol;
      for (i = 0; i < na; i++)
         bt.list[0][i] = rp->ol[i];
      bt.nout[0] = rp->noo;
      for (i = 0; i < rp->noo; i++)
         bt.out[0][i] = rp->oo[i];
      bt.npairs = 0;
      if (rk->nemit && rp->nemit)
         bt_pair_calls(rp, rk, &na, bt.list[0], &nb, bt.list[1]);
      bt_pair2(na, bt.list[0], nb, bt.list[1]);
      /* and those outside the pools (effects' own buffers), in the
       * chain's order */
      bt_pair2(bt.nout[0], bt.out[0], bt.nout[1], bt.out[1]);
      bt_pair_faces(rp);
   }
   bt_clear(b == B_S0 ? B_S0 + B_SSIZE : B_S0);
   for (j = first; j < ni; j++)
   {
      s32 slot;
      u32 f, at = (flip + j - shift) & 0xffffffu;
      if (((at - p) & 0xffffffu) >= 0x800000u)
      {
         bt.late++;
         continue;
      }
      slot = bt_slot(p);
      if (slot < 0)
      {
         bt.no_slot++;
         break;
      }
      if (drawn)
      {
         BT_RESTORE();
         GPU_QUEUE_OUT = GPU_QUEUE_IN;
         bt.gsp = bt.wsp;
         bt_link();
         bt_relink();
         bt_clear(b == B_S0 ? B_S0 + B_SSIZE : B_S0);
      }
      drawn = 1;
      f = bt.test_frac ? bt.test_frac : (j << 12) / ni;
      if (!bt_between(rpp, rp, rk, f, (u32)slot, at, klo, khi))
         break;
   }
out:
   bt_estate_put();
}

void bt_build(void)
{
   bt_init();
   bt.in_build = 1;
   bt_build_frame();
   bt.in_build = 0;
}
