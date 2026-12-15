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
 *   drawer in patch memory, which keeps of each face only what the game
 *   left out for its depth: past bucket BR_GFX_NEAR - 1, out to twice
 *   the game's distance. What the game draws is the game's, drawn in its
 *   time, and what its lists judge hidden nearer stays hidden;
 * - the view's depth row and the GTE's H are halved while it draws, so
 *   the depth stays in the GTE's 16 bits and the picture is the same:
 *   H / Z, the projection and the depth cue, are unchanged, and the
 *   drawer's and its tests' distances are doubled with it;
 * - the faces go into a table of this code's own, BR_GFX_FAR_N buckets of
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
 * (patch_manager.h): 2 while the view's depth is halved */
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
#define FAR_N         BR_GFX_FAR_N
#define FAR_WORDS     (FAR_N + 1u)
#define FAR_TABLES    4u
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

/* A block is drawn here when some face of it can be in the far table:
 * its vertices' depths (the view's depth of its place, and at most its
 * reach more or less, its vertices' farthest from its place) reach from
 * NEAR_DEPTH to FAR_DEPTH. A face is taken from an average depth of about
 * 45,936 (BR_GFX_NEAR at the game's 8 a bucket) to one of about 111,400
 * (BR_GFX_FAR_N buckets of 64 on); each with a margin for the view's
 * halved row's rounding */
#define NEAR_DEPTH    45700
#define FAR_DEPTH     111700

/* the blocks' bounds, worked out once for a track (block_bound) */
#define REACH_MOST    1024u
#define REACH         ((s16 *)BR_GFX_REACH)

#define GFX_MADE      (0x47470000u ^ DRAWER_WORDS ^ (BR_GFX_WATCH_N << 12))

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
   s16 rot[3];
   s16 yaw[3];
};

/* generate.py's GFX_STATE_WORDS, zeroed as the patch is put in, and
 * GFX_KEEP after them */
typedef char br_gfx_fits[sizeof(struct br_gfx) <= 1024 ? 1 : -1];

extern struct br_gfx br_gfx;
#define g (&br_gfx)

void br_gfx_map3(void);
void br_gfx_map4(void);
void br_gfx_gte_save(u32 *buf);
void br_gfx_gte_load(u32 *buf);
u32 br_gfx_h_get(void);
void br_gfx_h_set(u32 h);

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
   for (i = 0; i < BR_GFX_WATCH_N; i++)
      g->watch[i] = src[br_gfx_watch_at[i]];
}

static int copy_current(void)
{
   const u32 *src = (const u32 *)BR_GFX_DRAWER;
   u32 i;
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

/* the depth row of a matrix (its shorts 6..8) halved, rounding */
static void halve_row(u32 m, s16 *keep)
{
   u32 k;
   for (k = 0; k < 3; k++)
   {
      s32 v = V16(m + 12 + 2 * k);
      keep[k] = (s16)v;
      V16(m + 12 + 2 * k) = (s16)((v + (v > 0)) >> 1);
   }
}

static void restore_row(u32 m, const s16 *keep)
{
   u32 k;
   for (k = 0; k < 3; k++)
      V16(m + 12 + 2 * k) = keep[k];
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

/* the view's depth of a block's bound's middle (the view's row as the
 * game has it, not yet halved: g->rot) */
static s32 block_depth(u32 rec, const s16 *bound)
{
   s32 dx = (S32(rec + 0) + bound[0] - S32(BR_GFX_CAM_X)) >> 2;
   s32 dy = (S32(rec + 4) + bound[1] - S32(BR_GFX_CAM_X + 4)) >> 2;
   s32 dz = (S32(rec + 8) + bound[2] - S32(BR_GFX_CAM_Z)) >> 2;
   return (dx * g->rot[0] + dy * g->rot[1] + dz * g->rot[2]) >> 10;
}

/* gfx.S's entries call it in a free section: fps 1 for FPS Unlock's
 * pictures between ticks */
void br_gfx_far(u32 fps);
void br_gfx_far(u32 fps)
{
   u32 *ot = (u32 *)V32(BR_GFX_OT_PTR), *far, b, used, h, k, place, area;
   u32 table, base;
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
   br_gfx_gte_save(g->gte);
   halve_row(BR_GFX_VIEW_ROT, g->rot);
   halve_row(BR_GFX_YAW, g->yaw);
   h = br_gfx_h_get();
   br_gfx_h_set(h >> 1);
   GEOMETRY_SCALE = 2;

   /* a table: its end's tag (where it is linked out), then the buckets,
    * nearest first */
   place = fps ? PLACE_FPS : (u32)ot == OT_SECOND;
   far = (u32 *)BR_GFX_FAR + place * FAR_WORDS;
   area = BR_GFX_RING + place * AREA_BYTES;
   for (k = 1; k < FAR_WORDS; k++)
      far[k] = (u32)&far[k - 1] & DMA_ADDRESS;
   g->cur_f = (u32)&far[1];

   g->cursor = area;
   for (b = 0; b < g->blocks
         && g->cursor + BR_GFX_BLOCK_MOST <= area + AREA_BYTES; b++)
   {
      u32 rec = base + ((V32(table + 4 * b) >> 2) << 2);
      if (b < REACH_MOST)
      {
         s32 z = block_depth(rec, &REACH[4 * b]), r = REACH[4 * b + 3];
         if (z + r < NEAR_DEPTH || z - r > FAR_DEPTH)
            continue;
      }
      ((drawer_t)COPY)(b);
   }
   used = g->cursor - area;

   GEOMETRY_SCALE = 1;
   restore_row(BR_GFX_YAW, g->yaw);
   restore_row(BR_GFX_VIEW_ROT, g->rot);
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
         if (link - (BR_GFX_FAR & DMA_ADDRESS) < FAR_TABLES * FAR_WORDS * 4u)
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
      *at = (*at & 0xff000000u) | ((u32)&far[FAR_WORDS - 1] & DMA_ADDRESS);
   }
}
