/* Ridge Racer Revolution (SLUS-00214): Galaxian, played while the game
 * loads, drawn once a vertical blank.
 *
 * It ticks once a field: its frame (0x8002a014) runs the logic and then
 * the drawing (0x800273ec) into one of two buffers, chosen by a count of
 * frames (0x80194fd8) that nothing else reads; its wait for the frame's
 * end (0x80029f14) shows the buffer. In quarter pixels: 128 stars of
 * twelve bytes at 0x801dcabc (x, y, speed; stepped by the logic, and put
 * back at the top with another x when they leave the bottom); ten
 * enemies of sixteen bytes at 0x80072394 (kind; state: 0 there, from 1
 * its explosion's count, -1 none; place; speed; turn in 4096ths; where
 * on its path); the ship and what it fires, seven of eight bytes at
 * 0x80072434 (state, -1 for none; x; y; speed). No enemy fires. The
 * drawing counts its calls (0x801dca24) and beats the enemies' wings by
 * that count.
 *
 * Where a field of the game's is two vertical blanks, the first shows a
 * picture half a tick before the tick's own: everything as the tick
 * before left it - what was there, each explosion's frame, the wings'
 * beat - and moved half of its way to where the tick has it. A shot
 * flying before the tick is half a step on, though the tick took it
 * away where it hit; one the tick fired is half a step short of its
 * first place, over the ship as drawn; an enemy the tick hit is whole
 * until the tick's own picture; a star the tick put back at the top
 * stays where it was. Then the tick's own picture again.
 *
 * This is the wait's entry (0x80029fa8) of the code in rrr_fps.c, which
 * stays where it is with what it keeps: that code's count of vertical
 * blanks a tick and its half blank owed are read here. Built for the
 * R3000 and kept in patch memory; see build.sh. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

#define VSync       ((s32 (*)(s32))RRA_VSYNC)
#define GalaxianDraw ((void (*)(void))RRA_GALAXIANDRAW)
#define ClearOTag   ((void (*)(u32, u32))RRA_CLEAROTAG)
#define PutDrawEnv  ((void (*)(u32))RRA_PUTDRAWENV)
#define DrawOTag    ((void (*)(u32))RRA_DRAWOTAG)
#define DrawSync    ((s32 (*)(s32))RRA_DRAWSYNC)
#define PutDispEnv  ((void (*)(u32))RRA_PUTDISPENV)

#define VCOUNT      (*(volatile s32 *)RRA_VCOUNT)
#define VSYNC_V     (*(s32 *)RRA_VSYNC_V)
#define VSYNC_H     (*(u32 *)RRA_VSYNC_H)
#define GPUSTAT     (*(volatile u32 *)0x1f801814)
#define HCOUNT      (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_IDLE_PORT of patch_manager.h */
#define IDLE        (*(volatile u32 *)0x1f802060)
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define PRIM_NEXT   (*(u32 *)0x1f800000)
#define GAL_COUNT   (*(u32 *)RRA_GAL_COUNT)
#define GAL_BUFFER  (*(u32 *)RRA_GAL_BUFFER)
#define GAL_STATE   (*(u32 *)RRA_GAL_STATE)
#define GAL_PLAYING 2
#define GAL_TICK    (*(u16 *)RRA_GAL_TICK)
#define GAL_FRAMES  (*(u16 *)RRA_GAL_FRAMES)
#define GAL_STARS   ((s16 *)RRA_GAL_STARS)
#define GAL_ENEMIES ((s16 *)RRA_GAL_ENEMIES)
#define GAL_SHIPS   ((s16 *)RRA_GAL_SHIPS)
#define NUM_STARS   128
#define NUM_ENEMIES 10
#define NUM_SHIPS   7
#define GAL_FB(i)   (RRA_FRAME0 + (u32)(i) * 0x23750u)

/* rrr_fps.c's: struct rr_fps's n and half (build.sh checks where rr is) */
#define RR_N        (*(u32 *)RRA_FPS_STATE)
#define RR_HALF     (*(u32 *)(RRA_FPS_STATE + 0xc))

