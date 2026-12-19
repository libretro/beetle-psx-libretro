/* Ridge Racer Revolution (USA), SLUS-00214: the game's addresses the Ridge Racer Revolution patches
 * use. Plain numbers: the C code, the assembly and the linker scripts
 * all include it (build.sh) */
#ifndef RRR_RRR_SLUS00214_H
#define RRR_RRR_SLUS00214_H

/* Code the patches call */
#define RRA_VSYNC                0x800639e4
#define RRA_PADREAD              0x80040194
#define RRA_CDTICK               0x8003ce8c
#define RRA_MUSICTICK            0x80024e10
#define RRA_TIMETICK             0x8003d8d8
#define RRA_STREAM               0x80031c20
#define RRA_ROTATEY              0x800527dc
#define RRA_ROTATEZ              0x8005276c
#define RRA_SINE                 0x8005e5cc
#define RRA_CLEAROTAG            0x800579a8
#define RRA_PUTDRAWENV           0x80057af8
#define RRA_DRAWOTAG             0x80057a88
#define RRA_DRAWSYNC             0x80057578
#define RRA_PUTDISPENV           0x80057c50
#define RRA_SETROTMATRIX         0x8005c6fc
#define RRA_APPLYMATRIXLV        0x8005cd68
#define RRA_GALAXIANDRAW         0x800273ec
#define RRA_CELLSMAKE            0x80042f7c
#define RRA_CELLZONE             0x8002dd6c
#define RRA_COURSEDRAW           0x80052db0

/* The mode handlers FPS Unlock runs a tick at a time */
#define RRA_RACEHANDLER          0x800232c4
#define RRA_DEMOHANDLER          0x800524ec
#define RRA_REPLAYHANDLER        0x80026ee0
#define RRA_ENDINGHANDLER        0x80030ea8

/* The handlers' calls that draw, which FPS Unlock takes down and makes again (rr_calls of rrr_fps.c) */
#define RRA_CALL_VIEW            0x800528bc
#define RRA_CALL_CAR             0x8001b660
#define RRA_CALL_CAR_LIT         0x8003b2d8
#define RRA_CALL_GAUGES          0x8001392c
#define RRA_CALL_FADE            0x80019178
#define RRA_CALL_TIME_UP         0x8002ec90
#define RRA_CALL_COURSE          0x80043230
#define RRA_CALL_ROADSIDE        0x800210e0
#define RRA_CALL_CARS            0x8001f35c
#define RRA_CALL_MIRROR          0x8004a150
#define RRA_CALL_FLYER_B         0x800343dc
#define RRA_CALL_FLYER_C         0x80034db4
#define RRA_CALL_FLYER_A         0x80035354
#define RRA_CALL_TICKER          0x8003a370
#define RRA_CALL_WINDOW          0x8002df78
#define RRA_CALL_LOGO            0x800475d4
#define RRA_CALL_REPLAY_CARS     0x8001f3fc
#define RRA_CALL_REPLAY_TEXT     0x800482ac
#define RRA_CALL_CREDITS         0x80030bdc
#define RRA_CALL_CREDITS_CARS    0x8001f444
#define RRA_CALL_BOARD           0x8002fda0
#define RRA_CALL_BANNER          0x8002eb50

/* Variables and tables the patches read or write */
#define RRA_VCOUNT               0x80076a58
#define RRA_VSYNC_V              0x80076a9c
#define RRA_VSYNC_H              0x80076a98
#define RRA_FRAME_WAIT           0x80194cb0
#define RRA_FRAME_BUF            0x80194f68
#define RRA_FRAME0               0x801959ec
#define RRA_GAME_MODE            0x801dd0bc
#define RRA_RACE_PAUSED          0x801dd838
#define RRA_RACE_STATE           0x801de358
#define RRA_TRACK_MIRROR         0x801dc9c4
#define RRA_VIEW                 0x801de360
#define RRA_CAM_YAW              0x801de374
#define RRA_PLAYER_RANK          0x8007c508
#define RRA_PLAYER               0x8007c438
#define RRA_CARS                 0x801f9b18
#define RRA_FLYER_B              0x801dd1b4
#define RRA_FLYER_C              0x801dd17c
#define RRA_FLYER_A              0x801de028
#define RRA_BOARD_SLIDE          0x8007746c
#define RRA_BOARD_DROP           0x80077470
#define RRA_GAL_COUNT            0x80194fd8
#define RRA_GAL_BUFFER           0x801dd7a4
#define RRA_GAL_STATE            0x801de314
#define RRA_GAL_TICK             0x80195104
#define RRA_GAL_FRAMES           0x801dca24
#define RRA_GAL_STARS            0x801dcabc
#define RRA_GAL_ENEMIES          0x80072394
#define RRA_GAL_SHIPS            0x80072434
#define RRA_FAN                  0x80073898
#define RRA_VIEWS16              0x801f9a5c
#define RRA_COURSE               0x801f9a7c
#define RRA_COURSES              0x801dd79c
#define RRA_BLOCKS               0x801de23c
#define RRA_ROWS                 0x801de2c0
#define RRA_LIST                 0x801dd870

