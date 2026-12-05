/* Ridge Racer Revolution (SLUS-00214): the race drawn once a vertical
 * blank.
 *
 * The game's loop is: clear the two ordering tables (the picture's and the
 * rear-view mirror's), tick the CD, the music and the time played, run the
 * mode's handler (a tick of the game, and its picture), wait for the
 * frame's end, read the pad, show the picture. A race waits two fields.
 *
 * Here the loop runs once a vertical blank while a race is on, or the race
 * the title screen gives way to, or a race's replay, or the drive the
 * credits roll over, n of them a tick. The first loop of a tick is the
 * game's own: the pad it read, its ticks of the CD, the music and the time,
 * its handler, its work on the course's data. The handler's calls that draw
 * are taken down as it makes them and left for here, and the loops of the
 * tick make them again: the cars, the things that fly over the course and
 * the view k/n of the way from where the tick before left them to where this
 * one did, the last where the handler left them. Nothing the game counts or
 * decides runs more than once a tick: what of drawing also counts (the
 * gauges' revs) runs in the handler, its picture put aside; what of drawing
 * steps on (the start board's slide) is set back before each of its
 * pictures.
 *
 * Built for the R3000 and kept in memory the game leaves alone; see
 * build.sh. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

#define VSync       ((s32 (*)(s32))0x800639e4)
#define PadRead     ((void (*)(void))0x80040194)
#define CdTick      ((void (*)(void))0x8003ce8c)
#define MusicTick   ((void (*)(void))0x80024e10)
#define TimeTick    ((void (*)(void))0x8003d8d8)
#define Stream      ((void (*)(void))0x80031c20)
#define RotateY     ((void (*)(u32, s32))0x800527dc)
#define RotateZ     ((void (*)(u32, s32))0x8005276c)
#define Sine        ((s32 (*)(s32))0x8005e5cc)
#define RaceHandler   0x800232c4u
#define DemoHandler   0x800524ecu
#define ReplayHandler 0x80026ee0u
#define EndingHandler 0x80030ea8u

#define VCOUNT      (*(volatile s32 *)0x80076a58)
#define VSYNC_V     (*(s32 *)0x80076a9c)
#define VSYNC_H     (*(u32 *)0x80076a98)
#define GPUSTAT     (*(volatile u32 *)0x1f801814)
#define HCOUNT      (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_IDLE_PORT of patch_manager.h */
#define IDLE        (*(volatile u32 *)0x1f802060)
#define FRAME_WAIT  (*(u16 *)0x80194cb0)
#define FRAME_BUF   (*(u32 *)0x80194f68)
#define PRIM_NEXT   (*(u32 *)0x1f800000)
#define OT_NOW      (*(u32 *)0x1f800004)
#define GAME_MODE   (*(u16 *)0x801dd0bc)
#define RACE_PAUSED (*(u16 *)0x801dd838)
#define RACE_STATE  (*(s16 *)0x801de358)
#define TRACK_MIRROR (*(s16 *)0x801dc9c4)
#define VIEW         ((s32 *)0x801de360)
#define PLAYER_RANK  (*(s16 *)0x8007c508)

/* The two ordering tables, one after the other from the frame's buffer */
#define OT_FIRST    0xcc
#define OT_WORDS    (2 * 0x2c0)
#define OT_HALF     0x2c0

#define PLAYER      0x8007c438u
#define CARS        0x801f9b18u
#define CAR_SIZE    0x118u
#define NUM_CARS    12

/* What is drawn between two ticks: the player, the cars, the three things
 * by and over the course (the third known by its place alone, its angles'
 * words being where it goes next), each kept as place, a spare word and
 * angles from its address; the view last, from its own copy */
