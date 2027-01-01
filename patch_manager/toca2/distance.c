#include "race.h"

#define LIMIT   WORD(0x8080c000)
#define ACTIVE  WORD(TOCA2_TRACK_ACTIVE)
#define TRACK   WORD(TOCA2_TRACK_PORT)
#define FAR     WORD(0x800d674c)
#define FADE    WORD(0x800d6748)

/* The sector test packs camera-relative coordinates into signed
 * halfwords after shifting by 11. Test at half scale for twice the
 * reach, rejecting centers outside the new range before they wrap. */
__attribute__((section(".track")))
unsigned sector_visible(int x, int y, int z, int radius)
{
   if (ACTIVE)
   {
      if ((unsigned)x + (1u << 27) >= (1u << 28) ||
          (unsigned)y + (1u << 27) >= (1u << 28) ||
          (unsigned)z + (1u << 27) >= (1u << 28))
         return 0;
      x >>= 1;
      y >>= 1;
      z >>= 1;
      radius >>= 1;
   }
   return CALL(0x800c6d10)(x, y, z, radius);
}

/* Triangle sorting uses four times FAR in a 16-bit register. Keep
 * the final bucket clear. The GTE compresses distant sorting depths
 * during this draw only, after projecting at their real distance. */
unsigned wrap(unsigned root, unsigned camera, unsigned view, unsigned player)
{
   unsigned far = FAR, fade = FADE, limit = LIMIT;
   unsigned result;
   if (player || !SINGLE_VIEW || !far || far >= limit)
      return original(root, camera, view, player);

   /* Change all five list references together, only at a boundary
    * between track draws. A foreign instruction leaves the draw stock. */
   TRACK = 1;
   if (!ACTIVE)
      return original(root, camera, view, player);
   FAR = limit;
   FADE = limit + 0x100;
   result = draw(root, camera, view, player);
   TRACK = 0;
   FADE = fade;
   FAR = far;
   return result;
}
