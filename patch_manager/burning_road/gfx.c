/* Burning Road, every version: Graphics Enhancements, the track drawn
 * twice as far (the models' distance is gfx.S's stubs, which generate.py
 * makes: see the README).
 *
 * The track is a set of blocks (each a record of faces, its place at
 * +12/+16 and its radius at +20). The ground is cut into cells of about
 * 10,816 by 7,088 units, and each cell lists the blocks that can be seen
 * from it, out to about 48,000 units. The game's routine (BR_TICK_DRAW2)
 * draws the camera's cell's list with its block drawer (BR_GFX_DRAWER),
 * which leaves out a block whose centre is past 48,000 units less its
 * radius, and a face past bucket 5,743 of the 6,000-entry ordering table
 * (an average depth of about 46,000): the GTE's depth is 16 bits, and
 * the table ends there.
 *
 * Here, after the game's routine, in a free section:
 *
 * - every block of the track is drawn again by a copy of the game's
 *   drawer in patch memory. The cell's list can leave out whole blocks
 *   before the game's face cutoff. Start the far table early enough to
 *   cover them, behind everything the game draws;
 * - the whole view rotation is at quarter scale. Both screen axes
 *   fit the GTE's signed 16-bit IR registers as well as depth fitting
 *   SZ. Projection keeps the same X/Z and Y/Z. The separate level
 *   heading for the block test is at half scale to double its reach;
 * - the faces go into a table of this code's own, BR_GFX_BUCKETS buckets of
 *   8 of the game's, linked in first in the entry after the backdrop's
 *   (0x176e), so after the backdrop and before every other, and their
 *   primitives into an area of this code's own (one for each of the
 *   race's two tables, one for FPS Unlock's pictures between ticks);
 * - the console's RAM, the GTE and the view are put back as the game
 *   left them; only the link to the far table is new.
 *
 * The copy is made from the game's drawer as the other patches have it
 * (Geometry Correction's and Road Texture Correction's words), and made
 * again when one of those words changes. In it: the game's jumps within
 * it lead within the copy, its primitive cursor is this code's, each of
 * the six depth sites' sra calls gfx.S's br_gfx_map3/br_gfx_map4, and
 * each test of the bucket against 5,743 passes any bucket but 0.
 *
 * Built for the R3000 by generate.py with each version's addresses
 * (BR_GFX_*), kept in patch memory. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

/* Geometry Correction (Internal)'s factor for the depths projected
 * (patch_manager.h): 4 while drawing at quarter scale */
#define GEOMETRY_SCALE (*(volatile u32 *)0x1f802070)

#define V16(a)        (*(volatile s16 *)(a))
#define V32(a)        (*(volatile u32 *)(a))
#define S32(a)        (*(volatile s32 *)(a))

/* the game's ordering table: 0x1770 entries, the backdrop's the last */
#define OT_LAST       0x176fu
#define DMA_ADDRESS   0x00ffffffu

/* the copy's words: the game's drawer, BR_GFX_DRAWER_END - BR_GFX_DRAWER */
#define DRAWER_WORDS  ((BR_GFX_DRAWER_END - BR_GFX_DRAWER) / 4u)

/* br_gfx_map3 and br_gfx_map4's ends of the game's table */
#define FAR_WORDS     (BR_GFX_FAR_N + 1u)
typedef char far_words_aligned[(FAR_WORDS & (FAR_WORDS - 1u)) == 0 ? 1 : -1];

/* Where a pass's table and primitives go: the race's two ordering tables
 * each have their own (the game draws a tick's table at the next tick's
 * flip, after FPS Unlock's pictures and while the other is built), and
 * FPS Unlock's pictures between ticks one more (each is drawn as it is
 * made, in its free section). A block's faces take at most
 * BR_GFX_BLOCK_MOST bytes; a pass stops short of its area's end */
#define PLACES        3u
#define PLACE_FPS     2u
#define AREA_BYTES    (BR_GFX_RING_BYTES / PLACES & ~15u)
#define OT_SECOND     (BR_GFX_OT_FIRST + 4u * (OT_LAST + 1u))

/* A camera can be half a cell diagonal ahead of the cell centre. Keep
 * blocks reaching that much short of the game's face cutoff. Allow the
 * other half for faces on the near side of such a block (BR_GFX_NEAR).
 * Include a margin for rounding the scaled depth row at either end. */