/* What a tick left, and whether Galaxian was being played */
struct rrr_shots
{
   u32 tick;
   u32 playing;
   s16 star[NUM_STARS][2];
   s16 enemy[NUM_ENEMIES][8];
   s16 ship[NUM_SHIPS][4];
};
/* in the state (rrr_gal.ld): the tick before's; the tick's own, kept
 * while the picture between is drawn; and a frame of the game's for that
 * picture: an ordering table of 0x2c0 from 0xcc, primitives from 0x16cc */
extern struct rrr_shots rrr_shots;
extern struct rrr_shots rrr_shots_now;
extern unsigned char rrr_shots_frame[];
typedef char rrr_shots_fits[sizeof(struct rrr_shots) <= 0x400 ? 1 : -1];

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
      IDLE = 0;
      if (((HCOUNT - from) & 0xffff) > 0x2000)
         return VSync(0);
   }
   if ((stat & 0x80000) && (s32)(stat ^ GPUSTAT) >= 0)
      while (!((stat ^ GPUSTAT) & 0x80000000)
            && ((HCOUNT - from) & 0xffff) <= 0x2000)
         ;
   VSYNC_V = VCOUNT;
   VSYNC_H = HCOUNT;
   return lines;
}

#define HALF(p, c) ((s16)((p) + ((c) - (p)) / 2))

static void gal_take(struct rrr_shots *k)
{
   const s16 *p;
   s16 *q;
   u32 i;

   k->tick = GAL_TICK;
   p       = GAL_STARS;
   for (i = 0; i < NUM_STARS; i++, p += 6)
   {
      k->star[i][0] = p[0];
      k->star[i][1] = p[1];
   }
   p = GAL_ENEMIES;
   q = &k->enemy[0][0];
   for (i = 0; i < NUM_ENEMIES * 8; i++)
      *q++ = *p++;
   p = GAL_SHIPS;
   q = &k->ship[0][0];
   for (i = 0; i < NUM_SHIPS * 4; i++)
      *q++ = *p++;
}

/* An enemy's step along x (axis 0) or y: its speed the way it is turned,
 * for the four ways a path starts and ends in, 0 for a turn under way */
static s32 gal_step(const s16 *e, u32 axis)
{
   s32 turn = e[5] & 0xfff;
   if (turn == (axis ? 0x800 : 0x400))
      return e[4];
   if (turn == (axis ? 0 : 0xc00))
      return -e[4];
   return 0;
}

/* The moving things: where the picture between has them (between), or
 * as the tick left them */
