#ifndef PATCH_MANAGER_FACES_H
#define PATCH_MANAGER_FACES_H

/* The faces of a model PATCH_MANAGER_FACES_PORT draws (patch_manager.h) on
 * the host, with the GTE's own registers and commands (mednafen/psx/gte.h),
 * so that the GTE is afterwards as the game's code would leave it. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The request's words */
enum
{
   PM_FACES_OP = 0,   /* 1; written back with the top bit set if done */
   PM_FACES_LIST,     /* the faces: four kinds, each its count and them */
   PM_FACES_TABLE,    /* the ordering table */
   PM_FACES_SHIFT,    /* a depth's to its entry in it */
   PM_FACES_AT,       /* where the packets go; written back: their end */
   PM_FACES_FLAGS,
   PM_FACES_UV,       /* s1 of the game's: added to the texture's places */
   PM_FACES_TINT,     /* s2: the command and colour, or how much of the far
                       * colour (bits 0..15) */
   PM_FACES_PAGE,     /* s3 */
   PM_FACES_CLUT,     /* s4 */
   PM_FACES_BASE,     /* s5: what the corners' offsets are from */
   PM_FACES_TURNED,   /* s6: nonzero where the other side is the front */
   PM_FACES_ALL,      /* s7: written back with the triangles there were */
   PM_FACES_SHOWN,    /* s8: and with the ones drawn */
   PM_FACES_WORDS
};

typedef struct pm_faces_mem
{
   /* the bytes of memory from address on, to read and write as they lie,
    * NULL where they are not all RAM's or patch memory's */
   uint8_t *(*lend)(void *user, uint32_t address, uint32_t bytes);
   /* the word at address is about to be written through a loan */
   void (*write)(void *user, uint32_t address);
   void *user;
} pm_faces_mem_t;

/* The request at address; nonzero if it was done. Nothing is written and
 * the GTE is as it was where it was not */
int pm_faces_run(const pm_faces_mem_t *m, uint32_t address);

#ifdef __cplusplus
}
#endif

#endif
