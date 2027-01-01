#include "addresses.h"

#define WORD(a) (*(volatile unsigned *)(a))
#define HALF(a) (*(volatile unsigned short *)(a))
#define CALL(a) ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))(a))

#define HEIGHT 240u
#define DISPLAY WORD(CMR1_DISPLAY)
#define BUFFER HALF(DISPLAY + 2)
#define TABLE(i) (DISPLAY + (i) * 0x207c + 0xd0)
#define SINGLE_VIEW CMR1_SINGLE_VIEW(DISPLAY, WORD(DISPLAY + 4), \
      WORD(CMR1_VIEWS), WORD(CMR1_PLAYERS))

extern unsigned original(unsigned, unsigned, unsigned, unsigned);
