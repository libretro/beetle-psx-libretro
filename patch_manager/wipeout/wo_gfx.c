/* Wipeout (SCUS-94301): the track and the scenery drawn three times as
 * far, whether or not the game's lists say they can be seen, the track's
 * finer detail and the other ships three times as far.
 *
 * The track is a chain of sections (a 0x9c-byte record each, the track's
 * header at *0x8007e458: +8 the sections, +0xc the vertices, +0x10 the
 * faces, +0x14 the first section). A section keeps lists of the sections
 * seen from it, runs of (first, count): for the view inside the ship one
 * set for each way it may face (0x800202a0 says which), for the view
 * behind it one set, each in three bands. The near band (about 4
 * sections) is drawn subdivided 4 by 4 (0x80010e5c), the middle band (4
 * more) 2 by 2 (0x80010434), the far band (about 20 more, some 41,000
 * units) as plain quads (0x80010000). A face is left out where a corner
 * is more than 32,767 units from the camera on any axis, so the far end
 * of the far band already breaks up. A section also lists the scenery
 * seen from it (+0x1c, +0x20), drawn by 0x80020368, each object whole or
 * not at all. Another ship is drawn up to 16,000 units away, its simple
 * model past 12,800 in the view inside the ship.
 *
 * Here:
 *
 * - The drawers' calls for the middle and far bands go through
 *   wo_gfx_band_mid and wo_gfx_band_far, which give each section of a
 *   run the band its distance gives at three times the game's: never
 *   a coarser band than the game's. What the game draws in its own band
 *   is drawn as the game draws it, in its time; a section drawn finer
 *   goes into a ring of this code's own (WO_GFX_RING_N), in a free
 *   section.
 *
 * - At the end of the scenery (0x80020648, which the race and FPS
 *   Unlock's pictures in between both reach), in a free section: the
 *   track is walked both ways from the camera's section out to three
 *   times the game's far distance, and every section the game's lists
 *   left out is drawn, with the far band's faces the game left out, by
 *   this code's own drawer, each face at the finest scale the GTE's 16
 *   bits hold (full, a half, a quarter). What the lists judged hidden is
 *   drawn over by what is nearer, as the game's own is. The scenery seen
 *   from those sections, and not from the camera's, is drawn by the
 *   game's own object drawer with the view at a quarter of its scale:
 *   SetRotMatrix and SetTransMatrix (wo_gfx_stubs.S) shift what they set
 *   by wo_gfx_half while it is set.
 *
 * - All that is added goes into the game's ordering table at its true
 *   depth where the table reaches it (8,190 entries of depth / 4), and
 *   past that into a table of this code's own, linked in after the
 *   farthest entry, which holds the sky and the screen's clear.
 *
 * - The ships' distances are tripled (0x80021e60, 0x80021ec8: the core's
 *   writes); a ship the game would not draw, or draw simpler, is drawn in
 *   a free section, one past what the GTE's 16 bits hold at full scale at
 *   a quarter of it, spliced in with the far scenery (wo_gfx_ship).
 *
 * Built for the R3000 and kept in patch memory; see build.sh. */

#include <stddef.h>

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

/* PATCH_MANAGER_FREE_PORT of patch_manager.h */
#define WO_GFX_FREE     (*(volatile u32 *)0x1f802068)

/* the game's */
#define WO_GFX_BUF      ((u32)*(volatile s16 *)0x8007e624 & 1)
#define WO_GFX_OT       ((u32 *)0x8007e4dc)
#define WO_GFX_TRACK    (*(u32 *)0x8007e458)
#define WO_GFX_OBJECTS  (*(u32 **)0x8007e4b0)
#define WO_GFX_OBJ_PRIM (*(u32 *)0x8007e488)
#define WO_GFX_POOL_NEAR ((u32 *)0x8007e4f4)
#define WO_GFX_N_NEAR   (*(u16 *)0x8007e304)
#define WO_GFX_TEX      0x800c409cu

#define WoDrawFar   ((void (*)(u32, u32, s32))0x80010000)
#define WoDrawMid   ((void (*)(u32, u32, s32))0x80010434)
#define WoDrawNear  ((void (*)(u32, u32, u32, s32))0x80010e5c)
#define WoFacing    ((u32 (*)(u32))0x800202a0)
#define WoMatrix    ((void (*)(u32))0x8001eadc)
#define WoDrawObj   ((void (*)(u32, u32, u32))0x80012498)

#include "wo_gfx_scenery.h"

#define WO_GFX_SEC      0x9c
/* the game's ordering table: 8192 entries, the last the sky's */
#define WO_GFX_OT_LAST  8190
#define WO_GFX_FAR_N    512
#define WO_GFX_FAR_OTS  4
#define WO_GFX_TMP_N    16384
#define WO_GFX_POOL_N   640
#define WO_GFX_PRIMS    1536
#define WO_GFX_OBJP     0x6000
/* What this code draws goes into three rings (the finer bands' primitives,
 * the far track's, the far ships' and scenery's), each taken in turn and
 * round again, a picture no more than a part of it: a place is used again
 * only pictures later, when the GPU is done with it, however many
 * pictures are made in a buffer or pass through here (FPS Unlock's, the
 * mirror's). In the state, or with 8 MiB (PATCH_MANAGER_PARAM_8MB in
 * param) in the top 2 MiB, which Expansion RAM Enhancements leaves alone */
#define WO_GFX_PARAM_8MB   0x80000000u
#define WO_GFX_BIG         0x80600000u
#define WO_GFX_RING_N      (WO_GFX_POOL_N * 4)
#define WO_GFX_FAR_RING_N  (WO_GFX_PRIMS * 2)
#define WO_GFX_OBJ_RING    (WO_GFX_OBJP * 2 - 0x1000)
#define WO_GFX_BIG_OBJ_RING   (0x80000 - (WO_GFX_BIG_RING_N \
      + WO_GFX_BIG_FAR_RING_N) * 10)
#define WO_GFX_SECS     2048
#define WO_GFX_OBJS     4096
#define WO_GFX_EXT      512
/* sections walked along the track each way at most */
#define WO_GFX_WALK     240

/* the finest band's reach, the game's (5,500), as a squared distance in
 * units of 16 */
#define WO_GFX_NEAR2    ((5500 >> 4) * (5500 >> 4))
/* scenery past the track's reach is drawn at a quarter of its scale */
#define WO_GFX_OBJ_SHIFT 2
/* the game's: its simple ship model past 1600 (distance / 8) */
#define WO_GFX_SHIP2    (1600 * 1600)
/* a ship past 28,800 units drawn at a quarter of its scale (/ 8) */
#define WO_GFX_SHIP_FAR2 (3600 * 3600)

