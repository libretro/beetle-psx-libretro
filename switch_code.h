#ifndef BEETLE_PSX_SWITCH_CODE_H
#define BEETLE_PSX_SWITCH_CODE_H

#include <stddef.h>
#include <stdint.h>

#include <retro_common_api.h>

/* Memory for the dynarec's code on the Switch and the Switch 2, where none is
 * both written and run. SWITCH_HOST_TEST is this on Linux, on a system of the
 * tests' own (tools/lightrec/switch). */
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

RETRO_END_DECLS

#endif
#endif