/* FPS Unlock's state (struct rr_fps of rrr_fps.c) and code */
#define RRA_FPS_STATE            0x801f6000
#define RRA_FPS_CODE             0x801fdf40
/* The Real type's (real/real_slus00214.py): its phase, the state's last
 * word ("Real in" the word before it), and the seed of the random numbers
 * its race draws */
#define RRA_REAL_PHASE           0x801f77fc
#define RRA_RAND_SEED            0x808cfff0

/* The depth culls Graphics Enhancements' far block leaves the game's own
 * drawing out at (rrr_gfx_cull.S; assembly only) */
/* the branches after a car model's two distance tests and where the
 * two models' code meets again, in the race's routine and the replays'
 * (rrr_gfx_cull.S) */
#define RRA_LOD_SITES \
	LOD 8001b77c, 8001bd50, 8001bdf0, 22 ; \
	LOD 8003b3dc, 8003bc74, 8003be74, 23
#define RRA_CULL_SITES \
	CULL 80053064 ; \
	CULL 800532bc ; \
	CULL 80053508 ; \
	CULL 80053bcc ; \
	CULL 80053f60 ; \
	CULL 80054144 ; \
	CULL 8005439c ; \
	CULL 80054564 ; \
	CULL 8005488c ; \
	CULL 80054b50 ; \
	CULL 80054d40 ; \
	CULL 80054fe4 ; \
	CULL 8005519c ; \
	CULL 80055534 ; \
	CULL 80055798 ; \
	CULL 8005595c ; \
	CULL 80055c94 ; \
	CULL 80055f44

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



/* The call the two routines fetch a file's sectors with, which is the
 * one thing of theirs the core does instead (rrr_fio.c). Everything
 * else they do they still do: what they draw, the frames they wait for,
 * the position they set and the wait that follows. */
#define RRRA_CDREAD          0x8005f998

/* The routine the loading asks how many sectors are still to come with
 * (CdReadSync). After a read the core did, it is answered for once by
 * rrr_fio.c: libcd was never told of that read, so its own answer would
 * be that the read before it has timed out, and it would start that one
 * again through the drive */
#define RRRA_CDREADSYNC       0x8005f978

/* The screen put up before a race while the drive loads it ("NOW
 * LOADING" over the car). Its handler (0x8004dfc4) draws it for two of
 * its frames (RRRA_LOADING_DRAW, counted at RRRA_LOADING_COUNT), then
 * loads the race's files (RRRA_LOADING_LOAD) and names the mode that
 * follows (0x10 at RRRA_LOADING_MODE). rrr_fio.c is called in place of
 * the drawing */
#define RRRA_LOADING_DRAW    0x8004deec
#define RRRA_LOADING_LOAD    0x8002db20
#define RRRA_LOADING_COUNT   0x801e6454
#define RRRA_LOADING_MODE    0x801dd0bc

/* The game played while the disc loads: its frame and its wait for the
 * frame's end, which every step of the load calls, the pad as the load
 * reads it for START once the files are in, and the game's state, which
 * the load waits to see at 5, the game having played its end out
 * (rrr_skip.S) */
#define RRRA_GAL_FRAME      0x8002a014
#define RRRA_GAL_FRAME_END  0x80029f14
#define RRRA_GAL_PAD        0x801dd1e6
#define RRRA_GAL_OVER       5

/* The boot file (SLUS_002.14, at 0x80080000): the CdRead and CdReadSync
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
#define RRRA_BU_INIT        0x80057080
#define RRRA_CARD_BEGIN     0x8003fa78
/* SetDispMask, which the game played while the disc loads turns the
 * screen on with as it starts (0x8002A284) */
#define RRRA_SETDISPMASK    0x80057500
