#ifndef PATCH_MANAGER_FACES_H
#define PATCH_MANAGER_FACES_H

/* The faces of a model PATCH_MANAGER_FACES_PORT draws (patch_manager.h) on
 * the host, with the GTE's own registers and commands (mednafen/psx/gte.h),
 * so that the GTE is afterwards as the game's code would leave it. */

#include <stdint.h>
#include "../mednafen/psx/gte.h"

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
   /* Both NULL, or what follows a value from the GTE to memory: a corner's
    * place on the screen is read from a register, as its corner'th */
   void (*moved)(void *user, unsigned corner, unsigned reg, uint32_t value);
   /* and a word of a packet is written: a corner's place (0 to 3), a
    * register's (PM_FACES_REG and up), or anything else's */
   void (*stored)(void *user, unsigned from, uint32_t address,
         uint32_t value);
   /* NULL, or for where what follows needs no more of a corner than where it
    * is, so that one that faces share is placed once: a corner is as moved()
    * as its nth corner and then, where address is not 0, stored() there. It
    * is the count'th the GTE would have placed in this call (from 0) */
   void (*corner)(void *user, unsigned nth, uint32_t address,
         const gte_place_t *place, uint32_t count);
   /* and so many were placed past the GTE */
   void (*counted)(void *user, uint32_t corners);
   /* or nonzero: each corner goes through the GTE, for what follows that */
   int whole;
   void *user;
} pm_faces_mem_t;

#define PM_FACES_REG  16u
#define PM_FACES_NONE 0xFFu

/* The request at address; nonzero if it was done. Nothing is written and
 * the GTE is as it was where it was not */
int pm_faces_run(const pm_faces_mem_t *m, uint32_t address);

#ifdef __cplusplus
}
#endif

#endif
