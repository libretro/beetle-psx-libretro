/* Wipeout (SCUS-94301): the console's vertical blank at the unlocked rate,
 * the game's own pace kept.
 *
 * The game waits for its frame's end in one routine (0x8001a3c8): after
 * the GPU is done it waits a field, and a second one if the root counter
 * says fewer than two fields' lines have passed, which holds a tick at two
 * fields, or three when drawing took longer. Here that wait is for two
 * fields' worth of vertical blanks since the last one, the second
 * VSync() is left out, and every other VSync() the game calls waits a
 * field's worth: n/2 vertical blanks of the faster display.
 *
 * Built for the R3000; see build.sh. */

#include <stddef.h>

typedef unsigned int u32;
typedef int s32;
typedef short s16;

#define VSync       ((s32 (*)(s32))0x8006c208)

#define VCOUNT      (*(volatile s32 *)0x8007d04c)
#define VSYNC_V     (*(s32 *)0x8007d090)
#define VSYNC_H     (*(u32 *)0x8007d08c)
#define GPUSTAT     (*(volatile u32 *)0x1f801814)
#define HCOUNT      (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_IDLE_PORT of patch_manager.h */
#define IDLE        (*(volatile u32 *)0x1f802060)
/* PATCH_MANAGER_GEOMETRY_PORT of patch_manager.h */
#define GEOMETRY    (*(volatile u32 *)0x1f80206c)

#define FLIP        ((void (*)(void))0x8001a3c8)
#define ClearOTag   ((void (*)(u32, u32))0x80068090)
#define Hud         ((void (*)(u32, u32, u32, u32))0x80035380)
#define Mirror      ((void (*)(u32, u32))0x80037a04)
#define Sky         ((void (*)(u32, u32, u32))0x80045258)
#define TrackIn     ((void (*)(u32, u32))0x8001f774)
#define TrackOut    ((void (*)(u32, u32))0x8001ff54)
#define Haze        ((void (*)(u32, u32, u32))0x80044710)
#define Others      ((void (*)(u32, u32, s32, u32, u32, u32, u32, u32, \
                         u32, u32))0x80021d7c)
#define Scenery     ((void (*)(u32, u32))0x80020368)
#define NodeWorld   ((u32 (*)(u32))0x8001e95c)
#define Objects     ((void (*)(u32, u32, u32))0x80014280)
#define AddPrim     ((void (*)(u32, u32))0x8006a650)
#define SetPos      ((void (*)(u32, s32, s32, s32))0x8001e718)

#define BUF_INDEX   (*(volatile s16 *)0x8007e624)
/* the HUD's next primitive, of 300 a buffer (the race loop sets it at
 * 0x8003a71c) */
#define HUD_SLOT    (*(s32 *)0x8007e634)
#define HUD_POOL    0x800de95cu
#define HUD_PRIM    40
/* the buffers' primitives and the next free one */
#define PRIM_BUF    ((u32 *)0x8007e470)
#define PRIM_NEXT   (*(u32 *)0x8007e488)
#define PRIM_SIZE   0x18000u
/* During a tick's pictures the upper half of the tick's buffer of
 * primitives, which a picture of the game's uses a third of at the most,
 * holds what the pictures change and put back, and the primitives the
 * game's logic made for the tick */
#define SCRATCH     0xc000u
#define SCR_SHIPS   0u
#define SCR_GLOBALS (SCR_SHIPS + SHIP_WORDS * 4)
#define SCR_MODELS  (SCR_GLOBALS + GLOBAL_WORDS * 4)
#define SCR_PRIMS   (SCR_MODELS + MODELS * MODEL_WORDS * 4)
#define OT_TABLE    ((u32 *)0x8007e4dc)
#define PLAYER_IDX  (*(s32 *)0x8007e57c)
#define DRAW_COUNT  (*(s32 *)0x8007def8)
/* the race loop keeps its ships' array in s3 */
#define SHIPS       (wo.regs[1])
#define SHIP_SIZE   216
#define NUM_SHIPS   8
#define MOVE_MAX    0x2000
/* A model the ship drawer places: its matrix, place, the matrix of its
 * place in the world and its flag (0x8001e718, 0x80026e78, 0x8001e95c) */
#define MODELS      10
#define MODEL_WORDS 17

/* What drawing a picture changes that the game reads again: its globals,
 * the ships */
#define GLOBALS     0x8007e000u
#define GLOBAL_WORDS 0x1c0
#define SHIP_WORDS  (NUM_SHIPS * SHIP_SIZE / 4)

/* What the HUD and effects call changes of what it reads again: the
 * ships' words and globals it writes (its timers, counters and bars), seen
 * written in a tick of every scene. A redraw's HUD reads them as the
 * tick's own call did, before its writes */
#define PRE_SHIP    9
#define PRE_GLOBALS 20
static const unsigned char pre_ship[PRE_SHIP] = {
   0x0c / 4, 0x88 / 4, 0xa0 / 4, 0xa4 / 4, 0xb0 / 4,
   /* the laps' times (0x80035e90), the one under way the HUD steps */
   0xb4 / 4, 0xb8 / 4, 0xbc / 4, 0xc0 / 4
};
static u32 *const pre_global[PRE_GLOBALS] = {
   (u32 *)0x8007e534, (u32 *)0x8007e604, (u32 *)0x8007e60c,
   (u32 *)0x8007e4cc, (u32 *)0x8007e498, (u32 *)0x8007e440,
   (u32 *)0x8007e460, (u32 *)0x80077b84, (u32 *)0x80079c04,
   /* the HUD's own logic's (0x80036fa0), after it has drawn the clocks */
   (u32 *)0x800e49cc, (u32 *)0x800e49ec, (u32 *)0x800e4a10,
   (u32 *)0x800e4a30, (u32 *)0x800e4a54, (u32 *)0x800e4a74,
   (u32 *)0x800e4a98, (u32 *)0x800e4ab8,
   /* and the rest the HUD writes (0x80035380, every word seen) */
   (u32 *)0x8007e6fc, (u32 *)0x8007e700, (u32 *)0x8007e704
};

