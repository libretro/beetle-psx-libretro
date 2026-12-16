/* Ridge Racer (SCUS-94300): the course drawn twice as far.
 *
 * The course is a grid of 32 by 32 cells of 2048 units. Each picture the
 * game (0x800123b0) takes the camera's cell and the sixteenth of a turn
 * it faces, and walks a fan of 64 cells for that sixteenth (a table of
 * offsets at 0x80056d64), nine cells deep. A cell is drawn when it is on
 * the grid, its zone (a letter of the course's map, 0x80015254) is the
 * camera's or the next or the one before, and it has a block. The cells
 * drawn are a list of 64 entries at 0x801db060 (the cell's place before
 * the camera, then its block, -1 for none) that the course's three passes
 * draw (0x80034038, 0x800340cc, 0x800344e8), and a bit for each in a word
 * for each row at 0x801dbb2c that what stands by the course is drawn by
 * (0x80015b90, 0x800129e0).
 *
 * What is drawn ends sooner than the fan, at a depth: every quad is left
 * out where its depth, shifted down by the ordering table's shift (ctx
 * +0x20, 5), comes to 447 (0x1bf), which is just short of the most the
 * GTE's 16 bits of depth hold (65535 over four). So reaching further takes
 * more than more cells.
 *
 * Here the game's list and bits are made by the game, as ever. The fan
 * is then walked again twice as deep and as wide (to 14 cells either way,
 * which what stands by the course has room for: its place before the
 * camera is made in 16 bits, 0x80012148), with the zones reaching further
 * either way, and the cells that pass and the game left out are drawn
 * after the game's passes, by the same passes and the same routines for
 * what stands by them (with bits of their own, the game's put back after),
 * through the words the game calls them by: where FPS Unlock leaves a
 * pass out, it is left out for these too. That is all done in a free
 * section: the game's own work, and its time, are the game's.
 *
 * What the walk finds of the fan depends on the camera's cell, the
 * sixteenth it faces and its zone alone, with each cell's zone a byte of
 * the course's map: it is worked out again only when one of those
 * changes, and each picture only the game's own cells are taken out and
 * the rest turned before the camera.
 *
 * Past that depth, the course, what stands by it and the cars are drawn
 * again
 * before the game's own, with the view at half its scale: what the GTE
 * projects is the same and every depth half, so the GTE holds twice as
 * far and the game's edge is twice as far. That is a block of the
 * picture of its own, drawn into an ordering table of the patch's
 * (rr_gfx_cull.S keeps only what lies past the game's edge there, or
 * just short of it: the game draws over those), which goes in the game's at its next to
 * farthest place: after the sky, which is in the farthest, and before
 * the course, which is never that far. The game's own drawing, and all it
 * keeps, is as without the patch: the view, the ordering table and the
 * shift are the game's again before the hook returns.
 *
 * Built for the R3000 and kept in patch memory; see build.sh. */

#include <stddef.h>

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef signed char s8;
typedef unsigned char u8;

/* the game's: a cell's zone, the passes, the far colour, what stands by
 * the course, the cars (the race's handler draws them as this does), the
 * view into the GTE, an ordering table cleared */
#define CellZone    ((s32 (*)(s32, s32))RRA_CELLZONE)
#define CellsDraw   ((void (*)(void))RRA_CELLSDRAW)
#define Pass0       ((u32 (*)(u32, u32, s32 *, s32))RRA_PASS0)
typedef u32 (*rr_gfx_pass_t)(u32, u32, s32 *, s32);
#define SetFarColor ((void (*)(u32, u32, u32))RRA_SETFARCOLOR)
#define RoadsideDraw ((void (*)(void))RRA_ROADSIDEDRAW)
#define SceneryDraw  ((void (*)(void))RRA_SCENERYDRAW)
#define CarsDraw     ((void (*)(void))RRA_CARSDRAW)
#define SetRotMatrix ((void (*)(const s16 *))RRA_SETROTMATRIX)
#define ClearOTag   ((void (*)(u32 *, u32))RRA_CLEAROTAG)

