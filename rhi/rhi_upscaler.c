/* SPDX-License-Identifier: MIT */
/* The geometry side of a frontend temporal upscaler; see rhi_upscaler.h */

#include "rhi_upscaler.h"
#include "rhi_resolution.h"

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
/* What a primitive is nearer than the one drawn before it by */
#define UPSCALER_DEPTH_STEP (1.0f / 65536.0f)
/* PGXP's view-space z this far is depth 0.5 */
#define UPSCALER_DEPTH_HALF 512.0f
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
   psx_upscaler_texture_t texture;
   /* How far it was from the frame before, over its vertices */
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
   /* Each primitive's match in the frame before while a frame is
    * resolved, and which of those are matched, so a family match takes
    * none a signature match has */
   const upscaler_prim_t **matches;
   unsigned cap_matches;
   unsigned char *claimed;
   unsigned cap_claimed;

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
   }
   free(u->matches);
   free(u->claimed);
   upscaler_table_free(&u->prev_table);
   upscaler_table_free(&u->prev_family);
   upscaler_table_free(&u->prev_exact);
   upscaler_table_free(&u->shifts);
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
   }
}

/* Of the primitives of the frame before drawn under @p's signature (or
 * its family) with an ordinal near its own that are not claimed, the one
 * it is nearest to where that would be had it moved by @motion (if any) or
 * gone on as it went the frame before; NULL when none is near enough. */
static const upscaler_prim_t *upscaler_match_near(psx_upscaler_t *u,
      const upscaler_prim_t *p, const float *motion, bool by_family)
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
   if (found)
      middle += (long)found - UPSCALER_SHIFT_BIAS;

   for (k = 0; k <= UPSCALER_ORDINAL_WINDOW * 2; k++)
   {
      unsigned j;
      uint32_t index;
      const upscaler_prim_t *q;
      float cost       = 0.0f;
      float cost_going = 0.0f;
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
      for (j = 0; j < p->count; j++)
      {
         float dx = p->x[j] - q->x[j];
         float dy = p->y[j] - q->y[j];
         if (dx * dx + dy * dy > far2)
            break;
         cost_going += (dx - q->motion_x) * (dx - q->motion_x)
               + (dy - q->motion_y) * (dy - q->motion_y);
         if (motion)
            cost += (dx - motion[0]) * (dx - motion[0])
                  + (dy - motion[1]) * (dy - motion[1]);
      }
      if (!motion || cost_going < cost)
         cost = cost_going;
      if (j == p->count && (!best || cost < best_cost))
      {
         best      = q;
         best_cost = cost;
      }
   }
   if (best && (shift = upscaler_table_get(&u->shifts, key)))
      *shift = (uint32_t)((long)(by_family ? best->family_ordinal : best->ordinal)
            - ordinal + UPSCALER_SHIFT_BIAS);
   return best;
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

/* How far @p is from @q, over its vertices */
static void upscaler_motion(const upscaler_prim_t *p,
      const upscaler_prim_t *q, float *motion)
{
   unsigned j;
   motion[0] = motion[1] = 0.0f;
   for (j = 0; j < p->count; j++)
   {
      motion[0] += p->x[j] - q->x[j];
      motion[1] += p->y[j] - q->y[j];
   }
   motion[0] /= (float)p->count;
   motion[1] /= (float)p->count;
}

/* Finds each of @f's primitives in the frame before, for u->matches.
 *
 * What stands still is found first, so nothing takes its place, then what
 * was the only one of its signature in both frames. Those are certain. Of
 * the rest, drawn alike and maybe in rows (tiles, grass, untextured
 * polygons), the nearest is another one as soon as they go further than
 * half the way between two: they are looked for where the last certain
 * one drawn before them says that they came from, or their own going. What
 * is left is matched by family among what that left. */
