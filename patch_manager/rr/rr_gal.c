/* Ridge Racer (SCUS-94300): the game played while it loads, drawn once a
 * vertical blank.
 *
 * It ticks once a field: its frame (0x8002de6c) picks one of two buffers
 * by a count of frames (0x80130f0c) nothing else reads, the game
 * (0x8002d2b0) runs its logic (0x8002cbe0, left out while the race's pause
 * word is set) and draws everything, stepping the stars as it draws them,
 * and the wait for the frame's end (0x8002ddd4) shows the buffer.
 *
 * Its state is at *0x80176920, in quarter pixels: the count of ticks at
 * +0; 256 stars of twelve bytes from +8 (live, x, y, speed); a banner's
 * place at +0xc08; the ship's state at +0xc0c (1 there, from 2 its
 * explosion's count, 0 gone) and place at +0xc10; its shot at +0xc14
 * (x, y: flying while y is above 0, else drawn on the ship's nose);
 * fourteen enemies of eight bytes from +0xc1c (state: 0 there, from 1 its
 * explosion's count, -1 gone; kind; place) and eight enemy shots of six
 * from +0xc8c (x, y, speed: flying while y is above 0); the fade at
 * +0xcbe.
 *
 * Where a field of the game's is two vertical blanks, the first shows a
 * picture half a tick before the tick's own: everything as the tick
 * before left it - what was there, the frame of each explosion and wing,
 * the count the brightness goes by - and moved half of its way to where
 * the tick has it. So a shot the tick fired is still where it was fired
 * from (the enemy's shot half a step short of its first place, the
 * ship's on the nose), one the tick took away, at the bottom or where it
 * hit, is half a step further along its way, and what it hit is whole
 * until the tick's own picture. That picture is the game's own drawing
 * with the pause word set, made in patch memory, not in the game's.
 *
 * This is the wait's entry (0x8002ddf8) of the code in rr_fps.c, which
 * stays where it is with what it keeps: that code's count of vertical
 * blanks a tick and its half blank owed are read here, and its word that
 * keeps the stars from coming back while a picture is drawn again is
 * set. Built for the R3000 and kept in patch memory; see build.sh. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#define VSync       ((s32 (*)(s32))RRA_VSYNC)
#define ClearOTag   ((void (*)(u32, u32))RRA_CLEAROTAG)
#define GalaxianGame ((void (*)(void))RRA_GALAXIANGAME)
#define PutDrawEnv  ((void (*)(u32))RRA_PUTDRAWENV)
#define DrawOTag    ((void (*)(u32))RRA_DRAWOTAG)
#define DrawSync    ((s32 (*)(s32))RRA_DRAWSYNC)
#define PutDispEnv  ((void (*)(u32))RRA_PUTDISPENV)

#ifdef RRA_OLD_LIBETC
#include "rr_oldetc.h"
#else
#define VCOUNT      (*(volatile s32 *)RRA_VCOUNT)
#define VSYNC_V     (*(s32 *)RRA_VSYNC_V)
#define VSYNC_H     (*(u32 *)RRA_VSYNC_H)
#define RR_IDLE_TURN() (IDLE = 0)
#endif
#define GPUSTAT     (*(volatile u32 *)0x1f801814)
#define HCOUNT      (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_IDLE_PORT of patch_manager.h */
#define IDLE        (*(volatile u32 *)0x1f802060)
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define PRIM_NEXT   (*(u32 *)0x1f800000)
#define RACE_PAUSED (*(u16 *)RRA_RACE_PAUSED)
#define GAL         (*(u32 *)RRA_GAL)
#define GAL_COUNT   (*(u32 *)RRA_GAL_COUNT)
#define GAL_BUFFER  (*(u32 *)RRA_GAL_BUFFER)
#define GAL_CLEAR   (*(u16 *)RRA_GAL_CLEAR)
#define GAL_FB(i)   (RRA_FRAME0 + (u32)(i) * 0x22bf4u)
#define GAL_STARS   256
#define GAL_ENEMIES 14
#define GAL_SHOTS   8

/* rr_fps.c's: struct rr_fps's n and half, struct rr_galaxian's drawing
 * (build.sh checks where rr and rr_gal are) */
#define RR_N        (*(u32 *)RRA_FPS_STATE)
#define RR_HALF     (*(u32 *)(RRA_FPS_STATE + 0xc))
#define RR_DRAWING  (*(u32 *)(RRA_FPS_STATE + 0x1004))

/* What the tick before left, and whether it is that */
struct rr_shots
{
   u32 tick;
   s16 banner[2];
   s16 ship_state;
   s16 ship[2];
   s16 shot[2];
   s16 enemy[GAL_ENEMIES][4];
   s16 shots[GAL_SHOTS][3];
   u8 star[GAL_STARS];      /* bit 0: live when the tick had drawn and
                               stepped; bit 1: the same a tick earlier */
};
/* in the state (rr_gal.ld): that; the tick's own, kept while the picture
 * between is drawn; each star's y, kept likewise; and a frame of the
 * game's for that picture: an ordering table of 0x2c0 from 0x70 and the
 * primitives from 0xb70 */
