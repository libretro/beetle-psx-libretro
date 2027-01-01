#include "race.h"

#define FREE     WORD(0x1f802068)
#define PICTURE  WORD(0x1f802064)
#define GEOMETRY WORD(0x1f80206c)
#define MASK     0xffffffu
#define LINES    WORD(0x800a62a8)

/* The race has sixteen cars. Pose zero is the active camera. */
struct pose
{
   unsigned node;
   int matrix[12];
};

struct sample
{
   unsigned count;
   struct pose pose[17];
};

struct history
{
   unsigned setting, rate, present, root, camera, index;
   volatile unsigned request[4];
   volatile unsigned flip;
   struct sample samples[2];
   unsigned lines;
};

typedef char flip_offset[__builtin_offsetof(struct history, flip) == TOCA_FLIP_OFFSET ? 1 : -1];
typedef char state_fits[sizeof(struct history) <= 0x800 ? 1 : -1];
#define state (*(struct history *)0x8082c000)

static void capture(struct sample *s, unsigned node)
{
   struct pose *p = &s->pose[s->count++];
   unsigned i;
   p->node = node;
   for (i = 0; i < 12; i++)
      p->matrix[i] = WORD(node + 0x74 + 4 * i);
}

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

/* The scene walk has already produced world transforms. The view
 * consumes the camera's world matrix directly. Rebuild each car's
 * descendants from its intermediate world matrix before drawing. */
static void blend(const struct sample *prev, const struct sample *now, unsigned f)
{
   unsigned j;
   for (j = 0; j < now->count; j++)
   {
      const struct pose *a = &prev->pose[j], *b = &now->pose[j];
      unsigned i, child;
      if (!continuous(a, b))
         continue;
      for (i = 0; i < 12; i++)
      {
         int delta = (int)((unsigned)b->matrix[i] - a->matrix[i]);
         WORD(b->node + 0x74 + 4 * i) = (unsigned)a->matrix[i]
               + ((delta * (int)f) >> 8);
      }
      BYTE(b->node + 0xb0) = 1;
      child = WORD(b->node + 4);
      if (j && child)
         CALL(0x8007345c)(child, 0, 0, 0);
   }
}

static unsigned picture(unsigned op, unsigned slot, unsigned y, unsigned at)
{
   volatile unsigned *q = state.request;
   q[0] = op | (slot << 8);
   q[1] = y << 16;
   q[2] = 320 | (240u << 16);
   q[3] = at & MASK;
   PICTURE = (unsigned)q;
   return q[3];
}

/* The HUD follows the 3D view. Finish the same table without a
 * display change, wait for VSync or simulation update. */
static void submit(unsigned index)
{
   unsigned env = DISPLAY + index * 0x207c + 0x60;
   unsigned head = env + 0x2074;
   unsigned offset = 12 * index;
   if (WORD(0x80036708) == JAL(TOCA_WIDE_CODE + 0x60))
      CALL(TOCA_WIDE_CODE + 0x90)(0, 0, 0, 0);
   BUFFER = index ^ 1;
   CALL(0x80089d58)(env + 0x70, 0x800b1e50 + offset, 0, 0);
   CALL(0x80089d58)(env + 0x70, 0x800cc060 + offset, 0, 0);
   CALL(0x80089d58)(head, 0x800d69d0 + offset, 0, 0);
   CALL(0x80089d58)(head, 0x800b5f60 + offset, 0, 0);
   CALL(0x80085bc8)(env, 0, 0, 0);
   CALL(0x80085b58)(head, 0, 0, 0);
   CALL(0x80085564)(0, 0, 0, 0);
}

extern void redraw(unsigned, unsigned, unsigned, unsigned);

static int present(unsigned index, unsigned slot, unsigned at)
{
   unsigned y = index ? 0 : 256;
   if (!picture(1, slot, y, 0))
      return 0;
   submit(index);
   if (picture(2, slot, y, at))
      return 1;
   picture(3, slot, 0, 0);
   return 0;
}

