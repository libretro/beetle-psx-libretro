#include "race.h"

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

#define TRIANGLES 40
#define FRAGMENTS 32

struct shard
{
   unsigned present, life, pool, shape[3];
   int vertex[9];
};

struct history
{
   unsigned setting, rate, present, root, camera, index;
   volatile unsigned request[4];
   volatile unsigned flip;
   struct sample samples[2];
   unsigned fraction, queued;
   int world[TRIANGLES][9];
   struct shard debris[FRAGMENTS];
};

typedef char flip_at_40[__builtin_offsetof(struct history, flip) == 40 ? 1 : -1];
typedef char history_fits[sizeof(struct history) <= 0x2400 ? 1 : -1];
#define state (*(struct history *)0x8082c000)

/* The track masks the low three bits of each rotation coefficient
 * before transforming sector origins. Its original translation still
 * uses the unrounded rotation, so the rounding error grows with the
 * camera's distance from the world origin. Recenter the same matrix
 * on the actual camera for both the regular and intermediate views. */
void track_origin(int *offset, const int *rotation, unsigned camera)
{
   if (SINGLE_VIEW && camera && camera == state.camera)
   {
      const int *position = (const int *)(camera + 0x9c);
      unsigned i;
      for (i = 0; i < 3; i++, rotation += 3)
      {
         long long dot = (long long)rotation[0] * position[0]
                       + (long long)rotation[1] * position[1]
                       + (long long)rotation[2] * position[2];
         offset[i] = (0x8000 - dot) >> 16;
      }
   }
   CALL(0x800c72d0)(0, 0, 0, 0);
}

/* Grid markings and flying fragments share a queue. Its packed
 * vertices lose eleven low bits before the game subtracts the camera.
 * Keep the source positions in parallel until the queue is drawn. */
#define QUEUED HALF(0x800d68b0)
#define ENQUEUE CALL(0x800af330)
#define PROJECT CALL(0x800b001c)
#define LOAD_MATRIX CALL(0x800cbe50)

static int *reserve_triangle(void)
{
   unsigned i = QUEUED;
   if (!i)
      state.queued = 0;
   if (i >= TRIANGLES || i != state.queued)
      return 0;
   state.queued++;
   return state.world[i];
}

void queue_triangle(unsigned a, unsigned b, unsigned c, unsigned color)
{
   int *out = reserve_triangle();
   unsigned i;
   if (out)
      for (i = 0; i < 3; i++)
      {
         out[i] = WORD(a + i * 4);
         out[i + 3] = WORD(b + i * 4);
         out[i + 6] = WORD(c + i * 4);
      }
   ENQUEUE(a, b, c, color);
}

/* Index by the game's particle slot. A draw can traverse the same
 * list twice or in a different order, so queue indices are not IDs.
 * Only a regular view advances history. */
void fragment(unsigned a, unsigned b, unsigned c, unsigned color)
{
   unsigned pool = WORD(0x800d0624);
   unsigned offset = a - 0x50 - pool;
   int vertex[9];
   if (pool && WORD(0x800d05dc) == 0x00880020 &&
         offset < FRAGMENTS * 0x88 && !(offset % 0x88) && SINGLE_VIEW)
   {
      struct shard *prev = &state.debris[offset / 0x88];
      unsigned life = WORD(a - 0x4c);
      unsigned f = state.fraction, i;
      if (f)
      {
         /* A new or recycled slot has no earlier endpoint. Check
          * the lifetime step and the three local-space corners. */
         if (prev->pool != pool || prev->present != state.present ||
               prev->life - life != WORD(0x800d66dc))
            return;
         for (i = 0; i < 3; i++)
            if (prev->shape[i] != WORD(a - 0x30 + 16 * i))
               return;
         for (i = 0; i < 9; i++)
         {
            int delta = (int)(WORD(a + 4 * i) - (unsigned)prev->vertex[i]);
            if ((unsigned)delta + 0x100000 > 0x200000)
               return;
            vertex[i] = (unsigned)prev->vertex[i] + ((delta * (int)f) >> 8);
         }
         a = (unsigned)vertex;
         b = a + 12;
         c = a + 24;
      }
      else
      {
         for (i = 0; i < 9; i++)
            prev->vertex[i] = WORD(a + 4 * i);
         for (i = 0; i < 3; i++)
            prev->shape[i] = WORD(a - 0x30 + 16 * i);
         prev->pool = pool;
         prev->life = life;
         prev->present = state.present;
      }
   }
   queue_triangle(a, b, c, color);
}

/* The consumed queue is cleared by the game. For a complete batch
 * near the camera, use eight times the input precision with one
 * eighth of the rotation. Depth, sorting and the lens stay in the
 * game's units. Leave partial queues and distant batches alone. */
