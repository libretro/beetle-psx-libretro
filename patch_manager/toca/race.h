/* TOCA Championship Racing, USA (SLUS-00611). */
#define DRAW      0x80036d4c
#define VIEW      0x8007877c
#define TRACK     0x80078220
#define FLIP      0x8007b6ec
#define PUTDISP   0x80085d94

#define WORD(a) (*(volatile unsigned *)(a))
#define HALF(a) (*(volatile unsigned short *)(a))
#define BYTE(a) (*(volatile unsigned char *)(a))
#define CALL(a) ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))(a))
#define JAL(a) (0x0c000000u | (((a) & 0x0fffffffu) >> 2))

#define DISPLAY   WORD(0x800a62d0)
#define BUFFER    HALF(DISPLAY + 2)
#define TABLE(i)  (DISPLAY + (i) * 0x207c + 0xd0)
#define RACE      WORD(0x80011b50)
#define SINGLE    (WORD(0x800a626c) == 1 && RACE && WORD(RACE + 0x60) == 1 && \
                   DISPLAY && WORD(DISPLAY + 4) == 0x00f00140 && BUFFER < 2)

#define TOCA_FLIP_OFFSET 40

#ifndef __ASSEMBLER__
extern unsigned original(unsigned, unsigned, unsigned, unsigned);

/* The track checks the packet cursor against fractions of its pool.
 * Keep the two tables disjoint through DMA. A nested track pass must
 * continue after the sky, not start over at the beginning. */
#define BASE   WORD(0x8009a038)
#define NEXT   WORD(0x8009a040)
#define BYTES  WORD(0x800a62dc)
#include "packet.h"
#define CACHED(a) (0x80000000u | (a))

static inline unsigned draw(unsigned a, unsigned b, unsigned c, unsigned d)
{
   unsigned base = BASE, next = NEXT, bytes = BYTES;
   unsigned pool = CACHED(TOCA_PACKET(BUFFER));
   unsigned result;
   if (base == pool)
      return original(a, b, c, d);
   BASE = NEXT = pool;
   BYTES = TOCA_PACKET_BYTES;
   result = original(a, b, c, d);
   BYTES = bytes;
   NEXT = next;
   BASE = base;
   return result;
}
#endif
