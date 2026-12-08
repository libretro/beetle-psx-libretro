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
#define WO_GFX_POOL_MID  ((u32 *)0x8007e5bc)
#define WO_GFX_POOL_NEAR ((u32 *)0x8007e4f4)
#define WO_GFX_N_MID    (*(u16 *)0x8007e302)
#define WO_GFX_N_NEAR   (*(u16 *)0x8007e304)
#define WO_GFX_TEX      0x800c409cu

#define WoDrawFar   ((void (*)(u32, u32, s32))0x80010000)
#define WoDrawMid   ((void (*)(u32, u32, s32))0x80010434)
#define WoDrawNear  ((void (*)(u32, u32, u32, s32))0x80010e5c)
#define WoFacing    ((u32 (*)(u32))0x800202a0)
#define WoMatrix    ((void (*)(u32))0x8001eadc)
#define WoDrawObj   ((void (*)(u32, u32, u32))0x80012498)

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
#define WO_GFX_OBJ_RING    (WO_GFX_OBJP * 2)
#define WO_GFX_BIG_RING_N     30720
#define WO_GFX_BIG_FAR_RING_N 7680
#define WO_GFX_BIG_OBJ_RING   (0x80000 - (WO_GFX_BIG_RING_N \
      + WO_GFX_BIG_FAR_RING_N) * 10)
#define WO_GFX_SECS     2048
#define WO_GFX_OBJS     4096
#define WO_GFX_EXT      512
#define WO_GFX_ENDS     (2 * WO_GFX_WALK)
/* sections walked along the track each way at most */
#define WO_GFX_WALK     240
/* how many times the game's reach */
#define WO_GFX_REACH    3

/* the bands' reach, the game's (5,500 and 12,000) times WO_GFX_REACH, as
 * squared distances in units of 16 */
#define WO_GFX_NEAR2    (((5500 * WO_GFX_REACH) >> 4) * ((5500 * WO_GFX_REACH) >> 4))
#define WO_GFX_MID2     (((12000 * WO_GFX_REACH) >> 4) * ((12000 * WO_GFX_REACH) >> 4))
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
   u32 ends_n;
   /* the scale the view's place is set at for wo_gfx_faces (0xff: not) */
   u32 tr_shift;
   /* the rings: where each starts, how much it holds (primitives of 10
    * words; words), where it is taken next, how much the picture being
    * made has taken and may take */
   u32 *ring;
   u32 ring_n;
   u32 ring_at;
   u32 near_used;
   u32 mid_used;
   u32 near_cap;
   u32 mid_cap;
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
   /* how far (squared, units of 16) the finer bands reach: less than the
    * most while a picture finds its part too small, so that whether a
    * section is drawn finer goes by its distance alone; whether the
    * picture being made found one too small */
   u32 near_r2;
   u32 mid_r2;
   u32 near_over;
   u32 mid_over;
   u32 ext[WO_GFX_EXT];
   u32 ends[WO_GFX_ENDS];
   u8 mark[WO_GFX_SECS];
   u8 seen[WO_GFX_OBJS];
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

/* A run drawn finer than the game's band, into this code's ring: false
 * where the picture has taken its part of it */
