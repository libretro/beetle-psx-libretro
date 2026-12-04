#ifndef RHI_RESOLUTION_H
#define RHI_RESOLUTION_H

#include <string.h>
#include <retro_inline.h>

#include "libretro.h"
#include "libretro_options.h"

#define PSX_MAX_RESOLUTION_SCALE 16

static const char *const psx_resolution_value[PSX_MAX_RESOLUTION_SCALE + 1] = {
   NULL, "1x(native)", "2x", "3x", "4x", "5x", "6x", "7x", "8x",
   "9x", "10x", "11x", "12x", "13x", "14x", "15x", "16x"
};

static INLINE unsigned psx_requested_resolution(retro_environment_t environ_cb)
{
   struct retro_variable var = { BEETLE_OPT(internal_resolution), NULL };
   unsigned scale;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      for (scale = 1; scale <= PSX_MAX_RESOLUTION_SCALE; scale++)
         if (strcmp(var.value, psx_resolution_value[scale]) == 0)
            return scale;
   /* The canonical native value, its old "1x" alias, and invalid
    * frontend values all select native resolution. */
   return 1;
}

static INLINE unsigned psx_software_resolution_shift(unsigned scale)
{
   unsigned shift = 0;
   while (scale > 1)
   {
      scale >>= 1;
      shift++;
   }
   return shift;
}

#endif
