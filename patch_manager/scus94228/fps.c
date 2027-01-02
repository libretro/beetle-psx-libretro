#ifndef SPYRO_DRAW
#include "regions.h"
#endif

/* Spyro and Spyro 2, world pictures between two updates. */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;
#define WORD(a) (*(volatile u32 *)(a))
#define PICTURE WORD(0x1f802064)
#define FREE WORD(0x1f802068)
#define GEOMETRY WORD(0x1f80206c)
#define ENV WORD(SPYRO_ENV)
#define TICK WORD(SPYRO_TICK)
#define LEVEL WORD(SPYRO_LEVEL)
#define BUDGET WORD(0x80811ff8)

/* The first four words are also used by the entry stubs in fps.S.
 * Patch Manager clears the state on installation, including on a
 * fresh enable. A loaded game's patch memory carries its own history. */
struct batch { u32 first, count; };
struct fps_state {
   u32 pictures, extra, saved_sp, valid; /* 0 empty, 1 gameplay, 2 dialogue */
   u32 tick, level;
   struct batch pending, showing;
};
extern volatile struct fps_state spyro_fps_state;
#define state spyro_fps_state
extern void draw(void), put_draw_env(u32), draw_table(u32), draw_sync(u32);
extern u32 join_table(u32);

/* Keep positions in world coordinates. The game's draw builds its
 * projection, visibility lists and skinning from these inputs. */
struct position { s32 v[3]; };
struct animation { u8 clip[2], frame[2], weight; };
struct pose {
   struct position pos;
   u8 rotation[3];
   struct animation anim;
   u32 model;
};

struct history {
   struct position camera[2], player;
   u16 angle[3];
   u8 rotation[3][3];
   struct animation anim[3];
   u32 list, count;
   struct pose object[768];
};

static struct history previous;
#define CAMERA ((struct position *)SPYRO_CAMERA_POS)
#define ANGLE ((u16 *)SPYRO_ANGLE)
#define PLAYER ((struct position *)SPYRO_PLAYER)
#define SPYRO ((u8 *)PLAYER)
#define OBJECTS WORD(SPYRO_OBJECTS)

static int near(const struct position *a, const struct position *b)
{
   u32 i;
   for (i = 0; i < 3; i++)
      if ((u32)a->v[i] - (u32)b->v[i] + 4096u > 8192u)
         return 0;
   return 1;
}

static s32 blend(s32 a, s32 b, s32 f)
{
   s32 delta = (s32)((u32)b - (u32)a);
   return (s32)((u32)a + (u32)((delta * f + 2) >> 2));
}

static void move(struct position *to, const struct position *from, s32 f)
{
   u32 i;
   for (i = 0; i < 3; i++)
      to->v[i] = blend(from->v[i], to->v[i], f);
}

/* f is in quarters, with zero reserved for saving the current pose.
 * The camera uses 4096 steps per turn, models use 256. */
static s32 turn(s32 a, s32 b, s32 range)
{
   return ((b - a + range / 2) & (range - 1)) - range / 2;
}

static void rotate(u8 *to, const u8 *from, s32 f)
{
   u32 i;
   for (i = 0; i < 3; i++)
      to[i] = from[i] + blend(0, turn(from[i], to[i], 256), f);
}

/* Spyro advances in sixteenths (0x8003d21c), level objects in
 * sixty-fourths (0x80052314). Only cross a segment boundary when the
 * clips share a frame, including when an animation loops. */
