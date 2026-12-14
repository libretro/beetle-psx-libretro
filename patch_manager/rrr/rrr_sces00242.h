/* Ridge Racer Revolution (Europe), SCES-00242: the game's addresses the Ridge Racer Revolution patches
 * use. Plain numbers: the C code, the assembly and the linker scripts
 * all include it (build.sh) */
#ifndef RRR_RRR_SCES00242_H
#define RRR_RRR_SCES00242_H

/* Code the patches call */
#define RRA_VSYNC                0x80063c2c
#define RRA_PADREAD              0x800403f0
#define RRA_CDTICK               0x8003d0ec
#define RRA_MUSICTICK            0x80024ef8
#define RRA_TIMETICK             0x8003db38
#define RRA_STREAM               0x80031e7c
#define RRA_ROTATEY              0x80052a24
#define RRA_ROTATEZ              0x800529b4
#define RRA_SINE                 0x8005e814
#define RRA_CLEAROTAG            0x80057bf0
#define RRA_PUTDRAWENV           0x80057d40
#define RRA_DRAWOTAG             0x80057cd0
#define RRA_DRAWSYNC             0x800577c0
#define RRA_PUTDISPENV           0x80057e98
#define RRA_SETROTMATRIX         0x8005c944
#define RRA_APPLYMATRIXLV        0x8005cfb0
#define RRA_GALAXIANDRAW         0x800274d4
#define RRA_CELLSMAKE            0x800431d8
#define RRA_CELLZONE             0x8002df70
#define RRA_COURSEDRAW           0x80052ff8

/* The mode handlers FPS Unlock runs a tick at a time */
#define RRA_RACEHANDLER          0x80023374
#define RRA_DEMOHANDLER          0x80052734
#define RRA_REPLAYHANDLER        0x80026fc8
#define RRA_ENDINGHANDLER        0x800310ac

/* The handlers' calls that draw, which FPS Unlock takes down and makes again (rr_calls of rrr_fps.c) */
#define RRA_CALL_VIEW            0x80052b04
#define RRA_CALL_CAR             0x8001b584
#define RRA_CALL_CAR_LIT         0x8003b508
#define RRA_CALL_GAUGES          0x80013960
#define RRA_CALL_FADE            0x800191f8
#define RRA_CALL_TIME_UP         0x8002ee94
#define RRA_CALL_COURSE          0x8004348c
#define RRA_CALL_ROADSIDE        0x800210e0
#define RRA_CALL_CARS            0x8001f35c
#define RRA_CALL_MIRROR          0x8004a3ac
#define RRA_CALL_FLYER_B         0x80034638
#define RRA_CALL_FLYER_C         0x80035010
#define RRA_CALL_FLYER_A         0x800355b0
#define RRA_CALL_TICKER          0x8003a5a0
#define RRA_CALL_WINDOW          0x8002e17c
#define RRA_CALL_LOGO            0x80047830
#define RRA_CALL_REPLAY_CARS     0x8001f3fc
#define RRA_CALL_REPLAY_TEXT     0x80048508
#define RRA_CALL_CREDITS         0x80030de0
#define RRA_CALL_CREDITS_CARS    0x8001f444
#define RRA_CALL_BOARD           0x8002ffa4
#define RRA_CALL_BANNER          0x8002ed54

/* Variables and tables the patches read or write */
#define RRA_VCOUNT               0x80076ca0
#define RRA_VSYNC_V              0x80076ce4
#define RRA_VSYNC_H              0x80076ce0
#define RRA_FRAME_WAIT           0x80194ef8
#define RRA_FRAME_BUF            0x801951b4
#define RRA_FRAME0               0x80195c38
#define RRA_GAME_MODE            0x801dd308
#define RRA_RACE_PAUSED          0x801dda84
#define RRA_RACE_STATE           0x801de5a4
#define RRA_TRACK_MIRROR         0x801dcc10
#define RRA_VIEW                 0x801de5ac
#define RRA_CAM_YAW              0x801de5c0
#define RRA_PLAYER_RANK          0x8007c750
#define RRA_PLAYER               0x8007c680
#define RRA_CARS                 0x801f69d4
#define RRA_FLYER_B              0x801dd400
#define RRA_FLYER_C              0x801dd3c8
#define RRA_FLYER_A              0x801de274
#define RRA_BOARD_SLIDE          0x800776b4
#define RRA_BOARD_DROP           0x800776b8
#define RRA_GAL_COUNT            0x80195224
#define RRA_GAL_BUFFER           0x801dd9f0
#define RRA_GAL_STATE            0x801de560
#define RRA_GAL_TICK             0x80195350
#define RRA_GAL_FRAMES           0x801dcc70
#define RRA_GAL_STARS            0x801dcd08
#define RRA_GAL_ENEMIES          0x800725dc
#define RRA_GAL_SHIPS            0x8007267c
#define RRA_FAN                  0x80073ae0
#define RRA_VIEWS16              0x801f6918
#define RRA_COURSE               0x801f6938
#define RRA_COURSES              0x801dd9e8
#define RRA_BLOCKS               0x801de488
#define RRA_ROWS                 0x801de50c
#define RRA_LIST                 0x801ddabc

/* FPS Unlock's state (struct rr_fps of rrr_fps.c) and code */
#define RRA_FPS_STATE            0x808c0000
#define RRA_FPS_CODE             0x808c2000
/* The Real type's (real/real_sces00242.py): its phase, the state's last
 * word ("Real in" the word before it), and the seed of the random numbers
 * its race draws */
#define RRA_REAL_PHASE           0x808c17fc
#define RRA_RAND_SEED            0x808cfff0

/* The depth culls Graphics Enhancements' far block leaves the game's own
 * drawing out at (rrr_gfx_cull.S; assembly only) */
#define RRA_CULL_SITES \
	CULL 800532ac ; \
	CULL 80053504 ; \
	CULL 80053750 ; \
	CULL 80053e14 ; \
	CULL 800541a8 ; \
	CULL 8005438c ; \
	CULL 800545e4 ; \
	CULL 800547ac ; \
	CULL 80054ad4 ; \
	CULL 80054d98 ; \
	CULL 80054f88 ; \
	CULL 8005522c ; \
	CULL 800553e4 ; \
	CULL 8005577c ; \
	CULL 800559e0 ; \
	CULL 80055ba4 ; \
	CULL 80055edc ; \
	CULL 8005618c

#endif