struct wo_gfx
{
   /* WO_GFX_MADE once set up: anything else, a save state's from a build
    * that kept this differently, is set up again */
   u32 made;
   u32 param;
   /* wo_gfx_stubs.S's SetRotMatrix and SetTransMatrix halve while set */
   u32 half;
   /* where the far ships' and scenery's primitives go next, and the end
    * of what a drawer may write from there */
   u32 objp_next;
   u32 objp_end;
   u32 tmp_used;
   u32 ext_n;
   /* the scale the view's place is set at for wo_gfx_faces (0xff: not) */
   u32 tr_shift;
   /* the rings: where each starts, how much it holds (primitives of 10
    * words; words), where it is taken next, how much the picture being
    * made has taken and may take */
   u32 *ring;
   u32 ring_n;
   u32 ring_at;
   u32 near_used;
   u32 near_cap;
   u32 *far_ring;
   u32 far_ring_n;
   u32 far_at;
   u32 far_used;
   u32 far_cap;
   u32 *obj_ring;
   u32 obj_ring_n;
   u32 obj_at;
   u32 obj_used;
   u32 obj_cap;
   /* how far (squared, units of 16) the finest band reaches: less than
    * the most while a picture finds its part too small, so that whether a
    * section is drawn finer goes by its distance alone; whether the
    * picture being made found it too small */
   u32 near_r2;
   u32 near_over;
   u32 ext[WO_GFX_EXT];
   u8 mark[WO_GFX_SECS];
   /* each section's reach from its middle (wo_gfx_radii), for the track
    * it was found for */
   u32 rad_track;
   /* what the track's walk found, for the camera's section, the view's set
    * and the track it was found for: kept until one of them changes (FPS
    * Unlock makes several pictures from a section): the game's far band's
    * sections */
   u32 walk_sec;
   u32 walk_set;
   u32 walk_track;
   u32 far_n;
   u32 far_secs[WO_GFX_EXT];
   /* the game's middle band's sections in the picture being made */
   u32 mid_n;
   u32 mid_secs[WO_GFX_EXT];
   /* the track's objects, for the track they were counted for
    * (wo_gfx_count) */
   u32 obj_track;
   u32 obj_n;
   /* how far each section's list of the scenery seen from it reaches
    * (squared, units of 64), and which objects the camera's section's
    * list names (for the section listed_sec) */
   u32 seen_r2[WO_GFX_SECS];
   u32 listed[WO_GFX_OBJS / 32];
   u32 listed_sec;
   /* the objects the game's scenery loop drew in the picture being made,
    * by address, open addressing (0: empty) */
   u32 drawn[WO_GFX_DRAWN_N];
   /* the sizes of the sprites of an object drawn at a smaller scale, as
    * they were (wo_gfx_sprites) */
   u32 spr_size[WO_GFX_SPRITES];
   /* the view's rotation and place as the track was drawn with them, for
    * the scenery's test (wo_gfx_object) */
   s16 view_rot[10];
   u32 view_tr[3];
   /* how much wider than 4:3 the view is, Q8 (256 at 4:3): Widescreen
    * (Restart)'s, for the tests of what the view can hold */
   s32 ws_xk;
   u32 rad[WO_GFX_SECS];
   /* a table for each pass through the scenery's end, taken in turn */
   u32 far_k;
   u32 far_ot[WO_GFX_FAR_OTS][WO_GFX_FAR_N];
   u32 tmp_ot[WO_GFX_TMP_N];
   u32 ring_store[WO_GFX_RING_N * 10];
   u32 far_store[WO_GFX_FAR_RING_N * 10];
   u32 obj_store[WO_GFX_OBJ_RING];
};

/* wo_gfx.ld: the state, and wo_gfx_half where wo_gfx_stubs.S reads it */
extern struct wo_gfx wo_gfx;
typedef char wo_gfx_half_where[offsetof(struct wo_gfx, half) == 8 ? 1 : -1];
#define WO_GFX_MADE ((u32)0x57470000u ^ (u32)sizeof(struct wo_gfx) \
      ^ ((u32)offsetof(struct wo_gfx, near_r2) << 20))
typedef char wo_gfx_fits[sizeof(struct wo_gfx) <= 0x80000 ? 1 : -1];

/* ---- the GTE ---- */

