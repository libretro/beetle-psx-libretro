/* SPDX-License-Identifier: MIT */
/* The geometry side of a frontend temporal upscaler; see rhi_upscaler.h */

#include "rhi_upscaler.h"
#include "rhi_resolution.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Drawing areas drawn into at once: a game's double buffer, and in each
 * the windows it clips what it draws to */
#define UPSCALER_RECORDS   16
#define UPSCALER_MAX_PRIMS 65536
/* Further than this, in native pixels, nothing on screen is the same
 * thing a frame later */
#define UPSCALER_FARTHEST  96.0f
/* How far from where the last one of its signature was found a primitive's
 * match is looked for, in ordinals: one culled or added earlier in the
 * frame shifts the rest */
#define UPSCALER_ORDINAL_WINDOW 8
/* The same where the corners it shares tell which one it is, how far it may
 * be off them in native pixels, how much a certain one's word on them
 * counts, and how many polygons on from the certain ones it goes at least */
#define UPSCALER_CORNER_WINDOW  32
#define UPSCALER_CORNER_OFF     1.5f
#define UPSCALER_CORNER_CERTAIN 3
#define UPSCALER_CORNER_ROUNDS  6
/* How far apart two depths of one corner may be, of what they are */
#define UPSCALER_CORNER_DEPTH   0.02f
/* What a primitive may change its shape by, of its size and whatever that
 * is; and the same where its look is what tells which one it is, which
 * another of the same model has, nearer or further away */
#define UPSCALER_ALIKE_PART     0.5f
#define UPSCALER_ALIKE_OFF      6.0f
#define UPSCALER_LOOK_PART      0.5f
#define UPSCALER_LOOK_OFF       6.0f
/* Parts of the display, in native pixels, and how many of them away one
 * is still near */
#define UPSCALER_AREA_SIZE  32.0f
#define UPSCALER_AREAS_X    22
#define UPSCALER_AREAS_Y    16
#define UPSCALER_AREA_REACH 2
/* How many polygons away from what is matched one without a match is told
 * where it came from, at the least */
#define UPSCALER_CORNER_PASSES 4
/* What a primitive is nearer than the one drawn before it by */
#define UPSCALER_DEPTH_STEP (1.0f / 65536.0f)
/* PGXP's view-space z this far is depth 0.5 */
#define UPSCALER_DEPTH_HALF 512.0f
#define UPSCALER_LOOKS 0xffffffffu
/* A shift of ordinals in a table, where 0 is an empty slot */
#define UPSCALER_SHIFT_BIAS 0x40000000

#define U64(hi, lo) (((uint64_t)(hi) << 32) | (uint64_t)(lo))

typedef struct upscaler_prim
{
   uint64_t signature;
   /* The signature less what changes on the same thing from frame to
    * frame (texture coordinates, a flat colour): matched by when
    * nothing matches the signature */
   uint64_t family;
   /* The signature with the colours of its vertices, which what is lit once
    * and for all keeps: they tell the sides of a tower apart */
   uint64_t look;
   /* Its place among all that is drawn, whatever the drawing area */
   uint64_t order;
   /* How many the frame drew before it under the signature, the family */
   uint32_t ordinal;
   uint32_t family_ordinal;
   uint32_t flags;
   unsigned count;
   /* The drawing area, in native pixels, the end not in it */
   int area_x0, area_y0, area_x1, area_y1;
   float x[4], y[4], w[4];
   /* Its corners among those of the frame, + 1, once asked for */
   uint32_t corner[4];
   psx_upscaler_texture_t texture;
   /* Where its vertices were the frame before is known, how far that is,
    * and PGXP's w there (0 without) */
   bool  known;
   /* The one of the frame before that looks as it, + 1 */
   uint32_t looked;
   /* Nothing else has its signature, here and there */
   bool  certain;
   float from_x[4], from_y[4], from_w[4];
   /* The same over its vertices */
   float motion_x, motion_y;
} upscaler_prim_t;

/* Open addressing; a value of 0 is an empty slot */
typedef struct upscaler_table
{
   uint64_t *keys;
   uint32_t *values;
   uint32_t mask;
   uint32_t count;
} upscaler_table_t;

/* The ways a corner that polygons share went, says each of them, and how
 * many say so. Things near and far have corners in the same place on the
 * display: PGXP's depth there (@at, and @w the frame before) tells whose
 * it is. */
#define UPSCALER_CORNER_WAYS 4
typedef struct upscaler_corner
{
   float x[UPSCALER_CORNER_WAYS], y[UPSCALER_CORNER_WAYS], w[UPSCALER_CORNER_WAYS];
   float at[UPSCALER_CORNER_WAYS];
   uint32_t count[UPSCALER_CORNER_WAYS];
} upscaler_corner_t;

typedef struct upscaler_record
{
   upscaler_prim_t *prims;
   unsigned num_prims;
   unsigned cap_prims;
   uint64_t serial;
   /* The frame it was shown in (psx_upscaler.frame) */
   uint64_t frame;
   unsigned x0, y0, x1, y1;
   float jitter_x, jitter_y;
   bool used;
   bool shown;
} upscaler_record_t;

/* What a frame shown is made of: what went into every drawing area on the
 * display, in the order drawn, relative to the display's top left */
typedef struct upscaler_frame
{
   upscaler_prim_t *prims;
   unsigned num_prims;
   unsigned cap_prims;
   /* signature -> primitives drawn under it, and the same for the family */
   upscaler_table_t ordinals;
   upscaler_table_t family_ordinals;
   /* look -> the primitive that has it, + 1, UPSCALER_LOOKS when several */
   upscaler_table_t looks;
   int origin_x, origin_y;
} upscaler_frame_t;

struct psx_upscaler
{
   upscaler_record_t records[UPSCALER_RECORDS];
   upscaler_record_t *drawing;
   unsigned area_x0, area_y0, area_x1, area_y1;

   /* The frame being resolved and the one shown before it, of which there
    * is (signature, ordinal) -> its primitive */
   upscaler_frame_t frames[2];
   unsigned prev;
   upscaler_table_t prev_table;
   /* (family, family ordinal) -> its primitive */
   upscaler_table_t prev_family;
   /* (signature, corners) -> its primitive */
   upscaler_table_t prev_exact;
   /* signature or family -> how many ordinals the last match found under
    * it was away, over UPSCALER_SHIFT_BIAS */
   upscaler_table_t shifts;
   /* Which of the frame before are matched while a frame is resolved */
   unsigned char *claimed;
   unsigned cap_claimed;

   /* How what is certain in each part of the display went */
   struct
   {
      float motion[2];
      bool known;
   } areas[UPSCALER_AREAS_Y][UPSCALER_AREAS_X];
   /* A corner's place -> its ways, + 1 */
   upscaler_table_t corner_table;
   upscaler_corner_t *corners;
   unsigned num_corners;
   unsigned cap_corners;

   psx_upscaler_vertex_t *vertices;
   unsigned cap_vertices;
   psx_upscaler_draw_t *draws;
   unsigned cap_draws;

   uint64_t serial;
   uint64_t order;
   /* Frames resolved, and the one shown last */
   uint64_t frame;
   uint64_t shown_frame;
   unsigned shown_width, shown_height;
   unsigned jitter_phase;
   unsigned jitter_index;
   bool active;
   bool reset_pending;
};

static bool upscaler_grow(void **ptr, unsigned *cap, unsigned need, size_t size)
{
   unsigned new_cap;
   void *p;
   if (need <= *cap)
      return true;
   new_cap = *cap ? *cap : 64;
   while (new_cap < need)
      new_cap *= 2;
   p = realloc(*ptr, (size_t)new_cap * size);
   if (!p)
      return false;
   *ptr = p;
   *cap = new_cap;
   return true;
}

