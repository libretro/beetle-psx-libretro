/* Burning Road, every version: FPS Unlock's pictures between ticks.
 *
 * The race ticks once in 507 scanlines and keeps the console's own time
 * (PATCH_MANAGER_STOCK_TIME). A tick's picture is drawn after its wait and
 * shown from the next tick's flip, so when a tick's drawing is done (its
 * DrawSync, fps.S) the presents between the coming flip and the next one
 * are the ones between the tick before and this tick. For each of them,
 * in a free section that puts RAM, scratchpad and GTE back after each
 * picture: the tick's ordering table cleared, the tick's drawing routines
 * run again into it, and the table drawn into a picture slot over the
 * area the coming flip shows, scheduled at its present.
 *
 * Built for the R3000 by generate.py with each version's addresses
 * (BR_*), kept in patch memory. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

#define FREE         (*(volatile u32 *)0x1f802068)
#define FREE_RESTORE() (FREE = 3)
#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUREAD      (*(volatile u32 *)0x1f801810)
#define GP1          (*(volatile u32 *)0x1f801814)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
/* PATCH_MANAGER_GEOMETRY_PORT of patch_manager.h: a picture begins, so
 * the vertices projected before it are not its own (Geometry
 * Correction) */
#define GEOMETRY     (*(volatile u32 *)0x1f80206c)
#define RCNT1        (*(volatile u32 *)0x1f801110)
/* PATCH_MANAGER_PICTURE_PHASE_PORT: the present's scan lines gone by
 * (0..15) and its lines (16..31) */
#define PHASE_PORT   (*(volatile u32 *)0x1f802074)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define PIC_PART  5u

/* the tick's buffer and what it draws with (the game reaches them
 * through its $gp, at other offsets in each version) */
#define BUFFER       (*(volatile u16 *)BR_BUFFER)
#define DRAWENV      (*(volatile u32 *)BR_DRAWENV_AT)
#define DISPENV      (*(volatile u32 *)BR_DISPENV_AT)
#define OT           (*(volatile u32 *)BR_OT_AT)
#define OT_LEN       0x1770u

#define V16(a)       (*(volatile u16 *)(a))
#define V32(a)       (*(volatile u32 *)(a))

extern u32 br_call_fn;
u32 br_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
#define GAME(fn, a0, a1, a2, a3) \
   (br_call_fn = (fn), br_game_call((u32)(a0), (u32)(a1), (u32)(a2), \
      (u32)(a3)))

#define BR_FPS_MAGIC 0x42524634u /* "BRF4" */
#define BR_WAIT_LINES 507

#include "camera.h"

struct br_fps
{
   u32 setting;         /* the core's: the presents in two fields */
   u32 magic;
   u32 builds;
   u32 pictures;
   u32 refused;
   u32 show_failed;
   u32 estate[6];
   u32 req[4];
   u32 cur;             /* the set of this tick (0 or 1) */
   u32 have_prev;       /* the other set is the tick before */
   u32 rate;            /* the presents and fields the period is for */
   s32 period_q8;       /* a tick, in 256ths of a present, as measured */
   u32 last_flip_q8;    /* the last coming flip, from present 0 */
   u32 last_present;    /* the last present a picture was drawn for */
   u32 next_slot;       /* the slot the next picture is drawn in */
   u32 count_new;       /* the countdown's digit was drawn this tick, */
   u32 count_stage;     /* at this stage */
   u32 count_count;     /* and count of it */
   u32 redraw;          /* a picture between ticks is being drawn, */
   u32 redraw_f;        /* this far between them (of 4096) */
   /* the view without its steps (camera.h): what follows its angles and
    * its place from its car, the angles it went on from (not round a
    * turn), and the game's own a tick ago */
   struct br_camera_track camera;
   s32 camera_at[BR_CAMERA_SIGNALS];
   s16 camera_ang[4];
   /* each car's pitch and roll the same way */
   struct br_camera_tilt tilt[16];
   s32 tilt_at[16][2];
   s16 tilt_ang[16][2];
};

extern struct br_fps br_state;
/* the sets come 0x1000 after it (generate.py's br_sets) */
typedef char br_state_fits[sizeof(struct br_fps) <= 0x1000 ? 1 : -1];
#define st br_state

/* What moves between two ticks: the view's place and angles, and every
 * model the tick draws, by its address */
#define BR_MODELS 64
/* The weather's flakes (snow, USA 0x800235ec): BR_FLAKE_COUNT records
 * of BR_FLAKE_SIZE bytes at BR_FLAKES, each one's place three words in
 * a box 512 a side that goes round at its sides and has the view at its
 * middle. The routine that draws them moves them on as it does: down 8
 * a tick, and back by the way the view went */
