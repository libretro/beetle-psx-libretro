/* Ridge Racer: the race drawn once a vertical blank.
 *
 * The game's loop is: clear the ordering table, tick the CD and the sound,
 * run the mode's handler (a tick of the game, and its picture), wait for
 * the frame's end, read the pad, show the picture. A race waits two fields.
 *
 * Here the loop runs once a vertical blank while a race is on, or the
 * race the title screen gives way to, or a race's replay, n of them a
 * tick. The first loop of a tick is the game's own: the pad it read, its
 * tick of the CD and the sound, its handler. Where each car stood before
 * the handler and where it stands after are kept, and that loop and the
 * ones after it draw the cars and the view from them in between, the last
 * where the handler left them, with the routine the game's pause draws its
 * picture with. Nothing the game counts or decides runs more than once a
 * tick, and what drawing a picture changes in the game's memory is put
 * back after each one: the game goes on from what its own handler left.
 *
 * Built for the R3000 and kept in the game's unused heap (SCUS-94300) or
 * in patch memory (the other versions); see build.sh. The addresses are
 * SCUS-94300's, each version's in its rr_<serial>.h. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

#define VSync       ((s32 (*)(s32))RRA_VSYNC)
#define PadRead     ((void (*)(void))RRA_PADREAD)
#define CdTick      ((void (*)(void))RRA_CDTICK)
#define SoundTick   ((void (*)(void))RRA_SOUNDTICK)
#define ClearOTag   ((void (*)(u32, u32))RRA_CLEAROTAG)
#define RaceSigns   ((void (*)(u32))RRA_RACESIGNS)
#define ViewMatrix  ((void (*)(void))RRA_VIEWMATRIX)
#define CarDraw     ((void (*)(u32, u32))RRA_CARDRAW)
#define RotateY     ((void (*)(u32, s32))RRA_ROTATEY)
#define Sine        ((s32 (*)(s32))RRA_SINE)
#define RaceHud     ((void (*)(void))RRA_RACEHUD)
#define TrackDraw    ((void (*)(void))RRA_TRACKDRAW)
#define RoadsideDraw ((void (*)(void))RRA_ROADSIDEDRAW)
#define SceneryDraw  ((void (*)(void))RRA_SCENERYDRAW)
#define LeaderDraw   ((void (*)(void))RRA_LEADERDRAW)
#define EffectsDraw  ((void (*)(void))RRA_EFFECTSDRAW)
#define DemoTitles   ((void (*)(void))RRA_DEMOTITLES)
#define ReplayResult ((void (*)(u32))RRA_REPLAYRESULT)
#define ScreenFade   ((void (*)(s32, u32))RRA_SCREENFADE)
#define TimeUpText   ((void (*)(s32))RRA_TIMEUPTEXT)
#define CarsDraw     ((void (*)(void))RRA_CARSDRAW)
#define Credits      ((void (*)(u32))RRA_CREDITS)
#define Window       ((u32 (*)(u32, u32, s32, s32))RRA_WINDOW)
#define FacesBack    ((u32 (*)(u32))RRA_FACESBACK)
#define BackSign     ((void (*)(s32))RRA_BACKSIGN)
#define RotateX     ((void (*)(u32, s32))RRA_ROTATEX)
#define RotateZ     ((void (*)(u32, s32))RRA_ROTATEZ)
#define Stream      ((void (*)(void))RRA_STREAM)
#define NameRing    ((void (*)(void))RRA_NAMERING)
#define NameBack    ((void (*)(void))RRA_NAMEBACK)
#define RaceHandler   RRA_RACEHANDLER
#define NameHandler   RRA_NAMEHANDLER
#define DemoHandler   RRA_DEMOHANDLER
#define ReplayHandler RRA_REPLAYHANDLER
#define EndingHandler RRA_ENDINGHANDLER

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
#define FRAME_WAIT  (*(u16 *)RRA_FRAME_WAIT)
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define OT_END      (*(u32 *)0x1f800038)
#define PRIM_NEXT   (*(u32 *)0x1f800000)
#define GAME_MODE   (*(u16 *)RRA_GAME_MODE)
#define RACE_PAUSED (*(u16 *)RRA_RACE_PAUSED)
#define RACE_STATE  (*(s16 *)RRA_RACE_STATE)
#define RACE_FRAME  (*(u16 *)RRA_RACE_FRAME)
#define VIEW         ((s32 *)RRA_VIEW)
#define TRACK_MIRROR (*(s16 *)RRA_TRACK_MIRROR)
#define VIEW_MODE   (*(u32 *)RRA_VIEW_MODE)
#define VIEW_CAR    (*(u32 *)RRA_VIEW_CAR)
#define PLAYER_RANK (*(s16 *)RRA_PLAYER_RANK)
#define RACE_END    (*(s32 *)RRA_RACE_END)
#define FADE_WHITE  (*(s32 *)RRA_FADE_WHITE)
#define PLAYER_B4   (*(s32 *)(PLAYER + 0xb4))
#define REPLAY_END  (*(s32 *)RRA_REPLAY_END)
#define REPLAY_WON  (*(s32 *)RRA_REPLAY_WON)

/* the screen a record's name is put in on: the angle its ring of letters
 * is turned to, forty letters of 0x100, and what counts its leaving */
