#ifdef CMR1
#include "../cmr1/stage.h"
#define ADD_PRIM 0x800a207c
#define FLIP_INTERVAL WORD(0x800c680c)
#define NEXT_FLIP WORD(0x800c6804)
#define VBLANKS WORD(0x800c5250)
#define IDLE WORD(0x1f802060)
#define PUT_DRAW_ENV 0x800a3010
#define DRAW_OTAG 0x800a2fa0
#define DRAW_SYNC 0x800a29ac
#else
#include "stage.h"
#endif

#define FREE WORD(0x1f802068)
#define PICTURE WORD(0x1f802064)
#define GEOMETRY WORD(0x1f80206c)
#define MASK 0xffffffu
#define JAL(address) (0x0c000000 | (((address) & 0x0fffffff) >> 2))

struct pose
{
   unsigned node;
   int matrix[12];
};

#define NODES 48
struct sample
{
   unsigned count;
   struct pose poses[NODES];
};

struct history
{
   unsigned setting, rate, present, root, camera, index;
   volatile unsigned request[4];
   unsigned built, refused;
   struct sample samples[2];
};

typedef char history_fits[sizeof(struct history) <= 0x1400 ? 1 : -1];
#define state (*(struct history *)0x8082c000)

/* The first-level transforms include both car and camera. Their
 * children (wheels, body and attachments) are relative to them. */
static void capture(struct sample *s, unsigned node, unsigned depth)
{
   while (node && s->count < NODES)
   {
      struct pose *p = &s->poses[s->count++];
      unsigned i;
      p->node = node;
      for (i = 0; i < 12; i++)
         p->matrix[i] = WORD(node + 0x48 + 4 * i);
      if (depth)
         capture(s, WORD(node + 8), depth - 1);
      node = WORD(node + 4);
   }
}

/* A different node, a large turn or a jump across the course is
 * not a continuous motion. Do not smear a camera cut or a car reset. */
static int continuous(const struct pose *a, const struct pose *b)
{
   unsigned i;
   if (a->node != b->node)
      return 0;
   for (i = 0; i < 12; i++)
   {
      unsigned limit = i < 9 ? 0x8000 : 0x100000;
      unsigned delta = (unsigned)b->matrix[i] - a->matrix[i];
      if (delta + limit > 2 * limit)
         return 0;
   }
   return 1;
}

static int same_view(const struct sample *prev, const struct sample *now,
      unsigned camera)
{
   unsigned j;
   for (j = 0; j < now->count && j < prev->count; j++)
      if (now->poses[j].node == camera)
         return continuous(&prev->poses[j], &now->poses[j]);
   return 0;
}

static void blend(const struct sample *prev, const struct sample *now, unsigned f)
{
   unsigned j;
   for (j = 0; j < now->count && j < prev->count; j++)
   {
      const struct pose *a = &prev->poses[j], *b = &now->poses[j];
      unsigned i;
      if (!continuous(a, b))
         continue;
      for (i = 0; i < 12; i++)
      {
         int delta = (int)((unsigned)b->matrix[i] - a->matrix[i]);
         WORD(b->node + 0x48 + 4 * i) = (unsigned)a->matrix[i]
               + ((delta * (int)f) >> 8);
      }
   }
}

static unsigned picture(unsigned op, unsigned slot, unsigned y, unsigned at)
{
   volatile unsigned *q = state.request;
   q[0] = op | (slot << 8);
   q[1] = y << 16;
   q[2] = 512 | (HEIGHT << 16);
   q[3] = at & MASK;
   PICTURE = (unsigned)q;
   return q[3];
}

/* Finish the same table as the game, without its wait, display flip or
 * preparation of the next frame. */
