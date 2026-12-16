/* Ridge Racer Revolution (SLUS-00214): the course drawn twice as far.
 *
 * As Ridge Racer's (rr/rr_gfx.c, which says more): the course is a
 * grid of 32 by 32 cells of 2048 units, and the routine that draws it
 * (0x80043230, on a stack in the scratchpad) has the game make a list of
 * 64 cells (0x80042f7c) from a fan of 64 for the sixteenth of a turn the
 * camera faces (0x80073898), in the camera's zone and the next and the
 * one before (0x8002dd6c, 0x8002de84) and between two depths before the
 * camera, its arguments; sets a bit for each in a word for each row that
 * what stands by the course is drawn by; and draws the list (0x80052db0,
 * the context at 0x1f800000). Every quad is left out where its depth,
 * shifted down by the context's shift (+0x2c, 5), comes to 447 places of
 * the ordering table, just short of what the GTE's depth holds.
 *
 * Here the game makes and draws its list as ever. Then, in a free section
 * and so in none of the console's time: the fan is walked again twice as
 * deep and as wide and the zones reach further; the cells that pass and
 * the game left out are drawn by the same routine, to twice the game's
 * far depth, and what stands by them (0x800210e0, with bits of their own,
 * the game's put back after); and what lies past the game's depth edge,
 * the course, what stands by it and the cars (0x8001f35c), is drawn again
 * with the view at half scale into an ordering table of the patch's
 * (rrr/rrr_gfx_cull.S keeps only that part there), which goes in
 * the game's after the sky's place and before the course's.
 *
 * What the walk finds of the fan depends on the camera's cell, the
 * sixteenth it faces and its zone alone, with each cell's zone a byte of
 * the course's map: it is worked out again only when one of those
 * changes, and each picture only the game's own cells are taken out and
 * the rest turned before the camera.
 *
 * Built for the R3000 and kept in patch memory; see build.sh. */

#include <stddef.h>

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef signed char s8;
typedef unsigned char u8;

/* the game's: the list, a cell's zone, the course's routine, what stands
 * by it, the cars, the view into the GTE, a rotation of a vector of 32
 * bits */
/* PATCH_MANAGER_GEOMETRY_SCALE_PORT of patch_manager.h: the factor the
 * depths projected from now on are to the game's view's, for the core's
 * Geometry Correction */
#define GEOMETRY_SCALE (*(volatile u32 *)0x1f802070)
#define CellsMake   ((void (*)(s32, s32))RRA_CELLSMAKE)
#define CellZone    ((s32 (*)(s32, s32))RRA_CELLZONE)
#define CourseDraw  ((void (*)(u32, s32 *, s32))RRA_COURSEDRAW)
#define RoadsideDraw ((void (*)(void))RRA_CALL_ROADSIDE)
#define CarsDraw    ((void (*)(void))RRA_CALL_CARS)
#define SetRotMatrix ((void (*)(const s16 *))RRA_SETROTMATRIX)
#define ApplyMatrixLV ((void (*)(const s16 *, const s32 *, s32 *))RRA_APPLYMATRIXLV)

#define FAN         ((const s8 *)RRA_FAN)
#define CAM_X       (*(s32 *)RRA_VIEW)
#define CAM_Y       (*(s32 *)(RRA_VIEW + 4))
#define CAM_Z       (*(s32 *)(RRA_VIEW + 8))
#define CAM_YAW     (*(s32 *)RRA_CAM_YAW)
#define VIEW        ((s16 *)RRA_VIEWS16)
/* the course's map: 1 from the race's start in some of its modes, 0 from
 * its tick 0x80023c98 sets it on, and for the race after */
#define COURSE      (*(s32 *)RRA_COURSE)
#define COURSES     (*(u32 *)RRA_COURSES)
#define BLOCKS      (*(const s16 **)RRA_BLOCKS)
#define ROWS        (*(u32 **)RRA_ROWS)
#define LIST        (*(s32 **)RRA_LIST)
#define LIST_SIZE   64
#define CTX         0x1f800000u
#define PRIM_NEXT   (*(u32 *)CTX)
#define CTX_OT      (*(u32 *)(CTX + 4))
#define CTX_SHIFT   (*(u32 *)(CTX + 0x2c))
/* PATCH_MANAGER_FREE_PORT of patch_manager.h: 1 opens a free section, 0
 * closes it. FPS Unlock opens none in this game */
