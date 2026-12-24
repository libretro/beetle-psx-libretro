/* Final Fantasy VII (SCUS-94163): the field's Real FPS type, the logic
 * ticking the console's fields: at 60 (the console's own and 59.83) the
 * setting's rate, at twice that with a picture of ff_build.c's between
 * each two ticks, and at half as much again with one every two thirds of
 * a tick (the pad the game reads is a field's).
 *
 * The game's tick is two fields. A group of RL_DEN ticks of one field
 * each takes the place of one: the first runs as the game's tick does
 * (scripts, the actors' movement and animation, everything); the others
 * run the pad's reading and the movement pass again from the actors as the
 * first left them for the pass, and skip the rest (ff_fps.S gates the
 * calls). The camera runs on each, a tick behind the actors as in the
 * game. What a Real tick shows of an actor's place is that of the group's
 * start and the pass's result for the pad as it is at that tick, in
 * proportion to the ticks done: the last of the group shows the result
 * whole, which with the pad held is the game's own tick, word for word.
 *
 * A group starts only with the field in a state this is checked for (a
 * scene with a window, a fade, the menu, a movie or a scene change is not),
 * decided at the wait that ends the tick before it, never inside a tick;
 * the others are the game's own tick (the wait's VSync(2)), and ff[RL_FELL]
 * counts why. ff[] (ff_fps.ld) holds the state; ff_fps.S the entries. */
#include "ff_addr.h"
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

extern u32 ff[];

#define RL_PHASE  1    /* the tick of the group the next tick is */
#define RL_DEN    2    /* the ticks of the group, 1 for the game's own */
#define RL_SUB    3    /* 1: the next tick is not the first of its group */
#define RL_ACTIVE 4    /* the next tick is one of a group */
#define RL_NACT   5    /* the actors the group's start kept */
#define RL_STAMP  10   /* the field of the last wait */
#define RL_FADE0  11   /* the fade at the last wait */
#define RL_CUT    12   /* the group was ended at its first tick */
#define RL_GROUPS 13   /* groups made, and ticks the game's own */
#define RL_FELL   14
#define RL_WHY    15   /* the last reason a group was not made */

#ifndef FF_RL_TICKS
#define FF_RL_TICKS 2
#endif
#define RL_TICKS FF_RL_TICKS   /* ticks of a group */

#define MODULE   (*(volatile u8 *)FA_MODULE)
#define CBMODE   (*(volatile u8 *)FA_CBMODE)
#define MOVIE    (*(volatile u16 *)FA_MOVIE)
#define MENU     (*(volatile u16 *)FA_MENU_ON)
#define ACTORS   (*(volatile s16 *)FA_ACTORS)
#define FADE_A   (*(volatile s16 *)(FA_FADE + 2))
#define WINDOW(i) (*(volatile u16 *)(FA_WINDOW + (u32)(i) * 0x30u))
/* the field's windows: four records, the state the first word */
#define RL_WINDOWS 4
#define ENT_BASE FA_ENT_BASE
#define ENT_SIZE 0x84u
#define RL_MAX   32
#define KEEP     ((volatile u32 *)0x80808000u)   /* the group's start */
/* what the drawing steps besides the actors' records: the index of the
 * blink timers' table (0x801144d8) */
#define BLINK    (*(volatile u32 *)FA_BLINK)
#define KEEP_BLINK (*(volatile u32 *)0x80809100u)
/* and the effects the scripts put on models (a blink, a glow, a fade): a
 * mode for each of 16 models, the light, then 0x3c bytes for each, all
 * stepped as the model is drawn */
#define EFFECTS  ((volatile u32 *)FA_EFFECTS)
#define EFFECT_WORDS (0x400u / 4u)
#define KEEP_EFFECTS ((volatile u32 *)0x80809200u)
/* the group they were kept in, never 0: a state saved by a core that did
 * not keep them has none to put back */
#define KEEP_MARK (*(volatile u32 *)0x80809600u)
/* what the pad's reading steps once a tick: how long a direction has been
 * held (the walk's ramp to a run) */
#define HELD     (*(volatile u32 *)FA_HELD)
#define KEEP_HELD (*(volatile u32 *)0x80809104u)
/* what the logic asks the main loop with, a battle or another scene (a
 * line the pass has an actor cross writes it): two words before the
 * actors' count, read by the next tick */
#define ASK(k)   (((volatile u32 *)(FA_ACTORS - 0x28u))[k])
#define KEEP_ASK ((volatile u32 *)0x80809108u)
/* the camera: the scripts' pan (1 while it goes, a step a tick), the
 * camera's height easing (1 or 2 while it does, a step a tick), and the
 * speeds the layers go by on their own, added to four counts of the
 * scene's record (its address at FA_SCROLL - 0x384), all at the same
 * distances on every release */