#define FAN         ((const s8 *)RRA_FAN)
#define CAM_X       (*(s32 *)RRA_CAM_X)
#define CAM_Y       (*(s32 *)RRA_CAM_Y)
#define CAM_Z       (*(s32 *)RRA_CAM_Z)
#define CAM_YAW     (*(s32 *)RRA_CAM_YAW)
#define VIEW        ((s16 *)RRA_VIEWS16)
#define COURSE      (*(s32 *)RRA_COURSE)
#define ZONES(c)    (*(s32 *)(RRA_ZONES + (c) * 8))
/* the course's map CellZone reads */
#define ZMAP(c)     (*(u32 *)(RRA_ZONES + 4 + (c) * 8))
#define BLOCKS      (*(const s16 **)RRA_BLOCKS)
#define ROWS        ((u32 *)RRA_ROWS)
#define LIST        ((s32 *)RRA_LIST)
#define LIST_SIZE   64
#define PRIM_NEXT   (*(u32 *)0x1f800000)
/* PATCH_MANAGER_FREE_PORT of patch_manager.h: 1 opens a free section, in
 * which the game's routines called here take none of the console's time,
 * 0 closes it. FPS Unlock opens none in this game */
#define FREE        (*(volatile u32 *)0x1f802068)
/* FPS Unlock's word: the frame buffer's address with bit 0 set while the
 * picture being drawn is one it draws again and throws this one away */
#define GFX_SKIP    (*(volatile u32 *)(RRA_REAL_PHASE - RRA_GFX_SKIP_BACK))
/* PATCH_MANAGER_GEOMETRY_SCALE_PORT of patch_manager.h: the factor the
 * depths projected from now on are to the game's view's, for the core's
 * Geometry Correction */
#define GEOMETRY_SCALE (*(volatile u32 *)0x1f802070)
#define CTX         0x1f800038u
#define CTX_OT      (*(u32 *)CTX)
/* the frame being drawn: its ordering table from +0x70, 704 places, its
 * primitives from +0xb70 to its end; the game has two */
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define FRAME0      RRA_FRAME0
#define FRAME_OT    0x70u
#define FRAME_SIZE  142324u
#define OT_SIZE     704

/* The blocks whose reach is kept, and the unit it is kept in */
#define RAD_MAX     512
#define RAD_UNIT    512
/* The blocks' table: a block is 32 bytes, its three passes' quads at +0,
 * +4 and +8, so many at +0xc, +0xe and +0x10; a quad is 40 bytes, its
 * four corners first, three 16-bit offsets each from the cell's corner */
#define BLOCK_TABLE (*(const u8 **)(CTX + 4))
/* The least depth at half scale a corner can have for its quad to be
 * kept in the far block: a quad's place (OTZ, a quarter of its corners'
 * mean depth) from FAR_MIN on */
#define FAR_DEPTH   (4 * FAR_MIN)

/* Cells either way of the camera's at most */
#define REACH       14
#define FAN_MAX     320
#define MORE_MAX    256
#define CELLS_MAX   (LIST_SIZE + MORE_MAX)

/* The game's edge in a depth at half scale (places from 447 on), less a
 * little: the quads at the edge are drawn in both, the game's over the
 * block's, so where a quad of the one meets a quad of the other, made at
 * the other scale, no crack shows between them */
#define FAR_MIN     ((447 << 4) - 0x100)

/* The patch's own primitives, one buffer for each of the game's two
 * frames (rr_gfx.ld), in patch memory: the DMA and the GPU take none of
 * the console's time for them, so a race keeps its time as without the
 * patch */
#define RR_GFX_BUF_SIZE 0x14000u
extern u8 rr_gfx_buf[];

