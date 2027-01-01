/* The faces of a model PATCH_MANAGER_FACES_PORT draws
 * (patch_manager_faces.h): Final Fantasy VII's battle has a list of them
 * per model, triangles and quads with a texture, then triangles and quads
 * with a colour a corner. Each is turned by the GTE, left out where it is
 * past its range, shows its back or is off the screen on one side, and
 * goes as a packet into the table's entry of its depth.
 *
 * The faces of a model share their corners. Where nothing has to follow the
 * GTE itself, a corner is placed once a call, past the registers, for all
 * the faces that have it; the last face goes through the GTE, which leaves
 * there what the game's code would. */
#include <string.h>
#include <retro_inline.h>
#include "patch_manager_faces.h"
#include "../mednafen/psx/gte.h"

#define FC_RTPT  0x4A280030u
#define FC_RTPS  0x4A180001u
#define FC_NCLIP 0x4B400006u
#define FC_AVSZ3 0x4B58002Du
#define FC_AVSZ4 0x4B68002Eu
#define FC_DPCT  0x4AF8002Au
#define FC_DPCS  0x4A780010u

/* the flags of a call */
#define FC_BOTH   0x20u    /* both sides show */
#define FC_PAGED  0x40u    /* the face has its texture page */
#define FC_GREY   0x80u    /* and how light it is */
#define FC_PLAIN  0x10u    /* no far colour */
#define FC_CODED  0x100u   /* the face has its command */

/* faces of a kind there can be */
#define FC_MOST   0x2000u

