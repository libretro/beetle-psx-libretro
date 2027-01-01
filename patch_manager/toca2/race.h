/* TOCA 2 - Touring Car Challenge (SLUS-00996). */
#include "view.h"

#define SET_FOV     0x800a1f90
#define VIEW_SITE   0x8004aae0
#define DRAW_VIEW   0x800a312c
#define DRAW_TRACK  0x800a26ac
#define VIEW_MESH   0x8082a000

#define WORD(a) (*(volatile unsigned *)(a))
#define HALF(a) (*(volatile unsigned short *)(a))
#define CALL(a) ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))(a))

#define DISPLAY WORD(0x800d66fc)
#define BUFFER HALF(DISPLAY + 2)
#define SINGLE_VIEW (TOCA2_RACING(WORD(TOCA2_PHASE), WORD(TOCA2_SCREEN)) && \
      DISPLAY && WORD(DISPLAY + 4) == ((240u << 16) | 512) && BUFFER < 2)
#define TABLE(i) (DISPLAY + (i) * 0x207c + 0xd0)

#ifndef __ASSEMBLER__
extern unsigned original(unsigned, unsigned, unsigned, unsigned);

/* The game stops the object and ground passes at half and three
 * quarters of the packet space. Either enhancement can fill it.
 * Each ordering table gets a pool, live until its DMA finishes.
 * A Far draw nested inside a wide view continues in the same pool. */
#define BASE    WORD(0x800c6a00)
#define NEXT    WORD(0x800c6a08)
#define BYTES   WORD(0x800d6708)

static inline unsigned draw(unsigned a, unsigned b, unsigned c, unsigned d)
{
   unsigned base = BASE, next = NEXT, bytes = BYTES;
   unsigned pool = TOCA2_PACKETS + TOCA2_STRIDE * BUFFER;
   unsigned result;
   if (base == pool)
      return original(a, b, c, d);

   BASE = pool;
   NEXT = pool;
   BYTES = TOCA2_STRIDE;
   result = original(a, b, c, d);
   BYTES = bytes;
   NEXT = next;
   BASE = base;
   return result;
}
#endif
