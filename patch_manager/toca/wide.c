#include "race.h"

#define RRA_WS_FRAME DISPLAY
#define RRA_WS_FRAME_INDEX(frame) BUFFER
#define RRA_WS_WIDTH 320
#define RRA_WS_HEIGHT 240
#define RRA_WS_LISTS {0, 0, 1, 1, {0}}
#define RRA_CLEAROTAG 0x8009a0b0
#include "../rr/rr_ws.c"

#define SLOPE WORD(0x800a6298)

/* TOCA builds the instruments after the view. Replace the first bucket
 * only when its entire chain has been copied, before the flip adds the
 * drawing environment. The game keeps both its original lists. */
void hud(void)
{
   u32 *place, *start, *out, *last = 0;
   const u32 *previous = 0;
   u32 next, i;
   s32 page = -1;
   if (!SINGLE || !rr_ws.scale)
      return;
   place = (u32 *)TABLE(BUFFER);
   start = out = (u32 *)CACHED(TOCA_HUD_BASE + TOCA_HUD_BYTES * BUFFER);
   next = *place & RR_WS_ADDRESS;
   for (i = 0; i < 1024; i++)
   {
      const u32 *node;
      u32 words, n, full = 0;
      s32 anchor = 160;
      if (next == RR_WS_END)
      {
         if (last)
         {
            *last |= RR_WS_END;
            *place = (*place & 0xff000000u) | ((u32)start & RR_WS_ADDRESS);
         }
         return;
      }
      if (next >= 0x200000 || (next & 3))
         return;
      node = (const u32 *)(0x80000000u | next);
      words = *node >> 24;
      if (words >= (0x200000u - next) / 4)
         return;
      next = *node & RR_WS_ADDRESS;
      if (!words)
         continue;
      if (words >= 2 && node[1] >> 24 >= 0x20 && node[1] >> 24 < 0x80)
      {
         s32 x = (s16)node[2], y = (s16)(node[2] >> 16);
         full = words == 5 && !(u16)node[2] && (u16)node[3] == 320;
         if (y < 45 && x < 90)
            anchor = 0;
         else if ((y < 45 && x >= 225) || (y >= 180 && x >= 195))
            anchor = 320;
      }
      n = rr_ws_copy(out, TOCA_HUD_BYTES / 4 - (out - start), node,
            words, &page, full, anchor);
      if (!n)
         return;
      /* The tachometer strips share a transparent border. Keep the
       * source overlap when both edges round to the same column. */
      if (words == 9 && anchor == 320 && node[1] >> 24 == 0x2e &&
            (u16)node[2] == (u16)node[6] &&
            (node[3] >> 8) == 0x3e78b9 && node[5] >> 16 == 14)
      {
         if (previous && (u16)previous[5] == (u16)node[3] &&
               (u16)previous[4] == (u16)node[2] + 1 &&
               (u16)last[4] == (u16)out[2])
         {
            out[2]--;
            out[6]--;
         }
         previous = node;
      }
      else
         previous = 0;
      if (last)
         *last |= (u32)out & RR_WS_ADDRESS;
      last = out;
      out += n;
   }
}

u32 wrap(u32 camera, u32 view, u32 root, u32 player)
{
   u32 result, slope = SLOPE, scale = rr_ws.scale;
   if (player || !SINGLE || !scale)
      return original(camera, view, root, player);
   SLOPE = (slope << 16) / scale;
   rr_ws.wide = scale;
   result = draw(camera, view, root, player);
   rr_ws.wide = 0;
   SLOPE = slope;
   return result;
}

struct vertex
{
   s16 x, y, z, normal[3];
};

struct mesh
{
   u32 flags, count;
   const u32 *faces;
   const struct vertex *vertices;
};

struct cabin_copy
{
   struct mesh mesh;
   struct vertex vertices[25];
   u32 faces[20 * 3];
};

/* Source material followed by the three vertex numbers. The roof
 * corner in the first triangle differs between driving positions. */
static const unsigned char panels[][4] = {
   { 3,  7,  8, 22 },
   { 7,  8, 21, 20 },
   {12,  8, 20, 22 },
   { 2, 20, 18, 23 },
   { 8, 18, 24, 23 },
   { 9, 18, 17, 24 }
};