static void gal_put(u32 between)
{
   const struct rrr_shots *k = &rrr_shots;
   const struct rrr_shots *c = &rrr_shots_now;
   s16 *p;
   u32 i;

   p = GAL_STARS;
   for (i = 0; i < NUM_STARS; i++, p += 6)
   {
      /* one the tick put back at the top (it only ever goes down) is
       * left where it was */
      if (between && c->star[i][1] >= k->star[i][1])
      {
         p[0] = k->star[i][0];
         p[1] = HALF(k->star[i][1], c->star[i][1]);
      }
      else if (between)
      {
         p[0] = k->star[i][0];
         p[1] = k->star[i][1];
      }
      else
      {
         p[0] = c->star[i][0];
         p[1] = c->star[i][1];
      }
   }
   p = GAL_ENEMIES;
   for (i = 0; i < NUM_ENEMIES; i++, p += 8)
   {
      const s16 *e = k->enemy[i];
      const s16 *n = c->enemy[i];
      if (!between)
      {
         p[0] = n[0];
         p[1] = n[1];
         p[2] = n[2];
         p[3] = n[3];
         p[5] = n[5];
         continue;
      }
      /* its kind and state as they were; on its path before the tick and
       * after it: on its way, turned by the short way round */
      p[0] = e[0];
      p[1] = e[1];
      p[2] = e[2];
      p[3] = e[3];
      p[5] = e[5];
      if (e[1] != 0 || n[1] < 0)
         continue;
      if (e[4] && n[4])
      {
         s32 turn = ((n[5] - e[5] + 0x800) & 0xfff) - 0x800;
         p[2]     = HALF(e[2], n[2]);
         p[3]     = HALF(e[3], n[3]);
         p[5]     = (s16)(e[5] + turn / 2);
      }
      else if (n[4])
      {
         /* waiting off the screen until the tick put it at its path's
          * start and moved it a step: half a step short of there */
         p[2] = (s16)(n[2] - gal_step(n, 0) / 2);
         p[3] = (s16)(n[3] - gal_step(n, 1) / 2);
         p[5] = n[5];
      }
      else if (e[4])
      {
         /* its path ended in the tick, which put it away: half a step
          * on from where it was */
         p[2] = (s16)(e[2] + gal_step(e, 0) / 2);
         p[3] = (s16)(e[3] + gal_step(e, 1) / 2);
      }
   }
   p = GAL_SHIPS;
   for (i = 0; i < NUM_SHIPS; i++, p += 4)
   {
      const s16 *e = k->ship[i];
      const s16 *n = c->ship[i];
      if (!between)
      {
         p[0] = n[0];
         p[1] = n[1];
         p[2] = n[2];
         continue;
      }
      p[0] = e[0];
      if (i == 1 || i == 2)
      {
         /* a shot. Flying before the tick: half a step on, whatever
          * the tick did with it. Fired in the tick, which also moved it
          * a step: half a step short of there, over the ship as drawn */
         if (e[0] != -1)
         {
            p[1] = e[1];
            p[2] = (s16)(e[2] + e[3] / 2);
         }
         else if (n[0] != -1)
         {
            p[0] = n[0];
            p[1] = HALF(k->ship[0][1], c->ship[0][1]);
            p[2] = (s16)(n[2] - n[3] / 2);
         }
      }
      else if (e[0] != -1 && n[0] != -1)
      {
         p[1] = HALF(e[1], n[1]);
         p[2] = HALF(e[2], n[2]);
      }
      else
      {
         p[1] = e[1];
         p[2] = e[2];
      }
   }
}

/* Galaxian's picture as its frame draws it, in the frame at fb, into the
 * area of the frame at area; the drawing's count as seen there */
static void gal_draw(u32 fb, u32 area, u16 frames)
{
   u16 count  = GAL_FRAMES;
   FRAME_BUF  = fb;
   PRIM_NEXT  = fb + 0x16cc;
   ClearOTag(fb + 0xcc, 0x2c0);
   GAL_FRAMES = frames;
   GalaxianDraw();
   GAL_FRAMES = count;
   PutDrawEnv(area);
   DrawOTag(fb + 0xbc8);
   DrawSync(0);
}

/* Galaxian's wait for the end of its frame (VSync(0) at 0x80029fa8), a
 * field of the game's: n/2 vertical blanks. Where that is two and the
 * game has been played one tick on since the last wait, the first shows
 * the picture between, drawn over the buffer the tick drew, which is not
 * on the screen, and the tick's own picture is drawn again into the
 * other one for the second, which the wait's caller shows. The next tick
 * draws into the one not shown, which the count of frames is moved on
 * once more for. Nothing of the game's own runs more than once */
s32 rrr_shots_wait(void)
{
   u32 v, k, j;
   u32 n       = RR_N;
   u32 playing = GAL_STATE == GAL_PLAYING;
   if (n < 2)
      return VSync(0);
   v       = n + RR_HALF;
   RR_HALF = v & 1;
   k       = v >> 1;
   if (playing && k >= 2 && rrr_shots.playing
         && GAL_TICK == (u16)(rrr_shots.tick + 1))
   {
      u16 frames = GAL_FRAMES;
      j = GAL_BUFFER & 1;
      gal_take(&rrr_shots_now);
      gal_put(1);
      gal_draw((u32)rrr_shots_frame, GAL_FB(j), (u16)(frames - 2));
      gal_put(0);
      gal_sync(1);
      PutDispEnv(GAL_FB(1 - j) + 0x5c);
      gal_draw(GAL_FB(1 - j), GAL_FB(1 - j), (u16)(frames - 1));
      GAL_BUFFER = 1 - j;
      GAL_COUNT++;
      k--;
   }
   gal_sync(k);
   if (playing)
      gal_take(&rrr_shots);
   rrr_shots.playing = playing;
   return 0;
}