#define FREE        (*(volatile u32 *)0x1f802068)
/* the frame being drawn: its ordering table from +0xcc, 704 places drawn
 * from the last, its primitives after it to its end; the game has two */
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define FRAME0      RRA_FRAME0
#define FRAME_OT    0xccu
#define FRAME_SIZE  0x23750u
#define OT_SIZE     704
/* the place before the sky's, which is the last */
#define OT_FAR      702

/* rrr_gfx.cand[][0]: a cell's x, its y, its zone passing */
#define CAND_X(c)   ((c) & 31)
#define CAND_Y(c)   (((c) >> 5) & 31)
#define CAND_OK     0x400

/* Cells either way of the camera's at most */
#define REACH       14
#define FAN_MAX     320
#define MORE_MAX    256
#define CELLS_MAX   (LIST_SIZE + MORE_MAX)
/* The same, as struct rrr_gfx_wide has them: the game's fan at twice its
 * distance reaches 22 cells (its furthest is 10.6 out, and the cells
 * about it one more), which REACH cut short at 14 */
#define WIDE_REACH  22
#define WIDE_FAN    600
#define WIDE_MORE   512
#define WIDE_CELLS  (LIST_SIZE + WIDE_MORE)
/* The blocks whose reach is kept, and the unit it is kept in */
#define RAD_MAX     512
#define RAD_UNIT    512
#define RAD_ALL     255
/* Where each block's quads are, by its number (the context's +8). A
 * block is runs of quads: a kind and a count, 16 bits each, then so many
 * quads of the kind's size, to a count of 0. A quad begins with its four
 * corners from the cell's corner: x and y, 16 bits each, of each, then
 * the four depths; some kinds have four more corners 24 bytes on */
#define BLOCK_QUADS (*(const u8 * const **)(CTX + 8))

struct rrr_gfx
{
   u32 made;
   u32 reach;     /* zones either way the camera's that are drawn */
   u32 more;      /* cells in list */
   u32 far;       /* past the game's edge alone: the least depth kept
                     (rrr_gfx_cull.S, as rrr_gfx_far), 0 for the game's
                     own drawing */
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
   /* rrr_gfx_make_cand's, for the key after it: x, y and whether the
    * zone passes (CAND_*), then the block */
   s16 cand[FAN_MAX][2];
   u32 cand_n;
   u32 cand_ok;
   s32 cand_cx;
   s32 cand_cy;
   u32 cand_d;
   s32 cand_zone;
   u32 cand_blocks;
   /* Each block's reach from its cell's corner, the furthest corner of
    * its quads, in units of RAD_UNIT rounded up, plus 1 (0: not worked
    * out yet, RAD_ALL: not known, the block always drawn); for the
    * course whose blocks rad_blocks and map rad_map are. After all an
    * earlier version kept, which had nothing here */
   u32 rad_blocks;
   u32 rad_map;
   u8 rad[RAD_MAX];
};
extern struct rrr_gfx rrr_gfx;
/* The fan, the cells taken from it and the lists of what is drawn, as far
 * as the game's fan reaches at twice its distance: in patch memory of
 * their own (rrr_gfx.ld), there being no room for them in struct
 * rrr_gfx, whose own (count, cell, cand, list, half, rel) are an earlier
 * version's and kept where they are for its savestates */
struct rrr_gfx_wide
{
   u32 count[16];
   s8 cell[16][WIDE_FAN][2];
   s16 cand[WIDE_FAN][2];
   s32 list[WIDE_MORE * 4];
   s32 half[WIDE_CELLS * 4];
   s32 rel[WIDE_CELLS * 3];
};
extern struct rrr_gfx_wide rrr_gfx_wide;
typedef char rrr_gfx_wide_fits[sizeof(struct rrr_gfx_wide) <= 0xf000 ? 1 : -1];
/* rrr_gfx.made once the fan is made in rrr_gfx_wide; 1 was an earlier
 * version's, made in struct rrr_gfx */
