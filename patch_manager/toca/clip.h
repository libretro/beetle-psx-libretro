#ifndef PATCH_MANAGER_TOCA_CLIP_H
#define PATCH_MANAGER_TOCA_CLIP_H

#include <math.h>
#include "projection.h"

/* Clip track triangles in camera space, before perspective division.
 * Keep the original corners and texture mapping on both sides of a
 * shared edge. A clipped triangle may gain one corner per plane. */
typedef struct
{
   double x, y, z, u, v;
   uint32_t xy;
} toca_point;

static double toca_side(const toca_point *p, unsigned side, const double *limit)
{
   switch (side)
   {
      case 0: return p->z - limit[0];
      case 1: return p->z * limit[1] + p->x;
      case 2: return p->z * limit[1] - p->x;
      case 3: return p->z * limit[2] + p->y;
      default: return p->z * limit[2] - p->y;
   }
}

static unsigned toca_cut(const toca_point *in, unsigned n, toca_point *out,
      unsigned side, const double *limit)
{
   const toca_point *a = &in[n - 1];
   double da = toca_side(a, side, limit);
   unsigned i, count = 0;
   for (i = 0; i < n; i++)
   {
      const toca_point *b = &in[i];
      double db = toca_side(b, side, limit);
      if ((da < 0 && db > 0) || (da > 0 && db < 0))
      {
         double s = 1.0 / (da - db);
         toca_point *p;
         if (count == 8)
            return 9;
         p = &out[count++];
         p->xy = 0x80008000u;
         p->x = (da * b->x - db * a->x) * s;
         p->y = (da * b->y - db * a->y) * s;
         p->z = (da * b->z - db * a->z) * s;
         p->u = (da * b->u - db * a->u) * s;
         p->v = (da * b->v - db * a->v) * s;
      }
      if (db >= 0)
      {
         if (count == 8)
            return 9;
         out[count++] = *b;
      }
      a = b;
      da = db;
   }
   return count;
}

/* Transform only faces that need a cut. Regular SWC2 stores already
 * carry the original GTE projections with their packet addresses. */
