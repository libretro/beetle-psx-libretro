#ifndef __MDFN_MEMPATCHER_DRIVER_H
#define __MDFN_MEMPATCHER_DRIVER_H

#include <stdint.h>
#include <stddef.h>
#include <boolean.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A libretro cheat slot can contribute multiple patches and block markers,
 * in owner_index's order. Conditions hold the
 * comma-separated comparisons for the next write or block guard. */
#define MDFN_MEMPATCH_CONDITIONS_LEN 256

typedef struct MemoryPatch
{
   char     conditions[MDFN_MEMPATCH_CONDITIONS_LEN];
   uint32_t addr;
   uint32_t val;
   uint32_t compare;
   uint32_t mltpl_count;
   uint32_t mltpl_addr_inc;
   uint32_t mltpl_val_inc;
   uint32_t copy_src_addr;
   uint32_t copy_src_addr_inc;
   unsigned length;
   bool     status; /* (in)active */
   bool     restore; /* restore a matching replacement on removal */
   unsigned owner_index; /* libretro cheat slot */
   char     type; /* 'R' replace, 'S' substitute(GG), 'C' substitute+compare,
                   * 'T' copy/transfer, 'A' add, 'M' match and replace,
                   * 'B' block guard, 'E' end block */
} MemoryPatch;

/* Clear a decoded command and reset its repeat count to one. */
void MemoryPatch_Init(MemoryPatch *p);

/* Install the complete decoded slot. On failure the previous slot remains
 * installed. A zero count removes the slot. */
bool MDFNI_SetCheats(unsigned owner_index, const MemoryPatch *patches, size_t count);

#ifdef __cplusplus
}
#endif

#endif