struct wo_fps
{
   u32 n;         /* vertical blanks in two of the game's fields */
   u32 half;      /* half a vertical blank owed to the next wait */
   u32 ticks;     /* the race loop's ticks, for a comparison with stock */
   u32 redraw;    /* a redraw is running: the HUD's logic is left out */
   u32 one;       /* the frame wait is one vertical blank */
   u32 have;      /* prev holds the tick before */
   u32 last;      /* the flip under way is the tick's last */
   u32 regs[8];   /* the race loop's s2 s3 s5 s7 fp sp at its flip */
   s32 prev[NUM_SHIPS + 1][6];
   s32 cur[NUM_SHIPS + 1][6];
   s32 prev_m[8];
   s32 cur_m[8];
   /* the camera's place in the world as the tick left it, and its flag */
   u32 world[9];
   /* what the HUD read at the tick's own picture */
   u32 pre[NUM_SHIPS * PRE_SHIP + PRE_GLOBALS];
   /* the models the ship drawer placed in a tick's pictures, whether the
    * tick's own picture placed them; their words before are at
    * SCR_MODELS */
   u32 k;
   u32 models;
   u32 model[MODELS];
   u32 model_own[MODELS];
   u32 base;      /* the ships' array prev is of */
   u32 scratch;   /* SCRATCH into the tick's buffer of primitives */
   /* where the tick's draw section began and ended: the next primitive
    * and HUD slot then */
   u32 begun;
   u32 p0, s0, p1, s1;
   u32 prims;     /* the end of the primitives kept at SCR_PRIMS */
   /* the camera's parent, whose matrix in the world the course's drawing
    * turns the view by (0x8001eadc): as the tick before and the tick
    * left it, and between them for a picture */
   u32 parent, prev_parent;
   s32 prev_p[8];
   s32 cur_p[8];
   s32 at_p[8];
   u32 p_ok;
};

extern struct wo_fps wo;

/* wo_stubs.S keeps the registers at regs, and the core's tests read ticks */
/* the state wo_fps.ld keeps for it */
#define WO_OFF(f) offsetof(struct wo_fps, f)
typedef char wo_state_fits[sizeof(struct wo_fps) <= 0x500 ? 1 : -1];
/* the offsets wo_stubs.S's wo_mat reads */
typedef char wo_mat_offsets[(WO_OFF(redraw) == 0x0c && WO_OFF(parent) == 0x438
      && WO_OFF(at_p) == 0x480 && WO_OFF(p_ok) == 0x4a0) ? 1 : -1];
/* and those wo_mat2 reads */
typedef char wo_mat2_offsets[(WO_OFF(regs) + 5 * 4 == 0x30
      && WO_OFF(cur) + NUM_SHIPS * 6 * 4 == 0x1d4 && WO_OFF(world) == 0x22c
      && WO_OFF(prev_parent) == 0x43c) ? 1 : -1];
typedef char wo_regs_where_the_stub_puts_them[
      offsetof(struct wo_fps, regs) == 28
      && offsetof(struct wo_fps, ticks) == 8 ? 1 : -1];

/* n vertical blanks after the library's last wait, one from now at the
 * least, on the count the vertical blank's interrupt keeps; the library's
 * own wait gives up after so many turns, which a faster clock goes
 * through in a fraction of a field */
static s32 wo_sync(u32 n)
{
   u32 from  = HCOUNT;
   s32 lines = (s32)((from - VSYNC_H) & 0xffff);
   s32 until = VSYNC_V + (s32)n - 1;
   u32 stat  = GPUSTAT;
   if (until < VCOUNT)
      until = VCOUNT;
   /* the count is the interrupt's to change: the core is told there is
    * nothing to run meanwhile. Thirty fields' lines with no vertical
    * blank counted, and it is the library's wait and what that does */
   while (VCOUNT <= until)
   {
      IDLE = 0;
      if (((HCOUNT - from) & 0xffff) > 0x2000)
         return VSync(0);
   }
   /* interlaced: on to the other field */
   if ((stat & 0x80000) && (s32)(stat ^ GPUSTAT) >= 0)
      while (!((stat ^ GPUSTAT) & 0x80000000)
            && ((HCOUNT - from) & 0xffff) <= 0x2000)
         ;
   VSYNC_V = VCOUNT;
   VSYNC_H = HCOUNT;
   return lines;
}

/* Every VSync() the game calls: a field of the game is n/2 vertical blanks */
s32 wo_vsync(s32 fields)
{
   u32 n = wo.n;
   u32 v;
   if (fields == 1 || n < 2)
      return VSync(fields);
   if (fields < 0)
      return (s32)(((u32)VSync(fields) << 1) / n);
   v       = (u32)(fields ? fields : 1) * n + wo.half;
   wo.half = v & 1;
   return wo_sync(v >> 1);
}

/* The frame's end: two fields after the last one's, or a vertical blank
 * where a tick is shown as n pictures */
s32 wo_flipwait(s32 fields)
{
   s32 r;
   (void)fields;
   if (wo.n < 2)
      return VSync(0);
   wo.half = 0;
   r = wo_sync(wo.one ? 1 : wo.n);
   /* the tick's count goes on where the game swaps its buffers, right
    * after the wait of the tick's last flip: the frame before is the
    * tick done, where a comparison with the stock game looks */
   if (wo.last)
   {
      wo.last = 0;
      wo.ticks++;
   }
   return r;
}

