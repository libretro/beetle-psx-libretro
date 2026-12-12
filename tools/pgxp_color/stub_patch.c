/* The harnesses link PGXP without libretro.c, which owns patch memory:
 * none here unless a check maps it (transport.c). */
#include <boolean.h>
#include "../../mednafen/psx/psx_mem.h"

MultiAccessSizeMem *PatchMem = NULL;

/* Standalone GTE tests use the default non-HDR fog setting. */
int psx_pgxp_fog;