#define WIDE_MADE   2
/* rrr_gfx.ld puts rrr_gfx_far 12 bytes in, and the code after 0x8000 */
typedef char rrr_gfx_far_where[offsetof(struct rrr_gfx, far) == 12 ? 1 : -1];
/* and rrr_gfx_lod_open (rrr_gfx_cull.S) in its last word */
typedef char rrr_gfx_fits[sizeof(struct rrr_gfx) <= 0x7ffc ? 1 : -1];

static void rrr_gfx_make_fan(void)
{
   u32 d, i, j;
   for (d = 0; d < 16; d++)
   {
      /* the cells taken, a bit each (x and y offset by WIDE_REACH), two
       * words a row */
      u32 taken[2 * WIDE_REACH + 1][2];
      u32 n = 0;
      for (i = 0; i < 2 * WIDE_REACH + 1; i++)
         taken[i][0] = taken[i][1] = 0;
      for (i = 0; i < 64; i++)
      {
         s32 dx = FAN[d * 128 + i * 2];
         s32 dy = FAN[d * 128 + i * 2 + 1];
         for (j = 0; j < 9; j++)
         {
            s32 x = 2 * dx + (s32)(j % 3) - 1;
            s32 y = 2 * dy + (s32)(j / 3) - 1;
            u32 bx, *row;
            if (x < -WIDE_REACH || x > WIDE_REACH || y < -WIDE_REACH
                  || y > WIDE_REACH)
               continue;
            bx  = (u32)(x + WIDE_REACH);
            row = taken[y + WIDE_REACH];
            if (!(row[bx >> 5] & (1u << (bx & 31))) && n < WIDE_FAN)
            {
               row[bx >> 5] |= 1u << (bx & 31);
               rrr_gfx_wide.cell[d][n][0] = (s8)x;
               rrr_gfx_wide.cell[d][n][1] = (s8)y;
               n++;
            }
         }
      }
      /* nearest first */
      for (i = 1; i < n; i++)
      {
         s8 cx = rrr_gfx_wide.cell[d][i][0];
         s8 cy = rrr_gfx_wide.cell[d][i][1];
         s32 r = cx * cx + cy * cy;
         for (j = i; j > 0; j--)
         {
            s32 px = rrr_gfx_wide.cell[d][j - 1][0];
            s32 py = rrr_gfx_wide.cell[d][j - 1][1];
            if (px * px + py * py <= r)
               break;
            rrr_gfx_wide.cell[d][j][0] = (s8)px;
            rrr_gfx_wide.cell[d][j][1] = (s8)py;
         }
         rrr_gfx_wide.cell[d][j][0] = cx;
         rrr_gfx_wide.cell[d][j][1] = cy;
      }
      rrr_gfx_wide.count[d] = n;
   }
   rrr_gfx.made    = WIDE_MADE;
   /* the cells taken from the fan come from this one now */
   rrr_gfx.cand_ok = 0;
}

static s32 rrr_gfx_near(s32 v)
{
   return (v + (v < 0 ? 0xbff : 0x400)) >> 11;
}

/* The course's map, which CellZone (0x8002dd6c) reads, and its zones as
 * the game's 0x8002de84 has them */
static u32 rrr_gfx_map(void)
{
   return *(const u32 *)(COURSES + (u32)COURSE * 4 + 0x30);
}

static s32 rrr_gfx_zones(void)
{
   return *(const s32 *)rrr_gfx_map();
}

/* The zones of the course's cells, as CellZone gives them */
static void rrr_gfx_make_zmap(void)
{
   s32 x, y;
   for (y = 0; y < 32; y++)
      for (x = 0; x < 32; x++)
         rrr_gfx.zmap[y][x] = (u8)CellZone(x, y);
   rrr_gfx.zmap_map = rrr_gfx_map() | 1u;
   rrr_gfx.cand_ok  = 0;
   /* the zones' test again too: a zone of one map is not the other's */
   rrr_gfx.zok_zones = -1;
}

/* The fan's cells for the camera's cell and sixteenth that are on the
 * course, nearest first, with their blocks and whether they pass the
 * game's zone test reaching further: the same until the camera's cell,
 * sixteenth or zone changes, or the course */
