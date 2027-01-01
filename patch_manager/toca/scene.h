#ifndef PATCH_MANAGER_TOCA_SCENE_H
#define PATCH_MANAGER_TOCA_SCENE_H

#include "../../pgxp/pgxp_value.h"
#include "projection.h"
#include "packet.h"

typedef char toca_buffers_fit[
      TOCA_HUD_BASE >= PATCH_MANAGER_MEM_BASE &&
      TOCA_HUD_BASE + 2 * TOCA_HUD_BYTES <= TOCA_PACKET_BASE &&
      TOCA_BACKUP_END <= PATCH_MANAGER_MEM_BASE + PATCH_MANAGER_MEM_SIZE ? 1 : -1];

/* These requests run synchronously at the original matrix loads. The
 * game keeps its integer GTE matrices for sorting and visibility. */
static void toca_save(unsigned index, uint32_t value)
{
   pm_chain_write32(NULL, 0x80c004u + 4 * index, value);
}

static int32_t toca_read(uint32_t base, unsigned index)
{
   return (int32_t)pm_chain_read32(NULL, base + 4 * index);
}

/* Compose the game's Q16 bases before its two truncated multiplies.
 * World coordinates are in 1/2048 of a track unit. Mesh translations
 * have four times the scale of track translations. */
static void toca_matrix(uint32_t node, int camera)
{
   const uint32_t *view = patch_manager_race_view;
   unsigned slot = camera ? TOCA_WORLD : TOCA_OBJECT;
   unsigned i, j;
   uint32_t source = node + 0x74;
   toca_save(slot, 0);
   if (camera)
   {
      uint32_t race = pm_chain_read32(NULL, 0x11b50) & 0x1fffffffu;
      uint32_t display = pm_chain_read32(NULL, 0xa62d0) & 0x1fffffffu;
      toca_save(TOCA_OBJECT, 0);
      toca_save(TOCA_SPRITE, 0);
      toca_save(TOCA_CONTACT, 0);
      toca_save(TOCA_CONTACT + 1, 0);
      if (!race || !display || ((race | display) & 3) ||
            race > PSX_RAMMask() - 0x63 || display > PSX_RAMMask() - 7 ||
            toca_read(0xa626c, 0) != 1 || toca_read(race, 24) != 1 ||
            toca_read(display, 1) != 0x00f00140 ||
            (uint32_t)toca_read(display, 0) >> 16 > 1)
         return;
      source = 0xb45e8;
   }
   else if (view[TOCA_WORLD] != 1)
      return;
   if (!node || (node & 3) || node > PSX_RAMMask() - 0xa3)
      return;

   for (i = 0; i < 3; i++)
   {
      const uint32_t *world = view + TOCA_WORLD + 1 + i * 5;
      unsigned dest = slot + 1 + i * 5;
      uint32_t row[3];
      double origin;
      int64_t fixed;
      for (j = 0; j < 3; j++)
      {
         double x = toca_read(source, j), y = toca_read(source, j + 3);
         double z = toca_read(source, j + 6);
         double axis;
         if (camera)
         {
            uint32_t lens = 0xdd128 + 12 * i;
            axis = (toca_read(lens, 0) * x + toca_read(lens, 1) * y +
                  toca_read(lens, 2) * z) / 2147483648.0;
         }
         else
            axis = toca_dot(world, x, y, z) / 65536.0;
         if (axis < -8.0 || axis > 8.0)
            return;
         row[j] = (uint32_t)(int32_t)(axis * TOCA_SCALE + (axis < 0 ? -0.5 : 0.5));
         toca_save(dest + j, row[j]);
      }
      origin = toca_dot(camera ? row : world, toca_read(node, 38),
            toca_read(node, 39), toca_read(node, 40));
      origin = camera ? -origin / 2048.0 :
            origin / 512.0 + 4.0 * toca_translation(world);
      fixed = (int64_t)(origin * TOCA_SCALE);
      toca_save(dest + 3, (uint32_t)fixed);
      toca_save(dest + 4, (uint32_t)((uint64_t)fixed >> 32));
   }
   toca_save(slot, 1);
}

/* The retail packet pool is in RAM. Wide and Far supply two larger
 * pools in patch memory. Never follow a packet beyond its own pool. */
static uint32_t toca_packet_room(uint32_t packet)
{
   uint32_t pool = pm_chain_read32(NULL, 0x9a038) & 0x1fffffffu;
   uint32_t size = pm_chain_read32(NULL, 0xa62dc);
   if ((packet & 3) || size > TOCA_PACKET_BYTES || packet - pool >= size ||
         (pool != TOCA_PACKET(0) && pool != TOCA_PACKET(1) &&
          pool > PSX_RAMMask() + 1u - size))
      return 0;
   return size - (packet - pool);
}