static INLINE uint32_t fc_get(const uint8_t *p)
{
   return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static INLINE uint32_t fc_get16(const uint8_t *p)
{
   return p[0] | ((uint32_t)p[1] << 8);
}

static INLINE int32_t fc_gets16(const uint8_t *p)
{
   return (int16_t)fc_get16(p);
}

static INLINE void fc_put(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static INLINE void fc_put16(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
}

/* A word of a packet, which is at address */
static INLINE void fc_word(const pm_faces_mem_t *m, uint8_t *p,
      uint32_t address, unsigned offset, unsigned from, uint32_t v)
{
   fc_put(p + offset, v);
   if (m->stored)
      m->stored(m->user, from, address + offset, v);
}

/* A corner's place on the screen from a register of the GTE's */
static INLINE uint32_t fc_place(const pm_faces_mem_t *m, unsigned corner,
      unsigned reg)
{
   const uint32_t v = GTE_ReadDR(reg);
   if (m->moved)
      m->moved(m->user, corner, reg, v);
   return v;
}

/* A corner into the GTE's vector n */
static INLINE void fc_corner(unsigned n, const uint8_t *v)
{
   GTE_WriteDR(2 * n, fc_get(v));
   GTE_WriteDR(2 * n + 1, fc_get(v + 4));
}

/* The corners placed so far, by where they are from the base */
#define FC_KEPT 1024u    /* a power of two */

typedef struct fc_kept
{
   gte_view_t  view;
   uint32_t    at[FC_KEPT];     /* the offset's 16 bits, and above it the
                                 * call it was placed in (1 and up) */
   uint32_t    call;
   gte_place_t place[FC_KEPT];
} fc_kept_t;

static INLINE const gte_place_t *fc_placed(fc_kept_t *k,
      const uint8_t *corner, const uint8_t *q)
{
   const uint32_t at    = fc_get16(q) | (k->call << 16);
   const uint32_t entry = (at >> 3) & (FC_KEPT - 1);
   gte_place_t *to      = &k->place[entry];

   if (k->at[entry] != at)
   {
      const uint8_t *v = corner + (int16_t)at;
      k->at[entry]     = at;
      GTE_ViewPlace(&k->view, fc_get(v), fc_get(v + 4), to);
   }
   return to;
}

/* What NCLIP makes of three places */
static INLINE int32_t fc_side(const uint32_t *xy)
{
   const int32_t x0 = (int16_t)xy[0], y0 = (int32_t)xy[0] >> 16;
   const int32_t x1 = (int16_t)xy[1], y1 = (int32_t)xy[1] >> 16;
   const int32_t x2 = (int16_t)xy[2], y2 = (int32_t)xy[2] >> 16;
   return x0 * (y1 - y2) + x1 * (y2 - y0) + x2 * (y0 - y1);
}

/* And AVSZ3 or AVSZ4 of the sum of the depths */
static INLINE uint32_t fc_depth(uint32_t sum, int32_t scale)
{
   const int64_t depth = ((int64_t)scale * sum) >> 12;
   return depth < 0 ? 0 : depth > 0xFFFF ? 0xFFFFu : (uint32_t)depth;
}

/* Whether a face is off the screen's left, right, top or bottom, as the
 * game asks: by its first corner's side the others are looked at */
static INLINE int fc_off(const uint32_t *xy, unsigned corners)
{
   const int x_left = (int16_t)xy[0] < 0, y_up = (int32_t)xy[0] < 0;
   int x_in = 0, y_in = 0;
   unsigned i;
   for (i = 0; i < corners; i++)
   {
      const int32_t x = (int16_t)xy[i], y = (int32_t)xy[i] >> 16;
      x_in |= x_left ? x >= 0 : x < 320;
      y_in |= y_up ? y >= 0 : y < 166;
   }
   return !x_in || !y_in;
}

/* A colour nearer the far one, by the tint's lower half */
static INLINE uint32_t fc_far(uint32_t colour, uint32_t tint)
{
   GTE_WriteDR(8, tint & 0xFFFFu);
   GTE_WriteDR(6, colour);
   GTE_Instruction(FC_DPCS);
   return GTE_ReadDR(22);
}

int pm_faces_run(const pm_faces_mem_t *m, uint32_t address)
{
   static fc_kept_t kept_corners;
   /* a face in the list, its packet, by the kind: bit 0 four corners,
    * bit 1 a colour a corner and no texture */
   static const uint8_t face_bytes[4]   = { 16, 20, 20, 24 };
   static const uint8_t packet_bytes[4] = { 32, 40, 28, 36 };
   uint8_t *req = m->lend(m->user, address, PM_FACES_WORDS * 4);
   uint32_t r[PM_FACES_WORDS], count[4], faces = 0, most = 0, at, start,
            flags, tint, page, shown = 0, all = 0, kept = 0xFFFFFFFFu,
            left = 0, depth = 0, last_z = 0, told = 0, part;
   const uint8_t *list, *q, *corner;
   uint8_t *out, *table;
   unsigned i, kind, shift;
   int32_t scale[2];
   int placed;
   /* corners placed past the GTE before a face and its own; and the faces
    * whose corners 0 to 2, and 3, were moved() last */
   uint32_t turned = 0, face = 0, face_three = 0, face_four = 0;
   const uint8_t *three = NULL, *four = NULL;

   if (!req)
      return 0;
   for (i = 0; i < PM_FACES_WORDS; i++)
      r[i] = fc_get(req + 4 * i);
   if (r[PM_FACES_OP] != 1)
      return 0;

   /* all it will reach, before any of it is done */
   for (i = 0; i < 4; i++)
   {
      q = m->lend(m->user, r[PM_FACES_LIST] + faces, 4);
      if (!q)
         return 0;
      count[i] = (i & 1) ? fc_get(q) : (uint32_t)fc_gets16(q);
      if (count[i] > FC_MOST)
         return 0;
      left  += count[i];
      faces += 4 + count[i] * face_bytes[i];
      most  += count[i] * packet_bytes[i];
   }
   shift  = r[PM_FACES_SHIFT] & 31;
   list   = m->lend(m->user, r[PM_FACES_LIST], faces);
   corner = m->lend(m->user, r[PM_FACES_BASE] - 0x8000u, 0x10008u);
   table  = m->lend(m->user, r[PM_FACES_TABLE],
         ((0xFFFFu >> shift) + 1) * 4);
   start  = r[PM_FACES_AT];
   out    = most ? m->lend(m->user, start, most) : req;
   if (     !list || !corner || !table || !out
         || ((r[PM_FACES_TABLE] | start | r[PM_FACES_LIST]) & 3))
      return 0;
   corner += 0x8000;

   placed = !m->whole && (m->corner || !m->moved) && left > 1
      && GTE_ViewTake(&kept_corners.view);
   if (placed)
   {
      kept_corners.call = (kept_corners.call + 1) & 0xFFFFu;
      if (!kept_corners.call)
      {
         memset(kept_corners.at, 0, sizeof(kept_corners.at));
         kept_corners.call = 1;
      }
      scale[0] = (int16_t)GTE_ReadCR(29);
      scale[1] = (int16_t)GTE_ReadCR(30);
   }

   flags = r[PM_FACES_FLAGS];
   tint  = r[PM_FACES_TINT];
   page  = r[PM_FACES_PAGE];
   /* (the first count's word has the model's page above it) */
   if (!(flags & FC_PAGED))
      page += fc_get16(list + 2) & 0x19Fu;
   at    = start;
   q     = list;
   for (kind = 0; kind < 4; kind++)
   {
      const unsigned corners = 3 + (kind & 1);
      const uint32_t bytes   = packet_bytes[kind];
      uint32_t n             = count[kind];

      q   += 4;
      all += n << (kind & 1);
      for (; n; n--, q += face_bytes[kind])
      {
         const uint8_t *c = q + 8;
         uint32_t xy[4], entry;
         int32_t side;
         uint8_t *p, *t;

         if (placed && --left)
         {
            const gte_place_t *a = fc_placed(&kept_corners, corner, q);
            uint32_t z           = a->z;

            face    = turned;
            turned += 3;
            entry  = a->flags;
            xy[0]  = a->xy;
            a      = fc_placed(&kept_corners, corner, q + 2);
            entry |= a->flags;
            xy[1]  = a->xy;
            z     += a->z;
            a      = fc_placed(&kept_corners, corner, q + 4);
            entry |= a->flags;
            xy[2]  = a->xy;
            z     += a->z;
            last_z = a->z;
            if (entry & 0x60000u)
               continue;
            if (!(flags & FC_BOTH))
            {
               side = fc_side(xy);
               if (!side && !(kind & 1))
                  continue;
               if (side && (int32_t)((uint32_t)side ^ r[PM_FACES_TURNED]) < 0)
                  continue;
            }
            if (corners == 4)
            {
               a      = fc_placed(&kept_corners, corner, q + 6);
               xy[3]  = a->xy;
               z     += a->z;
               last_z = a->z;
               turned++;
               four      = q;
               face_four = face;
            }
            three      = q;
            face_three = face;
            if (fc_off(xy, corners))
               continue;
            depth = fc_depth(z, scale[kind & 1]) | 0x10000u;
         }
         else
         {
            if (placed)
            {
               /* what the faces before leave that this one may not */
               GTE_WriteDR(19, last_z);
               if (depth)
                  GTE_WriteDR(7, depth & 0xFFFFu);
               depth = 0;
               if (m->corner)
               {
                  for (i = 0; three && i < 3; i++)
                     m->corner(m->user, i, 0, fc_placed(&kept_corners, corner,
                              three + 2 * i), face_three + i);
                  if (four)
                     m->corner(m->user, 3, 0, fc_placed(&kept_corners, corner,
                              four + 6), face_four + 3);
               }
               if (m->counted)
                  m->counted(m->user, turned);
            }
            fc_corner(0, corner + fc_gets16(q));
            fc_corner(1, corner + fc_gets16(q + 2));
            fc_corner(2, corner + fc_gets16(q + 4));
            GTE_Instruction(FC_RTPT);
            entry = GTE_ReadCR(31);
            GTE_Instruction(FC_NCLIP);
            if (entry & 0x60000u)
               continue;
            if (!(flags & FC_BOTH))
            {
               side = (int32_t)GTE_ReadDR(24);
               /* (a quad with its first three corners in line may show) */
               if (!side && !(kind & 1))
                  continue;
               if (side && (int32_t)((uint32_t)side ^ r[PM_FACES_TURNED]) < 0)
                  continue;
            }
            xy[0] = fc_place(m, 0, 12);
            xy[1] = fc_place(m, 1, 13);
            xy[2] = fc_place(m, 2, 14);
            if (corners == 4)
            {
               fc_corner(0, corner + fc_gets16(q + 6));
               GTE_Instruction(FC_RTPS);
               xy[3] = fc_place(m, 3, 14);
            }
            if (fc_off(xy, corners))
               continue;
         }

         p = out + (at - start);
         if (at >> 12 != kept)
            m->write(m->user, at);
         kept = (at + bytes - 4) >> 12;
         if (kept != at >> 12)
            m->write(m->user, at + bytes - 4);
         if (depth && m->corner)
            for (i = 0; i < corners; i++)
            {
               fc_put(p + 8 + 8 * i, xy[i]);
               m->corner(m->user, i, at + 8 + 8 * i, fc_placed(&kept_corners,
                        corner, q + 2 * i), face + i);
            }
         else
            for (i = 0; i < corners; i++)
               fc_word(m, p, at, 8 + 8 * i, i, xy[i]);

         if (!depth)
         {
            GTE_Instruction(corners == 4 ? FC_AVSZ4 : FC_AVSZ3);
            entry = GTE_ReadDR(7);
         }
         else
            entry = depth & 0xFFFFu;
         entry = (entry >> shift) * 4;
         t     = table + entry;
         /* (at most 64 KiB, which lie in 17 pages) */
         part  = 1u << (((r[PM_FACES_TABLE] & 0xFFFu) + entry) >> 12);
         if (!(told & part))
         {
            told |= part;
            m->write(m->user, r[PM_FACES_TABLE] + entry);
         }
         fc_put(p, (fc_get(t) & 0xFFFFFFu) | ((bytes / 4 - 1) << 24));
         fc_put(t, at & 0xFFFFFFu);

         if (kind & 2)
         {
            uint32_t v = fc_get(c);
            if (tint & 0xFFFFu)
            {
               GTE_WriteDR(21, fc_get(c + 4));
               GTE_WriteDR(20, fc_get(c + 8));
               GTE_WriteDR(22, v);
               GTE_WriteDR(6, v);
               GTE_WriteDR(8, tint & 0xFFFFu);
               GTE_Instruction(FC_DPCT);
               fc_word(m, p, at, 20, PM_FACES_REG + 20, GTE_ReadDR(20));
               fc_word(m, p, at, 12, PM_FACES_REG + 21, GTE_ReadDR(21));
               fc_word(m, p, at, 4, PM_FACES_NONE,
                     GTE_ReadDR(22) | (tint & 0xFFFF0000u));
               if (corners == 4)
                  fc_word(m, p, at, 28, PM_FACES_REG + 22,
                        fc_far(fc_get(c + 12), tint));
            }
            else
            {
               fc_word(m, p, at, 4, PM_FACES_NONE, v | tint);
               fc_word(m, p, at, 12, PM_FACES_NONE, fc_get(c + 4));
               fc_word(m, p, at, 20, PM_FACES_NONE, fc_get(c + 8));
               if (corners == 4)
                  fc_word(m, p, at, 28, PM_FACES_NONE, fc_get(c + 12));
            }
         }
         else
         {
            const uint32_t uv   = r[PM_FACES_UV];
            const uint32_t look = (uint32_t)
               fc_gets16(corners == 4 ? q + 18 : q + 6);
            uint32_t v, code = 0;

            fc_word(m, p, at, 12, PM_FACES_NONE,
                  fc_get(c) + r[PM_FACES_CLUT] + uv);
            fc_put16(p + 20, fc_get16(c + 4) + uv);
            fc_put16(p + 28, fc_get16(c + 6) + uv);
            if (corners == 4)
               fc_put16(p + 36, fc_get16(c + 8) + uv);
            if (flags & FC_PAGED)
               fc_put16(p + 22, ((look >> 8) & 0x19Fu) + page);
            else
            {
               fc_put16(p + 22, page);
               if (flags & FC_CODED)
                  code = (look & 0xFF00u) << 16;
            }
            if (m->stored)
               for (i = 20; i < bytes; i += 8)
                  m->stored(m->user, PM_FACES_NONE, at + i, fc_get(p + i));
            v = corners == 4 ? 0x2C000000u : 0x24000000u;
            if (flags & FC_GREY)
            {
               v |= (tint & 0xFF000000u) | (look & 0xFFu) * 0x10101u;
               if (!(flags & FC_PLAIN) && (tint & 0xFFFFu))
                  /* (the game's quads take the upper half elsewhere) */
                  v = fc_far(v, tint)
                     | ((corners == 4 ? uv : tint) & 0xFFFF0000u);
            }
            else
               v |= tint;
            fc_word(m, p, at, 4, PM_FACES_NONE, v | code);
         }
         at    += bytes;
         shown += 1u << (kind & 1);
      }
   }
   fc_put(req + 4 * PM_FACES_AT, at);
   fc_put(req + 4 * PM_FACES_ALL, r[PM_FACES_ALL] + all);
   fc_put(req + 4 * PM_FACES_SHOWN, r[PM_FACES_SHOWN] + shown);
   fc_put(req, r[PM_FACES_OP] | 0x80000000u);
   return 1;
}