struct rr_gfx
{
   u32 made;
   u32 reach;     /* zones either way the camera's that are drawn */
   u32 more;      /* cells in list */
   u32 far;       /* past the game's edge alone: the least depth kept
                     (rr_gfx_cull.S, as rr_gfx_far), 0 for the game's own
                     drawing */
   u32 cells;     /* cells in half */
   u32 game_rows[32];   /* the game's bits */
   u32 more_rows[32];   /* the bits of the cells in list */
   u32 count[16];
   s32 list[MORE_MAX * 4];
   /* every cell, at half scale */
   s32 half[CELLS_MAX * 4];
   /* the place before the camera of each cell in half */
   s32 rel[CELLS_MAX * 3];
   /* an ordering table for each of the game's frames */
   u32 ot[2][OT_SIZE];
   /* The fan of each sixteenth: each of the game's cells at twice its
    * distance and the cells about it, nearest first. Made once from the
    * game's table */
   s8 cell[16][FAN_MAX][2];
   /* Each cell's zone as CellZone gives it, for the course whose map
    * zmap_map is (0 for none yet); and for the camera's zone zok_zone,
    * the zones' count zok_zones and the reach zok_reach, whether a zone
    * passes the game's test reaching further (1 no, 2 yes, 0 not yet
    * worked out). Both are the same each picture, worked out once */
   u32 zmap_map;
   s32 zok_zone;
   s32 zok_zones;
   s32 zok_reach;
   u8 zmap[32][32];
   u8 zok[256];
   /* rr_gfx_make_cand's, for the key after it */
   struct
   {
      u8 x;
      u8 y;
      s16 block;
   } cand[FAN_MAX];
   u32 cand_n;
   u32 cand_ok;
   s32 cand_cx;
   s32 cand_cy;
   u32 cand_d;
   s32 cand_zone;
   u32 cand_blocks;
   /* Each block's reach from its cell's corner, the furthest corner of
    * its quads in all three passes, in units of RAD_UNIT rounded up, plus
    * 1 (0: not worked out yet); for the blocks' table rad_table */
   u32 rad_table;
   u8 rad[RAD_MAX];
};
extern struct rr_gfx rr_gfx;
/* rr_gfx.ld puts rr_gfx_far 12 bytes in, and the code after 0x8000 */
typedef char rr_gfx_far_where[offsetof(struct rr_gfx, far) == 12 ? 1 : -1];
/* and rr_gfx_lod_open (rr_gfx_cull.S) in its last word */
typedef char rr_gfx_fits[sizeof(struct rr_gfx) <= 0x7ffc ? 1 : -1];

static void rr_gfx_make_fan(void)
{
   u32 d, i, j;
   for (d = 0; d < 16; d++)
   {
      /* the cells taken, a bit each (x and y offset by REACH) */
      u32 taken[2 * REACH + 1];
      u32 n = 0;
      for (i = 0; i < 2 * REACH + 1; i++)
         taken[i] = 0;
      for (i = 0; i < 64; i++)
      {
         s32 dx = FAN[d * 256 + i * 2];
         s32 dy = FAN[d * 256 + i * 2 + 1];
         for (j = 0; j < 9; j++)
         {
            s32 x = 2 * dx + (s32)(j % 3) - 1;
            s32 y = 2 * dy + (s32)(j / 3) - 1;
            if (x < -REACH || x > REACH || y < -REACH || y > REACH)
               continue;
            if (!(taken[y + REACH] & (1u << (x + REACH))) && n < FAN_MAX)
            {
               taken[y + REACH] |= 1u << (x + REACH);
               rr_gfx.cell[d][n][0] = (s8)x;
               rr_gfx.cell[d][n][1] = (s8)y;
               n++;
            }
         }
      }
      /* nearest first: the game's list takes the nearest */
      for (i = 1; i < n; i++)
      {
         s8 cx = rr_gfx.cell[d][i][0];
         s8 cy = rr_gfx.cell[d][i][1];
         s32 r = cx * cx + cy * cy;
         for (j = i; j > 0; j--)
         {
            s32 px = rr_gfx.cell[d][j - 1][0];
            s32 py = rr_gfx.cell[d][j - 1][1];
            if (px * px + py * py <= r)
               break;
            rr_gfx.cell[d][j][0] = (s8)px;
            rr_gfx.cell[d][j][1] = (s8)py;
         }
         rr_gfx.cell[d][j][0] = cx;
         rr_gfx.cell[d][j][1] = cy;
      }
      rr_gfx.count[d] = n;
   }
   rr_gfx.made = 1;
}