#define PAN      (*(volatile u8 *)(FA_ACTORS - 9u))
#define EASE     (*(volatile u8 *)(FA_ACTORS - 0x14u))
#define DRIFT(k) (((volatile s16 *)(FA_ACTORS + 0x7eu))[k])
#define SCENE    (*(volatile u32 *)(FA_SCROLL - 0x384u))
#define DRIFTED(k) (((volatile u16 *)(SCENE + 0x20u))[k])
#define KEEP_DRIFT ((volatile s16 *)0x80809110u)
#define KEEP_EASE (*(volatile u32 *)0x80809118u)
#define RL_FRAME 0x62u       /* in an actor's record: its animation's frame */
#define RL_FRAME_MAX 0x40    /* the most a tick steps it */
#define RL_TURN  0x38u       /* the way it faces, a byte */
#define RL_ANIM  0x5eu       /* the animation, a byte */
/* the frames the pass of a group's first tick left, the group's end */
#define KEEP_FRAME ((volatile u16 *)0x80809700u)
/* where a script has its model drawn off its place, three halfwords */
#define RL_OFF(k) (0x40u + (u32)(k) * 6u)
/* each actor's pose as the last tick was drawn (its frame, animation and
 * turn, then the offsets), and how many, plus 1 */
#define DRAWN(i) ((volatile u32 *)(0x80809740u + (u32)(i) * 12u))
#define DRAWN_N (*(volatile u32 *)0x808098c0u)
#define RL_DROP0 FA_DROPS   /* the rain's 64 drops, 0x18 each, +0x16 is 1 */
#define RL_DROPS 64u
#define RL_DROP_SIZE 0x18u
#define RL_DROP_ON 0x16u
#define CUT_POS  (64 << 12)                      /* an actor's place moved
                                                  * further: a cut */

static void rl_copy(volatile u32 *to, const volatile u32 *from, u32 words)
{
   u32 i;
   for (i = 0; i < words; i++)
      to[i] = from[i];
}

/* Why the field is not one a group is made in, 0 for one that is */
static u32 rl_why(void)
{
   u32 i;
   if (MODULE != 1)
      return 1;
   if (MOVIE)
      return 2;
   if (CBMODE)
      return 3;
   if (MENU)
      return 4;
   for (i = 0; i < RL_WINDOWS; i++)
      if (WINDOW(i))
         return 5;
   if ((u32)(u16)FADE_A != ff[RL_FADE0])
      return 6;
   if (ACTORS < 1 || ACTORS > RL_MAX)
      return 7;
   /* the rain's drops are stepped by the drawing, which a Real tick would
    * do again: any drop on, the game's own ticks (not seen outside the
    * one rain state, with its menu open) */
   for (i = 0; i < RL_DROPS; i++)
      if (*(volatile u16 *)(RL_DROP0 + i * RL_DROP_SIZE + RL_DROP_ON) == 1)
         return 8;
   /* the camera panned or eased by a script: a step a tick, with the
    * pictures between */
   if (PAN == 1 || EASE == 1 || EASE == 2)
      return 9;
   return 0;
}

/* At the wait that ends a tick (ff_fps.S, in place of its VSync): the
 * vertical blanks it waits for, and the state of the tick that follows.
 * arg is the game's own */
#ifndef FF_RL_BASE
#define FF_RL_BASE 0x80070000
#endif
#ifdef FF_RL_PROBE
/* the test's: at the wait that ends a group, the actors' records and the
 * game's variables, 32 groups' worth (tools: lockstep per group) */
#define PROBE_AT   (*(volatile u32 *)0x80840000u)
#define PROBE_SLOT(k) ((volatile u32 *)(0x80841000u + (u32)(k) * 0x4000u))
static void rl_probe(void)
{
   u32 k = PROBE_AT++, pg, i;
   volatile u32 *to = PROBE_SLOT(k & 31);
   to[0] = k;
   to[1] = (*(volatile u32 *)FA_VCOUNT);
   rl_copy(to + 4, (const volatile u32 *)ENT_BASE, 32 * ENT_SIZE / 4);
   /* and a hash of each 1 KiB of 0x80070000 .. 0x80116000 */
   for (pg = 0; pg < 680; pg++)
   {
      const volatile u32 *at = (const volatile u32 *)((u32)FF_RL_BASE + pg * 0x400u);
      u32 h = 2166136261u;
      for (i = 0; i < 256; i++)
         h = (h ^ at[i]) * 16777619u;
      to[4 + 32 * 33 + pg] = h;
   }
}
#endif

/* For the pictures between (ff_build.c), at a tick's logic end. Whether
 * the wait that ends this tick is a field: a tick of a group, and not one
 * that ended it early */