extern struct rr_shots rr_shots;
extern struct rr_shots rr_shots_now;
extern s16 rr_shots_star_y[GAL_STARS];
extern u8 rr_shots_frame[];
typedef char rr_shots_fits[sizeof(struct rr_shots) <= 0x400 ? 1 : -1];

static s32 gal_sync(u32 n)
{
   u32 from  = HCOUNT;
   s32 lines = (s32)((from - VSYNC_H) & 0xffff);
   s32 until = VSYNC_V + (s32)n - 1;
   u32 stat  = GPUSTAT;
   if (until < VCOUNT)
      until = VCOUNT;
   while (VCOUNT <= until)
   {
      RR_IDLE_TURN();
      if (((HCOUNT - from) & 0xffff) > 0x2000)
         return VSync(0);
   }
#ifndef RRA_OLD_LIBETC
   if ((stat & 0x80000) && (s32)(stat ^ GPUSTAT) >= 0)
      while (!((stat ^ GPUSTAT) & 0x80000000)
            && ((HCOUNT - from) & 0xffff) <= 0x2000)
         ;
#else
   (void)stat;
#endif
   VSYNC_V = VCOUNT;
   VSYNC_H = HCOUNT;
   return lines;
}

#define HALF(p, c) ((s16)((p) + ((c) - (p)) / 2))

static void gal_take(u32 g)
{
   struct rr_shots *k = &rr_shots;
   const s16 *p       = (const s16 *)(g + 0xc08);
   const s16 *star    = (const s16 *)(g + 8);
   s16 *q;
   u32 i;

   k->tick       = *(u32 *)g;
   k->banner[0]  = p[0];
   k->banner[1]  = p[1];
   k->ship_state = p[2];
   k->ship[0]    = p[4];
   k->ship[1]    = p[5];
   k->shot[0]    = p[6];
   k->shot[1]    = p[7];
   p             = (const s16 *)(g + 0xc1c);
   q             = &k->enemy[0][0];
   for (i = 0; i < GAL_ENEMIES * 4; i++)
      *q++ = *p++;
   p             = (const s16 *)(g + 0xc8c);
   q             = &k->shots[0][0];
   for (i = 0; i < GAL_SHOTS * 3; i++)
      *q++ = *p++;
   for (i = 0; i < GAL_STARS; i++, star += 6)
      k->star[i] = (u8)(((k->star[i] << 1) | (star[0] != 0)) & 3);
}