static inline void point(struct vertex *v, s32 x, s32 y, s32 z)
{
   v->x = x;
   v->y = y;
   v->z = z;
}

/* The shell is a child of the cockpit under the player's car.
 * The dashboard, arms and wheel use separate meshes. */
const struct mesh *cabin(const struct mesh *mesh, const u32 *node)
{
   const u32 *parent = (const u32 *)node[2];
   const u32 *car;
   struct cabin_copy *copy = (struct cabin_copy *)0x80848000;
   struct vertex *v = copy->vertices;
   const struct vertex *src = mesh->vertices;
   u32 i, sill, vertices;
   s32 side;
   if (mesh->count != (14u << 16) || mesh->flags || !parent ||
         parent[4] || !parent[2])
      return mesh;
   car = (const u32 *)parent[2];
   if (car[4] != 2000)
      return mesh;

   if (src[0].x == 106 && src[0].y == -117)
      side = 1;
   else if (src[0].x == 126 && src[0].y == 100)
      side = -1;
   else
      return mesh;
   sill = side > 0 ? 5 : 6;
   for (i = 0; i < 14; i++)
   {
      u32 face = mesh->faces[3 * i + 2];
      if ((face & 1023) > 57 || ((face >> 10) & 1023) > 57 ||
            ((face >> 20) & 1023) > 57)
         return mesh;
   }
   if (src[sill].x != 11 || src[sill].y != -133 * side ||
         src[15].x != 10 || src[15].y != -121 * side ||
         src[8].y != 109 * side || src[18].y != 112 * side ||
         src[11].y != -143 * side || src[12].y != -200 * side)
      return mesh;

   copy->mesh.flags = mesh->flags;
   copy->mesh.count = mesh->count;
   copy->mesh.faces = mesh->faces;
   copy->mesh.vertices = v;
   vertices = rr_ws.wide < 49152 ? 25 : 20;
   for (i = 0; i < vertices; i++)
   {
      const struct vertex *p = src + (i < 20 ? i : 18);
      point(&v[i], p->x, p->y, p->z);
      v[i].normal[0] = p->normal[0];
      v[i].normal[1] = p->normal[1];
      v[i].normal[2] = p->normal[2];
   }

   /* The original door runs behind the eye, where the GTE clamps
    * perspective division. Cut the sill at X=44, parallel to the car
    * from (131,-122,-25). Double about the eye (12,-51,-44) so it
    * projects to the same point but stays beyond H/2. Mirror Y for
    * left-hand drive. The bottom edge stays below the picture. */
   point(&v[sill], 76, -193 * side, -6);
   point(&v[15], 76, -183 * side, 95);
   if (vertices == 20)
      return &copy->mesh;

   /* The widest views also see the roof rail above the driver and
    * the far end of the dashboard. Run the rail back from the post,
    * then join the two far dash corners to the roof and door. */
   point(&v[12], 76, v[11].y, v[11].z);
   for (i = 0; i < 14 * 3; i++)
      copy->faces[i] = mesh->faces[i];
   copy->mesh.faces = copy->faces;
   point(&v[20], 132, 111 * side, -25);
   point(&v[21], 154, 111 * side, -29);
   point(&v[22], 94, 125 * side, -90);
   point(&v[23], 80, 111 * side, -25);
   point(&v[24], 80, 111 * side, 95);
   for (i = 0; i < sizeof(panels) / sizeof(panels[0]); i++)
   {
      u32 *face = copy->faces + 3 * (14 + i);
      const unsigned char *panel = panels[i];
      u32 a = panel[1], b = panel[2], c = panel[3];
      if (side < 0)
      {
         /* Mirror the winding and join the left-hand drive roof. */
         c = i ? a : 9;
         a = panel[3];
      }
      face[0] = mesh->faces[3 * panel[0]];
      face[1] = mesh->faces[3 * panel[0] + 1];
      face[2] = 3 * a | (3 * b << 10) | (3 * c << 20);
   }
   copy->mesh.count = 20u << 16;
   return &copy->mesh;
}