/* The second wait, when the first was short of two fields' lines: the
 * first is two fields here */
s32 wo_skip(s32 fields)
{
   (void)fields;
   return 0;
}

/* The HUD's own logic, which the HUD routine runs before it draws */
static void wo_pre(u32 put, u32 ships)
{
   u32 i, j, *p = wo.pre;
   for (i = 0; i < NUM_SHIPS; i++)
      for (j = 0; j < PRE_SHIP; j++, p++)
      {
         u32 *w = (u32 *)(ships + i * SHIP_SIZE) + pre_ship[j];
         if (put)
            *w = *p;
         else
            *p = *w;
      }
   for (j = 0; j < PRE_GLOBALS; j++, p++)
      if (put)
         *pre_global[j] = *p;
      else
         *p = *pre_global[j];
}

/* The tick's draw section begins: the primitives made before are the
 * logic's */
static u32 wo_keep_prims(u32 x, u32 part);

static void wo_begin(void)
{
   if (!(wo.begun & 1))
   {
      wo.begun |= 1;
      wo.p0 = PRIM_NEXT;
      wo.s0 = (u32)HUD_SLOT;
      /* everything in the ordering table yet is the logic's, wherever
       * it is kept */
      if (wo.n >= 2 && (PRIM_NEXT - PRIM_BUF[BUF_INDEX & 1] >= SCRATCH
               || !wo_keep_prims((u32)BUF_INDEX & 1, 0)))
         wo.begun |= 4;
   }
}

/* The race loop's HUD and effects: what it reads kept for the redraws */
void wo_hud(u32 a0, u32 a1, u32 a2, u32 a3)
{
   /* a0 is the ships' array */
   if (!wo.redraw)
   {
      wo_begin();
      wo_pre(0, a0);
   }
   Hud(a0, a1, a2, a3);
}

/* The draw section's track, its first call where it has no HUD, and its
 * objects, its last */
void wo_track_in(u32 a0, u32 a1)
{
   wo_begin();
   TrackIn(a0, a1);
}

void wo_track_out(u32 a0, u32 a1)
{
   wo_begin();
   TrackOut(a0, a1);
}

void wo_objects(u32 a0, u32 a1, u32 a2)
{
   Objects(a0, a1, a2);
   wo.p1 = PRIM_NEXT;
   wo.s1 = (u32)HUD_SLOT;
   wo.begun |= 2;
}

void wo_hudlogic(u32 a0, u32 a1, u32 a2, u32 a3)
{
   if (!wo.redraw)
      ((void (*)(u32, u32, u32, u32))0x80036fa0)(a0, a1, a2, a3);
}

