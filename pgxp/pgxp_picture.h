/* The pictures' vertices: the Patch Manager's Geometry Correction
 * (Internal), PGXP_MODE_PATCH.
 *
 * Full PGXP follows every value through the CPU and main RAM to learn
 * which projected vertex each word the GPU is sent came from. This keeps
 * no such shadow. Every vertex the GTE projects (RTPS, RTPT) goes into
 * the table of the picture being made, keyed by the screen word the GTE
 * wrote (SXY2: sy << 16 | sx), with its precise x, y and depth. A picture
 * ends where the GPU is sent a linked list (the game's DrawOTag) after
 * vertices were projected: that table becomes the one the GPU's vertex
 * words are looked up in, while the next picture's vertices go into the
 * other. A vertex word the table holds gets the precise vertex; any other
 * the console's own.
 *
 * Different vertices with the same screen word in one picture (far
 * geometry converging on a pixel) are kept side by side, up to
 * PGXP_PICTURE_CANDS of them, each with the order it was projected in;
 * the GPU's side picks the one projected nearest the other corners of
 * the polygon it draws (pgxp_picture_nearest). More than that make the
 * word ambiguous: it is refused, and gets the console's own vertex. The
 * same vertex projected again (shared corners, RTPT overlap, a split
 * face's pieces) is kept once: the same bits, or a depth within 1/128 of
 * the first's.
 *
 * A patch's code that draws a picture again can say where it begins
 * (pgxp_picture_begin): what was projected before is then left out.
 *
 * Plain C, included by pgxp_gpu.c and by tools/pgxp_picture/test.c. The
 * tables are allocated when the mode goes on, never during play. */
#ifndef PGXP_PICTURE_H
#define PGXP_PICTURE_H

#include <stdint.h>
#include <stdlib.h>

/* entries a picture's table holds, a power of two; a picture's vertices
 * past three quarters of it are left out */
#define PGXP_PICTURE_SLOTS 32768u
#define PGXP_PICTURE_FULL  (PGXP_PICTURE_SLOTS - PGXP_PICTURE_SLOTS / 4u)

typedef struct pgxp_picture_entry
{
   uint32_t key;
   /* the table's generation this entry was written in; bit 31 set:
    * ambiguous */
   uint32_t gen;
   float x;
   float y;
   float z;
   /* its place in the order the picture's vertices were projected */
   uint32_t seq;
} pgxp_picture_entry;

/* Where a polygon drawn with a screen word and texture coordinate put
 * the word (pgxp_picture_pin) */
typedef struct pgxp_picture_pin_entry
{
   uint32_t key;
   /* the texture coordinate, bit 16 set; 0: untextured */
   uint32_t uv;
   /* the drawn table's generation, twice, and which table it is: 0 for
    * none */
   uint32_t tag;
   float x;
   float y;
} pgxp_picture_pin_entry;

/* A vertex word's candidates, as pgxp_picture_get gives them */
#define PGXP_PICTURE_CANDS 8u
typedef struct pgxp_picture_cand
{
   float x;
   float y;
   float z;
   uint32_t seq;
} pgxp_picture_cand;

typedef struct pgxp_picture_table
{
   pgxp_picture_entry *entries;
   uint32_t gen;
   uint32_t count;
   uint32_t seq;
} pgxp_picture_table;

typedef struct pgxp_picture_state
{
   /* [build]: the picture being made; the other: the one being drawn */
   pgxp_picture_table table[2];
   unsigned build;
   /* [build] still holds the picture sent before the one being drawn: no
    * vertex has been made since. A game that sends its pictures again
    * without projecting anything (paused, two buffers shown in turn)
    * finds both */
   unsigned held;
   /* PGXP_PICTURE_SLOTS of them, for the picture being drawn */
   pgxp_picture_pin_entry *pins;
} pgxp_picture_state;

#define PGXP_PICTURE_AMBIGUOUS 0x80000000u
/* in screen pixels: as near as one point projected twice comes to itself */
#define PGXP_PICTURE_SAME (1.0f / 16.0f)

static uint32_t pgxp_picture_hash(uint32_t key)
{
   return (key * 0x9E3779B1u) >> 17; /* 15 bits: PGXP_PICTURE_SLOTS */
}

