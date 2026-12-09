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
 * Two different vertices with the same screen word in one picture make
 * the word ambiguous: it is refused, and gets the console's own vertex,
 * rather than one of them that may be the wrong one. The same vertex
 * projected again (shared corners, RTPT overlap) is the same bits and is
 * kept.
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
} pgxp_picture_entry;

typedef struct pgxp_picture_table
{
   pgxp_picture_entry *entries;
   uint32_t gen;
   uint32_t count;
} pgxp_picture_table;

typedef struct pgxp_picture_state
{
   /* [build]: the picture being made; the other: the one being drawn */
   pgxp_picture_table table[2];
   unsigned build;
} pgxp_picture_state;

#define PGXP_PICTURE_AMBIGUOUS 0x80000000u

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
   s->build = 0;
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
}

/* A table emptied: its generation moves on, which retires every entry
 * without touching them. At the end of the 31 bits it is cleared */
static void pgxp_picture_empty(pgxp_picture_table *t)
{
   t->count = 0;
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
   uint32_t i, n;
   if (!t->entries)
      return;
   i = pgxp_picture_hash(key);
   for (n = 0; n < PGXP_PICTURE_SLOTS; n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      pgxp_picture_entry *e = &t->entries[i];
      if ((e->gen & ~PGXP_PICTURE_AMBIGUOUS) != t->gen)
      {
         if (t->count >= PGXP_PICTURE_FULL)
            return;
         e->key = key;
         e->gen = t->gen;
         e->x   = x;
         e->y   = y;
         e->z   = z;
         t->count++;
         return;
      }
      if (e->key == key)
      {
         if (e->x != x || e->y != y || e->z != z)
            e->gen |= PGXP_PICTURE_AMBIGUOUS;
         return;
      }
   }
}

/* The GPU is sent a picture: the vertices made since become the ones it
 * is drawn with, and the other table is emptied for the next picture.
 * Without a vertex since the last, nothing changes (a game sending more
 * than one list for a picture) */
static void pgxp_picture_end(pgxp_picture_state *s)
{
   if (!s->table[s->build].entries || !s->table[s->build].count)
      return;
   s->build ^= 1u;
   pgxp_picture_empty(&s->table[s->build]);
}

/* A picture begins anew (PATCH_MANAGER_GEOMETRY_PORT): the vertices made
 * since the last picture was sent are not its own */
static void pgxp_picture_begin(pgxp_picture_state *s)
{
   if (s->table[s->build].entries)
      pgxp_picture_empty(&s->table[s->build]);
}

/* The precise vertex of a vertex word of the picture being drawn: 0 where
 * the table has none for it or it is ambiguous */
static int pgxp_picture_get(const pgxp_picture_state *s, uint32_t key,
      float *x, float *y, float *z)
{
   const pgxp_picture_table *t = &s->table[s->build ^ 1u];
   uint32_t i, n;
   if (!t->entries)
      return 0;
   i = pgxp_picture_hash(key);
   for (n = 0; n < PGXP_PICTURE_SLOTS; n++, i = (i + 1) & (PGXP_PICTURE_SLOTS - 1))
   {
      const pgxp_picture_entry *e = &t->entries[i];
      if ((e->gen & ~PGXP_PICTURE_AMBIGUOUS) != t->gen)
         return 0;
      if (e->key == key)
      {
         if (e->gen & PGXP_PICTURE_AMBIGUOUS)
            return 0;
         *x = e->x;
         *y = e->y;
         *z = e->z;
         return 1;
      }
   }
   return 0;
}

#endif
