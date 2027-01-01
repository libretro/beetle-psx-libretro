#include "race.h"

#define LIMIT  WORD(0x8080c000)
#define ACTIVE WORD(0x8080c004)
#define FAR    WORD(0x8009a198)
#define FADE   WORD(0x8009a194)
#define SET_TABLE CALL(0x8009a1c4)

/* The game derives both the ordering-table shift and the fade lookup
 * shift from these two distances. Recompute them together and restore
 * the original range for the rest of the view. */
unsigned wrap(unsigned camera, unsigned view, unsigned c, unsigned d)
{
   unsigned far = FAR, fade = FADE, limit = LIMIT;
   unsigned result, table, bits;
   if (!SINGLE || view != 0x800dd128 || !far || far >= limit)
      return original(camera, view, c, d);

   table = WORD(view + 0x60 + 4 * BUFFER);
   bits = WORD(view + 0x68);
   FAR = limit;
   FADE = limit;
   SET_TABLE(table, bits, 0, 0);
   ACTIVE = 1;
   result = draw(camera, view, c, d);
   ACTIVE = 0;
   FAR = far;
   FADE = fade;
   SET_TABLE(table, bits, 0, 0);
   return result;
}