#define NEAR_DEPTH    (45700 - (s32)BR_GFX_OVERLAP * 32)
#define FAR_DEPTH     111700

/* the blocks' bounds, worked out once for a track (block_bound) */
#define REACH_MOST    1024u
#define REACH         ((s16 *)BR_GFX_REACH)

/* Rebuild the cached drawer and bounds on loading an older state,
 * even if the track and the other patches' words have not changed. */
#define GFX_MADE      (0x47470002u ^ DRAWER_WORDS ^ (BR_GFX_WATCH_N << 12) \
                       ^ BR_GFX_REACH)

typedef void (*drawer_t)(u32);
#define COPY          ((u32 *)BR_GFX_COPY)

struct br_gfx
{
   u32 made;
   u32 param;
   /* the far table this pass draws into (gfx.S) and the copy's cursor */
   u32 cur_f;
   u32 cursor;
   /* the track's blocks, counted for the lists at blocks_lists */
   u32 blocks;
   u32 blocks_lists;
   u32 blocks_table;
   /* the block table the bounds (REACH) were worked out for */
   u32 bounds_table;
   /* FPS Unlock's count of ticks it made pictures for (BR_GFX_COVER), as
    * the race's last pass saw it */
   u32 cover_seen;
   /* the drawer's words the other patches write, as the copy has them */
   u32 watch[BR_GFX_WATCH_N];
   /* what is put back */
   u32 gte[64];
   u32 xyz[BR_GFX_XYZ_WORDS];
   u32 vec[3];
   u32 tr_a[3];
   u32 tr_b[3];
   u32 word_a;
   u32 word_b;
   s16 rot[9];
   s16 yaw[9];
};

/* generate.py's GFX_STATE_WORDS, zeroed as the patch is put in, and
 * GFX_KEEP after them */
typedef char br_gfx_fits[sizeof(struct br_gfx) <= 1024 ? 1 : -1];

extern struct br_gfx br_gfx;
#define g (&br_gfx)

void br_gfx_map3(void);
void br_gfx_map4(void);
void br_gfx_quad(void);
void br_gfx_gte_begin(u32 *buf);
void br_gfx_gte_load(u32 *buf);

#include "gfx_sites.h"

static u32 jal_to(u32 to)
{
   return 0x0c000000u | ((to >> 2) & 0x03ffffffu);
}

/* %hi and %lo of an address, as lui and a load or store take them */
static u32 hi16(u32 a)
{
   return ((a + 0x8000u) >> 16) & 0xffffu;
}

static void make_copy(void)
{
   const u32 *src = (const u32 *)BR_GFX_DRAWER;
   u32 *dst = COPY, i, cursor = (u32)&g->cursor;
   for (i = 0; i < DRAWER_WORDS; i++)
   {
      u32 w = src[i];
      if ((w >> 26) == 2)
      {
         u32 to = ((w & 0x03ffffffu) << 2) | (BR_GFX_DRAWER & 0xf0000000u);
         if (to >= BR_GFX_DRAWER && to < BR_GFX_DRAWER_END)
            w = 0x08000000u | ((((u32)dst + (to - BR_GFX_DRAWER)) >> 2)
                  & 0x03ffffffu);
      }
      dst[i] = w;
   }
   /* lui; lw t3 of the cursor, and lui at; sw t3 of it */
   for (i = 0; i < 2; i++)
   {
      u32 at = br_gfx_cursor_at[i];
      dst[at] = (dst[at] & 0xffff0000u) | hi16(cursor);
      dst[at + 1] = (dst[at + 1] & 0xffff0000u) | (cursor & 0xffffu);
   }
   for (i = 0; i < 6; i++)
   {
      dst[br_gfx_depth_at[i]] = jal_to(br_gfx_depth_shift[i] == 1
            ? (u32)br_gfx_map3 : (u32)br_gfx_map4);
      dst[br_gfx_test_at[i]] = (dst[br_gfx_test_at[i]] & 0xffff0000u)
            | 0xffffu;
   }
   /* The type 7 faces account for most of the distant track. Keep
    * their projection and depth sum in registers (gfx.S). */
   dst[BR_GFX_QUAD / 4] = jal_to((u32)br_gfx_quad);
   dst[BR_GFX_QUAD / 4 + 1] = 0;
   for (i = 0; i < BR_GFX_WATCH_N; i++)
      g->watch[i] = src[br_gfx_watch_at[i]];
}