#define BR_CAR_REV     204
#define BR_FLAKE_COUNT 130
#define BR_FLAKE_SIZE  40
#define BR_FLAKE_BOX   512
#define BR_FLAKE(i, j) (*(volatile s32 *)(BR_FLAKES + (i) * BR_FLAKE_SIZE + 4 * (j)))
struct br_model
{
   u32 at;
   s32 pos[3];
   s16 ang[4];
};
struct br_set
{
   u32 count;
   s32 view_pos[3];
   s16 view_mat[10];    /* the view's matrix (+32), as the game made it */
   struct br_model m[BR_MODELS];
   u32 cars;
   u32 race_time;       /* the race time's tick count */
   u32 count_on;        /* the countdown's digit, as the tick drew it */
   u32 count_stage;
   u32 count_count;
   s32 car_y[16][4];    /* each car's four points' heights (its shadow) */
   /* the weather's flakes, each one's place in its 512 box */
   s16 flake[BR_FLAKE_COUNT][3];
   s16 flake_pad;
   /* the view's car and its engine's speed (record +204), which the
    * HUD turns its needle by (USA 0x8003e9d4) */
   u32 rev_car;
   s32 rev;
   /* the view without its steps: 0 where it is not made from its angles
    * about its car, 1 where it begins here, 2 where it goes on from the
    * tick before; its angles and its place from its car (in 256ths),
    * and its car's place */
   u32 camera_on;
   s32 camera[BR_CAMERA_SIGNALS];
   s32 camera_car[3];
   /* each car's pitch and roll without their steps (in 256ths), its
    * model, and 0, 1 or 2 as for the view */
   u32 tilt_on[16];
   u32 tilt_model[16];
   s32 tilt[16][2];
};
extern struct br_set br_sets[2];
/* ... and end before the code's memory, 0x10000 after the state */
typedef char br_sets_fit[2 * sizeof(struct br_set) <= 0xf000 ? 1 : -1];

/* a model: its place at +8 (three words), its angles at +24 (three
 * halfwords of 4096 a turn); its matrix (+32) is made from them when it
 * is drawn. The view is one at BR_VIEW */
#define MODEL_POS(m, i) (*(volatile s32 *)((m) + 8 + 4 * (i)))
#define MODEL_ANG(m, i) (*(volatile s16 *)((m) + 24 + 2 * (i)))
#define MODEL_MAT(m, i) (*(volatile s16 *)((m) + 32 + 2 * (i)))
/* a turn of about 30 degrees in a tick in one of the view matrix's
 * entries (of 4096): a cut to another view */
#define BR_CUT_MAT 0x800
#define BR_CUT_POS 0x2000
/* a car's four points (from +68, 16 bytes apart): their heights, which
 * the shadow (BR_CAR_PART) is drawn at */
#define CAR_Y(c, k) (*(volatile s32 *)((c) + 92 + 16 * (k)))
#define BR_CUT_ANG 0x200

static u32 br_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = st.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* the GPU's drawing state (E1..E6), which PutDrawEnv changes */
static void br_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   st.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      st.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   st.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void br_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = st.estate[i];
}


static void br_keep_model(struct br_set *set, u32 m)
{
   struct br_model *e;
   u32 i;
   if (!m || set->count >= BR_MODELS)
      return;
   for (i = 0; i < set->count; i++)
      if (set->m[i].at == m)
         return;
   e = &set->m[set->count++];
   e->at = m;
   for (i = 0; i < 3; i++)
   {
      e->pos[i] = MODEL_POS(m, i);
      e->ang[i] = MODEL_ANG(m, i);
   }
}

static s32 br_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

/* angles of 4096 a turn, the short way round */
static s16 br_lerp_ang(s32 a, s32 b, u32 f)
{
   s32 d = ((b - a + 2048) & 4095) - 2048;
   return (s16)((a + ((d * (s32)f) >> 12)) & 4095);
}

static int br_jump(const s32 *pa, const s16 *aa, const s32 *pb, const s16 *ab)
{
   u32 i;
   for (i = 0; i < 3; i++)
   {
      s32 d = pb[i] - pa[i], e = ((ab[i] - aa[i] + 2048) & 4095) - 2048;
      if (d > BR_CUT_POS || d < -BR_CUT_POS || e > BR_CUT_ANG || e < -BR_CUT_ANG)
         return 1;
   }
   return 0;
}

/* The three backdrops scroll one pixel per four angle units. From the
 * rounded angles the game takes (yaw + 3) >> 2 across and (pitch + 2)
 * >> 2 rows off the top. Keep the parts of those steps in 4096ths of a
 * pixel, moving the sprites left and up so their first row and column
 * still cover the screen. */
static u32 br_sky_part(const unsigned angle[3])
{
   u32 start = V16(BR_VIEW_MODE) == 2 ? 48u : 96u;
   u32 x = (angle[1] + 128u + 3u * 256u) & 1023u;
   u32 row = (angle[0] + 128u + 2u * 256u + start * 1024u)
      & (BR_CAMERA_TURN_Q8 - 1u);
   /* The game clamps the first row to 0..256. */
   u32 y = row < 256u * 1024u ? row & 1023u : 0;
   return (((x - 1024u) * 4u) & 0xffffu) | ((0u - y) * 4u << 16);
}