static void wo_copy(u32 *to, const u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

/* The ship drawer placing a model: each one's words kept the first time a
 * tick's pictures place it. One only the pictures in between placed is
 * put back as it was after them: the game's own drawing would not have
 * touched it this tick */
void wo_setpos(u32 obj, s32 x, s32 y, s32 z)
{
   if (wo.redraw)
   {
      u32 i;
      for (i = 0; i < wo.models && wo.model[i] != obj; i++)
         ;
      if (i == wo.models && i < MODELS)
      {
         wo.model[i]     = obj;
         wo.model_own[i] = 0;
         wo_copy((u32 *)(wo.scratch + SCR_MODELS) + i * MODEL_WORDS,
               (const u32 *)obj, MODEL_WORDS);
         wo.models++;
      }
      if (i < MODELS && wo.k == wo.n)
         wo.model_own[i] = 1;
   }
   SetPos(obj, x, y, z);
}

/* A ship's place and angles, or the camera's place and the angles of its
 * matrix's object (the ninth) */
static s32 *wo_obj(u32 i, u32 sp)
{
   if (i < NUM_SHIPS)
      return (s32 *)(SHIPS + i * SHIP_SIZE);
   return (s32 *)(*(u32 *)(sp + 0x280));
}

static void wo_keep(s32 (*to)[6], s32 *m, u32 sp)
{
   u32 i;
   for (i = 0; i <= NUM_SHIPS; i++)
   {
      const s32 *o = wo_obj(i, sp);
      if (i < NUM_SHIPS)
      {
         to[i][0] = o[0x34 / 4]; to[i][1] = o[0x38 / 4]; to[i][2] = o[0x3c / 4];
         to[i][3] = ((const short *)o)[0x64 / 2];
         to[i][4] = ((const short *)o)[0x66 / 2];
         to[i][5] = ((const short *)o)[0x68 / 2];
      }
      else
      {
         u32 par = (u32)o[0x44 / 4];
         to[i][0] = o[0x14 / 4]; to[i][1] = o[0x18 / 4]; to[i][2] = o[0x1c / 4];
         /* the view's matrix and place in the world, as drawing reads
          * them: the tick made them from its parent's (+0x44) */
         wo_copy((u32 *)m, (const u32 *)o + 0x20 / 4, 8);
         /* the parent's in the world as 0x8001e95c gives it: its own
          * matrix where it has no parent, else the one made from it */
         wo.parent = par;
         if (par)
            wo_copy((u32 *)wo.cur_p, (const u32 *)(*(u32 *)(par + 0x44)
                     ? par + 0x20 : par), 8);
      }
   }
}

static s32 wo_lerp(s32 a, s32 b, s32 k, s32 n)
{
   if (k >= n)
      return b;
   return a + (b - a) * k / n;
}

/* the short way round; the tick's own value at its end, as kept */
static s32 wo_angle(s32 a, s32 b, s32 k, s32 n)
{
   s32 d = ((b - a + 0x800) & 0xfff) - 0x800;
   if (k >= n)
      return b;
   return a + d * k / n;
}

/* Everything k/n of the way from the tick before to this one */
static void wo_between(u32 k, u32 sp)
{
   s32 n = (s32)wo.n;
   u32 i, j;
   for (i = 0; i <= NUM_SHIPS; i++)
   {
      s32 *o = wo_obj(i, sp);
      const s32 *p = wo.prev[i];
      const s32 *c = wo.cur[i];
      s32 at[3];
      for (j = 0; j < 3; j++)
      {
         s32 d = c[j] - p[j];
         if (d > MOVE_MAX || d < -MOVE_MAX)
            break;
         at[j] = wo_lerp(p[j], c[j], (s32)k, n);
      }
      if (j < 3)
         continue;
      if (i < NUM_SHIPS)
      {
         o[0x34 / 4] = at[0]; o[0x38 / 4] = at[1]; o[0x3c / 4] = at[2];
         ((short *)o)[0x64 / 2] = (short)wo_angle(p[3], c[3], (s32)k, n);
         ((short *)o)[0x66 / 2] = (short)wo_angle(p[4], c[4], (s32)k, n);
         ((short *)o)[0x68 / 2] = (short)wo_angle(p[5], c[5], (s32)k, n);
      }
      else
      {
         short *m = (short *)((u32)o + 0x20);
         const short *pm = (const short *)wo.prev_m;
         const short *cm = (const short *)wo.cur_m;
         s32 *t = (s32 *)(m + 10);
         o[0x14 / 4] = at[0]; o[0x18 / 4] = at[1]; o[0x1c / 4] = at[2];
         for (j = 0; j < 9; j++)
            m[j] = (short)wo_lerp(pm[j], cm[j], (s32)k, n);
         for (j = 0; j < 3; j++)
            t[j] = wo_lerp(wo.prev_m[5 + j], wo.cur_m[5 + j], (s32)k, n);
         /* and its parent's, for the course */
         wo.p_ok = wo.parent && wo.parent == wo.prev_parent;
         if (wo.p_ok)
         {
            const short *pp = (const short *)wo.prev_p;
            const short *cp = (const short *)wo.cur_p;
            short *ap = (short *)wo.at_p;
            for (j = 0; j < 9; j++)
               ap[j] = (short)wo_lerp(pp[j], cp[j], (s32)k, n);
            for (j = 0; j < 3; j++)
               wo.at_p[5 + j] = wo_lerp(wo.prev_p[5 + j], wo.cur_p[5 + j],
                     (s32)k, n);
         }

      }
   }
}

/* The primitives the tick's logic (0) or the end of its draw section (1)
 * put in the ordering table, each a copy linked anew: the last kept first,
 * so that each entry's own come out in the order they had */
static void wo_replay(u32 part)
{
   u32 *end = (u32 *)wo.prims;
   u32 *from = (u32 *)(wo.scratch + SCR_PRIMS);
   while (end > from)
   {
      u32 t = end[-1];
      u32 w = t & 0x7fff;
      u32 *p = end - 1 - w;
      end = p;
      if (((t >> 15) & 1) == part)
      {
         u32 to = PRIM_NEXT;
         wo_copy((u32 *)to, p, w);
         PRIM_NEXT = to + w * 4;
         AddPrim(OT_TABLE[BUF_INDEX & 1] + (t >> 16) * 4, to);
      }
   }
}

/* Is p in [from, to) */
#define IN(p, from, to) ((p) >= (from) && (p) < (to))

/* Keeps primitives in the tick's ordering table that the pictures in
 * between do not make anew, each with its entry and part after it: part 0,
 * at the draw section's beginning, all there are, the logic's; part 1, at
 * the flip, those the end of the draw section made in the buffer or the
 * HUD's pool, after its last call. False where there is no room */
static u32 wo_keep_prims(u32 x, u32 part)
{
   u32 next = PRIM_NEXT, slot = (u32)HUD_SLOT;
   u32 *ot = (u32 *)OT_TABLE[x];
   u32 *to;
   u32 *limit = (u32 *)(PRIM_BUF[x] + PRIM_SIZE);
   u32 turns = 0x4000;
   s32 e;
   wo.scratch = PRIM_BUF[x] + SCRATCH;
   to = part ? (u32 *)wo.prims : (u32 *)(wo.scratch + SCR_PRIMS);
   for (e = 0; e < 0x2000; e++)
   {
      u32 stop = e ? ((u32)&ot[e - 1] & 0xffffff) : 0xffffff;
      u32 p    = ot[e] & 0xffffff;
      while (p != stop && turns--)
      {
         u32 a = 0x80000000u | p;
         u32 w = (*(u32 *)a >> 24) + 1;
         if (!part || IN(a, wo.p1, next)
               || IN(a, HUD_POOL + wo.s1 * HUD_PRIM,
               HUD_POOL + slot * HUD_PRIM))
         {
            if (to + w + 1 > limit)
               return 0;
            wo_copy(to, (const u32 *)a, w);
            to[w] = ((u32)e << 16) | (part << 15) | w;
            to += w + 1;
         }
         p = *(u32 *)a & 0xffffff;
      }
   }
   wo.prims = (u32)to;
   return 1;
}

/* The race loop's picture as its draw section makes it */
static void wo_draw(void)
{
   u32 s2 = wo.regs[0], s3 = wo.regs[1], s5 = wo.regs[2], sp = wo.regs[5];
   u32 player = s3 + (u32)PLAYER_IDX * SHIP_SIZE;
   u32 inside = *(u32 *)(player + 0xc) & 0x40;
   u32 obj;
   ClearOTag(OT_TABLE[BUF_INDEX & 1], 0x2000);
   HUD_SLOT  = (BUF_INDEX & 1) * 300;
   PRIM_NEXT = PRIM_BUF[BUF_INDEX & 1];
   wo_replay(0);
   if (!*(unsigned char *)(sp + 0x1100) && *(s32 *)(sp + 0x1050) != 1)
   {
      wo_pre(1, s3);
      Hud(s3, sp + 0x4e0, s5, s2);
   }
   if (inside)
   {
      if (*(unsigned char *)(s2 + 0x12) == 1)
         Mirror(sp + 0xe98, s2);
      Sky(sp + 0x428, sp + 0x338, player);
      TrackIn(sp + 0x280, *(u32 *)(sp + 0x1068));
      Haze(sp + 0x2a0, s3, *(u32 *)(sp + 0x10a0));
   }
   else
      TrackOut(sp + 0x280, *(u32 *)(sp + 0x1068));
   Others(s3, sp + 0x2a0, PLAYER_IDX, *(u32 *)(sp + 0x280),
         *(u32 *)(sp + 0x284), *(u32 *)(sp + 0x288), *(u32 *)(sp + 0x28c),
         *(u32 *)(sp + 0x290), *(u32 *)(sp + 0x294), *(u32 *)(sp + 0x298));
   Scenery(player, sp + 0x280);
   obj = *(u32 *)(sp + 0x50 + (u32)((s32)*(short *)(sp + 0x1090) << 2));
   *(short *)(*(u32 *)(obj + 0x30) + 0x40) = 1;
   Objects(obj, *(u32 *)(sp + 0x280), 0x1fff);
   wo_replay(1);
   /* the picture's first primitive, its background, at the far end of
    * the ordering table */
   AddPrim(OT_TABLE[BUF_INDEX & 1] + 0x7ffc,
         *(u32 *)(sp + 0x48 + (u32)((s32)BUF_INDEX << 2)));
}

/* The race loop's flip: the tick's picture and n - 1 more, one a vertical
 * blank, the ships and the view from where they were to where the tick
 * put them */
void wo_flip(void)
{
   u32 sp = wo.regs[5];
   u32 k, moved = 0, i, j, x;
   s32 count;
   /* the tick's count goes on before its last flip: the frame before
    * that is the tick done and the next not begun, where a comparison
    * with the stock game looks */
   if (wo.n < 2)
   {
      wo.begun = 0;
      wo.last  = 1;
      FLIP();
      return;
   }
   /* another race or the title's demo: nothing to go on from */
   if (wo.base != SHIPS)
   {
      wo.base = SHIPS;
      wo.have = 0;
   }
   wo_keep(wo.cur, wo.cur_m, sp);
   if (wo.have)
      for (i = 0; i <= NUM_SHIPS && !moved; i++)
         for (j = 0; j < 6; j++)
            if (wo.prev[i][j] != wo.cur[i][j])
               moved = 1;
   x = (u32)BUF_INDEX & 1;
   /* no draw section: all the tick drew is the logic's */
   if (!(wo.begun & 1))
   {
      wo.p1 = PRIM_NEXT;
      wo.s1 = (u32)HUD_SLOT;
      wo_begin();
   }
   else if (!(wo.begun & 2))
   {
      wo.p1 = PRIM_NEXT;
      wo.s1 = (u32)HUD_SLOT;
   }
   wo.scratch = PRIM_BUF[x] + SCRATCH;
   /* a picture as big as the scratch would be twice the most seen */
   if (moved && ((wo.begun & 4) || PRIM_NEXT - PRIM_BUF[x] >= SCRATCH
            /* the end of the draw section made something */
            || ((wo.p1 != PRIM_NEXT || wo.s1 != (u32)HUD_SLOT)
               && !wo_keep_prims(x, 1))))
      moved = 0;
   if (!moved)
   {
      wo.last = 1;
      FLIP();
   }
   else
   {
      u32 *ships   = (u32 *)(wo.scratch + SCR_SHIPS);
      u32 *globals = (u32 *)(wo.scratch + SCR_GLOBALS);
      /* what the HUD wrote of what its redraws are given as it was */
      u32 post[PRE_GLOBALS];
      for (j = 0; j < PRE_GLOBALS; j++)
         post[j] = *pre_global[j];
      count = DRAW_COUNT;
      wo_copy(ships, (const u32 *)SHIPS, SHIP_WORDS);
      wo_copy(wo.world, (const u32 *)(*(u32 *)(sp + 0x280) + 0x20), 9);
      wo.one    = 1;
      wo.models = 0;
      for (k = 1; k <= wo.n; k++)
      {
         wo.k = k;
         /* the tick's own picture is drawn anew too: it is 1/n of the
          * way. What a picture changes is put back after it; the flip's
          * own work (the buffer it swaps to) is not */
         wo_copy(globals, (const u32 *)GLOBALS, GLOBAL_WORDS);
         wo.redraw = 1;
         wo_between(k, sp);
         wo_draw();
         wo.redraw = 0;
         if (k == wo.n)
            for (i = 0; i < wo.models; i++)
               if (!wo.model_own[i])
                  wo_copy((u32 *)wo.model[i], (u32 *)(wo.scratch
                           + SCR_MODELS) + i * MODEL_WORDS, MODEL_WORDS);
         /* the view back where the tick left it, then the ships and
          * what the picture changed as they were */
         wo_between(wo.n, sp);
         wo_copy((u32 *)(*(u32 *)(sp + 0x280) + 0x20), wo.world, 9);
         wo_copy((u32 *)SHIPS, ships, SHIP_WORDS);
         wo_copy((u32 *)GLOBALS, globals, GLOBAL_WORDS);
         for (j = 0; j < PRE_GLOBALS; j++)
            *pre_global[j] = post[j];
         DRAW_COUNT = count;
         if (k == wo.n)
            wo.last = 1;
         FLIP();
      }
      wo.one = 0;
   }
   for (i = 0; i <= NUM_SHIPS; i++)
      for (j = 0; j < 6; j++)
         wo.prev[i][j] = wo.cur[i][j];
   wo_copy((u32 *)wo.prev_m, (const u32 *)wo.cur_m, 8);
   wo_copy((u32 *)wo.prev_p, (const u32 *)wo.cur_p, 8);
   wo.prev_parent = wo.parent;
   wo.have  = 1;
   wo.begun = 0;
}

/* ---- Added after the second version. These functions are kept in .ext,
 * after every word of the earlier versions, which stay where they lie;
 * they call those versions' code by its fixed address only, so that
 * nothing the compiler decides for the earlier code changes. ---- */

#define EXT         __attribute__((section(".ext2")))
#define ObjDraw     ((void (*)(u32, u32))0x8001adf4)
#define FxDraw      ((void (*)(u32))0x80043204)
/* the camera block's camera, as the game's drawing finds it */
#define CAM_PTR     (*(u32 **)0x8007e68c)
#define FX_COUNT    140
#define FX_SIZE     0x70
#define WREC        12
#define DSAVE       200

/* A weapon's model the tick's logic drew (its update draws it, 0x8001adf4,
 * after the tick's camera is set): the model's entry and camera, the
 * primitives it made, its matrix and place */
struct wrec
{
   u32 a0, a1, from, to;
   s32 m[5];
   s32 pl[3];
};

/* What a tick's logic drew of the weapons and the particles, two ticks'
 * worth, at the top of the first buffer of primitives, which neither the
 * game's pictures (a third of it at the most) nor the kept primitives
 * (wo_flip2 makes sure) reach */
struct wslot
{
   u32 mask[(FX_COUNT + 31) / 32];
   struct wrec w[WREC];
   /* the view the tick before left (its camera's place, matrix and place
    * in the world, its parent's in the world): a model drawn before the
    * tick's view is set is drawn by it */
   u32 view_ok;
   s32 place[3];
   s32 m[8];
   s32 p[8];
   /* the kept copies of those models' primitives, taken out of the
    * pictures between and put back for the tick's last: each as its
    * place in the kept list, its words, then the words */
   u32 dn;
   u32 dsave[DSAVE];
};
#define SLOT(i)     ((struct wslot *)(PRIM_BUF[0] + PRIM_SIZE - 0xc00 \
                    + (i) * 0x600))