static uint32_t toca_clip(uint32_t end)
{
   const uint32_t *view = patch_manager_race_view;
   uint32_t base = view[15] & 0x1fffffffu, indices = view[16];
   uint32_t addr = (end & 0x1fffffffu) - 32u;
   uint32_t room = toca_packet_room(addr);
   uint32_t tag, colour, tex[3], h = GTE_ReadCR(26) & 65535u;
   int32_t aspect = GTE_ScreenAspect();
   float scale = aspect ? aspect / 65536.0f : 1.f;
   double limit[3];
   int16_t rot[9];
   int32_t shift[3];
   toca_point pts[2][8], *p = pts[0];
   unsigned i, j, n = 3;

   /* Both the original packet buffer and the two expanded buffers are
    * contiguous. Never follow a wrapped pointer or cross a buffer. */
   if (view[PATCH_MANAGER_ROAD_FRACTION + 3] != 1 || !h ||
         (end & 0x1fffffffu) < 32 ||
         GTE_ReadCR(24) || GTE_ReadCR(25) || (addr & 3) || (base & 3) ||
         room < 32)
      return 0;
   tag = pm_chain_read32(NULL, addr);
   colour = pm_chain_read32(NULL, addr + 4);
   if (tag >> 24 != 7 || ((colour >> 24) & 0xfd) != 0x24)
      return 0;

   for (i = 0; i < 3; i++)
   {
      uint32_t xy = pm_chain_read32(NULL, addr + 8 + i * 8);
      int x = (int16_t)xy, y = (int16_t)(xy >> 16);
      if (GTE_ReadDR(17 + i) <= h / 2 + 1 || x < -480 || x > 480 ||
            y < -240 || y > 240)
         break;
   }
   if (i == 3)
      return end;

   for (i = 0; i < 9; i++)
      rot[i] = (int16_t)(GTE_ReadCR(i / 2) >> (16 * (i & 1)));
   for (i = 0; i < 3; i++)
      shift[i] = (int32_t)GTE_ReadCR(5 + i);
   for (i = 0; i < 3; i++, indices >>= 10)
   {
      uint32_t vertex = base + (indices & 1023) * 8;
      uint32_t xy;
      int32_t x, y, z;
      double pos[3];
      if (vertex > PSX_RAMMask() - 7)
         return 0;
      xy = pm_chain_read32(NULL, vertex);
      x = (int16_t)xy;
      y = (int16_t)(xy >> 16);
      z = (int16_t)pm_chain_read32(NULL, vertex + 4);
      if (view[TOCA_WORLD] == 1)
         toca_transform(view + TOCA_WORLD, x, y, z, 0, pos);
      else
         for (j = 0; j < 3; j++)
         {
            const int16_t *axis = rot + 3 * j;
            double dot = (double)axis[0] * x + (double)axis[1] * y +
                  (double)axis[2] * z;
            pos[j] = shift[j] + (dot +
                  (int32_t)view[PATCH_MANAGER_ROAD_FRACTION + j]) / 4096.0;
         }
      /* A corner inside the GTE's divide clamp must be reprojected
       * even if the guard band keeps it. */
      p[i].xy = GTE_ReadDR(17 + i) > h / 2 + 1
            ? pm_chain_read32(NULL, addr + 8 + i * 8) : 0x80008000u;
      p[i].x = pos[0];
      p[i].y = pos[1];
      p[i].z = pos[2];
      tex[i] = pm_chain_read32(NULL, addr + 12 + i * 8);
      p[i].u = tex[i] & 255;
      p[i].v = (tex[i] >> 8) & 255;
   }

   /* The game's nearest pieces reach H/4. Keep a guard band around
    * the view inside the GPU's 1024 by 512 span limits. */
   limit[0] = h / 4.0;
   limit[1] = 480.0 / (h * (double)scale);
   limit[2] = 240.0 / h;
   for (i = 0; i < 5 && n >= 3; i++)
   {
      toca_point *out = p == pts[0] ? pts[1] : pts[0];
      n = toca_cut(p, n, out, i, limit);
      if (n > 8)
         return 0;
      p = out;
   }
   if (n < 3)
   {
      /* The ordering table already points here. Keep the link. */
      pm_chain_write32(NULL, addr, tag & 0xffffff);
      return end;
   }
   if ((n - 2) * 32u > room)
      return 0;

   /* Match the GTE shadow's rounding at uncut corners shared with
    * ordinary packets. A double division here can move a raster edge. */
   for (i = 0; i < n; i++)
   {
      float ratio = (float)h / (float)p[i].z;
      p[i].x = (float)p[i].x * ratio * scale;
      p[i].y = (float)p[i].y * ratio;
   }

   /* Keep the successor in the final tag. The palette and page stay
    * in their packet slots even when the fan reorders the corners. */
   for (i = 1; i + 1 < n; i++, addr += 32)
   {
      pm_chain_write32(NULL, addr, i + 2 < n ? 0x07000000u | (addr + 32) : tag);
      pm_chain_write32(NULL, addr + 4, colour);
      for (j = 0; j < 3; j++)
      {
         const toca_point *q = &p[j ? i + j - 1 : 0];
         float x = (float)q->x, y = (float)q->y;
         /* Uncut neighbours keep the GTE's packed corner. Preserve
          * it here too for native rasterization and saved packets.
          * No GTE projection can produce -32768 on either axis. */
         uint32_t word = q->xy != 0x80008000u ? q->xy :
               (uint16_t)(int)floor(x) | ((uint32_t)(int)floor(y) << 16);
         uint32_t uv = (tex[j] & 0xffff0000u) | (unsigned)(q->u + 0.5) |
               ((unsigned)(q->v + 0.5) << 8);
         uint32_t slot = addr + 8 + j * 8;
         pm_chain_write32(NULL, slot, word);
         pm_chain_write32(NULL, slot + 4, uv);
         PGXP_StoreTexturedVertex(slot, x, y, (float)q->z, word,
               (float)q->u, (float)q->v, uv);
      }
   }
   return end + (n - 3) * 32;
}

#endif