/* the place and angles k of the way from the tick before to this one */
static u32 br_set_between(u32 f)
{
   const struct br_set *a = &br_sets[st.cur ^ 1], *b = &br_sets[st.cur];
   u32 i, j, part = 0;
   /* The view: its place, and its matrix as the game made it, k of the
    * way, where it did not cut to another view in the tick. Not made
    * again from its angles: the race's views do not all make it from
    * them the one way (the cameras as the race begins). A matrix's rows
    * between two near ones are as near to a turn as the picture needs */
   {
      s32 d = 0;
      for (i = 0; i < 9; i++)
      {
         s32 e = b->view_mat[i] - a->view_mat[i];
         if (e < 0)
            e = -e;
         if (e > d)
            d = e;
      }
      for (i = 0; i < 3; i++)
      {
         s32 e = b->view_pos[i] - a->view_pos[i];
         if (e > BR_CUT_POS || e < -BR_CUT_POS)
            d = BR_CUT_MAT;
      }
      if (a->camera_on && b->camera_on == 2)
      {
         /* its angles and its place from its car as camera.h follows
          * them, and its matrix made from those angles */
         unsigned angle[3];
         short matrix[9];
         for (i = 0; i < 3; i++)
         {
            s32 turn  = br_lerp(a->camera[i], b->camera[i], f);
            s32 place = br_lerp(a->camera[3 + i], b->camera[3 + i], f);
            angle[i]  = (u32)turn & (BR_CAMERA_TURN_Q8 - 1u);
            MODEL_ANG(BR_VIEW, i) = (s16)(((angle[i] + 128u) >> 8) & 4095u);
            MODEL_POS(BR_VIEW, i) =
               br_lerp(a->camera_car[i], b->camera_car[i], f)
               + ((place + 128) >> 8);
         }
         br_camera_matrix(angle, matrix);
         part = br_sky_part(angle);
         for (i = 0; i < 9; i++)
            MODEL_MAT(BR_VIEW, i) = matrix[i];
      }
      else if (d < BR_CUT_MAT)
      {
         for (i = 0; i < 3; i++)
            MODEL_POS(BR_VIEW, i) = br_lerp(a->view_pos[i], b->view_pos[i], f);
         for (i = 0; i < 9; i++)
            MODEL_MAT(BR_VIEW, i) = (s16)br_lerp(a->view_mat[i], b->view_mat[i], f);
      }
   }
   /* the needle */
   if (b->rev_car && a->rev_car == b->rev_car)
      V32(b->rev_car + BR_CAR_REV) = (u32)br_lerp(a->rev, b->rev, f);
   /* the flakes, each the short way round its box */
   for (i = 0; i < BR_FLAKE_COUNT; i++)
      for (j = 0; j < 3; j++)
      {
         s32 from = a->flake[i][j];
         s32 went = ((b->flake[i][j] - from + BR_FLAKE_BOX / 2)
               & (BR_FLAKE_BOX - 1)) - BR_FLAKE_BOX / 2;
         if (went)
            BR_FLAKE(i, j) = (from + ((went * (s32)f) >> 12))
               & (BR_FLAKE_BOX - 1);
      }
   for (i = 0; i < b->count; i++)
   {
      const struct br_model *eb = &b->m[i], *ea = 0;
      if (i < a->count && a->m[i].at == eb->at)
         ea = &a->m[i];
      else
         for (j = 0; j < a->count; j++)
            if (a->m[j].at == eb->at)
            {
               ea = &a->m[j];
               break;
            }
      if (!ea || br_jump(ea->pos, ea->ang, eb->pos, eb->ang))
         continue;
      for (j = 0; j < 3; j++)
      {
         MODEL_POS(eb->at, j) = br_lerp(ea->pos[j], eb->pos[j], f);
         MODEL_ANG(eb->at, j) = br_lerp_ang(ea->ang[j], eb->ang[j], f);
      }
   }
   if (a->cars == b->cars)
      for (i = 0; i < b->cars; i++)
      {
         u32 c = BR_CARS + i * BR_CAR_SIZE;
         for (j = 0; j < 4; j++)
         {
            s32 d = b->car_y[i][j] - a->car_y[i][j];
            if (d > BR_CUT_POS || d < -BR_CUT_POS)
               break;
         }
         if (j < 4)
            continue;
         for (j = 0; j < 4; j++)
            CAR_Y(c, j) = br_lerp(a->car_y[i][j], b->car_y[i][j], f);
      }
   /* each car's pitch and roll as camera.h follows them, to the whole
    * angles its model is drawn from */
   for (i = 0; i < b->cars; i++)
      if (a->tilt_on[i] && b->tilt_on[i] == 2
            && a->tilt_model[i] == b->tilt_model[i])
         for (j = 0; j < 2; j++)
            MODEL_ANG(b->tilt_model[i], 2 * j) = (s16)(((br_lerp(
                        a->tilt[i][j], b->tilt[i][j], f) + 128) >> 8) & 4095);
   return part;
}