static u32 wo_gfx_finer(u32 band, u32 sec, u32 cam, s32 n, u32 s2)
{
   struct wo_gfx *g = &wo_gfx;
   u32 buf = WO_GFX_BUF, faces = 0, i, base, need, at, used;
   u16 count;
   for (i = 0; i < (u32)n; i++)
      faces += *(u16 *)(sec + i * WO_GFX_SEC + 0x90);
   if (g->made != WO_GFX_MADE)
      return 0;
   need = faces * (band == 0 ? 16 : 4);
   if ((band == 0 ? g->near_used : g->mid_used) + need
         > (band == 0 ? g->near_cap : g->mid_cap))
   {
      if (band == 0)
         g->near_over = 1;
      else
         g->mid_over = 1;
      return 0;
   }
   if (g->ring_at + need > g->ring_n)
      g->ring_at = 0;
   at = (u32)(g->ring + 10 * g->ring_at);
   if (band == 0)
   {
      base  = WO_GFX_POOL_NEAR[buf];
      count = WO_GFX_N_NEAR;
      WO_GFX_POOL_NEAR[buf] = at;
      WO_GFX_N_NEAR = 0;
      WoDrawNear(sec, cam, s2, n);
      used = WO_GFX_N_NEAR;
      g->near_used += used;
      WO_GFX_POOL_NEAR[buf] = base;
      WO_GFX_N_NEAR = count;
   }
   else
   {
      base  = WO_GFX_POOL_MID[buf];
      count = WO_GFX_N_MID;
      WO_GFX_POOL_MID[buf] = at;
      WO_GFX_N_MID = 0;
      WoDrawMid(sec, cam, n);
      used = WO_GFX_N_MID;
      g->mid_used += used;
      WO_GFX_POOL_MID[buf] = base;
      WO_GFX_N_MID = count;
   }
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

/* A run of the game's middle (1) or far (2) band: each section in the
 * band twice the game's distances give it, or the game's */
static void wo_gfx_band(u32 sec, u32 cam, s32 n, u32 s2, u32 band)
{
   u8 want[64];
   s32 i, k;
   if (n <= 0 || n > 64)
   {
      wo_gfx_game_band(band, sec, cam, n);
      return;
   }
   if (wo_gfx.made != WO_GFX_MADE)
   {
      wo_gfx_game_band(band, sec, cam, n);
      return;
   }
   WO_GFX_FREE = 1;
   for (i = 0; i < n; i++)
   {
      u32 d = (u32)wo_gfx_dist2(sec + (u32)i * WO_GFX_SEC, cam);
      u32 w = d < wo_gfx.near_r2 ? 0 : d < wo_gfx.mid_r2 ? 1 : 2;
      want[i] = (u8)(w < band ? w : band);
   }
   WO_GFX_FREE = 0;
   for (i = 0; i < n; i = k)
   {
      u32 at = sec + (u32)i * WO_GFX_SEC;
      for (k = i + 1; k < n && want[k] == want[i]; k++)
         ;
      if (want[i] == band)
         wo_gfx_game_band(band, at, cam, k - i);
      else
      {
         WO_GFX_FREE = 1;
         if (!wo_gfx_finer(want[i], at, cam, k - i, s2))
            wo_gfx_game_band(band, at, cam, k - i);
         WO_GFX_FREE = 0;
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

/* A section's faces as the far drawer (0x80010000) makes them, each at
 * the finest scale whose corners the GTE's 16 bits hold (full, a half or
 * a quarter): all, or those the game leaves out */
static void wo_gfx_faces(struct wo_gfx *g, u32 sec, u32 cam, u32 left_out,
      const u32 *tr, u32 *ot, u32 *far)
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
      s32 c[4][3], q[4][3], m = 0;
      u32 j, k, shift, fl, xy0, xy1, xy2, xy3, sz, w, tex;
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
      if ((left_out && !shift) || shift > 2 || g->far_used >= g->far_cap)
         continue;
      for (j = 0; j < 4; j++)
         for (k = 0; k < 3; k++)
            q[j][k] = c[j][k] >> shift;
      wo_gfx_scale(g, tr, shift);
      wo_gfx_vec(q[3], 0);
      WO_GFX_RTPS();
      WO_GFX_CFC2(fl, 31);
      if (fl & WO_GFX_FLAGS)
         continue;
      WO_GFX_MFC2(xy3, 14);
      wo_gfx_vec(q[0], 0);
      wo_gfx_vec(q[1], 1);
      wo_gfx_vec(q[2], 2);
      WO_GFX_RTPT();
      WO_GFX_CFC2(fl, 31);
      if (fl & WO_GFX_FLAGS)
         continue;
      WO_GFX_MFC2(xy1, 12);
      WO_GFX_MFC2(xy0, 13);
      WO_GFX_MFC2(xy2, 14);
      WO_GFX_MFC2(sz, 19);
      if (g->far_at >= g->far_ring_n)
         g->far_at = 0;
      prim = g->far_ring + 10 * g->far_at++;
      g->far_used++;
      /* the page and palette from the face's texture's first set, the
       * corners from its second where the face says so (the far drawer
       * loads the word before it moves on: its branch's delay slot) */
      tex  = WO_GFX_TEX + face[0x0e] * 0x1f8u;
      w    = *(u32 *)tex;
      if (face[0x0f] & 4)
         tex += 0xfc;
      prim[1] = (*(const u32 *)(face + 0x10) & 0xffffffu) | 0x2c000000u;
      prim[2] = xy0;
      prim[3] = *(u16 *)(tex + 4) | (w & 0xffff0000u);
      prim[4] = xy1;
      prim[5] = *(u16 *)(tex + 6) | (w << 16);
      prim[6] = xy2;
      prim[7] = *(u16 *)(tex + 8);
      prim[8] = xy3;
      prim[9] = *(u16 *)(tex + 0x0a);
      wo_gfx_link(prim, (sz & 0xffffu) << shift, ot, far);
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

/* The track past the game's far band, and the faces of that band the game
 * leaves out */
static void wo_gfx_track(struct wo_gfx *g, u32 player, u32 view, u32 *ot,
      u32 *far)
{
   u32 cam = *(u32 *)view, sec = *(u32 *)(view + 4);
   u32 t = WO_GFX_TRACK, first = *(u32 *)(t + 0x14), count = *(u32 *)(t + 8);
   u32 set, b, i, k;
   u32 tr[3];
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
    * game left out (its lists stop where they judge the track hidden).
    * Every section passed is a place the scenery is seen from, so what of
    * it is drawn goes by how far along the track it is, not by which
    * section the camera is in. What is hidden after all is drawn over by
    * what is nearer, as the game's own is. */
   g->ext_n = g->ends_n = 0;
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
         if (g->ends_n < WO_GFX_ENDS)
            g->ends[g->ends_n++] = s;
         if (g->mark[i2] || g->ext_n >= WO_GFX_EXT)
            continue;
         g->mark[i2] = 3;
         g->ext[g->ext_n++] = s;
      }
   }
   /* the view as the far drawer sets it, its place scaled with each face */
   WoMatrix(*(u32 *)(cam + 0x44));
   WO_GFX_CFC2(tr[0], 5);
   WO_GFX_CFC2(tr[1], 6);
   WO_GFX_CFC2(tr[2], 7);
   g->tr_shift = 0;
   for (i = 0; i < count; i++)
      if (g->mark[i] == 1)
         wo_gfx_faces(g, first + i * WO_GFX_SEC, cam, 1, tr, ot, far);
   for (i = 0; i < g->ext_n; i++)
      wo_gfx_faces(g, g->ext[i], cam, 0, tr, ot, far);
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

static void wo_gfx_object(struct wo_gfx *g, u32 obj, u32 cam, u32 a2,
      u32 buf)
{
   u32 node = *(u32 *)(obj + 0x30), ot_was, prim_was;
   s32 x, y, z, r = *(s32 *)(obj + 0x34);
   /* the node's matrix made for this picture, as the scenery's loop has
    * it (0x8002041c) */
   *(s16 *)(node + 0x40) = 1;
   WoMatrix(node);
   WO_GFX_CFC2(x, 5);
   WO_GFX_CFC2(y, 6);
   WO_GFX_CFC2(z, 7);
   /* on the screen as the scenery's loop judges it: its middle, its
    * radius further, within the screen's half (160 by 120 at a depth of
    * 160) and the radius */
   z += r;
   if (z <= 0 || (x < 0 ? -x : x) > z + r
         || (y < 0 ? -y : y) > r + z - (z >> 2)
         || !wo_gfx_obj_take(g, *(u16 *)(obj + 0x20)))
      return;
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
}

/* The scenery seen from the sections within reach along the track and not
 * from the camera's section */
static void wo_gfx_scenery(struct wo_gfx *g, u32 player, u32 view,
      u32 *ot, u32 *far, u32 buf)
{
   u32 cam = *(u32 *)view, sec = *(u32 *)(view + 4), i, e, a2;
   const u32 *objs = WO_GFX_OBJECTS;
   const s16 *list = *(const s16 **)(sec + 0x1c);
   s32 n = *(s16 *)(sec + 0x20);
   for (i = 0; i < WO_GFX_OBJS; i++)
      g->seen[i] = 0;
   for (; n > 0; n--, list++)
      if ((u32)*list < WO_GFX_OBJS)
         g->seen[*list] = 1;
   a2 = (*(u32 *)(player + 0x0c) & 4) ? (u32)(s32)*(s16 *)(player + 0x68)
         : 0;
   for (e = 0; e < g->ends_n; e++)
   {
      u32 s = g->ends[e];
      list = *(const s16 **)(s + 0x1c);
      for (n = *(s16 *)(s + 0x20); n > 0; n--, list++)
      {
         u32 o = (u32)*list;
         if (o >= WO_GFX_OBJS || g->seen[o])
            continue;
         g->seen[o] = 1;
         wo_gfx_object(g, objs[o], cam, a2, buf);
      }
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
   u32 buf = WO_GFX_BUF, *ot = (u32 *)WO_GFX_OT[buf], *far;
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
      g->mid_cap  = g->ring_n >> 3;
      g->far_cap  = g->far_ring_n / 3;
      g->obj_cap  = g->obj_ring_n / 3;
      wo_gfx_fill(g->ring, g->ring_n);
      g->ring_at  = g->far_at = g->obj_at = 0;
      g->near_used = g->mid_used = g->far_used = g->obj_used = 0;
      g->half     = 0;
      g->tmp_used = 0;
      g->far_k    = 0;
      g->near_r2  = WO_GFX_NEAR2;
      g->mid_r2   = WO_GFX_MID2;
      g->made     = WO_GFX_MADE;
   }
   else
   {
      /* this picture's finer bands are drawn: their reach for the next */
      wo_gfx_reach(&g->near_r2, WO_GFX_NEAR2, g->near_over,
            g->near_used, g->near_cap);
      wo_gfx_reach(&g->mid_r2, WO_GFX_MID2, g->mid_over,
            g->mid_used, g->mid_cap);
   }
   g->near_over = g->mid_over = 0;
   g->far_k = (g->far_k + 1) % WO_GFX_FAR_OTS;
   far = g->far_ot[g->far_k];
   wo_gfx_clear(far, WO_GFX_FAR_N);
   g->ends_n = 0;
   wo_gfx_track(g, player, view, ot, far);
   wo_gfx_scenery(g, player, view, ot, far, buf);
   /* after the sky's entry, before every other */
   far[0] = ot[WO_GFX_OT_LAST] & 0xffffffu;
   ot[WO_GFX_OT_LAST] = (ot[WO_GFX_OT_LAST] & 0xff000000u)
         | ((u32)&far[WO_GFX_FAR_N - 1] & 0xffffffu);
   /* the next picture's parts */
   g->near_used = g->mid_used = g->far_used = g->obj_used = 0;
   WO_GFX_FREE = 0;
}
