/* The land PATCH_MANAGER_TERRAIN_PORT draws (patch_manager_terrain.h): the
 * world of Final Fantasy VII, from its file on the disc.
 *
 * The file is blocks of 0xB800 bytes, each of 4 by 4 tiles: 16 offsets,
 * then each tile packed (LZSS32): its counts of triangles and points (two
 * halfwords), a triangle 12 bytes (three points' numbers and what it is to
 * walk on; three corners in the texture, two bytes each; the texture's
 * number, its low 9 bits), a point 8 (x, height, z, 0: halfwords), a
 * normal 8. A tile is 8192 units wide, the world 9 blocks by 7, round both
 * ways. Blocks past those are put in the place of six of them as the story
 * goes on.
 *
 * Integers only: the same picture on every machine. */
#include <stdlib.h>
#include <string.h>

#include <retro_endianness.h>

#include "patch_manager.h"
#include "patch_manager_terrain.h"
#include "patch_manager_unpack.h"

/* the segments of the processor's are one memory */
#define TR_ADDRESS   0x1FFFFFFCu

#define TR_BLOCK     0xB800u
#define TR_BLOCKS    69u
#define TR_ACROSS    36
#define TR_DOWN      28
#define TR_TILE      8192
#define TR_RINGS     64u
/* a tile's most (the file's: 207 triangles, 120 points) */
#define TR_TRIANGLES 256u
#define TR_UNPACKED  (4u + 256u * (12u + 16u))

#define TR_PACKET    40u       /* bytes: a tag and nine words */
#define TR_KEYS      8192u     /* depths told apart, 16 units each */
/* the round world's height is known at every 4 Mi of a distance's square,
 * as far as the world is wide */
#define TR_ROUND_BITS 22
#define TR_ROUNDS    20736
#define TR_NEAR      200       /* what is nearer is cut off */
#define TR_FINE      20000     /* what is further is seen small */
/* the ordering table: an entry 16 units of depth as the game has it, and
 * past TR_EVEN the rest of the way to the sky's entry (2500) */
#define TR_EVEN      36000
#define TR_EVEN_LAST (TR_EVEN >> 4)
#define TR_LAST      2490
#define TR_ENTRIES   4096u
#define TR_OWN       0x20800u  /* the game's room for a frame's packets */
/* the game's drawing area, and what a corner may be from it */
#define TR_WIDTH     320
#define TR_HEIGHT    240
#define TR_REACH     1000
#define TR_SIDES     5

#define RD(a)     (m->read32(m->user, (a) & TR_ADDRESS))
#define WR(a, v)  (m->write32(m->user, (a) & TR_ADDRESS, (v)))
#define ARG(i)    RD(req + 4u * (uint32_t)(i))
#define OUT(i, v) WR(req + 4u * (uint32_t)(i), (v))

typedef struct tr_tile
{
   const uint8_t *triangles;
   const uint8_t *points;
   const uint8_t *normals;
   unsigned num_triangles;
   unsigned num_points;
   int low, high;
} tr_tile_t;

/* A tile in the view, from the place seen, and the next as far off */
typedef struct tr_place
{
   const tr_tile_t *tile;
   int32_t x, z;
   uint32_t next;
   uint32_t number;        /* its x and z in the world, 16 bits each */
} tr_place_t;

/* A corner: where it is seen from the view (20.12), on the screen (16.16),
 * its colour and its place in the texture */
typedef struct tr_corner
{
   int32_t x, y, z;
   int32_t sx, sy;
   int32_t rgb[3];
   int32_t uv[2];
} tr_corner_t;

/* What a file of the disc's was unpacked to, kept until another is asked
 * for: no part of the console's state, it is made again from the disc */
static struct
{
   uint32_t sector;
   uint32_t bytes;
   int none;                /* that file is not one */
   uint8_t *data;
   tr_tile_t tile[TR_BLOCKS * 16u];
   uint32_t *next;         /* packets of the same depth, a number each */
   uint32_t room;
   uint32_t head[TR_KEYS];
   tr_place_t place[TR_ACROSS * TR_DOWN];
   int16_t swing[256][3];   /* how far a tile's points have swung */
   tr_corner_t corner[256]; /* the tile's being drawn */
   int32_t bend, round;     /* what down is for */
   int32_t down[TR_ROUNDS + 1];
} tr;

typedef struct tr_draw
{
   const pm_terrain_mem_t *m;
   int64_t ofx, ofy, h;
   int64_t hx;             /* h by the scale of a wider picture */
   uint8_t *to;            /* the packets' memory, lent */
   uint32_t at, end;       /* the next packet, and past the last */
   uint32_t first;
   uint32_t drawn, left;
   uint32_t clut, page;
} tr_draw_t;