/* A cell's place before the camera as the game's ApplyMatrixLV
 * (0x80047130) makes it and the game's list has it: the view's rotation
 * of the vector, shifted down by 12, four times that. The vector fits 16
 * bits (REACH) */
static void rr_gfx_rotate(const s16 *view, const s32 *v, s32 *out)
{
   const u32 *m = (const u32 *)view;
   s32 a, b, c;
   __asm__ volatile(
      "ctc2 %0, $0\n\tctc2 %1, $1\n\tctc2 %2, $2\n\t"
      "ctc2 %3, $3\n\tctc2 %4, $4\n\t"
      : : "r"(m[0]), "r"(m[1]), "r"(m[2]), "r"(m[3]), "r"(m[4]));
   __asm__ volatile(
      "mtc2 %3, $0\n\tmtc2 %4, $1\n\tnop\n\tnop\n\t"
      ".word 0x4a486012\n\t"
      "mfc2 %0, $25\n\tmfc2 %1, $26\n\tmfc2 %2, $27\n\t"
      : "=r"(a), "=r"(b), "=r"(c)
      : "r"(((u32)v[0] & 0xffffu) | ((u32)v[1] << 16)), "r"(v[2]));
   out[0] = a << 2;
   out[1] = b << 2;
   out[2] = c << 2;
}

static s32 rr_gfx_near(s32 v)
{
   return (v + (v < 0 ? 0xbff : 0x400)) >> 11;
}

/* A cell's place before the camera, in v */
static void rr_gfx_place(s32 x, s32 y, s32 *v)
{
   v[0] = (x << 11) - CAM_X;
   v[1] = -CAM_Y;
   v[2] = (y << 11) - CAM_Z;
}

/* A cell's place before the camera, in v, kept for the far block */
static void rr_gfx_far_cell(s32 x, s32 y, s32 block, s32 *v)
{
   rr_gfx_place(x, y, v);
   if (rr_gfx.cells >= CELLS_MAX)
      return;
   rr_gfx.rel[3 * rr_gfx.cells + 0] = v[0];
   rr_gfx.rel[3 * rr_gfx.cells + 1] = v[1];
   rr_gfx.rel[3 * rr_gfx.cells + 2] = v[2];
   rr_gfx.half[4 * rr_gfx.cells + 3] = block;
   rr_gfx.cells++;
}

/* The zones of the course's cells, as CellZone gives them: a byte of the
 * course's map each (0x80015254 reads the map ZMAP gives) */
static void rr_gfx_make_zmap(void)
{
   s32 x, y;
   for (y = 0; y < 32; y++)
      for (x = 0; x < 32; x++)
         rr_gfx.zmap[y][x] = (u8)CellZone(x, y);
   rr_gfx.zmap_map = ZMAP(COURSE) | 1u;
   rr_gfx.cand_ok  = 0;
   /* the zones' test again too: a zone of one map is not the other's */
   rr_gfx.zok_zones = -1;
}

/* The fan's cells for the camera's cell and sixteenth that are on the
 * course and pass the game's zone test reaching further, nearest first,
 * with their blocks: the same until the camera's cell, sixteenth or zone
 * changes, or the course */