static void animate(u8 *clip, u8 *frame, u8 *weight,
      const struct animation *old, s32 f, s32 steps)
{
   s32 w;
#ifdef SPYRO_ANIM_TABLE
   /* Ripto's Rage stores a curve and a step in each byte. Decode
    * both endpoints and use its uniform curve for the extra draw. */
   const u8 *table = (const u8 *)SPYRO_ANIM_TABLE;
   struct animation start = *old;
   u8 *index = weight;
   u8 value = table[*weight];
   start.weight = table[start.weight];
   old = &start;
   weight = &value;
   steps = 256;
#endif
   if (old->weight >= steps || *weight >= steps)
      return;
   if (old->clip[0] == clip[0] && old->frame[0] == frame[0] &&
         old->clip[1] == clip[1] && old->frame[1] == frame[1])
      *weight = blend(old->weight, *weight, f);
   else if (old->clip[1] == clip[0] && old->frame[1] == frame[0])
   {
      w = blend(old->weight, *weight + steps, f);
      if (w < steps)
      {
         clip[0] = old->clip[0];
         clip[1] = old->clip[1];
         frame[0] = old->frame[0];
         frame[1] = old->frame[1];
      }
      *weight = w & (steps - 1);
   }
#ifdef SPYRO_ANIM_TABLE
   else
      return;
   /* Do not quantize a stationary pose on a moving model. */
   if (value != table[*index])
      *index = (value + 8 < 256) ? (value + 8) >> 4 : 15;
#endif
}

static void remember(struct animation *a, const u8 *clip,
      const u8 *frame, u8 weight)
{
   a->clip[0] = clip[0];
   a->clip[1] = clip[1];
   a->frame[0] = frame[0];
   a->frame[1] = frame[1];
   a->weight = weight;
}

/* The object list at SPYRO_OBJECTS is walked in 0x58-byte records by
 * 0x800521c0. A negative state is inactive, 0xff ends the list. */
static void objects(s32 f)
{
   u32 i, list = OBJECTS;
   u32 count = sizeof(previous.object) / sizeof(previous.object[0]);
   if (f)
   {
      if (list != previous.list)
         return;
      if (previous.count < count)
         count = previous.count;
   }
   if (!f)
      previous.count = 0;
   if (list < 0x80010000u || list >= 0x80200000u || (list & 3))
      return;
   for (i = 0; i < count && list <= 0x80200000u - 0x58; i++, list += 0x58)
   {
      struct pose *old = &previous.object[i];
      u8 *obj = (u8 *)list;
      struct position *pos = (struct position *)(obj + 12);
      u32 model = *(u16 *)(obj + 0x36);
      if (obj[0x48] == 0xff)
         break;
      /* Most objects are stationary. Skip the writes and matching
       * restores only if the animation is unchanged too. */
      if (obj[0x48] < 128 && old->model == model &&
          old->pos.v[0] == pos->v[0] && old->pos.v[1] == pos->v[1] &&
          old->pos.v[2] == pos->v[2] &&
          old->rotation[0] == obj[0x44] && old->rotation[1] == obj[0x45] &&
          old->rotation[2] == obj[0x46] &&
          old->anim.clip[0] == obj[0x3c] && old->anim.clip[1] == obj[0x3d] &&
          old->anim.frame[0] == obj[0x3e] && old->anim.frame[1] == obj[0x3f] &&
          old->anim.weight == obj[0x40])
         continue;
      if (!f)
      {
         old->model = obj[0x48] < 128 ? model : ~0u;
         old->pos = *pos;
         old->rotation[0] = obj[0x44];
         old->rotation[1] = obj[0x45];
         old->rotation[2] = obj[0x46];
         remember(&old->anim, obj + 0x3c, obj + 0x3e, obj[0x40]);
      }
      else if (obj[0x48] < 128 && model == old->model && near(&old->pos, pos))
      {
         move(pos, &old->pos, f);
         rotate(obj + 0x44, old->rotation, f);
         animate(obj + 0x3c, obj + 0x3e, obj + 0x40, &old->anim, f, 64);
      }
   }
   if (!f)
   {
      previous.list = OBJECTS;
      previous.count = i;
   }
}

static int continuous(void)
{
   u32 i;
   if (!near(PLAYER, &previous.player) || !near(CAMERA, previous.camera))
      return 0;
   for (i = 0; i < 3; i++)
   {
      s32 d = turn(previous.angle[i], ANGLE[i], 4096);
      if (d > 512 || d < -512)
         return 0;
   }
   return 1;
}

