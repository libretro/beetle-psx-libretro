#ifndef PATCH_MANAGER_CHAIN_H
#define PATCH_MANAGER_CHAIN_H

/* The linked-list work PATCH_MANAGER_CHAIN_PORT does (patch_manager.h) on
 * the host. A list is the GPU's: each node's first word has the node's
 * length in words in its top byte and the next node's 24-bit address
 * below it, 0xFFFFFF ending the list. Addresses are the console's, of
 * which only the low 24 bits are looked at; memory is reached through
 * the caller's two functions, or where it lies if the caller lends it.
 * Each op reads its request at req and writes
 * its results after it (the word offsets in patch_manager.h). */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pm_chain_mem
{
   /* the word at the 24-bit address a (a multiple of 4) */
   uint32_t (*read32)(void *user, uint32_t a);
   void     (*write32)(void *user, uint32_t a, uint32_t v);
   void     *user;
   /* the console's RAM lent for reading, little endian: the addresses
    * below ram_end lie at address & ram_mask in it. NULL: none is */
   const uint8_t *ram;
   uint32_t ram_end;
   uint32_t ram_mask;
   /* patch memory lent for both, the same way: the patch_bytes bytes from
    * patch_base on. NULL: none is */
   uint8_t *patch;
   uint32_t patch_base;
   uint32_t patch_bytes;
} pm_chain_mem_t;

/* The ops there are, as 1 << op */
uint32_t pm_chain_ops(void);

/* The op the request at req asks for; 0 where there is no such op */
uint32_t pm_chain_run(const pm_chain_mem_t *m, uint32_t req);

#ifdef __cplusplus
}
#endif

#endif
