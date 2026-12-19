/* Ridge Racer Revolution (Japan), SLPS-00150: the game's addresses the Ridge Racer Revolution patches
 * use. Plain numbers: the C code, the assembly and the linker scripts
 * all include it (build.sh) */
#ifndef RRR_RRR_SLPS00150_H
#define RRR_RRR_SLPS00150_H

/* Code the patches call */
#define RRA_VSYNC                0x80063b3c
#define RRA_PADREAD              0x80040160
#define RRA_CDTICK               0x8003ce58
#define RRA_MUSICTICK            0x80024de4
#define RRA_TIMETICK             0x8003d8a4
#define RRA_STREAM               0x80031bf4
#define RRA_ROTATEY              0x80052748
#define RRA_ROTATEZ              0x800526d8
#define RRA_SINE                 0x8005e538
#define RRA_CLEAROTAG            0x80057914
#define RRA_PUTDRAWENV           0x80057a64
#define RRA_DRAWOTAG             0x800579f4
#define RRA_DRAWSYNC             0x800574e4
#define RRA_PUTDISPENV           0x80057bbc
#define RRA_SETROTMATRIX         0x8005c668
#define RRA_APPLYMATRIXLV        0x8005ccd4
#define RRA_GALAXIANDRAW         0x800273c0
#define RRA_CELLSMAKE            0x80042f5c
#define RRA_CELLZONE             0x8002dd40
#define RRA_COURSEDRAW           0x80052d1c

/* The mode handlers FPS Unlock runs a tick at a time */
#define RRA_RACEHANDLER          0x80023298
#define RRA_DEMOHANDLER          0x80052458
#define RRA_REPLAYHANDLER        0x80026eb4
#define RRA_ENDINGHANDLER        0x80030e7c

/* The handlers' calls that draw, which FPS Unlock takes down and makes again (rr_calls of rrr_fps.c) */
#define RRA_CALL_VIEW            0x80052828
#define RRA_CALL_CAR             0x8001b64c
#define RRA_CALL_CAR_LIT         0x8003b2a4
#define RRA_CALL_GAUGES          0x80013918
#define RRA_CALL_FADE            0x80019164
#define RRA_CALL_TIME_UP         0x8002ec64
#define RRA_CALL_COURSE          0x80043210
#define RRA_CALL_ROADSIDE        0x800210cc
#define RRA_CALL_CARS            0x8001f348
#define RRA_CALL_MIRROR          0x8004a034
#define RRA_CALL_FLYER_B         0x800343b0
#define RRA_CALL_FLYER_C         0x80034d88
#define RRA_CALL_FLYER_A         0x80035328
#define RRA_CALL_TICKER          0x8003a33c
#define RRA_CALL_WINDOW          0x8002df4c
#define RRA_CALL_LOGO            0x80047578
#define RRA_CALL_REPLAY_CARS     0x8001f3e8
#define RRA_CALL_REPLAY_TEXT     0x80048190
#define RRA_CALL_CREDITS         0x80030bb0
#define RRA_CALL_CREDITS_CARS    0x8001f430
#define RRA_CALL_BOARD           0x8002fd74
#define RRA_CALL_BANNER          0x8002eb24

/* Variables and tables the patches read or write */
#define RRA_VCOUNT               0x80076be4
#define RRA_VSYNC_V              0x80076c28
#define RRA_VSYNC_H              0x80076c24
#define RRA_FRAME_WAIT           0x80194e2c
#define RRA_FRAME_BUF            0x801950e0
#define RRA_FRAME0               0x80195b68
#define RRA_GAME_MODE            0x801dd234
#define RRA_RACE_PAUSED          0x801dd9b0
#define RRA_RACE_STATE           0x801de4d0
#define RRA_TRACK_MIRROR         0x801dcb3c
#define RRA_VIEW                 0x801de4d8
#define RRA_CAM_YAW              0x801de4ec
#define RRA_PLAYER_RANK          0x8007c684
#define RRA_PLAYER               0x8007c5b4
#define RRA_CARS                 0x801f9c90
#define RRA_FLYER_B              0x801dd32c
#define RRA_FLYER_C              0x801dd2f4
#define RRA_FLYER_A              0x801de1a0
#define RRA_BOARD_SLIDE          0x800775f8
#define RRA_BOARD_DROP           0x800775fc
#define RRA_GAL_COUNT            0x80195150
#define RRA_GAL_BUFFER           0x801dd91c
#define RRA_GAL_STATE            0x801de48c
#define RRA_GAL_TICK             0x8019527c
#define RRA_GAL_FRAMES           0x801dcb9c
#define RRA_GAL_STARS            0x801dcc34
#define RRA_GAL_ENEMIES          0x800724ec
#define RRA_GAL_SHIPS            0x8007258c
#define RRA_FAN                  0x800739f0
#define RRA_VIEWS16              0x801f9bd4
#define RRA_COURSE               0x801f9bf4
#define RRA_COURSES              0x801dd914
#define RRA_BLOCKS               0x801de3b4
#define RRA_ROWS                 0x801de438
#define RRA_LIST                 0x801dd9e8