#define NAME_RING   (*(s32 *)RRA_NAME_RING)
#define NAME_LEAVES (*(s32 *)RRA_NAME_LEAVES)
#define RING_TURN   0x2800

#define PLAYER      RRA_PLAYER
#define CARS        RRA_CARS
#define CAR_SIZE    0x114u
#define NUM_CARS    12
#define NUM_OBJS    (NUM_CARS + 1)

/* A car that moved further than this in a tick was put there */
#define MOVE_MAX    0x300

/* What flies over the course, moved by the race's handler once a tick
 * (0x80038328, 0x80038c74, 0x8003922c, 0x80039924) and drawn by it and
 * by its pause (0x80038a30, 0x80038fe4, 0x80039574, 0x80039c28): a
 * helicopter, whose rotor turns by the tick's count; an airliner; eight
 * and six more of 0x34 and 0x38 bytes. For each its place, three words,
 * and the words of its angles, at most three */
#define NUM_FLYERS  16

static u32 rr_flyer_place(u32 i)
{
   if (i == 0)
      return RRA_FLY0;
   if (i == 1)
      return RRA_FLY1;
   if (i < 10)
      return RRA_FLY2 + (i - 2) * 0x34u;
   return RRA_FLY10 + (i - 10) * 0x38u;
}

/* How far from its place the j-th angle of flyer i is, 0 for none */
static u32 rr_flyer_angle(u32 i, u32 j)
{
   if (i == 0)
      return 0x30 + 4 * j;
   if (i == 1)
      return 0;
   if (i < 10)
      return j ? 0 : 0xc;
   return j < 2 ? 0x10 + 4 * j : 0;
}

/* What drawing a picture leaves behind in the game's memory */
struct rr_span
{
   u32 address;
   u32 words;
};

/* What of the course is in sight, and what the gauges and the models
 * work in */
static const struct rr_span rr_draw_spans[] = {
   {RRA_LIST, 256}, {RRA_ROWS, 32}, {RRA_SPAN3, 2}, {RRA_SPAN4, 3},
   {RRA_VIEWS16, 5}
};
#define DRAW_WORDS 298

struct rr_fps
{
   u32 n;         /* loops a tick: the core's, 2 at 60 fields a second */
   u32 phase;     /* the loop of the tick this one is */
   u32 active;    /* this tick is drawn in between */
   u32 half;      /* half a vertical blank owed to the next wait */
   s32 tick;      /* the vertical blank the tick began at */
   u32 skipped;   /* the handler left its picture to be drawn here */
   u32 handler;   /* the game's handler is running */
   u32 demo;      /* the tick's scene: 0 a race, or as rr_scene has it */
   s32 back;      /* sixteenths of a tick the picture drawn is before it */
   s32 prev_rank;
   s32 cur_rank;
   s32 state;        /* the race's state as the handler found it */
   s32 prev_window;  /* the line the picture's window began at, or -1 */
   s32 cur_window;
   /* where the player and the twelve cars stood before the tick and stand
    * after it, each three of place and three of angle; then the view. The
    * after in obj[now], the before in the other */
   s32 obj[2][NUM_OBJS + 1][6];
   u32 cur_draw[DRAW_WORDS];
   u32 period;    /* loops this tick has: n, or a field's on a screen that
                     ticks once a field */
   u32 owed;      /* vertical blanks the next wait is, where the tick's
                     length was taken already */
   s32 prev_ring; /* the ring of letters before the tick, and after */
   s32 cur_ring;
   /* where what flies stood before the tick and stands after it, as obj */
   s32 fly[2][NUM_FLYERS][6];
   u32 now;
   u32 kept;      /* obj[now] and fly[now] are where all stands: no handler
                     has run since they were taken */
#ifdef RRA_REAL_PHASE
   u32 real;      /* the Real type's race: the handler runs every loop, a
                     tick of the game's a vertical blank */
#endif
};
#define PREV     rr.obj[rr.now ^ 1]
#define CUR      rr.obj[rr.now]
#define PREV_FLY rr.fly[rr.now ^ 1]
#define CUR_FLY  rr.fly[rr.now]
typedef char rr_fps_fits[sizeof(struct rr_fps) <= 0x1000 ? 1 : -1];
#ifdef RRA_REAL_PHASE
/* The Real type (rr_<serial>_real_code.h; only where the version's header
 * names its phase, so the others' code stays as it was), in two words at
 * the page's end (before the patch's own count of blanks on SLPS-00001):
 * nonzero while its words are in (one of them), and its race tick's
 * phase, 1 on the ticks the race's own counts move; the eight words
 * before them the birds' steps (rr_<serial>_real_code.h) */
typedef char rr_fps_fits_real[sizeof(struct rr_fps)
      <= (RRA_REAL_PHASE - RRA_FPS_STATE) - RRA_GFX_SKIP_BACK ? 1 : -1];
/* The word before the birds' steps: the frame buffer's address with bit 0
 * set while the handler's picture is one that is drawn again here, which
 * Graphics Enhancements leaves its far drawing out of (rr_gfx.c); 0
 * otherwise. Graphics Enhancements reads it whether or not FPS Unlock is
 * in, so a stale word could only match the frame being drawn by chance */
