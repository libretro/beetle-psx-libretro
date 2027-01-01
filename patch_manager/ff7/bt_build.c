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
#include "ff_magic.h"

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#include "bt_way.h"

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
/* The world map's work area past the models' faces (bt_face_at): frame
 * k-1's struct as linked, where it is still to be drawn, and the faces
 * only frame k-1 shows (bt_lerp_models) */
#define BT_BEFORE    0x80858040u
#define BT_RAIN      0x8087c000u   /* two frames' drops (bt_rain) */
#define BT_GONE      0x8085c140u
#define BT_GONE_END  0x80860000u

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
#define BT_SNAP      11000u
#define BT_LOOK_W    82u   /* to the end of its parts' addresses */
#define BT_STATE_W   16u
#define BT_PRE_W     (66u + BT_LOOK_W + BT_STATE_W + 5u)   /* a draw's words
                            * before its RotMatrix records */
#define BT_ACTORS    10u
#define BT_PARTS     10u   /* a stage's parts: in the place of a look */
#define BT_PARTS_W   (BT_PARTS * 4u)
#define BT_LIGHT_W   2u    /* a stage's light: its colour, then how much */
#define BT_SHAKES_W  2u
#define BT_RAND_W    4u    /* the game's random numbers: a stage's rain */
#define BT_CUT_TURN  512   /* a part turned further, or moved further: the */
#define BT_CUT_PASS  2048  /* new place (it went back to its start) */
#define BT_WAYS      800u
#define BT_EDITS     6144u
#define BT_PAIRS     4096u
#define BT_EMITS     256u
#define BT_OUT       1024u
#define BT_OL        2048u   /* a frame's other packets kept for the next */
#define BT_OO        512u
#define BT_PMAP      (B_POOLSZ / 4 / 32)
#define BT_ENTRIES   4129u   /* the entries of the frame's seven tables */
#define BT_TOUCH     1024u   /* entries a picture's packets may go into */
#define BT_CUT_XY    96
/* The faces of two frames' models. In the work areas of the field, the
 * world map and the minigames, none of which runs while a battle does;
 * each area's mark is put to 0, so that its owner begins it anew. Four
 * words a face: its packet's word in RAM (0: not drawn, 1: past the GTE's
 * range) and from bit 19 its entry in the call's table; the first three
 * corners, x and y of 11 bits as the GTE has them; and from bit 22 of
 * those three the fourth's */
#define BT_MARK_FIELD ((volatile u32 *)0x80810024u)
#define BT_MARK_WORLD ((volatile u32 *)0x80850000u)
#define BT_MARK_GAMES ((volatile u32 *)0x8086c000u)
#define BT_FACE_NEAR 4080u   /* a side's first (0x80810100, 0x8086c040) */
#define BT_FACE_MAX  5104u   /* the others from 0x80850040 */
#define BT_CUT_MODEL 400u    /* a corner moved further: not the same thing */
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
#define BT_CUT_ROT   1024          /* a camera element turned further */
#define BT_CUT_SPIN  2100          /* and one turning on (some 30 degrees) */
#define BT_TURN      7560          /* a turn's three diagonal elements at
                                    * 65 degrees: no further (bt_turned) */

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
   /* and, where its faces are known (em_n not 0): the first packet, the
    * model, its flags and its faces at bt_face_at(fside) */
   u32 em_lo[BT_EMITS], em_model[BT_EMITS], em_flags[BT_EMITS];
   u32 em_table[BT_EMITS];
   u16 em_first[BT_EMITS], em_n[BT_EMITS];
   u32 fside, nfaces;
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
   u32 krm_n, krm_lo[BT_DRAWS + BT_EMITS], krm_hi[BT_DRAWS + BT_EMITS];
   u32 gpu_busy, dma_stuck, in_build, pending, pending_kind;
   u32 rot_rp, rot_rk, rot_p, rot_d;  /* the actor draw being redrawn */
   u32 rot_rpp, rot_pp;               /* and frame k-2's, or 0 */
   u32 rot_i, rot_f, rot_cut;
   u32 own_slot, own_at;              /* the last frame's own picture */
   /* the frames' other packets, paired in the order they were made */
   u32 npairs, unpaired_k, unpaired_p, sig_loose, nb_kept;
   u32 pair[BT_PAIRS][2];           /* frame k's packet, frame k-1's */
   u32 map[2][BT_PMAP];             /* chain members of each pool */
   union bt_work
   {
      u32 list[2][BT_PAIRS];      /* while they are paired */
      struct bt_way way[BT_WAYS]; /* then the ways of its bones (bt_ways) */
   } work;
   u32 nout[2], out[2][BT_OUT];      /* packets outside the pools */
   u32 ua[BT_OUT], ub[BT_OUT], ua2[BT_OUT], ub2[BT_OUT];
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
   u32 emit[6];        /* the parts call begun (bt_emit), [0] 0: none */
   u32 em_p[BT_EMITS]; /* frame k's calls': frame k-1's of the same thing */
   u32 gone;           /* faces only frame k-1 shows, drawn */
   /* the callback's list of the hands over the 3D (bt_hand_find): the
    * word of its index, its two tables; 0 not looked for, 1 not found */
   u32 hand_idx, hand_tab, hands;
   u32 shown;          /* the callback's word of the last struct drawn */
   u32 before;         /* frame k-1's list goes into every picture first */
   u32 befores;
   struct bt_rec rec[3];   /* frames k-2, k-1 and k (rec[cur]) */
   /* PATCH_MANAGER_CHAIN_PORT's request and the draws' bounds bt_splice
    * gives it */
   u32 creq[20];
   u32 kb[BT_DRAWS];
   u32 turned;         /* frame k's view is a fast turn on (bt_turned) */
   u32 fast;           /* or any past BT_CUT_ROT: what is on the picture goes
                        * so many powers of two further */
   /* bt_ways: each draw's first way, or BT_NONE: no room, found again for
    * every picture; whether its pose is cut; rot_d's */
   u32 nways, way_of[BT_DRAWS], way_cut[BT_DRAWS], rot_way;
   /* The pictures between left for the presents of the wait (bt_later):
    * the next one and where they end, what bt_build_frame had for them,
    * the present the wait is over by, the library's word of its last wait
    * as this one began, and the frame's counter */
   u32 lt_j, lt_ni, lt_at, lt_klo, lt_khi, lt_prev, lt_end, lt_last, lt_count;
   u32 lt_lost;        /* pictures the wait was over before */
};

extern struct bt_state bt;
/* the state and the stack below 0x808ff000 (bt_fps.ld) keep to the
 * battle's patch memory: 0x8088b200 .. 0x80900000 */
typedef char bt_state_fits[sizeof(struct bt_state) <= 0x808f9000u - 0x8088b200u
   ? 1 : -1];

u32 bt_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
#define GAME(f_, a0, a1, a2, a3) \
   (bt.fn = (f_), bt_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))

/* (the code has its memory's end to keep to: bt_fps.ld) */
#define BT_ONCE __attribute__((noinline))
/* and what runs once a frame, with no loop to speak of */
#define BT_SMALL __attribute__((noinline, \
      optimize("Os", "no-tree-loop-distribute-patterns")))

static void bt_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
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
extern volatile u32 bt_face_on;   /* bt_fps.S, bt_emit0 */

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

/* The rotation at a frame's draw p that is number i of another's and of the
 * same struct at: a marker over the actor that comes on or goes is one more
 * or one less before the bones. 0: none */
static const u32 *bt_rot_of(const struct bt_rec *r, const struct bt_draw *p,
      u32 i, u32 at)
{
   const u32 *a = &r->snap[p->snap];
   if (i < p->nrot && a[5 * i] == at)
      return a + 5 * i;
   if (i && i - 1 < p->nrot && a[5 * (i - 1)] == at)
      return a + 5 * (i - 1);
   if (i + 1 < p->nrot && a[5 * (i + 1)] == at)
      return a + 5 * (i + 1);
   return 0;
}

/* Whether an actor changes its pose for another written another way: two or
 * more of its rotations near half a turn at once (one that turns the figure
 * and one that turns it back). Which way each goes is not known then, and
 * the wrong way for one turns the figure right round. And the ways of its
 * bones, for every picture of the frame */
