/* Graphics Enhancements' far scenery: the parts that are plain C, which
 * tools/patch_manager/wo_gfx_test.c runs on the host. wo_gfx.c includes
 * it with its own u32 and s32. */
#ifndef WO_GFX_SCENERY_H
#define WO_GFX_SCENERY_H

/* the objects the game's scenery loop draws in a picture, by address */
#define WO_GFX_DRAWN_N  256
/* how many times the game's reach */
#define WO_GFX_REACH    3

/* The objects the game's scenery loop drew in the picture being made, by
 * address: open addressing in WO_GFX_DRAWN_N words, 0 empty. The scenery
 * pass draws every object within reach but these, so that what the game
 * leaves out is drawn and nothing is drawn twice */
static u32 wo_gfx_drawn_at(u32 obj)
{
   return ((obj >> 2) ^ (obj >> 10)) & (WO_GFX_DRAWN_N - 1);
}

static void wo_gfx_drawn_put(u32 *drawn, u32 obj)
{
   u32 i = wo_gfx_drawn_at(obj), n;
   for (n = 0; n < WO_GFX_DRAWN_N; n++, i = (i + 1) & (WO_GFX_DRAWN_N - 1))
      if (!drawn[i] || drawn[i] == obj)
      {
         drawn[i] = obj;
         return;
      }
}

static u32 wo_gfx_drawn_has(const u32 *drawn, u32 obj)
{
   u32 i = wo_gfx_drawn_at(obj), n;
   for (n = 0; n < WO_GFX_DRAWN_N; n++, i = (i + 1) & (WO_GFX_DRAWN_N - 1))
   {
      if (drawn[i] == obj)
         return 1;
      if (!drawn[i])
         return 0;
   }
   return 0;
}

/* Whether what lies at x, y, z from the camera, r around it, is within
 * WO_GFX_REACH times the game's far distance (some 41,000 units): the
 * same reach the track is drawn to, by distance alone (units of 64, so
 * that the square fits 32 bits) */
static u32 wo_gfx_reach_in(s32 x, s32 y, s32 z, s32 r)
{
   const s32 reach = ((41000 * WO_GFX_REACH) >> 6) + (r >> 6);
   x >>= 6;
   y >>= 6;
   z >>= 6;
   if (x < -reach || x > reach || y < -reach || y > reach
         || z < -reach || z > reach)
      return 0;
   return (u32)(x * x + y * y + z * z) <= (u32)(reach * reach);
}

/* Whether an object at x, y, z from the camera is hidden from it: the
 * camera's section's list of what is seen from it does not name it
 * (listed 0), and it lies within reach2, the square of the distance (in
 * units of 64) to the farthest object that list names. The game judged
 * it hidden; past that reach the list says nothing of it */
static u32 wo_gfx_obj_hidden(u32 listed, s32 x, s32 y, s32 z, u32 reach2)
{
   x >>= 6;
   y >>= 6;
   z >>= 6;
   if (listed || x < -32767 || x > 32767 || y < -32767 || y > 32767
         || z < -32767 || z > 32767)
      return 0;
   return (u32)(x * x) + (u32)(y * y) + (u32)(z * z) <= reach2;
}

/* The far track's ring with 8 MiB, and the finest band's (primitives of
 * ten words). A picture takes a third of the far ring at most and a
 * quarter of the other. The far ring holds the middle band too: on the
 * six circuits a picture's far band took some 4,000 primitives at most
 * and its middle band some 1,300, the finest band some 500. What does not
 * fit is left out, and with less room the far track lost faces from one
 * picture to the next */
#define WO_GFX_BIG_RING_N     8192
#define WO_GFX_BIG_FAR_RING_N 24576

/* the sprites of an object whose sizes are scaled with it, at most */
#define WO_GFX_SPRITES  128

/* The bytes of each of the game's primitive types, its header of two
 * halfwords (type, flags) included: flat, textured, Gouraud, Gouraud
 * textured triangles and quads (1 to 8), sprites standing on or hanging
 * from their place (10, 11: place, width, height, texture, colour),
 * splines (20); 0 for a type it has not */
static const unsigned char wo_gfx_prim_bytes[21] = {
   0, 16, 28, 16, 32, 24, 36, 28, 44, 0, 16, 16,
   0, 0, 0, 0, 0, 0, 0, 0, 56
};

/* An object drawn at 1 >> shift of its scale (its place and corners so
 * scaled) has its sprites' sizes so scaled too: the drawer sizes a sprite
 * by its depth, so at a quarter of the depth it would be four times too
 * big, and replaced by one of the right size as it comes nearer. The n
 * primitives from prim; size keeps what each sprite had, and restore puts
 * it back. A type it does not know ends the walk. */
static void wo_gfx_sprite_sizes(unsigned char *prim, s32 n, u32 *size,
      u32 shift, u32 restore)
{
   u32 k = 0;
   for (; n > 0 && k < WO_GFX_SPRITES; n--)
   {
      u32 type = prim[0] | ((u32)prim[1] << 8);
      if (type > 20 || !wo_gfx_prim_bytes[type])
         break;
      if (type == 10 || type == 11)
      {
         unsigned short *wh = (unsigned short *)(prim + 6);
         if (restore)
         {
            wh[0] = (unsigned short)size[k];
            wh[1] = (unsigned short)(size[k] >> 16);
         }
         else
         {
            size[k] = wh[0] | ((u32)wh[1] << 16);
            wh[0] = (unsigned short)((short)wh[0] >> shift);
            wh[1] = (unsigned short)((short)wh[1] >> shift);
         }
         k++;
      }
      prim += wo_gfx_prim_bytes[type];
   }
}

#endif
