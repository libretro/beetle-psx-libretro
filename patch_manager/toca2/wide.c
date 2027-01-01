#include "race.h"

#define RRA_WS_FRAME DISPLAY
#define RRA_WS_FRAME_INDEX(frame) BUFFER
#define RRA_WS_WIDTH 512
#define RRA_WS_HEIGHT 240
#define RRA_WS_LISTS {0, 0, 1, 1, {0}}
#define RRA_CLEAROTAG 0x800c6a78
#include "../rr/rr_ws.c"

#define SLOPE WORD(0x800d6728)
#define HUD_BYTES 0x4000u

/* The first bucket already contains the instruments. Copy it before
 * the game adds the draw environment. Publish only a complete list. */
static void hud(u32 index)
{
   u32 *place = (u32 *)TABLE(index);
   u32 *start = (u32 *)(0x80850000 + HUD_BYTES * index);
   u32 *out = start, *last = 0, next = *place & RR_WS_ADDRESS;
   s32 page = -1;
   u32 count, panel = 0;
   s32 timing_right = 0;
   for (count = 0; count < 1024; count++)
   {
      const u32 *node;
      u32 words, n, room, full;
      s32 anchor = 256;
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
      next = *node & RR_WS_ADDRESS;
      if (words >= (0x200000u - ((u32)node & RR_WS_ADDRESS)) / 4)
         return;
      if (!words)
         continue;
      /* Keep the pause tint and the introduction's letterbox bars
       * full width. Center the captions and menus that follow. */
      full = words == 5 && (node[1] >> 26) == 10 &&
            !(u16)node[2] && node[3] == node[2] + 512 &&
            !(u16)node[4] && node[5] == node[4] + 512;
      panel |= full;
      if (!panel && words > 1 && node[1] >> 24 >= 0x20 && node[1] >> 24 < 0x80)
      {
         s32 x = (s16)node[2];
         s32 y = (s16)(node[2] >> 16);
         /* The timing strips precede the two rows of small type.
          * Keep even a long surname on its strip, past the point
          * where the timer at the top would be centered. */
         if (words == 5 && node[1] == 0x2a787878 && x < 144 && y >= 180)
         {
            s32 right = (s16)node[3];
            if (right > timing_right)
               timing_right = right;
         }
         if (x >= 352)
            anchor = 512;
         else if (x < 144 || (y >= 180 && x < timing_right &&
                  words == 4 && node[1] >> 24 == 0x64 && node[4] >> 16 == 6))
            anchor = 0;
      }
      room = HUD_BYTES / 4 - (out - start);
      n = rr_ws_copy(out, room, node, words, &page, full, anchor);
      if (!n)
         return;
      if (last)
         *last |= (u32)out & RR_WS_ADDRESS;
      last = out;
      out += n;
   }
}

u32 wrap(u32 camera, u32 root, u32 player, u32 unused)
{
   u32 result, slope = SLOPE, scale = rr_ws.scale;
   if (player || !SINGLE_VIEW || !scale)
      return original(camera, root, player, unused);

   hud(BUFFER);
   SLOPE = (slope << 16) / scale;
   rr_ws.wide = scale;
   result = draw(camera, root, player, unused);
   rr_ws.wide = 0;
   SLOPE = slope;
   return result;
}

struct vertex {
   s16 x, y, z, normal[3];
};

struct mesh {
   u32 count;
   const u32 *faces;
   struct vertex *vertices;
   u32 flags;
};

/* The shoulder ends of the sleeves and the rear of the net can pass
 * behind the eye. Move the GTE divide limit closer by scaling a private
 * copy about the eye. The caller scales the translation to match. */
__attribute__((section(".net")))
u32 cockpit_mesh(const struct mesh *mesh, const u32 *node)
{
   static const unsigned char edge[][2] = {
      {7, 9}, {6, 8}, {3, 4}, {22, 5}, {11, 13},
      {10, 12}, {15, 17}, {14, 16}, {19, 21}, {18, 20}
   };
   struct mesh *copy = (struct mesh *)VIEW_MESH;
   struct vertex *v = (struct vertex *)(copy + 1);
   u32 i, faces, vertices, id = node[5];
   s32 scale;
   const u32 *parent = (const u32 *)node[3];
   s32 top, bottom, height;

   if (id == 0x263)
   {
      scale = 3;
      faces = 22;
      vertices = 42;
   }
   else
   {
      /* Follow the elbow and hand on the same side to the steering
       * wheel. Leave the gloves and forearms at their original depth. */
      if ((id & ~1u) != 0x66 || !parent || parent[5] != 0x68 + (id & 1))
         return 0;
      parent = (const u32 *)parent[3];
      if (!parent || parent[5] != 0x6c + (id & 1))
         return 0;
      parent = (const u32 *)parent[3];
      if (!parent || parent[5] != 0x259)
         return 0;
      parent = (const u32 *)parent[3];
      /* A doubled sleeve clears the edge through 16:9. Wider views
       * need the extra reach. Keep the smaller factor where possible
       * to limit the span of triangles leaving the screen. */
      scale = rr_ws.wide < 49152 ? 3 : 2;
      faces = 15;
      vertices = 11;
   }
   if (!parent || (u32)parent != WORD(0x800d7004) || mesh->count != (faces << 16))
      return 0;

   /* Each face stores three ten-bit word offsets. */
   for (i = 0; i < faces; i++)
   {
      u32 face = mesh->faces[3 * i + 2], last = 3 * (vertices - 1);
      if ((face & 1023) > last || ((face >> 10) & 1023) > last ||
            ((face >> 20) & 1023) > last)
         return 0;
   }
   for (i = 0; i < vertices; i++)
   {
      const struct vertex *p = mesh->vertices + i;
      if ((u32)p->x + 128 >= 256 || (u32)p->y + 128 >= 256 ||
            (u32)p->z + 128 >= 256)
         return 0;
      v[i].x = scale * p->x;
      v[i].y = scale * p->y;
      v[i].z = scale * p->z;
      v[i].normal[0] = p->normal[0];
      v[i].normal[1] = p->normal[1];
      v[i].normal[2] = p->normal[2];
   }
   copy->count = mesh->count;
   copy->faces = mesh->faces;
   copy->flags = mesh->flags;
   copy->vertices = v;
   if (id != 0x263)
      return scale;

   /* Move only the front post back 11/3 model units. Keep the roof
    * mount fixed and let the straps follow the post past the mirror. */
   for (i = 36; i < 40; i++)
      v[i].x -= 11;

   /* The last full post is a quad. Run the bands from its center
    * line, one band wide at the sill and four widths between bands.
    * Leave a width and a half for the roof attachment. */
   top = (v[36].x + v[37].x) / 2;
   bottom = (v[38].x + v[39].x) / 2;
   height = v[36].y - v[38].y;
   if (height <= 0)
      return 0;
   for (i = 0; i < sizeof(edge) / sizeof(edge[0]); i++)
   {
      struct vertex *front = v + edge[i][0], *rear = v + edge[i][1];
      s32 offset = 3 + (i / 2) * 10 + (i & 1) * 2;
      front->x = top + (bottom - top) * offset / 45;
      front->z = v[36].z + (v[38].z - v[36].z) * offset / 45;
      front->y = v[36].y - height * offset / 45;
      rear->y = front->y;
      rear->z = front->z;
   }
   return scale;
}