static u32 bt_ways(const struct bt_rec *rpp, const struct bt_rec *rp,
      const struct bt_rec *rk, u32 k)
{
   const struct bt_draw *d = &rk->d[k], *p = bt_match(rp, rk, k),
         *q = rpp ? bt_match(rpp, rk, k) : 0;
   const u32 keep = bt.nways + d->nrot <= BT_WAYS;
   u32 i, n = 0;
   struct bt_way *w = &bt.work.way[bt.nways], one;
   bt.way_of[k] = keep ? bt.nways : BT_NONE;
   if (keep)
      bt.nways += d->nrot;
   for (i = 0; i < d->nrot; i++)
   {
      const u32 *b = &rk->snap[d->snap + 5 * i];
      const u32 *a = p ? bt_rot_of(rp, p, i, b[0]) : 0;
      if (a)
         n += bt_way_make(keep ? &w[i] : &one,
               q ? bt_rot_of(rpp, q, i, b[0]) : 0, a, b);
      else if (keep)
         w[i].move = 0;    /* nothing before it: as the frame's own draw had
                            * it (the marker is turned on by every draw) */
   }
   return n > 1;
}

/* An actor's RotMatrix (bt_fps.S hooks 5 and 6: the root's and each
 * bone's, inside the actor's draw, after its animation has set them). While
 * a picture is drawn: the bone's angles and place (+0x20 .. +0x2f of its
 * struct, at) put between frame k-1's and frame k's */
void bt_rot_put(u32 angles, u32 at)
{
   const struct bt_rec *rp = (const struct bt_rec *)bt.rot_rp;
   const struct bt_rec *rk = (const struct bt_rec *)bt.rot_rk;
   const struct bt_draw *p = (const struct bt_draw *)bt.rot_p;
   const struct bt_draw *d = (const struct bt_draw *)bt.rot_d;
   u32 i = bt.rot_i++;
   const u32 *a, *b;
   const struct bt_way *w;
   struct bt_way one;
   (void)angles;
   if (!d || i >= d->nrot)
      return;
   b = &rk->snap[d->snap + 5 * i];
   if (b[0] != at)
      return;
   w = &bt.work.way[bt.rot_way + i];
   if (bt.rot_way == BT_NONE)
   {
      const struct bt_rec  *rz = (const struct bt_rec *)bt.rot_rpp;
      const struct bt_draw *q  = (const struct bt_draw *)bt.rot_pp;
      w = &one;
      a = p ? bt_rot_of(rp, p, i, b[0]) : 0;
      one.move = 0;
      if (a)
         bt_way_make(&one, rz && q ? bt_rot_of(rz, q, i, b[0]) : 0, a, b);
   }
   bt_way_put((volatile u32 *)(at + 0x20u), w, b, bt.rot_f,
         bt.rot_cut ? w->move & ~BT_WAY_TURNS : w->move);
}

/* And as the build draws, kept in the frame's record */
void bt_rot_keep(void)
{
   const volatile u32 *o = (const volatile u32 *)(bt_regs2[5] + 0x20u);
   bt_init();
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

/* What the marker over an actor hangs on. The menu steps it, a field at a
 * time and not with the 3D's frame */
#define B_MARK_AT(i) ((volatile u8 *)((i) == 0 ? FA_B_WINDOWS + 0x01u \
      : (i) == 1 ? FA_B_WINDOWS + 0x13u : (i) == 2 ? FA_B_TURN : FA_B_TARGET))

#define B_ICONS      (*(volatile u16 *)FA_B_ICONS)
#define B_COUNTS(n)  (*(volatile u16 *)(FA_B_COUNTS + (n) * 16u + 2u))
#define B_COUNTED(n) (*(volatile u32 *)(FA_B_COUNTS + (n) * 16u + 12u))
/* what he holds, drawn with his shadow: its model (0), and (14) how many it
 * is of and the flags of each */
#define B_HELD(n, w) (*(volatile u32 *)(FA_B_HELD + (n) * 64u + (w) * 4u))

/* Actor n's look and state and the marker's into k, or from there */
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
   k += BT_LOOK_W + BT_STATE_W;
   if (!put)
      *k = 0;
   for (i = 0; i < 4; i++)
      if (put)
         *B_MARK_AT(i) = (u8)(*k >> i * 8);
      else
         *k |= (u32)*B_MARK_AT(i) << i * 8;
   /* and the count that turns the signs over the actors' pages, the counts
    * down over him, which go on by the time and not by the draw, and what
    * he holds */
   if (put)
   {
      B_ICONS      = (u16)k[1];
      B_COUNTS(n)  = (u16)(k[1] >> 16);
      B_COUNTED(n) = k[2];
      B_HELD(n, 0)  = k[3];
      B_HELD(n, 14) = k[4];
   }
   else
   {
      k[1] = B_ICONS | (u32)B_COUNTS(n) << 16;
      k[2] = B_COUNTED(n);
      k[3] = B_HELD(n, 0);
      k[4] = B_HELD(n, 14);
   }
}

/* The state of the game's random numbers, in its small data: how many were
 * asked for, eight places in the table and which of them is next */
#define B_RAND(i) (*(volatile u32 *)(FA_GP + ((i) ? 0xc8u + (i) * 4 : 8u)))

/* The stage's parts (a wheel's turn, the walls that pass a lift, a train's
 * shaking) are a step on each time it is drawn, and its light is stepped
 * after: their angles and places, the light and the shaking's counts, as
 * its draw is called, into k; and the bits by which it leaves some of
 * itself out, or all: an effect that hides it can end before the wait */
#define B_PART(n) ((volatile u32 *)(FA_B_PARTS + (n) * 0x34u))
#define B_SHAKES  ((volatile u32 *)FA_B_SHAKES)
#define B_LIGHT   ((volatile u32 *)FA_B_LIGHT)
#define B_HIDDEN  (*(volatile u8 *)FA_B_HIDDEN)

static u32 bt_rgb(u32 a, u32 b, u32 f);

/* One stage has rain: 256 drops, of which each draw of the stage lets every
 * one fall a step on, or splash, or begin again somewhere above. Their
 * heights (+0x2a of 52 bytes) and splashes (two bytes, past them all) as a
 * frame's stage draw is called, into its side's, or there for a picture f of
 * the way from the other frame's */
#define B_RAINS     (*(volatile u16 *)FA_B_STAGE == 0x3a)
#define B_FALL(i)   (*(volatile s16 *)(FA_B_RAIN + (i) * 52u + 0x2a))
#define B_SPLASH(i) (((volatile u16 *)(FA_B_RAIN + 14336u))[i])

static void bt_rain(u32 side, u32 put, u32 a, u32 f)
{
   u32 *k = (u32 *)(BT_RAIN + side * 0x400u);
   const u32 *o = (const u32 *)(BT_RAIN + (side ^ 1) * 0x400u);
   u32 i;
   if (!B_RAINS)
      return;
   for (i = 0; i < 256; i++)
      if (!put)
         k[i] = (u32)B_SPLASH(i) << 16 | (u16)B_FALL(i);
      else
      {
         s32 v = (s16)k[i], d = v - (s16)o[i];
         if (a && !((k[i] | o[i]) & 0xff0000u) && d > 0 && d < 1000)
            v = v - d + bt_lerp(0, d, f);
         B_FALL(i)   = (s16)v;
         B_SPLASH(i) = (u16)(k[i] >> 16);
      }
}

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
   for (i = 0; i < BT_RAND_W; i++)
      *k++ = B_RAND(i);
   *k = B_HIDDEN;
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
   for (i = 0; i < BT_RAND_W; i++)
      B_RAND(i) = b[BT_LIGHT_W + BT_SHAKES_W + i];
   B_HIDDEN = (u8)b[BT_LIGHT_W + BT_SHAKES_W + BT_RAND_W];
}

void bt_pre(u32 n)
{
   struct bt_rec *r;
   struct bt_draw *d;
   u32 c = B_COUNTER, kind, a0 = bt_regs2[4];

   bt_init();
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
      r->fside ^= 1;
      if (bt.rec[bt.cur ? bt.cur - 1 : 2].fside == r->fside)
         r->fside ^= 1;
      r->nfaces = 0;
      *BT_MARK_FIELD = 0;
      *BT_MARK_WORLD = 0;
      *BT_MARK_GAMES = 0;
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
      {
         bt_parts_keep(k + 66);
         bt_rain(r->fside, 0, 0, 0);
      }
      r->nsnap += BT_PRE_W;
   }
   d->snap = r->nsnap;
   bt.pending = 1;
   bt.pending_kind = kind;
}

/* In the parts draw, where a model's faces begin, of a call of an
 * effect's: what bt_faces needs of it */