static void rrr_gfx_make_cand(const s16 *blocks, s32 cx, s32 cy, u32 d,
      s32 zone, s32 zones, s32 reach)
{
   u32 i;
   rrr_gfx.cand_n = 0;
   for (i = 0; i < rrr_gfx_wide.count[d]; i++)
   {
      s32 x = cx + rrr_gfx_wide.cell[d][i][0];
      s32 y = cy + rrr_gfx_wide.cell[d][i][1];
      s32 z, k, ok = CAND_OK;
      if ((u32)x >= 32u || (u32)y >= 32u)
         continue;
      z = rrr_gfx.zmap[y][x];
      if (z != zone)
      {
         /* the game's test (0x8002de84), reaching further: as far as
          * every zone of the course's where the reach is half their
          * count or more. A zone past the count ('z' in the map, 35: a
          * cell of none of the course's zones) never passes, as with
          * the game */
         if (!rrr_gfx.zok[z])
         {
            rrr_gfx.zok[z] = 1;
            if (zones > 0 && z < zones && 2 * reach >= zones)
               rrr_gfx.zok[z] = 2;
            else if (zones > 0 && z < zones)
               for (k = 1; k <= reach; k++)
                  if ((z + k) % zones == zone || (zone + k) % zones == z)
                  {
                     rrr_gfx.zok[z] = 2;
                     break;
                  }
         }
         ok = rrr_gfx.zok[z] == 2 ? CAND_OK : 0;
      }
      rrr_gfx_wide.cand[rrr_gfx.cand_n][0] = (s16)(x | (y << 5) | ok);
      rrr_gfx_wide.cand[rrr_gfx.cand_n][1] = blocks[y * 32 + 30 - x];
      rrr_gfx.cand_n++;
   }
   rrr_gfx.cand_cx     = cx;
   rrr_gfx.cand_cy     = cy;
   rrr_gfx.cand_d      = d;
   rrr_gfx.cand_zone   = zone;
   rrr_gfx.cand_blocks = (u32)blocks;
   rrr_gfx.cand_ok     = 1;
}

/* A cell's place before the camera, as the game makes it (in four times
 * the course's units), in v; kept for the far block */
static void rrr_gfx_far_cell(s32 x, s32 y, s32 block, s32 *v)
{
   v[0] = ((x << 11) - CAM_X) << 2;
   v[1] = -CAM_Y << 2;
   v[2] = ((y << 11) - CAM_Z) << 2;
   if (rrr_gfx.cells >= WIDE_CELLS)
      return;
   rrr_gfx_wide.rel[3 * rrr_gfx.cells + 0] = v[0];
   rrr_gfx_wide.rel[3 * rrr_gfx.cells + 1] = v[1];
   rrr_gfx_wide.rel[3 * rrr_gfx.cells + 2] = v[2];
   rrr_gfx_wide.half[4 * rrr_gfx.cells + 3] = block;
   rrr_gfx.cells++;
}

/* Where the cells further out would show the course ahead with no ground
 * under it, seen out of the side of a covered stretch: there the zones
 * reach no further than the game's own, until the camera is in the zone
 * after it. A course is known by its map's count of zones (Novice 19,
 * Intermediate 24, Expert 25) */
static const struct
{
   s16 zones;
   s16 zone;
   s16 reach;
} rrr_gfx_less[] = {
   /* Intermediate: the gallery before the tunnel (zone 'g'), whose open
    * side looks out on the road after the tunnel, over nothing */
   {24, 16, 0}
};

static s32 rrr_gfx_reach_at(s32 zones, s32 zone, s32 reach)
{
   u32 i;
   for (i = 0; i < sizeof(rrr_gfx_less) / sizeof(rrr_gfx_less[0]); i++)
      if (rrr_gfx_less[i].zones == zones && rrr_gfx_less[i].zone == zone)
         return rrr_gfx_less[i].reach;
   return reach;
}

/* In the place of the course routine's call of 0x80042f7c, which makes
 * the game's list and bits as ever (near and far are its depths, before
 * the camera); then the cells further out. Called on the game's stack
 * (rrr_gfx_stubs.S) */