static int pgxp_picture_alloc(pgxp_picture_state *s)
{
   unsigned i;
   for (i = 0; i < 2; i++)
   {
      if (!s->table[i].entries)
         s->table[i].entries = (pgxp_picture_entry *)calloc(
               PGXP_PICTURE_SLOTS, sizeof(pgxp_picture_entry));
      if (!s->table[i].entries)
         return 0;
      /* entries are zeroed: generation 1 finds none of them */
      s->table[i].gen   = 1;
      s->table[i].count = 0;
   }
   if (!s->pins)
      s->pins = (pgxp_picture_pin_entry *)calloc(PGXP_PICTURE_SLOTS,
            sizeof(pgxp_picture_pin_entry));
   if (!s->pins)
      return 0;
   /* zeroed or not, no table's tag is 0 once its generation has moved
    * on from 0: tags of an earlier session never match */
   for (i = 0; i < PGXP_PICTURE_SLOTS; i++)
      s->pins[i].tag = 0;
   s->build = 0;
   s->held  = 0;
   return 1;
}

static void pgxp_picture_free(pgxp_picture_state *s)
{
   unsigned i;
   for (i = 0; i < 2; i++)
   {
      free(s->table[i].entries);
      s->table[i].entries = NULL;
      s->table[i].count   = 0;
   }
   free(s->pins);
   s->pins = NULL;
}

/* A table emptied: its generation moves on, which retires every entry
 * without touching them. At the end of the 31 bits it is cleared */
static void pgxp_picture_empty(pgxp_picture_table *t)
{
   t->count = 0;
   t->seq   = 0;
   if (++t->gen >= PGXP_PICTURE_AMBIGUOUS)
   {
      unsigned i;
      for (i = 0; i < PGXP_PICTURE_SLOTS; i++)
         t->entries[i].gen = 0;
      t->gen = 1;
   }
}

/* A projected vertex, into the picture being made */
static void pgxp_picture_put(pgxp_picture_state *s, uint32_t key,
      float x, float y, float z)
{
   pgxp_picture_table *t = &s->table[s->build];
   pgxp_picture_entry *first = NULL;
   uint32_t i, n, same = 0;
   if (!t->entries)
      return;
   if (s->held)
   {
      pgxp_picture_empty(t);
      s->held = 0;
   }
   i = pgxp_picture_hash(key);
   for (n = 0; n < PGXP_PICTURE_SLOTS; n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      pgxp_picture_entry *e = &t->entries[i];
      if ((e->gen & ~PGXP_PICTURE_AMBIGUOUS) != t->gen)
      {
         if (t->count >= PGXP_PICTURE_FULL)
            return;
         if (same >= PGXP_PICTURE_CANDS)
         {
            first->gen |= PGXP_PICTURE_AMBIGUOUS;
            return;
         }
         e->key = key;
         e->gen = t->gen;
         e->x   = x;
         e->y   = y;
         e->z   = z;
         e->seq = t->seq++;
         t->count++;
         return;
      }
      if (e->key == key)
      {
         /* Both lie in the screen word's pixel: within a depth's 1/128 and
          * a sixteenth of a pixel of each other they are one point (a game
          * projecting it twice, as the corners of a split face's pieces)
          * and the first stands; a vertex refused would be no nearer, its
          * pixel's corner and no depth. Further apart they are two, kept
          * side by side: far away, a row's vertices share a depth and
          * crowd onto one pixel */
         float dz = e->z > z ? e->z - z : z - e->z;
         float dx = e->x > x ? e->x - x : x - e->x;
         float dy = e->y > y ? e->y - y : y - e->y;
         if (e->gen & PGXP_PICTURE_AMBIGUOUS)
            return;
         if (dz <= z * (1.0f / 128.0f)
               && dx <= PGXP_PICTURE_SAME && dy <= PGXP_PICTURE_SAME)
            return;
         if (!first)
            first = e;
         same++;
      }
   }
}

/* The GPU is sent a picture: the vertices made since become the ones it
 * is drawn with, and the other table, the picture before, is held until
 * the next vertex is made. Without a vertex since the last, nothing
 * changes (a game sending more than one list for a picture, or the same
 * pictures again) */
