/* The harnesses link PGXP without libretro.c, which owns patch memory:
 * none here unless a check maps it (transport.c). */
#include <boolean.h>
#include "../../patch_manager/patch_manager.h"
#include "../../mednafen/psx/psx_mem.h"

uint32_t patch_manager_widescreen_scale;
float patch_manager_widescreen_aspect;
const uint32_t *patch_manager_widescreen_word;

MultiAccessSizeMem *PatchMem = NULL;

/* Standalone GTE tests use the default non-HDR fog setting. */
int psx_pgxp_fog;

MultiAccessSizeMem *MainRAM = NULL;
MultiAccessSizeMem *ScratchRAM = NULL;

/* What a check wants done for a marked projection (gte_projection.c) */
void (*stub_project_terrain)(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc);

void patch_manager_project_terrain(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc)
{
   if (stub_project_terrain)
      stub_project_terrain(ram, instr, vx, rotation, acc);
}

int patch_manager_near_front(const uint8_t *ram, const uint32_t *dr,
      const uint32_t *cr)
{
   (void)ram; (void)dr; (void)cr;
   return 0;
}

int patch_manager_take_winding(uint8_t *ram)
{
   (void)ram;
   return 0;
}

int test_far_draw;

int patch_manager_project_far(void)
{
   return test_far_draw;
}
