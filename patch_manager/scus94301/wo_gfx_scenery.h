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

#endif