static void pose(s32 f)
{
   u32 i;
   if (!f)
   {
      previous.player = *PLAYER;
      previous.camera[0] = CAMERA[0];
      previous.camera[1] = CAMERA[1];
   }
   else
   {
#ifdef RIPTO_SHADOW
      /* The ground probe has already run for this tick. Follow
       * Spyro in the horizontal plane, retaining its floor height. */
      struct position *shadow = (struct position *)RIPTO_SHADOW;
      if (shadow->v[0] == PLAYER->v[0] && shadow->v[1] == PLAYER->v[1])
         for (i = 0; i < 2; i++)
            shadow->v[i] = blend(previous.player.v[i], PLAYER->v[i], f);
#endif
      move(PLAYER, &previous.player, f);
      move(CAMERA, previous.camera, f);
      if (near(CAMERA + 1, previous.camera + 1))
         move(CAMERA + 1, previous.camera + 1, f);
   }
   for (i = 0; i < 3; i++)
   {
      u8 *rot = SPYRO + 12 + 4 * i;
#ifdef SPYRO_ANIM_TABLE
      /* Two animation words in the sequel, one per body part. */
      u8 *clip = SPYRO + 20 + 4 * i;
      u8 *frame = clip + 2;
      u8 *weight = SPYRO + 28 + i;
      if (i == 2)
      {
         s32 a = previous.angle[i];
         if (f)
            ANGLE[i] = (a + blend(0, turn(a, ANGLE[i], 4096), f)) & 4095;
         else
            previous.angle[i] = ANGLE[i];
         break;
      }
#else
      u8 *clip = SPYRO + 24 + 2 * i;
      u8 *frame = SPYRO + 30 + 2 * i;
      u8 *weight = SPYRO + 36 + i;
#endif
      if (!f)
      {
         previous.angle[i] = ANGLE[i];
         previous.rotation[i][0] = rot[0];
         previous.rotation[i][1] = rot[1];
         previous.rotation[i][2] = rot[2];
         remember(&previous.anim[i], clip, frame, *weight);
      }
      else
      {
         s32 a = previous.angle[i];
         ANGLE[i] = (a + blend(0, turn(a, ANGLE[i], 4096), f)) & 4095;
         rotate(rot, previous.rotation[i], f);
         animate(clip, frame, weight, &previous.anim[i], f, 16);
      }
   }
   objects(f);
}

/* PATCH_MANAGER_PICTURE_PORT. Use opposite sets on successive ticks:
 * the display can still be showing the last picture of the other set. */
enum { SAVE = 1, SHOW, DROP };
#define MASK 0xffffffu

static int picture(u32 op, u32 slot, u32 y, u32 present)
{
   volatile u32 request[4];
   request[0] = op | (slot << 8);
   request[1] = y << 16;
   request[2] = 512 | (SPYRO_HEIGHT << 16);
   request[3] = present;
   PICTURE = (u32)request;
   return request[3] == 1;
}

static void drop(u32 first, u32 count)
{
   u32 i;
   for (i = 0; i < count && first + i < 8; i++)
      picture(DROP, first + i, 0, 0);
}

/* Spyro may take more than two fields to finish a tick. Only the
 * display flip tells us when the previous tick's picture starts.
 * Hold the last intermediate picture until the next flip if late. */
u32 spyro_schedule(u32 display)
{
   u32 now = PICTURE;
   u32 i, n = state.pending.count, first = state.pending.first;
   drop(state.showing.first, state.showing.count);
   state.showing.count = 0;
   state.pending.count = 0;
   if (!n)
      return display;

   if ((n == 1 || n == 3) && n + 1 == state.pictures)
   {
      for (i = 0; i < n; i++)
      {
         u32 at = (now + i + 1) & MASK;
         if (i + 1 == n)
            at |= 4u << 24;
         if (!picture(SHOW, first + i, 0, at))
            break;
      }
      if (i == n)
      {
         state.showing.first = first;
         state.showing.count = n;
         return display;
      }
   }
   drop(first, n);
   return display;
}