static int copy_current(void)
{
   const u32 *src = (const u32 *)BR_GFX_DRAWER;
   u32 i;
   /* A state can carry the previous build's jump into patch memory. */
   if (COPY[BR_GFX_QUAD / 4] != jal_to((u32)br_gfx_quad))
      return 0;
   for (i = 0; i < BR_GFX_WATCH_N; i++)
      if (g->watch[i] != src[br_gfx_watch_at[i]])
         return 0;
   return 1;
}

static void block_bound(u32 rec, s16 *out);

/* the blocks the cells' lists name: one past the highest, and their reach */
static void count_blocks(void)
{
   const u32 *cells = (const u32 *)V32(BR_GFX_CELL_LISTS);
   const s16 *lists = (const s16 *)V32(BR_GFX_LISTS);
   s32 cz = S32(BR_GFX_CELL_Z), w = S32(BR_GFX_GRID_W);
   u32 n, c, most = 0;
   g->blocks = 0;
   g->blocks_lists = (u32)lists;
   g->blocks_table = V32(BR_GFX_BLOCK_TABLE);
   if (!cells || !lists || cz <= 0 || w <= 0 || w > 256)
      return;
   n = (u32)(((S32(BR_GFX_ZMAX) - S32(BR_GFX_ZMIN)) / cz + 1) * w);
   if (n > 4096)
      return;
   for (c = 0; c < n; c++)
   {
      const s16 *at = lists + cells[c];
      u32 k;
      for (k = 0; k < 1024 && at[k] >= 0; k++)
         if ((u32)at[k] + 1 > most)
            most = (u32)at[k] + 1;
   }
   g->blocks = most;
   g->bounds_table = 0;
}

static void make_bounds(void)
{
   u32 table = V32(BR_GFX_BLOCK_TABLE), base = V32(BR_GFX_BLOCK_BASE), b;
   for (b = 0; b < g->blocks && b < REACH_MOST; b++)
      block_bound(base + ((V32(table + 4 * b) >> 2) << 2), &REACH[4 * b]);
   g->bounds_table = table;
}

/* Scale both the block's origin and the vertices about it. Rounding
 * either sign to nearest keeps opposite directions symmetric. */
static void scale_matrix(u32 m, s16 *keep, u32 shift)
{
   u32 k;
   for (k = 0; k < 9; k++)
   {
      s32 v = V16(m + 2 * k);
      keep[k] = (s16)v;
      V16(m + 2 * k) = (s16)((v + (1 << (shift - 1)) - (v < 0)) >> shift);
   }
}

static void restore_matrix(u32 m, const s16 *keep)
{
   u32 k;
   for (k = 0; k < 9; k++)
      V16(m + 2 * k) = keep[k];
}

static void keep_ram(int back)
{
   u32 k, vec = V32(BR_GFX_VEC_PTR), tr_a = V32(BR_GFX_STRUCT_A) + 20,
       tr_b = V32(BR_GFX_STRUCT_B) + 20;
   for (k = 0; k < BR_GFX_XYZ_WORDS; k++)
   {
      if (back)
         V32(BR_GFX_XYZ + 4 * k) = g->xyz[k];
      else
         g->xyz[k] = V32(BR_GFX_XYZ + 4 * k);
   }
   for (k = 0; k < 3; k++)
   {
      if (back)
      {
         V32(vec + 4 * k) = g->vec[k];
         V32(tr_a + 4 * k) = g->tr_a[k];
         V32(tr_b + 4 * k) = g->tr_b[k];
      }
      else
      {
         g->vec[k] = V32(vec + 4 * k);
         g->tr_a[k] = V32(tr_a + 4 * k);
         g->tr_b[k] = V32(tr_b + 4 * k);
      }
   }
   if (back)
   {
      V32(BR_GFX_WORD_A) = g->word_a;
      V32(BR_GFX_WORD_B) = g->word_b;
   }
   else
   {
      g->word_a = V32(BR_GFX_WORD_A);
      g->word_b = V32(BR_GFX_WORD_B);
   }
}