/* The game builds two more shadow quads by copying the first, swapping
 * their last corners with halfword stores. Follow the source slots, even
 * if several different points project to the very same screen word. */
static void toca_contact(uint32_t b)
{
   uint32_t src = patch_manager_race_view[TOCA_CONTACT];
   uint32_t a = patch_manager_race_view[TOCA_CONTACT + 1];
   unsigned i;
   toca_save(TOCA_CONTACT, 0);
   toca_save(TOCA_CONTACT + 1, 0);
   if (toca_packet_room(src) < 40 || toca_packet_room(a) < 40 ||
         toca_packet_room(b) < 40)
      return;
   for (i = 0; i < 5; i++)
   {
      uint32_t from = i < 3 ? src + 8 + 8 * i : i == 3 ? a + 24 : src + 24;
      uint32_t to = i < 4 ? b + 8 + 8 * i : a + 32;
      PGXP_value *v = ReadMem(from);
      if (v && (v->flags & VALID_01) == VALID_01 && PGXP_PictureFresh(v->count) &&
            v->value == pm_chain_read32(NULL, from) && v->value == pm_chain_read32(NULL, to))
         WriteMem(v, to);
   }
}

/* The billboard code constructs the last corner from two screen words.
 * Keep all four corners with the packet, including that mixed store. */
static void toca_billboard(uint32_t packet)
{
   const uint32_t *view = patch_manager_race_view;
   uint32_t source = view[TOCA_SPRITE];
   uint32_t h = GTE_ReadCR(26) & 65535u, xy[4];
   int32_t aspect = GTE_ScreenAspect();
   float x[4], y[4], z, ratio;
   double pos[3];
   unsigned i;
   toca_save(TOCA_SPRITE, 0);
   if (!source || source > PSX_RAMMask() - 27 || ((source | packet) & 3) ||
         view[TOCA_WORLD] != 1 || !h || GTE_ReadCR(24) || GTE_ReadCR(25) ||
         toca_packet_room(packet) < 40)
      return;
   toca_transform(view + TOCA_WORLD, toca_read(source, 0) / 2048.0,
         toca_read(source, 1) / 2048.0, toca_read(source, 2) / 2048.0, 0, pos);
   if (pos[2] <= h * 0.5 || pos[2] >= 65535.0)
      return;
   z = (float)pos[2];
   ratio = h / z;
   for (i = 0; i < 3; i++)
   {
      uint32_t corner = GTE_ReadDR(i * 2);
      xy[i] = pm_chain_read32(NULL, packet + 8 + 8 * i);
      if (xy[i] != GTE_ReadDR(12 + i) ||
            corner != pm_chain_read32(NULL, source + 16 + i * 4))
         return;
      x[i] = (float)(pos[0] + (int16_t)corner) * ratio *
            (aspect ? aspect / 65536.f : 1.f);
      y[i] = (float)(pos[1] + (int16_t)(corner >> 16)) * ratio;
      if (x[i] < -1024 || x[i] > 1023 || y[i] < -1024 || y[i] > 1023)
         return;
   }
   xy[3] = (xy[1] & 0xffffu) | (xy[2] & 0xffff0000u);
   if (xy[3] != pm_chain_read32(NULL, packet + 32))
      return;
   x[3] = x[1];
   y[3] = y[2];
   for (i = 0; i < 4; i++)
      PGXP_StoreVertex(packet + 8 + i * 8, x[i], y[i], z, xy[i]);
}

static void toca_scene(uint32_t port, uint32_t address)
{
   uint32_t node = address & 0x1fffffffu;
   unsigned i;
   switch (port)
   {
      case PATCH_MANAGER_CAMERA_PORT:
      case PATCH_MANAGER_OBJECT_PORT:
         toca_matrix(node, port == PATCH_MANAGER_CAMERA_PORT);
         break;
      case PATCH_MANAGER_SHADOW_PORT:
         for (i = 0; i < 21; i++)
            toca_save(TOCA_SHADOW + i, node && !(node & 3) && node <= PSX_RAMMask() - 83
                  ? pm_chain_read32(NULL, node + i * 4) : 0x80000000u);
         break;
      case PATCH_MANAGER_SPRITE_PORT:
         toca_save(TOCA_SPRITE, node);
         break;
      case PATCH_MANAGER_CONTACT_SRC:
         toca_save(TOCA_CONTACT, node);
         break;
      case PATCH_MANAGER_CONTACT_A:
         toca_save(TOCA_CONTACT + 1, node);
         break;
      case PATCH_MANAGER_CONTACT_B:
         toca_contact(node);
         break;
      case PATCH_MANAGER_QUAD_PORT:
         toca_billboard(node);
         break;
   }
}

#endif
