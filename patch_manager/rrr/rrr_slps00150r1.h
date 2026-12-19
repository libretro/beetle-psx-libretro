/* Ridge Racer Revolution (Japan) (Rev 1), SLPS-00150: the game's addresses the Ridge Racer Revolution patches
 * use. Plain numbers: the C code, the assembly and the linker scripts
 * all include it (build.sh) */
#ifndef RRR_RRR_SLPS00150R1_H
#define RRR_RRR_SLPS00150R1_H

/* Code the patches call */
#define RRA_VSYNC                0x80063910
#define RRA_PADREAD              0x80040120
#define RRA_CDTICK               0x8003ce18
#define RRA_MUSICTICK            0x80024da4
#define RRA_TIMETICK             0x8003d864
#define RRA_STREAM               0x80031bb4
#define RRA_ROTATEY              0x80052708
#define RRA_ROTATEZ              0x80052698
#define RRA_SINE                 0x8005e4f8
#define RRA_CLEAROTAG            0x800578d4
#define RRA_PUTDRAWENV           0x80057a24
#define RRA_DRAWOTAG             0x800579b4
#define RRA_DRAWSYNC             0x800574a4
#define RRA_PUTDISPENV           0x80057b7c
#define RRA_SETROTMATRIX         0x8005c628
#define RRA_APPLYMATRIXLV        0x8005cc94
#define RRA_GALAXIANDRAW         0x80027380
#define RRA_CELLSMAKE            0x80042f1c
#define RRA_CELLZONE             0x8002dd00
#define RRA_COURSEDRAW           0x80052cdc

/* The mode handlers FPS Unlock runs a tick at a time */
#define RRA_RACEHANDLER          0x80023258
#define RRA_DEMOHANDLER          0x80052418
#define RRA_REPLAYHANDLER        0x80026e74
#define RRA_ENDINGHANDLER        0x80030e3c

/* The handlers' calls that draw, which FPS Unlock takes down and makes again (rr_calls of rrr_fps.c) */
#define RRA_CALL_VIEW            0x800527e8
#define RRA_CALL_CAR             0x8001b60c
#define RRA_CALL_CAR_LIT         0x8003b264
#define RRA_CALL_GAUGES          0x800138d8
#define RRA_CALL_FADE            0x80019124
#define RRA_CALL_TIME_UP         0x8002ec24
#define RRA_CALL_COURSE          0x800431d0
#define RRA_CALL_ROADSIDE        0x8002108c
#define RRA_CALL_CARS            0x8001f308
#define RRA_CALL_MIRROR          0x80049ff4
#define RRA_CALL_FLYER_B         0x80034370
#define RRA_CALL_FLYER_C         0x80034d48
#define RRA_CALL_FLYER_A         0x800352e8
#define RRA_CALL_TICKER          0x8003a2fc
#define RRA_CALL_WINDOW          0x8002df0c
#define RRA_CALL_LOGO            0x80047538
#define RRA_CALL_REPLAY_CARS     0x8001f3a8
#define RRA_CALL_REPLAY_TEXT     0x80048150
#define RRA_CALL_CREDITS         0x80030b70
#define RRA_CALL_CREDITS_CARS    0x8001f3f0
#define RRA_CALL_BOARD           0x8002fd34
#define RRA_CALL_BANNER          0x8002eae4

