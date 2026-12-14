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

#define VSync       ((s32 (*)(s32))RRA_VSYNC)
#define PadRead     ((void (*)(void))RRA_PADREAD)
#define CdTick      ((void (*)(void))RRA_CDTICK)
#define MusicTick   ((void (*)(void))RRA_MUSICTICK)
#define TimeTick    ((void (*)(void))RRA_TIMETICK)
#define Stream      ((void (*)(void))RRA_STREAM)
#define RotateY     ((void (*)(u32, s32))RRA_ROTATEY)
#define RotateZ     ((void (*)(u32, s32))RRA_ROTATEZ)
#define Sine        ((s32 (*)(s32))RRA_SINE)
#define RaceHandler   RRA_RACEHANDLER
#define DemoHandler   RRA_DEMOHANDLER
#define ReplayHandler RRA_REPLAYHANDLER
#define EndingHandler RRA_ENDINGHANDLER

#define VCOUNT      (*(volatile s32 *)RRA_VCOUNT)
#define VSYNC_V     (*(s32 *)RRA_VSYNC_V)
#define VSYNC_H     (*(u32 *)RRA_VSYNC_H)
#define GPUSTAT     (*(volatile u32 *)0x1f801814)
#define HCOUNT      (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_IDLE_PORT of patch_manager.h */
#define IDLE        (*(volatile u32 *)0x1f802060)
#define FRAME_WAIT  (*(u16 *)RRA_FRAME_WAIT)
#define FRAME_BUF   (*(u32 *)RRA_FRAME_BUF)
#define PRIM_NEXT   (*(u32 *)0x1f800000)
#define OT_NOW      (*(u32 *)0x1f800004)
#define GAME_MODE   (*(u16 *)RRA_GAME_MODE)
#define RACE_PAUSED (*(u16 *)RRA_RACE_PAUSED)
#define RACE_STATE  (*(s16 *)RRA_RACE_STATE)
#define TRACK_MIRROR (*(s16 *)RRA_TRACK_MIRROR)
#define VIEW         ((s32 *)RRA_VIEW)
#define PLAYER_RANK  (*(s16 *)RRA_PLAYER_RANK)

/* The two ordering tables, one after the other from the frame's buffer */
#define OT_FIRST    0xcc
#define OT_WORDS    (2 * 0x2c0)
#define OT_HALF     0x2c0

#define PLAYER      RRA_PLAYER
#define CARS        RRA_CARS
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
   RRA_FLYER_B, RRA_FLYER_C, RRA_FLYER_A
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
   RRA_CALL_VIEW, RRA_CALL_CAR, RRA_CALL_CAR_LIT, RRA_CALL_GAUGES,
   RRA_CALL_FADE, RRA_CALL_TIME_UP, RRA_CALL_COURSE, RRA_CALL_ROADSIDE,
   RRA_CALL_CARS, RRA_CALL_MIRROR, RRA_CALL_FLYER_B, RRA_CALL_FLYER_C,
   RRA_CALL_FLYER_A, RRA_CALL_TICKER, RRA_CALL_WINDOW, RRA_CALL_LOGO,
   RRA_CALL_REPLAY_CARS, RRA_CALL_REPLAY_TEXT, RRA_CALL_CREDITS,
   RRA_CALL_CREDITS_CARS, RRA_CALL_BOARD, RRA_CALL_BANNER
};

/* The board held up at the start slides in and out by these, a step each
 * time it is drawn (0x800301fc) */
#define BOARD_SLIDE (*(volatile u16 *)RRA_BOARD_SLIDE)
#define BOARD_DROP  (*(volatile u16 *)RRA_BOARD_DROP)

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
#ifdef RRA_REAL_PHASE
   u32 real;      /* the Real type's race: the handler runs every loop, a
                     tick of the game's a vertical blank */
#endif
};

extern struct rr_fps rr;
#ifdef RRA_REAL_PHASE
/* The Real type (rrr_<serial>_real_code.h, made by real/; only where the
 * version's header names its phase, so the others' code stays as it was),
 * in the state's last two words: nonzero while its words are in (one of
 * them), and its race tick's phase, 1 on the ticks the race's own counts
 * move */
typedef char rr_fps_fits_real[sizeof(struct rr_fps)
      <= (RRA_REAL_PHASE - RRA_FPS_STATE) - 4 ? 1 : -1];
#define REAL_ON    (*(volatile u32 *)(RRA_REAL_PHASE - 4))
#define REAL_PHASE (*(volatile u32 *)RRA_REAL_PHASE)
#define RAND_SEED  (*(volatile u32 *)RRA_RAND_SEED)
#endif

/* Galaxian, played while the game loads (0x8003c6c8): a tick a field, its
 * frame (0x8002a014) the logic and then the drawing (0x800273ec) into
 * one of two buffers, chosen by a count of frames (0x80194fd8) that
 * nothing else reads; its wait for the frame's end (0x80029f14) shows
 * the buffer. What moves: 128 stars, ten enemies, and the ship and its
 * shots; in quarter pixels, the enemies' turn in 4096ths */
