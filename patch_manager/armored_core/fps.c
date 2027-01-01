/* Armored Core (USA), FPS Unlock. This runs on the emulated processor.
 * Each FDAT overlay has its own view builder and double buffers. Only
 * the normal battle loop calls us, with the tick's camera(s) ready. */
#include "addresses.h"

typedef unsigned int u32;
typedef signed short s16;
typedef unsigned short u16;

#define BYTE(a)       (*(volatile unsigned char *)(a))
#define WORD(a)       (*(volatile u32 *)(a))
#define HALF(a)       (*(volatile u16 *)(a))
#define PICTURE       WORD(0x1f802064u)
#define FREE          WORD(0x1f802068u)
#define GEOMETRY      WORD(0x1f80206cu)
#define PHASE         WORD(0x1f802074u)
#define RCNT1         HALF(0x1f801110u)
#define GP0           WORD(0x1f801810u)
#define GP1           WORD(0x1f801814u)
#define WIDE_PENDING  WORD(AC_WIDE_STATE + 8)
#define PRESENT_MASK  0xffffffu
#define WAIT_LINES    715
#define TICK_LINES    720
#define SAVE          1
#define SHOW          2
#define DROP          3
#define SPLIT         2

struct battle
{
   u32 view, tick, frame, actors, count, shots, timer, draw_env, disp_env;
};

/* Scenario, link and split-screen respectively. The counter recorded
 * after submitting the last table is three words before the tick. */
static const struct battle battles[] = {
   {0x80062bd8, 0x801ac81c, 0x801a5f1c, 0x801a26b8, 16, 0x801aeb3c, 0x8019f52c, 4, 0x60},
   {0x80062020, 0x801a3da4, 0x8019d954, 0x8019b550,  2, 0x801a60c4, 0x8019b494, 4, 0x60},
   {0x80061ad4, 0x801b4114, 0x801adcc4, 0x801ab748,  2, 0x801b645c, 0x801ab68c, 8, 0x11c}
};

struct vector
{
   s16 xyz[3], pad;
};

struct camera
{
   struct vector eye, target;
};

struct actor
{
   u32 object, model;
   struct vector position, angles;
};

#define MAX_JOINTS 64

struct transform
{
   s16 pos[3], rot[3];
};

struct pose
{
   u32 joints, count;
   struct transform bone[MAX_JOINTS];
};

struct shot
{
   u32 owner, model;
   u16 kind, life;
   struct vector head;
   s16 extra[3];
};

struct history
{
   u32 setting, mode, rate, tick, last, slot, scheduled;
   struct camera camera[2];
   struct actor actor[16];
   s16 shadow[16];
   u32 energy[16], timer;
   int f;
   struct pose pose[16];
   struct shot shot[256];
};

extern volatile u32 ac_resume;
typedef char history_fits[sizeof(struct history) <= 0x7000 ? 1 : -1];
extern struct history ac_state;
#define st ac_state
extern int ac_render(struct camera *, struct camera *, u32);

static u32 picture(u32 op, u32 slot, u32 y, u32 present)
{
   volatile u32 request[4];
   request[0] = op | (slot << 8);
   request[1] = y << 16;
   request[2] = 320 | (240 << 16);
   request[3] = present;
   PICTURE = (u32)request;
   return request[3];
}

/* The free section restores RAM and GTE state. Restore the GPU drawing
 * environment separately after the last temporary ordering table. */