/* The tick's state, kept at its DrawSync: the view and the models the
 * redraw draws */
static void br_keep_tick(void)
{
   struct br_set *set = &br_sets[st.cur];
   u32 n = V16(BR_CAR_COUNT), i, node, k = 0;
   set->count = 0;
   for (i = 0; i < 3; i++)
   {
      set->view_pos[i] = MODEL_POS(BR_VIEW, i);
   }
   for (i = 0; i < 9; i++)
      set->view_mat[i] = MODEL_MAT(BR_VIEW, i);
   for (i = 0; i < n && i < 16; i++)
   {
      u32 c = BR_CARS + i * BR_CAR_SIZE, j;
      br_keep_model(set, *(volatile u32 *)(c + 36));
      for (j = 0; j < 4; j++)
         set->car_y[i][j] = CAR_Y(c, j);
   }
   set->cars = i;
   for (i = 0; i < BR_FLAKE_COUNT; i++)
   {
      u32 j;
      for (j = 0; j < 3; j++)
         set->flake[i][j] = (s16)BR_FLAKE(i, j);
   }
   set->rev_car = V32(BR_VIEW_CAR);
   set->rev     = 0;
   if (set->rev_car >= 0x80010000u && set->rev_car < 0x80200000u
         && !(set->rev_car & 3u))
      set->rev = (s32)V32(set->rev_car + BR_CAR_REV);
   else
      set->rev_car = 0;
   set->race_time   = V16(BR_RACE_TIME);
   set->count_on    = st.count_new;
   set->count_stage = st.count_stage;
   set->count_count = st.count_count;
   st.count_new     = 0;
   node = V32(BR_OBJECTS);
   while (node && k++ < 256)
   {
      u32 type = V32(node + 8);
      if (type == 1 || type == 2 || type == 4 || type == 5 || type == 6)
         br_keep_model(set, V32(node + 12));
      /* a type 2's two parts that turn (its handler, 0x80024da4, turns
       * them 246 a tick; the model's drawing draws them) */
      if (type == 2)
      {
         br_keep_model(set, V32(node + 16));
         br_keep_model(set, V32(node + 20));
      }
      node = V32(node + 4);
   }
}

/* The cars, drawn as each car's step and the race's car routine draw
 * them, without the step: the records (BR_CARS, BR_CAR_SIZE bytes each)
 * are only read. The player's car (the first, while there is one) comes
 * last, as the car routine draws it after its loop. */
#define CAR16(c, o)  (*(volatile u16 *)((c) + (o)))
#define CAR32(c, o)  (*(volatile u32 *)((c) + (o)))
static void br_draw_car(u32 c)
{
   GAME(BR_CAR_PICK, CAR16(c, 154), 0, 0, 0);
   GAME(BR_CAR_MODEL, CAR32(c, 36), 0, 0, 0);
   if (V16(CAR32(c, 40) + 88) & 2)
      GAME(BR_CAR_PART, CAR32(c, 36), c + 68, c + 164, 0);
}

static void br_draw_cars(void)
{
   u32 n = V16(BR_CAR_COUNT), i, player = V16(BR_PLAYER_ON);
   for (i = 0; i < n && i < 16; i++)
   {
      u32 c = BR_CARS + i * BR_CAR_SIZE;
      if ((CAR16(c, 210) & 0x7f) == 0 && player)
         continue;
      br_draw_car(c);
   }
   if (player)
      br_draw_car(BR_CARS);
}

/* The objects of the race's list (BR_OBJECTS: the first node; a node's
 * next at +4, its type at +8, its model at +12), drawn as their handlers
 * draw them, without what the handlers move: the traffic and the other
 * cars' models (types 1, 4, 6: when the model is in view; type 2), and
 * the models that turn (type 5) */
static void br_draw_objects(void)
{
   u32 node = V32(BR_OBJECTS), k = 0;
   while (node && k++ < 256)
   {
      u32 type = V32(node + 8), model = V32(node + 12);
      if (type == 1 || type == 4 || type == 6)
      {
         if (GAME(BR_IN_VIEW, model, 0, 0, 0))
         {
            GAME(BR_CAR_PICK, V16(node + 30), 0, 0, 0);
            GAME(BR_CAR_MODEL, model, 0, 0, 0);
         }
      }
      else if (type == 2)
      {
         GAME(BR_CAR_PICK, V16(node + 34), 0, 0, 0);
         GAME(BR_CAR_MODEL, model, 0, 0, 0);
      }
      else if (type == 5)
      {
         GAME(BR_CAR_PICK, V16(node + 16), 0, 0, 0);
         GAME(BR_TURN_MODEL, model, 0, 0, 0);
      }
      node = V32(node + 4);
   }
}