void rrr_gfx_cells(s32 near, s32 far)
{
   const s16 *blocks;
   u32 *rows;
   s32 yaw, cx, cy, zone, zones, reach, course;
   u32 d, i;
   s32 v[3], p[3];

   CellsMake(near, far);
   FREE   = 1;
   /* The start's map (1) reaches less far than the race's (0), which the
    * game sets a few seconds into the race: the cells further out are
    * taken from the race's from the start, the game's word put back
    * after */
   course = COURSE;
   COURSE = 0;
   blocks = BLOCKS;
   rows   = ROWS;
   yaw    = CAM_YAW;
   d      = (u32)((yaw < 0 ? yaw + 0xff : yaw) >> 8) & 15u;
   cx     = rrr_gfx_near(CAM_X);
   cy     = rrr_gfx_near(CAM_Z);
   zone   = CellZone(cx, cy);
   zones  = rrr_gfx_zones();
   reach  = rrr_gfx_reach_at(zones, zone, (s32)rrr_gfx.reach);
   if (rrr_gfx.made != WIDE_MADE)
      rrr_gfx_make_fan();
   rrr_gfx.more  = 0;
   rrr_gfx.cells = 0;
   for (i = 0; i < 32; i++)
   {
      rrr_gfx.game_rows[i] = rows[i];
      rrr_gfx.more_rows[i] = 0;
   }
   /* the key is the map's word with its low bit set, which a key kept by
    * an older build (in a savestate) never has */
   if (rrr_gfx.zmap_map != (rrr_gfx_map() | 1u))
      rrr_gfx_make_zmap();
   if (zone != rrr_gfx.zok_zone || zones != rrr_gfx.zok_zones
         || reach != rrr_gfx.zok_reach)
   {
      for (i = 0; i < 256; i++)
         rrr_gfx.zok[i] = 0;
      rrr_gfx.cand_ok   = 0;
      rrr_gfx.zok_zone  = zone;
      rrr_gfx.zok_zones = zones;
      rrr_gfx.zok_reach = reach;
   }
   if (!rrr_gfx.cand_ok || cx != rrr_gfx.cand_cx || cy != rrr_gfx.cand_cy
         || d != rrr_gfx.cand_d || zone != rrr_gfx.cand_zone
         || (u32)blocks != rrr_gfx.cand_blocks)
      rrr_gfx_make_cand(blocks, cx, cy, d, zone, zones, reach);
   for (i = 0; i < rrr_gfx.cand_n; i++)
   {
      s32 c = rrr_gfx_wide.cand[i][0];
      s32 x = CAND_X(c), y = CAND_Y(c);
      s32 block = rrr_gfx_wide.cand[i][1], *e;
      if (rrr_gfx.game_rows[y] & (1u << x))
      {
         /* the game's: for the far block alone */
         if (block >= 0)
            rrr_gfx_far_cell(x, y, block, v);
         continue;
      }
      if (!(c & CAND_OK))
         continue;
      rrr_gfx.more_rows[y] |= 1u << x;
      if (block < 0 || rrr_gfx.more >= WIDE_MORE)
         continue;
      rrr_gfx_far_cell(x, y, block, v);
      ApplyMatrixLV(VIEW, v, p);
      /* the game's depths, the far one twice as far */
      if (p[2] < near || p[2] > 2 * far)
         continue;
      e    = &rrr_gfx_wide.list[4 * rrr_gfx.more++];
      e[0] = p[0];
      e[1] = p[1];
      e[2] = p[2];
      e[3] = block;
   }
   COURSE = course;
   FREE = 0;
}

/* Room a cell's quads take at most */
#define CELL_ROOM   0x2000u
/* What the patch draws more goes in a buffer of its own for each of the
 * game's two frames, in patch memory (rrr_gfx.ld): the DMA and the GPU
 * take none of the console's time reading it, and the game's buffer is
 * left as it is without the patch */
#define RRR_GFX_BUF_SIZE 0x10000u
extern u8 rrr_gfx_buf[];
/* Room what stands by the course and the cars take at most in a block */
#define FAR_ROOM    0x6000u