#define VCOUNT   (*(volatile s32 *)FA_VCOUNT)
#define RL_FRESH 8
static u32 rl_on(void)
{
   return (u32)(VCOUNT - (s32)ff[RL_STAMP]) <= RL_FRESH;
}

u32 rl_tick_mine(void)
{
   return rl_on() && ff[RL_ACTIVE] && !ff[RL_CUT];
}

/* Whether the tick after this one will be a group's, a field long: what
 * the wait will find, as far as it can be told here */
u32 rl_next_mine(void)
{
   if (!rl_on())
      return 0;
   if (ff[RL_ACTIVE] && !ff[RL_CUT] && ff[RL_PHASE] + 1 < ff[RL_DEN])
      return 1;
   return rl_why() == 0;
}

/* Whether the tick is a group's first: half of the game's own, after a
 * tick that was drawn */
u32 rl_half(void)
{
   return rl_tick_mine() && !ff[RL_PHASE] && DRAWN_N == ff[RL_NACT] + 1u;
}

/* The poses this tick is drawn with */
void rl_drawn(void)
{
   u32 i, n = (u32)ACTORS;
   if (n > RL_MAX)
      n = 0;
   DRAWN_N = n + 1u;
   for (i = 0; i < n; i++)
   {
      u32 at = ENT_BASE + i * ENT_SIZE;
      volatile u32 *d = DRAWN(i);
      d[0] = *(volatile u16 *)(at + RL_FRAME)
         | (u32)*(volatile u8 *)(at + RL_ANIM) << 16
         | (u32)*(volatile u8 *)(at + RL_TURN) << 24;
      d[1] = *(volatile u16 *)(at + RL_OFF(0))
         | (u32)*(volatile u16 *)(at + RL_OFF(1)) << 16;
      d[2] = *(volatile u16 *)(at + RL_OFF(2));
   }
}

/* For the builder's drawing of such a tick: the actors' poses (animation,
 * its frame, the way they face, the offsets) as the tick before was
 * drawn, or those of the group's end. The game draws whole keys of an animation, so the half
 * step rl_post leaves in a frame shows as none */
void rl_pose(u32 end)
{
   u32 i, n = ff[RL_NACT];
   for (i = 0; i < n; i++)
   {
      u32 at = ENT_BASE + i * ENT_SIZE, was;
      const volatile u32 *d = DRAWN(i);
      if (end)
      {
         *(volatile u16 *)(at + RL_FRAME) = KEEP_FRAME[i];
         continue;
      }
      was = d[0];
      *(volatile u16 *)(at + RL_FRAME) = (u16)was;
      *(volatile u8 *)(at + RL_ANIM)   = (u8)(was >> 16);
      *(volatile u8 *)(at + RL_TURN)   = (u8)(was >> 24);
      *(volatile u16 *)(at + RL_OFF(0)) = (u16)d[1];
      *(volatile u16 *)(at + RL_OFF(1)) = (u16)(d[1] >> 16);
      *(volatile u16 *)(at + RL_OFF(2)) = (u16)d[2];
   }
}

u32 rl_wait(u32 arg)
{
   u32 mine = ff[RL_ACTIVE], why;
   ff[RL_STAMP] = (u32)VCOUNT;
#ifdef FF_RL_REF
   /* the test's reference: the game's own ticks, probed at each wait */
   rl_probe();
   return arg;
#endif
#ifdef FF_RL_PROBE
   if (mine && ff[RL_PHASE] + 1 >= ff[RL_DEN])
      rl_probe();
#endif
   /* the tick that ends is one of a group: one field (VSync(0) waits for
    * the next vertical blank, VSync(1) does not wait) */
   if (mine && ff[RL_PHASE] + 1 < ff[RL_DEN])
   {
      ff[RL_PHASE]++;
      ff[RL_SUB] = 1;
      return 0;
   }
   /* a group ended at its first tick was the game's own tick: its wait
    * too */
   if (ff[RL_CUT])
   {
      ff[RL_CUT] = 0;
      mine       = 0;
   }
   why = rl_why();
   ff[RL_FADE0] = (u32)(u16)FADE_A;
   ff[RL_PHASE] = 0;
   ff[RL_SUB]   = 0;
   if (!why)
   {
      ff[RL_DEN]    = RL_TICKS;
      ff[RL_ACTIVE] = 1;
      ff[RL_GROUPS]++;
      return mine ? 0 : arg;
   }
   ff[RL_DEN]    = 1;
   ff[RL_ACTIVE] = 0;
   ff[RL_FELL]++;
   ff[RL_WHY]    = why;
   return mine ? 0 : arg;
}

/* Before the movement pass of a group's first tick: the actors as the pass
 * finds them */