static int tr_s16(const uint8_t *p)
{
   return (int16_t)(uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t tr_u32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

uint32_t pm_terrain_ops(void)
{
   if (tr.none)
      return 0;
   return (1u << PATCH_MANAGER_TERRAIN_DRAW)
      | (1u << PATCH_MANAGER_TERRAIN_BEND)
      | (1u << PATCH_MANAGER_TERRAIN_HORIZON);
}

void pm_terrain_free(void)
{
   free(tr.data);
   free(tr.next);
   memset(&tr, 0, sizeof(tr));
}

/* The file unpacked. Nothing is kept of one that is not whole */
static int tr_load(const pm_terrain_mem_t *m, uint32_t sector, uint32_t bytes)
{
   uint8_t *file, *unpacked;
   size_t total = 0;
   unsigned i;

   if (tr.sector == sector && tr.bytes == bytes && (tr.data || tr.none))
      return !tr.none;
   pm_terrain_free();
   if (bytes < TR_BLOCKS * TR_BLOCK || bytes > 0x1000000u)
      return 0;
   bytes    = TR_BLOCKS * TR_BLOCK;
   file     = (uint8_t *)malloc(bytes);
   unpacked = (uint8_t *)malloc((size_t)TR_BLOCKS * 16u * TR_UNPACKED);
   if (!file || !unpacked || !m->disc(m->user, sector, bytes, file))
      goto fail;
   for (i = 0; i < TR_BLOCKS * 16u; i++)
   {
      const uint8_t *block = file + (i / 16u) * TR_BLOCK;
      uint32_t offset      = tr_u32(block + (i % 16u) * 4u);
      uint8_t *p           = unpacked + total;
      tr_tile_t *t         = &tr.tile[i];
      size_t size, used    = 0;
      unsigned k;
      if (offset >= TR_BLOCK - 8u)
         goto fail;
      size = pm_unpack_lzss32(block + offset, TR_BLOCK - offset, p,
            TR_UNPACKED, &used);
      if (size < 4u)
         goto fail;
      t->num_triangles = (unsigned)(p[0] | (p[1] << 8));
      t->num_points    = (unsigned)(p[2] | (p[3] << 8));
      if (t->num_points > 256u || t->num_triangles > TR_TRIANGLES
            || 4u + t->num_triangles * 12u + t->num_points * 16u > size)
         goto fail;
      t->triangles = p + 4;
      t->points    = t->triangles + t->num_triangles * 12u;
      t->normals   = t->points + t->num_points * 8u;
      for (k = 0; k < t->num_points; k++)
      {
         int y = tr_s16(t->points + k * 8u + 2u);
         if (!k || y < t->low)
            t->low = y;
         if (!k || y > t->high)
            t->high = y;
      }
      for (k = 0; k < t->num_triangles; k++)
         if (     t->triangles[k * 12u]      >= t->num_points
               || t->triangles[k * 12u + 1u] >= t->num_points
               || t->triangles[k * 12u + 2u] >= t->num_points)
            goto fail;
      total += (size + 3u) & ~(size_t)3u;
   }
   free(file);
   tr.data   = unpacked;
   tr.sector = sector;
   tr.bytes  = bytes;
   return 1;
fail:
   free(file);
   free(unpacked);
   memset(&tr, 0, sizeof(tr));
   /* not to be read again at every picture */
   tr.sector = sector;
   tr.bytes  = bytes;
   tr.none   = 1;
   return 0;
}

/* The block in a place of the world, the story that far on */
static unsigned tr_block(unsigned place, uint32_t story)
{
   static const uint8_t other[6][3] = {
      /* the place, the block, from which step of the story on */
      {50, 63, 1}, {41, 64, 2}, {42, 65, 2}, {60, 66, 3}, {47, 67, 4},
      {48, 68, 4}
   };
   unsigned i;
   for (i = 0; i < 6; i++)
      if (place == other[i][0] && story >= other[i][2]
            && story < 0x100u)
         return other[i][1];
   return place;
}

static uint32_t tr_root(uint32_t v)
{
   uint32_t r = 0, b = 1u << 30;
   while (b > v)
      b >>= 2;
   for (; b; b >>= 2)
   {
      if (v >= r + b)
      {
         v -= r + b;
         r  = (r >> 1) + b;
      }
      else
         r >>= 1;
   }
   return r;
}

/* How far down (24.8) a round world is at the square of a distance */
static int32_t tr_round(uint64_t square, int32_t bend, int32_t round)
{
   /* the root in 20.4 */
   uint64_t d;
   if (round <= 0 || square <= (uint64_t)((int64_t)bend * bend))
      return 0;
   if (square < (1u << 24))
      d = tr_root((uint32_t)square << 8);
   else if (square < ((uint64_t)1 << 32))
      d = (uint64_t)tr_root((uint32_t)square) << 4;
   else
      d = (uint64_t)tr_root((uint32_t)(square >> 8 < 0xFFFFFFFFu
               ? square >> 8 : 0xFFFFFFFFu)) << 8;
   d = (d - ((uint64_t)bend << 4)) * 256u / (uint32_t)round; /* 20.12 */
   if (d > 0x7FFFFFu)
      d = 0x7FFFFFu;
   return (int32_t)((d * d) >> 16);
}

/* The same between the squares it is known at */
static void tr_rounds(int32_t bend, int32_t round)
{
   uint32_t i;
   if (tr.bend == bend && tr.round == round)
      return;
   for (i = 0; i <= TR_ROUNDS; i++)
      tr.down[i] = tr_round((uint64_t)i << TR_ROUND_BITS, bend, round);
   tr.bend  = bend;
   tr.round = round;
}

/* How far down the land is at x, z from under the view: a round world, but
 * for what is near, which is as it is. Further off than the world is wide
 * it goes down no more */
static int32_t tr_drop(int64_t x, int64_t z)
{
   uint64_t d = (uint64_t)(x * x + z * z);
   uint32_t i = (uint32_t)(d >> TR_ROUND_BITS), a;
   if (d >= (uint64_t)TR_ROUNDS << TR_ROUND_BITS)
      return tr.down[TR_ROUNDS] >> 8;
   a = (uint32_t)(d >> (TR_ROUND_BITS - 12)) & 0xFFFu;
   return (int32_t)(tr.down[i]
         + (((int64_t)(tr.down[i + 1] - tr.down[i]) * a) >> 12)) >> 8;
}

static void tr_project(const tr_draw_t *d, tr_corner_t *c)
{
   int64_t x = d->ofx + c->x * d->hx / c->z;
   int64_t y = d->ofy + ((c->y * d->h) * 65536) / c->z;
   const int64_t most = 0x7fffffff;
   c->sx = (int32_t)(x < -most ? -most : x > most ? most : x);
   c->sy = (int32_t)(y < -most ? -most : y > most ? most : y);
}

/* The corner num / den of the way from a to b */
static void tr_part(const tr_draw_t *d, const tr_corner_t *a,
      const tr_corner_t *b, int64_t num, int64_t den, tr_corner_t *c)
{
   unsigned i;
   c->x = a->x + (int32_t)(((int64_t)b->x - a->x) * num / den);
   c->y = a->y + (int32_t)(((int64_t)b->y - a->y) * num / den);
   c->z = a->z + (int32_t)(((int64_t)b->z - a->z) * num / den);
   for (i = 0; i < 3; i++)
      c->rgb[i] = a->rgb[i] + (int32_t)((b->rgb[i] - a->rgb[i]) * num / den);
   for (i = 0; i < 2; i++)
      c->uv[i]  = a->uv[i] + (int32_t)((b->uv[i] - a->uv[i]) * num / den);
   tr_project(d, c);
}

static int32_t tr_least(int32_t a, int32_t b, int32_t c)
{
   if (b < a)
      a = b;
   return c < a ? c : a;
}

static int32_t tr_most(int32_t a, int32_t b, int32_t c)
{
   if (b > a)
      a = b;
   return c > a ? c : a;
}

/* Whether a triangle is seen from the front, as the GTE's NCLIP has it: by
 * its corners on the whole pixels the GPU draws it with. The land being one
 * piece, those cover it without a gap whatever the corners are rounded to,
 * and the ones that come to a line, most of what is far off, are none. Where
 * the exact corners are drawn too, the same by those */
static int tr_faces(const tr_draw_t *d, const tr_corner_t *a,
      const tr_corner_t *b, const tr_corner_t *c)
{
   const int64_t ax = a->sx >> 16, ay = a->sy >> 16;
   if (((b->sx >> 16) - ax) * ((c->sy >> 16) - ay)
         - ((c->sx >> 16) - ax) * ((b->sy >> 16) - ay) > 0)
      return 1;
   return d->m->corner
      && (((int64_t)b->sx - a->sx) >> 8) * (((int64_t)c->sy - a->sy) >> 8)
      - (((int64_t)c->sx - a->sx) >> 8) * (((int64_t)b->sy - a->sy) >> 8) > 0;
}

static void tr_emit(tr_draw_t *d, const tr_corner_t *const *c)
{
   const pm_terrain_mem_t *m = d->m;
   uint32_t a = d->at, n = (a - d->first) / TR_PACKET, key;
   int64_t z  = c[0]->z;
   unsigned i;
   if (a + TR_PACKET > d->end)
   {
      d->left++;
      return;
   }
   if (c[1]->z > z)
      z = c[1]->z;
   if (c[2]->z > z)
      z = c[2]->z;
   key = (uint32_t)(z >> 16);
   if (key >= TR_KEYS)
      key = TR_KEYS - 1u;
   for (i = 0; i < 3; i++)
   {
      uint32_t at = a + 4u + i * 12u;
      uint8_t *to = d->to + (at - d->first);
      uint32_t xy = ((uint32_t)(c[i]->sx >> 16) & 0xFFFFu)
         | ((uint32_t)(c[i]->sy >> 16) << 16);
      uint32_t t  = (uint32_t)c[i]->uv[0] | ((uint32_t)c[i]->uv[1] << 8);
      uint32_t rgb = (uint32_t)c[i]->rgb[0] | ((uint32_t)c[i]->rgb[1] << 8)
         | ((uint32_t)c[i]->rgb[2] << 16);
      if (i == 0)
      {
         rgb |= 0x34000000u;
         t   |= d->clut << 16;
      }
      else if (i == 1)
         t   |= d->page << 16;
      retro_set_unaligned_32le(to, rgb);
      retro_set_unaligned_32le(to + 4, xy);
      retro_set_unaligned_32le(to + 8, t);
      if (m->corner)
         m->corner(m->user, at + 4u, xy, c[i]->sx, c[i]->sy,
               (int32_t)(c[i]->z >> 12));
   }
   tr.next[n]   = tr.head[key];
   tr.head[key] = n + 1u;
   d->at        = a + TR_PACKET;
   d->drawn++;
}

/* A triangle in front of the view. One the GPU would not draw, its corners
 * too far off or from each other, is cut in two across its longest side */
static void tr_triangle(tr_draw_t *d, const tr_corner_t *a,
      const tr_corner_t *b, const tr_corner_t *c, unsigned deep)
{
   const tr_corner_t *p[3];
   const int32_t one = 1 << 16;
   int32_t left, right, top, bottom;

   left   = tr_least(a->sx, b->sx, c->sx);
   right  = tr_most(a->sx, b->sx, c->sx);
   top    = tr_least(a->sy, b->sy, c->sy);
   bottom = tr_most(a->sy, b->sy, c->sy);
   if (right < 0 || left >= TR_WIDTH * one || bottom < 0
         || top >= TR_HEIGHT * one)
      return;
   if (left < -TR_REACH * one || right > TR_REACH * one
         || top < -TR_REACH * one || bottom > TR_REACH * one
         || (right >> 16) - (left >> 16) > 1023
         || (bottom >> 16) - (top >> 16) > 511)
   {
      tr_corner_t h;
      int64_t ab = 0, bc = 0, ca = 0, v;
      if (deep >= 8)
         return;
      v = ((int64_t)b->x - a->x) >> 12; ab += v * v;
      v = ((int64_t)b->y - a->y) >> 12; ab += v * v;
      v = ((int64_t)b->z - a->z) >> 12; ab += v * v;
      v = ((int64_t)c->x - b->x) >> 12; bc += v * v;
      v = ((int64_t)c->y - b->y) >> 12; bc += v * v;
      v = ((int64_t)c->z - b->z) >> 12; bc += v * v;
      v = ((int64_t)a->x - c->x) >> 12; ca += v * v;
      v = ((int64_t)a->y - c->y) >> 12; ca += v * v;
      v = ((int64_t)a->z - c->z) >> 12; ca += v * v;
      if (ab >= bc && ab >= ca)
      {
         tr_part(d, a, b, 1, 2, &h);
         tr_triangle(d, a, &h, c, deep + 1);
         tr_triangle(d, &h, b, c, deep + 1);
      }
      else if (bc >= ca)
      {
         tr_part(d, b, c, 1, 2, &h);
         tr_triangle(d, a, b, &h, deep + 1);
         tr_triangle(d, a, &h, c, deep + 1);
      }
      else
      {
         tr_part(d, c, a, 1, 2, &h);
         tr_triangle(d, a, b, &h, deep + 1);
         tr_triangle(d, &h, b, c, deep + 1);
      }
      return;
   }
   p[0] = a;
   p[1] = b;
   p[2] = c;
   tr_emit(d, p);
}

/* What of a triangle is in front of the view */
static void tr_cut(tr_draw_t *d, const tr_corner_t *const *c)
{
   const int64_t near_z = (int64_t)TR_NEAR << 12;
   tr_corner_t made[2];
   const tr_corner_t *out[4];
   unsigned i, n = 0, k = 0;
   for (i = 0; i < 3; i++)
   {
      const tr_corner_t *a = c[i], *b = c[(i + 1) % 3];
      if (a->z >= near_z)
         out[n++] = a;
      if ((a->z >= near_z) != (b->z >= near_z))
      {
         tr_part(d, a, b, near_z - a->z,
               (int64_t)b->z - a->z, &made[k]);
         out[n++] = &made[k++];
      }
   }
   if (n < 3)
      return;
   if (tr_faces(d, out[0], out[1], out[2]))
      tr_triangle(d, out[0], out[1], out[2], 0);
   if (n == 4 && tr_faces(d, out[0], out[2], out[3]))
      tr_triangle(d, out[0], out[2], out[3], 0);
}

static void tr_light(const pm_terrain_gte_t *g, const uint8_t *n,
      int32_t *rgb)
{
   int32_t ir[3], i;
   int v[3];
   for (i = 0; i < 3; i++)
      v[i] = tr_s16(n + i * 2);
   for (i = 0; i < 3; i++)
   {
      int64_t s = ((int64_t)g->light[i * 3] * v[0]
            + (int64_t)g->light[i * 3 + 1] * v[1]
            + (int64_t)g->light[i * 3 + 2] * v[2]) >> 12;
      ir[i] = s < 0 ? 0 : s > 0x7fff ? 0x7fff : (int32_t)s;
   }
   for (i = 0; i < 3; i++)
   {
      int64_t s = (((int64_t)g->back[i] << 12)
            + (int64_t)g->colour[i * 3] * ir[0]
            + (int64_t)g->colour[i * 3 + 1] * ir[1]
            + (int64_t)g->colour[i * 3 + 2] * ir[2]) >> 16;
      rgb[i] = s < 0 ? 0 : s > 255 ? 255 : (int32_t)s;
   }
}

typedef struct tr_view
{
   int32_t r[9];
   int32_t t[3];
   int64_t eye_x, eye_z;     /* under the view, from the place seen */
   int64_t eye_y;            /* its height */
   /* where the sea ends: how far, and how steep the way down to it (16.16) */
   int64_t horizon, down;
   /* the sides of what is seen, their normals in the view and how far one
    * unit of the land's three ways goes along them */
   int64_t side[TR_SIDES][3], reach[TR_SIDES][3];
} tr_view_t;

/* The way down to the sea bent by the world is the least steep where it
 * ends */
static void tr_horizon(tr_view_t *v, int64_t reach)
{
   int64_t d;
   v->horizon = reach;
   v->down    = -((int64_t)1 << 40);
   for (d = 1024; d <= reach; d += 1024)
   {
      int64_t e = -(v->eye_y + tr_drop(d, 0)) * 65536 / d;
      if (e <= v->down)
         continue;
      v->down    = e;
      v->horizon = d;
   }
}

static void tr_view_read(const pm_terrain_mem_t *m, uint32_t req,
      tr_view_t *v)
{
   uint32_t a = ARG(PM_TERRAIN_VIEW), b = ARG(PM_TERRAIN_SHIFT);
   unsigned i;
   for (i = 0; i < 9; i++)
      v->r[i] = (int16_t)(uint16_t)(RD(a + (i / 2u) * 4u) >> ((i & 1u) * 16u));
   for (i = 0; i < 3; i++)
      v->t[i] = (int32_t)RD(b + i * 4u);
   v->eye_x = -(((int64_t)v->r[0] * v->t[0] + (int64_t)v->r[3] * v->t[1]
            + (int64_t)v->r[6] * v->t[2]) >> 12);
   v->eye_z = -(((int64_t)v->r[2] * v->t[0] + (int64_t)v->r[5] * v->t[1]
            + (int64_t)v->r[8] * v->t[2]) >> 12);
   v->eye_y = -(((int64_t)v->r[1] * v->t[0] + (int64_t)v->r[4] * v->t[1]
            + (int64_t)v->r[7] * v->t[2]) >> 12)
      + (int32_t)ARG(PM_TERRAIN_HEIGHT);
   tr_rounds((int32_t)ARG(PM_TERRAIN_BEND), (int32_t)ARG(PM_TERRAIN_ROUND));
}

/* x, y, z from the place seen, as the view has it (20.12: 32 bits hold it
 * for all of the world) */
static void tr_seen(const tr_view_t *v, int32_t x, int32_t y, int32_t z,
      tr_corner_t *c)
{
   c->x = v->r[0] * x + v->r[1] * y + v->r[2] * z + v->t[0] * 4096;
   c->y = v->r[3] * x + v->r[4] * y + v->r[5] * z + v->t[1] * 4096;
   c->z = v->r[6] * x + v->r[7] * y + v->r[8] * z + v->t[2] * 4096;
}

static void tr_sides(const tr_draw_t *d, tr_view_t *v)
{
   const int64_t hx = d->hx >> 16, left = d->ofx >> 16, up = d->ofy >> 16;
   unsigned i, k;
   memset(v->side, 0, sizeof(v->side));
   v->side[0][0] = hx;
   v->side[0][2] = left;
   v->side[1][0] = -hx;
   v->side[1][2] = TR_WIDTH - left;
   v->side[2][1] = d->h;
   v->side[2][2] = up;
   v->side[3][1] = -d->h;
   v->side[3][2] = TR_HEIGHT - up;
   v->side[4][2] = 1;
   for (i = 0; i < TR_SIDES; i++)
      for (k = 0; k < 3; k++)
      {
         int64_t a = v->side[i][0] * v->r[k] + v->side[i][1] * v->r[3 + k]
            + v->side[i][2] * v->r[6 + k];
         v->reach[i][k] = a < 0 ? -a : a;
      }
}

/* Whether a tile, the box it is bent in, is in the view */
static int tr_in_view(const tr_view_t *v, const tr_tile_t *t, int32_t x,
      int32_t z, int32_t height)
{
   const int64_t half = TR_TILE / 2;
   int64_t ex = x + half - v->eye_x, ez = z + half - v->eye_z;
   int64_t top, low, tall, from, up;
   tr_corner_t c;
   unsigned i;
   /* its nearest and its furthest place from under the view */
   if (ex < 0)
      ex = -ex;
   if (ez < 0)
      ez = -ez;
   top  = t->high - tr_drop(ex > half ? ex - half : 0,
         ez > half ? ez - half : 0);
   low  = t->low - tr_drop(ex + half, ez + half);
   tall = (top - low) / 2 + 2;
   tr_seen(v, (int32_t)(x + half), (int32_t)((top + low) / 2 - height),
         (int32_t)(z + half), &c);
   for (i = 0; i < TR_SIDES; i++)
      if (c.x * v->side[i][0] + c.y * v->side[i][1] + c.z * v->side[i][2]
            + v->reach[i][0] * (half + 2) + v->reach[i][1] * tall
            + v->reach[i][2] * (half + 2)
            < (i == 4 ? (int64_t)TR_NEAR << 12 : 0))
         return 0;
   /* past the end of the sea, what is not high enough to be seen over it
    * (5820: half a tile's corner to corner) */
   from = (int64_t)tr_root((uint32_t)((ex / 8) * (ex / 8)
            + (ez / 8) * (ez / 8))) * 8 - 5820;
   if (from <= v->horizon)
      return 1;
   up = top - v->eye_y;
   return up * 65536 / (up < 0 ? from + 2 * 5820 : from) >= v->down;
}

/* Which sides of what is seen a point is past, before it is put on the
 * screen, which most need not be; 16 behind the view */
#define TR_BEHIND  16u
#define TR_NOT_PUT 32u
#define TR_ALL     31u
static unsigned tr_past(const tr_view_t *v, const tr_corner_t *c)
{
   if (c->z < TR_NEAR << 12)
      return TR_BEHIND;
   return TR_NOT_PUT
      | (c->x * v->side[0][0] + c->z * v->side[0][2] < 0)
      | (unsigned)(c->x * v->side[1][0] + c->z * v->side[1][2] < 0) << 1
      | (unsigned)(c->y * v->side[2][1] + c->z * v->side[2][2] < 0) << 2
      | (unsigned)(c->y * v->side[3][1] + c->z * v->side[3][2] < 0) << 3;
}

static void tr_tile_draw(tr_draw_t *d, const pm_terrain_gte_t *g,
      const tr_view_t *v, const tr_place_t *at, int32_t height,
      uint32_t textures, const int16_t (*swing)[3])
{
   const tr_tile_t *t = at->tile;
   const pm_terrain_mem_t *m = d->m;
   const int32_t far_z = TR_FINE << 12;
   tr_corner_t *p = tr.corner;
   uint8_t lit[256], past[256];
   uint32_t last = ~0u, word = 0;
   unsigned i, k;

   for (i = 0; i < t->num_points; i++)
   {
      const uint8_t *q = t->points + i * 8u;
      int32_t wx = at->x + tr_s16(q), wz = at->z + tr_s16(q + 4);
      int32_t wy = tr_s16(q + 2);
      if (swing)
      {
         wx += swing[i][0];
         wy += swing[i][1];
         wz += swing[i][2];
      }
      tr_seen(v, wx, wy - height - tr_drop(wx - v->eye_x, wz - v->eye_z),
            wz, &p[i]);
      lit[i]  = 0;
      past[i] = (uint8_t)tr_past(v, &p[i]);
   }
   for (i = 0; i < t->num_triangles; i++)
   {
      const uint8_t *q = t->triangles + i * 12u;
      const tr_corner_t *c[3];
      tr_corner_t with[3];
      uint32_t texture;
      unsigned behind;
      if (past[q[0]] & past[q[1]] & past[q[2]] & TR_ALL)
         continue;
      behind = past[q[0]] | past[q[1]] | past[q[2]];
      if (behind & TR_NOT_PUT)
         for (k = 0; k < 3; k++)
            if (past[q[k]] & TR_NOT_PUT)
            {
               tr_project(d, &p[q[k]]);
               past[q[k]] &= TR_ALL;
            }
      behind &= TR_BEHIND;
      if (!behind && !tr_faces(d, &p[q[0]], &p[q[1]], &p[q[2]]))
         continue;
      texture = tr_u32(q + 8) >> 16 & 0x1FFu;
      if (texture != last)
      {
         last = texture;
         word = RD(textures + texture * 4u);
      }
      /* (its low half its CLUT, the high its page) */
      d->clut = word & 0xFFFFu;
      d->page = word >> 16;
      for (k = 0; k < 3; k++)
      {
         if (!lit[q[k]])
         {
            tr_light(g, t->normals + q[k] * 8u, p[q[k]].rgb);
            lit[q[k]] = 1;
         }
         with[k]       = p[q[k]];
         with[k].uv[0] = q[4u + k * 2u];
         with[k].uv[1] = q[5u + k * 2u];
         c[k]          = &with[k];
      }
      /* The GPU's steps from corner to corner end a little past them in a
       * small triangle: one far off stays a texel inside its part of the
       * texture's page, whose neighbours are other lands' */
      if (!behind && p[q[0]].z > far_z && p[q[1]].z > far_z
            && p[q[2]].z > far_z)
         for (k = 0; k < 2; k++)
         {
            int32_t low  = tr_least(with[0].uv[k], with[1].uv[k],
                  with[2].uv[k]);
            int32_t high = tr_most(with[0].uv[k], with[1].uv[k],
                  with[2].uv[k]);
            unsigned j;
            if (high - low < 4)
               continue;
            for (j = 0; j < 3; j++)
               with[j].uv[k] += (with[j].uv[k] == low)
                  - (with[j].uv[k] == high);
         }
      if (behind)
         tr_cut(d, c);
      else
         tr_triangle(d, c[0], c[1], c[2], 0);
   }
}

/* The points of the tile that swings: each turned about a place 20000 up */
static uint32_t tr_swings(const pm_terrain_mem_t *m, uint32_t req,
      uint32_t story)
{
   uint32_t number = ARG(PM_TERRAIN_SWING), at = ARG(PM_TERRAIN_SWING_AT);
   unsigned x = number & 0xFFFFu, z = number >> 16, i, k;
   const tr_tile_t *t;
   if (x >= TR_ACROSS || z >= TR_DOWN)
      return ~0u;
   t = &tr.tile[tr_block(z / 4u * 9u + x / 4u, story) * 16u + (z % 4u) * 4u
      + x % 4u];
   memset(tr.swing, 0, sizeof(tr.swing));
   for (i = 0; i < 12; i++)
   {
      unsigned n = RD((at + i) & ~3u) >> ((at + i) % 4u * 8u) & 0xFFu;
      int32_t y;
      if (n >= t->num_points)
         break;
      y = tr_s16(t->points + n * 8u + 2u) - 20000;
      for (k = 0; k < 3; k++)
         tr.swing[n][k] = (int16_t)(((int32_t)ARG(PM_TERRAIN_SWING_X + k) * y
                  >> 12) - (k == 1 ? y : 0));
   }
   return number;
}

static int tr_terrain(const pm_terrain_mem_t *m, const pm_terrain_gte_t *g,
      uint32_t req)
{
   uint32_t table = ARG(PM_TERRAIN_TABLE), story = ARG(PM_TERRAIN_STORY);
   uint32_t room = ARG(PM_TERRAIN_ROOM), own, own_len, key;
   int32_t x = (int32_t)ARG(PM_TERRAIN_X), z = (int32_t)ARG(PM_TERRAIN_Z);
   int32_t height = (int32_t)ARG(PM_TERRAIN_HEIGHT);
   int64_t reach = (int32_t)ARG(PM_TERRAIN_FAR);
   uint32_t textures = ARG(PM_TERRAIN_TEXTURES);
   int32_t px, pz, dx, dz;
   uint32_t ring[TR_RINGS], tiles = 0, swings, i;
   tr_draw_t d;
   tr_view_t v;

   if (!tr_load(m, ARG(PM_TERRAIN_SECTOR), ARG(PM_TERRAIN_BYTES)))
      return 0;
   if (room / TR_PACKET > 0x10000u || !g->h || reach <= 0)
      return 0;
   if (tr.room < room / TR_PACKET)
   {
      free(tr.next);
      tr.next = (uint32_t *)malloc((size_t)(room / TR_PACKET)
            * sizeof(*tr.next));
      tr.room = tr.next ? room / TR_PACKET : 0;
      if (!tr.next)
         return 0;
   }
   memset(&d, 0, sizeof(d));
   memset(tr.head, 0, sizeof(tr.head));
   d.m     = m;
   d.ofx   = g->ofx;
   d.ofy   = g->ofy;
   d.h     = g->h;
   d.hx    = (int64_t)g->h * g->aspect;
   d.first = d.at = ARG(PM_TERRAIN_BUFFER);
   d.end   = d.first + room;
   d.to    = m->lend(m->user, d.first & TR_ADDRESS, room);
   if (!d.to)
      return 0;
   tr_view_read(m, req, &v);
   tr_horizon(&v, reach);
   tr_sides(&d, &v);
   swings = tr_swings(m, req, story);

   px = x >= 0 ? x / TR_TILE : -((TR_TILE - 1 - x) / TR_TILE);
   pz = z >= 0 ? z / TR_TILE : -((TR_TILE - 1 - z) / TR_TILE);
   /* the whole world once, the tile seen in the middle of it; the nearest
    * tiles first, so the furthest are the ones there may be no room for */
   for (i = 0; i < TR_RINGS; i++)
      ring[i] = 0;
   for (dz = -TR_DOWN / 2; dz < TR_DOWN / 2; dz++)
      for (dx = -TR_ACROSS / 2; dx < TR_ACROSS / 2; dx++, tiles++)
      {
         int32_t wx = dx * TR_TILE - (x - px * TR_TILE);
         int32_t wz = dz * TR_TILE - (z - pz * TR_TILE);
         int64_t ex = wx + TR_TILE / 2 - v.eye_x;
         int64_t ez = wz + TR_TILE / 2 - v.eye_z;
         unsigned tx, tz, block;
         tr_place_t *t = &tr.place[tiles];
         ex = ex * ex + ez * ez;
         if (ex > reach * reach)
            continue;
         tx    = (unsigned)((px + dx + TR_ACROSS * 4) % TR_ACROSS);
         tz    = (unsigned)((pz + dz + TR_DOWN * 4) % TR_DOWN);
         block = tr_block(tz / 4u * 9u + tx / 4u, story);
         t->x    = wx;
         t->z    = wz;
         t->number = tx | (uint32_t)tz << 16;
         t->tile = &tr.tile[block * 16u + (tz % 4u) * 4u + tx % 4u];
         if (!tr_in_view(&v, t->tile, wx, wz, height))
            continue;
         i       = tr_root((uint32_t)(ex >> 14)) >> 4;  /* 2048 units each */
         if (i >= TR_RINGS)
            i = TR_RINGS - 1u;
         t->next = ring[i];
         ring[i] = tiles + 1u;
      }
   for (i = 0; i < TR_RINGS; i++)
      for (tiles = ring[i]; tiles; tiles = tr.place[tiles - 1u].next)
      {
         const tr_place_t *t = &tr.place[tiles - 1u];
         tr_tile_draw(&d, g, &v, t, height, textures,
               t->number == swings ? (const int16_t (*)[3])tr.swing : NULL);
      }

   /* The game's own packets of the land, the last put into the table and
    * so the first of their entries, left out. (Their lengths and commands
    * are the game's from when it began: it writes them once) */
   own     = ARG(PM_TERRAIN_OWN) & 0xFFFFFFu;
   own_len = (ARG(PM_TERRAIN_OWN_END) & 0xFFFFFFu) - own;
   if (own_len && own_len <= TR_OWN)
      for (key = 0; key < TR_ENTRIES; key++)
      {
         uint32_t link = RD(table + key * 4u), next = link & 0xFFFFFFu;
         uint32_t most = own_len / TR_PACKET;
         if (next - own >= own_len)
            continue;
         while (next - own < own_len && most--)
            next = RD(next) & 0xFFFFFFu;
         WR(table + key * 4u, (link & 0xFF000000u) | next);
      }

   /* the nearest first, each put before what its entry has: the furthest
    * of an entry is drawn first */
   for (key = 0; key < TR_KEYS; key++)
   {
      uint32_t n = tr.head[key], entry, at, link;
      if (!n)
         continue;
      entry = key <= TR_EVEN_LAST ? key : TR_EVEN_LAST
         + (uint32_t)((uint64_t)(key - TR_EVEN_LAST)
               * (TR_LAST - TR_EVEN_LAST) / (TR_KEYS - TR_EVEN_LAST));
      at    = table + entry * 4u;
      link  = RD(at);
      for (; n; n = tr.next[n - 1u])
      {
         uint32_t p = d.first + (n - 1u) * TR_PACKET;
         retro_set_unaligned_32le(d.to + (n - 1u) * TR_PACKET,
               9u << 24 | (link & 0xFFFFFFu));
         link = (link & 0xFF000000u) | (p & 0xFFFFFFu);
      }
      WR(at, link);
   }
   OUT(PM_TERRAIN_DRAWN, d.drawn);
   OUT(PM_TERRAIN_LEFT, d.left);
   return 1;
}

/* The line of the screen the sea ends at ahead */
static int tr_sea_end(const pm_terrain_mem_t *m, const pm_terrain_gte_t *g,
      uint32_t req, int32_t *line)
{
   tr_view_t v;
   int64_t ahead, x, z, across, deep, y;
   tr_view_read(m, req, &v);
   tr_horizon(&v, (int32_t)ARG(PM_TERRAIN_FAR));
   /* ahead along the land, 1 long (20.12), and the way down to there */
   ahead = tr_root((uint32_t)(v.r[6] * v.r[6] + v.r[8] * v.r[8]));
   if (ahead < 64)
      return 0;
   x      = (int64_t)v.r[6] * 4096 / ahead;
   z      = (int64_t)v.r[8] * 4096 / ahead;
   across = (v.r[3] * x + v.r[5] * z) * 16 + v.r[4] * v.down;
   deep   = (v.r[6] * x + v.r[8] * z) * 16 + v.r[7] * v.down;
   if (deep < 0x100000)
      return 0;
   y = (g->ofy + ((across * (int64_t)g->h) << 8) / (deep >> 8)) >> 16;
   *line = (int32_t)(y < -512 ? -512 : y > 512 ? 512 : y);
   return 1;
}

int pm_terrain_run(const pm_terrain_mem_t *m, const pm_terrain_gte_t *g,
      uint32_t req)
{
   uint32_t op = ARG(PM_TERRAIN_OP) & 0xFFu;
   int done    = 0;
   if (op == PATCH_MANAGER_TERRAIN_DRAW)
      done = tr_terrain(m, g, req);
   else if (op == PATCH_MANAGER_TERRAIN_BEND)
   {
      tr_view_t v;
      tr_view_read(m, req, &v);
      OUT(PM_TERRAIN_DRAWN, (uint32_t)tr_drop(
               (int64_t)(int32_t)ARG(PM_TERRAIN_X) - v.eye_x,
               (int64_t)(int32_t)ARG(PM_TERRAIN_Z) - v.eye_z));
      done = 1;
   }
   else if (op == PATCH_MANAGER_TERRAIN_HORIZON)
   {
      int32_t line;
      done = tr_sea_end(m, g, req, &line);
      if (done)
         OUT(PM_TERRAIN_DRAWN, (uint32_t)line);
   }
   /* the op's top bit says it was done */
   OUT(PM_TERRAIN_OP, op | (done ? 0x80000000u : 0u));
   return done;
}