static uint32_t upscaler_slot(uint64_t key, uint32_t mask)
{
   return (uint32_t)((key * U64(0x9e3779b9, 0x7f4a7c15)) >> 40) & mask;
}

static void upscaler_table_clear(upscaler_table_t *t)
{
   if (t->values)
      memset(t->values, 0, ((size_t)t->mask + 1) * sizeof(*t->values));
   t->count = 0;
}

static void upscaler_table_free(upscaler_table_t *t)
{
   free(t->keys);
   free(t->values);
   memset(t, 0, sizeof(*t));
}

/* The value stored under @key, inserting 0 for it if it is new;
 * NULL when out of memory */
static uint32_t *upscaler_table_get(upscaler_table_t *t, uint64_t key)
{
   uint32_t i;
   if (!t->values || (t->count + 1) * 2 > t->mask + 1)
   {
      uint32_t old_size = t->values ? t->mask + 1 : 0;
      uint32_t new_size = old_size ? old_size * 2 : 256;
      uint64_t *keys    = (uint64_t*)malloc(new_size * sizeof(*keys));
      uint32_t *values  = (uint32_t*)calloc(new_size, sizeof(*values));
      if (!keys || !values)
      {
         free(keys);
         free(values);
         return NULL;
      }
      for (i = 0; i < old_size; i++)
      {
         uint32_t j;
         if (!t->values[i])
            continue;
         j = upscaler_slot(t->keys[i], new_size - 1);
         while (values[j])
            j = (j + 1) & (new_size - 1);
         keys[j]   = t->keys[i];
         values[j] = t->values[i];
      }
      free(t->keys);
      free(t->values);
      t->keys   = keys;
      t->values = values;
      t->mask   = new_size - 1;
   }
   i = upscaler_slot(key, t->mask);
   while (t->values[i])
   {
      if (t->keys[i] == key)
         return &t->values[i];
      i = (i + 1) & t->mask;
   }
   t->keys[i] = key;
   t->count++;
   return &t->values[i];
}

static uint32_t upscaler_table_find(const upscaler_table_t *t, uint64_t key)
{
   uint32_t i;
   if (!t->values)
      return 0;
   i = upscaler_slot(key, t->mask);
   while (t->values[i])
   {
      if (t->keys[i] == key)
         return t->values[i];
      i = (i + 1) & t->mask;
   }
   return 0;
}

static uint64_t upscaler_prim_key(uint64_t signature, uint32_t ordinal)
{
   return signature ^ ((uint64_t)ordinal * U64(0xff51afd7, 0xed558ccd));
}

static uint64_t upscaler_family_key(uint64_t family, uint32_t ordinal)
{
   return (family ^ U64(0xc2b2ae3d, 0x27d4eb4f))
      ^ ((uint64_t)ordinal * U64(0xff51afd7, 0xed558ccd));
}

static uint64_t upscaler_corner_word(float v)
{
   uint32_t w;
   memcpy(&w, &v, sizeof(w));
   return w;
}

static uint64_t upscaler_exact_key(const upscaler_prim_t *p)
{
   unsigned i;
   uint64_t h = p->signature ^ p->count;
   for (i = 0; i < p->count; i++)
   {
      h = (h ^ upscaler_corner_word(p->x[i])) * U64(0x00000100, 0x000001b3);
      h = (h ^ upscaler_corner_word(p->y[i])) * U64(0x00000100, 0x000001b3);
   }
   return h;
}

static bool upscaler_fits(const psx_upscaler_range_t *range,
      unsigned w, unsigned h, unsigned factor)
{
   w *= factor;
   h *= factor;
   return w >= range->min_width && w <= range->max_width
      && h >= range->min_height && h <= range->max_height;
}

unsigned psx_upscaler_factor(const psx_upscaler_range_t *range,
      unsigned w, unsigned h, unsigned max_factor, unsigned current,
      unsigned current_w, unsigned current_h)
{
   unsigned best = 0;
   unsigned best_distance = 0;
   unsigned factor;

   if (current && (current > max_factor || !upscaler_fits(range, w, h, current)))
      current = 0;
   if (current && w == current_w && h == current_h)
      return current;
   for (factor = 1; factor <= max_factor && factor <= PSX_MAX_RESOLUTION_SCALE; factor++)
   {
      unsigned width = w * factor;
      unsigned distance;
      if (!upscaler_fits(range, w, h, factor))
         continue;
      distance = width > range->want_width ? width - range->want_width
                                           : range->want_width - width;
      if (!best || distance <= best_distance)
      {
         best          = factor;
         best_distance = distance;
      }
   }
   return best > current ? best : current;
}

uint64_t psx_upscaler_hash_init(void)
{
   return U64(0xcbf29ce4, 0x84222325);
}

uint64_t psx_upscaler_hash(uint64_t h, uint32_t word)
{
   unsigned i;
   for (i = 0; i < 4; i++)
   {
      h ^= (word >> (i * 8)) & 0xff;
      h *= U64(0x00000100, 0x000001b3);
   }
   return h;
}

/* Halton (2, 3), the sequence DLSS's own samples use */
static float upscaler_halton(unsigned index, unsigned base)
{
   float r = 0.0f;
   float f = 1.0f;
   for (index++; index > 0; index /= base)
   {
      f /= (float)base;
      r += f * (float)(index % base);
   }
   return r;
}

psx_upscaler_t *psx_upscaler_new(void)
{
   psx_upscaler_t *u = (psx_upscaler_t*)calloc(1, sizeof(*u));
   if (!u)
      return NULL;
   u->jitter_phase  = 8;
   u->reset_pending = true;
   u->area_x1       = 1023;
   u->area_y1       = 511;
   return u;
}

void psx_upscaler_free(psx_upscaler_t *u)
{
   unsigned i;
   if (!u)
      return;
   for (i = 0; i < UPSCALER_RECORDS; i++)
      free(u->records[i].prims);
   for (i = 0; i < 2; i++)
   {
      free(u->frames[i].prims);
      upscaler_table_free(&u->frames[i].ordinals);
      upscaler_table_free(&u->frames[i].family_ordinals);
      upscaler_table_free(&u->frames[i].looks);
   }
   free(u->claimed);
   upscaler_table_free(&u->prev_table);
   upscaler_table_free(&u->prev_family);
   upscaler_table_free(&u->prev_exact);
   upscaler_table_free(&u->shifts);
   upscaler_table_free(&u->corner_table);
   free(u->corners);
   free(u->vertices);
   free(u->draws);
   free(u);
}

static void upscaler_forget(psx_upscaler_t *u)
{
   unsigned i;
   for (i = 0; i < UPSCALER_RECORDS; i++)
   {
      u->records[i].used      = false;
      u->records[i].num_prims = 0;
   }
   for (i = 0; i < 2; i++)
   {
      u->frames[i].num_prims = 0;
      upscaler_table_clear(&u->frames[i].ordinals);
      upscaler_table_clear(&u->frames[i].family_ordinals);
      upscaler_table_clear(&u->frames[i].looks);
   }
   upscaler_table_clear(&u->prev_table);
   upscaler_table_clear(&u->prev_family);
   upscaler_table_clear(&u->prev_exact);
   u->shown_frame   = 0;
   u->jitter_index  = 0;
   u->drawing       = NULL;
   u->reset_pending = true;
}

void psx_upscaler_configure(psx_upscaler_t *u, bool enable,
      unsigned jitter_phase, bool reset)
{
   if (enable != u->active || reset)
      upscaler_forget(u);
   u->active       = enable;
   u->jitter_phase = jitter_phase ? jitter_phase : 1;
}

bool psx_upscaler_is_active(const psx_upscaler_t *u)
{
   return u->active;
}