static const u32 rr_objects[] = {
   PLAYER + 0x10,
   CARS + 0x10 + 0 * CAR_SIZE, CARS + 0x10 + 1 * CAR_SIZE,
   CARS + 0x10 + 2 * CAR_SIZE, CARS + 0x10 + 3 * CAR_SIZE,
   CARS + 0x10 + 4 * CAR_SIZE, CARS + 0x10 + 5 * CAR_SIZE,
   CARS + 0x10 + 6 * CAR_SIZE, CARS + 0x10 + 7 * CAR_SIZE,
   CARS + 0x10 + 8 * CAR_SIZE, CARS + 0x10 + 9 * CAR_SIZE,
   CARS + 0x10 + 10 * CAR_SIZE, CARS + 0x10 + 11 * CAR_SIZE,
   0x801dd1b4, 0x801dd17c, 0x801de028
};
#define NUM_OBJS     16
#define PLACE_ONLY   15
#define VIEW_OBJ     NUM_OBJS

/* A thing that moved further than this in a tick was put there */
#define MOVE_MAX    0x300

/* The handler's calls taken down: which, by their entry's number in
 * rrr_stubs.S, and what they were given */
enum
{
   RR_VIEW, RR_CAR, RR_CAR_LIT, RR_GAUGES, RR_FADE, RR_TIME_UP, RR_COURSE,
   RR_ROADSIDE, RR_CARS, RR_MIRROR, RR_FLYER_B, RR_FLYER_C, RR_FLYER_A,
   RR_TICKER, RR_WINDOW, RR_LOGO, RR_REPLAY_CARS, RR_REPLAY_TEXT,
   RR_CREDITS, RR_CREDITS_CARS, RR_BOARD, RR_BANNER, RR_CALLS
};

static const u32 rr_calls[RR_CALLS] = {
   0x800528bc, 0x8001b660, 0x8003b2d8, 0x8001392c, 0x80019178, 0x8002ec90,
   0x80043230, 0x800210e0, 0x8001f35c, 0x8004a150, 0x800343dc, 0x80034db4,
   0x80035354, 0x8003a370, 0x8002df78, 0x800475d4, 0x8001f3fc, 0x800482ac,
   0x80030bdc, 0x8001f444, 0x8002fda0, 0x8002eb50
};

/* The board held up at the start slides in and out by these, a step each
 * time it is drawn (0x800301fc) */
#define BOARD_SLIDE (*(volatile u16 *)0x8007746cu)
#define BOARD_DROP  (*(volatile u16 *)0x80077470u)

typedef u32 (*rr_fn)(u32, u32, u32, u32, u32, u32);

struct rr_call
{
   u32 which;
   u32 arg[6];
};

#define MAX_CALLS 32

struct rr_fps
{
   u32 n;         /* loops a tick: the core's, 2 at 60 fields a second */
   u32 phase;     /* the loop of the tick this one is */
   u32 active;    /* this tick is drawn in between */
   u32 half;      /* half a vertical blank owed to the next wait */
   s32 tick;      /* the vertical blank the tick began at */
   u32 handler;   /* the game's handler is running */
   u32 skip;      /* its drawing is left for here */
   u32 viewed;    /* it set the view */
   s32 back;      /* sixteenths of a tick the picture drawn is before it */
   s32 prev_window;  /* the line the picture's window began at, or -1 */
   s32 cur_window;
   s32 gauges_rank;  /* the player's place as the gauges drew it */
   u32 gauged;       /* the tick drew the gauges */
   u32 board[2];     /* the board's slide and drop before the tick drew it */
   u32 calls;
   struct rr_call call[MAX_CALLS];
   /* where each thing stood before the tick and stands after it, three of
    * place and three of angle; the view as the tick's setting of it had it */
   s32 prev[NUM_OBJS + 1][6];
   s32 cur[NUM_OBJS + 1][6];
   s32 view_live[7];
   /* the cars as the gauges' map drew them, before and in the tick */
   s32 prev_map[NUM_CARS + 1][6];
   s32 cur_map[NUM_CARS + 1][6];
   s32 map_live[NUM_CARS + 1][6];
   /* the ordering tables before the gauges drew */
   u32 table[OT_HALF];
};

extern struct rr_fps rr;

