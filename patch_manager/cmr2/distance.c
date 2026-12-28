#include "stage.h"

#define FAR     WORD(DISPLAY_ADDR + 0x348)
#define FADE    WORD(DISPLAY_ADDR + 0x344)
#define SECTORS WORD(DISPLAY_ADDR + 0x4ac)
#define LIMIT   WORD(0x8080c000)

/* Objects stop halfway through the remaining packet space, ground
 * three quarters of the way through what is then left. Give the stage
 * draw its own space in each buffer. The ordering table still belongs
 * to the game and the packets remain live for its DMA. */
#define BASE    WORD(0x80010000)
#define NEXT    WORD(0x80010008)
#define BYTES   WORD(DISPLAY_ADDR + 0x0c)
#define PACKETS 0x80860000u
#define STRIDE  0x60000u

/* The sector walk fills one list of 32 halfwords, shared by the
 * objects and the ground. Both passes also reject faces beyond FAR.
 * The ordering table uses SZ >> 6, and SZ is four times FAR, limited
 * to 16 bits. Leave room for the last faces and keep their colours
 * out of the fog table beyond the game's original fade. */
unsigned wrap_distance(unsigned root, unsigned camera,
      unsigned view, unsigned player)
{
   unsigned far = FAR, fade = FADE, sectors = SECTORS;
   unsigned base = BASE, next = NEXT, bytes = BYTES;
   unsigned result;
   unsigned limit = LIMIT;
   unsigned scene = scene_address();
   if (player || !SINGLE_VIEW(scene) || BUFFER > 1 || !far || far >= limit)
      return original(root, camera, view, player);

   FAR = limit;
   FADE = limit + 0x100;
   SECTORS = CMR2_SECTOR_CAPACITY;
   BASE = PACKETS + STRIDE * BUFFER;
   NEXT = BASE;
   BYTES = STRIDE;
   WORD(CMR2_PROJECT_FAR) = 1;
   result = original(root, camera, view, player);
   WORD(CMR2_PROJECT_FAR) = 0;
   BYTES = bytes;
   NEXT = next;
   BASE = base;
   SECTORS = sectors;
   FADE = fade;
   FAR = far;
   return result;
}