static void pgxp_picture_end(pgxp_picture_state *s)
{
   if (!s->table[s->build].entries || s->held || !s->table[s->build].count)
      return;
   s->build ^= 1u;
   s->held   = 1;
}

/* A picture begins anew (PATCH_MANAGER_GEOMETRY_PORT): the vertices made
 * since the last picture was sent are not its own */
static void pgxp_picture_begin(pgxp_picture_state *s)
{
   if (s->table[s->build].entries)
      pgxp_picture_empty(&s->table[s->build]);
   s->held = 0;
}

/* A vertex word's precise vertices in a table, up to PGXP_PICTURE_CANDS
 * of them into c: their count, 0 where it has none or it is ambiguous */
static unsigned pgxp_picture_find(const pgxp_picture_table *t, uint32_t key,
      pgxp_picture_cand *c)
{
   uint32_t i, n;
   unsigned found = 0;
   if (!t->entries)
      return 0;
   i = pgxp_picture_hash(key);
   for (n = 0; n < PGXP_PICTURE_SLOTS; n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      const pgxp_picture_entry *e = &t->entries[i];
      if ((e->gen & ~PGXP_PICTURE_AMBIGUOUS) != t->gen)
         break;
      if (e->key == key)
      {
         if (e->gen & PGXP_PICTURE_AMBIGUOUS)
            return 0;
         if (found < PGXP_PICTURE_CANDS)
         {
            c[found].x   = e->x;
            c[found].y   = e->y;
            c[found].z   = e->z;
            c[found].seq = e->seq;
            found++;
         }
      }
   }
   return found;
}

/* ... of the picture being drawn, or, without one there while the picture
 * before is held, of that one */
static unsigned pgxp_picture_get(const pgxp_picture_state *s, uint32_t key,
      pgxp_picture_cand *c)
{
   unsigned found = pgxp_picture_find(&s->table[s->build ^ 1u], key, c);
   if (!found && s->held)
      found = pgxp_picture_find(&s->table[s->build], key, c);
   return found;
}

/* A polygon is drawn with a word's vertex at x, y, its texture
 * coordinate uv (bit 16 set; 0 untextured). The first polygon drawn with
 * the word and coordinate sets where the word is on screen for the rest
 * of the picture: the polygons meeting at a mesh's corner share its
 * texture coordinate there, and meet at one point whichever vertex each
 * takes its depth from, so no crack opens between them. Something else
 * on the same pixel has a coordinate of its own and keeps its own point.
 * Without a picture being drawn, nothing changes */
#define PGXP_PICTURE_PIN_PROBES 64u
static void pgxp_picture_pin(pgxp_picture_state *s, uint32_t key,
      uint32_t uv, float *x, float *y)
{
   const pgxp_picture_table *t = &s->table[s->build ^ 1u];
   uint32_t tag, i, n;
   if (!s->pins || !t->entries)
      return;
   tag = (t->gen << 1) | (s->build ^ 1u);
   if (!tag)
      return;
   i = pgxp_picture_hash(key ^ (uv * 0x85EBCA6Bu));
   for (n = 0; n < PGXP_PICTURE_PIN_PROBES;
         n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      pgxp_picture_pin_entry *e = &s->pins[i];
      if (e->tag != tag)
      {
         e->tag = tag;
         e->key = key;
         e->uv  = uv;
         e->x   = *x;
         e->y   = *y;
         return;
      }
      if (e->key == key && e->uv == uv)
      {
         *x = e->x;
         *y = e->y;
         return;
      }
   }
}

/* The vertex last projected with this screen word into the picture
 * being made: a game loading a screen position back into the GTE (to
 * test which way a polygon faces) loads the one it projected last. 0
 * where there is none */
static int pgxp_picture_latest(const pgxp_picture_state *s, uint32_t key,
      pgxp_picture_cand *c)
{
   const pgxp_picture_table *t = &s->table[s->build];
   uint32_t i, n;
   int found = 0;
   if (!t->entries || s->held)
      return 0;
   i = pgxp_picture_hash(key);
   for (n = 0; n < PGXP_PICTURE_SLOTS; n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      const pgxp_picture_entry *e = &t->entries[i];
      if ((e->gen & ~PGXP_PICTURE_AMBIGUOUS) != t->gen)
         break;
      if (e->key == key)
      {
         if (e->gen & PGXP_PICTURE_AMBIGUOUS)
            return 0;
         if (!found || e->seq > c->seq)
         {
            c->x   = e->x;
            c->y   = e->y;
            c->z   = e->z;
            c->seq = e->seq;
            found  = 1;
         }
      }
   }
   return found;
}