/* The tick's drawing, as the race's loop runs it, without the routines
 * that move anything */
/* The countdown's digit (3, 2, 1, then GO), from the race's call of
 * BR_COUNT_DIGIT (stage, count): the count goes up one a tick, and from
 * 12 the stage's digit comes in, from 25 * (25 - count) + 300 away to
 * 300 and turning (24 - count) * 256 (GO's count stays 0). A tick has the
 * routine draw it, and the digit is kept; a picture between ticks draws
 * it with the count part of the way from the tick before's, with the
 * routines the routine draws it with. */
#define CALL(fn) ((u32 (*)(u32, u32, u32, u32))(fn))
static void br_count_draw(u32 stage, s32 count_q12)
{
   u32 model = CALL(BR_MODEL_NEW)(stage, 0, 0, 0), shape;
   s32 away = 300, turn = 0;
   if (stage == 4)
      count_q12 = 0;
   if (count_q12 < (12 << 12))
      shape = stage ? stage + 39 : 0xffffu;
   else
   {
      away  = 300 + ((25 * ((25 << 12) - count_q12)) >> 12);
      if (away < 300)
         away = 300;
      turn  = (((24 << 12) - count_q12) * 256) >> 12;
      shape = stage + 40;
   }
   if (shape != 0xffffu)
   {
      CALL(BR_MODEL_SHAPE)(shape, model, 0, 0);
      CALL(BR_MODEL_PLACE)(model, 0, 0, (u32)away);
      CALL(BR_MODEL_TURN)(model, 0, (u32)(s32)(s16)turn, (u32)(s32)(s16)turn);
      CALL(BR_MODEL_DRAW)(model, 0, 0, 0);
   }
   CALL(BR_MODEL_FREE)(model, 0, 0, 0);
}

void br_count(u32 stage, u32 count);
void br_count(u32 stage, u32 count)
{
   const struct br_set *a = &br_sets[st.cur ^ 1], *b = &br_sets[st.cur];
   s32 q;
   if (!st.redraw)
   {
      st.count_new   = 1;
      st.count_stage = stage & 0xffffu;
      st.count_count = count & 0xffffu;
      CALL(BR_COUNT_DIGIT)(stage, count, 0, 0);
      return;
   }
   if (!b->count_on)
   {
      CALL(BR_COUNT_DIGIT)(stage, count, 0, 0);
      return;
   }
   q = (s32)(s16)b->count_count << 12;
   if (st.have_prev && a->count_on && a->count_stage == b->count_stage)
      q = br_lerp((s32)(s16)a->count_count << 12, q, st.redraw_f);
   br_count_draw(b->count_stage, q);
}

/* The race time's hundredths: the HUD shows three for each tick of a
 * second's thirty (BR_RACE_TIME's count), so they went up three at a time.
 * A picture between two ticks the count went up one in shows the tick
 * before's and what part of the three has gone by; the tick itself, and
 * a second's first tick (whose hundredths before are the second
 * before's), what the game shows. Returns the digit sprite to draw for
 * the place (10 or 1), or the game's own. */
#define BR_HUD_DIGIT_0 95u
static u32 br_time_digit(u32 sprite, u32 place)
{
   const struct br_set *a = &br_sets[st.cur ^ 1], *b = &br_sets[st.cur];
   u32 in_second = b->race_time % 30u, hundredths;
   if (!st.redraw || !st.have_prev || st.redraw_f >= 4096u || !in_second
         || ((a->race_time + 1u) & 0xffffu) != b->race_time)
      return sprite;
   hundredths = (in_second - 1u) * 3u + ((3u * st.redraw_f) >> 12);
   return BR_HUD_DIGIT_0 + (place == 10u ? hundredths / 10u
         : hundredths % 10u);
}

u32 br_time_tens(u32 x, u32 y, u32 z, u32 sprite);
u32 br_time_tens(u32 x, u32 y, u32 z, u32 sprite)
{
   return CALL(BR_HUD_DIGIT)(x, y, z, br_time_digit(sprite, 10u));
}

u32 br_time_ones(u32 x, u32 y, u32 z, u32 sprite);
u32 br_time_ones(u32 x, u32 y, u32 z, u32 sprite)
{
   return CALL(BR_HUD_DIGIT)(x, y, z, br_time_digit(sprite, 1u));
}

/* Prepend one drawing offset to the last bucket of the ordering table. */
static void br_sky_offset(volatile u32 *packet)
{
   volatile u32 *head = (volatile u32 *)(OT + 4 * (OT_LEN - 1));
   packet[0] = 0x01000000u | (*head & 0xffffffu);
   *head = (u32)packet & 0xffffffu;
}