/* The course's routine over a list of cells, a cell at a time while there
 * is room */
static void rrr_gfx_course(s32 *list, u32 count, u32 end)
{
   u32 i;
   for (i = 0; i < count; i++)
   {
      if (PRIM_NEXT >= end || end - PRIM_NEXT < CELL_ROOM)
         break;
      CourseDraw(CTX, &list[4 * i], 1);
   }
}

/* A quad's size by its kind (the game's routines by kind, 0x800755f0);
 * with 0x80 where it has the second four corners; 0 for a kind the game
 * has no routine for */
static const u8 rrr_gfx_quad[33] = {
   40, 40, 40, 40, 48, 32, 64 | 0x80, 72 | 0x80, 56 | 0x80, 40, 48, 32,
   64 | 0x80, 72 | 0x80, 56 | 0x80, 0, 0, 32, 0, 0, 0, 40, 48, 0, 0, 0, 0,
   40, 48, 32, 64 | 0x80, 72 | 0x80, 56 | 0x80
};

/* The furthest of four corners at q from the cell's corner, squared,
 * where it is further than far2 */
static u32 rrr_gfx_corners(const s16 *q, u32 far2)
{
   u32 k;
   for (k = 0; k < 4; k++)
   {
      s32 x = q[2 * k], y = q[2 * k + 1], z = q[8 + k];
      u32 d2 = (u32)(x * x) + (u32)(y * y) + (u32)(z * z);
      if (d2 > far2)
         far2 = d2;
   }
   return far2;
}

/* A block's reach from its cell's corner, in RAD_UNIT rounded up, plus 1;
 * RAD_ALL where its quads are not all of a kind known here */
static u32 rrr_gfx_reach(const u8 *b)
{
   u32 far2 = 0, r = 0, quads = 0;
   if (!b)
      return RAD_ALL;
   for (;;)
   {
      u32 kind = *(const u16 *)b, n = *(const u16 *)(b + 2), size, i;
      b += 4;
      if (!n)
         break;
      if (kind > 32 || !rrr_gfx_quad[kind] || (quads += n) > 4096)
         return RAD_ALL;
      size = rrr_gfx_quad[kind] & 0x7fu;
      for (i = 0; i < n; i++, b += size)
      {
         far2 = rrr_gfx_corners((const s16 *)b, far2);
         if (rrr_gfx_quad[kind] & 0x80u)
            far2 = rrr_gfx_corners((const s16 *)(b + 24), far2);
      }
   }
   /* the root, rounded up: r * r reaches far2 */
   while (r * r < far2)
      r += 64;
   r = (r + RAD_UNIT - 1) / RAD_UNIT + 1;
   return r < RAD_ALL ? r : RAD_ALL;
}

/* The far block's course: of every cell at half scale, those that can
 * reach past the game's edge. A corner of a block's quads is at most
 * its reach from the cell's corner, and its depth at half scale at most
 * half of that more than the corner's (the view at half scale turns no
 * length to more than half, with a little to spare); a quad is kept from
 * a mean depth of four times rrr_gfx.far on (its place is a quarter of
 * it), which its deepest corner has at least. The other cells make only
 * quads the far block leaves out */
static void rrr_gfx_far_course(u32 end)
{
   const u8 * const *blocks = BLOCK_QUADS;
   s32 least = (s32)(4 * rrr_gfx.far);
   u32 i;
   if ((u32)blocks != rrr_gfx.rad_blocks || rrr_gfx_map() != rrr_gfx.rad_map)
   {
      for (i = 0; i < RAD_MAX; i++)
         rrr_gfx.rad[i] = 0;
      rrr_gfx.rad_blocks = (u32)blocks;
      rrr_gfx.rad_map    = rrr_gfx_map();
   }
   for (i = 0; i < rrr_gfx.cells; i++)
   {
      s32 *h    = &rrr_gfx_wide.half[4 * i];
      s32 block = h[3];
      if (block >= 0 && block < RAD_MAX)
      {
         s32 reach;
         if (!rrr_gfx.rad[block])
            rrr_gfx.rad[block] = (u8)rrr_gfx_reach(blocks[block]);
         reach = (rrr_gfx.rad[block] - 1) * RAD_UNIT;
         if (rrr_gfx.rad[block] != RAD_ALL
               && h[2] + (reach >> 1) + (reach >> 6) + 64 < least)
            continue;
      }
      if (PRIM_NEXT >= end || end - PRIM_NEXT < CELL_ROOM)
         break;
      CourseDraw(CTX, h, 1);
   }
}