static void upscaler_match(psx_upscaler_t *u, upscaler_frame_t *f)
{
   unsigned i;
   int pass;
   float motion[2];
   bool known             = false;
   upscaler_frame_t *prev = &u->frames[u->prev];

   upscaler_table_clear(&u->shifts);
   for (i = 0; i < f->num_prims; i++)
   {
      const upscaler_prim_t *q = upscaler_match_exact(u, &f->prims[i]);
      u->matches[i]            = q;
      if (q)
         u->claimed[q - prev->prims] = 1;
   }
   for (pass = 0; pass < 2; pass++)
   {
      /* pass 0: the certain ones, and the first one's motion */
      for (i = 0; i < f->num_prims; i++)
      {
         upscaler_prim_t *p       = &f->prims[i];
         const upscaler_prim_t *q = u->matches[i];
         bool certain = upscaler_table_find(&f->ordinals, p->signature) == 1
               && upscaler_table_find(&prev->ordinals, p->signature) == 1;
         if (!q && (certain ? pass == 0 : pass == 1))
         {
            q = upscaler_match_near(u, p, known ? motion : NULL, false);
            u->matches[i] = q;
            if (q)
               u->claimed[q - prev->prims] = 1;
         }
         if (q && certain && (pass == 1 || !known))
         {
            upscaler_motion(p, q, motion);
            known = true;
         }
      }
   }
   upscaler_table_clear(&u->shifts);
   for (i = 0; i < f->num_prims; i++)
   {
      upscaler_prim_t *p       = &f->prims[i];
      const upscaler_prim_t *q = u->matches[i];
      if (!q)
      {
         q = upscaler_match_near(u, p, known ? motion : NULL, true);
         u->matches[i] = q;
         if (q)
            u->claimed[q - prev->prims] = 1;
      }
      else if (upscaler_table_find(&f->ordinals, p->signature) == 1)
      {
         upscaler_motion(p, q, motion);
         known = true;
      }
   }
   for (i = 0; i < f->num_prims; i++)
      if (u->matches[i])
      {
         upscaler_motion(&f->prims[i], u->matches[i], motion);
         f->prims[i].motion_x = motion[0];
         f->prims[i].motion_y = motion[1];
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
      const upscaler_prim_t *q   = matched ? u->matches[i] : NULL;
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
         v[j].before_w = p->w[c] > 1.0f && q && q->w[c] > 1.0f ? q->w[c] : v[j].w;
         v[j].uv       = p->texture.uv[c];
         v[j].page     = p->texture.page;
         v[j].clut     = p->texture.clut;
         v[j].window   = p->texture.window;
         v[j].limits   = p->texture.limits;
         v[j].motion_x = (matched ? q ? p->x[c] - q->x[c] : 0.0f : pan_x) * s;
         v[j].motion_y = (matched ? q ? p->y[c] - q->y[c] : 0.0f : pan_y) * s;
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

void psx_upscaler_resolve(psx_upscaler_t *u, int x, int y,
      unsigned width, unsigned height, unsigned scale,
      psx_upscaler_geometry_t *out)
{
   unsigned i;
   upscaler_record_t *group[UPSCALER_RECORDS];
   unsigned num_group   = 0;
   bool drawn           = false;
   uint64_t frame       = 0;

   memset(out, 0, sizeof(*out));
   if (!u)
      return;

   /* What was drawn into the areas the display shows since they were last
    * shown, else the frame shown last of those in them */
   for (i = 0; i < UPSCALER_RECORDS; i++)
   {
      upscaler_record_t *r = &u->records[i];
      if (     !r->used
            || (int)r->x1 < x || (int)r->x0 >= x + (int)width
            || (int)r->y1 < y || (int)r->y0 >= y + (int)height)
         continue;
      if (r->shown ? drawn || r->frame < frame : false)
         continue;
      if ((!r->shown && !drawn) || (r->shown && r->frame > frame))
         num_group = 0;
      if (r->shown)
         frame = r->frame;
      else
         drawn = true;
      group[num_group++] = r;
   }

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
               && upscaler_grow((void**)&u->matches, &u->cap_matches,
                  f->num_prims, sizeof(*u->matches))
               && upscaler_grow((void**)&u->claimed, &u->cap_claimed,
                  num_prev, sizeof(*u->claimed)))
         {
            if (num_prev)
               memset(u->claimed, 0, num_prev);
            upscaler_match(u, f);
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
      for (i = 0; i < num_group; i++)
      {
         group[i]->shown = true;
         group[i]->frame = frame;
      }
   }
   u->shown_width   = width;
   u->shown_height  = height;

   u->drawing       = NULL;
   out->reset       = u->reset_pending;
   u->reset_pending = false;
}