/* The picture half a tick before the tick's own, drawn into area to */
static void gal_between(u32 g, u32 to)
{
   struct rr_shots *k = &rr_shots;
   u32 fb       = (u32)rr_shots_frame;
   u32 frame    = FRAME_BUF;
   u32 prim     = PRIM_NEXT;
   u16 pause    = RACE_PAUSED;
   u16 clear    = GAL_CLEAR;
   u16 fade     = *(u16 *)(g + 0xcbe);
   s16 *p       = (s16 *)(g + 0xc08);
   s16 *e       = (s16 *)(g + 0xc1c);
   s16 *s       = (s16 *)(g + 0xc8c);
   s16 *star    = (s16 *)(g + 8);
   u32 i;

   rr_shots_now.tick       = *(u32 *)g;
   rr_shots_now.banner[0]  = p[0];
   rr_shots_now.banner[1]  = p[1];
   rr_shots_now.ship_state = p[2];
   rr_shots_now.ship[0]    = p[4];
   rr_shots_now.ship[1]    = p[5];
   rr_shots_now.shot[0]    = p[6];
   rr_shots_now.shot[1]    = p[7];

   *(u32 *)g = k->tick;
   p[0]      = HALF(k->banner[0], p[0]);
   p[1]      = HALF(k->banner[1], p[1]);
   p[2]      = k->ship_state;
   p[4]      = HALF(k->ship[0], p[4]);
   p[5]      = HALF(k->ship[1], p[5]);
   p[6]      = k->shot[0];
   p[7]      = k->shot[1];
   if (p[7] > 0)
   {
      /* flying: half of its step up, and not onto the nose yet */
      p[7] = (s16)(p[7] - 8);
      if (p[7] < 1)
         p[7] = 1;
   }
   else if (rr_shots_now.shot[1] > 0)
   {
      /* fired in the tick: from the nose, which is drawn 8 below where
       * the tick has it, half of that way, beside the ship as drawn */
      p[6] = (s16)(p[4] + 4);
      p[7] = (s16)(rr_shots_now.shot[1] + 4);
   }
   for (i = 0; i < GAL_ENEMIES; i++, e += 4)
   {
      rr_shots_now.enemy[i][0] = e[0];
      rr_shots_now.enemy[i][2] = e[2];
      rr_shots_now.enemy[i][3] = e[3];
      e[0]            = k->enemy[i][0];
      if (e[0])
      {
         /* its explosion stays where it was hit */
         e[2] = k->enemy[i][2];
         e[3] = k->enemy[i][3];
      }
      else
      {
         e[2] = HALF(k->enemy[i][2], e[2]);
         e[3] = HALF(k->enemy[i][3], e[3]);
      }
   }
   for (i = 0; i < GAL_SHOTS; i++, s += 3)
   {
      rr_shots_now.shots[i][0] = s[0];
      rr_shots_now.shots[i][1] = s[1];
      if (k->shots[i][1] > 0)
      {
         /* flying before the tick: half a step on, though the tick took
          * it away */
         s[0] = k->shots[i][0];
         s[1] = (s16)(k->shots[i][1] + k->shots[i][2] / 2);
      }
      else if (s[1] > 0)
         /* fired in the tick, which also moved it a step: half a step
          * short of there */
         s[1] = (s16)(s[1] - s[2] / 2);
   }
   for (i = 0; i < GAL_STARS; i++, star += 6)
   {
      /* the tick drew the star, then stepped it: half a step before
       * where it drew it, if it was there to draw (one that came back
       * in the tick was not) */
      s32 y                = star[2];
      rr_shots_now.star[i] = (u8)star[0];
      rr_shots_star_y[i]   = (s16)y;
      if (k->star[i] & 1)
      {
         star[0] = 1;
         star[2] = (s16)(y - star[3] - star[3] / 2);
      }
      else if ((k->star[i] & 2) && !star[0] && y > 0
            && y - star[3] / 2 < 0x3c0)
      {
         /* the tick before drew it last and stepped it off the bottom:
          * half of that step, while that is still on the screen (one
          * the game brought back in this very tick is another star) */
         star[0] = 1;
         star[2] = (s16)(y - star[3] / 2);
      }
      else
         star[0] = 0;
   }

   FRAME_BUF   = fb;
   PRIM_NEXT   = fb + 0xb70;
   ClearOTag(fb + 0x70, 0x2c0);
   RACE_PAUSED = 1;
   RR_DRAWING  = 1;
   GalaxianGame();
   RR_DRAWING  = 0;
   RACE_PAUSED = pause;
   PutDrawEnv(GAL_FB(to));
   DrawOTag(fb + 0x70);
   DrawSync(0);
   FRAME_BUF   = frame;
   PRIM_NEXT   = prim;

   star = (s16 *)(g + 8);
   for (i = 0; i < GAL_STARS; i++, star += 6)
   {
      star[0] = rr_shots_now.star[i];
      star[2] = rr_shots_star_y[i];
   }
   s = (s16 *)(g + 0xc8c);
   for (i = 0; i < GAL_SHOTS; i++, s += 3)
   {
      s[0] = rr_shots_now.shots[i][0];
      s[1] = rr_shots_now.shots[i][1];
   }
   e = (s16 *)(g + 0xc1c);
   for (i = 0; i < GAL_ENEMIES; i++, e += 4)
   {
      e[0] = rr_shots_now.enemy[i][0];
      e[2] = rr_shots_now.enemy[i][2];
      e[3] = rr_shots_now.enemy[i][3];
   }
   p[0]      = rr_shots_now.banner[0];
   p[1]      = rr_shots_now.banner[1];
   p[2]      = rr_shots_now.ship_state;
   p[4]      = rr_shots_now.ship[0];
   p[5]      = rr_shots_now.ship[1];
   p[6]      = rr_shots_now.shot[0];
   p[7]      = rr_shots_now.shot[1];
   *(u32 *)g = rr_shots_now.tick;
   GAL_CLEAR           = clear;
   *(u16 *)(g + 0xcbe) = fade;
}

/* The wait for the end of the game's frame (VSync(0) at 0x8002ddf8), a
 * field of the game's: n/2 vertical blanks. Where that is two and the
 * game has moved one tick since the last wait, the first shows the
 * picture between, drawn over the area the tick drew, which is not on
 * the screen yet; the tick's own picture, its own list drawn again, goes
 * into the other area for the second, which the wait's caller shows; the
 * next tick draws into the one not shown, which the count of frames is
 * moved on once more for */
s32 rr_shots_wait(void)
{
   u32 v, k, j, g;
   s32 lines;
   u32 n = RR_N;
   if (n < 2)
      return VSync(0);
   v       = n + RR_HALF;
   RR_HALF = v & 1;
   k       = v >> 1;
   g       = GAL;
   if (k >= 2 && g && *(u32 *)g == rr_shots.tick + 1)
   {
      j = GAL_BUFFER & 1;
      gal_between(g, j);
      gal_sync(1);
      PutDispEnv(GAL_FB(1 - j) + 0x5c);
      PutDrawEnv(GAL_FB(1 - j));
      DrawOTag(GAL_FB(j) + 0x70);
      DrawSync(0);
      GAL_BUFFER = 1 - j;
      GAL_COUNT++;
      k--;
   }
   lines = gal_sync(k);
   if (g)
      gal_take(g);
   return lines;
}