void bt_emit(void)
{
   bt.emit[0] = 0;
   if (bt.magic != BT_MAGIC || bt.in_build || bt.pending)
      return;
   bt.emit[0] = 1;
   bt.emit[1] = bt_regs2[4];     /* a0: the faces */
   bt.emit[2] = bt_regs2[21];    /* s5: the corners' base */
   bt.emit[3] = bt_regs2[16];    /* s0: flags */
   bt.emit[4] = bt_regs2[7];     /* a3: where the packets go */
   bt.emit[5] = bt_regs2[5];     /* a1: the table they go into */
}

static u32 *bt_face_at(u32 side, u32 i)
{
   if (i < BT_FACE_NEAR)
      return (u32 *)((side ? 0x8086c040u : 0x80810100u) + i * 16);
   return (u32 *)(0x80850040u + side * 0x4000u + (i - BT_FACE_NEAR) * 16);
}

struct bt_seen
{
   u32 pk;        /* 0: not drawn, 1: past the GTE's range */
   u32 entry;
   u32 xy[4];
};

#define BT_XY11(w) (((u32)((s32)((w) << 10) >> 21) << 16) \
      | ((u32)((s32)((w) << 21) >> 21) & 0xffffu))
#define BT_11XY(w) (((w) & 0x7ffu) | ((w) >> 5 & 0x3ff800u))

static void bt_seen_get(struct bt_seen *b, u32 side, u32 i)
{
   const u32 *f = bt_face_at(side, i);
   u32 w = f[1] >> 22 | (f[2] >> 22) << 10 | (f[3] >> 22) << 20;
   b->pk    = f[0] & 0x7ffffu;
   if (b->pk > 1)
      b->pk <<= 2;
   b->entry = f[0] >> 19;
   b->xy[0] = BT_XY11(f[1]);
   b->xy[1] = BT_XY11(f[2]);
   b->xy[2] = BT_XY11(f[3]);
   b->xy[3] = BT_XY11(w);
}

#define LWC2(n, p) __asm__ volatile ("lwc2 $" #n ", 0(%0)" : : "r"(p))
#define BT_VERTEX(n, m, p) LWC2(n, p); LWC2(m, (p) + 4)

/* At its return, end where its packets end: every face of the model, in
 * the model's order, turned as the draw did (the GTE's matrix stands), and
 * which packet is whose: the draw makes them in this order, leaving out
 * those it does not show. 0: they are not what was drawn */
static u32 bt_faces(struct bt_rec *r, u32 n, u32 end)
{
   static const u8 size[4] = { 16, 20, 20, 24 }, words[4] = { 32, 40, 28, 36 };
   u32 q = bt.emit[1], base = bt.emit[2], pk = bt.emit[4], s, k, i;
   u32 first = r->nfaces;
   if ((end - pk) > 0x20000u || (pk & 0x1fffffffu) >= 0x200000u)
      return 0;
   for (s = 0; s < 4; s++)
   {
      s32 count = s & 1 ? *(const volatile s32 *)q : *(const volatile s16 *)q;
      q += 4;
      for (k = 0; (s32)k < count; k++, q += size[s])
      {
         const volatile s16 *v = (const volatile s16 *)q;
         u32 *f, flag, e, x[4], a = base + (u32)(s32)v[0], b = base + (u32)(s32)v[1],
             c = base + (u32)(s32)v[2];
         if (r->nfaces >= BT_FACE_MAX)
         {
            r->nfaces = first;
            return 0;
         }
         f = bt_face_at(r->fside, r->nfaces);
         r->nfaces++;
         BT_VERTEX(0, 1, a);
         BT_VERTEX(2, 3, b);
         BT_VERTEX(4, 5, c);
         __asm__ volatile ("nop\n\tnop\n\t.word 0x4a280030\n\tnop\n\tnop");
         __asm__ volatile ("cfc2 %0, $31\n\tnop" : "=r"(flag));
         MFC2(12, x[0]);
         MFC2(13, x[1]);
         MFC2(14, x[2]);
         x[3] = 0;
         if (s & 1)
         {
            a = base + (u32)(s32)v[3];
            BT_VERTEX(0, 1, a);
            __asm__ volatile ("nop\n\tnop\n\t.word 0x4a180001\n\tnop\n\tnop");
            __asm__ volatile ("cfc2 %0, $31\n\tnop" : "=r"(i));
            flag |= i;
            MFC2(14, x[3]);
            __asm__ volatile (".word 0x4b68002e\n\tnop\n\tnop");
         }
         else
            __asm__ volatile (".word 0x4b58002d\n\tnop\n\tnop");
         MFC2(7, i);
         e    = (u32)((s32)i >> (bt_regs2[6] & 31));
         /* (its entry also where the game draws none: bt_lerp_models has
          * the frame before's there) */
         f[0] = (flag & 0x60000u) || e > 0x1fffu ? 1 : e << 19;
         if (pk < end)
         {
            const volatile u32 *p = (const volatile u32 *)pk;
            if (p[2] == x[0] && p[4] == x[1] && p[6] == x[2]
                  && (!(s & 1) || p[8] == x[3]) && p[0] >> 24 == (words[s] >> 2) - 1u)
            {
               f[0] = (pk & 0x1ffffcu) >> 2 | (e & 0x1fffu) << 19;
               pk  += words[s];
            }
         }
         a    = BT_11XY(x[3]);
         f[1] = BT_11XY(x[0]) | a << 22;
         f[2] = BT_11XY(x[1]) | (a >> 10) << 22;
         f[3] = BT_11XY(x[2]) | (a >> 20) << 22;
      }
   }
   if (pk != end)
   {
      r->nfaces = first;
      return 0;
   }
   r->em_lo[n]    = bt.emit[4] & 0xffffffu;
   r->em_model[n] = base;
   r->em_flags[n] = bt.emit[3];
   r->em_table[n] = bt.emit[5];
   r->em_first[n] = (u16)first;
   r->em_n[n]     = (u16)(r->nfaces - first);
   return r->nfaces - first;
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
      {
         r->em_n[r->nemit] = 0;
         if (bt.emit[0] && bt_regs2[7] > bt.emit[4])
         {
            u32 g[32];
            bt_gted_keep(g);
            bt_faces(r, r->nemit, bt_regs2[7]);
            bt_gted_put(g);
         }
         r->emit_end[r->nemit++] = bt_regs2[2] & 0xffffffu;
      }
      bt.emit[0] = 0;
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
   /* the one gone by longest: the newest may be on show still */
   u32 s;
   s32 best = -1, least = 0;
   for (s = 0; s < BT_SLOTS; s++)
   {
      s32 d = (s32)((bt.slot_present[s] - now) << 8);
      if (!(bt.slot_used & (1u << s)))
         return (s32)s;
      if (d < least)
      {
         least = d;
         best  = (s32)s;
      }
   }
   return best;
}

/* ---- the GPU's drawing settings, put back as they were -------------- */

static BT_ONCE void bt_estate_keep(void)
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

static BT_ONCE void bt_estate_put(void)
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
#define BT_CHAIN_DROP  3u
#define BT_CHAIN_MARK  4u
#define BT_CHAIN_HEADS 5u
#define BT_CHAIN_CLEAR 6u
#define BT_CHAIN_SPLICE 7u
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

/* The ranges and those of the calls whose faces are known */
static void bt_ranges_add(const struct bt_rec *r, u32 *n, u32 *rl, u32 *rh)
{
   u32 c, j, m = *n, i, o = 0;
   for (c = 0; c < r->nemit; c++)
   {
      u32 lo = r->em_lo[c], hi = r->emit_end[c];
      if (!r->em_n[c] || hi <= lo)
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
   for (i = 0; i < m; i++)
      if (o && rh[o - 1] >= rl[i])
      {
         if (rh[i] > rh[o - 1])
            rh[o - 1] = rh[i];
      }
      else
      {
         rl[o] = rl[i];
         rh[o] = rh[i];
         o++;
      }
   *n = o;
}

/* The tables linked as the callback links them after the flip */
static BT_ONCE void bt_link(void)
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

static BT_ONCE void bt_relink(void)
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
static BT_ONCE void bt_clear(u32 s)
{
   u32 t;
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
      CREQ[0] = BT_CHAIN_CLEAR;
      CREQ[1] = lo;
      CREQ[2] = n;
      CREQ[3] = rev;
      bt_chain();
   }
}