void psx_upscaler_set_draw_area(psx_upscaler_t *u, unsigned x0,
      unsigned y0, unsigned x1, unsigned y1)
{
   if (!u)
      return;
   u->area_x0 = x0;
   u->area_y0 = y0;
   u->area_x1 = x1;
   u->area_y1 = y1;
   u->drawing = NULL;
}

/* @to is @from, its primitives in memory of its own; without that it is
 * one that is not used */
static bool upscaler_record_copy(upscaler_record_t *to,
      const upscaler_record_t *from)
{
   upscaler_prim_t *prims = to->prims;
   unsigned cap           = to->cap_prims;
   bool fits              = !from->used
         || upscaler_grow((void**)&prims, &cap, from->num_prims, sizeof(*prims));
   *to           = *from;
   to->prims     = prims;
   to->cap_prims = cap;
   if (!from->used || !fits)
   {
      to->used      = false;
      to->num_prims = 0;
   }
   else if (from->num_prims)
      memcpy(to->prims, from->prims, from->num_prims * sizeof(*prims));
   return fits;
}

bool psx_upscaler_drawn_keep(const psx_upscaler_t *u,
      psx_upscaler_drawn_t *drawn)
{
   unsigned i;
   upscaler_record_t *records;
   drawn->valid = false;
   if (!u || !u->active)
      return false;
   if (!drawn->records && !(drawn->records = calloc(UPSCALER_RECORDS, sizeof(*records))))
      return false;
   records = (upscaler_record_t*)drawn->records;
   for (i = 0; i < UPSCALER_RECORDS; i++)
      if (!upscaler_record_copy(&records[i], &u->records[i]))
         return false;
   drawn->order        = u->order;
   drawn->frame        = u->frame;
   drawn->jitter_index = u->jitter_index;
   drawn->valid        = true;
   return true;
}

void psx_upscaler_drawn_restore(psx_upscaler_t *u,
      const psx_upscaler_drawn_t *drawn)
{
   unsigned i;
   const upscaler_record_t *records = (const upscaler_record_t*)drawn->records;
   if (!u || !u->active)
      return;
   for (i = 0; i < UPSCALER_RECORDS; i++)
   {
      if (drawn->valid)
         upscaler_record_copy(&u->records[i], &records[i]);
      else
      {
         /* VRAM of a time nothing is known of */
         u->records[i].used      = false;
         u->records[i].num_prims = 0;
      }
   }
   if (drawn->valid)
   {
      u->order        = drawn->order;
      u->frame        = drawn->frame;
      u->jitter_index = drawn->jitter_index;
   }
   u->drawing = NULL;
}

void psx_upscaler_drawn_free(psx_upscaler_drawn_t *drawn)
{
   unsigned i;
   upscaler_record_t *records = (upscaler_record_t*)drawn->records;
   if (records)
      for (i = 0; i < UPSCALER_RECORDS; i++)
         free(records[i].prims);
   free(records);
   memset(drawn, 0, sizeof(*drawn));
}

/* The record drawn into the drawing area, in progress; NULL when the
 * next primitive starts one */
static upscaler_record_t *upscaler_area_record(psx_upscaler_t *u)
{
   unsigned i;
   if (u->drawing)
      return u->drawing;
   for (i = 0; i < UPSCALER_RECORDS; i++)
   {
      upscaler_record_t *r = &u->records[i];
      if (r->used && !r->shown && r->x0 == u->area_x0 && r->y0 == u->area_y0
            && r->x1 == u->area_x1 && r->y1 == u->area_y1)
         return r;
   }
   return NULL;
}

/* Whether the drawing area is in one buffer with @r's: one lies on the
 * other, or a display of the size shown last has both */
static bool upscaler_same_buffer(const psx_upscaler_t *u,
      const upscaler_record_t *r)
{
   unsigned x0 = r->x0 < u->area_x0 ? r->x0 : u->area_x0;
   unsigned y0 = r->y0 < u->area_y0 ? r->y0 : u->area_y0;
   unsigned x1 = r->x1 > u->area_x1 ? r->x1 : u->area_x1;
   unsigned y1 = r->y1 > u->area_y1 ? r->y1 : u->area_y1;
   if (     r->x0 <= u->area_x1 && u->area_x0 <= r->x1
         && r->y0 <= u->area_y1 && u->area_y0 <= r->y1)
      return true;
   return x1 - x0 < u->shown_width && y1 - y0 < u->shown_height;
}

/* The jitter the next primitive is drawn with: its record's, else the
 * one the record it starts takes: that of the frame another area of the
 * same buffer is drawn for, else the next */
static void upscaler_frame_jitter(psx_upscaler_t *u,
      float *jitter_x, float *jitter_y)
{
   unsigned i;
   const upscaler_record_t *rec = upscaler_area_record(u);
   for (i = 0; i < UPSCALER_RECORDS && !rec; i++)
   {
      const upscaler_record_t *r = &u->records[i];
      if (r->used && !r->shown && upscaler_same_buffer(u, r))
         rec = r;
   }
   if (rec)
   {
      *jitter_x = rec->jitter_x;
      *jitter_y = rec->jitter_y;
      return;
   }
   i         = u->jitter_index % u->jitter_phase;
   *jitter_x = upscaler_halton(i, 2) - 0.5f;
   *jitter_y = upscaler_halton(i, 3) - 0.5f;
}

void psx_upscaler_jitter(psx_upscaler_t *u, float *jitter_x,
      float *jitter_y)
{
   *jitter_x = 0.0f;
   *jitter_y = 0.0f;
   if (u && u->active)
      upscaler_frame_jitter(u, jitter_x, jitter_y);
}

/* The record of the frame being drawn into the drawing area; a frame
 * starts with its first primitive after the area was last shown */
static upscaler_record_t *upscaler_record_for_draw(psx_upscaler_t *u)
{
   unsigned i;
   upscaler_record_t *rec = upscaler_area_record(u);

   if (!rec)
   {
      float jitter_x, jitter_y;
      upscaler_frame_jitter(u, &jitter_x, &jitter_y);
      /* the area's own, shown; else an unused one, else of those shown,
       * else of all, the oldest */
      for (i = 0; i < UPSCALER_RECORDS && !rec; i++)
      {
         upscaler_record_t *r = &u->records[i];
         if (r->used && r->x0 == u->area_x0 && r->y0 == u->area_y0
               && r->x1 == u->area_x1 && r->y1 == u->area_y1)
            rec = r;
      }
      for (i = 0; i < UPSCALER_RECORDS && !rec; i++)
         if (!u->records[i].used)
            rec = &u->records[i];
      if (!rec)
         for (i = 0; i < UPSCALER_RECORDS; i++)
         {
            upscaler_record_t *r = &u->records[i];
            if (     !rec || (r->shown && !rec->shown)
                  || (r->shown == rec->shown && r->serial < rec->serial))
               rec = r;
         }
      rec->jitter_x  = jitter_x;
      rec->jitter_y  = jitter_y;
      rec->num_prims = 0;
      rec->serial    = ++u->serial;
      rec->frame     = 0;
      rec->x0        = u->area_x0;
      rec->y0        = u->area_y0;
      rec->x1        = u->area_x1;
      rec->y1        = u->area_y1;
      rec->used      = true;
      rec->shown     = false;
   }

   u->drawing = rec;
   return rec;
}

