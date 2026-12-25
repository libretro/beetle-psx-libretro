#ifndef BEETLE_PSX_SWITCH_CODE_H
#define BEETLE_PSX_SWITCH_CODE_H

#include <stddef.h>
#include <stdint.h>

#include <boolean.h>
#include <retro_common_api.h>

/* Memory for the dynarec on the Switch and the Switch 2: for its code, where
 * none is both written and run, and the PlayStation's at the distances it has
 * there. SWITCH_HOST_TEST is this on Linux, on a system of the tests' own
 * (tools/lightrec/switch). */
#if defined(__SWITCH__) || defined(SWITCH_HOST_TEST)
#define HAVE_SWITCH_CODE

RETRO_BEGIN_DECLS

/* One buffer: where it runs, or NULL if the system has none to give. */
void     *switch_code_make(size_t size);
void      switch_code_free(void);
/* It is written this much further on */
intptr_t  switch_code_write_offset(void);
/* ... and what was written there is run only once it was published, at the
 * address it runs at. From any thread. */
void      switch_code_publish(void *address, uint32_t size);

/* A block of memory, zeros at first, to be mapped in parts: any number of
 * them, the same part more than once too. */
typedef struct
{
   size_t   at;        /* from the address of the map */
   size_t   offset;    /* into the block */
   size_t   size;
} switch_map_part_t;

#define SWITCH_MAP_PAGE  0x1000
#define SWITCH_MAP_PARTS 8

/* Where the map of one block of 'size' bytes with these parts is, or NULL if
 * the system does not do that. 'space' is how much room the map takes. All
 * sizes and places are in whole pages. */
void     *switch_map_make(size_t size, size_t space,
      const switch_map_part_t *parts, unsigned count);
void      switch_map_free(void);

RETRO_END_DECLS

#endif
#endif