void between(unsigned camera, unsigned view, unsigned root, unsigned player)
{
   unsigned rr = state.flip, p = rr & MASK;
   unsigned n = (rr >> 24 & 15) * 2, fields = rr >> 28;
   unsigned index, i, node;
   struct sample *now, *prev;

   if (player || !SINGLE || !fields || !root || !camera ||
         WORD(0x80036700) != JAL(TOCA_FPS_CODE + 0x80) ||
         view != 0x800dd128 || (PICTURE >> 24) != (rr >> 24))
   {
      state.rate = 0;
      return;
   }
   n /= fields;
   if (n < 2 || n > 4)
      return;
   if (state.index > 1)
   {
      state.index = 0;
      state.rate = 0;
   }
   /* The two line lists at 0x80079028 and 0x8007916c keep their
    * endpoints and colours through the flip, but clear both counts.
    * A redraw at that wait needs the counts from before the draw. */
   state.lines = LINES;
   index = BUFFER;
   prev = &state.samples[state.index];
   state.index ^= 1;
   now = &state.samples[state.index];
   now->count = 0;
   capture(now, camera);
   node = WORD(root + 4);
   for (i = 0; node && i < 256 && now->count < 17; i++, node = WORD(node))
      if (WORD(node + 0x10) == 2000 && node != camera)
         capture(now, node);

   if (state.root == root && state.camera == camera &&
         state.rate == rr >> 24 && ((p - state.present) & MASK) == n &&
         prev->count == now->count && continuous(prev->pose, now->pose))
   {
      FREE = 2;
      for (i = 1; i < n; i++)
      {
         /* The table under construction will be visible two flips
          * from now. Keep the previous update's slots alive until then. */
         unsigned slot = i + 4 * state.index;
         if (i > 1)
            FREE = 3;
         blend(prev, now, (i * 256 + n / 2) / n);
         GEOMETRY = 1;
         redraw(camera, view, root, 0);
         if (!present(index, slot, p + n + i))
            break;
      }
      FREE = 0;
   }
   state.rate = rr >> 24;
   state.present = p;
   state.root = root;
   state.camera = camera;
}

/* Packet memory is outside the game RAM kept by FREE. Both tables
 * can still be read by the flip. Preserve the complete packet and HUD
 * pools of the table we borrow, including links beyond the cursor. */
static void packets(unsigned index, int save)
{
   unsigned i;
   unsigned *pool = (unsigned *)CACHED(TOCA_PACKET(index));
   unsigned *hud = (unsigned *)CACHED(TOCA_HUD_BASE + TOCA_HUD_BYTES * index);
   unsigned *copy = (unsigned *)CACHED(TOCA_PACKET(2));
   for (i = 0; i < (TOCA_PACKET_BYTES + TOCA_HUD_BYTES) / 4; i++)
   {
      unsigned *p = i < TOCA_PACKET_BYTES / 4 ? pool + i :
            hud + (i - TOCA_PACKET_BYTES / 4);
      if (save)
         copy[i] = *p;
      else
         *p = copy[i];
   }
}

/* A hardware save contains native VRAM and the two most recent poses,
 * but not the enhanced pictures awaiting display. In the flip wait
 * the next table is already live. The free section restores the
 * ordering tables and scene. */
void restore(void)
{
   unsigned index = BUFFER, counter = PICTURE, p = state.present;
   unsigned age = (counter - p) & MASK;
   struct sample *now, *prev;
   unsigned i, j;
   if (state.rate != 0x11 || (counter >> 24) != state.rate ||
         state.index > 1 || !SINGLE || age < 1 || age > 2 ||
         LINES || (state.lines & 0xffff) > 32 || (state.lines >> 16) > 64 ||
         state.root != WORD(0x800a6998) || !state.root || !state.camera ||
         WORD(0x80036700) != JAL(TOCA_FPS_CODE + 0x80))
      return;
   now = &state.samples[state.index];
   prev = &state.samples[state.index ^ 1];
   if (!now->count || now->count > 17 || prev->count != now->count ||
         now->pose[0].node != state.camera || !continuous(prev->pose, now->pose))
      return;
   for (j = 0; j < now->count; j++)
   {
      unsigned node = now->pose[j].node;
      if ((node & 3) || node - 0x80000000u > 0x200000 - 0xb4 ||
            WORD(node + 4) == node)
         return;
   }
   /* At two presents per update slots 1 and 5 are the half steps.
    * Rebuild the native displays in spare slots 0 and 2. The oldest
    * missing half step predates the samples, so use the oldest pose. */
   packets(index, 1);
   FREE = 2;
   for (i = age; i <= 4; i++)
   {
      unsigned slot = (i & 1) ? 1 + 4 * (state.index ^ (i == 1)) : i - 2;
      if (i > age)
         FREE = 3;
      CALL(0x8009a0b0)(TABLE(index), 0x802, 0, 0);
      NEXT = BASE;
      LINES = state.lines;
      blend(prev, now, i > 2 ? (i - 2) * 128 : 0);
      GEOMETRY = 1;
      redraw(state.camera, 0x800dd128, state.root, 0);
      if (!present(index, slot, p + i))
         break;
   }
   FREE = 0;
   packets(index, 0);
}