static void br_draw_tick(volatile u32 *sky)
{
   u32 mode = V16(BR_VIEW_MODE);
   br_draw_cars();
   br_draw_objects();
   GAME(BR_TICK_DRAW2, 0, 0, 0, 0);
   /* Graphics Enhancements' far track, where it is in */
   if (V32(BR_GFX_SITE) == BR_GFX_JAL)
      GAME(BR_GFX_FPS, 0, 0, 0, 0);
   GAME(BR_TICK_DRAW3, 0, 0, 0, 0);
   if (mode == 1)
      GAME(BR_VIEW1A, 0, 0, 0, 0);
   else if (mode == 2)
      GAME(BR_VIEW2A, 0, 0, 0, 0);
   /* The last packet linked is drawn first. Restore the ordinary
    * offset just after the sky, before even the furthest track. */
   if (sky)
      br_sky_offset(sky);
   if (mode == 0)
      GAME(BR_VIEW0, 0, 0, 0, 0);
   else if (mode == 1)
      GAME(BR_VIEW1B, 0, 0, 0, 0);
   else if (mode == 2)
      GAME(BR_VIEW2B, 0, 0, 0, 0);
   if (sky)
      br_sky_offset(sky + 2);
   GAME(BR_TICK_DRAW4, 0, 0, 0, 0);
   /* the model the view's car shows (the routine's counters left out) */
   if (V16(BR_VIEW_MODEL_ON))
   {
      u32 vc = V32(BR_VIEW_CAR);
      GAME(BR_CAR_PICK, CAR16(vc, 154), 0, 0, 0);
      GAME(BR_VIEW_MODEL, V32(BR_VIEW_MODEL_ARG), CAR32(vc, 36) + 24, 0, 0);
   }
   GAME(BR_TICK_DRAW6, 0, 0, 0, 0);
   GAME(BR_TICK_DRAW7, 0, 0, 0, 0);
   GAME(BR_TICK_DRAW8, 0, 0, 0, 0);
   if (V16(BR_TICK_DRAW9_ON) && V16(BR_TICK_DRAW9_MODE) != 2)
      GAME(BR_TICK_DRAW9, 0, 0, 0, 0);
   if (V16(BR_QUALIFY_ON) == 1)
      GAME(BR_QUALIFY_TEXT, 0, 0, 0, 0);
}

/* one picture between, f (of 4096) of the way from the tick before to
 * this one, shown at present */
static u32 br_between(u32 slot, u32 present, u32 env, u32 y, u32 f)
{
   u32 ot = OT, part = 0;
   volatile u32 sky[4];
   if (st.have_prev)
      part = br_set_between(f);
   if (part)
   {
      /* DRAWENV's offset, first plain, then with picture layer 1.
       * Both packets live through this picture's DrawSync. */
      sky[1] = 0xe5000000u | (V16(env + 8) & 2047u)
         | ((V16(env + 10) & 2047u) << 11);
      sky[3] = sky[1] | 0x00400000u;
   }
   GEOMETRY = 1;
   GAME(BR_RACE_BEGIN, 0, 0, 0, 0);
   GAME(BR_CLEAROTAGR, ot, OT_LEN, 0, 0);
   st.redraw   = 1;
   st.redraw_f = st.have_prev ? f : 4096u;
   br_draw_tick(part ? sky : 0);
   st.redraw   = 0;
   if (!br_req(PIC_SAVE, slot, 0, y, 320, 240, 0))
   {
      st.refused++;
      return 0;
   }
   if (part)
      br_req(PIC_PART, 1, part & 0xffffu, part >> 16, 0, 0, 0);
   GAME(BR_PUTDRAWENV, env, 0, 0, 0);
   /* drawn as the race draws its table: through what its call there
    * leads to (DrawOTag, whose list Widescreen's code fits to the wider
    * screen when it is in) */
   {
      u32 site = V32(BR_SUBMIT_SITE), to = BR_DRAW_OT;
      if ((site >> 26) == 3)
         to = 0x80000000u | ((site & 0x03ffffffu) << 2);
      GAME(to, ot + 4 * (OT_LEN - 1), 0, 0, 0);
   }
   GAME(BR_DRAWSYNC, 0, 0, 0, 0);
   if (!br_req(PIC_SHOW, slot, 0, y, 320, 240, present & 0xffffffu))
      st.show_failed++;
   st.pictures++;
   return 1;
}

/* The view's car (the model its place is taken about) */
#define BR_VIEW_ABOUT   V32(BR_VIEW + 80)
/* the most the view's matrix is from camera.h's for its angles where the
 * game made it from them (it is 9 at most there, from the game's own
 * sines), and the most an angle or the place moves in a tick that goes
 * on from the one before */
#define BR_CAMERA_NEAR  16
#define BR_CAMERA_TURNS 0x100
#define BR_CAMERA_MOVES 0x200

/* This tick's view for camera.h, once it is known whether the tick
 * before was the one before (st.have_prev) */