static void rr_gfx_make_cand(const s16 *blocks, s32 cx, s32 cy, u32 d,
      s32 zone, s32 zones, s32 reach)
{
   u32 i;
   rr_gfx.cand_n = 0;
   for (i = 0; i < rr_gfx.count[d]; i++)
   {
      s32 x = cx + rr_gfx.cell[d][i][0];
      s32 y = cy + rr_gfx.cell[d][i][1];
      s32 z, k;
      if ((u32)x >= 32u || (u32)y >= 32u)
         continue;
      z = rr_gfx.zmap[y][x];
      if (z != zone)
      {
         /* the game's test (0x8001536c), reaching further */
         if (!rr_gfx.zok[z])
         {
            rr_gfx.zok[z] = 1;
            if (zones > 0)
               for (k = 1; k <= reach; k++)
                  if ((z + k) % zones == zone || (zone + k) % zones == z)
                  {
                     rr_gfx.zok[z] = 2;
                     break;
                  }
         }
         if (rr_gfx.zok[z] != 2)
            continue;
      }
      rr_gfx.cand[rr_gfx.cand_n].x     = (u8)x;
      rr_gfx.cand[rr_gfx.cand_n].y     = (u8)y;
      rr_gfx.cand[rr_gfx.cand_n].block = blocks[y * 32 + 30 - x];
      rr_gfx.cand_n++;
   }
   rr_gfx.cand_cx     = cx;
   rr_gfx.cand_cy     = cy;
   rr_gfx.cand_d      = d;
   rr_gfx.cand_zone   = zone;
   rr_gfx.cand_blocks = (u32)blocks;
   rr_gfx.cand_ok     = 1;
}

/* In the place of the game's call of 0x800123b0, which makes the game's
 * list and bits as ever; then the cells further out */
void rr_gfx_cells(void)
{
   const s16 *blocks;
   s32 yaw, cx, cy, zone, zones, reach, course;
   u32 d, i;
   s32 *e, v[3];

   CellsDraw();
   FREE   = 1;
   /* Until the race's tick 300 the game's course map is 0, whose zones
    * reach less far: the start's view would show the far course only from
    * then on. The cells further out are taken from the map the race goes
    * on with, the game's own word put back after */
   course = COURSE;
   if (!course)
      COURSE = *(const s16 *)RRA_COURSE_SEL < 3 ? 1 : 2;
   blocks = BLOCKS;
   yaw    = CAM_YAW;
   d      = (u32)((yaw < 0 ? yaw + 0xff : yaw) >> 8) & 15u;
   cx     = rr_gfx_near(CAM_X);
   cy     = rr_gfx_near(CAM_Z);
   zone   = CellZone(cx, cy);
   zones  = ZONES(COURSE);
   reach  = (s32)rr_gfx.reach;
   if (!rr_gfx.made)
      rr_gfx_make_fan();
   /* the key is the map's word with its low bit set, which a key kept by
    * an older build (in a savestate) never has */
   if (rr_gfx.zmap_map != (ZMAP(COURSE) | 1u))
      rr_gfx_make_zmap();
   if (zone != rr_gfx.zok_zone || zones != rr_gfx.zok_zones
         || reach != rr_gfx.zok_reach)
   {
      for (i = 0; i < 256; i++)
         rr_gfx.zok[i] = 0;
      rr_gfx.cand_ok   = 0;
      rr_gfx.zok_zone  = zone;
      rr_gfx.zok_zones = zones;
      rr_gfx.zok_reach = reach;
   }
   rr_gfx.more  = 0;
   rr_gfx.cells = 0;
   for (i = 0; i < 32; i++)
   {
      rr_gfx.game_rows[i] = ROWS[i];
      rr_gfx.more_rows[i] = 0;
   }
   if (!rr_gfx.cand_ok || cx != rr_gfx.cand_cx || cy != rr_gfx.cand_cy
         || d != rr_gfx.cand_d || zone != rr_gfx.cand_zone
         || (u32)blocks != rr_gfx.cand_blocks)
      rr_gfx_make_cand(blocks, cx, cy, d, zone, zones, reach);
   for (i = 0; i < rr_gfx.cand_n; i++)
   {
      s32 x = rr_gfx.cand[i].x, y = rr_gfx.cand[i].y;
      s32 block = rr_gfx.cand[i].block;
      if (rr_gfx.game_rows[y] & (1u << x))
      {
         /* the game's: for the far block alone */
         if (block >= 0)
            rr_gfx_far_cell(x, y, block, v);
         continue;
      }
      rr_gfx.more_rows[y] |= 1u << x;
      if (block < 0 || rr_gfx.more >= MORE_MAX)
         continue;
      e = &rr_gfx.list[4 * rr_gfx.more++];
      rr_gfx_far_cell(x, y, block, v);
      rr_gfx_rotate(VIEW, v, e);
      e[3] = block;
   }
   COURSE = course;
   FREE = 0;
}