/* The pictures' new packets, nlo..nhi: the entries of the scratch
 * struct s they went into are those whose head is one of them (its
 * tables were cleared for the draws), and each of those is put into the
 * frame's struct b at the place of the draw that made them: past the
 * packets made later than the draw (the pool's beyond its own, and those
 * outside the pool: effects' own buffers), up to the entry's end (a table
 * of the struct). Frame k's chain is the same for every picture (put back
 * between them): the first place in an entry is found once. 0 if there are
 * more such entries than the list holds (then nothing is spliced) */
static u32 bt_splice(const struct bt_rec *rk, u32 s, u32 b, u32 nlo, u32 nhi,
      u32 klo, u32 khi)
{
   u32 i;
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
   if (!CREQ[8])
   {
      bt.walk_fail++;
      return 0;
   }
   for (i = 0; i < rk->ndraws; i++)
      bt.kb[i] = rk->d[i].hi & 0xffffffu;
   CREQ[0] = BT_CHAIN_SPLICE;
   CREQ[1] = (u32)bt.touch;
   CREQ[2] = CREQ[7];
   CREQ[3] = (u32)bt.tabs;
   CREQ[4] = 7;
   CREQ[5] = b - s;
   CREQ[6] = nlo;
   CREQ[7] = nhi;
   CREQ[8] = b;
   CREQ[9] = B_SSIZE;
   CREQ[10] = klo;
   CREQ[11] = khi;
   CREQ[12] = (u32)bt.nl;
   CREQ[13] = (u32)bt.kb;
   CREQ[14] = rk->ndraws;
   CREQ[15] = (u32)bt.sc_build;
   CREQ[16] = (u32)bt.sc_key;
   CREQ[17] = (u32)bt.sc_cur;
   CREQ[18] = bt.builds;
   bt_chain();
   return 1;
}

/* ---- the inputs between two frames ---------------------------------- */

/* The camera's matrix (3x3 of s16 in 5 words) and place (3 words) */
/* Whether the camera cut from frame k-1's to frame k's: moved or turned
 * further than the game moves it from frame to frame */
static u32 bt_cut_from(const u32 *a, const u32 *b, s32 rot)
{
   u32 i;
   for (i = 5; i < 8; i++)
      if (bt_abs((s32)b[i] - (s32)a[i]) > BT_CUT_CAM)
         return 1;
   for (i = 0; i < 5; i++)
   {
      s32 al = (s16)a[i], bl = (s16)b[i], ah = (s32)a[i] >> 16,
          bh = (s32)b[i] >> 16;
      if (bt_abs(bl - al) > rot || bt_abs(bh - ah) > rot)
         return 1;
   }
   return 0;
}

/* Whether the camera turns from a to b as it did from z to a, or about as
 * much: each element's step the last one's to within BT_CUT_ROT */
static u32 bt_turns_on(const u32 *z, const u32 *a, const u32 *b)
{
   u32 i;
   for (i = 0; i < 5; i++)
   {
      s32 l = (s16)b[i] - 2 * (s16)a[i] + (s16)z[i];
      s32 h = ((s32)b[i] >> 16) - 2 * ((s32)a[i] >> 16) + ((s32)z[i] >> 16);
      if (bt_abs(l) > BT_CUT_ROT || (i < 4 && bt_abs(h) > BT_CUT_ROT))
         return 0;
   }
   return 1;
}

/* The camera's nine elements, and where it stands (its place is where the
 * world's middle is, seen from it) */
static void bt_cam_get(const u32 *c, s32 *m, s32 *at)
{
   const s16 *e = (const s16 *)c;
   u32 i;
   for (i = 0; i < 9; i++)
      m[i] = e[i];
   for (i = 0; i < 3; i++)
      at[i] = -((m[i] * (s32)c[5] + m[i + 3] * (s32)c[6]
               + m[i + 6] * (s32)c[7]) >> 12);
}

/* The turn from a's view to b's: twice the sine about each axis, in
 * 1024ths, and the sum of its diagonal */
static s32 bt_axis(const s32 *a, const s32 *b, s32 *v)
{
   s32 q[3][3];
   u32 i, j;
   for (i = 0; i < 3; i++)
      for (j = 0; j < 3; j++)
         q[i][j] = (b[i * 3] * a[j * 3] + b[i * 3 + 1] * a[j * 3 + 1]
               + b[i * 3 + 2] * a[j * 3 + 2]) >> 12;
   v[0] = (q[2][1] - q[1][2]) >> 2;
   v[1] = (q[0][2] - q[2][0]) >> 2;
   v[2] = (q[1][0] - q[0][1]) >> 2;
   return q[0][0] + q[1][1] + q[2][2];
}

static s32 bt_dot(const s32 *a, const s32 *b)
{
   return (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) >> 10;
}

/* The furthest b is from a along an axis */
static s32 bt_far3(const s32 *a, const s32 *b)
{
   u32 i;
   s32 m = 0;
   for (i = 0; i < 3; i++)
      if (bt_abs(b[i] - a[i]) > m)
         m = bt_abs(b[i] - a[i]);
   return m;
}

/* Whether the view turns from a to b about the axis it turned about from z
 * to a (their angle's cosine squared past 0.7), by 65 degrees at most, and
 * the camera or the world's middle is about where it was */
static u32 bt_turned(const u32 *z, const u32 *a, const u32 *b)
{
   s32 mz[9], ma[9], mb[9], cz[3], ca[3], cb[3], v[3], w[3], d, n;
   bt_cam_get(z, mz, cz);
   bt_cam_get(a, ma, ca);
   bt_cam_get(b, mb, cb);
   if (bt_axis(ma, mb, w) < BT_TURN)
      return 0;
   bt_axis(mz, ma, v);
   d = bt_dot(v, w);
   n = bt_dot(v, v);
   /* some 4 degrees at least before it, or the axis is anything */
   if (n < 20 || d <= 0 || d * d < ((n * bt_dot(w, w)) >> 4) * 11)
      return 0;
   return bt_far3((const s32 *)a + 5, (const s32 *)b + 5) <= BT_CUT_CAM
      || bt_far3(ca, cb) <= BT_CUT_CAM;
}

/* Whether frame k's view (b) is another than frame k-1's (a): a fast turn
 * that goes on from frame k-2's (z, or 0) is the same */
static BT_SMALL u32 bt_cut(const u32 *z, const u32 *a, const u32 *b)
{
   bt.turned = bt.fast = 0;
   if (!bt_cut_from(a, b, BT_CUT_ROT))
      return 0;
   bt.fast = 2;
   if (!z)
      return 1;
   if (!bt_cut_from(a, b, BT_CUT_SPIN) && bt_turns_on(z, a, b))
      return 0;
   bt.turned = bt_turned(z, a, b);
   return !bt.turned;
}

/* A view part f of the way of such a turn. Part of the way between two
 * views' elements a thing is smaller than in both: they are made a turn's
 * again (three steps of m (3 - m'm) / 2), and the camera's place or the
 * world's middle is put between, whichever goes the less way */
static void bt_camera_turned(const u32 *a, const u32 *b, u32 f)
{
   s32 m[9], n[9], q[9], ca[3], cb[3], t[3], v;
   const s32 *ta = (const s32 *)a + 5, *tb = (const s32 *)b + 5;
   u32 i, j, k;
   bt_cam_get(a, m, ca);
   bt_cam_get(b, n, cb);
   for (i = 0; i < 9; i++)
      m[i] += bt_lerp(0, n[i] - m[i], f);
   for (k = 0; k < 3; k++)
   {
      for (i = 0; i < 3; i++)
         for (j = 0; j < 3; j++)
            q[i * 3 + j] = (m[i] * m[j] + m[i + 3] * m[j + 3]
                  + m[i + 6] * m[j + 6]) >> 12;
      for (i = 0; i < 9; i += 3)
         for (j = 0; j < 3; j++)
            n[i + j] = (3 * m[i + j] - ((m[i] * q[j] + m[i + 1] * q[j + 3]
                        + m[i + 2] * q[j + 6]) >> 12)) >> 1;
      for (i = 0; i < 9; i++)
         m[i] = n[i];
   }
   v = bt_far3(ca, cb) < bt_far3(ta, tb);
   for (i = 0; i < 3; i++)
      t[i] = v ? bt_lerp(ca[i], cb[i], f) : bt_lerp(ta[i], tb[i], f);
   for (i = 0; i < 4; i++)
      B_CAM[i] = ((u32)m[i * 2] & 0xffffu) | (u32)m[i * 2 + 1] << 16;
   B_CAM[4] = (b[4] & 0xffff0000u) | ((u32)m[8] & 0xffffu);
   for (i = 0; i < 3; i++)
      B_CAM[5 + i] = (u32)(v ? -((m[i * 3] * t[0] + m[i * 3 + 1] * t[1]
                  + m[i * 3 + 2] * t[2]) >> 12) : t[i]);
}