/* a block's bound (REACH, 4 halfwords a block): the middle of its
 * vertices' box (shorts at +28, 8 bytes each, +24 of them), from its
 * place, and the farthest of them from that middle, rounded up */
static void block_bound(u32 rec, s16 *out)
{
   u32 n = V32(rec + 24), k, most = 0, r = 0, step;
   const s16 *v = (const s16 *)(rec + 28);
   s32 lo[3] = {32767, 32767, 32767}, hi[3] = {-32768, -32768, -32768}, c[3];
   out[3] = (s16)0x7fff;
   out[0] = out[1] = out[2] = 0;
   if (!n || n > 8192)
      return;
   for (k = 0; k < n; k++)
   {
      u32 i;
      for (i = 0; i < 3; i++)
      {
         if (v[4 * k + i] < lo[i])
            lo[i] = v[4 * k + i];
         if (v[4 * k + i] > hi[i])
            hi[i] = v[4 * k + i];
      }
   }
   for (k = 0; k < 3; k++)
      c[k] = (lo[k] + hi[k]) >> 1;
   for (k = 0; k < n; k++, v += 4)
   {
      u32 x = (u32)(v[0] - c[0] < 0 ? c[0] - v[0] : v[0] - c[0]);
      u32 y = (u32)(v[1] - c[1] < 0 ? c[1] - v[1] : v[1] - c[1]);
      u32 z = (u32)(v[2] - c[2] < 0 ? c[2] - v[2] : v[2] - c[2]);
      u32 d;
      /* in 4ths, so three squares of up to 65535 fit */
      x = (x + 3) >> 2;
      y = (y + 3) >> 2;
      z = (z + 3) >> 2;
      d = x * x + y * y + z * z;
      if (d > most)
         most = d;
   }
   /* the root, rounded up */
   for (step = 1u << 15; step; step >>= 1)
      if ((r + step) * (r + step) <= most)
         r += step;
   if (r * r < most)
      r++;
   /* back from 4ths */
   r *= 4;
   if (r + 1 >= 0x7fff)
      return;
   out[0] = (s16)c[0];
   out[1] = (s16)c[1];
   out[2] = (s16)c[2];
   out[3] = (s16)(r + 1);
}

/* Allow four extra pixels and 512 units for matrix rounding. */
static int within_width(s32 x, s32 z, s32 r, s32 h)
{
   return ((x < 0 ? -x : x) - r) * h <= (z + r + 512) * 164;
}

/* In the game's own units, before scaling. The level-heading test in
 * the drawer can accept an entire hillside to either side in a turn:
 * its projected X saturates. Test the actual view and the block's
 * full extent before doing any of its transforms. */
static int in_range(u32 rec, const s16 *bound, s32 h)
{
   s32 dx = (S32(rec) + bound[0] - S32(BR_GFX_CAM_X)) >> 2;
   s32 dy = (S32(rec + 4) + bound[1] - S32(BR_GFX_CAM_X + 4)) >> 2;
   s32 dz = (S32(rec + 8) + bound[2] - S32(BR_GFX_CAM_Z)) >> 2;
   s32 z = (dx * g->rot[6] + dy * g->rot[7] + dz * g->rot[8]) >> 10;
   s32 r = bound[3], x;
   if (z + r < NEAR_DEPTH || z - r > FAR_DEPTH)
      return 0;
   if (!h)
      return 1;
   x = (dx * g->rot[0] + dy * g->rot[1] + dz * g->rot[2]) >> 10;
   return within_width(x, z, r, h);
}

/* A windmill's tower is track, but its blades are a turning model.
 * The race has already transformed the model's centre this picture.
 * Draw its distant faces with the same camera and buckets as the tower.
 * Only admit a single part made entirely of type 5 quads: it is their
 * bucket calculation that br_gfx_turn_depth redirects. */