/* FPS Unlock's state (struct rr_fps of rrr_fps.c) and code */
#define RRA_FPS_STATE            0x808c0000
#define RRA_FPS_CODE             0x808c2000
/* The Real type's (real/real_slps00150.py): its phase, the state's last
 * word ("Real in" the word before it), and the seed of the random numbers
 * its race draws */
#define RRA_REAL_PHASE           0x808c17fc
#define RRA_RAND_SEED            0x808cfff0

/* The depth culls Graphics Enhancements' far block leaves the game's own
 * drawing out at (rrr_gfx_cull.S; assembly only) */
/* the branches after a car model's two distance tests and where the
 * two models' code meets again, in the race's routine and the replays'
 * (rrr_gfx_cull.S) */
#define RRA_LOD_SITES \
	LOD 8001b768, 8001bd3c, 8001bddc, 22 ; \
	LOD 8003b3a8, 8003bc40, 8003be40, 23
#define RRA_CULL_SITES \
	CULL 80052fd0 ; \
	CULL 80053228 ; \
	CULL 80053474 ; \
	CULL 80053b38 ; \
	CULL 80053ecc ; \
	CULL 800540b0 ; \
	CULL 80054308 ; \
	CULL 800544d0 ; \
	CULL 800547f8 ; \
	CULL 80054abc ; \
	CULL 80054cac ; \
	CULL 80054f50 ; \
	CULL 80055108 ; \
	CULL 800554a0 ; \
	CULL 80055704 ; \
	CULL 800558c8 ; \
	CULL 80055c00 ; \
	CULL 80055eb0

/* Widescreen (../rr/rr_ws.c): the modes whose pictures are a race's (the
 * race, its demo and its replay), and the race's two lists, each drawn
 * by a DrawOTag of its own: DrawOTag's start and the table's from the
 * frame, the table's 704 places, and the HUD's places. The race's table's first three (nearest
 * the front: the gauges, the mirror's frame, the course's map), and the
 * mirror's table's first two and last, which set its drawing area, and
 * put it back and draw its name over it */
#define RRA_WS_RACE_MODES    17, 19, 32
#define RRA_WS_LISTS \
   {0xbc8u, 0xccu, 0x2c0u, 3u, {0u, 1u, 2u}}, \
   {0x16c8u, 0xbccu, 0x2c0u, 3u, {0u, 1u, 0x2bfu}}

#endif

/* (The addresses in the comments below are the USA disc's, as in
 * rrr_slus00214.h: these are the same routines, found by the words
 * around them.)
 *
 * The call the two routines fetch a file's sectors with, which is the
 * one thing of theirs the core does instead (rrr_fio.c). Everything
 * else they do they still do: what they draw, the frames they wait for,
 * the position they set and the wait that follows. */
#define RRRA_CDREAD          0x8005f900

/* The routine the loading asks how many sectors are still to come with
 * (CdReadSync). After a read the core did, it is answered for once by
 * rrr_fio.c: libcd was never told of that read, so its own answer would
 * be that the read before it has timed out, and it would start that one
 * again through the drive */
#define RRRA_CDREADSYNC       0x8005f8e0

/* The screen put up before a race while the drive loads it ("NOW
 * LOADING" over the car). Its handler (0x8004dfc4) draws it for two of
 * its frames (RRRA_LOADING_DRAW, counted at RRRA_LOADING_COUNT), then
 * loads the race's files (RRRA_LOADING_LOAD) and names the mode that
 * follows (0x10 at RRRA_LOADING_MODE). rrr_fio.c is called in place of
 * the drawing */
#define RRRA_LOADING_DRAW    0x8004ddbc
#define RRRA_LOADING_LOAD    0x8002daf4
#define RRRA_LOADING_COUNT   0x801e65cc
#define RRRA_LOADING_MODE    0x801dd234

/* The game played while the disc loads: its frame and its wait for the
 * frame's end, which every step of the load calls, the pad as the load
 * reads it for START once the files are in, and the game's state, which
 * the load waits to see at 5, the game having played its end out
 * (rrr_skip.S) */
#define RRRA_GAL_FRAME      0x80029fe8
#define RRRA_GAL_FRAME_END  0x80029ee8
#define RRRA_GAL_PAD        0x801dd35e
#define RRRA_GAL_OVER       5

/* The boot file (SLPS_001.50, at 0x80080000, the same
 * for both executables): the CdRead and CdReadSync
 * its one loading routine (0x80081304) calls, for the first sector of
 * the game's executable and then for the rest of it (rrr_fio.c, built
 * for the boot file) */
#define RRRA_BOOT_CDREAD     0x80086000
#define RRRA_BOOT_CDREADSYNC 0x80085fe0

/* The BIOS's reading of the memory cards' directories (_bu_init, as the
 * game calls it), which the start-up calls (0x8003D8B0), and the first
 * step of each of the game's two card routines (0x8003F9B0, which loads
 * a card's directory, and 0x8003FA24, which asks what is in a slot):
 * rrr_fio.c keeps the first for the second */
#define RRRA_BU_INIT        0x80056fec
#define RRRA_CARD_BEGIN     0x8003fa44
/* SetDispMask, which the game played while the disc loads turns the
 * screen on with as it starts (0x8002A284) */
#define RRRA_SETDISPMASK    0x8005746c