void psx_upscaler_primitive(psx_upscaler_t *u,
      const psx_upscaler_point_t *points, unsigned count,
      unsigned flags, uint64_t signature, uint64_t family,
      const psx_upscaler_texture_t *texture)
{
   upscaler_record_t *rec;
   upscaler_prim_t *p;
   unsigned i;

   if (!u || !u->active || count < 3 || count > 4)
      return;
   rec = upscaler_record_for_draw(u);
   if (rec->num_prims >= UPSCALER_MAX_PRIMS
         || !upscaler_grow((void**)&rec->prims, &rec->cap_prims,
            rec->num_prims + 1, sizeof(*rec->prims)))
      return;
   p                 = &rec->prims[rec->num_prims++];
   memset(p, 0, sizeof(*p));
   p->signature      = signature;
   p->family         = family;
   p->look           = signature;
   p->order          = u->order++;
   p->flags          = flags;
   p->count          = count;
   if (texture)
      p->texture     = *texture;
   p->area_x0        = (int)rec->x0;
   p->area_y0        = (int)rec->y0;
   p->area_x1        = (int)rec->x1 + 1;
   p->area_y1        = (int)rec->y1 + 1;
   for (i = 0; i < count; i++)
   {
      p->x[i] = points[i].x;
      p->y[i] = points[i].y;
      p->w[i] = points[i].w;
      p->look = psx_upscaler_hash(p->look, points[i].color);
   }
}

/* The ways the corner at vertex @j of @p went; NULL without memory */
static upscaler_corner_t *upscaler_corner_at(psx_upscaler_t *u,
      upscaler_prim_t *p, unsigned j)
{
   uint32_t *slot;
   /* (to a pixel: PGXP may have it for one polygon at a corner and not for
    * another) */
   uint64_t key;
   if (p->corner[j])
      return &u->corners[p->corner[j] - 1];
   key = (uint64_t)(uint32_t)(int32_t)floor(p->x[j] + 0.5)
         | ((uint64_t)(uint32_t)(int32_t)floor(p->y[j] + 0.5) << 32);
   if (!(slot = upscaler_table_get(&u->corner_table, key)))
      return NULL;
   if (!*slot)
   {
      if (!upscaler_grow((void**)&u->corners, &u->cap_corners,
               u->num_corners + 1, sizeof(*u->corners)))
      {
         /* (nobody said a thing of it: that of any corner will do) */
         *slot = 1;
         return NULL;
      }
      memset(&u->corners[u->num_corners], 0, sizeof(*u->corners));
      *slot = ++u->num_corners;
   }
   if (!u->num_corners)
      return NULL;
   p->corner[j] = *slot;
   return &u->corners[*slot - 1];
}

/* Whether way @k of @c is of something at the depth @w: a depth on both
 * sides is another corner's where it is not the same */
static bool upscaler_corner_is(const upscaler_corner_t *c, unsigned k, float w)
{
   float d = c->at[k] - w;
   return c->at[k] <= 1.0f || w <= 1.0f || (d < 0.0f ? -d : d) <= w * UPSCALER_CORNER_DEPTH;
}

/* The way of @c most say it went, of those of something at the depth @w;
 * UPSCALER_CORNER_WAYS when there is none */
static unsigned upscaler_corner_most(const upscaler_corner_t *c, float w)
{
   unsigned k;
   unsigned most = UPSCALER_CORNER_WAYS;
   for (k = 0; k < UPSCALER_CORNER_WAYS && c->count[k]; k++)
      if (     upscaler_corner_is(c, k, w)
            && (most == UPSCALER_CORNER_WAYS || c->count[k] > c->count[most]))
         most = k;
   return most;
}

/* The way of @c that @p says its vertex @j went, UPSCALER_CORNER_WAYS when
 * it is none of them */
static unsigned upscaler_corner_way(const upscaler_corner_t *c,
      const upscaler_prim_t *p, unsigned j)
{
   unsigned k;
   for (k = 0; k < UPSCALER_CORNER_WAYS && c->count[k]; k++)
   {
      float dx = c->x[k] - p->from_x[j];
      float dy = c->y[k] - p->from_y[j];
      if (dx * dx + dy * dy < 0.5f && upscaler_corner_is(c, k, p->w[j]))
         return k;
   }
   return UPSCALER_CORNER_WAYS;
}

/* @p says how its corners went, @times over */
static void upscaler_corner_say(psx_upscaler_t *u, upscaler_prim_t *p,
      unsigned times)
{
   unsigned j, k;
   if (p->flags & PSX_UPSCALER_SPRITE)
      return;
   for (j = 0; j < p->count; j++)
   {
      upscaler_corner_t *c = upscaler_corner_at(u, p, j);
      if (!c)
         continue;
      k = upscaler_corner_way(c, p, j);
      if (k == UPSCALER_CORNER_WAYS)
      {
         for (k = 0; k < UPSCALER_CORNER_WAYS && c->count[k]; k++);
         if (k == UPSCALER_CORNER_WAYS)
            continue;
         c->x[k] = p->from_x[j];
         c->y[k] = p->from_y[j];
         c->w[k] = p->from_w[j];
         c->at[k] = p->w[j];
      }
      c->count[k] += times;
   }
}

/* How far @p went if it was @q */
static void upscaler_went(upscaler_prim_t *p, const upscaler_prim_t *q)
{
   unsigned j;
   p->motion_x = p->motion_y = 0.0f;
   for (j = 0; j < p->count; j++)
   {
      p->from_x[j] = p->x[j] - q->x[j];
      p->from_y[j] = p->y[j] - q->y[j];
      p->from_w[j] = q->w[j] > 1.0f ? q->w[j] : 0.0f;
      p->motion_x += p->from_x[j] / (float)p->count;
      p->motion_y += p->from_y[j] / (float)p->count;
   }
}

/* Has @p be @q of the frame before */
static void upscaler_take(psx_upscaler_t *u, upscaler_prim_t *p,
      const upscaler_prim_t *q)
{
   u->claimed[q - u->frames[u->prev].prims] = 1;
   p->known = true;
   upscaler_went(p, q);
}

/* The cell of the display @p is in, of UPSCALER_AREAS_X x _Y */
static void upscaler_area(const upscaler_prim_t *p, int *x, int *y)
{
   unsigned j;
   float cx = 0.0f, cy = 0.0f;
   for (j = 0; j < p->count; j++)
   {
      cx += p->x[j] / (float)p->count;
      cy += p->y[j] / (float)p->count;
   }
   cx /= UPSCALER_AREA_SIZE;
   cy /= UPSCALER_AREA_SIZE;
   *x = cx < 0.0f ? 0 : cx >= UPSCALER_AREAS_X ? UPSCALER_AREAS_X - 1 : (int)cx;
   *y = cy < 0.0f ? 0 : cy >= UPSCALER_AREAS_Y ? UPSCALER_AREAS_Y - 1 : (int)cy;
}

/* How what is certain nearest to @p on the display went, if any is near */
static const float *upscaler_area_motion(const psx_upscaler_t *u,
      const upscaler_prim_t *p)
{
   int x, y, dx, dy, r;
   upscaler_area(p, &x, &y);
   for (r = 0; r <= UPSCALER_AREA_REACH; r++)
      for (dy = -r; dy <= r; dy++)
         for (dx = -r; dx <= r; dx++)
         {
            if (     (dx != -r && dx != r && dy != -r && dy != r)
                  || x + dx < 0 || x + dx >= UPSCALER_AREAS_X
                  || y + dy < 0 || y + dy >= UPSCALER_AREAS_Y)
               continue;
            if (u->areas[y + dy][x + dx].known)
               return u->areas[y + dy][x + dx].motion;
         }
   return NULL;
}

/* The way each corner of @p went as most say of it, those that anyone
 * says a thing of; returns how many */
static unsigned upscaler_corner_ways(psx_upscaler_t *u,
      upscaler_prim_t *p, float *x, float *y, bool *said)
{
   unsigned j;
   unsigned num = 0;
   for (j = 0; j < p->count; j++)
   {
      unsigned most = UPSCALER_CORNER_WAYS;
      const upscaler_corner_t *c = (p->flags & PSX_UPSCALER_SPRITE)
         ? NULL : upscaler_corner_at(u, p, j);
      if (c)
         most = upscaler_corner_most(c, p->w[j]);
      said[j] = most < UPSCALER_CORNER_WAYS;
      if (!said[j])
         continue;
      x[j] = c->x[most];
      y[j] = c->y[most];
      num++;
   }
   return num;
}