/* The camera part f of the way from frame k-1's (a) to frame k's (b),
 * eased with frame k-2's (z) where there is one and no cut from it */
static void bt_camera(const u32 *z, const u32 *a, const u32 *b, u32 f)
{
   u32 i;
   const u32 hz = z && (!bt_cut_from(z, a, BT_CUT_ROT)
         || (!bt_cut_from(z, a, BT_CUT_SPIN) && bt_turns_on(z, a, b)));
   if (bt.turned && f < 4096)
   {
      bt_camera_turned(a, b, f);
      return;
   }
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

static void bt_pair_one(u32 pk, u32 pp)
{
   if (bt.npairs < BT_PAIRS)
   {
      bt.pair[bt.npairs][0] = pk;
      bt.pair[bt.npairs][1] = pp;
      bt.npairs++;
   }
}

/* ---- the packets are made in the same order every frame, but for those
 * that begin or end (a spark, a row of a floor), and hung in the chain by
 * their depth, which has another order every frame. So by their addresses,
 * and where the two lists are not in step, aligned -------------------- */
#define BT_NEAR      8u      /* in step: moved this much, and twice what
                              * those before it did */
#define BT_GAP       60u
#define BT_NEAR_MORE 24u     /* begun and ended both, beyond what the lists
                              * differ by (one that repeats itself, a tunnel
                              * of rings, is near itself further on too) */
#define BT_FAR       200u
#define BT_KINDS     64u
#define BT_OTHER     4096u   /* calls of a model: not the same thing */
#define BT_RUN       16u     /* and what it costs that some begin or end */

static void bt_sort(u32 n, u32 *l)
{
   u32 gap, i, j;
   for (gap = n >> 1; gap; gap >>= 1)
      for (i = gap; i < n; i++)
      {
         u32 v = l[i];
         for (j = i; j >= gap && l[j - gap] > v; j -= gap)
            l[j] = l[j - gap];
         l[j] = v;
      }
}

/* How unlike the packets at a and b are: their first places, and the
 * place in the texture */
static u32 bt_unlike(u32 a, u32 b)
{
   const volatile u32 *p = (const volatile u32 *)(0x80000000u | a);
   const volatile u32 *q = (const volatile u32 *)(0x80000000u | b);
   u32 len = p[0] >> 24, d, x, y;
   if (len != q[0] >> 24 || len < 2 || (p[1] ^ q[1]) >> 24)
      return BT_FAR;
   x = p[2];
   y = q[2];
   d = (u32)(bt_abs((s16)x - (s16)y) + bt_abs(((s32)x >> 16) - ((s32)y >> 16)));
   d >>= bt.fast;
   if (len > 2 && (p[1] >> 24 & 0xa4) == 0x24 && p[3] != q[3])
      d += 32;
   return d < BT_FAR ? d : BT_FAR;
}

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

/* Whether two of frame k's next to each other are of one sheet (they have
 * an edge in common), and then whether their partners are (2) or not (1) */
static u32 bt_edge(u32 ka, u32 kb, u32 pa, u32 pb)
{
   u32 a[4], b[4], c[4], d[4], na = bt_corners(ka, a), nb = bt_corners(kb, b),
       i, j, n = 0, open = 0, old;
   if (!na || !nb)
      return 0;
   old = pa && pb && bt_corners(pa, c) == na && bt_corners(pb, d) == nb;
   for (i = 0; i < na; i++)
      for (j = 0; j < nb; j++)
         if (a[i] == b[j])
         {
            n++;
            if (old && bt_abs((s16)c[i] - (s16)d[j])
                  + bt_abs(((s32)c[i] >> 16) - ((s32)d[j] >> 16)) > 4)
               open = 1;
            break;
         }
   return n < 2 ? 0 : open ? 1 : 2;
}

/* A sheet made of other pieces than frame k-1's (more than a quarter of
 * them have no partner, or an edge in common has none) would come apart
 * between the two: all of it is new this frame. (Where the view turns fast
 * the pieces' partners are right and an edge is off all the same: then only
 * those without a partner count.) bt.cb: the pairs */
static void bt_sheets(u32 nb, const u32 *lb)
{
   u32 i, j, k;
   for (i = 0; i < nb; i = j)
   {
      u32 alone = bt.cb[i] == BT_NONE, open = 0, e;
      for (j = i + 1; j < nb; j++)
      {
         u32 p = bt.cb[j - 1], q = bt.cb[j];
         e = bt_edge(lb[j - 1], lb[j], p == BT_NONE ? 0 : bt.pair[p][1],
               q == BT_NONE ? 0 : bt.pair[q][1]);
         if (!e)
            break;
         if (e == 1)
            open = 1;
         if (q == BT_NONE)
            alone++;
      }
      if ((open && !bt.fast) || alone * 4 > j - i)
         for (k = i; k < j; k++)
            if (bt.cb[k] != BT_NONE)
               bt.pair[bt.cb[k]][1] = lb[k];
   }
}

/* A kind of which there are many more than in frame k-1, or fewer: a
 * second of the same thing began among the first's pieces (a tunnel in a
 * tunnel), and whose is whose cannot be told. All of it, from pair n on,
 * is new this frame */
static u32 bt_kind(u32 a, u32 *n)
{
   u32 sig = bt_sig(a), i;
   for (i = 0; i < *n && bt.ub2[i] != sig; i++)
      ;
   if (i == *n && i < BT_KINDS)
   {
      bt.ub2[i] = sig;
      bt.ca[i]  = bt.ca[BT_KINDS + i] = 0;
      ++*n;
   }
   return i;
}

static void bt_kinds_new(u32 na, const u32 *la, u32 nb, const u32 *lb, u32 n)
{
   u32 i, k = 0, many = 0;
   if (!na || !nb)
      return;
   for (i = 0; i < na; i++)
   {
      u32 j = bt_kind(la[i], &k);
      if (j < k)
         bt.ca[j]++;
   }
   for (i = 0; i < nb; i++)
   {
      u32 j = bt_kind(lb[i], &k);
      if (j < k)
         bt.ca[BT_KINDS + j]++;
   }
   for (i = 0; i < k; i++)
   {
      u32 a = bt.ca[i], b = bt.ca[BT_KINDS + i], d = a > b ? a - b : b - a;
      bt.ca[i] = d > BT_NEAR_MORE && d * 4 > a;
      many    |= bt.ca[i];
   }
   for (i = n; many && i < bt.npairs; i++)
   {
      u32 j = bt_kind(bt.pair[i][0], &k);
      if (j < k && bt.ca[j])
         bt.pair[i][1] = bt.pair[i][0];
   }
}

/* The two lists in order, piece for piece? */
static u32 bt_in_step(u32 na, const u32 *la, u32 nb, const u32 *lb)
{
   u32 i, move = 0;
   if (na != nb)
      return 0;
   for (i = 0; i < na; i++)
   {
      u32 d = bt_unlike(la[i], lb[i]);
      if (d > BT_NEAR + move * 2)
         return 0;
      move = (move * 3 + d + 3) / 4;
   }
   return 1;
}

/* Else the cheapest way from one to the other: a pair costs what its two
 * are unlike, one that begins or ends BT_GAP. Row by row over frame k's,
 * each a band of frame k-1's as wide as the lists differ and BT_NEAR_MORE
 * either side; which way each place was come to, two bits, in bt.ca. Into
 * bt.cb frame k-1's place for each of frame k's */
static void bt_align(u32 na, const u32 *la, u32 nb, const u32 *lb)
{
   u32 *was = bt.ua2, *now = bt.ub2, *t, w, j, wide, most;
   s32 off = (s32)na - (s32)nb, i;
   wide = (u32)bt_abs(off) + 2 * BT_NEAR_MORE + 1;
   off  = (off < 0 ? off : 0) - (s32)BT_NEAR_MORE;
   most = BT_PAIRS * 16 / (nb + 1);
   if (wide > BT_OUT || wide > most)
   {
      for (j = 0; j < nb; j++)
         bt.cb[j] = j < na ? j : BT_NONE;
      return;
   }
   bt_zero(bt.ca, (wide * (nb + 1) + 15) / 16);
   for (j = 0; j <= nb; j++)
   {
      i = (s32)j + off;
      for (w = 0; w < wide; w++, i++)
      {
         u32 best = BT_NONE >> 1, way = 0, c, at = j * wide + w;
         if (i >= 0 && i <= (s32)na)
         {
            if (!i && !j)
               best = 0;
            if (i && j)
            {
               best = was[w] + bt_unlike(la[i - 1], lb[j - 1]);
               way  = 1;
            }
            if (j && w + 1 < wide && (c = was[w + 1] + BT_GAP) < best)
            {
               best = c;
               way  = 2;
            }
            if (i && w && (c = now[w - 1] + BT_GAP) < best)
            {
               best = c;
               way  = 3;
            }
         }
         now[w] = best;
         bt.ca[at >> 4] |= way << (at & 15) * 2;
      }
      t   = was;
      was = now;
      now = t;
   }
   j = nb;
   w = (u32)((s32)na - (s32)nb - off);
   while (j)
   {
      u32 at = j * wide + w, way = bt.ca[at >> 4] >> (at & 15) * 2 & 3;
      if (way == 3)
         w--;
      else
      {
         j--;
         bt.cb[j] = way == 1 ? j + 1 + off + w - 1 : BT_NONE;
         if (way != 1)
            w++;
      }
   }
}

static void bt_pair_near(u32 na, u32 *la, u32 nb, u32 *lb)
{
   u32 j, n = bt.npairs;
   bt_sort(na, la);
   bt_sort(nb, lb);
   if (bt_in_step(na, la, nb, lb))
      for (j = 0; j < nb; j++)
         bt.cb[j] = j;
   else
      bt_align(na, la, nb, lb);
   for (j = 0; j < nb; j++)
   {
      u32 i = bt.cb[j];
      bt.cb[j] = BT_NONE;
      if (i < na && bt_unlike(la[i], lb[j]) < BT_FAR && bt.npairs < BT_PAIRS)
      {
         bt.cb[j] = bt.npairs;
         bt_pair_one(lb[j], la[i]);
      }
      else if (bt.nnew < BT_OUT)
         bt.newk[bt.nnew++] = lb[j];
   }
   bt.unpaired_k += nb - (bt.npairs - n);
   bt.unpaired_p += na - (bt.npairs - n);
   bt_sheets(nb, lb);
   bt_kinds_new(na, la, nb, lb, n);
}

/* A shape moved further than BT_CUT_XY is another one, or thrown away
 * (four times as far where the view turns fast) */
static u32 bt_far(u32 a, u32 b)
{
   const s32 most = BT_CUT_XY << bt.fast;
   return bt_abs((s16)b - (s16)a) > most
      || bt_abs(((s32)b >> 16) - ((s32)a >> 16)) > most;
}

static u32 bt_xy(u32 a, u32 b, u32 f)
{
   s32 ax = (s16)a, ay = (s32)a >> 16, bx = (s16)b, by = (s32)b >> 16;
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
static u32 bt_apart(const u32 *a, const u32 *b, u32 least);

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
         u32 g = c & 0x10, t = c & 4, far = 0;
         nv = c & 8 ? 4 : 3;
         if (i + nv * (1 + (t != 0) + (g != 0)) - (g != 0) > len)
            return;
         k = 1 + (t != 0) + (g != 0);
         for (v = 0; v < nv; v++)
            far |= bt_far(a[i + 1 + v * k], b[i + 1 + v * k]);
         b[i] = bt_rgb(a[i], b[i], f);
         k = i + 1;
         for (v = 0; v < nv; v++)
         {
            if (v && g)
            {
               b[k] = bt_rgb(a[k], b[k], f);
               k++;
            }
            if (!far)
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
         if (!bt_far(a[i + 1], b[i + 1]))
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
         if (g)
            b[i + 2] = bt_rgb(a[i + 2], b[i + 2], f);
         if (!bt_far(a[i + 1], b[i + 1]) && !bt_far(a[k - 1], b[k - 1]))
         {
            b[i + 1] = bt_xy(a[i + 1], b[i + 1], f);
            b[k - 1] = bt_xy(a[k - 1], b[k - 1], f);
         }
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

/* ---- the effects' models, face by face ------------------------------ */

/* A shown face's colour in a call, or ~0 */
static u32 bt_model_rgb(const struct bt_rec *r, u32 c)
{
   u32 i;
   for (i = 0; i < r->em_n[c]; i++)
   {
      u32 pk = *bt_face_at(r->fside, r->em_first[c] + i) & 0x7ffffu;
      if (pk > 1)
         return ((const volatile u32 *)(0x80000000u | pk << 2))[1] & 0xffffffu;
   }
   return BT_NONE;
}

/* How unlike frame k-1's call d is to frame k's call c of the same model:
 * how far a corner is off, and the colour's step. One drawn with other
 * flags (mirrored) is another */
static u32 bt_model_off(const struct bt_rec *rp, u32 d,
      const struct bt_rec *rk, u32 c)
{
   u32 i, n = 0, sum = 0, step = (rk->em_n[c] >> 3) + 1, a, b;
   if (rp->em_flags[d] != rk->em_flags[c])
      return BT_OTHER;
   for (i = 0; i < rk->em_n[c]; i += step)
   {
      struct bt_seen fp, fk;
      bt_seen_get(&fp, rp->fside, rp->em_first[d] + i);
      bt_seen_get(&fk, rk->fside, rk->em_first[c] + i);
      if (fp.pk == 1 || fk.pk == 1)
         continue;
      sum += bt_apart(fp.xy, fk.xy, BT_NONE);
      n++;
   }
   sum = n ? sum / (n * 4) : BT_RUN;
   a   = bt_model_rgb(rp, d);
   b   = bt_model_rgb(rk, c);
   if (a != BT_NONE && b != BT_NONE)
      for (i = 0; i < 24; i += 8)
         sum += bt_abs((s32)(a >> i & 0xff) - (s32)(b >> i & 0xff)) / 4;
   return sum < BT_OTHER ? sum : BT_OTHER - 1;
}

/* Frame k's calls of a model (nk of them in bt.fb) and frame k-1's (np in
 * bt.fa), one more than the other: they are made in the same order, and
 * those one frame has over begin or end next to each other, as a thing
 * made of many does. Row by row over the shorter list, how many of the
 * longer are left out so far; in bt.ca (on into bt.cb) a byte a place:
 * whether each of its two (one taken last, one left out last) was come to
 * from one left out */
static void bt_models_align(const struct bt_rec *rp, const struct bt_rec *rk,
      u32 np, u32 nk)
{
   u32 more = nk > np, m = more ? np : nk, s = (more ? nk : np) - m, j, g, out;
   u32 *took = bt.na_, *left = bt.nb_;
   u8 *way = (u8 *)bt.ca;
   for (j = 0; j <= m; j++)
      for (g = 0; g <= s; g++)
      {
         u32 t = BT_NONE >> 2, l = BT_NONE >> 2, b = 0;
         if (j)
         {
            /* (took[g] and left[g] are still the row before's) */
            t = took[g];
            if (left[g] < t)
            {
               t = left[g];
               b = 1;
            }
            t += more ? bt_model_off(rp, bt.fa[j - 1], rk, bt.fb[j + g - 1])
               : bt_model_off(rp, bt.fa[j + g - 1], rk, bt.fb[j - 1]);
         }
         else if (!g)
            t = 0;
         if (g)
         {
            l = took[g - 1] + BT_RUN;
            if (left[g - 1] <= l)
            {
               l  = left[g - 1];
               b |= 2;
            }
         }
         took[g] = t;
         left[g] = l;
         way[j * (s + 1) + g] = (u8)b;
      }
   out = left[s] < took[s];
   j   = m;
   g   = s;
   while (j || g)
   {
      u32 b = way[j * (s + 1) + g];
      if (out)
      {
         g--;
         out = b >> 1;
      }
      else
      {
         u32 d = bt.fa[more ? j - 1 : j + g - 1],
             c = bt.fb[more ? j + g - 1 : j - 1];
         if (rp->em_flags[d] == rk->em_flags[c])
            bt.em_p[c] = d;
         j--;
         out = b & 1;
      }
   }
}

/* Frame k-1's call for each of frame k's: of the same model, as many of
 * it in both frames the one at the same place among them, else as
 * bt_models_align has them; one of frame k's over is new */
static void bt_pair_models(const struct bt_rec *rp, const struct bt_rec *rk)
{
   u32 c, d;
   for (c = 0; c < rk->nemit; c++)
      bt.em_p[c] = BT_NONE;
   for (c = 0; c < rk->nemit; c++)
   {
      u32 nk = 0, np = 0;
      if (!rk->em_n[c])
         continue;
      for (d = 0; d < rk->nemit; d++)
         if (rk->em_n[d] == rk->em_n[c] && rk->em_model[d] == rk->em_model[c])
         {
            if (d < c)
               break;               /* done with its first */
            bt.fb[nk++] = d;
         }
      if (d < rk->nemit)
         continue;
      for (d = 0; d < rp->nemit; d++)
         if (rp->em_n[d] == rk->em_n[c] && rp->em_model[d] == rk->em_model[c])
            bt.fa[np++] = d;
      if (np == nk)
         for (d = 0; d < nk; d++)
            bt.em_p[bt.fb[d]] = bt.fa[d];
      else if (np)
         bt_models_align(rp, rk, np, nk);
   }
}

/* Which way round a triangle is */
static s32 bt_round(u32 a, u32 b, u32 c)
{
   s32 ax = (s16)a, ay = (s32)a >> 16;
   return ((s16)b - ax) * (((s32)c >> 16) - ay)
      - ((s16)c - ax) * (((s32)b >> 16) - ay);
}

/* Every face of the models, at its corners f of the way: frame k's in its
 * packet; one only frame k-1 shows in a copy of that packet, put into the
 * chain where frame k would have it (gone: the first pass is before the
 * chain's splicing, this one after it). Neither while it is still, or
 * again, turned away, but where the draw shows both sides (flag 0x20) */
static void bt_lerp_models(const struct bt_rec *rp, const struct bt_rec *rk,
      u32 f, u32 gone)
{
   u32 c, i, v, to = BT_GONE;
   for (c = 0; c < rk->nemit; c++)
   {
      u32 d = bt.em_p[c];
      if (!rk->em_n[c] || d == BT_NONE)
         continue;
      for (i = 0; i < rk->em_n[c]; i++)
      {
         struct bt_seen a, b;
         const u32 *shown = b.xy;
         volatile u32 *p;
         u32 x[4], nv, far = 0;
         u32 pa = *bt_face_at(rp->fside, rp->em_first[d] + i) & 0x7ffffu,
             pb = *bt_face_at(rk->fside, rk->em_first[c] + i) & 0x7ffffu;
         if (pa == 1 || pb == 1 || (gone ? pb || !pa : !pb))
            continue;
         bt_seen_get(&a, rp->fside, rp->em_first[d] + i);
         bt_seen_get(&b, rk->fside, rk->em_first[c] + i);
         p = (volatile u32 *)(0x80000000u | b.pk);
         if (gone)
         {
            const volatile u32 *o = (const volatile u32 *)(0x80000000u | a.pk);
            u32 n = (o[0] >> 24) + 1;
            if (n > 10 || to + n * 4 > BT_GONE_END)
               continue;
            p = (volatile u32 *)to;
            for (v = 1; v < n; v++)
               p[v] = o[v];
            p[0]  = (n - 1) << 24;
            shown = a.xy;
         }
         nv = p[1] >> 24 & 8 ? 4 : 3;
         for (v = 0; v < nv; v++)
         {
            s32 ax = (s16)a.xy[v], ay = (s32)a.xy[v] >> 16,
                bx = (s16)b.xy[v], by = (s32)b.xy[v] >> 16;
            if (bt_abs(bx - ax) > (s32)BT_CUT_MODEL
                  || bt_abs(by - ay) > (s32)BT_CUT_MODEL)
               far = 1;
            x[v] = ((u32)bt_lerp(ay, by, f) << 16)
               | ((u32)bt_lerp(ax, bx, f) & 0xffffu);
         }
         if (far)
            continue;
         if (!(rk->em_flags[c] & 0x20u) && (bt_round(x[0], x[1], x[2])
                  ^ bt_round(shown[0], shown[1], shown[2])) < 0)
         {
            if (gone)
               continue;
            x[1] = x[2] = x[3] = x[0];
         }
         else if (!gone && a.pk)
            bt_lerp_packet(a.pk, b.pk, f);
         for (v = 0; v < nv; v++)
            p[2 + 2 * v] = x[v];
         if (gone)
         {
            volatile u32 *e = (volatile u32 *)rk->em_table[c] + b.entry;
            p[0] |= *e & 0xffffffu;
            *e    = (*e & 0xff000000u) | (to & 0xffffffu);
            to   += ((p[0] >> 24) + 1) * 4;
            bt.gone++;
         }
      }
   }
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
   if (!d->kind && B_RAINS)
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
static void bt_before(u32 s, u32 b);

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
      bt.rot_way = bt.way_of[i];
      bt.rot_cut = bt.way_cut[i];
      bt.nl[i] = B_POOLP & 0xffffffu;
      bt.gsp = d->sp;
      {
         if (d->kind)
            bt_look((u32 *)&rk->snap[d->snap - BT_PRE_W + 66], d->arg, 1);
         else
         {
            bt_parts_put(p ? &rp->snap[p->snap - BT_PRE_W + 66] : 0,
                  &rk->snap[d->snap - BT_PRE_W + 66], f);
            bt_rain(rk->fside, 1, (u32)p, f);
         }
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
   if (rp)
      bt_lerp_models(rp, rk, f, 0);
   if (!bt_splice(rk, s, b, nlo & 0xffffffu, nhi, klo, khi))
      return 0;
   if (rp && f < 4096)
      bt_lerp_models(rp, rk, f, 1);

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
   bt_before(s, b);
   bt_drawenv(s);
   if (!B_NOCLEAR)
      bt_fill(s);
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
static BT_SMALL void bt_hand_find(void)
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
         /* the callback begins with the word of the struct it drew last:
          * lui v1 / lw v1 */
         if (i >= 64 && (c[i - 64] >> 16) == 0x3c03u
               && (c[i - 63] >> 16) == 0x8c63u)
            bt.shown = (c[i - 64] << 16) + (u32)(s32)(s16)c[i - 63];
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
   bt_before(s, b);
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

/* Whether a frame's list draws off the two buffers (a drawing area's
 * corner past them), as Odin's cut keeps what it then slides apart, or
 * copies what it drew to there, as the heat after Ifrit's fire does for the
 * next frame to draw over itself */
static BT_SMALL u32 bt_off_screen(const struct bt_rec *r)
{
   u32 i, k;
   for (i = 0; i < r->nol + r->noo; i++)
   {
      const volatile u32 *q = (const volatile u32 *)(0x80000000u
            | (i < r->nol ? r->ol[i] : r->oo[i - r->nol]));
      u32 len = q[0] >> 24;
      if (len >= 4 && (q[1] >> 24 == 0x80u || q[2] >> 24 == 0x80u))
      {
         k = q[1] >> 24 == 0x80u ? 3 : 4;
         if (k <= len && (q[k] & 0x3ffu) >= 320u)
            return 1;
      }
      if (len < 2 || q[1] >> 24 != 0xe3u)
         continue;
      for (k = 1; k <= len; k++)
         if (q[k] >> 24 == 0xe3u && (q[k] & 0x3ffu) >= 320u)
            return 1;
   }
   return 0;
}

/* A short frame's wait can begin before the callback has drawn frame k-1's
 * list (it does so the field after the flip). What that list draws off
 * screen, for frame k to use, is not there then: each picture draws it
 * first, as the callback will. Its struct is linked and kept here, before
 * the pictures take its tables */
static BT_SMALL void bt_before_keep(const struct bt_rec *rp, u32 s)
{
   volatile u32 *to = (volatile u32 *)BT_BEFORE;
   const volatile u32 *from = (const volatile u32 *)s;
   u32 i;
   bt.before = 0;
   if (!rp || !bt.shown || *(const volatile u32 *)bt.shown == B_IDX
         || !bt_off_screen(rp))
      return;
   GAME(FN_LINKOT, 0, 0, 0, 0);
   for (i = 0; i < B_SSIZE / 4; i++)
      to[i] = from[i];
   BT_RESTORE();
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   bt.gsp = bt.wsp;
   bt.before = 1;
   bt.befores++;
}

static void bt_before(u32 s, u32 b)
{
   const volatile u32 *from = (const volatile u32 *)BT_BEFORE;
   volatile u32 *to = (volatile u32 *)s;
   u32 i;
   if (!bt.before)
      return;
   for (i = 0; i < B_SSIZE / 4; i++)
      to[i] = from[i];
   bt_drawenv(b);
   if (!B_NOCLEAR)
      bt_fill(b);
   bt_dma(s + B_HEAD);
}

/* The pictures between from bt.lt_j on, in a section whose RAM is the
 * game's: those due by the next present, and of the rest so many that the
 * presents of the wait still to come have the same. drawn: the section has
 * had a picture drawn in it. Leaves bt.lt_j at the first not made, or at
 * the end */
static void bt_pictures(u32 p, u32 drawn)
{
   const struct bt_rec *rk = &bt.rec[bt.cur];
   const struct bt_rec *rp = &bt.rec[bt.cur == 0 ? 2 : bt.cur - 1];
   const struct bt_rec *rpp = bt.lt_prev
      ? &bt.rec[bt.cur == 2 ? 0 : bt.cur + 1] : 0;
   const u32 b = rk->ptr, s = b == B_S0 ? B_S0 + B_SSIZE : B_S0;
   /* the presents whose start is in the wait yet, this one with them */
   const u32 left = (bt.lt_end - p) & 0xffffffu;
   u32 j = bt.lt_j, most = bt.lt_ni - j;
   if (left > 1 && left < 0x800000u)
   {
      /* (the build's own present has the frame's picture too, and what is
       * found once for all: two pictures' worth) */
      const u32 own = drawn ? 0 : 2;
      most = (most + own + left - 1) / left;
      most = most > own ? most - own : 0;
   }
   for (; j < bt.lt_ni; j++)
   {
      const u32 at = (bt.lt_at + j) & 0xffffffu, far = (at - p) & 0xffffffu;
      s32 slot;
      if (far >= 0x800000u)
      {
         bt.late++;
         continue;
      }
      if (!most && far > 1)
         break;
      if (most)
         most--;
      slot = bt_slot(p);
      if (slot < 0)
      {
         bt.no_slot++;
         j = bt.lt_ni;
         break;
      }
      if (drawn)
      {
         BT_RESTORE();
         GPU_QUEUE_OUT = GPU_QUEUE_IN;
         bt.gsp = bt.wsp;
         bt_link();
         bt_relink();
         bt_clear(s);
      }
      drawn = 1;
      if (!bt_between(rpp, rp, rk, bt.test_frac ? bt.test_frac
               : (j << 12) / bt.lt_ni, (u32)slot, at, bt.lt_klo, bt.lt_khi))
      {
         j = bt.lt_ni;
         break;
      }
   }
   bt.lt_j = j;
}

/* ---- from bt_fps.S at the start of a present after that of the build, in
 * a section opened with 2: the next of the pictures left. Whether there are
 * more to make */
u32 bt_later(void)
{
   u32 more = 0;
   if (bt.magic != BT_MAGIC || bt.lt_j >= bt.lt_ni)
      return 0;
   if (*(volatile u32 *)FA_VSYNC_LAST != bt.lt_last
         || B_COUNTER != bt.lt_count || B_PTR != bt.rec[bt.cur].ptr)
   {
      bt.lt_lost += bt.lt_ni - bt.lt_j;
      bt.lt_j     = bt.lt_ni;
      return 0;
   }
   bt.in_build = 1;
   bt_face_on  = 1;
   bt_estate_keep();
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   bt.gsp = bt.wsp;
   bt_pictures(PICTURE_PORT & 0xffffffu, 1);
   more = bt.lt_j < bt.lt_ni;
   bt_estate_put();
   bt_face_on  = 0;
   bt.in_build = 0;
   return more;
}

/* ---- from bt_fps.S at the start of the frame's wait, in a section opened
 * with 2, on patch memory's stack */
static BT_SMALL void bt_build_frame(void)
{
   const struct bt_rec *rk, *rp, *rpp;
   u32 r, p, np, nf, n, flip, base, j, len, klo, khi, b, ni, shift;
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
      /* (one sooner than that field's where a field has less than two: the
       * vertical blank may then have the wait over before the core finds
       * its place in the present before) */
      bt.lt_end = (bt.present_base + FF_PRESENT_AT(until, np, nf)
            - (np < 2 * nf)) & 0xffffffu;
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
   cut = rp && bt_cut(rpp ? rpp->cam : 0, rp->cam, rk->cam);
   bt_before_keep(rp, b == B_S0 ? B_S0 + B_SSIZE : B_S0);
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
         /* to the next frame's pictures, and half a frame's more: the next
          * may be late, and the game's own at its flip is past them */
         u32 hold = n - 1 + ni - j + ni / 2;
         bt_link();
         /* the one before is held up to the first picture between and no
          * more: its place may be wanted for the last of them */
         if (rp && !cut && bt.slot_used & 1u << bt.own_slot)
         {
            u32 at = (flip + first - shift - 1) & 0xffffffu;
            if ((s32)((bt.own_at - at) << 8) > 0)
               at = bt.own_at;
            if ((s32)((bt.slot_present[bt.own_slot] - at) << 8) > 0
                  && ((bt.slot_present[bt.own_slot] - bt.own_at) & 0xffffffu)
                     < 16u)
               bt.slot_present[bt.own_slot] = at;
         }
         ok = bt_own(rk, (u32)slot, (flip + j - shift) & 0xffffffu,
               hold > 15 ? 15 : hold);
         bt.own_slot = (u32)slot;
         bt.own_at   = (flip + j - shift) & 0xffffffu;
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
      bt_ranges_add(rk, &bt.krm_n, bt.krm_lo, bt.krm_hi);
      bt_mark(b + B_HEAD, w->pool_lo, w->pool_end, bt.map[1], bt.krm_n,
            bt.krm_lo, bt.krm_hi, bt.out[1], &bt.nout[1]);
      nb = bt_order(bt.map[1], w->pool_lo, bt.work.list[1]);
      w->nol = nb < BT_OL ? nb : BT_OL;
      for (i = 0; i < w->nol; i++)
         w->ol[i] = bt.work.list[1][i];
      w->noo = bt.nout[1] < BT_OO ? bt.nout[1] : BT_OO;
      for (i = 0; i < w->noo; i++)
         w->oo[i] = bt.out[1][i];
      bt.nb_kept = nb;
   }
   bt_pair_models(rp, rk);
   bt.npairs = 0;
   bt.nnew = 0;
   bt.unpaired_k = bt.unpaired_p = 0;
   if (rp->pool_end > rp->pool_lo && rp->pool_lo != klo)
   {
      u32 na, nb = bt.nb_kept, i;
      na = rp->nol;
      for (i = 0; i < na; i++)
         bt.work.list[0][i] = rp->ol[i];
      bt.nout[0] = rp->noo;
      for (i = 0; i < rp->noo; i++)
         bt.out[0][i] = rp->oo[i];
      bt.npairs = 0;
      if (rk->nemit && rp->nemit)
         bt_pair_calls(rp, rk, &na, bt.work.list[0], &nb, bt.work.list[1]);
      bt_pair_near(na, bt.work.list[0], nb, bt.work.list[1]);
      /* and those outside the pools (effects' own buffers) */
      bt_pair_near(bt.nout[0], bt.out[0], bt.nout[1], bt.out[1]);
      /* (where the view turns fast the nearest is another's place) */
      if (!bt.fast)
         bt_pair_faces(rp);
   }
   bt.nways = 0;
   for (j = 0; j < rk->ndraws; j++)
      bt.way_cut[j] = !bt.skip[j] && rk->d[j].hi != rk->d[j].lo
            && (rk->d[j].kind == 1 || rk->d[j].kind == 2)
         ? bt_ways(rpp, rp, rk, j) : 0;
   bt_clear(b == B_S0 ? B_S0 + B_SSIZE : B_S0);
   bt.lt_j    = first;
   bt.lt_ni   = ni;
   bt.lt_at   = (flip - shift) & 0xffffffu;
   bt.lt_klo  = klo;
   bt.lt_khi  = khi;
   bt.lt_prev = rpp != 0;
   /* (what a frame draws off the screen is there for the next, and is the
    * callback's by then) */
   if (bt.before || bt_off_screen(rk) || bt_off_screen(rp))
      bt.lt_end = p;
   bt_pictures(p, 0);
out:
   bt_estate_put();
}

/* whether pictures are left for bt_later */
u32 bt_build(void)
{
   bt_init();
   bt.in_build = 1;
   bt_face_on = 1;
   bt.lt_j     = bt.lt_ni = 0;
   bt.lt_last  = *(volatile u32 *)FA_VSYNC_LAST;
   bt.lt_count = B_COUNTER;
   bt_build_frame();
   bt_face_on = 0;
   bt.in_build = 0;
   return bt.lt_j < bt.lt_ni;
}