#define GFX_SKIP   (*(volatile u32 *)(RRA_REAL_PHASE - RRA_GFX_SKIP_BACK))
#define REAL_ON    (*(volatile u32 *)(RRA_REAL_PHASE - 4))
#define REAL_PHASE (*(volatile u32 *)RRA_REAL_PHASE)
#define RAND_SEED  (*(volatile u32 *)RRA_RAND_SEED)
#endif
#ifdef RRA_OLD_LIBETC
/* the count of blanks and what goes with it are the page's last words */
typedef char rr_fps_fits_count[sizeof(struct rr_fps) <= 0xff0 ? 1 : -1];
#endif

extern struct rr_fps rr;
void rr_draw_scene(void);

/* Galaxian, played while the game loads (0x80032918): a tick a field, its
 * frame (0x8002de6c) choosing one of two buffers by a count of frames
 * (0x80130f0c) that nothing else reads, then the game (0x8002d2b0): its
 * logic (0x8002cbe0, left out while the race's pause word is set) and the
 * drawing of everything, the stars stepped as they are drawn; its wait
 * for the frame's end (0x8002ddd4) shows the buffer. Its state is at
 * *0x80176920: 256 stars of twelve bytes from +8 (live, x, y, speed), the
 * ship's place at +0xc10, its shot's at +0xc14, fourteen enemies of eight
 * bytes from +0xc1c (two of state, then place) and eight enemy shots of
 * six from +0xc8c; in quarter pixels */
#define GAL         (*(u32 *)RRA_GAL)
#define GAL_COUNT   (*(u32 *)RRA_GAL_COUNT)
#define GAL_BUFFER  (*(u32 *)RRA_GAL_BUFFER)
#define GalaxianGame ((void (*)(void))RRA_GALAXIANGAME)
#define Rand        ((s32 (*)(void))RRA_RAND)
#define PutDrawEnv  ((void (*)(u32))RRA_PUTDRAWENV)
#define DrawOTag    ((void (*)(u32))RRA_DRAWOTAG)
#define DrawSync    ((s32 (*)(s32))RRA_DRAWSYNC)
#define PutDispEnv  ((void (*)(u32))RRA_PUTDISPENV)
#define GAL_FB(i)   (RRA_FRAME0 + (u32)(i) * 0x22bf4u)
#define GAL_STARS   256
#define GAL_ENEMIES 14
#define GAL_SHOTS   8
#define GAL_MOVE_MAX 128
/* the things that move as the logic moves them: ship, shot, enemies,
 * enemy shots; each a place, and for the enemies their state with it */
#define GAL_THINGS  (2 + GAL_ENEMIES + GAL_SHOTS)

struct rr_galaxian
{
   u32 tick;             /* the game's count of ticks, at the last wait */
   u32 drawing;          /* the game is drawn again, not played */
   s16 place[GAL_THINGS][2];
   u32 state[GAL_THINGS];
};
/* in the state, after rr: see rr_fps.ld */
extern struct rr_galaxian rr_gal;
typedef char rr_galaxian_fits[sizeof(struct rr_galaxian) <= 0x100 ? 1 : -1];

/* The view is kept as a car is: place, a spare word, angles */
static s32 *rr_obj(u32 i)
{
   if (i == NUM_OBJS)
      return VIEW;
   return (s32 *)((i ? CARS + (i - 1) * CAR_SIZE : PLAYER) + 0x10);
}