/* Whether @p can be @q a frame later: what goes by the camera grows and
 * turns, but by no more than @part in a frame, @off pixels aside */
static bool upscaler_alike(const upscaler_prim_t *p, const upscaler_prim_t *q,
      float part, float off)
{
   unsigned j, k;
   for (j = 0; j < p->count; j++)
      for (k = j + 1; k < p->count; k++)
      {
         float x  = p->x[k] - p->x[j];
         float y  = p->y[k] - p->y[j];
         float dx = x - (q->x[k] - q->x[j]);
         float dy = y - (q->y[k] - q->y[j]);
         if (dx * dx + dy * dy > part * part * (x * x + y * y) + off * off)
            return false;
      }
   return true;
}

/* Finds @p among the primitives of the frame before drawn under its
 * signature (or its family) with an ordinal near its own that are not
 * claimed, and takes it. Where others say how corners of it went, it is
 * the one that went so too, and none when none did. Without, and not
 * @cornered, it is the one @p is nearest to where that would be had it
 * moved by @motion (if any), as what is certain near it, or gone on as it
 * went the frame before. */
static bool upscaler_match_near(psx_upscaler_t *u, upscaler_prim_t *p,
      const float *motion, bool cornered, bool by_family)
{
   int k;
   const upscaler_prim_t *best   = NULL;
   float best_cost               = 0.0f;
   const float far2              = UPSCALER_FARTHEST * UPSCALER_FARTHEST;
   const upscaler_frame_t *prev  = &u->frames[u->prev];
   const upscaler_table_t *table = by_family ? &u->prev_family : &u->prev_table;
   uint64_t key                  = by_family ? p->family : p->signature;
   long ordinal                  = (long)(by_family ? p->family_ordinal : p->ordinal);
   uint32_t found                = upscaler_table_find(&u->shifts, key);
   uint32_t *shift;
   long middle                   = ordinal;
   float corner_x[4], corner_y[4];
   bool said[4];
   unsigned num_said             = upscaler_corner_ways(u, p, corner_x, corner_y, said);
   int window                    = num_said ? UPSCALER_CORNER_WINDOW : UPSCALER_ORDINAL_WINDOW;
   const float *hints[2];
   if (cornered && !num_said)
      return false;
   hints[0] = motion;
   hints[1] = num_said ? NULL : upscaler_area_motion(u, p);
   if (found)
      middle += (long)found - UPSCALER_SHIFT_BIAS;

   for (k = 0; k <= window * 2; k++)
   {
      unsigned j, h;
      uint32_t index;
      const upscaler_prim_t *q;
      float cost;
      /* (from the middle out: it wins a tie) */
      long o     = (k & 1) ? middle - (k + 1) / 2 : middle + k / 2;
      if (o < 0)
         continue;
      index = upscaler_table_find(table, by_family
            ? upscaler_family_key(key, (uint32_t)o)
            : upscaler_prim_key(key, (uint32_t)o));
      if (!index)
         continue;
      q = &prev->prims[index - 1];
      if (by_family
            ? (q->family != key || q->family_ordinal != (uint32_t)o)
            : (q->signature != key || q->ordinal != (uint32_t)o))
         continue;
      if (q->count != p->count || u->claimed[index - 1])
         continue;
      cost = 0.0f;
      for (j = 0; j < p->count; j++)
      {
         float dx = p->x[j] - q->x[j];
         float dy = p->y[j] - q->y[j];
         if (dx * dx + dy * dy > far2)
            break;
         if (num_said)
         {
            float off = 0.0f;
            if (said[j])
               off = (dx - corner_x[j]) * (dx - corner_x[j])
                     + (dy - corner_y[j]) * (dy - corner_y[j]);
            if (off > UPSCALER_CORNER_OFF * UPSCALER_CORNER_OFF)
               break;
            cost += off;
         }
         else
            cost += (dx - q->motion_x) * (dx - q->motion_x)
                  + (dy - q->motion_y) * (dy - q->motion_y);
      }
      if (j < p->count || !upscaler_alike(p, q, UPSCALER_ALIKE_PART, UPSCALER_ALIKE_OFF))
         continue;
      for (h = 0; h < 2; h++)
      {
         float hint = 0.0f;
         if (!hints[h] || num_said)
            continue;
         for (j = 0; j < p->count; j++)
         {
            float dx = p->x[j] - q->x[j] - hints[h][0];
            float dy = p->y[j] - q->y[j] - hints[h][1];
            hint    += dx * dx + dy * dy;
         }
         if (hint < cost)
            cost = hint;
      }
      if (!best || cost < best_cost)
      {
         best      = q;
         best_cost = cost;
      }
      if (best_cost < 0.01f)
         break;
   }
   if (!best)
      return false;
   if ((shift = upscaler_table_get(&u->shifts, key)))
      *shift = (uint32_t)((long)(by_family ? best->family_ordinal : best->ordinal)
            - ordinal + UPSCALER_SHIFT_BIAS);
   upscaler_take(u, p, best);
   return true;
}

/* The same primitive drawn in the same place the frame before: it stood
 * still, however many drawn under its signature came and went before it */
static const upscaler_prim_t *upscaler_match_exact(const psx_upscaler_t *u,
      const upscaler_prim_t *p)
{
   uint32_t exact = upscaler_table_find(&u->prev_exact, upscaler_exact_key(p));
   if (exact)
   {
      const upscaler_prim_t *q = &u->frames[u->prev].prims[exact - 1];
      if (     q->signature == p->signature && q->count == p->count
            && !memcmp(q->x, p->x, sizeof(p->x))
            && !memcmp(q->y, p->y, sizeof(p->y)))
         return q;
   }
   return NULL;
}

/* The primitive of the frame before that alone looked as @p, @f's
 * @index-th, alone does, if it can be that */
static const upscaler_prim_t *upscaler_match_look(const psx_upscaler_t *u,
      const upscaler_frame_t *f, unsigned index)
{
   unsigned j;
   const upscaler_prim_t *q;
   const upscaler_prim_t *p     = &f->prims[index];
   const upscaler_frame_t *prev = &u->frames[u->prev];
   uint32_t found               = upscaler_table_find(&prev->looks, p->look);
   if (     !found || found == UPSCALER_LOOKS || u->claimed[found - 1]
         || upscaler_table_find(&f->looks, p->look) != index + 1)
      return NULL;
   q = &prev->prims[found - 1];
   if (q->look != p->look || q->count != p->count)
      return NULL;
   for (j = 0; j < p->count; j++)
   {
      float dx = p->x[j] - q->x[j];
      float dy = p->y[j] - q->y[j];
      if (dx * dx + dy * dy > UPSCALER_FARTHEST * UPSCALER_FARTHEST)
         return NULL;
   }
   return upscaler_alike(p, q, UPSCALER_LOOK_PART, UPSCALER_LOOK_OFF) ? q : NULL;
}

/* Whether those that share an edge with @p say it went as it says itself */
static bool upscaler_corners_agree(psx_upscaler_t *u, upscaler_prim_t *p)
{
   unsigned j;
   unsigned agreed = 0, against = 0;
   for (j = 0; j < p->count; j++)
   {
      unsigned own, most;
      const upscaler_corner_t *c = upscaler_corner_at(u, p, j);
      if (!c)
         return false;
      own  = upscaler_corner_way(c, p, j);
      most = upscaler_corner_most(c, p->w[j]);
      if (most == UPSCALER_CORNER_WAYS || c->count[most] < 2)
         continue;
      if (own < UPSCALER_CORNER_WAYS && c->count[own] == c->count[most])
         agreed++;
      else
         against++;
   }
   return agreed >= 2 && agreed > against;
}