#define GAL_COUNT   (*(u32 *)RRA_GAL_COUNT)
#define GAL_BUFFER  (*(u32 *)RRA_GAL_BUFFER)
#define GAL_STATE   (*(u32 *)RRA_GAL_STATE)
#define GAL_PLAYING 2
/* counted by the drawing, read by the logic */
#define GAL_FRAMES  (*(u16 *)RRA_GAL_FRAMES)
#define GAL_STARS   ((s16 *)RRA_GAL_STARS)
#define GAL_ENEMIES ((s16 *)(RRA_GAL_ENEMIES + 4))
#define GAL_SHIPS   ((s16 *)RRA_GAL_SHIPS)
#define NUM_STARS   128
#define NUM_ENEMIES 10
#define NUM_SHIPS   7
#define GAL_MOVE_MAX 128
#define GalaxianDraw ((void (*)(void))RRA_GALAXIANDRAW)
#define ClearOTag   ((void (*)(u32, u32))RRA_CLEAROTAG)
#define PutDrawEnv  ((void (*)(u32))RRA_PUTDRAWENV)
#define DrawOTag    ((void (*)(u32))RRA_DRAWOTAG)
#define DrawSync    ((s32 (*)(s32))RRA_DRAWSYNC)
#define PutDispEnv  ((void (*)(u32))RRA_PUTDISPENV)
#define GAL_FB(i)   (RRA_FRAME0 + (u32)(i) * 0x23750u)

/* Where each moving thing was at the tick before, and is at this one:
 * the stars' place, the enemies' place and turn, the ships' kind and
 * place. Galaxian is over before a race begins, so this is kept where
 * the race keeps its ordering tables */
struct rr_galaxian
{
   u32 valid;
   s16 star[2][NUM_STARS][2];
   s16 enemy[2][NUM_ENEMIES][3];
   s16 ship[2][NUM_SHIPS][3];
};
typedef char rr_galaxian_fits[sizeof(struct rr_galaxian)
   <= sizeof(rr.table) ? 1 : -1];
#define GAL ((struct rr_galaxian *)rr.table)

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
#ifdef RRA_REAL_PHASE
   /* the Real type's race: the next vertical blank, a tick's length. Its
    * phase as the last field left it: the CD, the music, the time played
    * and the course's data (rr_cd, rr_music, rr_time, rr_stream) tick on
    * the fields before the phase-0 ones, once a tick of the game's, and
    * the pad is read every field */
   if (rr.real)
   {
      rr_sync(1);
      rr.phase = REAL_PHASE;
      rr.tick  = VCOUNT;
      return 0x7fff;
   }
#endif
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
#ifdef RRA_REAL_PHASE
   if (rr.real)
   {
      PadRead();
      return;
   }
#endif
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

/* The moving things as they are, into which of the two (0 before,
 * 1 now) */
static void rr_gal_keep(u32 which)
{
   struct rr_galaxian *g = GAL;
   u32 i;
   for (i = 0; i < NUM_STARS; i++)
   {
      g->star[which][i][0] = GAL_STARS[6 * i];
      g->star[which][i][1] = GAL_STARS[6 * i + 1];
   }
   for (i = 0; i < NUM_ENEMIES; i++)
   {
      g->enemy[which][i][0] = GAL_ENEMIES[8 * i];
      g->enemy[which][i][1] = GAL_ENEMIES[8 * i + 1];
      g->enemy[which][i][2] = GAL_ENEMIES[8 * i + 3];
   }
   for (i = 0; i < NUM_SHIPS; i++)
   {
      g->ship[which][i][0] = GAL_SHIPS[4 * i];
      g->ship[which][i][1] = GAL_SHIPS[4 * i + 1];
      g->ship[which][i][2] = GAL_SHIPS[4 * i + 2];
   }
}

/* Half way from before to now, a thing that moved further than one
 * moves in a tick having been put where it is */
static s16 rr_gal_half(s32 p, s32 c)
{
   s32 d = c - p;
   if (d > GAL_MOVE_MAX || d < -GAL_MOVE_MAX)
      return (s16)c;
   return (s16)(p + d / 2);
}

/* The things half way between the tick before and this one, or (now)
 * as they are */