/* What lies past the game's edge, at half scale, into the ordering table
 * of the frame's own, which goes in the game's at the place before the
 * sky's */
static void rrr_gfx_far_block(u32 end)
{
   u32 frame   = FRAME_BUF;
   u32 *ot     = rrr_gfx.ot[frame == FRAME0 ? 0 : 1];
   u32 *place  = (u32 *)(frame + FRAME_OT) + OT_FAR;
   u32 keep_ot = CTX_OT;
   u32 shift   = CTX_SHIFT;
   u32 keep_view[5];
   u32 i;

   if (PRIM_NEXT >= end || end - PRIM_NEXT < FAR_ROOM || shift < 1
         || shift > 8)
      return;
   for (i = 0; i < 5; i++)
      keep_view[i] = ((const u32 *)VIEW)[i];
   for (i = 0; i < 9; i++)
      VIEW[i] = (s16)((VIEW[i] + 1) >> 1);
   for (i = 0; i < rrr_gfx.cells; i++)
      ApplyMatrixLV(VIEW, &rrr_gfx_wide.rel[3 * i], &rrr_gfx_wide.half[4 * i]);
   /* cleared as the game clears its own: each place leads to the one
    * before it, the first ends the table */
   ot[0] = 0x00ffffffu;
   for (i = 1; i < OT_SIZE; i++)
      ot[i] = (u32)&ot[i - 1] & 0x00ffffffu;
   CTX_OT = (u32)ot;
   /* the game's edge at half scale, less a little: the quads at the edge
    * are drawn in both, the game's over the block's, so no crack shows
    * where the one meets the other */
   rrr_gfx.far = 431u << (shift - 1);
   SetRotMatrix(VIEW);
   /* the depths projected from here are half the game's view's: the
    * core's Geometry Correction keeps them as they would be in it */
   GEOMETRY_SCALE = 2;
   rrr_gfx_far_course(end - FAR_ROOM);
   for (i = 0; i < 32; i++)
      ROWS[i] = rrr_gfx.game_rows[i] | rrr_gfx.more_rows[i];
   RoadsideDraw();
   CarsDraw();
   GEOMETRY_SCALE = 1;
   rrr_gfx.far = 0;
   CTX_OT      = keep_ot;
   for (i = 0; i < 5; i++)
      ((u32 *)VIEW)[i] = keep_view[i];
   SetRotMatrix(VIEW);
   /* in after the place: the block's end leads where the place led */
   ot[0]  = (ot[0] & 0xff000000u) | (*place & 0x00ffffffu);
   *place = (*place & 0xff000000u) | ((u32)&ot[OT_SIZE - 1] & 0x00ffffffu);
}

/* In the place of the course routine's call of 0x800440e8, which puts
 * the game's stack back (rrr_gfx_stubs.S has done that): the cells
 * further out, then the far block */
void rrr_gfx_more(void)
{
   u32 game_next = PRIM_NEXT;
   u32 buf = (u32)rrr_gfx_buf + (FRAME_BUF == FRAME0 ? 0 : RRR_GFX_BUF_SIZE);
   u32 end = buf + RRR_GFX_BUF_SIZE;
   u32 i;
   FREE = 1;
   PRIM_NEXT = buf;
   rrr_gfx_course(rrr_gfx_wide.list, rrr_gfx.more, end);
   if (PRIM_NEXT < end && end - PRIM_NEXT >= FAR_ROOM)
   {
      for (i = 0; i < 32; i++)
         ROWS[i] = rrr_gfx.more_rows[i];
      RoadsideDraw();
   }
   rrr_gfx_far_block(end);
   for (i = 0; i < 32; i++)
      ROWS[i] = rrr_gfx.game_rows[i];
   PRIM_NEXT = game_next;
   FREE = 0;
}