static int between(u32 slot, u32 y, u32 f, u32 when)
{
   pose(f);
   GEOMETRY = 1;
   state.extra = 1;
   draw();
   state.extra = 0;
#ifdef SPYRO_SKIP_DRAW
   /* A transition can cancel a draw before the buffers swap. */
   if (WORD(SPYRO_SKIP_DRAW) || !picture(SAVE, slot, y, 0))
#else
   if (WORD(SPYRO_OVERFLOW) || !picture(SAVE, slot, y, 0))
#endif
      return 0;
   put_draw_env(ENV);
   draw_table(join_table(SPYRO_BUCKET_COUNT));
   draw_sync(0);
   return picture(SHOW, slot, y, when);
}

void spyro_between(void)
{
   u32 env = ENV;
   u32 count = state.pictures;
   int drawing = env == SPYRO_FIRST_ENV ||
         env == SPYRO_FIRST_ENV + SPYRO_ENV_STRIDE;
   u32 mode = WORD(SPYRO_MODE);
   u32 source = !mode;
   u32 tick = TICK;
   int next = tick == state.tick + 1;
#ifdef RIPTO_DIALOG_MODE
   /* Conversations stop the gameplay counter, but still exchange
    * draw buffers on every update. Use that phase for both timing
    * and slot selection. Reseed the pose when the clock changes. */
   if (mode == RIPTO_DIALOG_MODE)
   {
      source = drawing ? 2 : 0;
      tick = env == SPYRO_FIRST_ENV;
      next = tick != state.tick;
   }
   if (!source || source != state.valid)
#else
   /* Gameplay can hand a live scene to the fairy or a rescued
    * dragon. Their clocks can stop while the buffers keep flipping.
    * Keep the last pose across that handoff, subject to continuous(). */
   if (mode == SPYRO_FAIRY_MODE || mode == SPYRO_RESCUE_MODE)
      source = drawing ? 2 : 0;
   if (state.valid == 2)
      next = (env == SPYRO_FIRST_ENV) != state.tick;
   if (source == 2)
      tick = env == SPYRO_FIRST_ENV;
   if (!source || !state.valid)
#endif
   {
      /* A menu can take several fields to draw. Let the display flip
       * retire the last gameplay batch, even on this transition. */
      if (!state.valid && !state.showing.count)
         drop(0, 8);
      else
         drop(state.pending.first, state.pending.count);
      state.pending.count = 0;
      state.valid = 0;
      if (!source)
         return;
   }

   if (state.valid && next && state.level == LEVEL &&
       (count == 2 || count == 4) && drawing && continuous())
   {
      /* draw() selects the other buffer. Finish capturing each picture
       * before the game starts writing its own packets to that buffer.
       * SHOW closes the capture. Park it beyond the coming flip until
       * spyro_schedule can assign it a precise presentation time. */
      u32 when = (PICTURE + 16) & MASK;
      u32 y = env == SPYRO_FIRST_ENV ? SPYRO_SECOND_Y : 0;
      u32 budget = BUDGET;
#ifdef SPYRO_RESCUE_MODE
      u32 first = env == SPYRO_FIRST_ENV ? 4 : 0;
#else
      u32 first = (tick & 1) * 4;
#endif
      u32 i;
      /* Only the game routines need a saved section. The patch code
       * itself takes no game time and keeps its history in patch RAM. */
      FREE = 2;
      __asm__ volatile ("" ::: "memory");
      for (i = 1; i < count; i++)
      {
         int ok = between(first + i - 1, y, count == 2 ? 2 : i, when);
         /* Closing the section restores the game too. Leave it open
          * only between successive pictures of the same tick. */
         FREE = ok && i + 1 < count ? 3 : 0;
         __asm__ volatile ("" ::: "memory");
         if (!ok)
         {
            drop(first, i);
            break;
         }
      }
      if (i == count)
      {
         state.pending.first = first;
         state.pending.count = count - 1;
      }
      BUDGET = budget;
      GEOMETRY = 1;
   }
   pose(0);
   state.tick = tick;
   state.level = LEVEL;
   state.valid = source;
}