static void br_keep_camera(void)
{
   struct br_set *set = &br_sets[st.cur];
   const struct br_set *was = &br_sets[st.cur ^ 1];
   u32 about = BR_VIEW_ABOUT, i;
   unsigned angle[3];
   short matrix[9];
   s32 now[BR_CAMERA_SIGNALS], on = 1;

   set->camera_on = 0;
   if (about < 0x80010000u || about >= 0x80200000u || (about & 3u))
      return;
   for (i = 0; i < 3; i++)
   {
      angle[i] = ((u32)MODEL_ANG(BR_VIEW, i) & 4095u) << 8;
      set->camera_car[i] = MODEL_POS(about, i);
   }
   br_camera_matrix(angle, matrix);
   for (i = 0; i < 9; i++)
   {
      s32 e = matrix[i] - set->view_mat[i];
      if (e > BR_CAMERA_NEAR || e < -BR_CAMERA_NEAR)
         return;
   }
   /* goes on from the tick before where that had it and nothing in it
    * leapt: the angles from where they were, the short way round */
   if (st.have_prev && was->camera_on)
      on = 2;
   for (i = 0; i < 3; i++)
   {
      s32 ang  = (s32)(angle[i] >> 8);
      s32 turn = ((ang - st.camera_ang[i] + 2048) & 4095) - 2048;
      s32 move;
      now[3 + i] = set->view_pos[i] - set->camera_car[i];
      move       = now[3 + i] - st.camera_at[3 + i];
      if (turn > BR_CAMERA_TURNS || turn < -BR_CAMERA_TURNS
            || move > BR_CAMERA_MOVES || move < -BR_CAMERA_MOVES)
         on = 1;
      now[i] = st.camera_at[i] + turn;
      st.camera_ang[i] = (s16)ang;
   }
   if (on == 1)
   {
      for (i = 0; i < 3; i++)
         now[i] = (s32)(angle[i] >> 8);
      br_camera_track_begin(&st.camera, now);
   }
   else
      br_camera_track_step(&st.camera, now);
   for (i = 0; i < BR_CAMERA_SIGNALS; i++)
   {
      st.camera_at[i] = now[i];
      set->camera[i]  = st.camera.br_camera_of[i].br_camera_est_q8;
   }
   set->camera_on = (u32)on;
}

/* ... and each car's pitch and roll (its model's angles 0 and 2) */
static void br_keep_tilt(void)
{
   struct br_set *set = &br_sets[st.cur];
   const struct br_set *was = &br_sets[st.cur ^ 1];
   u32 i, j;
   for (i = 0; i < 16; i++)
   {
      u32 model = i < set->cars
         ? *(volatile u32 *)(BR_CARS + i * BR_CAR_SIZE + 36) : 0;
      s32 now[2], on = 1;
      set->tilt_on[i]    = 0;
      set->tilt_model[i] = model;
      if (model < 0x80010000u || model >= 0x80200000u || (model & 3u))
         continue;
      if (st.have_prev && was->tilt_on[i] && was->tilt_model[i] == model)
         on = 2;
      for (j = 0; j < 2; j++)
      {
         s32 ang  = (s32)((u32)MODEL_ANG(model, 2 * j) & 4095u);
         s32 turn = ((ang - st.tilt_ang[i][j] + 2048) & 4095) - 2048;
         if (turn > BR_CAMERA_TURNS || turn < -BR_CAMERA_TURNS)
            on = 1;
         now[j] = st.tilt_at[i][j] + turn;
         st.tilt_ang[i][j] = (s16)ang;
      }
      if (on == 1)
      {
         for (j = 0; j < 2; j++)
            now[j] = st.tilt_ang[i][j];
         br_camera_tilt_begin(&st.tilt[i], now[0], now[1]);
      }
      else
         br_camera_tilt_step(&st.tilt[i], now[0], now[1]);
      for (j = 0; j < 2; j++)
      {
         st.tilt_at[i][j] = now[j];
         set->tilt[i][j]  = st.tilt[i].br_camera_of[j].br_camera_est_q8;
      }
      set->tilt_on[i] = (u32)on;
   }
}