static void keep_env(u32 *env)
{
   u32 status = GP1, i;
   env[0] = 0xe1000000u | (status & 0x7ffu) | ((status >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      env[i - 1] = (0xe0000000u + (i << 24))
         | (GP0 & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   env[5] = 0xe6000000u | ((status >> 11) & 3u);
}

static int continuous(const s16 *a, const s16 *b)
{
   u32 i;
   for (i = 0; i < 3; i++)
   {
      int d = b[i] - a[i];
      if (d < -8192 || d > 8192)
         return 0;
   }
   return 1;
}

static s16 between(s16 a, s16 b, int f)
{
   return a + (((b - a) * f + 2048) >> 12);
}

static void camera(struct camera *out, const struct camera *a,
      const struct camera *b, int f)
{
   u32 i;
   *out = *b;
   for (i = 0; i < 3; i++)
   {
      out->eye.xyz[i] = between(a->eye.xyz[i], b->eye.xyz[i], f);
      out->target.xyz[i] = between(a->target.xyz[i], b->target.xyz[i], f);
   }
}

static int angle_between(int a, int b, int f)
{
   int d = ((b - a + 2048) & 4095) - 2048;
   return (a + ((d * f + 2048) >> 12)) & 4095;
}

static int same_actor(const struct actor *a, const struct actor *b)
{
   return b->object && b->object == a->object && b->model == a->model
      && b->position.pad == a->position.pad
      && continuous(a->position.xyz, b->position.xyz);
}

static int ram(u32 address, u32 bytes)
{
   return !(address & 3) && address - 0x80000000u <= 0x200000u - bytes;
}

/* The previous real pass left its local transforms in the joint table.
 * Save them once, before the animation decoder writes the next pose. */
static void save_poses(const struct battle *battle)
{
   u32 i, j;
   for (i = 0; i < battle->count; i++)
   {
      struct pose *pose = &st.pose[i];
      u32 base = battle->actors + 0x170 * i;
      u32 anim = WORD(base + 0x60), rig, joints, count;
      pose->joints = 0;
      if (!same_actor(&st.actor[i], (const struct actor *)base)
            || !ram(anim, 40) || WORD(anim + 36) != base + 0x60)
         continue;
      rig = WORD(anim + 28);
      joints = WORD(anim + 32);
      if (!ram(rig, 6))
         continue;
      count = BYTE(rig + 5);
      if (!count || count > MAX_JOINTS || !ram(joints, count * 0x7c))
         continue;
      pose->joints = joints;
      pose->count = count;
      for (j = 0; j < count; j++)
         pose->bone[j] = *(const struct transform *)(joints + j * 0x7c + 0x4c);
   }
}

/* Rebuild a changed local rotation with the game's own fixed-point
 * routine and column scales. The normal hierarchy walk then places
 * the mesh, children and weapon mounts together. */
static void rotate(u32 joint)
{
   u32 col, row;
   ((void (*)(u32, u32))0x80028644)(joint + 0x52, joint + 0x14);
   for (col = 0; col < 3; col++)
   {
      int scale = (s16)HALF(joint + 0x58 + col * 2);
      if (scale != 4096)
         for (row = 0; row < 3; row++)
         {
            u32 cell = joint + 0x14 + row * 6 + col * 2;
            HALF(cell) = ((s16)HALF(cell) * scale) >> 12;
         }
   }
}

void ac_pose(u32 joints, u32 count, void (*solve)(u32, u32))
{
   u32 i, j, k;
   for (i = 0; i < battles[st.mode].count; i++)
   {
      const struct pose *pose = &st.pose[i];
      if (pose->joints != joints || pose->count != count)
         continue;
      for (j = 0; j < count; j++)
      {
         u32 joint = joints + j * 0x7c;
         const struct transform *a = &pose->bone[j];
         struct transform *b = (struct transform *)(joint + 0x4c);
         int changed = 0;
         if (HALF(joint + 0x12) == 0xffff)
            continue;
         for (k = 0; k < 3; k++)
         {
            b->pos[k] = between(a->pos[k], b->pos[k], st.f);
            if (a->rot[k] != b->rot[k])
            {
               b->rot[k] = angle_between(a->rot[k], b->rot[k], st.f);
               changed = 1;
            }
         }
         if (changed)
            rotate(joint);
      }
      break;
   }
   solve(joints, count);
}

/* The projectile pool also carries debris and other moving effects.
 * A line shot has two endpoints. Debris carries three rotation angles.
 * Save on real ticks (f < 0), blend only matching slots on redraw. */
static void shots(const struct battle *battle, int f)
{
   u32 i, j;
   for (i = 0; i < 256; i++)
   {
      u32 base = battle->shots + i * 0xe0;
      struct shot *a = &st.shot[i];
      struct vector *head = (struct vector *)base;
      s16 *tail = (s16 *)(base + 0xb8);
      s16 *spin = (s16 *)(base + 0xc6);
      u32 kind, life;
      if (head->pad)
      {
         if (f < 0)
            a->kind = 0xffff;
         continue;
      }
      kind = BYTE(base + 0x10);
      life = HALF(base + 0x12);
      if (f < 0)
      {
         a->kind = kind;
         a->life = life;
         a->owner = WORD(base + 8);
         a->model = WORD(base + 0x14);
         a->head = *head;
         if (kind == 1 || kind == 3)
            for (j = 0; j < 3; j++)
               a->extra[j] = kind == 1 ? tail[j] : spin[j];
      }
      else if (a->kind == kind && a->owner == WORD(base + 8)
            && a->model == WORD(base + 0x14) && (u32)a->life - life <= 1u
            && continuous(a->head.xyz, head->xyz))
      {
         for (j = 0; j < 3; j++)
            head->xyz[j] = between(a->head.xyz[j], head->xyz[j], f);
         if (kind == 1 && continuous(a->extra, tail))
            for (j = 0; j < 3; j++)
               tail[j] = between(a->extra[j], tail[j], f);
         else if (kind == 3)
            for (j = 0; j < 3; j++)
               spin[j] = angle_between(a->extra[j], spin[j], f);
      }
      else if (kind == 1 && a->kind == 0xffff && continuous(tail, head->xyz))
         for (j = 0; j < 3; j++)
            head->xyz[j] = between(tail[j], head->xyz[j], f);
   }
}

/* The HUD formats minutes and hundredths separately at 22 ticks/s.
 * Only advance the display within a running countdown. */
void ac_clock(u32 dest, u32 value, u32 digits)
{
   if (ac_resume)
   {
      u32 ticks = HALF(battles[st.mode].timer);
      if (ticks && st.timer == ticks + 1)
      {
         u32 units = (ticks - (st.mode == SPLIT)) * 100;
         u32 total = units / 22;
         if (value == (digits == 2 ? total / 6000 : total % 6000))
         {
            total = (units + (((4096 - st.f) * 100) >> 12)) / 22;
            value = digits == 2 ? total / 6000 : total % 6000;
         }
      }
   }
   ((void (*)(u32, u32, u32))0x80012670)(dest, value, digits);
}

static void actors(const struct battle *battle, int f)
{
   u32 i, j;
   for (i = 0; i < battle->count; i++)
   {
      u32 base = battle->actors + 0x170 * i;
      struct actor *b = (struct actor *)base;
      const struct actor *a = &st.actor[i];
      int energy = HALF(base + 0x160);
      if (!same_actor(a, b))
         continue;
      if (HALF(base + 0x162) == (st.energy[i] >> 16))
      {
         int last = (u16)st.energy[i];
         HALF(base + 0x160) = last + (((energy - last) * f + 2048) >> 12);
      }
      for (j = 0; j < 3; j++)
      {
         b->position.xyz[j] = between(a->position.xyz[j], b->position.xyz[j], f);
         if (a->angles.xyz[j] != b->angles.xyz[j])
            b->angles.xyz[j] = angle_between(a->angles.xyz[j], b->angles.xyz[j], f);
      }
      HALF(base + 0x2c) = between(st.shadow[i], HALF(base + 0x2c), f);
   }
}

/* Draw into the same buffer that the upcoming real pass will draw into.
 * No display swap, sound update, tick or controller poll in this pass. */
static int redraw(const struct battle *battle, struct camera *views,
      u32 slot, u32 y, u32 present, int f)
{
   u32 frame;
   if (!picture(SAVE, slot, y, 0))
      return 0;
   GEOMETRY = 1;
   st.f = f;
   actors(battle, f);
   shots(battle, f);
   if (!ac_render(views, views + 1, battle->view))
      goto drop;
   frame = WORD(battle->frame);
   if ((HALF(frame + battle->draw_env + 2) / 240) != y / 240)
      goto drop;
   ((void (*)(u32))0x8002c65c)(frame + battle->draw_env);
   ((void (*)(u32))0x8002c5e8)(WORD(frame) + 0x7ffc);
   ((void (*)(u32))0x8002bfe8)(0);
   return picture(SHOW, slot, y, present);
drop:
   picture(DROP, slot, y, 0);
   return 0;
}

u32 ac_build(const struct camera *one, const struct camera *two, u32 mode)
{
   const struct battle *battle = &battles[mode];
   u32 tick = WORD(battle->tick);
   u32 rr = PICTURE, p = rr & PRESENT_MASK;
   u32 np = (rr >> 24) & 15, nf = rr >> 28;
   u32 ph = PHASE, lines = ph >> 16;
   u32 y = HALF(WORD(battle->frame) + battle->disp_env + 2);
   u32 elapsed = (RCNT1 - WORD(battle->tick - 12)) & 0xffff;
   u32 i;
   if (st.mode == mode && st.rate == (rr >> 24)
         && tick == st.tick + 1 && lines && np && nf && (y == 0 || y == 240)
         && continuous(st.camera[0].eye.xyz, one->eye.xyz)
         && continuous(st.camera[0].target.xyz, one->target.xyz)
         && (mode != SPLIT || (continuous(st.camera[1].eye.xyz, two->eye.xyz)
               && continuous(st.camera[1].target.xyz, two->target.xyz))))
   {
      /* RCNT1 runs continuously. The game waits for 715 lines measured
       * from its last submission, then spends a few lines flipping.
       * Schedule in 256ths of a present, following the last successful
       * SHOW so rounding cannot assign a present to two pictures. */
      u32 left = elapsed < WAIT_LINES ? WAIT_LINES - elapsed : 0;
      u32 flip = ((ph & 0xffff) << 8) / lines + left * np * 256 / (nf * 263);
      u32 period = TICK_LINES * np * 256 / (nf * 263);
      u32 r = (st.last + 1 - p) & PRESENT_MASK;
      u32 env[6], pending = WIDE_PENDING, drawing = WORD(AC_WIDE_STATE);
      struct camera views[2];
      if (!st.scheduled || !r || r > 8)
         r = (flip >> 8) + 1;
      save_poses(battle);
      keep_env(env);
      st.scheduled = 0;
      /* At most six presents per tick at 120 Hz. Cycle the sixteen
       * slots in order so none is reused while its picture is pending. */
      for (; r * 256 < flip + period; r++)
      {
         int ok;
         int f = r * 256 > flip ? ((r * 256 - flip) << 12) / period : 0;
         camera(views, &st.camera[0], one, f);
         if (mode == SPLIT)
            camera(views + 1, &st.camera[1], two, f);
         ok = redraw(battle, views, st.slot++ & 15, y, p + r, f);
         /* Restore even after a refused capture. A memory barrier tells
          * the compiler that all game-side writes just went away. */
         FREE = 3;
         __asm__ volatile ("" ::: "memory");
         if (!ok)
            break;
         st.last = (p + r) & PRESENT_MASK;
         st.scheduled = 1;
      }
      WORD(AC_WIDE_STATE) = drawing;
      WIDE_PENDING = pending;
      for (i = 0; i < 6; i++)
         GP0 = env[i];
      GEOMETRY = 1;
   }
   else
      st.scheduled = 0;
   st.mode = mode;
   st.tick = tick;
   st.rate = rr >> 24;
   st.camera[0] = *one;
   if (mode == SPLIT)
      st.camera[1] = *two;
   for (i = 0; i < battle->count; i++)
   {
      u32 base = battle->actors + 0x170 * i;
      st.actor[i] = *(const struct actor *)base;
      st.energy[i] = WORD(base + 0x160);
      st.shadow[i] = HALF(base + 0x2c);
   }
   st.timer = HALF(battle->timer);
   shots(battle, -1);
   return battle->view;
}
