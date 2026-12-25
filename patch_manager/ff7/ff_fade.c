/* Final Fantasy VII: the way out of a scene, or off the world map, between
 * its fields.
 *
 * The loop has been left and the next module loads; the vertical blank's
 * callback shows the two frames in turn, a field each, and has the other
 * darkened once more (level + 1, by 0x10, or by 0x20 for the shorter one),
 * for the next field: the light goes down every second field, and what the
 * two frames have, a tick apart, comes in turn. In a field's callback, before its own
 * drawing, the pictures of the field after it are made here, all from one of
 * the frames, the one darkened at the even levels: it is put into the core's
 * picture slots darkened by as much as it is short of the light the present
 * is to have, which goes down by half as much every field, evenly over its
 * presents.
 *
 * Called by ff_fps.S in place of the callback's own routine, which it then
 * goes on to; in patch memory, on a stack there. */
#include "ff_addr.h"
#include "ff_between.h"

typedef unsigned int u32;
typedef int s32;

#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define GPU_DMA      (*(volatile u32 *)0x1f8010a8)
#define FREE         (*(volatile u32 *)0x1f802068)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define PIC_W     368u   /* as the field's (ff_build.c) */
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)
/* 3: the longer fade, 34 levels; another, not 0, the shorter, 18 */
#define FADE_ON      (*(volatile unsigned char *)FA_FADE_ON)
#define FADE_LEVEL   (((volatile short *)FA_FADE)[1])
#define BUF_INDEX    (*(volatile unsigned short *)FA_BUF_INDEX)
/* a display environment: where its area is */
#define DISP(i)      ((const volatile short *)(FA_DISPENV + (u32)(i) * 0x14u))

/* ff_fps.ld */
extern u32 ff[];
extern u32 ff_fade_req[4];

static u32 fade_req(u32 op, u32 slot, u32 xy, u32 present)
{
   volatile u32 *q = ff_fade_req;
   q[0] = op | slot << 8;
   q[1] = xy;
   q[2] = PIC_W | 240u << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

void ff_fade(void)
{
   const u32 longer = FADE_ON == 3;
   const u32 unit   = longer ? 8u : 16u, last = longer ? 0x22u : 0x12u;
   /* the level of the field whose callback this is */
   const u32 level  = (u32)FADE_LEVEL + 1u;
   u32 r, np, nf, base, flip, n, i, xy, frame;
   s32 v = VCOUNT;
   if (ff[0] < 2 || !level || level >= last)
      return;
   /* the GPU still drawing, or loading what is next: none for this field */
   if (GPU_QUEUE_IN != GPU_QUEUE_OUT || (GPU_DMA & 0x01000000u)
         || (GPUSTAT & 0x14000000u) != 0x14000000u)
      return;
   r  = PICTURE_PORT;
   np = (r >> 24) & 15u;
   nf = r >> 28;
   if (!np || !nf)
      return;
   base  = (r & 0xffffffu) - FF_PRESENT_IN(v, np, nf);
   flip  = base + FF_PRESENT_AT(v + 1, np, nf);
   n     = FF_PRESENTS_AFTER(v + 1, 1, np, nf);
   /* (the callback has turned to the frame this field shows; the other is
    * darkened at this level) */
   frame = (BUF_INDEX ^ level ^ 1u) & 1u;
   xy    = (u32)DISP(frame)[0] | (u32)DISP(frame)[1] << 16;
   for (i = 0; i < n; i++)
   {
      const u32 at = (flip + i) & 0xffffffu;
      u32 more = ((level & 1u) ? 1u : 2u) * unit + unit * i / n;
      if (!fade_req(PIC_SAVE, at & 7u, xy, 0))
         return;
      GP0 = 0xe1000440u;   /* takes away; the area shown may be drawn */
      GP0 = 0xe3000000u | (xy & 0x3ffu) | (xy >> 16) << 10;
      GP0 = 0xe4000000u | ((xy & 0x3ffu) + PIC_W - 1u)
         | ((xy >> 16) + 239u) << 10;
      GP0 = 0xe5000000u;
      GP0 = 0xe6000000u;
      GP0 = 0x62000000u | more | more << 8 | more << 16;
      GP0 = xy;
      GP0 = PIC_W | 240u << 16;
      fade_req(PIC_SHOW, at & 7u, xy, at);
   }
}