static void draw_windmills(u32 end, s32 h)
{
   u32 node, count = 0, i, saved = 0;
   u32 cursor = V32(BR_GFX_CURSOR), ot = V32(BR_GFX_OT_PTR);
   u32 rotation = V32(BR_GFX_STRUCT_A);
   u32 light = BR_GFX_OT_FIRST - 0x20, colour = BR_GFX_OT_FIRST - 0x4c;
   u32 matrices[15];
   s16 pick[4];

   /* Only the beginner course has windmills, in either direction. */
   if (V16(BR_GFX_COURSE))
      return;
   node = V32(BR_GFX_OBJECTS);
   for (; node && count++ < 256; node = V32(node + 4))
   {
      u32 model, mesh, faces, n, drawn, copy[29];
      s32 x, z, radius;
      if (V32(node + 8) != 5)
         continue;
      model = V32(node + 12);
      if (!model || !(V16(model + 88) & 1))
         continue;
      mesh = V32(model + 80);
      if (!mesh || V32(model + 92) || V32(model + 96))
         continue;
      /* The game sets bit 1 when the model reaches its face loop.
       * It can reject the whole model at the sides of a wide view
       * (|x| + |z| > 60000). Then allow the track's full overlap. */
      drawn = V16(model + 88) & 2;
      z = S32(model + 72);
      radius = S32(mesh + 48);
      if (z + radius < (drawn ? 45700 : NEAR_DEPTH) || z - radius > FAR_DEPTH)
         continue;
      x = S32(model + 64);
      if (h && !within_width(x, z, radius, h))
         continue;
      faces = V32(mesh + 40);
      if (!faces || g->cursor >= end)
         continue;
      n = V32(faces) >> 16;
      if (!n || n > (end - g->cursor) / 40)
         continue;
      for (i = 0; i < n && V16(faces + i * 40) == 5; i++)
         ;
      if (i != n || V16(faces + n * 40) != 6)
         continue;
      if (!saved)
      {
         /* The light picker and the model drawer also change three
          * matrices and the object's light selection. keep_ram covers
          * the translation vectors as it does for the track. */
         pick[0] = V16(BR_GFX_CURSOR + 0x34);
         for (i = 0; i < 3; i++)
            pick[i + 1] = V16(BR_GFX_OT_PTR + 0x10 + 2 * i);
         for (i = 0; i < 5; i++)
         {
            matrices[i] = V32(rotation + 4 * i);
            matrices[i + 5] = V32(light + 4 * i);
            matrices[i + 10] = V32(colour + 4 * i);
         }
         /* The drawer adds 256 words to the table before linking. */
         V32(BR_GFX_OT_PTR) = g->cur_f - 1024;
         V32(BR_GFX_CURSOR) = g->cursor;
         saved = 1;
      }
      /* Keep the game's rotation, flags and transformed centre intact.
       * Append the first depth to draw, in br_gfx_map3's units. */
      for (i = 0; i < 28; i++)
         copy[i] = V32(model + 4 * i);
      copy[28] = drawn ? 5743 / 2 - 8 : BR_GFX_NEAR;
      ((drawer_t)BR_GFX_PICK)((u16)V16(node + 16));
      ((drawer_t)BR_GFX_TURN)((u32)copy);
      g->cursor = V32(BR_GFX_CURSOR);
   }
   if (saved)
   {
      V32(BR_GFX_OT_PTR) = ot;
      V32(BR_GFX_CURSOR) = cursor;
      V16(BR_GFX_CURSOR + 0x34) = pick[0];
      for (i = 0; i < 3; i++)
         V16(BR_GFX_OT_PTR + 0x10 + 2 * i) = pick[i + 1];
      for (i = 0; i < 5; i++)
      {
         V32(rotation + 4 * i) = matrices[i];
         V32(light + 4 * i) = matrices[i + 5];
         V32(colour + 4 * i) = matrices[i + 10];
      }
   }
}

/* gfx.S's entries call it in a free section: fps 1 for FPS Unlock's
 * pictures between ticks */
