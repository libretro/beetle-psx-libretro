/* Widescreen (../rr/rr_ws.c, Ridge Racer's code) for Wipeout (USA): the
 * addresses it needs, included first by it. */
#ifndef WO_WS_H
#define WO_WS_H

/* libgpu's ClearOTag; the race loop's call of it (0x8003A6F0) is the
 * code's clear entry, every other call of it its other clear's */
#define RRA_CLEAROTAG        0x80068090
/* the frames: the ordering tables of the two buffers (their addresses
 * at 0x8007E4DC); the one sent is the one the game has just drawn, not
 * always the one its index (0x8007E624) says by then */
#define RRA_WS_FRAME_AT(i)   (((volatile u32 *)0x8007e4dc)[i])
#define RRA_WS_FRAME         RRA_WS_FRAME_AT(0)
/* the screen, for the 4:3 pictures' sides */
#define RRA_WS_WIDTH         320
#define RRA_WS_HEIGHT        240
/* the race's list: sent from the table's last place, 8,192 places, the
 * HUD in the first (the front), drawn last */
#define RRA_WS_LISTS         {0x7ffcu, 0u, 0x2000u, 1u, {0u, 0u, 0u}}
#define RRA_WS_HUD_WIPEOUT   1
/* the quarter the view from inside the ship faces, asked by the track's
 * drawing (0x8001F7B0); the sections are 0x9C bytes, their lists of the
 * sections seen from +36, their counts from +96 */
#define RRA_WS_FACING        0x800202a0

/* LoadImage, for the whole-screen pictures loaded straight into VRAM
 * (the venue's while a race loads) */
#define RRA_WS_PICTURE       0x80067e78
#endif
