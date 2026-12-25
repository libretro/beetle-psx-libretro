/* Final Fantasy VII: the pictures between what the vertical blank's callback
 * draws by itself, with no loop of the game's behind it: the way out of a
 * scene and off the world map, and the swirl into a fight.
 *
 * In a field's callback, before its own work, the pictures of the fields
 * after it are made here from what there is in VRAM, each into one of the
 * core's picture slots. Called by ff_fps.S as free work, on a stack in patch
 * memory; the callback then goes on as ever. */
#include "ff_addr.h"
#include "ff_between.h"

typedef unsigned int u32;
typedef int s32;

#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define GPU_DMA      (*(volatile u32 *)0x1f8010a8)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define PIC_W     368u   /* as the field's (ff_build.c) */
#define PIC_H     240u
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)

/* ff_fps.ld */
extern u32 ff[];
extern u32 ff_blank_req[4];

static u32 blank_req(u32 op, u32 slot, u32 xy, u32 present)
{
   volatile u32 *q = ff_blank_req;
   q[0] = op | slot << 8;
   q[1] = xy;
   q[2] = PIC_W | PIC_H << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* The presents of so many fields, from the next one on, and the first of
 * them. None where there are to be no pictures: the setting has none, or
 * the GPU still draws, or takes what is being loaded */
static u32 blank_presents(u32 fields, u32 *first)
{
   u32 r, np, nf;
   s32 v = VCOUNT;
   if (ff[0] < 2 || GPU_QUEUE_IN != GPU_QUEUE_OUT
         || (GPU_DMA & 0x01000000u)
         || (GPUSTAT & 0x14000000u) != 0x14000000u)
      return 0;
   r  = PICTURE_PORT;
   np = (r >> 24) & 15u;
   nf = r >> 28;
   if (!np || !nf)
      return 0;
   *first = ((r & 0xffffffu) - FF_PRESENT_IN(v, np, nf))
      + FF_PRESENT_AT(v + 1, np, nf);
   return FF_PRESENTS_AFTER(v + 1, fields, np, nf);
}

/* The picture for a present is drawn from here on, over what is shown at
 * xy: from one corner to another, dy where its drawing's row 0 is. 0: not to
 * be had */
#define AT(x, y) ((u32)(x) | (u32)(y) << 10)
static u32 blank_begin(u32 at, u32 xy, u32 mode, u32 from, u32 to, u32 dy)
{
   if (!blank_req(PIC_SAVE, at & 7u, xy, 0))
      return 0;
   GP0 = 0x01000000u;
   GP0 = 0xe1000400u | mode;   /* the area shown may be drawn */
   GP0 = 0xe2000000u;
   GP0 = 0xe3000000u | from;
   GP0 = 0xe4000000u | to;
   GP0 = 0xe5000000u | dy << 11;
   GP0 = 0xe6000000u;
   return 1;
}

#define blank_end(at, xy) blank_req(PIC_SHOW, (at) & 7u, xy, (at) & 0xffffffu)

/* ---- the way out ----------------------------------------------------
 * The loop has been left and the next module loads; the callback shows the
 * two frames in turn, a field each, and has the other darkened once more
 * (level + 1, by 0x10, or by 0x20 for the shorter one), for the next field:
 * the light goes down every second field, and what the two frames have, a
 * tick apart, comes in turn. The pictures are all from one of the frames, the
 * one darkened at the even levels, darkened by as much as it is short of the
 * light the present is to have, which goes down by half as much every field,
 * evenly over its presents. */

/* 3: the longer fade, 34 levels; another, not 0, the shorter, 18 */
#define FADE_ON      (*(volatile unsigned char *)FA_FADE_ON)
#define FADE_LEVEL   (((volatile short *)FA_FADE)[1])
#define BUF_INDEX    (*(volatile unsigned short *)FA_BUF_INDEX)
/* a display environment: where its area is */
#define DISP(i)      ((const volatile short *)(FA_DISPENV + (u32)(i) * 0x14u))

void ff_fade(void)
{
   const u32 longer = FADE_ON == 3;
   const u32 unit   = longer ? 8u : 16u, last = longer ? 0x22u : 0x12u;
   /* the level of the field whose callback this is */
   const u32 level  = (u32)FADE_LEVEL + 1u;
   u32 at, n, i, xy, area, frame;
   if (!level || level >= last)
      return;
   n = blank_presents(1, &at);
   /* (the callback has turned to the frame this field shows; the other is
    * darkened at this level) */
   frame = (BUF_INDEX ^ level ^ 1u) & 1u;
   xy    = (u32)DISP(frame)[0] | (u32)DISP(frame)[1] << 16;
   area  = AT(DISP(frame)[0], DISP(frame)[1]);
   for (i = 0; i < n; i++, at++)
   {
      u32 more = ((level & 1u) ? 1u : 2u) * unit + unit * i / n;
      /* (takes away) */
      if (!blank_begin(at, xy, 0x40u, area,
               area + AT(PIC_W - 1u, PIC_H - 1u), 0))
         return;
      GP0 = 0x62000000u | more | more << 8 | more << 16;
      GP0 = xy;
      GP0 = PIC_W | PIC_H << 16;
      blank_end(at, xy);
   }
}

/* ---- the swirl ------------------------------------------------------
 * The callback counts the fields and takes a step at the even ones. A step
 * draws the picture shown over itself, from the copy of it made at the step
 * before, as ten by seven squares turned and drawn larger, half of each; at
 * every fifth step a quarter is added instead; and in the end it goes dark.
 * It is one buffer, and is shown while it is drawn.
 *
 * At the odd fields the step before is all there, with its copy, and the next
 * one's squares are made. The pictures of the two fields after it are that
 * step in part: each corner as far on its way from where its texel is, and
 * the light as far on its way from what leaves the picture as it is. The last
 * of them is the step the game takes meanwhile. The same words of memory on
 * every release. */
#define SW_FIELDS    (*(volatile u32 *)FA_SWIRL_FIELDS)
#define SW_STEP      (*(volatile u32 *)FA_SWIRL_STEP)
#define SW_SQUARES   (*(volatile u32 *)FA_SWIRL_SQUARES)
#define SW_STEPS     0x4fu
#define SW_COLUMNS   10u
#define SW_ROWS      7u
#define SW_SHOWN     (232u << 16)
#define SW_TOP       240u

static u32 swirl_corner(u32 to, u32 x, u32 y, u32 part)
{
   const s32 tx = (short)to, ty = (s32)to >> 16;
   const s32 px = (s32)x + (((tx - (s32)x) * (s32)part) >> 12);
   const s32 py = (s32)y + (((ty - (s32)y) * (s32)part) >> 12);
   return ((u32)px & 0xffffu) | (u32)py << 16;
}

void ff_swirl(void)
{
   const u32 squares = SW_SQUARES;
   u32 at, n, i, row, column;
   if ((SW_FIELDS & 1u) || SW_STEP > SW_STEPS
         || squares - FA_SWIRL_LISTS >= 0x20000u)
      return;
   n = blank_presents(2, &at);
   for (i = 0; i < n; i++, at++)
   {
      const u32 part = ((i + 1u) << 12) / n;
      if (!blank_begin(at, SW_SHOWN, 0, AT(0, SW_TOP),
               AT(SW_COLUMNS * 32u - 1u, SW_TOP + SW_ROWS * 32u - 1u),
               SW_TOP))
         return;
      /* (in the order the game's list has them) */
      for (row = SW_ROWS; row--; )
         for (column = SW_COLUMNS; column--; )
         {
            const volatile u32 *p = (const volatile u32 *)(squares + 4u
                  + column * 0x118u + row * 0x28u);
            const u32 x = column * 32u, y = row * 32u;
            const u32 is = p[1] & 0xffu;
            /* what is added begins at none, what is halved at all */
            const u32 from = (p[5] >> 21 & 3u) == 3u ? 0u : 128u;
            const u32 c = from + (u32)((((s32)is - (s32)from) * (s32)part)
                  >> 12);
            GP0 = (p[1] & 0xff000000u) | c | c << 8 | c << 16;
            GP0 = swirl_corner(p[2], x, y, part);
            GP0 = p[3];
            GP0 = swirl_corner(p[4], x + 32u, y, part);
            GP0 = p[5];
            GP0 = swirl_corner(p[6], x, y + 32u, part);
            GP0 = p[7];
            GP0 = swirl_corner(p[8], x + 32u, y + 32u, part);
            GP0 = p[9];
         }
      blank_end(at, SW_SHOWN);
   }
}
