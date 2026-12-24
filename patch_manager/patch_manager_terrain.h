#ifndef PATCH_MANAGER_TERRAIN_H
#define PATCH_MANAGER_TERRAIN_H

/* The land PATCH_MANAGER_TERRAIN_PORT draws (patch_manager.h), on the
 * console's memory as the caller gives it. */

#include <stddef.h>
#include <stdint.h>

/* Request words */
enum
{
   PM_TERRAIN_OP = 0,
   PM_TERRAIN_SECTOR,     /* the land's file on the disc */
   PM_TERRAIN_BYTES,
   PM_TERRAIN_STORY,      /* how many of the file's other blocks are in */
   PM_TERRAIN_X,          /* the place seen, in the land's units */
   PM_TERRAIN_HEIGHT,
   PM_TERRAIN_Z,
   PM_TERRAIN_VIEW,       /* the view's matrix: 3x3 of 16 bits */
   PM_TERRAIN_SHIFT,      /* its translation: 3 words */
   PM_TERRAIN_TABLE,      /* the ordering table */
   PM_TERRAIN_TEXTURES,   /* a word a texture: its CLUT, its page */
   PM_TERRAIN_BUFFER,     /* room for the packets in patch memory, and its
                             bytes */
   PM_TERRAIN_ROOM,
   PM_TERRAIN_OWN,        /* the game's own packets, left out */
   PM_TERRAIN_OWN_END,
   PM_TERRAIN_FAR,        /* how far from the view land is drawn */
   PM_TERRAIN_BEND,       /* from where on it bends down */
   PM_TERRAIN_ROUND,      /* and how slowly: ((d - BEND) / ROUND)^2 */
   PM_TERRAIN_SWING,      /* a tile with points that swing, x | z << 16,
                             all ones for none */
   PM_TERRAIN_SWING_AT,   /* their numbers, up to 12 bytes, 255 the end */
   PM_TERRAIN_SWING_X,    /* a point's way up from 20000 is turned to this */
   PM_TERRAIN_SWING_Y,    /* (4.12) */
   PM_TERRAIN_SWING_Z,
   PM_TERRAIN_DRAWN,      /* written back: triangles drawn */
   PM_TERRAIN_LEFT,       /* and the ones there was no room for */
   PM_TERRAIN_WORDS
};

/* What the GTE holds as the request is made */
typedef struct pm_terrain_gte
{
   int32_t ofx, ofy;      /* 16.16 */
   uint32_t h;
   int32_t aspect;        /* the screen's x scaled (Q16) */
   int16_t light[9];
   int16_t colour[9];
   int32_t back[3];
} pm_terrain_gte_t;

typedef struct pm_terrain_mem
{
   uint32_t (*read32)(void *user, uint32_t address);
   void (*write32)(void *user, uint32_t address, uint32_t value);
   /* bytes bytes of memory at address, to write to as they lie. NULL where
    * they are not patch memory's */
   uint8_t *(*lend)(void *user, uint32_t address, uint32_t bytes);
   /* a packet's corner at a place finer than a pixel: x and y in 16.16
    * and its depth. NULL for no use of it */
   void (*corner)(void *user, uint32_t address, uint32_t value,
         int32_t x, int32_t y, int32_t z);
   /* bytes bytes of the disc from sector on into to, nonzero if done */
   int (*disc)(void *user, uint32_t sector, uint32_t bytes, uint8_t *to);
   void *user;
} pm_terrain_mem_t;

/* The ops there are, as 1 << op */
uint32_t pm_terrain_ops(void);

/* The request at address; nonzero if it was done */
int pm_terrain_run(const pm_terrain_mem_t *m, const pm_terrain_gte_t *g,
      uint32_t address);

/* The land kept is let go of (the game goes) */
void pm_terrain_free(void);

#endif