static s32 *rr_obj(u32 i)
{
   return (s32 *)rr_objects[i];
}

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
      IDLE = 0;
      if (((HCOUNT - from) & 0xffff) > 0x2000)
         return VSync(0);
   }
   /* interlaced: on to the other field */
   if ((stat & 0x80000) && (s32)(stat ^ GPUSTAT) >= 0)
      while (!((stat ^ GPUSTAT) & 0x80000000)
            && ((HCOUNT - from) & 0xffff) <= 0x2000)
         ;
   VSYNC_V = VCOUNT;
   VSYNC_H = HCOUNT;
   return lines;
}

/* Every VSync() the game calls: a field of the game is n/2 vertical
 * blanks, and the count VSync(-1) gives is in fields too */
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
   if (rr.active)
      rr_sync(1);
   else
      rr_vsync(FRAME_WAIT > 0x118 ? 2 : 0);
   v = VCOUNT;
   if (rr.active)
   {
      p = (u32)(v - rr.tick);
      if (p >= rr.n)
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

void rr_cd(void)
{
   if (!rr.phase)
      CdTick();
}

void rr_music(void)
{
   if (!rr.phase)
      MusicTick();
}

void rr_time(void)
{
   if (!rr.phase)
      TimeTick();
}

/* The loop's work on the course's data for where the view has got to
 * (0x80031c20), which stops when the lines since the last wait reach
 * 470: once a tick, after the handler, as the game has it. A faster
 * processor gets further in its time, so after a cut of the replay's
 * view the work is done in fewer ticks than at the console's clock */
void rr_stream(void)
{
   if (!rr.phase)
      Stream();
}

/* Is what the handler is at drawn here: a race, not paused, which has a
 * menu on top; the title screen's race; a replay; the credits' drive */
static u32 rr_scene(u32 handler)
{
   if (rr.n < 2)
      return 0;
   if (handler == RaceHandler)
      return GAME_MODE == 0x11 && !RACE_PAUSED
         && RACE_STATE >= 0 && RACE_STATE <= 6;
   if (handler == DemoHandler)
      return GAME_MODE == 0x13;
   if (handler == ReplayHandler)
      return GAME_MODE == 0x20;
   return handler == EndingHandler && GAME_MODE == 0x26;
}

static void rr_keep(s32 (*to)[6])
{
   u32 i, j;
   for (i = 0; i < NUM_OBJS; i++)
   {
      const s32 *o = rr_obj(i);
      for (j = 0; j < 3; j++)
      {
         to[i][j]     = o[j];
         to[i][3 + j] = o[4 + j];
      }
   }
}

static void rr_put(s32 *o, const s32 *from, u32 i)
{
   u32 j;
   for (j = 0; j < 3; j++)
   {
      o[j] = from[j];
      if (i != PLACE_ONLY)
         o[4 + j] = from[3 + j];
   }
}

/* Thing i k/n of the way from where it stood to where it stands, into o */
static void rr_between(s32 *o, u32 i, u32 k)
{
   s32 n        = (s32)rr.n;
   const s32 *p = rr.prev[i];
   const s32 *c = rr.cur[i];
   s32 at[6];
   u32 j;
   for (j = 0; j < 3; j++)
   {
      s32 d = c[j] - p[j];
      if (d > MOVE_MAX || d < -MOVE_MAX)
         return;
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
   rr_put(o, at, i);
}

/* The same for the cars as the gauges' map has them */
static void rr_map_between(s32 *o, u32 i, u32 k)
{
   s32 keep[2][6];
   u32 j;
   for (j = 0; j < 6; j++)
   {
      keep[0][j]    = rr.prev[i][j];
      keep[1][j]    = rr.cur[i][j];
      rr.prev[i][j] = rr.prev_map[i][j];
      rr.cur[i][j]  = rr.cur_map[i][j];
   }
   rr_between(o, i, k);
   for (j = 0; j < 6; j++)
   {
      rr.prev[i][j] = keep[0][j];
      rr.cur[i][j]  = keep[1][j];
   }
}

static u32 rr_make(const struct rr_call *c, u32 a0, u32 a1)
{
   return ((rr_fn)rr_calls[c->which])(a0, a1, c->arg[2], c->arg[3],
         c->arg[4], c->arg[5]);
}

/* The tick's calls made again, the scene as it stands at the vertical
 * blank the picture is shown at, the next one: so many into the tick, of
 * its n. The gauges are told the race is paused, as the pause draws them:
 * their revs are stepped towards the engine's once a tick, by the handler.
 * The gauges come before the cars are placed and ranked (0x8001f8b8): the
 * cars on their map and the player's place in them are as they had them,
 * between the tick before's and this one's. The window the picture opens
 * in over the grid and falls shut in after time is up is k/n of the way
 * between its tick's and the one before's */
static void rr_draw(u32 k)
{
   u32 i;

   rr.back = 0;
   if (k < rr.n)
   {
      rr.back = (s32)((rr.n - k) * 16 / rr.n);
      for (i = 0; i < NUM_OBJS; i++)
         rr_between(rr_obj(i), i, k);
   }
   for (i = 0; i < 7; i++)
      rr.view_live[i] = VIEW[i];
   rr_put(VIEW, rr.cur[VIEW_OBJ], VIEW_OBJ);
   if (k < rr.n)
      rr_between(VIEW, VIEW_OBJ, k);

   for (i = 0; i < rr.calls; i++)
   {
      const struct rr_call *c = &rr.call[i];
      if (c->which == RR_GAUGES)
      {
         s16 rank    = PLAYER_RANK;
         u32 j;
         for (j = 0; j <= NUM_CARS; j++)
         {
            s32 *o = rr_obj(j);
            u32 m;
            for (m = 0; m < 3; m++)
            {
               rr.map_live[j][m]     = o[m];
               rr.map_live[j][3 + m] = o[4 + m];
            }
            rr_put(o, rr.cur_map[j], j);
            if (k < rr.n)
               rr_map_between(o, j, k);
         }
         PLAYER_RANK = (s16)rr.gauges_rank;
         RACE_PAUSED = 1;
         rr_make(c, c->arg[0], c->arg[1]);
         RACE_PAUSED = 0;
         PLAYER_RANK = rank;
         for (j = 0; j <= NUM_CARS; j++)
            rr_put(rr_obj(j), rr.map_live[j], j);
      }
      else if (c->which == RR_WINDOW)
      {
         s32 y = rr.cur_window;
         if (k < rr.n && rr.prev_window >= 0)
            y = rr.prev_window + (y - rr.prev_window) * (s32)k / (s32)rr.n;
         PRIM_NEXT = ((rr_fn)rr_calls[RR_WINDOW])(FRAME_BUF + 0xbc8,
               PRIM_NEXT, c->arg[2], (u32)y, c->arg[4], (u32)(0xf0 - 2 * y));
      }
      else
      {
         if (c->which == RR_BOARD)
         {
            BOARD_SLIDE = (u16)rr.board[0];
            BOARD_DROP  = (u16)rr.board[1];
         }
         rr_make(c, c->arg[0], c->arg[1]);
      }
   }

   rr.back = 0;
   for (i = 0; i < NUM_OBJS; i++)
      rr_put(rr_obj(i), rr.cur[i], i);
   for (i = 0; i < 7; i++)
      VIEW[i] = rr.view_live[i];
}

/* One of the handler's calls that draw, from entry which of rrr_stubs.S,
 * with its four arguments in a and the caller's stack, for a fifth and
 * sixth, at sp. Outside the handler, or where its drawing is not left for
 * here, it is made as it was; within it, it is taken down. The view's
 * setting is made and its view kept; the gauges are made and their
 * picture put aside; the window's line is kept and the next primitive's
 * place given back; the rest wait for the loops */
u32 rr_call(u32 which, const u32 *a, const u32 *sp)
{
   rr_fn fn = (rr_fn)rr_calls[which];
   if (rr.handler)
   {
      if (rr.calls < MAX_CALLS)
      {
         struct rr_call *c = &rr.call[rr.calls++];
         c->which  = which;
         c->arg[0] = a[0];
         c->arg[1] = a[1];
         c->arg[2] = a[2];
         c->arg[3] = a[3];
         c->arg[4] = sp[4];
         c->arg[5] = sp[5];
      }
      if (which == RR_VIEW)
      {
         u32 j;
         for (j = 0; j < 3; j++)
         {
            rr.cur[VIEW_OBJ][j]     = VIEW[j];
            rr.cur[VIEW_OBJ][3 + j] = VIEW[4 + j];
         }
         rr.viewed = 1;
      }
      if (which == RR_WINDOW)
         rr.cur_window = (s32)a[3];
      if (which == RR_GAUGES)
      {
         u32 j, m;
         rr.gauges_rank = PLAYER_RANK;
         for (j = 0; j <= NUM_CARS; j++)
            for (m = 0; m < 3; m++)
            {
               rr.cur_map[j][m]     = rr_obj(j)[m];
               rr.cur_map[j][3 + m] = rr_obj(j)[4 + m];
            }
         rr.gauged = 1;
      }
      if (which == RR_BOARD)
      {
         rr.board[0] = BOARD_SLIDE;
         rr.board[1] = BOARD_DROP;
      }
      if (rr.skip && which != RR_VIEW)
      {
         if (which == RR_GAUGES)
         {
            u32 *t   = (u32 *)(FRAME_BUF + OT_FIRST);
            u32 prim = PRIM_NEXT;
            u32 i;
            for (i = 0; i < OT_HALF; i++)
               rr.table[i] = t[i];
            fn(a[0], a[1], a[2], a[3], sp[4], sp[5]);
            for (i = 0; i < OT_HALF; i++)
               t[i] = rr.table[i];
            PRIM_NEXT = prim;
         }
         return a[1];
      }
   }
   return fn(a[0], a[1], a[2], a[3], sp[4], sp[5]);
}

/* What turns by the tick's count beside the course and over it: a sign's
 * angle goes on by sixteen a tick (0x80037520, the other way on the
 * mirrored course), a swing's by sixty-four (0x80037bb0) and a rotor's by
 * 331 (0x8003454c). Drawn between two ticks they are that much short of
 * the tick's */
void rr_spin(u32 matrix, s32 angle)
{
   RotateY(matrix, TRACK_MIRROR ? angle + rr.back : angle - rr.back);
}

s32 rr_swing(s32 angle)
{
   return Sine(angle - 4 * rr.back);
}

void rr_rotor(u32 matrix, s32 angle)
{
   RotateZ(matrix, (angle - 331 * rr.back / 16) & 0xfff);
}

/* The loop's call of the mode's handler */
void rr_dispatch(void (*handler)(void))
{
   u32 h = (u32)handler;
   u32 i;

   if ((h != RaceHandler && h != DemoHandler && h != ReplayHandler
            && h != EndingHandler) || rr.n < 2)
   {
      rr.active = 0;
      rr.phase  = 0;
      handler();
      return;
   }
   if (rr.phase)
   {
      rr_draw((u32)(VCOUNT - rr.tick) + 1);
      return;
   }
   rr_keep(rr.prev);
   for (i = 0; i < 6; i++)
      rr.prev[VIEW_OBJ][i] = rr.cur[VIEW_OBJ][i];
   rr.prev_window = rr.cur_window;
   rr.cur_window  = -1;
   rr.calls       = 0;
   rr.viewed      = 0;
   if (rr.gauged)
   {
      u32 j, m;
      for (j = 0; j <= NUM_CARS; j++)
         for (m = 0; m < 6; m++)
            rr.prev_map[j][m] = rr.cur_map[j][m];
   }
   rr.gauged      = 0;
   rr.skip        = rr_scene(h);
   rr.handler     = 1;
   handler();
   rr.handler     = 0;
   rr_keep(rr.cur);
   rr.active      = rr.skip && rr.viewed && rr_scene(h);
   if (!rr.viewed)
      for (i = 0; i < 6; i++)
         rr.cur[VIEW_OBJ][i] = rr.prev[VIEW_OBJ][i];
   if (rr.active)
      rr_draw(1);
   else if (rr.skip)
      /* the scene ended, or the race was paused, in this tick: its picture
       * as it stands, at the game's own pace */
      rr_draw(rr.n);
}