/* Finds each of @f's primitives in the frame before.
 *
 * What stands still is found first, so nothing takes its place, then what
 * was the only one of its signature in both frames. Those are certain. So
 * is the only one of its signature and colours, if what it shares an edge
 * with went as it did: of two mountains of one model, the one may show the
 * side that the other hides. The
 * rest is drawn alike and maybe in rows (tiles, walls, untextured
 * polygons), where the nearest is another one as soon as they go further
 * than half the way between two. But the polygons of one thing share its
 * corners, and a corner went one way: from the certain ones on, each that
 * has a corner with one that is found is the one that went as that did.
 * What touches nothing found is looked for where the last certain one
 * drawn before it, or one near it on the display, says that it came from,
 * or its own going. What is left is matched by family, the same way. */
static void upscaler_match(psx_upscaler_t *u, upscaler_frame_t *f)
{
   unsigned i;
   int pass;
   float motion[2];
   const upscaler_frame_t *prev = &u->frames[u->prev];

   upscaler_table_clear(&u->shifts);
   upscaler_table_clear(&u->corner_table);
   u->num_corners = 0;
   memset(u->areas, 0, sizeof(u->areas));
   for (i = 0; i < f->num_prims; i++)
   {
      upscaler_prim_t *p       = &f->prims[i];
      const upscaler_prim_t *q = upscaler_match_exact(u, p);
      p->certain = upscaler_table_find(&f->ordinals, p->signature) == 1
            && upscaler_table_find(&prev->ordinals, p->signature) == 1;
      if (q)
         upscaler_take(u, p, q);
   }
   for (i = 0; i < f->num_prims; i++)
   {
      int x, y;
      upscaler_prim_t *p = &f->prims[i];
      if (     !p->certain
            || (!p->known && !upscaler_match_near(u, p, NULL, false, false)))
         continue;
      upscaler_corner_say(u, p, UPSCALER_CORNER_CERTAIN);
      upscaler_area(p, &x, &y);
      u->areas[y][x].known     = true;
      u->areas[y][x].motion[0] = p->motion_x;
      u->areas[y][x].motion[1] = p->motion_y;
   }
   for (i = 0; i < f->num_prims; i++)
   {
      upscaler_prim_t *p       = &f->prims[i];
      const upscaler_prim_t *q = p->known || (p->flags & PSX_UPSCALER_SPRITE)
         ? NULL : upscaler_match_look(u, f, i);
      p->looked                = q ? (uint32_t)(q - prev->prims) + 1 : 0;
      if (!q)
         continue;
      upscaler_went(p, q);
      upscaler_corner_say(u, p, 1);
   }
   for (i = 0; i < f->num_prims; i++)
      if (f->prims[i].looked && !upscaler_corners_agree(u, &f->prims[i]))
         f->prims[i].looked = 0;
   /* (what those said that are none is not to be heard again) */
   if (u->num_corners)
      memset(u->corners, 0, u->num_corners * sizeof(*u->corners));
   for (i = 0; i < f->num_prims; i++)
   {
      int x, y;
      upscaler_prim_t *p = &f->prims[i];
      if (p->looked)
      {
         upscaler_take(u, p, &prev->prims[p->looked - 1]);
         p->certain = true;
      }
      if (!p->certain || !p->known)
         continue;
      upscaler_corner_say(u, p, UPSCALER_CORNER_CERTAIN);
      if (!p->looked)
         continue;
      upscaler_area(p, &x, &y);
      if (u->areas[y][x].known)
         continue;
      u->areas[y][x].known     = true;
      u->areas[y][x].motion[0] = p->motion_x;
      u->areas[y][x].motion[1] = p->motion_y;
   }
   for (pass = 0; pass < 2; pass++)
   {
      int round;
      bool has       = false;
      bool by_family = pass == 1;
      if (by_family)
         upscaler_table_clear(&u->shifts);
      for (round = 0; round <= UPSCALER_CORNER_ROUNDS; round++)
      {
         /* the last round takes those that touch nothing found, too; the
          * others go forth and back, along a row whichever way it is drawn */
         unsigned n;
         bool changed  = false;
         bool cornered = round < UPSCALER_CORNER_ROUNDS;
         for (n = 0; n < f->num_prims; n++)
         {
            upscaler_prim_t *p = &f->prims[(round & 1) && cornered ? f->num_prims - 1 - n : n];
            if (p->certain && p->known)
            {
               motion[0] = p->motion_x;
               motion[1] = p->motion_y;
               has       = true;
            }
            if (p->known)
               continue;
            if (!upscaler_match_near(u, p, has ? motion : NULL,
                     cornered, by_family))
               continue;
            upscaler_corner_say(u, p, 1);
            changed = true;
         }
         if (cornered && !changed)
            round = UPSCALER_CORNER_ROUNDS - 1;
      }
   }
}

/* Has the corners of @p that nobody says a thing of go as those did that
 * @said marks: moved, turned and grown as they were (@x, @y is how they
 * went on the whole, @num of them) */
static void upscaler_corner_follow(upscaler_prim_t *p, const bool *said,
      float x, float y, unsigned num)
{
   unsigned j;
   float cx = 0.0f, cy = 0.0f;
   /* The turn and growth over what they are from their middle: a complex
    * number, by least squares */
   float re = 0.0f, im = 0.0f, size = 0.0f;
   for (j = 0; j < p->count; j++)
      if (said[j])
      {
         cx += p->x[j] / (float)num;
         cy += p->y[j] / (float)num;
      }
   for (j = 0; j < p->count; j++)
      if (said[j])
      {
         float px = p->x[j] - cx,        py = p->y[j] - cy;
         float mx = p->from_x[j] - x,    my = p->from_y[j] - y;
         re   += px * mx + py * my;
         im   += px * my - py * mx;
         size += px * px + py * py;
      }
   if (size < 16.0f || re * re + im * im > 0.25f * size * size)
      re = im = 0.0f;
   else
   {
      re /= size;
      im /= size;
   }
   for (j = 0; j < p->count; j++)
      if (!said[j])
      {
         float px     = p->x[j] - cx;
         float py     = p->y[j] - cy;
         p->from_x[j] = x + px * re - py * im;
         p->from_y[j] = y + px * im + py * re;
         p->from_w[j] = 0.0f;
      }
}

/* A polygon that has another way at its corners than those beside it agree
 * on was matched with one that only looks like it, and one without a match
 * has neighbours that have one: both go the way of their corners. */