void triangles(int x, int y, int z, unsigned unused)
{
   unsigned count = QUEUED, ready = state.queued;
   const int *rotation = (const int *)0x800e009c;
   short *points = (short *)0x800ea324;
   int matrix[12], camera[3];
   unsigned i, j;
   state.queued = 0;
   if (!count || count != ready || count > TRIANGLES || !SINGLE_VIEW)
      goto original;
   camera[0] = x;
   camera[1] = y;
   camera[2] = z;
   for (i = 0; i < count; i++)
      for (j = 0; j < 9; j++)
      {
         /* Include the rounding bias before checking signed range. */
         unsigned relative = (unsigned)state.world[i][j] - camera[j % 3];
         if (relative + 0x800080u >= 0x1000000u)
            goto original;
         state.world[i][j] = (int)(relative + 128) >> 8;
      }
   for (i = 0; i < count; i++, points += 14)
      for (j = 0; j < 3; j++)
      {
         points[j] = state.world[i][j];
         points[j + 4] = state.world[i][j + 3];
         points[j + 8] = state.world[i][j + 6];
      }
   for (i = 0; i < 9; i++)
      matrix[i] = ((rotation[i] + 16) >> 5) * 4;
   matrix[9] = matrix[10] = matrix[11] = 0;
   LOAD_MATRIX((unsigned)matrix, 0, 0, 0);
   PROJECT(0, 0, 0, unused);
   for (i = 0; i < 9; i++)
      matrix[i] = rotation[i];
   LOAD_MATRIX((unsigned)matrix, 0, 0, 0);
   return;

original:
   PROJECT(x, y, z, unused);
}

/* The cars are children of the scene root. The chase camera is
 * relative to a second transform, so keep it and its parent too. */
static void capture(struct sample *s, unsigned node)
{
   struct pose *p = &s->poses[s->count++];
   unsigned i;
   p->node = node;
   for (i = 0; i < 12; i++)
      p->matrix[i] = WORD(node + 0x48 + 4 * i);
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

static void blend(const struct sample *prev, const struct sample *now, unsigned f)
{
   unsigned j;
   for (j = 0; j < now->count && j < prev->count; j++)
   {
      const struct pose *a = &prev->poses[j], *b = &now->poses[j];
      unsigned i;
      if (!continuous(a, b))
         continue;
      HALF(b->node + 0xba) |= 1;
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
   q[2] = 512 | (240u << 16);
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
   CALL(0x800ba4f0)(env + 0x70, 0x800e3d18 + offset, 0, 0);
   CALL(0x800ba4f0)(env + 0x70, 0x800eb578 + offset, 0, 0);
   CALL(0x800ba4f0)(head, 0x800f53ec + offset, 0, 0);
   CALL(0x800ba4f0)(head, 0x800e7734 + offset, 0, 0);
   CALL(0x800b7be0)(env, 0, 0, 0);
   CALL(0x800b7b70)(head, 0, 0, 0);
   CALL(0x800b757c)(0, 0, 0, 0);
}

/* The rear view is a separate pass after DRAW_VIEW. Follow the
 * game's race and camera checks before linking it into this table. */
#define BYTE(a) (*(volatile unsigned char *)(a))

void rear_view(void)
{
   unsigned race = WORD(0x80012600);
   unsigned view;
   if (!BYTE(0x800d6274) || WORD(race + 0x110) != 1 ||
         (CALL(0x800901a0)(0, 0, 0, 0) & 255))
      return;
   view = WORD(0x800d7df8);
   if (view == 2 || view == 4 || (BYTE(race + 0x250) && !BYTE(0x800d69d8)))
      CALL(0x8006cb3c)(0, 0, 0, 0);
}

extern void redraw(unsigned camera, unsigned root, unsigned player, unsigned draw);

void between(unsigned camera, unsigned player)
{
   unsigned rr = state.flip, p = rr & MASK;
   unsigned n = (rr >> 24 & 15) * 2, fields = rr >> 28;
   unsigned root = WORD(0x800d5de0);
   unsigned index, i, node, parent;
   unsigned call = WORD(VIEW_SITE);
   struct sample *now, *prev;

   if (player || !SINGLE_VIEW || !fields || !root || !camera ||
         (PICTURE >> 24) != (rr >> 24) ||
         (call != JAL(DRAW_VIEW) && call != JAL(TOCA2_WIDE_CODE)))
   {
      state.rate = 0;
      return;
   }
   index = BUFFER;
   n /= fields;
   if (n < 2 || n > 4)
      return;
   prev = &state.samples[state.index];
   state.index ^= 1;
   now = &state.samples[state.index];
   now->count = 0;
   capture(now, camera);
   parent = WORD(camera + 12);
   if (parent && parent != root)
      capture(now, parent);
   for (node = WORD(root + 8); node && now->count < NODES; node = WORD(node + 4))
      if (node != camera && node != parent)
         capture(now, node);

   if (state.root == root && state.camera == camera &&
         state.rate == rr >> 24 && ((p - state.present) & MASK) == n &&
         prev->count == now->count && continuous(prev->poses, now->poses) &&
         (!parent || parent == root || continuous(prev->poses + 1, now->poses + 1)))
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
         state.fraction = (i * 256 + n / 2) / n;
         blend(prev, now, state.fraction);
         GEOMETRY = 1;
         redraw(camera, root, 0, draw);
         state.fraction = 0;
         if (!picture(1, slot, y, 0))
            break;
         submit(index);
         if (!picture(2, slot, y, p + n + i))
            break;
      }
      FREE = 0;
   }
   state.rate = rr >> 24;
   state.present = p;
   state.root = root;
   state.camera = camera;
}
