/* Ridge Racer Revolution (SLUS-00214): the course drawn twice as far.
 *
 * As Ridge Racer's (scus94300/rr_gfx.c, which says more): the course is a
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
 * (slus00214/rrr_gfx_cull.S keeps only that part there), which goes in
 * the game's after the sky's place and before the course's.
 *
 * Built for the R3000 and kept in patch memory; see build.sh. */

#include <stddef.h>

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef signed char s8;

/* the game's: the list, a cell's zone, the course's routine, what stands
 * by it, the cars, the view into the GTE, a rotation of a vector of 32
 * bits */
#define CellsMake   ((void (*)(s32, s32))0x80042f7c)
#define CellZone    ((s32 (*)(s32, s32))0x8002dd6c)
#define CourseDraw  ((void (*)(u32, s32 *, s32))0x80052db0)
#define RoadsideDraw ((void (*)(void))0x800210e0)
#define CarsDraw    ((void (*)(void))0x8001f35c)
#define SetRotMatrix ((void (*)(const s16 *))0x8005c6fc)
#define ApplyMatrixLV ((void (*)(const s16 *, const s32 *, s32 *))0x8005cd68)

#define FAN         ((const s8 *)0x80073898)
#define CAM_X       (*(s32 *)0x801de360)
#define CAM_Y       (*(s32 *)0x801de364)
#define CAM_Z       (*(s32 *)0x801de368)
#define CAM_YAW     (*(s32 *)0x801de374)
#define VIEW        ((s16 *)0x801f9a5c)
#define COURSE      (*(s32 *)0x80209a7c)
#define COURSES     (*(u32 *)0x801dd79c)
#define BLOCKS      (*(const s16 **)0x801de23c)
#define ROWS        (*(u32 **)0x801de2c0)
#define LIST        (*(s32 **)0x801dd870)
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
#define FRAME_BUF   (*(u32 *)0x80194f68)
#define FRAME0      0x801959ecu
#define FRAME_OT    0xccu
#define FRAME_SIZE  0x23750u
#define OT_SIZE     704
/* the place before the sky's, which is the last */
#define OT_FAR      702

/* Cells either way of the camera's at most */
#define REACH       14
#define FAN_MAX     320
#define MORE_MAX    256
#define CELLS_MAX   (LIST_SIZE + MORE_MAX)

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
};
extern struct rrr_gfx rrr_gfx;
/* rrr_gfx.ld puts rrr_gfx_far 12 bytes in, and the code after 0x8000 */
typedef char rrr_gfx_far_where[offsetof(struct rrr_gfx, far) == 12 ? 1 : -1];
typedef char rrr_gfx_fits[sizeof(struct rrr_gfx) <= 0x8000 ? 1 : -1];

static void rrr_gfx_make_fan(void)
{
   u32 d, i, j, k;
   for (d = 0; d < 16; d++)
   {
      u32 n = 0;
      for (i = 0; i < 64; i++)
      {
         s32 dx = FAN[d * 128 + i * 2];
         s32 dy = FAN[d * 128 + i * 2 + 1];
         for (j = 0; j < 9; j++)
         {
            s32 x = 2 * dx + (s32)(j % 3) - 1;
            s32 y = 2 * dy + (s32)(j / 3) - 1;
            if (x < -REACH || x > REACH || y < -REACH || y > REACH)
               continue;
            for (k = 0; k < n; k++)
               if (rrr_gfx.cell[d][k][0] == x && rrr_gfx.cell[d][k][1] == y)
                  break;
            if (k == n && n < FAN_MAX)
            {
               rrr_gfx.cell[d][n][0] = (s8)x;
               rrr_gfx.cell[d][n][1] = (s8)y;
               n++;
            }
         }
      }
      /* nearest first */
      for (i = 1; i < n; i++)
      {
         s8 cx = rrr_gfx.cell[d][i][0];
         s8 cy = rrr_gfx.cell[d][i][1];
         s32 r = cx * cx + cy * cy;
         for (j = i; j > 0; j--)
         {
            s32 px = rrr_gfx.cell[d][j - 1][0];
            s32 py = rrr_gfx.cell[d][j - 1][1];
            if (px * px + py * py <= r)
               break;
            rrr_gfx.cell[d][j][0] = (s8)px;
            rrr_gfx.cell[d][j][1] = (s8)py;
         }
         rrr_gfx.cell[d][j][0] = cx;
         rrr_gfx.cell[d][j][1] = cy;
      }
      rrr_gfx.count[d] = n;
   }
   rrr_gfx.made = 1;
}

static s32 rrr_gfx_near(s32 v)
{
   return (v + (v < 0 ? 0xbff : 0x400)) >> 11;
}

/* The zones of the course: as the game's 0x8002de84 has them */
static s32 rrr_gfx_zones(void)
{
   u32 map = *(const u32 *)(COURSES + (u32)COURSE * 4 + 0x30);
   return *(const s32 *)map;
}