static void upscaler_corners(psx_upscaler_t *u, upscaler_frame_t *f)
{
   unsigned i, j;
   int pass;

   for (pass = 0; pass < UPSCALER_CORNER_PASSES; pass++)
   {
      bool changed = false;
      for (i = 0; i < f->num_prims; i++)
      {
         upscaler_prim_t *p = &f->prims[(pass & 1) ? f->num_prims - 1 - i : i];
         const upscaler_corner_t *corner[4];
         unsigned way[4];
         bool said[4];
         unsigned agreed = 0, against = 0, told = 0;
         float x = 0.0f, y = 0.0f;
         if (p->flags & PSX_UPSCALER_SPRITE)
            continue;
         /* (a new one can move them all: they are asked for before any is
          * held on to) */
         for (j = 0; j < p->count; j++)
            upscaler_corner_at(u, p, j);
         for (j = 0; j < p->count; j++)
         {
            unsigned own = UPSCALER_CORNER_WAYS;
            corner[j]    = upscaler_corner_at(u, p, j);
            way[j]       = UPSCALER_CORNER_WAYS;
            if (!corner[j])
               continue;
            way[j]       = upscaler_corner_most(corner[j], p->w[j]);
            if (way[j] == UPSCALER_CORNER_WAYS)
               continue;
            if (p->known)
            {
               own = upscaler_corner_way(corner[j], p, j);
               if (own < UPSCALER_CORNER_WAYS && corner[j]->count[own] >= 2)
                  agreed++;
               else if (corner[j]->count[way[j]] >= 2)
                  against++;
               else
                  way[j] = UPSCALER_CORNER_WAYS;
            }
            if (way[j] < UPSCALER_CORNER_WAYS)
            {
               told++;
               x += corner[j]->x[way[j]];
               y += corner[j]->y[way[j]];
            }
         }
         /* (two corners of a polygon tell that it is beside the others,
          * and not only touches them) */
         if (p->known ? agreed >= against || told < 2 : told < 2)
            continue;
         for (j = 0; j < p->count; j++)
         {
            said[j] = way[j] < UPSCALER_CORNER_WAYS;
            if (!said[j])
               continue;
            p->from_x[j] = corner[j]->x[way[j]];
            p->from_y[j] = corner[j]->y[way[j]];
            p->from_w[j] = corner[j]->w[way[j]];
         }
         upscaler_corner_follow(p, said, x / (float)told, y / (float)told, told);
         if (!p->known)
         {
            p->known = true;
            upscaler_corner_say(u, p, 1);
         }
         changed = true;
      }
      if (!changed)
         break;
   }
   for (i = 0; i < f->num_prims; i++)
   {
      upscaler_prim_t *p = &f->prims[i];
      p->motion_x = p->motion_y = 0.0f;
      if (!p->known)
         continue;
      for (j = 0; j < p->count; j++)
      {
         p->motion_x += p->from_x[j] / (float)p->count;
         p->motion_y += p->from_y[j] / (float)p->count;
      }
   }
}

/* The frame drawn into the records of @group, in the order drawn, relative
 * to the display's top left (@x, @y) */
static bool upscaler_gather(upscaler_frame_t *f,
      upscaler_record_t *const *group, unsigned num_group, int x, int y)
{
   unsigned at[UPSCALER_RECORDS];
   unsigned i, j;
   unsigned total = 0;

   f->num_prims = 0;
   f->origin_x  = x;
   f->origin_y  = y;
   upscaler_table_clear(&f->ordinals);
   upscaler_table_clear(&f->family_ordinals);
   upscaler_table_clear(&f->looks);
   for (i = 0; i < num_group; i++)
   {
      at[i]  = 0;
      total += group[i]->num_prims;
   }
   if (!upscaler_grow((void**)&f->prims, &f->cap_prims, total, sizeof(*f->prims)))
      return false;
   while (f->num_prims < total)
   {
      upscaler_prim_t *p;
      uint32_t *ordinal;
      unsigned next = num_group;
      for (i = 0; i < num_group; i++)
         if (     at[i] < group[i]->num_prims
               && (next == num_group || group[i]->prims[at[i]].order
                     < group[next]->prims[at[next]].order))
            next = i;
      p  = &f->prims[f->num_prims];
      *p = group[next]->prims[at[next]++];
      for (j = 0; j < p->count; j++)
      {
         p->x[j] -= (float)x;
         p->y[j] -= (float)y;
      }
      p->area_x0 -= x;
      p->area_x1 -= x;
      p->area_y0 -= y;
      p->area_y1 -= y;
      if (!(ordinal = upscaler_table_get(&f->ordinals, p->signature)))
         return false;
      p->ordinal = (*ordinal)++;
      if (!(ordinal = upscaler_table_get(&f->family_ordinals, p->family)))
         return false;
      p->family_ordinal = (*ordinal)++;
      if (!(ordinal = upscaler_table_get(&f->looks, p->look)))
         return false;
      *ordinal = *ordinal ? UPSCALER_LOOKS : f->num_prims + 1;
      f->num_prims++;
   }
   return true;
}

/* Marks the cells of @cells (psx_upscaler_geometry_t.sampled) that the
 * VRAM rectangle at (@x, @y) is in, which goes round its edges */
static void upscaler_mark(uint16_t *cells, unsigned x, unsigned y,
      unsigned width, unsigned height)
{
   unsigned i, j;
   for (j = y / PSX_UPSCALER_CELL_HEIGHT; j <= (y + height - 1) / PSX_UPSCALER_CELL_HEIGHT; j++)
      for (i = x / PSX_UPSCALER_CELL_WIDTH; i <= (x + width - 1) / PSX_UPSCALER_CELL_WIDTH; i++)
         cells[j % PSX_UPSCALER_CELL_ROWS] |= (uint16_t)(1u << (i % 16));
}

/* Marks what a primitive with @t samples */
static void upscaler_mark_texture(uint16_t *cells, const psx_upscaler_texture_t *t)
{
   unsigned depth = (t->page >> 19) & 3;
   unsigned shift = 3 - depth;
   unsigned x     = t->page & 1023;
   unsigned y     = (t->page >> 10) & 511;
   if (!depth)
      return;
   if (t->page & PSX_UPSCALER_PAGE_LIMITS)
   {
      unsigned u0 = (t->limits & 255) >> shift;
      unsigned v0 = (t->limits >> 8) & 255;
      unsigned u1 = ((t->limits >> 16) & 255) >> shift;
      unsigned v1 = t->limits >> 24;
      upscaler_mark(cells, x + u0, y + v0, u1 - u0 + 1, v1 - v0 + 1);
   }
   else
      upscaler_mark(cells, x, y, 256u >> shift, 256);
   if (shift)
      upscaler_mark(cells, t->clut & 1023, t->clut >> 16, shift == 2 ? 16 : 256, 1);
}

/* The pass's triangles for @f, @width x @height native pixels; each
 * primitive's motion is from its match, or without @matched all of them
 * went by (@pan_x, @pan_y) */
static void upscaler_build(psx_upscaler_t *u, const upscaler_frame_t *f,
      unsigned width, unsigned height, unsigned scale, bool matched,
      float pan_x, float pan_y, psx_upscaler_geometry_t *out)
{
   static const unsigned char polygon[6] = { 0, 1, 2, 1, 2, 3 };
   static const unsigned char sprite[6]  = { 0, 1, 2, 1, 3, 2 };
   unsigned i, j;
   unsigned num_vertices = 0;
   unsigned num_draws    = 0;
   float s               = (float)scale;

   if (     !upscaler_grow((void**)&u->vertices, &u->cap_vertices,
               f->num_prims * 6, sizeof(*u->vertices))
         || !upscaler_grow((void**)&u->draws, &u->cap_draws,
               f->num_prims, sizeof(*u->draws)))
      return;
   for (i = 0; i < f->num_prims; i++)
   {
      const upscaler_prim_t *p   = &f->prims[i];
      psx_upscaler_vertex_t *v   = &u->vertices[num_vertices];
      const unsigned char *order = (p->flags & PSX_UPSCALER_SPRITE) ? sprite : polygon;
      psx_upscaler_draw_t *draw  = num_draws ? &u->draws[num_draws - 1] : NULL;
      unsigned count = p->count == 4 ? 6 : 3;
      unsigned flags = p->flags & PSX_UPSCALER_TRANSLUCENT;
      float depth    = 1.0f - (float)(i + 1) * UPSCALER_DEPTH_STEP;
      /* What of the drawing area is on the display */
      int x0         = p->area_x0 < 0 ? 0 : p->area_x0;
      int y0         = p->area_y0 < 0 ? 0 : p->area_y0;
      int x1         = p->area_x1 > (int)width  ? (int)width  : p->area_x1;
      int y1         = p->area_y1 > (int)height ? (int)height : p->area_y1;
      if (x0 >= x1 || y0 >= y1)
         continue;

      for (j = 0; j < count; j++)
      {
         unsigned c    = order[j];
         v[j].x        = p->x[c] * s + out->jitter_x;
         v[j].y        = p->y[c] * s + out->jitter_y;
         v[j].z        = depth < 0.0f ? 0.0f : depth;
         /* PGXP's depth where the primitive has it: a w of 1 is none */
         v[j].depth    = p->w[c] > 1.0f ? p->w[c] / (p->w[c] + UPSCALER_DEPTH_HALF) : v[j].z;
         v[j].w        = p->w[c] > 1.0f ? p->w[c] : 1.0f;
         /* (without a depth on both sides it is taken not to have changed) */
         v[j].before_w = matched && p->known && p->w[c] > 1.0f && p->from_w[c] > 1.0f ? p->from_w[c] : v[j].w;
         v[j].uv       = p->texture.uv[c];
         v[j].page     = p->texture.page;
         v[j].clut     = p->texture.clut;
         v[j].window   = p->texture.window;
         v[j].limits   = p->texture.limits;
         v[j].motion_x = (matched ? p->known ? p->from_x[c] : 0.0f : pan_x) * s;
         v[j].motion_y = (matched ? p->known ? p->from_y[c] : 0.0f : pan_y) * s;
      }
      if (     draw && draw->flags == flags
            && draw->x == x0 * scale && draw->width == (x1 - x0) * scale
            && draw->y == y0 * scale && draw->height == (y1 - y0) * scale)
         draw->count += count;
      else
      {
         draw         = &u->draws[num_draws++];
         draw->first  = num_vertices;
         draw->count  = count;
         draw->flags  = flags;
         draw->x      = x0 * scale;
         draw->y      = y0 * scale;
         draw->width  = (x1 - x0) * scale;
         draw->height = (y1 - y0) * scale;
      }
      num_vertices += count;
      upscaler_mark_texture(out->sampled, &p->texture);
   }
   out->vertices     = u->vertices;
   out->draws        = u->draws;
   out->num_vertices = num_vertices;
   out->num_draws    = num_draws;
}