static rr_gfx_pass_t rr_gfx_called(u32 site)
{
   u32 word = *(const u32 *)site;
   return (rr_gfx_pass_t)(0x80000000u | ((word & 0x03ffffffu) << 2));
}

/* Room a cell's quads take at most, all passes */
#define CELL_ROOM   0x2000u
/* Room what stands by the course takes at most in the far block */
#define FAR_ROOM    0x6000u

/* The three passes over a list of cells, a cell at a time while there is
 * room. track and track2 are the game's words that call the passes after
 * the first */
static void rr_gfx_passes(s32 *list, u32 count, u32 track, u32 track2,
      u32 end)
{
   u32 i;
   for (i = 0; i < count; i++)
   {
      s32 *l = &list[4 * i];
      if (PRIM_NEXT >= end || end - PRIM_NEXT < CELL_ROOM)
         break;
      PRIM_NEXT = Pass0(PRIM_NEXT, CTX, l, 1);
      PRIM_NEXT = rr_gfx_called(track)(PRIM_NEXT, CTX, l, 1);
      PRIM_NEXT = rr_gfx_called(track2)(PRIM_NEXT, CTX, l, 1);
   }
}

/* A block's reach from its cell's corner, in RAD_UNIT rounded up */
static u32 rr_gfx_reach(const u8 *table, s32 block)
{
   const u8 *b = table + 32 * block;
   u32 far2 = 0, r = 0, pass, i, k;
   for (pass = 0; pass < 3; pass++)
   {
      const s16 *q = *(const s16 * const *)(b + 4 * pass);
      s32 n = *(const s16 *)(b + 0xc + 2 * pass);
      for (i = 0; i < (u32)(n > 0 ? n : 0); i++, q += 20)
         for (k = 0; k < 12; k += 3)
         {
            u32 d2 = (u32)(q[k] * q[k]) + (u32)(q[k + 1] * q[k + 1])
               + (u32)(q[k + 2] * q[k + 2]);
            if (d2 > far2)
               far2 = d2;
         }
   }
   /* the root, rounded up: r * r reaches far2 */
   while (r * r < far2)
      r += 64;
   return (r + RAD_UNIT - 1) / RAD_UNIT;
}

/* The far block's cells that can reach past the game's edge: a corner of
 * a block's quads is at most its reach from the cell's corner, and its
 * depth at half scale at most half of that more than the corner's (the
 * view at half scale turns no length to more than half, with a little to
 * spare). The others make only quads the far block leaves out */
static u32 rr_gfx_far_cells(void)
{
   const u8 *table = BLOCK_TABLE;
   u32 i, n = 0;
   if ((u32)table != rr_gfx.rad_table)
   {
      for (i = 0; i < RAD_MAX; i++)
         rr_gfx.rad[i] = 0;
      rr_gfx.rad_table = (u32)table;
   }
   for (i = 0; i < rr_gfx.cells; i++)
   {
      s32 *h = &rr_gfx.half[4 * i];
      s32 block = h[3];
      if (block >= 0 && block < RAD_MAX)
      {
         s32 reach;
         if (!rr_gfx.rad[block])
            rr_gfx.rad[block] = (u8)(rr_gfx_reach(table, block) + 1);
         reach = (rr_gfx.rad[block] - 1) * RAD_UNIT;
         if (h[2] + (reach >> 1) + (reach >> 6) + 64 < FAR_DEPTH)
            continue;
      }
      if (n != i)
      {
         s32 *to = &rr_gfx.half[4 * n];
         to[0] = h[0];
         to[1] = h[1];
         to[2] = h[2];
         to[3] = h[3];
      }
      n++;
   }
   return n;
}