/* A cell's place before the camera, as the game makes it (in four times
 * the course's units), in v; kept for the far block */
static void rrr_gfx_far_cell(s32 x, s32 y, s32 block, s32 *v)
{
   v[0] = ((x << 11) - CAM_X) << 2;
   v[1] = -CAM_Y << 2;
   v[2] = ((y << 11) - CAM_Z) << 2;
   if (rrr_gfx.cells >= CELLS_MAX)
      return;
   rrr_gfx.rel[3 * rrr_gfx.cells + 0] = v[0];
   rrr_gfx.rel[3 * rrr_gfx.cells + 1] = v[1];
   rrr_gfx.rel[3 * rrr_gfx.cells + 2] = v[2];
   rrr_gfx.half[4 * rrr_gfx.cells + 3] = block;
   rrr_gfx.cells++;
}

/* In the place of the course routine's call of 0x80042f7c, which makes
 * the game's list and bits as ever (near and far are its depths, before
 * the camera); then the cells further out. Called on the game's stack
 * (rrr_gfx_stubs.S) */
void rrr_gfx_cells(s32 near, s32 far)
{
   const s16 *blocks;
   u32 *rows;
   s32 yaw, cx, cy, zone, zones, reach;
   u32 d, i;
   s32 v[3], p[3];

   CellsMake(near, far);
   FREE   = 1;
   blocks = BLOCKS;
   rows   = ROWS;
   yaw    = CAM_YAW;
   d      = (u32)((yaw < 0 ? yaw + 0xff : yaw) >> 8) & 15u;
   cx     = rrr_gfx_near(CAM_X);
   cy     = rrr_gfx_near(CAM_Z);
   zone   = CellZone(cx, cy);
   zones  = rrr_gfx_zones();
   reach  = (s32)rrr_gfx.reach;
   if (!rrr_gfx.made)
      rrr_gfx_make_fan();
   rrr_gfx.more  = 0;
   rrr_gfx.cells = 0;
   for (i = 0; i < 32; i++)
   {
      rrr_gfx.game_rows[i] = rows[i];
      rrr_gfx.more_rows[i] = 0;
   }
   for (i = 0; i < rrr_gfx.count[d]; i++)
   {
      s32 x = cx + rrr_gfx.cell[d][i][0];
      s32 y = cy + rrr_gfx.cell[d][i][1];
      s32 z, k, block, *e;
      if ((u32)x >= 32u || (u32)y >= 32u)
         continue;
      block = blocks[y * 32 + 30 - x];
      if (rrr_gfx.game_rows[y] & (1u << x))
      {
         /* the game's: for the far block alone */
         if (block >= 0)
            rrr_gfx_far_cell(x, y, block, v);
         continue;
      }
      z = CellZone(x, y);
      if (z != zone)
      {
         /* the game's test (0x8002de84), reaching further */
         if (zones <= 0)
            continue;
         for (k = 1; k <= reach; k++)
            if ((z + k) % zones == zone || (zone + k) % zones == z)
               break;
         if (k > reach)
            continue;
      }
      rrr_gfx.more_rows[y] |= 1u << x;
      if (block < 0 || rrr_gfx.more >= MORE_MAX)
         continue;
      rrr_gfx_far_cell(x, y, block, v);
      ApplyMatrixLV(VIEW, v, p);
      /* the game's depths, the far one twice as far */
      if (p[2] < near || p[2] > 2 * far)
         continue;
      e    = &rrr_gfx.list[4 * rrr_gfx.more++];
      e[0] = p[0];
      e[1] = p[1];
      e[2] = p[2];
      e[3] = block;
   }
   FREE = 0;
}

/* Room a cell's quads take at most */
#define CELL_ROOM   0x2000u
/* Room left for what is drawn after the course */
#define AFTER_ROOM  0x8000u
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
      ApplyMatrixLV(VIEW, &rrr_gfx.rel[3 * i], &rrr_gfx.half[4 * i]);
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
   rrr_gfx_course(rrr_gfx.half, rrr_gfx.cells, end - FAR_ROOM);
   for (i = 0; i < 32; i++)
      ROWS[i] = rrr_gfx.game_rows[i] | rrr_gfx.more_rows[i];
   RoadsideDraw();
   CarsDraw();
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
   u32 end = FRAME_BUF + FRAME_SIZE - AFTER_ROOM;
   u32 i;
   FREE = 1;
   rrr_gfx_course(rrr_gfx.list, rrr_gfx.more, end);
   if (PRIM_NEXT < end && end - PRIM_NEXT >= FAR_ROOM)
   {
      for (i = 0; i < 32; i++)
         ROWS[i] = rrr_gfx.more_rows[i];
      RoadsideDraw();
   }
   rrr_gfx_far_block(end);
   for (i = 0; i < 32; i++)
      ROWS[i] = rrr_gfx.game_rows[i];
   FREE = 0;
}