/* Of n candidates, the one projected nearest in order to any of the nref
 * vertices in ref (the polygon's other corners): its index. Candidates
 * near as close as the nearest, within PGXP_PICTURE_TWIN of it, are one
 * mesh's twins (a thin model seen edge on, its far side's vertex on its
 * near side's pixel): of those the nearest in depth, the far side facing
 * away and culled */
#define PGXP_PICTURE_TWIN 64u
static unsigned pgxp_picture_nearest(const pgxp_picture_cand *c, unsigned n,
      const uint32_t *ref, unsigned nref)
{
   uint32_t d[PGXP_PICTURE_CANDS];
   unsigned i, j, best = 0, nearest;
   for (i = 0; i < n; i++)
   {
      d[i] = 0xFFFFFFFFu;
      for (j = 0; j < nref; j++)
      {
         uint32_t e = c[i].seq > ref[j] ? c[i].seq - ref[j] : ref[j] - c[i].seq;
         if (e < d[i])
            d[i] = e;
      }
      if (d[i] < d[best])
         best = i;
   }
   nearest = best;
   for (i = 0; i < n; i++)
      if (d[i] - d[nearest] <= PGXP_PICTURE_TWIN && c[i].z < c[best].z)
         best = i;
   return best;
}

/* A polygon's corners chosen together (pgxp_picture_corners). Corners
 * past this many candidates' combinations are left to one at a time */
#define PGXP_PICTURE_COMBOS 64u

/* Of a polygon's nv corners, each with cn[j] candidates in cc[j] (none:
 * the corner takes no part), the candidates that together lie nearest
 * in projection order: each corner's distance to its nearest other
 * corner, summed, is least. A mesh projects a face's corners together,
 * a column's rows one after the other; another object on the same pixel
 * was projected at another time. A word on two corners (a face so far
 * away that two rows share a pixel) is two vertices, in the order they
 * were projected. Into idx; 0 where there is no such choice */
static int pgxp_picture_corners(const uint32_t *words,
      pgxp_picture_cand cc[][PGXP_PICTURE_CANDS], const unsigned *cn,
      unsigned nv, unsigned *idx)
{
   unsigned j, i, t, combos = 1, parts = 0, best = 0;
   uint32_t best_cost = 0xFFFFFFFFu;
   for (j = 0; j < nv; j++)
      if (cn[j])
      {
         combos *= cn[j];
         parts++;
         if (combos > PGXP_PICTURE_COMBOS)
            return 0;
      }
   if (parts < 2)
      return 0;
   for (t = 0; t < combos; t++)
   {
      unsigned rem = t, ok = 1;
      uint32_t cost = 0;
      for (j = 0; j < nv; j++)
         if (cn[j])
         {
            idx[j] = rem % cn[j];
            rem   /= cn[j];
         }
      for (j = 0; j < nv && ok; j++)
         for (i = j + 1; i < nv; i++)
            if (cn[j] && cn[i] && words[j] == words[i]
                  && cc[j][idx[j]].seq >= cc[i][idx[i]].seq)
            {
               ok = 0;
               break;
            }
      if (!ok)
         continue;
      for (j = 0; j < nv; j++)
      {
         uint32_t nearest = 0xFFFFFFFFu;
         if (!cn[j])
            continue;
         for (i = 0; i < nv; i++)
         {
            uint32_t a, b, e;
            if (i == j || !cn[i])
               continue;
            a = cc[j][idx[j]].seq;
            b = cc[i][idx[i]].seq;
            e = a > b ? a - b : b - a;
            if (e < nearest)
               nearest = e;
         }
         cost += nearest;
      }
      if (cost < best_cost)
      {
         best_cost = cost;
         best      = t;
      }
   }
   if (best_cost == 0xFFFFFFFFu)
      return 0;
   for (j = 0; j < nv; j++)
      if (cn[j])
      {
         idx[j] = best % cn[j];
         best  /= cn[j];
      }
   return 1;
}

#endif