#define WO_GFX_MTC2(v, r) \
   __asm__ volatile ("mtc2 %0, $" #r "\n\tnop" : : "r"(v))
#define WO_GFX_CTC2(v, r) \
   __asm__ volatile ("ctc2 %0, $" #r "\n\tnop" : : "r"(v))
#define WO_GFX_MFC2(v, r) \
   __asm__ volatile ("mfc2 %0, $" #r "\n\tnop" : "=r"(v))
#define WO_GFX_CFC2(v, r) \
   __asm__ volatile ("cfc2 %0, $" #r "\n\tnop" : "=r"(v))
#define WO_GFX_RTPS() \
   __asm__ volatile ("nop\n\tnop\n\t.word 0x4a180001" : : : "memory")
#define WO_GFX_RTPT() \
   __asm__ volatile ("nop\n\tnop\n\t.word 0x4a280030" : : : "memory")

/* the GTE's flags a drawer of the game's leaves a face out for */
#define WO_GFX_FLAGS    0x80460000u

/* more than 16 bits signed */
#define WO_GFX_OUT16(x) ((u32)(((x) >> 15) + 1) > 1u)

static s32 wo_gfx_dist2(u32 sec, u32 cam)
{
   s32 x = (*(s32 *)(sec + 0x0c) + *(s32 *)(cam + 0x14)) >> 4;
   s32 y = (*(s32 *)(sec + 0x10) + *(s32 *)(cam + 0x18)) >> 4;
   s32 z = (*(s32 *)(sec + 0x14) + *(s32 *)(cam + 0x1c)) >> 4;
   return x * x + y * y + z * z;
}

/* Whether a section lies within WO_GFX_REACH times the game's far
 * distance (some 41,000 units) of the camera */
static u32 wo_gfx_within(u32 sec, u32 cam)
{
   s32 x = (*(s32 *)(sec + 0x0c) + *(s32 *)(cam + 0x14)) >> 6;
   s32 y = (*(s32 *)(sec + 0x10) + *(s32 *)(cam + 0x18)) >> 6;
   s32 z = (*(s32 *)(sec + 0x14) + *(s32 *)(cam + 0x1c)) >> 6;
   const s32 r = (41000 * WO_GFX_REACH) >> 6;
   if (x < -r || x > r || y < -r || y > r || z < -r || z > r)
      return 0;
   return (u32)(x * x + y * y + z * z) <= (u32)(r * r);
}

/* A ring's primitives as the game's pools hold them: the length a
 * primitive's header gives and its command. The header's link is left as
 * it is: a picture in flight from a save state made where this code kept
 * other things there still ends where it did */
static void wo_gfx_fill(u32 *pool, u32 n)
{
   while (n--)
   {
      pool[0] = (pool[0] & 0xffffffu) | 0x09000000u;
      pool[1] = 0x2c000000u;
      pool   += 10;
   }
}

/* ---- the bands ---- */

/* A run of the game's middle band drawn as its finest, into this code's
 * ring: false where the picture has taken its part of it */
static u32 wo_gfx_finer(u32 sec, u32 cam, s32 n, u32 s2)
{
   struct wo_gfx *g = &wo_gfx;
   u32 buf = WO_GFX_BUF, faces = 0, i, base, need, at, used;
   u16 count;
   for (i = 0; i < (u32)n; i++)
      faces += *(u16 *)(sec + i * WO_GFX_SEC + 0x90);
   if (g->made != WO_GFX_MADE)
      return 0;
   need = faces * 16;
   if (g->near_used + need > g->near_cap)
   {
      g->near_over = 1;
      return 0;
   }
   if (g->ring_at + need > g->ring_n)
      g->ring_at = 0;
   at = (u32)(g->ring + 10 * g->ring_at);
   base  = WO_GFX_POOL_NEAR[buf];
   count = WO_GFX_N_NEAR;
   WO_GFX_POOL_NEAR[buf] = at;
   WO_GFX_N_NEAR = 0;
   WoDrawNear(sec, cam, s2, n);
   used = WO_GFX_N_NEAR;
   g->near_used += used;
   WO_GFX_POOL_NEAR[buf] = base;
   WO_GFX_N_NEAR = count;
   g->ring_at += used;
   return 1;
}

static void wo_gfx_game_band(u32 band, u32 sec, u32 cam, s32 n)
{
   if (band == 1)
      WoDrawMid(sec, cam, n);
   else
      WoDrawFar(sec, cam, n);
}

/* A run of the game's middle (1) or far (2) band. The far band is drawn
 * at the scenery's end (wo_gfx_track), each face 2 by 2 as the middle
 * band is but where the game's far drawer orders it, so that what the
 * game draws over its far band (a hill beside the track) stays over it;
 * a middle band's section within the finest band's reach drawn finest */
static void wo_gfx_band(u32 sec, u32 cam, s32 n, u32 s2, u32 band)
{
   u8 want[64];
   s32 i, k, part;
   if (n <= 0 || wo_gfx.made != WO_GFX_MADE)
   {
      wo_gfx_game_band(band, sec, cam, n);
      return;
   }
   if (band == 2)
      return;
   /* in parts of 64 sections */
   for (; n > 0; n -= part, sec += (u32)part * WO_GFX_SEC)
   {
      part = n < 64 ? n : 64;
      WO_GFX_FREE = 1;
      for (i = 0; i < part; i++)
      {
         u32 d = (u32)wo_gfx_dist2(sec + (u32)i * WO_GFX_SEC, cam);
         want[i] = (u8)(d < wo_gfx.near_r2 ? 0 : 1);
      }
      WO_GFX_FREE = 0;
      for (i = 0; i < part; i = k)
      {
         u32 at = sec + (u32)i * WO_GFX_SEC;
         for (k = i + 1; k < part && want[k] == want[i]; k++)
            ;
         if (want[i] == band)
         {
            /* the middle band drawn with the far band, by this code: the
             * same faces 2 by 2 with the same tiles, and drawn whole
             * however far (the game's drawer loses a section whose
             * corners pass what the GTE's 16 bits hold) */
            s32 j;
            for (j = i; j < k; j++)
               if (wo_gfx.mid_n < WO_GFX_EXT)
                  wo_gfx.mid_secs[wo_gfx.mid_n++] = sec + (u32)j * WO_GFX_SEC;
         }
         else
         {
            WO_GFX_FREE = 1;
            if (!wo_gfx_finer(at, cam, k - i, s2))
               wo_gfx_game_band(band, at, cam, k - i);
            WO_GFX_FREE = 0;
         }
      }
   }
}

/* wo_gfx_stubs.S: the track routines' calls of the middle and far
 * drawers, the routines' s2 (the near drawer's third argument) in a3 */
void wo_gfx_band_mid(u32 sec, u32 cam, s32 n, u32 s2)
{
   wo_gfx_band(sec, cam, n, s2, 1);
}

void wo_gfx_band_far(u32 sec, u32 cam, s32 n, u32 s2)
{
   wo_gfx_band(sec, cam, n, s2, 2);
}

/* ---- the ships ---- */

/* Room in the far ships' and scenery's ring for a drawer's primitives of
 * an object of faces faces (0x34 bytes a face at most): objp_next and
 * objp_end set to it, round to the ring's start where its end is too
 * near; false where the picture has taken its part */
static u32 wo_gfx_obj_take(struct wo_gfx *g, u32 faces)
{
   u32 need = (0x34u * faces + 3u) >> 2;
   if (g->obj_used + need > g->obj_cap || need > g->obj_ring_n)
      return 0;
   if (g->obj_at + need > g->obj_ring_n)
      g->obj_at = 0;
   g->objp_next = (u32)(g->obj_ring + g->obj_at);
   g->objp_end  = (u32)(g->obj_ring + g->obj_ring_n);
   return 1;
}

/* What a drawer took from objp_next on */
static void wo_gfx_obj_took(struct wo_gfx *g, u32 next)
{
   u32 used = (next - g->objp_next) >> 2;
   g->obj_at   += used;
   g->obj_used += used;
}

static void wo_gfx_clear(u32 *ot, u32 n);

/* The ship drawer's model call (0x80021f8c), the ship in a3: one the game
 * would draw simpler or not at all is drawn in a free section; one past
 * what the GTE's 16 bits hold at full scale at a quarter of its scale,
 * into the table the far scenery's go into (wo_gfx_object), spliced in
 * at its true depth with them */
void wo_gfx_ship(u32 obj, u32 cam, u32 a2, u32 ship)
{
   struct wo_gfx *g = &wo_gfx;
   s32 x = (*(s32 *)(ship + 0x34) + *(s32 *)(cam + 0x14)) >> 3;
   s32 y = (*(s32 *)(ship + 0x38) + *(s32 *)(cam + 0x18)) >> 3;
   s32 z = (*(s32 *)(ship + 0x3c) + *(s32 *)(cam + 0x1c)) >> 3;
   u32 d2 = (u32)(x * x + y * y + z * z), buf, ot_was, prim_was;
   if (d2 < WO_GFX_SHIP2)
   {
      WoDrawObj(obj, cam, a2);
      return;
   }
   WO_GFX_FREE = 1;
   if (d2 < WO_GFX_SHIP_FAR2 || g->made != WO_GFX_MADE
         || !wo_gfx_obj_take(g, *(u16 *)(obj + 0x20)))
   {
      if (d2 < WO_GFX_SHIP_FAR2)
         WoDrawObj(obj, cam, a2);
      WO_GFX_FREE = 0;
      return;
   }
   buf = WO_GFX_BUF;
   if (!g->tmp_used)
   {
      wo_gfx_clear(g->tmp_ot, WO_GFX_TMP_N);
      g->tmp_used = 1;
   }
   ot_was   = WO_GFX_OT[buf];
   prim_was = WO_GFX_OBJ_PRIM;
   WO_GFX_OT[buf]  = (u32)g->tmp_ot;
   WO_GFX_OBJ_PRIM = g->objp_next;
   g->half = WO_GFX_OBJ_SHIFT;
   WoDrawObj(obj, cam, a2);
   g->half = 0;
   wo_gfx_obj_took(g, WO_GFX_OBJ_PRIM);
   WO_GFX_OBJ_PRIM = prim_was;
   WO_GFX_OT[buf]  = ot_was;
   WO_GFX_FREE = 0;
}

/* ---- the far track ---- */

/* A primitive into the game's table at its true depth (sz, the GTE's
 * average depth at full scale, its table's entry sz / 4), or this code's
 * past it */
static void wo_gfx_link(u32 *prim, u32 sz, u32 *ot, u32 *far)
{
   u32 e = sz >> 2, *slot;
   if (e < WO_GFX_OT_LAST)
      slot = &ot[e];
   else
   {
      u32 f = (sz - 32760u) >> 8;
      slot = &far[f < WO_GFX_FAR_N ? f : WO_GFX_FAR_N - 1];
   }
   prim[0] = 0x09000000u | (*slot & 0xffffffu);
   *slot   = (*slot & 0xff000000u) | ((u32)prim & 0xffffffu);
}

static void wo_gfx_vec(const s32 *q, u32 n)
{
   u32 xy = ((u32)q[0] & 0xffffu) | ((u32)q[1] << 16);
   s32 z  = q[2];
   if (n == 0)
   {
      WO_GFX_MTC2(xy, 0);
      WO_GFX_MTC2(z, 1);
   }
   else if (n == 1)
   {
      WO_GFX_MTC2(xy, 2);
      WO_GFX_MTC2(z, 3);
   }
   else
   {
      WO_GFX_MTC2(xy, 4);
      WO_GFX_MTC2(z, 5);
   }
}

/* The view's place (TR) at the scale of 1 >> shift, set where it changes */
static void wo_gfx_scale(struct wo_gfx *g, const u32 *tr, u32 shift)
{
   if (g->tr_shift == shift)
      return;
   g->tr_shift = shift;
   WO_GFX_CTC2((s32)tr[0] >> shift, 5);
   WO_GFX_CTC2((s32)tr[1] >> shift, 6);
   WO_GFX_CTC2((s32)tr[2] >> shift, 7);
}

/* The middle band's quads, of its 3 by 3 grid, in its order */
static const u8 wo_gfx_mid_quads[4][4] = {
   {0, 1, 3, 4}, {1, 2, 4, 5}, {3, 4, 6, 7}, {4, 5, 7, 8}
};

/* A section's faces as the middle band's drawer (0x80010434) makes them,
 * each 2 by 2 with its texture's middle tiles, at the finest scale whose
 * corners the GTE's 16 bits hold (full, a half or a quarter): what is past
 * the middle band, so that the far band's single tile, and the line where
 * the track changes to it, are never seen */
static void wo_gfx_faces(struct wo_gfx *g, u32 sec, u32 cam,
      const u32 *tr, u32 *ot, u32 *far, u32 whole)
{
   u32 t = WO_GFX_TRACK;
   const s32 *verts = *(const s32 **)(t + 0x0c);
   const u8 *face = (const u8 *)(*(u32 *)(t + 0x10)
         + 0x14u * *(u16 *)(sec + 0x8e));
   s32 n = *(u16 *)(sec + 0x90);
   s32 tx = *(s32 *)(cam + 0x14);
   s32 ty = *(s32 *)(cam + 0x18);
   s32 tz = *(s32 *)(cam + 0x1c);
   for (; n > 0; n--, face += 0x14)
   {
      s32 c[4][3], p[9][3], m = 0;
      u32 j, k, shift, fl, xy[9], z[9], tex, sz, bad;
      u32 *prim;
      for (j = 0; j < 4; j++)
      {
         const s32 *v = verts + 4 * *(const s16 *)(face + 2 * j);
         c[j][0] = v[0] + tx;
         c[j][1] = v[1] + ty;
         c[j][2] = v[2] + tz;
         for (k = 0; k < 3; k++)
         {
            s32 a = c[j][k] < 0 ? -c[j][k] - 1 : c[j][k];
            if (a > m)
               m = a;
         }
      }
      /* what the game draws itself it draws at full scale */
      shift = m < 0x8000 ? 0 : m < 0x10000 ? 1 : m < 0x20000 ? 2 : 3;
      /* a section not joined to the camera's along the track: only where
       * the game's far drawer would draw it, within the GTE's 16 bits */
      if (shift > ((whole & 1) ? 2u : 0u) || g->far_used + 4 > g->far_cap)
         continue;
      /* the middle band's grid (0x80010434): its corners the face's
       * second, first, third and fourth, the edges' middles and the
       * middle between them */
      for (k = 0; k < 3; k++)
      {
         p[2][k] = c[0][k];
         p[0][k] = c[1][k];
         p[6][k] = c[2][k];
         p[8][k] = c[3][k];
         p[1][k] = (c[0][k] + c[1][k]) >> 1;
         p[7][k] = (c[2][k] + c[3][k]) >> 1;
         p[3][k] = (c[1][k] + c[2][k]) >> 1;
         p[5][k] = (c[0][k] + c[3][k]) >> 1;
         p[4][k] = (p[3][k] + p[5][k]) >> 1;
      }
      for (j = 0; j < 9; j++)
         for (k = 0; k < 3; k++)
            p[j][k] >>= shift;
      wo_gfx_scale(g, tr, shift);
      /* each point by itself: a point the GTE cannot place (behind the
       * view, too far off the screen) leaves out only the quads it is a
       * corner of. Leaving out the whole face for one such corner left
       * holes in the ground near the view that came and went as it moved */
      bad = 0;
      for (j = 0; j < 9; j++)
      {
         wo_gfx_vec(p[j], 0);
         WO_GFX_RTPS();
         WO_GFX_CFC2(fl, 31);
         if (fl & WO_GFX_FLAGS)
            bad |= 1u << j;
         WO_GFX_MFC2(xy[j], 14);
         WO_GFX_MFC2(z[j], 19);
      }
      if (bad == 0x1ffu)
         continue;
      /* its four quads, each with its tile of the texture's middle set
       * (the face's second set where it says so), from its own word */
      tex = WO_GFX_TEX + face[0x0e] * 0x1f8u + 0x0c;
      if (face[0x0f] & 4)
         tex += 0xfc;
      for (k = 0; k < 4; k++, tex += 0x0c)
      {
         const u8 *ix = wo_gfx_mid_quads[k];
         u32 w = *(u32 *)tex;
         if (bad & ((1u << ix[0]) | (1u << ix[1]) | (1u << ix[2])
               | (1u << ix[3])))
            continue;
         /* ordered as the game orders its own: the middle band each
          * quad by the mean of its corners' depths (0x80010788), the far
          * band the whole face by its third corner's (0x8001032c). So a
          * hill of the middle band stays over the road behind it */
         if (whole & 2)
            sz = ((z[ix[0]] & 0xffffu) + (z[ix[1]] & 0xffffu)
                  + (z[ix[2]] & 0xffffu) + (z[ix[3]] & 0xffffu)) >> 2;
         else
            sz = z[6] & 0xffffu;
         if (g->far_at >= g->far_ring_n)
            g->far_at = 0;
         prim = g->far_ring + 10 * g->far_at++;
         g->far_used++;
         prim[1] = (*(const u32 *)(face + 0x10) & 0xffffffu) | 0x2c000000u;
         prim[2] = xy[ix[0]];
         prim[3] = *(u16 *)(tex + 4) | (w & 0xffff0000u);
         prim[4] = xy[ix[1]];
         prim[5] = *(u16 *)(tex + 6) | (w << 16);
         prim[6] = xy[ix[2]];
         prim[7] = *(u16 *)(tex + 8);
         prim[8] = xy[ix[3]];
         prim[9] = *(u16 *)(tex + 0x0a);
         wo_gfx_link(prim, sz << shift, ot, far);
      }
   }
}

/* the section lists: near, middle, far, for the four ways the view
 * inside the ship faces (1, 2, 4, 8) and for the view behind it */
static const u8 wo_gfx_lists[5][3] = {
   {0x24, 0x28, 0x2c}, {0x30, 0x34, 0x38}, {0x48, 0x4c, 0x50},
   {0x3c, 0x40, 0x44}, {0x54, 0x58, 0x5c}
};

static u32 wo_gfx_index(u32 s, u32 first, u32 count)
{
   u32 d = s - first;
   if (s < first || d % WO_GFX_SEC || d / WO_GFX_SEC >= count)
      return 0xffffffffu;
   return d / WO_GFX_SEC;
}

/* How far each section's corners reach from its middle (the sum of the
 * differences on the three axes, which is never less than the distance),
 * found once for a track */
static void wo_gfx_radii(struct wo_gfx *g, u32 t, u32 first, u32 count)
{
   const s32 *verts = *(const s32 **)(t + 0x0c);
   u32 i;
   for (i = 0; i < count; i++)
   {
      u32 sec = first + i * WO_GFX_SEC, r = 0;
      const u8 *face = (const u8 *)(*(u32 *)(t + 0x10)
            + 0x14u * *(u16 *)(sec + 0x8e));
      s32 n = *(u16 *)(sec + 0x90), j;
      for (; n > 0; n--, face += 0x14)
         for (j = 0; j < 4; j++)
         {
            const s32 *v = verts + 4 * *(const s16 *)(face + 2 * j);
            s32 dx = v[0] - *(s32 *)(sec + 0x0c);
            s32 dy = v[1] - *(s32 *)(sec + 0x10);
            s32 dz = v[2] - *(s32 *)(sec + 0x14);
            u32 d = (u32)(dx < 0 ? -dx : dx) + (u32)(dy < 0 ? -dy : dy)
                  + (u32)(dz < 0 ? -dz : dz);
            if (d > r)
               r = d;
         }
      g->rad[i] = r;
   }
   g->rad_track = t;
}

/* Whether any of what has its middle at and reaches r around it can be in
 * the view (rot the view's rotation as the GTE has it, tr its place),
 * within a wider angle than the screen's */
/* Widescreen (Restart)'s state (wipeout/wo_ws.h, rr/rr_ws.ld): its first
 * word set while a race's picture is widened, its scale (4:3 over the
 * aspect, Q16) at 0x10; both 0 while it is off */
#define WO_GFX_WS_WIDE  (*(volatile u32 *)0x808e0000)
#define WO_GFX_WS_SCALE (*(volatile u32 *)0x808e0010)

static s32 wo_gfx_ws_xk(void)
{
   u32 scale = WO_GFX_WS_SCALE;
   if (!WO_GFX_WS_WIDE || scale < 0x4000u || scale >= 0x10000u)
      return 256;
   return (s32)((256u << 16) / scale);
}

static u32 wo_gfx_seen(const s32 *at, s32 r, u32 cam, const s16 *rot,
      const u32 *tr, s32 xk)
{
   s32 x = (at[0] + *(s32 *)(cam + 0x14)) >> 4;
   s32 y = (at[1] + *(s32 *)(cam + 0x18)) >> 4;
   s32 z = (at[2] + *(s32 *)(cam + 0x1c)) >> 4;
   s32 vx = ((rot[0] * x + rot[1] * y + rot[2] * z) >> 8) + (s32)tr[0];
   s32 vy = ((rot[3] * x + rot[4] * y + rot[5] * z) >> 8) + (s32)tr[1];
   s32 vz = ((rot[6] * x + rot[7] * y + rot[8] * z) >> 8) + (s32)tr[2];
   s32 edge, edge_x;
   if (vz + r <= 0)
      return 0;
   edge = vz + r + ((vz + r) >> 1) + r;
   /* a wider view's sides further out */
   edge_x = xk == 256 ? edge
         : (((vz + r + ((vz + r) >> 1)) >> 4) * xk >> 4) + r;
   return (vx < 0 ? -vx : vx) <= edge_x && (vy < 0 ? -vy : vy) <= edge;
}

static u32 wo_gfx_in_view(const struct wo_gfx *g, u32 i, u32 sec, u32 cam,
      const s16 *rot, const u32 *tr)
{
   return wo_gfx_seen((const s32 *)(sec + 0x0c), (s32)g->rad[i], cam, rot,
         tr, g->ws_xk);
}

/* The track past the game's far band, and the faces of that band the game
 * leaves out */
static void wo_gfx_track(struct wo_gfx *g, u32 player, u32 view, u32 *ot,
      u32 *far)
{
   u32 cam = *(u32 *)view, sec = *(u32 *)(view + 4);
   u32 t = WO_GFX_TRACK, first = *(u32 *)(t + 0x14), count = *(u32 *)(t + 8);
   u32 set, b, i, k;
   u32 tr[3];
   s16 rot[9];
   if (count > WO_GFX_SECS || wo_gfx_index(sec, first, count) == 0xffffffffu)
      return;
   if (*(u32 *)(player + 0x0c) & 0x40)
   {
      u32 f = WoFacing(view) & 0xff;
      set = f == 1 ? 0 : f == 2 ? 1 : f == 4 ? 2 : f == 8 ? 3 : 5;
      if (set == 5)
         return;
   }
   else
      set = 4;
   if (g->walk_sec == sec && g->walk_set == set && g->walk_track == t)
      goto walked;
   g->walk_sec   = sec;
   g->walk_set   = set;
   g->walk_track = t;
   for (i = 0; i < count; i++)
      g->mark[i] = 0;
   /* the game's: 1 in its far band */
   for (b = 0; b < 3; b++)
   {
      u32 po = wo_gfx_lists[set][b];
      const s16 *list = *(const s16 **)(sec + po);
      s32 n = *(s16 *)(sec + 0x60 + (po - 0x24) / 2) / 2;
      for (; n > 0; n--, list += 2)
         for (k = 0; k < (u32)list[1]; k++)
            if ((u32)list[0] + k < count)
               g->mark[list[0] + k] = (u8)(b == 2 ? 1 : 2);
   }
   /* the track itself, both ways along it from the camera's section, out
    * to WO_GFX_REACH times the game's far distance: every section the
    * game's lists leave out is drawn here, so that the track is whole
    * from the camera out, with no gap where the lists skip a section or
    * stop at the game's own distance; the sections the lists name on the
    * way are joined to the camera's */
   g->ext_n = 0;
   for (b = 0; b < 2; b++)
   {
      u32 s = sec, step = b ? 4 : 8;
      for (k = 0; k < WO_GFX_WALK; k++)
      {
         u32 next = *(u32 *)(s + step), i2;
         i2 = wo_gfx_index(next, first, count);
         if (i2 == 0xffffffffu || next == sec || !wo_gfx_within(next, cam))
            break;
         s = next;
         if ((g->mark[i2] & 0x7f) == 1 || (g->mark[i2] & 0x7f) == 2)
         {
            g->mark[i2] |= 0x80;
            continue;
         }
         if (g->mark[i2] || g->ext_n >= WO_GFX_EXT)
            continue;
         g->mark[i2] = 3;
         g->ext[g->ext_n++] = s;
      }
   }
   /* the game's far band, each with whether it is joined (bit 0) */
   g->far_n = 0;
   for (i = 0; i < count && g->far_n < WO_GFX_EXT; i++)
      if ((g->mark[i] & 0x7f) == 1)
         g->far_secs[g->far_n++] = (first + i * WO_GFX_SEC)
               | (u32)(g->mark[i] >> 7);
walked:
   /* the view as the far drawer sets it, its place scaled with each face */
   WoMatrix(*(u32 *)(cam + 0x44));
   WO_GFX_CFC2(tr[0], 5);
   WO_GFX_CFC2(tr[1], 6);
   WO_GFX_CFC2(tr[2], 7);
   {
      u32 r0, r1, r2, r3, r4;
      WO_GFX_CFC2(r0, 0);
      WO_GFX_CFC2(r1, 1);
      WO_GFX_CFC2(r2, 2);
      WO_GFX_CFC2(r3, 3);
      WO_GFX_CFC2(r4, 4);
      rot[0] = (s16)r0; rot[1] = (s16)(r0 >> 16); rot[2] = (s16)r1;
      rot[3] = (s16)(r1 >> 16); rot[4] = (s16)r2; rot[5] = (s16)(r2 >> 16);
      rot[6] = (s16)r3; rot[7] = (s16)(r3 >> 16); rot[8] = (s16)r4;
   }
   if (g->rad_track != t)
      wo_gfx_radii(g, t, first, count);
   for (i = 0; i < 9; i++)
      g->view_rot[i] = rot[i];
   g->view_tr[0] = tr[0];
   g->view_tr[1] = tr[1];
   g->view_tr[2] = tr[2];
   g->tr_shift = 0;
   /* the game's far band: drawn here, not by the game (wo_gfx_band);
    * only what can be in the view */
   for (i = 0; i < g->far_n; i++)
   {
      u32 fs = g->far_secs[i] & ~1u;
      if (wo_gfx_in_view(g, (fs - first) / WO_GFX_SEC, fs, cam, rot, tr))
         wo_gfx_faces(g, fs, cam, tr, ot, far, g->far_secs[i] & 1);
   }
   for (i = 0; i < g->mid_n; i++)
      if (wo_gfx_in_view(g, (g->mid_secs[i] - first) / WO_GFX_SEC,
            g->mid_secs[i], cam, rot, tr))
         wo_gfx_faces(g, g->mid_secs[i], cam, tr, ot, far, 3);
   for (i = 0; i < g->ext_n; i++)
      if (wo_gfx_in_view(g, (g->ext[i] - first) / WO_GFX_SEC, g->ext[i],
            cam, rot, tr))
         wo_gfx_faces(g, g->ext[i], cam, tr, ot, far, 1);
   WO_GFX_CTC2(tr[0], 5);
   WO_GFX_CTC2(tr[1], 6);
   WO_GFX_CTC2(tr[2], 7);
}

/* ---- the far scenery ---- */

static void wo_gfx_clear(u32 *ot, u32 n)
{
   u32 i;
   ot[0] = 0xffffffu;
   for (i = 1; i < n; i++)
      ot[i] = (u32)&ot[i - 1] & 0xffffffu;
}

/* What the object drawer put in the table at half scale, each entry's
 * run moved to its true depth */
static void wo_gfx_splice(struct wo_gfx *g, u32 *ot, u32 *far)
{
   u32 j;
   for (j = 0; j < WO_GFX_TMP_N; j++)
   {
      u32 stop = j ? ((u32)&g->tmp_ot[j - 1] & 0xffffffu) : 0xffffffu;
      u32 head = g->tmp_ot[j] & 0xffffffu, tail = head, *slot;
      u32 e = j << WO_GFX_OBJ_SHIFT;
      if (head == stop)
         continue;
      while ((*(u32 *)(0x80000000u | tail) & 0xffffffu) != stop)
         tail = *(u32 *)(0x80000000u | tail) & 0xffffffu;
      if (e < WO_GFX_OT_LAST)
         slot = &ot[e];
      else
      {
         u32 f = ((j << (2 + WO_GFX_OBJ_SHIFT)) - 32760u) >> 8;
         slot = &far[f < WO_GFX_FAR_N ? f : WO_GFX_FAR_N - 1];
      }
      *(u32 *)(0x80000000u | tail) = (*(u32 *)(0x80000000u | tail)
            & 0xff000000u) | (*slot & 0xffffffu);
      *slot = (*slot & 0xff000000u) | head;
   }
}

/* How far an object's farthest point may be from the view on any axis:
 * the view's place of its middle (TR, as its matrix leaves it) and its
 * radius */
static s32 wo_gfx_reach_of(s32 x, s32 y, s32 z, s32 r)
{
   s32 m;
   x = x < 0 ? -x : x;
   y = y < 0 ? -y : y;
   z = z < 0 ? -z : z;
   m = x > y ? x : y;
   return (m > z ? m : z) + r;
}

static void wo_gfx_sprites(struct wo_gfx *g, u32 obj, u32 shift, u32 restore)
{
   wo_gfx_sprite_sizes(*(u8 **)(obj + 0x24), *(s16 *)(obj + 0x20),
         g->spr_size, shift, restore);
}

/* An object drawn as its distance allows: all of it within what the GTE's
 * 16 bits hold, whole and at full scale into the game's table, as the
 * scenery's loop draws its own; else at a quarter of its scale, into the
 * table spliced in at the scenery's end. Its primitives go into the ring;
 * false where the picture has taken its part of it */
static u32 wo_gfx_obj_draw(struct wo_gfx *g, u32 obj, u32 cam, u32 a2,
      u32 buf, s32 m)
{
   u32 ot_was, prim_was;
   if (!wo_gfx_obj_take(g, *(u16 *)(obj + 0x20)))
      return 0;
   prim_was = WO_GFX_OBJ_PRIM;
   WO_GFX_OBJ_PRIM = g->objp_next;
   if (m < 0x7000)
      WoDrawObj(obj, cam, a2);
   else
   {
      if (!g->tmp_used)
      {
         wo_gfx_clear(g->tmp_ot, WO_GFX_TMP_N);
         g->tmp_used = 1;
      }
      ot_was = WO_GFX_OT[buf];
      WO_GFX_OT[buf] = (u32)g->tmp_ot;
      g->half = WO_GFX_OBJ_SHIFT;
      wo_gfx_sprites(g, obj, WO_GFX_OBJ_SHIFT, 0);
      WoDrawObj(obj, cam, a2);
      wo_gfx_sprites(g, obj, WO_GFX_OBJ_SHIFT, 1);
      g->half = 0;
      WO_GFX_OT[buf] = ot_was;
   }
   wo_gfx_obj_took(g, WO_GFX_OBJ_PRIM);
   WO_GFX_OBJ_PRIM = prim_was;
   return 1;
}

static void wo_gfx_object(struct wo_gfx *g, u32 obj, u32 cam, u32 a2,
      u32 buf)
{
   u32 node = *(u32 *)(obj + 0x30);
   s32 x, y, z, r = *(s32 *)(obj + 0x34), m;
   /* nowhere near the view: not worth its matrix (the node's place, +0x14,
    * is the object's in the world) */
   if (!wo_gfx_seen((const s32 *)(node + 0x14), r, cam, g->view_rot,
         g->view_tr, g->ws_xk))
      return;
   /* the node's matrix made for this picture, as the scenery's loop has
    * it (0x8002041c) */
   *(s16 *)(node + 0x40) = 1;
   WoMatrix(node);
   WO_GFX_CFC2(x, 5);
   WO_GFX_CFC2(y, 6);
   WO_GFX_CFC2(z, 7);
   m = wo_gfx_reach_of(x, y, z, r);
   /* on the screen as the scenery's loop judges it: its middle, its
    * radius further, within the screen's half (160 by 120 at a depth of
    * 160) and the radius */
   z += r;
   if (z <= 0 || (x < 0 ? -x : x) > (g->ws_xk == 256 ? z
            : ((z >> 4) * g->ws_xk >> 4)) + r
         || (y < 0 ? -y : y) > r + z - (z >> 2))
      return;
   wo_gfx_obj_draw(g, obj, cam, a2, buf, m);
}

/* How many objects the track has: one past the highest any section's
 * list names, found once for a track */
static void wo_gfx_count(struct wo_gfx *g, u32 t, u32 first, u32 count)
{
   u32 i, n = 0;
   for (i = 0; i < count; i++)
   {
      u32 sec = first + i * WO_GFX_SEC;
      const s16 *list = *(const s16 **)(sec + 0x1c);
      s32 k = *(s16 *)(sec + 0x20);
      for (; k > 0; k--, list++)
         if ((u32)*list < WO_GFX_OBJS && (u32)*list + 1 > n)
            n = (u32)*list + 1;
   }
   g->obj_n     = n;
   g->obj_track = t;
   g->listed_sec = 0;
   /* each section's list's reach: from its middle to the farthest object
    * it names */
   for (i = 0; i < count; i++)
   {
      u32 sec = first + i * WO_GFX_SEC, r2 = 0;
      const s16 *list = *(const s16 **)(sec + 0x1c);
      s32 k = *(s16 *)(sec + 0x20);
      for (; k > 0; k--, list++)
      {
         const s32 *at;
         s32 x, y, z;
         u32 d2;
         if ((u32)*list >= n)
            continue;
         at = (const s32 *)(*(u32 *)(WO_GFX_OBJECTS[*list] + 0x30) + 0x14);
         x = (at[0] - *(s32 *)(sec + 0x0c)) >> 6;
         y = (at[1] - *(s32 *)(sec + 0x10)) >> 6;
         z = (at[2] - *(s32 *)(sec + 0x14)) >> 6;
         d2 = (u32)(x * x + y * y + z * z);
         if (d2 > r2)
            r2 = d2;
      }
      g->seen_r2[i] = r2;
   }
}

static u32 wo_gfx_obj_within(const s32 *at, s32 r, u32 cam)
{
   return wo_gfx_reach_in(at[0] + *(s32 *)(cam + 0x14),
         at[1] + *(s32 *)(cam + 0x18), at[2] + *(s32 *)(cam + 0x1c), r);
}

/* wo_gfx_stubs.S: the scenery's loop's calls of the object drawer
 * (0x800205e8, 0x80020620), the object judged on the screen and its
 * matrix set: drawn as the far scenery is, so that an object is drawn the
 * same whichever list it comes from (at full scale, one past what the
 * GTE's 16 bits hold loses its faces) */
void wo_gfx_scenery_obj(u32 obj, u32 cam, u32 a2)
{
   struct wo_gfx *g = &wo_gfx;
   s32 x, y, z, m;
   WO_GFX_CFC2(x, 5);
   WO_GFX_CFC2(y, 6);
   WO_GFX_CFC2(z, 7);
   m = wo_gfx_reach_of(x, y, z, *(s32 *)(obj + 0x34));
   if (g->made == WO_GFX_MADE)
      wo_gfx_drawn_put(g->drawn, obj);
   if (m < 0x7000 || g->made != WO_GFX_MADE)
   {
      WoDrawObj(obj, cam, a2);
      return;
   }
   WO_GFX_FREE = 1;
   wo_gfx_obj_draw(g, obj, cam, a2, WO_GFX_BUF, m);
   WO_GFX_FREE = 0;
}

/* The scenery: every object of the track within reach and in the view
 * that the game's scenery loop did not draw in this picture, except what
 * the game judges hidden: an object the camera's section's list leaves
 * out within the reach of that list (behind a hill, a building) is left
 * out, as without a depth buffer it would be drawn over what hides it.
 * Past what the list reaches, by distance alone */
static void wo_gfx_scenery(struct wo_gfx *g, u32 player, u32 view,
      u32 *ot, u32 *far, u32 buf)
{
   u32 cam = *(u32 *)view, sec = *(u32 *)(view + 4), t = WO_GFX_TRACK;
   u32 first = *(u32 *)(t + 0x14), count = *(u32 *)(t + 8), i, a2, si;
   const u32 *objs = WO_GFX_OBJECTS;
   if (count > WO_GFX_SECS)
      return;
   if (g->obj_track != t)
      wo_gfx_count(g, t, first, count);
   si = wo_gfx_index(sec, first, count);
   if (si == 0xffffffffu)
      return;
   if (g->listed_sec != sec)
   {
      const s16 *list = *(const s16 **)(sec + 0x1c);
      s32 k = *(s16 *)(sec + 0x20);
      for (i = 0; i < WO_GFX_OBJS / 32; i++)
         g->listed[i] = 0;
      for (; k > 0; k--, list++)
         if ((u32)*list < WO_GFX_OBJS)
            g->listed[(u32)*list >> 5] |= 1u << (*list & 31);
      g->listed_sec = sec;
   }
   a2 = (*(u32 *)(player + 0x0c) & 4) ? (u32)(s32)*(s16 *)(player + 0x68)
         : 0;
   for (i = 0; i < g->obj_n; i++)
   {
      u32 obj = objs[i];
      const s32 *at = (const s32 *)(*(u32 *)(obj + 0x30) + 0x14);
      if (!wo_gfx_obj_within(at, *(s32 *)(obj + 0x34), cam)
            || wo_gfx_drawn_has(g->drawn, obj)
            || wo_gfx_obj_hidden((g->listed[i >> 5] >> (i & 31)) & 1,
               at[0] + *(s32 *)(cam + 0x14), at[1] + *(s32 *)(cam + 0x18),
               at[2] + *(s32 *)(cam + 0x1c), g->seen_r2[si]))
         continue;
      wo_gfx_object(g, obj, cam, a2, buf);
   }
   if (g->tmp_used)
      wo_gfx_splice(g, ot, far);
   g->tmp_used = 0;
}

/* A finer band's reach for the next picture: an eighth less where this
 * one's part was too small, back out a little at a time where it is less
 * than three quarters full, never past the most */
static void wo_gfx_reach(u32 *r2, u32 most, u32 over, u32 used, u32 cap)
{
   if (over)
      *r2 -= *r2 >> 3;
   else if (used < cap - (cap >> 2) && *r2 < most)
   {
      *r2 += most >> 5;
      if (*r2 > most)
         *r2 = most;
   }
}

/* wo_gfx_stubs.S: the end of the scenery (0x80020648), the player's ship
 * and the view ({camera, section}) as the routine had them */
void wo_gfx_scene(u32 player, u32 view)
{
   struct wo_gfx *g = &wo_gfx;
   u32 buf = WO_GFX_BUF, *ot = (u32 *)WO_GFX_OT[buf], *far, i;
   WO_GFX_FREE = 1;
   if (g->made != WO_GFX_MADE)
   {
      if (g->param & WO_GFX_PARAM_8MB)
      {
         u32 *big = (u32 *)WO_GFX_BIG;
         g->ring       = big;
         g->ring_n     = WO_GFX_BIG_RING_N;
         g->far_ring   = big + WO_GFX_BIG_RING_N * 10;
         g->far_ring_n = WO_GFX_BIG_FAR_RING_N;
         g->obj_ring   = g->far_ring + WO_GFX_BIG_FAR_RING_N * 10;
         g->obj_ring_n = WO_GFX_BIG_OBJ_RING;
      }
      else
      {
         g->ring       = g->ring_store;
         g->ring_n     = WO_GFX_RING_N;
         g->far_ring   = g->far_store;
         g->far_ring_n = WO_GFX_FAR_RING_N;
         g->obj_ring   = g->obj_store;
         g->obj_ring_n = WO_GFX_OBJ_RING;
      }
      /* a picture's part: so much less than a ring that what one takes is
       * taken again only pictures later */
      g->near_cap = g->ring_n >> 2;
      g->far_cap  = g->far_ring_n / 3;
      g->obj_cap  = g->obj_ring_n / 3;
      wo_gfx_fill(g->ring, g->ring_n);
      g->ring_at  = g->far_at = g->obj_at = 0;
      g->near_used = g->far_used = g->obj_used = 0;
      g->half     = 0;
      g->tmp_used = 0;
      g->far_k    = 0;
      g->walk_track = 0;
      g->rad_track  = 0;
      g->obj_track  = 0;
      g->mid_n      = 0;
      for (i = 0; i < WO_GFX_DRAWN_N; i++)
         g->drawn[i] = 0;
      g->near_r2  = WO_GFX_NEAR2;
      g->made     = WO_GFX_MADE;
   }
   else
   {
      /* this picture's finest band is drawn: its reach for the next */
      wo_gfx_reach(&g->near_r2, WO_GFX_NEAR2, g->near_over,
            g->near_used, g->near_cap);
   }
   g->near_over = 0;
   g->far_k = (g->far_k + 1) % WO_GFX_FAR_OTS;
   far = g->far_ot[g->far_k];
   wo_gfx_clear(far, WO_GFX_FAR_N);
   g->ws_xk = wo_gfx_ws_xk();
   wo_gfx_track(g, player, view, ot, far);
   g->mid_n = 0;
   wo_gfx_scenery(g, player, view, ot, far, buf);
   /* the next picture's */
   for (i = 0; i < WO_GFX_DRAWN_N; i++)
      g->drawn[i] = 0;
   /* after the sky's entry, before every other */
   far[0] = ot[WO_GFX_OT_LAST] & 0xffffffu;
   ot[WO_GFX_OT_LAST] = (ot[WO_GFX_OT_LAST] & 0xff000000u)
         | ((u32)&far[WO_GFX_FAR_N - 1] & 0xffffffu);
   /* the next picture's parts */
   g->near_used = g->far_used = g->obj_used = 0;
   WO_GFX_FREE = 0;
}