static void rr_gal_put(u32 now)
{
   struct rr_galaxian *g = GAL;
   u32 i;
   for (i = 0; i < NUM_STARS; i++)
   {
      s16 *c = g->star[1][i];
      s16 *p = g->star[0][i];
      GAL_STARS[6 * i]     = now ? c[0] : rr_gal_half(p[0], c[0]);
      GAL_STARS[6 * i + 1] = now ? c[1] : rr_gal_half(p[1], c[1]);
   }
   for (i = 0; i < NUM_ENEMIES; i++)
   {
      s16 *c = g->enemy[1][i];
      s16 *p = g->enemy[0][i];
      s32 d  = ((c[2] - p[2] + 0x800) & 0xfff) - 0x800;
      GAL_ENEMIES[8 * i]     = now ? c[0] : rr_gal_half(p[0], c[0]);
      GAL_ENEMIES[8 * i + 1] = now ? c[1] : rr_gal_half(p[1], c[1]);
      GAL_ENEMIES[8 * i + 3] = (s16)(now || d > 0x400 || d < -0x400 ? c[2]
         : (p[2] + d / 2) & 0xfff);
   }
   for (i = 0; i < NUM_SHIPS; i++)
   {
      s16 *c = g->ship[1][i];
      s16 *p = g->ship[0][i];
      if (now || c[0] == -1 || p[0] != c[0])
         continue;
      GAL_SHIPS[4 * i + 1] = rr_gal_half(p[1], c[1]);
      GAL_SHIPS[4 * i + 2] = rr_gal_half(p[2], c[2]);
   }
   if (now)
      for (i = 0; i < NUM_SHIPS; i++)
      {
         GAL_SHIPS[4 * i + 1] = g->ship[1][i][1];
         GAL_SHIPS[4 * i + 2] = g->ship[1][i][2];
      }
}

/* Galaxian's picture into buffer i, as its frame draws it, the count the
 * drawing keeps as the logic left it */
static void rr_gal_draw(u32 i)
{
   u32 fb     = GAL_FB(i);
   u16 frames = GAL_FRAMES;
   FRAME_BUF  = fb;
   PRIM_NEXT  = fb + 0x16cc;
   ClearOTag(fb + 0xcc, 0x2c0);
   GalaxianDraw();
   GAL_FRAMES = frames;
   PutDrawEnv(fb);
   DrawOTag(fb + 0xbc8);
   DrawSync(0);
}

/* Galaxian's wait for the end of its frame (VSync(0) at 0x80029fa8), a
 * field of the game's: n/2 vertical blanks. Where that is two and the
 * game is being played, the first shows a picture half way from the tick
 * before: drawn over the buffer the tick drew, which is not on the
 * screen, and the tick's own picture drawn again into the other one for
 * the second, which the wait's caller shows. The next tick draws into
 * the one not shown, which the count of frames is moved on once more
 * for. Nothing of the game's own runs more than once */
s32 rr_galaxian(void)
{
   u32 v, k, j;
   u32 playing = GAL_STATE == GAL_PLAYING;
   if (rr.n < 2)
      return VSync(0);
   v       = rr.n + rr.half;
   rr.half = v & 1;
   k       = v >> 1;
   if (playing)
      rr_gal_keep(1);
   if (playing && k >= 2 && GAL->valid)
   {
      j = GAL_BUFFER & 1;
      rr_gal_put(0);
      rr_gal_draw(j);
      rr_gal_put(1);
      rr_sync(1);
      PutDispEnv(GAL_FB(1 - j) + 0x5c);
      rr_gal_draw(1 - j);
      GAL_BUFFER = 1 - j;
      GAL_COUNT++;
      k--;
   }
   rr_sync(k);
   if (playing)
   {
      struct rr_galaxian *g = GAL;
      u32 i;
      for (i = 0; i < sizeof(g->star[0]) / sizeof(s16); i++)
         (&g->star[0][0][0])[i] = (&g->star[1][0][0])[i];
      for (i = 0; i < sizeof(g->enemy[0]) / sizeof(s16); i++)
         (&g->enemy[0][0][0])[i] = (&g->enemy[1][0][0])[i];
      for (i = 0; i < sizeof(g->ship[0]) / sizeof(s16); i++)
         (&g->ship[0][0][0])[i] = (&g->ship[1][0][0])[i];
   }
   GAL->valid = playing;
   return 0;
}

/* The loop's call of the mode's handler */
void rr_dispatch(void (*handler)(void))
{
   u32 h = (u32)handler;
   u32 i;

#ifdef RRA_REAL_PHASE
   /* The Real type: the race's handler is a tick of the game every
    * vertical blank, its logic made for a tick of half the length by the
    * type's own words, its picture the handler's own. The title screen's
    * race, replays and the credits stay as Interpolated has them */
   if (rr.real)
      /* the phase rr_wait() gave the CD and the rest, not the drawing's:
       * a loop after the race's last is the game's own */
      rr.phase = 0;
   rr.real = REAL_ON && h == RaceHandler && rr.n == 2;
   if (rr.real)
   {
      /* the stock tick's first field draws its random numbers from the
       * state the tick starts from; the second (its phase 1, which the
       * handler makes it) leaves the seed as it found it, so the game
       * draws them when, and as often as, the stock one does */
      u32 seed  = RAND_SEED;
      rr.active = 0;
      rr.skip   = 0;
      /* the race's time (what turns the rotor, the signs and the swings,
       * rr_rotor, rr_spin, rr_swing) moves on the phase-1 ticks: on the
       * others the picture is half a tick past that time */
      rr.back   = REAL_PHASE ? -8 : 0;
      handler();
      if (REAL_PHASE)
         RAND_SEED = seed;
      rr.back   = 0;
      return;
   }
#endif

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