void br_gfx_far(u32 fps);
void br_gfx_far(u32 fps)
{
   u32 *ot = (u32 *)V32(BR_GFX_OT_PTR), *far, b, used, k, place, area;
   u32 table, base, h, scale;
   /* What is not shown is not drawn. FPS Unlock's projection of the
    * tick again, which only the tick's own picture needs (BR_GFX_SKIP);
    * and the tick's own picture while FPS Unlock makes the pictures
    * between ticks, which show in its place: its count of ticks it made
    * pictures for (BR_GFX_COVER) has gone on since the race's last
    * pass */
   if (fps && V32(BR_GFX_SKIP))
      return;
   if (!fps)
   {
      u32 cover = V32(BR_GFX_COVER), seen = g->cover_seen;
      g->cover_seen = cover;
      if (cover != seen && g->made == GFX_MADE)
         return;
   }
   if (g->made != GFX_MADE)
   {
      make_copy();
      g->blocks_lists = 0;
      g->made = GFX_MADE;
   }
   else if (!copy_current())
      make_copy();
   if (!ot || V32(BR_GFX_LISTS) != g->blocks_lists
         || V32(BR_GFX_BLOCK_TABLE) != g->blocks_table)
      count_blocks();
   table = V32(BR_GFX_BLOCK_TABLE);
   base = V32(BR_GFX_BLOCK_BASE);
   if (table && g->bounds_table != table)
      make_bounds();
   if (!ot || !g->blocks || !table || !V32(BR_GFX_VEC_PTR)
         || !V32(BR_GFX_STRUCT_A) || !V32(BR_GFX_STRUCT_B))
      return;
   keep_ram(0);
   br_gfx_gte_begin(g->gte);
   /* With no patch scale the frontend may have its own widescreen
    * setting. Leave the horizontal test to the game in that case. */
   scale = V32(BR_GFX_WS + 16);
   h = g->gte[32 + 26] & 0xffffu;
   h = V32(BR_GFX_WS) && scale <= 65536u && h <= 512u
         && g->gte[32 + 24] == 160u << 16 ? (h * scale) >> 16 : 0;
   scale_matrix(BR_GFX_VIEW_ROT, g->rot, 2);
   scale_matrix(BR_GFX_YAW, g->yaw, 1);
   GEOMETRY_SCALE = 4;

   /* a table: its end's tag (where it is linked out), then the buckets,
    * nearest first */
   place = fps ? PLACE_FPS : (u32)ot == OT_SECOND;
   far = (u32 *)BR_GFX_FAR + place * FAR_WORDS;
   area = BR_GFX_RING + place * AREA_BYTES;
   for (k = 1; k <= BR_GFX_BUCKETS; k++)
      far[k] = (u32)&far[k - 1] & DMA_ADDRESS;
   g->cur_f = (u32)&far[1];

   g->cursor = area;
   for (b = 0; b < g->blocks
         && g->cursor + BR_GFX_BLOCK_MOST <= area + AREA_BYTES; b++)
   {
      u32 rec = base + ((V32(table + 4 * b) >> 2) << 2);
      if (b < REACH_MOST && !in_range(rec, &REACH[4 * b], (s32)h))
         continue;
      ((drawer_t)COPY)(b);
   }
   draw_windmills(area + AREA_BYTES, (s32)h);
   used = g->cursor - area;

   GEOMETRY_SCALE = 1;
   restore_matrix(BR_GFX_YAW, g->yaw);
   restore_matrix(BR_GFX_VIEW_ROT, g->rot);
   br_gfx_gte_load(g->gte);
   keep_ram(1);

   /* first in the entry after the backdrop's: after the backdrop, whatever
    * puts it in, and before the rest of the table */
   if (used)
   {
      u32 *at = &ot[OT_LAST - 1], *p = at;
      /* A table this code linked in before, and that is drawn into again
       * without being cleared (FPS Unlock puts the tick's RAM back for
       * each picture between ticks, this code's link with it), is taken
       * out: the entry's own words go on after it */
      for (k = 0; k < 4096; k++)
      {
         u32 link = *p & DMA_ADDRESS;
         if (link - (BR_GFX_FAR & DMA_ADDRESS) < PLACES * FAR_WORDS * 4u)
         {
            u32 end = ((u32 *)(0x80000000u
                  | (link & ~(FAR_WORDS * 4u - 1u))))[0];
            *p = (*p & 0xff000000u) | end;
            continue;
         }
         if (link == ((u32)&ot[OT_LAST - 2] & DMA_ADDRESS) || link >= 0x800000u)
            break;
         p = (u32 *)(0x80000000u | link);
      }
      far[0] = *at & DMA_ADDRESS;
      *at = (*at & 0xff000000u) | ((u32)&far[BR_GFX_BUCKETS] & DMA_ADDRESS);
   }
}