/* Variables and tables the patches read or write */
#define RRA_VCOUNT               0x800769b4
#define RRA_VSYNC_V              0x800769f8
#define RRA_VSYNC_H              0x800769f4
#define RRA_FRAME_WAIT           0x80194c0c
#define RRA_FRAME_BUF            0x80194ec4
#define RRA_FRAME0               0x80195948
#define RRA_GAME_MODE            0x801dd018
#define RRA_RACE_PAUSED          0x801dd794
#define RRA_RACE_STATE           0x801de2b4
#define RRA_TRACK_MIRROR         0x801dc920
#define RRA_VIEW                 0x801de2bc
#define RRA_CAM_YAW              0x801de2d0
#define RRA_PLAYER_RANK          0x8007c464
#define RRA_PLAYER               0x8007c394
#define RRA_CARS                 0x801f9a74
#define RRA_FLYER_B              0x801dd110
#define RRA_FLYER_C              0x801dd0d8
#define RRA_FLYER_A              0x801ddf84
#define RRA_BOARD_SLIDE          0x800773c8
#define RRA_BOARD_DROP           0x800773cc
#define RRA_GAL_COUNT            0x80194f34
#define RRA_GAL_BUFFER           0x801dd700
#define RRA_GAL_STATE            0x801de270
#define RRA_GAL_TICK             0x80195060
#define RRA_GAL_FRAMES           0x801dc980
#define RRA_GAL_STARS            0x801dca18
#define RRA_GAL_ENEMIES          0x800722c0
#define RRA_GAL_SHIPS            0x80072360
#define RRA_FAN                  0x800737c4
#define RRA_VIEWS16              0x801f99b8
#define RRA_COURSE               0x801f99d8
#define RRA_COURSES              0x801dd6f8
#define RRA_BLOCKS               0x801de198
#define RRA_ROWS                 0x801de21c
#define RRA_LIST                 0x801dd7cc

/* FPS Unlock's state (struct rr_fps of rrr_fps.c) and code */
#define RRA_FPS_STATE            0x808c0000
#define RRA_FPS_CODE             0x808c2000
/* The Real type's (real/real_slps00150r1.py): its phase, the state's last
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
	LOD 8001b728, 8001bcfc, 8001bd9c, 22 ; \
	LOD 8003b368, 8003bc00, 8003be00, 23
#define RRA_CULL_SITES \
	CULL 80052f90 ; \
	CULL 800531e8 ; \
	CULL 80053434 ; \
	CULL 80053af8 ; \
	CULL 80053e8c ; \
	CULL 80054070 ; \
	CULL 800542c8 ; \
	CULL 80054490 ; \
	CULL 800547b8 ; \
	CULL 80054a7c ; \
	CULL 80054c6c ; \
	CULL 80054f10 ; \
	CULL 800550c8 ; \
	CULL 80055460 ; \
	CULL 800556c4 ; \
	CULL 80055888 ; \
	CULL 80055bc0 ; \
	CULL 80055e70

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
#define RRRA_CDREAD          0x8005f8c4

/* The routine the loading asks how many sectors are still to come with
 * (CdReadSync). After a read the core did, it is answered for once by
 * rrr_fio.c: libcd was never told of that read, so its own answer would
 * be that the read before it has timed out, and it would start that one
 * again through the drive */
#define RRRA_CDREADSYNC       0x8005f8a4

/* The screen put up before a race while the drive loads it ("NOW
 * LOADING" over the car). Its handler (0x8004dfc4) draws it for two of
 * its frames (RRRA_LOADING_DRAW, counted at RRRA_LOADING_COUNT), then
 * loads the race's files (RRRA_LOADING_LOAD) and names the mode that
 * follows (0x10 at RRRA_LOADING_MODE). rrr_fio.c is called in place of
 * the drawing */
#define RRRA_LOADING_DRAW    0x8004dd7c
#define RRRA_LOADING_LOAD    0x8002dab4
#define RRRA_LOADING_COUNT   0x801e63b0
#define RRRA_LOADING_MODE    0x801dd018

/* The game played while the disc loads: its frame and its wait for the
 * frame's end, which every step of the load calls, the pad as the load
 * reads it for START once the files are in, and the game's state, which
 * the load waits to see at 5, the game having played its end out
 * (rrr_skip.S) */
#define RRRA_GAL_FRAME      0x80029fa8
#define RRRA_GAL_FRAME_END  0x80029ea8
#define RRRA_GAL_PAD        0x801dd142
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
#define RRRA_BU_INIT        0x80056fac
#define RRRA_CARD_BEGIN     0x8003fa04
/* SetDispMask, which the game played while the disc loads turns the
 * screen on with as it starts (0x8002A284) */
#define RRRA_SETDISPMASK    0x8005742c