/* From fps.S after the tick's DrawSync(0), in a free section opened with 2 */
void br_build(void)
{
   u32 rr = PICTURE_PORT, p = rr & 0xffffffu;
   u32 np = (rr >> 24) & 15u, nf = rr >> 28;
   u32 lpf, lines, buf, cur, other, disp, y, r, slot, n = 0;
   s32 left, flip_q8, next_q8, per_line_q16;

   if (st.magic != BR_FPS_MAGIC)
   {
      u32 *w = (u32 *)&st, i;
      for (i = 1; i < sizeof(st) / 4; i++)
         w[i] = 0;
      st.magic = BR_FPS_MAGIC;
   }
   if (!np || !nf)
      return;
   /* the coming flip and the next one, in presents from the start of the
    * one shown now (in 256ths), from the lines still to wait at the
    * console's lines a field */
   lpf   = (GPUSTAT & 0x100000u) ? 313 : 263;
   lines = RCNT1 & 0xffffu;
   left  = BR_WAIT_LINES - (s32)lines;
   if (left < 0)
      left = 0;
   per_line_q16 = (s32)((np << 16) / (nf * lpf));
   /* from the start of the present shown now: how far it is, to the
    * line, and the wait's lines left */
   {
      u32 ph = PHASE_PORT, gone = ph & 0xffffu, all = ph >> 16;
      flip_q8 = (all && gone < all) ? (s32)((gone << 8) / all) : 0;
   }
   flip_q8 += (left * per_line_q16) >> 8;

   /* the area the coming flip shows, drawn with the other buffer's
    * environment (the one whose area it is) */
   buf   = BUFFER & 1u;
   cur   = DRAWENV;
   other = buf ? cur + 0x5cu : cur - 0x5cu;
   disp  = DISPENV;
   y     = V16(disp + 2);

   /* this tick's state, beside the tick before's when it was the tick
    * before */
   {
      /* The tick before is the one whose flip was a tick ago: fewer
       * than two by the presents. Not by a count of the game's: the one
       * that goes up each tick is the replay's place in its record,
       * which goes up again for each button that changed in the tick
       * (USA 0x80042c5c), and in a replay does not go up at all */
      s32 gone    = (s32)(((p << 8) + (u32)flip_q8) - st.last_flip_q8);
      s32 nominal = (BR_TICK_LINES * per_line_q16) >> 8;
      st.cur ^= 1;
      br_keep_tick();
      st.have_prev = st.builds && st.rate == rr >> 24
         && gone > 0 && gone < 2 * nominal;
      br_keep_camera();
      br_keep_tilt();
   }
   /* The next flip: a tick on. A tick is the wait's lines and what the
    * race does after its wait before it resets the counter, which is
    * fewer lines the faster the processor runs, so it is measured: from
    * one coming flip to the next, in presents from present 0, and
    * averaged; from the wait's lines and what follows them by default
    * (BR_TICK_LINES) */
   {
      s32 nominal = (BR_TICK_LINES * per_line_q16) >> 8;
      u32 rate = rr >> 24, at = (p << 8) + (u32)flip_q8;
      if (st.rate != rate || !st.period_q8)
      {
         st.rate      = rate;
         st.period_q8 = nominal;
      }
      else if (st.have_prev)
      {
         s32 m = (s32)(at - st.last_flip_q8);
         if (m > nominal - (nominal >> 2) && m < nominal + (nominal >> 2))
            st.period_q8 += (m - st.period_q8) >> 3;
      }
      st.last_flip_q8 = at;
      next_q8 = flip_q8 + st.period_q8;
   }
   br_estate_keep();
   /* each present from the one after the tick before's last (the
    * coming flip's next when there was none) to the next flip: k of the
    * way from the tick before to this one. Where the flips are reckoned
    * a little off, so the presents come one after another all the same:
    * none twice, none left out. The slots are used in turn, all 16 of
    * them: a slot is used again 16 presents on at the soonest, long after
    * its present (a tick that has two slots in turn with another's could
    * draw over the one being shown, where it comes a present after) */
   r = (u32)(flip_q8 >> 8) + 1;
   if (st.have_prev)
   {
      u32 d = (st.last_present + 1u - p) & 0xffffffu;
      r = (d - 1u < 0x7fffffu) ? d : 1u;
   }
   for (; (s32)(r << 8) < next_q8 && n < 8; r++)
   {
      s32 num = (s32)(r << 8) - flip_q8;
      u32 f   = num <= 0 ? 0u : (u32)((num << 12) / (next_q8 - flip_q8));
      if (f > 4095u)
         f = 4095u;
      FREE_RESTORE();
      slot = st.next_slot++ & 15u;
      if (!br_between(slot, p + r, other, y, f))
         break;
      st.last_present = (p + r) & 0xffffffu;
      n++;
   }
   /* The tick's own picture, which the race sends after its wait, was
    * projected before the pictures above: projected again as it is, as
    * the last thing before that, so that Geometry Correction draws it
    * with its own vertices and not the ones of the pictures between */
   if (n)
   {
      FREE_RESTORE();
      GEOMETRY = 1;
      GAME(BR_RACE_BEGIN, 0, 0, 0, 0);
      GAME(BR_CLEAROTAGR, OT, OT_LEN, 0, 0);
      st.redraw   = 1;
      st.redraw_f = 4096u;
      /* Graphics Enhancements' far track is left out of it: the tick's
       * own picture is not shown while pictures between ticks are made
       * (BR_GFX_COVER), so there is none to project it for */
      V32(BR_GFX_SKIP) = 1;
      br_draw_tick(0);
      V32(BR_GFX_SKIP) = 0;
      st.redraw   = 0;
   }
   FREE_RESTORE();
   /* pictures made for the presents up to the next flip: the tick's own
    * picture is not shown (Graphics Enhancements leaves its far track
    * out of it) */
   if (n)
      V32(BR_GFX_COVER) = st.builds + 1u;
   br_estate_put();
   st.builds++;
}