static void rr_copy(u32 *to, const u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static void rr_keep_spans(u32 *to, const struct rr_span *span, u32 spans)
{
   for (; spans--; span++)
   {
      rr_copy(to, (const u32 *)span->address, span->words);
      to += span->words;
   }
}

static void rr_put_spans(const u32 *from, const struct rr_span *span, u32 spans)
{
   for (; spans--; span++)
   {
      rr_copy((u32 *)span->address, from, span->words);
      from += span->words;
   }
}

#define SPANS(a) (a), sizeof(a) / sizeof((a)[0])

/* VSync(n) for n vertical blanks, as the library waits: until that many
 * after its last wait, and one from now at the least. The library gives a
 * wait up after 32768 turns of its loop, most of a field at the console's
 * clock, which is why the game's loop counts lines before it calls it. A
 * faster clock goes through them in a fraction of a field, so the wait is
 * made here, on the count the vertical blank's interrupt keeps. */
static s32 rr_sync(u32 n)
{
   u32 from  = HCOUNT;
   s32 lines = (s32)((from - VSYNC_H) & 0xffff);
   s32 until = VSYNC_V + (s32)n - 1;
   u32 stat  = GPUSTAT;
   if (until < VCOUNT)
      until = VCOUNT;
   /* the count is the interrupt's to change: the core is told there is
    * nothing to run meanwhile. Thirty fields' lines with no vertical
    * blank counted, and it is the library's wait and what that does */
   while (VCOUNT <= until)
   {
      RR_IDLE_TURN();
      if (((HCOUNT - from) & 0xffff) > 0x2000)
         return VSync(0);
   }
#ifndef RRA_OLD_LIBETC
   /* interlaced: on to the other field (the first libetc's blanks are
    * the fields) */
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

/* Every VSync() the game calls: a field of the game is n/2 vertical blanks */
s32 rr_vsync(s32 fields)
{
   u32 n = rr.n;
   u32 v;
   if (fields == 1 || n < 2)
      return VSync(fields);
   if (fields < 0)
      return (s32)(((u32)VSync(fields) << 1) / n);
   v       = (u32)(fields ? fields : 1) * n + rr.half;
   rr.half = v & 1;
   return rr_sync(v >> 1);
}

/* The loop's wait for the end of its frame */
s32 rr_wait(void)
{
   s32 v;
   u32 p = 0;
#ifdef RRA_REAL_PHASE
   /* the Real type's race: the next vertical blank, a tick's length */
   if (rr.real)
   {
      rr_sync(1);
      rr.owed  = 0;
      rr.phase = 0;
      rr.tick  = VCOUNT;
      return 0x7fff;
   }
#endif
   if (rr.active)
      rr_sync(1);
   else if (rr.owed)
      rr_sync(rr.owed);
   else
      rr_vsync(FRAME_WAIT > 0x118 ? 2 : 0);
   rr.owed = 0;
   v       = VCOUNT;
   if (rr.active)
   {
      p = (u32)(v - rr.tick);
      if (p >= rr.period)
         p = 0;
   }
   if (!p)
      rr.tick = v;
   rr.phase = p;
   return 0x7fff;
}

void rr_pad(void)
{
   if (!rr.phase)
      PadRead();
}

/* The Real type's race ticks once a vertical blank: the CD and the sound
 * keep the game's own pace, ticking before every other one (the one its
 * phase makes 1, where the race's counts move) */
#ifdef RRA_REAL_PHASE
#define rr_own_pace() (!rr.phase && !(rr.real && REAL_PHASE))
#else
#define rr_own_pace() (!rr.phase)
#endif

void rr_cd(void)
{
   if (rr_own_pace())
      CdTick();
}

void rr_sound(void)
{
   if (rr_own_pace())
      SoundTick();
}

/* The loop's call of what brings in the textures of the part of the
 * course the view has come to (0x80037a40), row by row for as long as the
 * frame has time: the tick's work, with the handler's finding of where
 * the view is (0x80037834), which says what is left to bring in */
void rr_stream(void)
{
   if (!rr.phase)
      Stream();
}

/* What is on that is drawn here: 1 for a race, from the pass over the
 * grid to the end of its last scene, and not paused, which has a menu on
 * top; 2 for the title screen's race; 3 for a replay; 4 for the drive
 * the credits roll over; 0 for anything else */
static u32 rr_scene(void)
{
   if (rr.n < 2 || RACE_PAUSED)
      return 0;
   if (GAME_MODE == 1 && RACE_STATE >= 0 && RACE_STATE <= 6)
      return 1;
   if (GAME_MODE == 9)
      return 2;
   if (GAME_MODE == 0x26)
      return 4;
   return GAME_MODE == 0x1d ? 3 : 0;
}

/* The handlers' calls that only make primitives of the course and what
 * stands by it, most of their work: left out where the picture is drawn
 * here anyway. Nonzero for that */
u32 rr_skip(void)
{
   if (!rr.handler || !rr_scene())
      return 0;
   rr.skipped = 1;
   GFX_SKIP   = FRAME_BUF | 1u;
   return 1;
}

static void rr_keep(s32 (*to)[6])
{
   u32 i, j;
   for (i = 0; i <= NUM_OBJS; i++)
   {
      const s32 *o = rr_obj(i);
      for (j = 0; j < 3; j++)
      {
         to[i][j]     = o[j];
         to[i][3 + j] = o[4 + j];
      }
   }
}

static void rr_put(u32 i, const s32 *from)
{
   s32 *o = rr_obj(i);
   u32 j;
   for (j = 0; j < 3; j++)
   {
      o[j]     = from[j];
      o[4 + j] = from[3 + j];
   }
}

/* Three of place and three of angle k of the tick's loops of the way from
 * p to c, into at. Zero where it moved further than a tick moves it */
static u32 rr_mix(const s32 *p, const s32 *c, s32 *at, u32 k)
{
   s32 n = (s32)rr.period;
   u32 j;
   for (j = 0; j < 3; j++)
   {
      s32 d = c[j] - p[j];
      if (d > MOVE_MAX || d < -MOVE_MAX)
         return 0;
      at[j] = p[j] + d * (s32)k / n;
   }
   for (j = 3; j < 6; j++)
   {
      s32 d = c[j] - p[j];
      s32 r;
      if (d > 0x800 || d < -0x800)
      {
         /* the short way round, in the form the game keeps the angle */
         d = ((d + 0x800) & 0xfff) - 0x800;
         r = p[j] + d * (s32)k / n;
         if (c[j] >= 0 && p[j] >= 0)
            r &= 0xfff;
         else
            r = ((r + 0x800) & 0xfff) - 0x800;
      }
      else
         r = p[j] + d * (s32)k / n;
      at[j] = r;
   }
   return 1;
}

/* Car i k of the tick's loops of the way from where it stood to where it
 * stands */
static void rr_between(u32 i, u32 k)
{
   s32 at[6];
   if (rr_mix(PREV[i], CUR[i], at, k))
      rr_put(i, at);
}

static void rr_keep_flyers(s32 (*to)[6])
{
   u32 i, j;
   for (i = 0; i < NUM_FLYERS; i++)
   {
      const s32 *o = (const s32 *)rr_flyer_place(i);
      for (j = 0; j < 3; j++)
      {
         u32 a        = rr_flyer_angle(i, j);
         to[i][j]     = o[j];
         to[i][3 + j] = a ? *(const s32 *)((u32)o + a) : 0;
      }
   }
}

static void rr_put_flyer(u32 i, const s32 *from)
{
   s32 *o = (s32 *)rr_flyer_place(i);
   u32 j;
   for (j = 0; j < 3; j++)
   {
      u32 a = rr_flyer_angle(i, j);
      o[j]  = from[j];
      if (a)
         *(s32 *)((u32)o + a) = from[3 + j];
   }
}

/* A race's picture as the handler's pause draws it, the scene as it
 * stands at the vertical blank the picture is shown at, the next one: so
 * many into the tick, of its n.
 *
 * The view is where the tick's own setting of it left it, or between that
 * and the tick before's: the game's setting of the view is a tick's work
 * (some views ease after the car or sway by the tick's count, and it is
 * where a change of light along the course is found), so only its end is
 * done here, the view's matrix and, seen from outside, the player's car.
 *
 * The handler draws the gauges before it moves the other cars and ranks
 * the player, so the map's mark of the leading car and the player's place
 * are the tick before's there. The same here. The gauges' routine also
 * steps the revs towards the engine's unless the race is paused: it is
 * told so. The engine's sound, which the pause sets again from the revs
 * (0x8001a760), is the tick's. */
static void rr_draw(void)
{
   u32 k = (u32)(VCOUNT - rr.tick) + 1;
   u32 i;

   rr.back = 0;
   if (k < rr.period)
   {
      rr.back = (s32)((rr.period - k) * 16 / rr.period);
      rr_between(0, k);
      rr_between(NUM_OBJS, k);
   }
   if (k < rr.period && rr.demo)
      for (i = 1; i < NUM_OBJS; i++)
         rr_between(i, k);
   if (rr.demo == 4)
   {
      /* the credits' drive: its handler's drawing, the fade it ends in */
      ViewMatrix();
      if (RACE_FRAME >= 0x6af)
      {
         s32 fade = ((s32)RACE_FRAME - 0x6ae) * 3;
         ScreenFade(fade > 0x140 ? 0x140 : fade, 2);
      }
      Credits(RACE_FRAME);
      TrackDraw();
      RoadsideDraw();
      SceneryDraw();
      CarsDraw();
      EffectsDraw();
   }
   else if (rr.demo)
   {
      /* the title screen's race or a replay: its handler's drawing,
       * the view's end as its own setting of the view has it */
      ViewMatrix();
      if (!RACE_FRAME || RACE_FRAME >= 0x4b)
         CarDraw(PLAYER, 1);
      TrackDraw();
      RoadsideDraw();
      SceneryDraw();
      LeaderDraw();
      EffectsDraw();
      if (rr.demo == 2)
         DemoTitles();
      else
      {
         /* the result, and after a win the fade its last frames end in */
         ReplayResult(RACE_FRAME);
         if (REPLAY_WON && REPLAY_END - 0x5a < (s32)RACE_FRAME)
         {
            s32 fade = ((s32)RACE_FRAME + 0x5a - REPLAY_END) * 3;
            ScreenFade(fade > 0x140 ? 0x140 : fade, 2);
         }
      }
   }
   else
   {
      /* a race, by its state: 0 the pass over the grid, 1 the countdown,
       * 2 and 3 the race, 4 its finish, 5 and 6 time up. By the state
       * the handler found, which chose its work: the start signals in 1
       * and 2; the player's car where the view is from outside it, which
       * the pass over the grid is not and the scene after time is up
       * always is. By the state it left, as its own tail goes: the sign
       * for facing the wrong way; then the gauges, or at the finish the
       * fade to its replay, or after time is up what that scene writes
       * on the screen. Last, as the handler has it, the window the
       * picture opens in over the grid and falls shut in after time is
       * up, where the tick drew one */
      s32 state = RACE_STATE;
      s32 view  = rr.state;

      if (view == 1 || view == 2)
         RaceSigns(RACE_FRAME);
      ViewMatrix();
      if (view >= 5 || (view && (VIEW_MODE != 1 || VIEW_CAR != PLAYER)))
         CarDraw(PLAYER, 1);
      if (state < 4 && VIEW_CAR == PLAYER && PLAYER_B4 != 1
            && FacesBack(PLAYER))
         BackSign(VIEW_MODE == 3 ? -0x18 : 0);

      if (state >= 5)
         TimeUpText(RACE_END - RRA_TIMEUP);
      else if (state == 4)
      {
         s32 fade = 0x100 - ((RACE_END + 0x1e) << 8) / 0x5a;
         ScreenFade(fade < 0 ? 0 : fade, FADE_WHITE ? 1 : 2);
      }
      else
      {
         rr_put(1, PREV[1]);
         PLAYER_RANK = (s16)rr.prev_rank;
         RACE_PAUSED = 1;
         RaceHud();
         RACE_PAUSED = 0;
         PLAYER_RANK = (s16)rr.cur_rank;
         rr_put(1, CUR[1]);
      }

      if (k < rr.period)
      {
         s32 at[6];
         for (i = 1; i < NUM_OBJS; i++)
            rr_between(i, k);
         for (i = 0; i < NUM_FLYERS; i++)
            if (rr_mix(PREV_FLY[i], CUR_FLY[i], at, k))
               rr_put_flyer(i, at);
      }
      rr_draw_scene();
      for (i = 0; i < NUM_FLYERS; i++)
         rr_put_flyer(i, CUR_FLY[i]);

      if (rr.cur_window >= 0)
      {
         s32 y = rr.cur_window;
         if (k < rr.period && rr.prev_window >= 0)
            y = rr.prev_window
               + (y - rr.prev_window) * (s32)k / (s32)rr.period;
         PRIM_NEXT = Window(FRAME_BUF + 0x70, PRIM_NEXT, y, 0xf0 - 2 * y);
      }
   }

   rr.back = 0;
   for (i = 0; i <= NUM_OBJS; i++)
      rr_put(i, CUR[i]);
   rr_put_spans(rr.cur_draw, SPANS(rr_draw_spans));
}

/* The handler's call for the window its picture is drawn in: so many
 * lines in from the top and from the bottom */
u32 rr_window(u32 table, u32 prim, s32 y, s32 height)
{
   rr.cur_window = y;
   return Window(table, prim, y, height);
}

/* What turns by the tick's count beside the course: its angle goes on by
 * sixteen a tick (0x8001618c, the other way on the mirrored course), a
 * swing's by sixty-four (0x800168cc) and the helicopter's rotor by 331
 * (0x80038ba8). Drawn between two ticks they are that much short of the
 * tick's */
void rr_rotor(u32 matrix, s32 angle)
{
   RotateX(matrix, angle - 331 * rr.back / 16);
}

void rr_spin(u32 matrix, s32 angle)
{
   RotateY(matrix, TRACK_MIRROR ? angle + rr.back : angle - rr.back);
}

s32 rr_swing(s32 angle)
{
   return Sine(angle - 4 * rr.back);
}

/* And what rolls by it: the part of a thing beside the course that the
 * course's drawing turns about its depth by sixteen a tick (0x800167EC,
 * the one call of 0x800154B8, which turns it at 0x80015664) */
void rr_roll(u32 matrix, s32 angle)
{
   RotateZ(matrix, angle - rr.back);
}

/* Thing i's place, and what says it is the same thing as before */
static s16 *rr_gal_place(u32 i)
{
   u32 g = GAL;
   if (i == 0)
      return (s16 *)(g + 0xc10);
   if (i == 1)
      return (s16 *)(g + 0xc14);
   if (i < 2 + GAL_ENEMIES)
      return (s16 *)(g + 0xc20 + 8 * (i - 2));
   return (s16 *)(g + 0xc8c + 6 * (i - 2 - GAL_ENEMIES));
}

static u32 rr_gal_state(u32 i)
{
   u32 g = GAL;
   if (i < 2)
      return *(u16 *)(g + 0xc0c);
   if (i < 2 + GAL_ENEMIES)
      return *(u32 *)(g + 0xc1c + 8 * (i - 2));
   return 0;
}

static s16 rr_gal_half(s32 p, s32 c)
{
   s32 d = c - p;
   if (d > GAL_MOVE_MAX || d < -GAL_MOVE_MAX)
      return (s16)c;
   return (s16)(p + d / 2);
}

/* The rand that decides whether a dead star comes back (0x8002d5fc):
 * while the game is drawn again, it does not */
s32 rr_gal_rand(void)
{
   if (rr_gal.drawing)
      return 0x1234;
   return Rand();
}

/* Galaxian's picture half way from the tick before: made by the game's
 * drawing with the pause word set (no logic, the stars not stepped), the
 * things half way, the stars half a step back from where the tick drew
 * them (it drew them before stepping them), into the buffer the tick
 * before used, whose picture is gone; drawn into area to */
static void rr_gal_between(u32 from, u32 to)
{
   u32 fb    = GAL_FB(from);
   u32 g     = GAL;
   u16 pause = RACE_PAUSED;
   u16 ship  = *(u16 *)RRA_GAL_CLEAR;
   u16 fade  = *(u16 *)(g + 0xcbe);
   s16 keep[GAL_THINGS][2];
   s16 *star;
   u32 i;

   for (i = 0; i < GAL_THINGS; i++)
   {
      s16 *p = rr_gal_place(i);
      keep[i][0] = p[0];
      keep[i][1] = p[1];
      if (rr_gal_state(i) == rr_gal.state[i])
      {
         p[0] = rr_gal_half(rr_gal.place[i][0], p[0]);
         p[1] = rr_gal_half(rr_gal.place[i][1], p[1]);
      }
   }
   for (i = 0, star = (s16 *)(g + 8); i < GAL_STARS; i++, star += 6)
      if (star[0])
         star[2] = (s16)(star[2] - star[3] - star[3] / 2);

   FRAME_BUF   = fb;
   PRIM_NEXT   = fb + 0xb70;
   ClearOTag(fb + 0x70, 0x2c0);
   RACE_PAUSED = 1;
   rr_gal.drawing = 1;
   GalaxianGame();
   rr_gal.drawing = 0;
   RACE_PAUSED = pause;
   PutDrawEnv(GAL_FB(to));
   DrawOTag(fb + 0x70);
   DrawSync(0);

   for (i = 0, star = (s16 *)(g + 8); i < GAL_STARS; i++, star += 6)
      if (star[0])
         star[2] = (s16)(star[2] + star[3] + star[3] / 2);
   for (i = 0; i < GAL_THINGS; i++)
   {
      s16 *p = rr_gal_place(i);
      p[0] = keep[i][0];
      p[1] = keep[i][1];
   }
   *(u16 *)RRA_GAL_CLEAR   = ship;
   *(u16 *)(g + 0xcbe) = fade;
}

/* Galaxian's wait for the end of its frame (VSync(0) at 0x8002ddf8), a
 * field of the game's: n/2 vertical blanks. Where that is two and the
 * game has moved one tick since the last wait, the first shows a picture
 * half way from the tick before, drawn over the area the tick drew,
 * which is not on the screen yet; the tick's own picture, its own list
 * drawn again, goes into the other area for the second, which the wait's
 * caller shows; the next tick draws into the one not shown, which the
 * count of frames is moved on once more for */
s32 rr_galaxian(void)
{
   u32 v, k, j, i, g;
   s32 lines;
   if (rr.n < 2)
      return VSync(0);
   v       = rr.n + rr.half;
   rr.half = v & 1;
   k       = v >> 1;
   g       = GAL;
   if (k >= 2 && g && *(u32 *)g == rr_gal.tick + 1)
   {
      j = GAL_BUFFER & 1;
      rr_gal_between(1 - j, j);
      rr_sync(1);
      PutDispEnv(GAL_FB(1 - j) + 0x5c);
      PutDrawEnv(GAL_FB(1 - j));
      DrawOTag(GAL_FB(j) + 0x70);
      DrawSync(0);
      GAL_BUFFER = 1 - j;
      GAL_COUNT++;
      k--;
   }
   lines = rr_sync(k);
   if (g)
   {
      rr_gal.tick = *(u32 *)g;
      for (i = 0; i < GAL_THINGS; i++)
      {
         s16 *p = rr_gal_place(i);
         rr_gal.place[i][0] = p[0];
         rr_gal.place[i][1] = p[1];
         rr_gal.state[i]    = rr_gal_state(i);
      }
   }
   return lines;
}

/* The screen a record's name is put in on ticks once a field: its
 * handler (0x8003bc4c) turns the ring of letters by the pad and counts,
 * then draws the ring (0x8003b65c) and what is behind it (0x80019334).
 * Where a field is two vertical blanks the handler's two calls are left
 * out and the picture is drawn here at each: the ring half way from where
 * the tick found it, then where the tick left it. The letters ride a
 * wave that goes on by sixteen a tick (0x8003b878), the one being chosen
 * tilts by thirty-two (0x8003b924) and bobs by sixty-four (0x8003b998),
 * and the view draws back as the screen leaves (0x8003b704): each that
 * much short of the tick's in the picture between */
void rr_name_ring(void)
{
   if (rr.handler == 2)
      rr.skipped = 1;
   else
      NameRing();
}

void rr_name_back(void)
{
   if (rr.handler != 2)
      NameBack();
}

void rr_name_view(void)
{
   if (rr.back && NAME_LEAVES > 0)
   {
      VIEW[2] -= 2 * rr.back;
      VIEW[6] -= rr.back / 2;
   }
   ViewMatrix();
}

s32 rr_name_wave(s32 angle)
{
   return Sine(angle - rr.back);
}

s32 rr_name_tilt(s32 angle)
{
   return Sine(angle - 2 * rr.back);
}

static void rr_name_draw(void)
{
   u32 k    = (u32)(VCOUNT - rr.tick) + 1;
   s32 ring = rr.cur_ring;

   rr.back = 0;
   if (k < rr.period && rr.skipped > 1)
   {
      s32 d = ring - rr.prev_ring;
      if (d > RING_TURN / 2)
         d -= RING_TURN;
      else if (d < -RING_TURN / 2)
         d += RING_TURN;
      rr.back = (s32)((rr.period - k) * 16 / rr.period);
      ring    = rr.prev_ring + d * (s32)k / (s32)rr.period;
      if (ring < 0)
         ring += RING_TURN;
      else if (ring >= RING_TURN)
         ring -= RING_TURN;
   }
   NAME_RING = ring;
   NameRing();
   NameBack();
   NAME_RING = rr.cur_ring;
   rr.back   = 0;
}

/* A tick of that screen. Nonzero where it was one */
static u32 rr_name(void (*handler)(void))
{
   u32 v, frame;

   if ((u32)handler != NameHandler || rr.n < 3)
      return 0;
   if (rr.phase)
   {
      rr_name_draw();
      return 1;
   }
   /* a field's vertical blanks, as rr_vsync() counts them out */
   v         = rr.n + rr.half;
   rr.half   = v & 1;
   rr.period = v >> 1;
   rr.active = 0;
   rr.owed   = rr.period;
   if (rr.period < 2)
   {
      handler();
      return 1;
   }
   rr.prev_ring = NAME_RING;
   frame        = RACE_FRAME;
   rr.skipped   = 0;
   rr.handler   = 2;
   handler();
   rr.handler   = 0;
   rr.cur_ring  = NAME_RING;
   if (!rr.skipped)
      return 1;
   if (GAME_MODE != 0xe)
   {
      /* the screen's last tick: its picture as the handler has it */
      NameRing();
      NameBack();
      return 1;
   }
   /* 2 where the tick counted, which is where anything moved */
   rr.skipped = 1 + (RACE_FRAME != frame);
   rr.active  = 1;
   rr.owed    = 0;
   rr_name_draw();
   return 1;
}

/* The loop's call of the mode's handler */
void rr_dispatch(void (*handler)(void))
{
   u32 scene;

#ifdef RRA_REAL_PHASE
   /* The Real type: the race's handler is a tick of the game every
    * vertical blank, its logic made for a tick of half the length by the
    * type's own words, its picture the handler's own. The title screen's
    * race, replays and the credits stay as Interpolated has them */
   {
      u32 rr_real_was = rr.real;
      rr.real = REAL_ON && (u32)handler == RaceHandler && rr.n == 2;
      if (rr.real && !rr_real_was)
      {
         /* in: the birds' steps (what is left of a tick for its phase-1
          * field) start from none */
         volatile u32 *rr_real_birds = (volatile u32 *)(RRA_REAL_PHASE - 0x24);
         unsigned rr_real_i;
         for (rr_real_i = 0; rr_real_i < 8; rr_real_i++)
            rr_real_birds[rr_real_i] = 0;
      }
   }
   if (rr.real)
   {
      rr.active = 0;
      rr.phase  = 0;
      rr.kept   = 0;
      /* the race's time (what turns the rotor, the signs and the flags,
       * rr_rotor, rr_spin, rr_swing) moves on the ticks whose phase is
       * 1, which the handler makes it: on the others the picture is half
       * a tick past that time */
      rr.back   = REAL_PHASE ? -8 : 0;
      if (!rr.back)
      {
         /* the second field of the stock game's tick: the first drew its
          * random numbers from the state the stock tick starts from, so
          * this one leaves the seed as it found it, and the game draws
          * them when, and as often as, the stock one does */
         u32 rr_real_seed = RAND_SEED;
         handler();
         RAND_SEED = rr_real_seed;
      }
      else
         handler();
      rr.back   = 0;
      return;
   }
#endif

   if (rr_name(handler))
   {
      rr.kept = 0;
      return;
   }

   if (((u32)handler != RaceHandler && (u32)handler != DemoHandler
            && (u32)handler != ReplayHandler
            && (u32)handler != EndingHandler) || rr.n < 2)
   {
      rr.active = 0;
      rr.phase  = 0;
      rr.kept   = 0;
      handler();
      return;
   }
   if (rr.phase)
   {
      rr_draw();
      return;
   }
   rr.period    = rr.n;
   /* the cars, the view and what flies are moved by the handler alone:
    * where the tick before left them, taken after that tick, is where they
    * stand. Taking them again here would put the handler's work, and the
    * sounds it starts, later than the game's own loop has them: a voice
    * that has just died away can then be found sounding, and a sound is
    * given another voice than the game gives it */
   if (rr.kept)
      rr.now ^= 1;
   else
   {
      rr_keep(PREV);
      rr_keep_flyers(PREV_FLY);
   }
   rr.kept      = 0;
   rr.prev_rank = PLAYER_RANK;
   rr.skipped   = 0;
   rr.state     = RACE_STATE;
   rr.prev_window = rr.cur_window;
   rr.cur_window  = -1;
   rr.handler   = 1;
   GFX_SKIP     = 0;
   handler();
   rr.handler   = 0;
   GFX_SKIP     = 0;
   /* a picture left to be drawn here is what says the handler drew a
    * scene: a race's handler has other things it can do with a tick */
   scene        = rr.skipped ? rr_scene() : 0;
   rr.active    = scene != 0;
   if (!rr.skipped)
      return;
   rr.demo      = (u32)handler == DemoHandler ? 2
      : (u32)handler == ReplayHandler ? 3
      : (u32)handler == EndingHandler ? 4 : 0;
   rr_keep(CUR);
   rr_keep_flyers(CUR_FLY);
   rr.kept      = 1;
   rr.cur_rank  = PLAYER_RANK;
   rr_keep_spans(rr.cur_draw, SPANS(rr_draw_spans));
   if (!scene)
      /* the race ended in this tick, after its picture was left to be
       * drawn here: as it stands, at the game's own pace */
      rr.tick = VCOUNT - (s32)rr.period;
   /* what the handler drew is the tick's last picture: this loop's anew */
   OT_END       = FRAME_BUF + 0xb6c;
   PRIM_NEXT    = FRAME_BUF + 0xb70;
   ClearOTag(FRAME_BUF + 0x70, 0x2c0);
   rr_draw();
}