static void submit(unsigned index)
{
   unsigned env = DISPLAY + index * 0x207c + 0x60;
   unsigned head = env + 0x2074;
   unsigned offset = 12 * index;
   BUFFER = index ^ 1;
#ifdef CMR1
   CALL(ADD_PRIM)(env + 0x70, 0x800d0e70 + offset, 0, 0);
   CALL(ADD_PRIM)(env + 0x70, 0x800d7408 + offset, 0, 0);
   CALL(ADD_PRIM)(head, 0x800dce48 + offset, 0, 0);
   CALL(ADD_PRIM)(head, 0x800d4e00 + offset, 0, 0);
#else
   CALL(0x8001bb18)(0, 0, 0, 0);
   CALL(ADD_PRIM)(env + 0x70, DISPLAY_ADDR + 0x6e68 + offset, 0, 0);
   CALL(ADD_PRIM)(env + 0x70, DISPLAY_ADDR + 0x6e80 + offset, 0, 0);
   CALL(ADD_PRIM)(head, DISPLAY_ADDR + 0x6e28 + offset, 0, 0);
   CALL(ADD_PRIM)(head, DISPLAY_ADDR + 0x6e50 + offset, 0, 0);
#endif
   CALL(PUT_DRAW_ENV)(env, 0, 0, 0);
   CALL(DRAW_OTAG)(head, 0, 0, 0);
   CALL(DRAW_SYNC)(0, 0, 0, 0);
}

void between(unsigned race, unsigned player)
{
   unsigned rr = PICTURE, p = rr & MASK;
   unsigned n = (rr >> 24 & 15) * 2, fields = rr >> 28;
#ifdef CMR1
   /* The first game passes its view in s5. The camera and root
    * come from the same globals as the call immediately ahead. */
   unsigned root = WORD(0x800c6da0), camera = WORD(0x800c7078);
   unsigned index = BUFFER, i, view = race;
   unsigned call = WORD(CMR1_WIDE_SITE);
   struct sample *now, *prev;

   if (player || !SINGLE_VIEW || !fields || !root || !camera ||
         view != CMR1_STAGE_VIEW || index > 1 ||
         (call != JAL(CMR1_DRAW_VIEW) && call != JAL(CMR2_WIDE_CODE)))
#else
   unsigned scene = scene_address();
   unsigned root = scene ? WORD(scene) : 0;
   unsigned camera = scene ? WORD(scene + 0x41fc) : 0;
   unsigned index = BUFFER, i;
   /* Follow the same draw call as this tick, including Widescreen. */
   unsigned view = scene ? WORD(scene + 0x36d8) : 0;
   unsigned call = WORD(CMR2_GAME(WIDE_SITE));
   struct sample *now, *prev;

   if (player || BYTE(race) != 1 || !SINGLE_VIEW(scene) || !fields ||
         !root || !camera || !view || index > 1 ||
         (call != JAL(CMR2_GAME(DRAW_VIEW)) && call != JAL(CMR2_WIDE_CODE)))
#endif
   {
      state.rate = 0;
      return;
   }
   n /= fields;
   if (n < 2 || n > 4)
      return;
   prev = &state.samples[state.index];
   state.index ^= 1;
   now = &state.samples[state.index];
   now->count = 0;
   capture(now, WORD(root + 8), 2);

   if (state.root == root && state.camera == camera &&
         state.rate == rr >> 24 && ((p - state.present) & MASK) == n &&
         same_view(prev, now, camera))
   {
      unsigned draw = 0x80000000 | ((call & 0x03ffffff) << 2);
      FREE = 2;
      for (i = 1; i < n; i++)
      {
         /* The buffer now being built will be shown two flips
          * from the current display. Do not overwrite the other
          * tick's scheduled pictures while it is still on screen. */
         unsigned slot = i + 4 * state.index;
         unsigned y = index ? 0 : 256;
         if (i > 1)
            FREE = 3;
         blend(prev, now, (i * 256 + n / 2) / n);
         GEOMETRY = 1;
#ifdef CMR1
         CALL(draw)(camera, view, root, 0);
#else
         CALL(draw)(root, camera, view, 0);
#endif
         if (!picture(1, slot, y, 0))
         {
            state.refused++;
            break;
         }
         submit(index);
         if (!picture(2, slot, y, p + n + i))
            state.refused++;
         else
            state.built++;
      }
      FREE = 0;
#ifdef CMR1
      /* The stage flips every other vertical blank. When both fields
       * are still ahead, let the first present finish here, between
       * the two views. Leave the game's flip deadline alone. */
      if (n == 2 && FLIP_INTERVAL == 2)
         while (NEXT_FLIP - VBLANKS == 2 && PICTURE == rr)
            IDLE = 0;
#endif
   }
   state.rate = rr >> 24;
   state.present = p;
   state.root = root;
   state.camera = camera;
}