/* the pictures' own primitives of the weapons, at the top of their buffer */
#define XTRA_FROM   0x2400u
#define XTRA_TO     0xc00u

struct wo2
{
   u32 par;       /* the slot the tick's logic fills */
   u32 rslot;     /* the slot of the tick being drawn */
   u32 on;        /* its weapons and particles drawn anew in each picture */
   u32 cnt;
   u32 stamp[2];
   u32 nw[2];
   u32 fx[2];
};
#define W2          ((struct wo2 *)((u32)&wo + 0x4b0))
typedef char wo2_fits[(sizeof(struct wo_fps) <= 0x4b0
      && sizeof(struct wo2) <= 0x50
      && sizeof(struct wslot) <= 0x600) ? 1 : -1];

extern void wo_mat2(u32 node);

/* the earlier code's helpers, for the added code's own use */
static EXT void wx_copy(u32 *to, const u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static EXT s32 wx_lerp(s32 a, s32 b, s32 k, s32 n)
{
   return k >= n ? b : a + (b - a) * k / n;
}


/* The weapons' drawing in the tick's logic: kept for the pictures */
EXT void wo_wdraw(u32 a0, u32 a1)
{
   u32 p = W2->par, from = PRIM_NEXT;
   ObjDraw(a0, a1);
   if (!wo.redraw && wo.n >= 2 && W2->nw[p] < WREC)
   {
      struct wrec *r = &SLOT(p)->w[W2->nw[p]++];
      const s32 *node = *(const s32 **)(a0 + 0x30);
      u32 j;
      r->a0 = a0; r->a1 = a1; r->from = from; r->to = PRIM_NEXT;
      for (j = 0; j < 5; j++)
         r->m[j] = node[j];
      for (j = 0; j < 3; j++)
         r->pl[j] = node[5 + j];
   }
}

/* The rescue droid's drawing, by the ships' control, before the tick's
 * view is set (0x8003B0A0 runs before 0x8003B0FC): marked, as drawn by
 * the view of the tick before */
EXT void wo_ddraw(u32 a0, u32 a1)
{
   u32 p = W2->par, i = W2->nw[p];
   wo_wdraw(a0, a1);
   if (W2->nw[p] > i)
      SLOT(p)->w[i].a1 |= 1;
}

/* The particles' drawing (and moving) in the tick's logic: which it
 * draws, those alive */
EXT void wo_fxdraw(u32 fx)
{
   if (!wo.redraw && wo.n >= 2)
   {
      u32 p = W2->par, i;
      u32 *mask = SLOT(p)->mask;
      for (i = 0; i < (FX_COUNT + 31) / 32; i++)
         mask[i] = 0;
      for (i = 0; i < FX_COUNT; i++)
         if (*(short *)(fx + i * FX_SIZE + 0x68) > 0)
            mask[i >> 5] |= 1u << (i & 31);
      W2->fx[p] = fx;
   }
   FxDraw(fx);
}

/* Is a the tick's weapons' or particles' */
static EXT u32 wo_drawn_again(u32 a, u32 p)
{
   u32 i;
   if (W2->fx[p] && a >= W2->fx[p] && a < W2->fx[p] + FX_COUNT * FX_SIZE)
      return 1;
   for (i = 0; i < W2->nw[p]; i++)
      if (a >= SLOT(p)->w[i].from && a < SLOT(p)->w[i].to)
         return 1 + (SLOT(p)->w[i].a1 & 1);
   return 0;
}

/* The tick's logic's primitives kept for the pictures (wo_keep_prims, part
 * 0) are found again in the ordering table in the order they were kept,
 * each the same words in the same entry; the weapons' and particles'
 * among them are made empty, as each picture draws those anew. A first
 * walk only checks that every one is found */
static EXT u32 wo_unkeep(u32 x, u32 p, u32 apply)
{
   u32 *ot = (u32 *)OT_TABLE[x];
   u32 *kp = (u32 *)(wo.scratch + SCR_PRIMS);
   u32 *end = (u32 *)wo.prims;
   u32 turns = 0x4000;
   s32 e;
   for (e = 0; e < 0x2000; e++)
   {
      u32 stop = e ? ((u32)&ot[e - 1] & 0xffffff) : 0xffffff;
      u32 q = ot[e] & 0xffffff;
      while (q != stop && turns--)
      {
         u32 a = 0x80000000u | q;
         u32 w = (*(u32 *)a >> 24) + 1;
         if (!IN(a, wo.p0, PRIM_NEXT)
               && !IN(a, HUD_POOL + wo.s0 * HUD_PRIM,
                  HUD_POOL + (u32)HUD_SLOT * HUD_PRIM))
         {
            /* the next one kept, or one made after (the picture's
             * background, the draw section's in the game's memory) */
            u32 j = 1;
            if (kp + w + 1 <= end && kp[w] == (((u32)e << 16) | w))
               for (; j < w && kp[j] == ((u32 *)a)[j]; j++)
                  ;
            if (j == w)
            {
               u32 again = wo_drawn_again(a, p);
               struct wslot *sl = SLOT(p);
               if (again == 2 && !apply)
                  sl->dn += w + 1;
               else if (again == 2)
               {
                  /* kept for the tick's last picture, which is stock's */
                  if (sl->dn + w + 2 > DSAVE)
                     return 0;
                  sl->dsave[sl->dn++] = (u32)kp;
                  sl->dsave[sl->dn++] = w;
                  for (j = 1; j < w; j++)
                     sl->dsave[sl->dn++] = kp[j];
               }
               if (again && apply)
                  for (j = 1; j < w; j++)
                     kp[j] = 0;
               kp += w + 1;
            }
         }
         q = *(u32 *)a & 0xffffff;
      }
   }
   return kp == end;
}

/* The race loop's flip, before wo_flip: the tick's slot for its
 * pictures, the next one for the next tick's logic */
EXT void wo_preflip(void)
{
   u32 p = W2->par, x = (u32)BUF_INDEX & 1;
   W2->on = 0;
   W2->stamp[p] = ++W2->cnt;
   W2->rslot = p;
   {
      struct wslot *sl = SLOT(p);
      sl->view_ok = wo.have && wo.base == SHIPS;
      wx_copy((u32 *)sl->place, (const u32 *)wo.prev[NUM_SHIPS], 3);
      wx_copy((u32 *)sl->m, (const u32 *)wo.prev_m, 8);
      wx_copy((u32 *)sl->p, (const u32 *)wo.prev_p, 8);
   }
   SLOT(p)->dn = 0;
   if (wo.n >= 2 && (W2->nw[p] || W2->fx[p]) && (wo.begun & 1)
         && !(wo.begun & 4)
         && wo.prims + 0x4000 < PRIM_BUF[x] + PRIM_SIZE - XTRA_FROM
         && wo_unkeep(x, p, 0) && SLOT(p)->dn <= DSAVE)
   {
      SLOT(p)->dn = 0;
      W2->on = wo_unkeep(x, p, 1);
   }
   p ^= 1;
   W2->par = p;
   W2->nw[p] = 0;
   W2->fx[p] = 0;
}

/* A model the tick's logic drew before setting the tick's view (the
 * rescue droid): stock shows it by the view of the tick before, so its
 * pictures go from the view two ticks back to that one, the tick's last
 * exactly as stock's. The view's parent and place k/n of the way (the
 * view made anew from them, as wo_mat2 has it), or for the tick's last
 * the view's own words as that tick left them; all put back after */
static EXT void wo_lagged(const struct wrec *r, s32 k, s32 n, u32 prev_ok)
{
   const struct wslot *a = SLOT(W2->rslot ^ 1), *b = SLOT(W2->rslot);
   s32 *cam = (s32 *)CAM_PTR[0];
   u32 parent = (u32)cam[0x44 / 4];
   u32 cs[12], ps[8], j;
   s32 *pt = 0;
   if (!b->view_ok)
   {
      ObjDraw(r->a0, r->a1 & ~1u);
      return;
   }
   wx_copy(cs, (const u32 *)cam + 0x14 / 4, 12);
   if (parent)
   {
      pt = (s32 *)(*(u32 *)(parent + 0x44) ? parent + 0x20 : parent);
      wx_copy(ps, (const u32 *)pt, 8);
   }
   if (k >= n || !prev_ok || !a->view_ok || !pt)
   {
      wx_copy((u32 *)cam + 0x14 / 4, (const u32 *)b->place, 3);
      wx_copy((u32 *)cam + 0x20 / 4, (const u32 *)b->m, 8);
      ((short *)cam)[0x40 / 2] = 0;
   }
   else
   {
      for (j = 0; j < 9; j++)
         ((short *)pt)[j] = (short)wx_lerp(((const short *)a->p)[j],
               ((const short *)b->p)[j], k, n);
      for (j = 5; j < 8; j++)
         pt[j] = wx_lerp(a->p[j], b->p[j], k, n);
      for (j = 0; j < 3; j++)
         cam[5 + j] = wx_lerp(a->place[j], b->place[j], k, n);
      ((short *)cam)[0x40 / 2] = 1;
   }
   ObjDraw(r->a0, r->a1 & ~1u);
   wx_copy((u32 *)cam + 0x14 / 4, cs, 12);
   if (pt)
      wx_copy((u32 *)pt, ps, 8);
}

/* A picture between two ticks has its ordering table cleared (wo_draw):
 * the tick's particles and weapons, k/n of the way from the tick before,
 * are drawn first into it, as the game's logic drew them first */
EXT void wo_extras(void)
{
   u32 p = W2->rslot, q = p ^ 1, i, j;
   s32 k = (s32)wo.k, n = (s32)wo.n;
   u32 bi = (u32)BUF_INDEX & 1;
   u32 next = PRIM_BUF[bi] + PRIM_SIZE - XTRA_FROM;
   u32 limit = PRIM_BUF[bi] + PRIM_SIZE - XTRA_TO;
   u32 keep = PRIM_NEXT;
   u32 parent = ((const u32 *)CAM_PTR[0])[0x44 / 4];
   u32 prev_ok = W2->stamp[q] + 1 == W2->stamp[p];
   if (!W2->on)
      return;
   /* the tick's last picture: the models drawn by the view of the tick
    * before as the game drew them, their kept copies put back */
   if (k >= n)
   {
      const u32 *d = SLOT(p)->dsave, *e = d + SLOT(p)->dn;
      while (d < e)
      {
         u32 *kp = (u32 *)d[0], w = d[1];
         for (j = 1; j < w; j++)
            kp[j] = d[1 + j];
         d += w + 1;
      }
   }
   /* the models first, then the particles, in the order the game's
    * logic drew them: each model from where the tick before drew it */
   if (W2->nw[p] && parent)
      wo_mat2(parent);
   for (i = 0; i < W2->nw[p] && next + 0x400 <= limit; i++)
   {
      const struct wrec *r = &SLOT(p)->w[i];
      const struct wrec *o = 0;
      s32 *node = *(s32 **)(r->a0 + 0x30);
      u32 save[17];
      wx_copy(save, (const u32 *)node, 17);
      for (j = 0; prev_ok && j < W2->nw[q]; j++)
         if (SLOT(q)->w[j].a0 == r->a0)
            o = &SLOT(q)->w[j];
      for (j = 0; o && j < 3; j++)
         if (r->pl[j] - o->pl[j] > MOVE_MAX || o->pl[j] - r->pl[j] > MOVE_MAX)
            o = 0;
      for (j = 0; j < 9; j++)
         ((short *)node)[j] = (short)(o ? wx_lerp(((const short *)o->m)[j],
                  ((const short *)r->m)[j], k, n) : ((const short *)r->m)[j]);
      for (j = 0; j < 3; j++)
         node[5 + j] = o ? wx_lerp(o->pl[j], r->pl[j], k, n) : r->pl[j];
      ((short *)node)[0x40 / 2] = 1;
      PRIM_NEXT = next;
      if (r->a1 & 1)
      {
         if (k < n)
            wo_lagged(r, k, n, prev_ok);
      }
      else
         ObjDraw(r->a0, r->a1);
      next = PRIM_NEXT;
      wx_copy((u32 *)node, save, 17);
   }
   PRIM_NEXT = keep;
   /* particles: each moves its own way a tick, and the drawing moves it
    * first: set back by that and what is left of the tick's */
   if (W2->fx[p])
   {
      u32 fx = W2->fx[p];
      const u32 *mask = SLOT(p)->mask;
      short life[FX_COUNT];
      unsigned short flag = parent ? *(unsigned short *)(parent + 0x40) : 0;
      for (i = 0; i < FX_COUNT; i++)
      {
         s32 *f = (s32 *)(fx + i * FX_SIZE);
         short *h = (short *)f;
         life[i] = h[0x68 / 2];
         if (mask[i >> 5] & (1u << (i & 31)))
         {
            for (j = 0; j < 3; j++)
               f[j] -= h[0x10 / 2 + j] + h[0x10 / 2 + j] * (n - k) / n;
            h[0x68 / 2] = (short)(life[i] + 1);
         }
         else
            h[0x68 / 2] = -1;
      }
      FxDraw(fx);
      for (i = 0; i < FX_COUNT; i++)
      {
         s32 *f = (s32 *)(fx + i * FX_SIZE);
         short *h = (short *)f;
         if (mask[i >> 5] & (1u << (i & 31)))
            for (j = 0; j < 3; j++)
               f[j] += h[0x10 / 2 + j] * (n - k) / n;
         h[0x68 / 2] = life[i];
      }
      if (parent)
         *(unsigned short *)(parent + 0x40) = flag;
   }
}

/* ---- Added after the fourth version, after every word of it, so that a
 * savestate made in any of its code goes on where it was. ---- */

/* ClearOTag's return in a picture between two ticks (wo_clrot): the
 * picture begins, so what the tick projected is not part of it for the
 * core's Geometry Correction; then the weapons and particles */
EXT void wo_picture(void)
{
   GEOMETRY = 1;
   wo_extras();
}