void rl_pre(void)
{
   u32 n = (u32)ACTORS;
   if (ff[RL_PHASE])
      return;
   if (n > RL_MAX)
      n = RL_MAX;
   ff[RL_NACT] = n;
   rl_copy(KEEP, (const volatile u32 *)ENT_BASE, n * ENT_SIZE / 4);
   KEEP_BLINK = BLINK;
   KEEP_HELD = HELD;
   KEEP_ASK[0] = ASK(0);
   KEEP_ASK[1] = ASK(1);
}

/* Before the pad's reading of a tick that is not a group's first: what it
 * steps as the first tick's pass found it. The actors stay where they are
 * shown for the camera, next */
void rl_restore(void)
{
   BLINK = KEEP_BLINK;
   HELD = KEEP_HELD;
}

/* Tick `phase`'s part of a layer's own speed: half and what is left */
static s32 rl_part(s32 speed, u32 phase)
{
   return phase ? speed - (speed >> 1) : speed >> 1;
}

/* Before the camera of a group's tick. It writes the layers' scroll to the
 * frame the tick draws, one of two in turn, so it runs on each: the
 * layers' own speeds in parts that make up the game's step, the easing
 * only on the first */
void rl_cam_pre(void)
{
   u32 k;
   for (k = 0; k < 4; k++)
   {
      KEEP_DRIFT[k] = DRIFT(k);
      DRIFT(k)      = (s16)rl_part(KEEP_DRIFT[k], ff[RL_PHASE]);
   }
   KEEP_EASE = EASE;
   if (ff[RL_PHASE])
      EASE = 0;
}

/* After it: and on a tick that is not the first the actors as the first
 * tick's pass found them, for this one's */
void rl_cam_post(void)
{
   u32 k;
   for (k = 0; k < 4; k++)
      DRIFT(k) = KEEP_DRIFT[k];
   if (!ff[RL_PHASE])
      return;
   EASE = (u8)KEEP_EASE;
   rl_copy((volatile u32 *)ENT_BASE, KEEP, ff[RL_NACT] * ENT_SIZE / 4);
}

/* After the pass: the actors' places in proportion to the ticks done */
void rl_post(void)
{
   u32 i, k, n = ff[RL_NACT], done = ff[RL_PHASE] + 1, den = ff[RL_DEN];
   if (done >= den)
   {
      /* the drawing of this tick steps the effects from where the first
       * tick's did, which with the actors' own marks (their records) is
       * the game's one step a group */
      if (KEEP_MARK == ff[RL_GROUPS] + 1u)
         rl_copy(EFFECTS, KEEP_EFFECTS, EFFECT_WORDS);
      return;
   }
   /* the tick's logic or its pass has asked for a battle or another
    * scene: the next tick answers it and does not move the actors again,
    * so the pass's result stays whole and the group ends here, the
    * game's own tick */
   if (CBMODE || ASK(0) != KEEP_ASK[0] || ASK(1) != KEEP_ASK[1])
   {
      ff[RL_DEN] = done;
      ff[RL_CUT] = 1;
      /* what is left of the layers' step (the next one brings the count
       * back into its range) */
      for (k = 0; k < 4; k++)
         DRIFTED(k) = (u16)(DRIFTED(k) + rl_part(DRIFT(k), 1u));
      return;
   }
   rl_copy(KEEP_EFFECTS, EFFECTS, EFFECT_WORDS);
   KEEP_MARK = ff[RL_GROUPS] + 1u;
   for (i = 0; i < n; i++)
   {
      volatile s32 *at = (volatile s32 *)(ENT_BASE + i * ENT_SIZE + 12u);
      const volatile s32 *was = (const volatile s32 *)((u32)KEEP
            + i * ENT_SIZE + 12u);
      volatile u16 *fr = (volatile u16 *)(ENT_BASE + i * ENT_SIZE + RL_FRAME);
      u16 fr0 = *(const volatile u16 *)((u32)KEEP + i * ENT_SIZE + RL_FRAME);
      s32 fd = (s32)(s16)(*fr - fr0);
      s32 d[3];
      int cut = 0;
      KEEP_FRAME[i] = *fr;
      /* the animation's frame (sixteenths of one) goes on in proportion
       * too: a step of the game's own, not a jump to another animation */
      if (fd > 0 && fd <= RL_FRAME_MAX)
         *fr = (u16)(fr0 + fd * (s32)done / (s32)den);
      for (k = 0; k < 3; k++)
      {
         d[k] = at[k] - was[k];
         if (d[k] > CUT_POS || d[k] < -CUT_POS)
            cut = 1;
      }
      if (cut)
         continue;
      for (k = 0; k < 3; k++)
         at[k] = was[k] + d[k] * (s32)done / (s32)den;
   }
}