/* What lies past the game's edge, at half scale, into the ordering table
 * of the frame's own, which goes in the game's at its next to farthest
 * place */
static void rr_gfx_far(u32 track, u32 track2, u32 end)
{
   u32 frame   = FRAME_BUF;
   u32 *ot     = rr_gfx.ot[frame == FRAME0 ? 0 : 1];
   u32 *place  = (u32 *)(frame + FRAME_OT) + 1;
   u32 keep_ot = CTX_OT;
   u32 keep_view[5];
   u32 i;

   if (PRIM_NEXT >= end || end - PRIM_NEXT < FAR_ROOM)
      return;
   for (i = 0; i < 5; i++)
      keep_view[i] = ((const u32 *)VIEW)[i];
   for (i = 0; i < 9; i++)
      VIEW[i] = (s16)((VIEW[i] + 1) >> 1);
   for (i = 0; i < rr_gfx.cells; i++)
      rr_gfx_rotate(VIEW, &rr_gfx.rel[3 * i], &rr_gfx.half[4 * i]);
   ClearOTag(ot, OT_SIZE);
   CTX_OT     = (u32)&ot[OT_SIZE - 1];
   rr_gfx.far = FAR_MIN;
   SetRotMatrix(VIEW);
   GEOMETRY_SCALE = 2;
   rr_gfx_passes(rr_gfx.half, rr_gfx_far_cells(), track, track2,
         end - FAR_ROOM);
   for (i = 0; i < 32; i++)
      ROWS[i] = rr_gfx.game_rows[i] | rr_gfx.more_rows[i];
   RoadsideDraw();
   SceneryDraw();
   CarsDraw();
   rr_gfx.far = 0;
   CTX_OT     = keep_ot;
   for (i = 0; i < 5; i++)
      ((u32 *)VIEW)[i] = keep_view[i];
   SetRotMatrix(VIEW);
   GEOMETRY_SCALE = 1;
   /* in after the place: the block's end leads where the place led */
   ot[OT_SIZE - 1] = (ot[OT_SIZE - 1] & 0xff000000u)
      | (*place & 0x00ffffffu);
   *place = (*place & 0xff000000u) | ((u32)ot & 0x00ffffffu);
}

/* In the place of the game's call of SetFarColor after the course's
 * passes, which returns to ret: their calls are RRA_GFX_TRACK1_BACK and
 * RRA_GFX_TRACK2_BACK bytes before it */
void rr_gfx_more(u32 r, u32 g, u32 b, u32 ret)
{
   u32 frame     = FRAME_BUF;
   u32 game_next = PRIM_NEXT;
   u32 buf       = (u32)rr_gfx_buf + (frame == FRAME0 ? 0 : RR_GFX_BUF_SIZE);
   u32 end       = buf + RR_GFX_BUF_SIZE;
   u32 i;
   /* What is not shown is not drawn: the handler's picture where FPS
    * Unlock left its course out to draw the picture again (rr_fps.c),
    * which it throws away */
   if (GFX_SKIP == (frame | 1u))
   {
      SetFarColor(r, g, b);
      return;
   }
   FREE = 1;
   /* the patch's primitives go into its own buffer for the frame, the
    * game's go on from where they were: its own buffer is used as
    * without the patch */
   PRIM_NEXT = buf;
   rr_gfx_passes(rr_gfx.list, rr_gfx.more, ret - RRA_GFX_TRACK1_BACK, ret - RRA_GFX_TRACK2_BACK, end);
   if (PRIM_NEXT < end && end - PRIM_NEXT >= FAR_ROOM)
   {
      for (i = 0; i < 32; i++)
         ROWS[i] = rr_gfx.more_rows[i];
      RoadsideDraw();
      SceneryDraw();
   }
   rr_gfx_far(ret - RRA_GFX_TRACK1_BACK, ret - RRA_GFX_TRACK2_BACK, end);
   PRIM_NEXT = game_next;
   for (i = 0; i < 32; i++)
      ROWS[i] = rr_gfx.game_rows[i];
   FREE = 0;
   SetFarColor(r, g, b);
}
