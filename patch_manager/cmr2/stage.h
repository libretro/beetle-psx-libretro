/* Single-player stage drawing. */
#include "addresses.h"

#define WORD(a) (*(volatile unsigned *)(a))
#define HALF(a) (*(volatile unsigned short *)(a))
#define BYTE(a) (*(volatile unsigned char *)(a))
#define CALL(a) ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))(a))

#ifdef CMR2_EU
#define HEIGHT 256u
#define DISPLAY_ADDR 0x800499f0
#define ADD_PRIM 0x80034a48
#define PUT_DRAW_ENV 0x80028968
#define DRAW_OTAG 0x800288f8
#define DRAW_SYNC 0x80028484
#else
#define HEIGHT 240u
#define DISPLAY_ADDR 0x80049a00
#define ADD_PRIM 0x80034a3c
#define PUT_DRAW_ENV 0x8002892c
#define DRAW_OTAG 0x800288bc
#define DRAW_SYNC 0x80028448
#endif

#define DISPLAY WORD(DISPLAY_ADDR)
#define BUFFER HALF(DISPLAY + 2)
#define TABLE(i) (DISPLAY + (i) * 0x207c + 0xd0)

/* All three European revisions share a serial and the same calls.
 * The scene getter's lw v0, offset(v0) identifies the data layout.
 * Never follow an unrecognised load as a pointer. */
static inline unsigned scene_address(void)
{
#ifdef CMR2_EU
   unsigned load = WORD(CMR2_GAME(GET_SCENE) + 4);
   if (load != 0x8c426950 && load != 0x8c4269ac && load != 0x8c426a18)
      return 0;
   return 0x800d0000 | (load & 0xffff);
#elif defined(CMR2_JP)
   return 0x800d6b88;
#else
   return 0x800d6b98;
#endif
}

#define SINGLE_VIEW(scene) ((scene) && BYTE((scene) + 0x37a0) == 1 && \
      WORD(DISPLAY + 4) == ((HEIGHT << 16) | 512))

/* The view and draw-distance hooks call back on the game's stack. */
extern unsigned original(unsigned, unsigned, unsigned, unsigned);