/* Has the frame shown, frames[prev], found by the next one */
static void upscaler_index(psx_upscaler_t *u)
{
   unsigned i;
   const upscaler_frame_t *f = &u->frames[u->prev];
   upscaler_table_clear(&u->prev_table);
   upscaler_table_clear(&u->prev_family);
   upscaler_table_clear(&u->prev_exact);
   for (i = 0; i < f->num_prims; i++)
   {
      uint32_t *slot;
      const upscaler_prim_t *p = &f->prims[i];
      if (!(slot = upscaler_table_get(&u->prev_table,
               upscaler_prim_key(p->signature, p->ordinal))))
         break;
      *slot = i + 1;
      if (!(slot = upscaler_table_get(&u->prev_family,
               upscaler_family_key(p->family, p->family_ordinal))))
         break;
      *slot = i + 1;
      if (!(slot = upscaler_table_get(&u->prev_exact, upscaler_exact_key(p))))
         break;
      if (!*slot)
         *slot = i + 1;
   }
}

/* The records a display at (@x, @y), @width x @height native pixels shows:
 * what was drawn into the areas on it since they were last shown (@drawn),
 * else the frame shown last of those in them (@frame). Returns how many. */
static unsigned upscaler_group(psx_upscaler_t *u, int x, int y,
      unsigned width, unsigned height, upscaler_record_t **group,
      bool *drawn, uint64_t *frame)
{
   unsigned i;
   unsigned num = 0;
   *drawn       = false;
   *frame       = 0;
   for (i = 0; i < UPSCALER_RECORDS; i++)
   {
      upscaler_record_t *r = &u->records[i];
      if (     !r->used
            || (int)r->x1 < x || (int)r->x0 >= x + (int)width
            || (int)r->y1 < y || (int)r->y0 >= y + (int)height)
         continue;
      if (r->shown)
      {
         if (*drawn || r->frame < *frame)
            continue;
         if (r->frame > *frame)
            num = 0;
         *frame = r->frame;
      }
      else
      {
         if (!*drawn)
            num = 0;
         *drawn = true;
      }
      group[num++] = r;
   }
   return num;
}

/* The records of @group are the frame @frame, shown */
static void upscaler_group_shown(upscaler_record_t *const *group,
      unsigned num, uint64_t frame)
{
   unsigned i;
   for (i = 0; i < num; i++)
   {
      group[i]->shown = true;
      group[i]->frame = frame;
   }
}

void psx_upscaler_pass_by(psx_upscaler_t *u, int x, int y,
      unsigned width, unsigned height)
{
   upscaler_record_t *group[UPSCALER_RECORDS];
   unsigned num;
   bool drawn;
   uint64_t frame;
   if (!u || !u->active)
      return;
   num = upscaler_group(u, x, y, width, height, group, &drawn, &frame);
   if (num && drawn)
   {
      u->jitter_index++;
      upscaler_group_shown(group, num, ++u->frame);
   }
   u->drawing = NULL;
}

void psx_upscaler_resolve(psx_upscaler_t *u, int x, int y,
      unsigned width, unsigned height, unsigned scale,
      psx_upscaler_geometry_t *out)
{
   unsigned i;
   upscaler_record_t *group[UPSCALER_RECORDS];
   unsigned num_group;
   bool drawn;
   uint64_t frame;

   memset(out, 0, sizeof(*out));
   if (!u)
      return;

   num_group = upscaler_group(u, x, y, width, height, group, &drawn, &frame);
   if (num_group)
   {
      const upscaler_record_t *last = group[0];
      for (i = 1; i < num_group; i++)
         if (group[i]->serial > last->serial)
            last = group[i];
      out->jitter_x = last->jitter_x;
      out->jitter_y = last->jitter_y;
      if (!drawn && frame == u->shown_frame)
      {
         /* Shown again: it stands still, or goes with the display when
          * that is what moved over it */
         upscaler_frame_t *f = &u->frames[u->prev];
         int pan_x           = f->origin_x - x;
         int pan_y           = f->origin_y - y;
         if (pan_x || pan_y)
         {
            unsigned j;
            for (i = 0; i < f->num_prims; i++)
            {
               upscaler_prim_t *p = &f->prims[i];
               for (j = 0; j < p->count; j++)
               {
                  p->x[j] += (float)pan_x;
                  p->y[j] += (float)pan_y;
               }
               p->area_x0 += pan_x;
               p->area_x1 += pan_x;
               p->area_y0 += pan_y;
               p->area_y1 += pan_y;
            }
            f->origin_x = x;
            f->origin_y = y;
            upscaler_index(u);
         }
         upscaler_build(u, f, width, height, scale, false,
               (float)pan_x, (float)pan_y, out);
      }
      else
      {
         upscaler_frame_t *f = &u->frames[u->prev ^ 1];
         unsigned num_prev   = u->frames[u->prev].num_prims;
         /* (without the memory nothing is handed over: all stands still) */
         if (     upscaler_gather(f, group, num_group, x, y)
               && upscaler_grow((void**)&u->claimed, &u->cap_claimed,
                  num_prev, sizeof(*u->claimed)))
         {
            if (num_prev)
               memset(u->claimed, 0, num_prev);
            upscaler_match(u, f);
            upscaler_corners(u, f);
            upscaler_build(u, f, width, height, scale, true, 0.0f, 0.0f, out);
         }
         else
         {
            f->num_prims = 0;
            upscaler_table_clear(&f->ordinals);
         }
         u->prev ^= 1;
         upscaler_index(u);
         if (drawn)
         {
            u->jitter_index++;
            frame = ++u->frame;
         }
         u->shown_frame = frame;
      }
      upscaler_group_shown(group, num_group, frame);
   }
   u->shown_width   = width;
   u->shown_height  = height;

   u->drawing       = NULL;
   out->reset       = u->reset_pending;
   u->reset_pending = false;
}
