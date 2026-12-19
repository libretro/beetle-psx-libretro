/* Ridge Racer Turbo Mode Bonus Disc (USA), SLUS-90049: RR30/RIDGE.EXE, the original game: the game's addresses the Ridge Racer patches use. Plain
 * numbers: the C code and the assembly both include it (build.sh) */
#ifndef RR_RR_SLUS90049_H
#define RR_RR_SLUS90049_H

/* Code the patches call */
#define RRA_VSYNC            0x80042c38
#define RRA_PADREAD          0x8002f7a8
#define RRA_CDTICK           0x80035f64
#define RRA_SOUNDTICK        0x800364c4
#define RRA_CLEAROTAG        0x8003b3b8
#define RRA_DRAWOTAG         0x8003b588
#define RRA_DRAWSYNC         0x8003af94
#define RRA_PUTDRAWENV       0x8003b5f8
#define RRA_PUTDISPENV       0x8003b7c4
#define RRA_RAND             0x00000000
#define RRA_SINE             0x8003de58
#define RRA_SETROTMATRIX     0x8003e4d8
#define RRA_SETFARCOLOR      0x8003e6d8
#define RRA_RACESIGNS        0x8002c420
#define RRA_VIEWMATRIX       0x8001f0a0
#define RRA_CARDRAW          0x8002492c
#define RRA_ROTATEX          0x8001ef5c
#define RRA_ROTATEY          0x8001efc8
#define RRA_ROTATEZ          0x8001f034
#define RRA_RACEHUD          0x80021478
#define RRA_TRACKDRAW        0x80019e10
#define RRA_ROADSIDEDRAW     0x8001d0b0
#define RRA_SCENERYDRAW      0x8001a1d0
#define RRA_LEADERDRAW       0x80028d44
#define RRA_EFFECTSDRAW      0x8001f434
#define RRA_DEMOTITLES       0x8002d9b8
#define RRA_REPLAYRESULT     0x8002cd28
#define RRA_SCREENFADE       0x8002d01c
#define RRA_TIMEUPTEXT       0x8002c974
#define RRA_CARSDRAW         0x80028cd0
#define RRA_CREDITS          0x00000000
#define RRA_WINDOW           0x8002c1d4
#define RRA_FACESBACK        0x8002165c
#define RRA_BACKSIGN         0x8002c838
#define RRA_STREAM           0x80033d2c
#define RRA_NAMERING         0x00000000
#define RRA_NAMEBACK         0x00000000
#define RRA_GALAXIANGAME     0x00000000
#define RRA_CELLZONE         0x8001c764
#define RRA_CELLSDRAW        0x80019be4
#define RRA_PASS0            0x80030bc8

/* The mode handlers */
#define RRA_RACEHANDLER      0x8001b9a0
#define RRA_NAMEHANDLER      0x00000000
#define RRA_DEMOHANDLER      0x8002dc98
#define RRA_REPLAYHANDLER    0x8002de68
#define RRA_ENDINGHANDLER    0x00000000

/* Routines the handlers call that the patch leaves out, and where the race handler draws a paused race from the course on */
#define RRA_TRACK1_FN        0x80030c60
#define RRA_TRACK2_FN        0x80031080
#define RRA_SCENERY1_FN      0x80032a9c
#define RRA_SCENERY2_FN      0x8001cdf0
#define RRA_PAUSE_TRACK      0x8001bc60

/* What the game keeps */
#define RRA_VCOUNT           0x8006e92c
#define RRA_VSYNC_V          0x8006d800
#define RRA_VSYNC_H          0x8006d7fc
#define RRA_FRAME_WAIT       0x8006f5cc
#define RRA_FRAME_BUF        0x8006f5d0
#define RRA_FRAME0           0x8006fb30
#define RRA_GAME_MODE        0x8006f62e
#define RRA_RACE_PAUSED      0x8006f64c
#define RRA_RACE_STATE       0x8006f658
#define RRA_RACE_FRAME       0x8006f5f4
/* The Real type's tick phase (rr_slus90049_real_code.h): the last word of
 * the FPS code's state */
#define RRA_REAL_PHASE       (RRA_FPS_STATE + 0xffc)
/* FPS Unlock's word for Graphics Enhancements, this far before the phase:
 * the picture being drawn is one FPS Unlock draws again (rr_fps.c) */
#define RRA_GFX_SKIP_BACK    0x28
/* The seed of the game's random numbers (rand, 0x80039238) */
#define RRA_RAND_SEED        0x801dc798
#define RRA_VIEW             0x800b98c8
#define RRA_CAM_X            0x800b98c8
#define RRA_CAM_Y            0x800b98cc
#define RRA_CAM_Z            0x800b98d0
#define RRA_CAM_YAW          0x800b98dc
#define RRA_TRACK_MIRROR     0x8006f60c
#define RRA_VIEW_MODE        0x8006f5b4
#define RRA_VIEW_CAR         0x8006f5b0
#define RRA_PLAYER           0x8006f860
#define RRA_PLAYER_RANK      0x8006f92c
#define RRA_CARS             0x800b9918
#define RRA_RACE_END         0x8006f63c
#define RRA_FADE_WHITE       0x8006f694
#define RRA_REPLAY_END       0x8006f76c
#define RRA_REPLAY_WON       0x8006f678
#define RRA_NAME_RING        0x00000000
#define RRA_NAME_LEAVES      0x00000000
#define RRA_FLY0             0x801dc294
#define RRA_FLY1             0x801dc120
#define RRA_FLY2             0x801dc310
#define RRA_FLY10            0x801dc134
#define RRA_LIST             0x800b9448
#define RRA_ROWS             0x800b9848
#define RRA_BLOCKS           0x8006f654
#define RRA_SPAN3            0x80066800
#define RRA_SPAN4            0x8006f824
#define RRA_VIEWS16          0x800b98f8
#define RRA_COURSE           0x8006f664
/* The course chosen (16 bits): the race's course map is 1 for the first
 * three, 2 for the fourth, set at the race's tick 300 (the map before is 0,
 * whose zones reach less far) */
#define RRA_COURSE_SEL       0x8006f5ac
#define RRA_ZONES            0x80066198
#define RRA_FAN              0x8004cbac
#define RRA_GAL              0x00000000
#define RRA_GAL_COUNT        0x00000000
#define RRA_GAL_BUFFER       0x00000000
#define RRA_GAL_CLEAR        0x00000000

/* struct rr_fps (rr_fps.c) and struct rr_galaxian after it */
#define RRA_FPS_STATE        0x808c0000

/* The race handler's count after time is up at which it writes the
 * text on the screen */
#define RRA_TIMEUP           0xdf

/* The race handler's stack frame, which its tail from RRA_PAUSE_TRACK
 * returns through (rr_stubs.S's rr_draw_scene builds it) */
#define RRA_PAUSE_FRAME      0x28

/* Rebuilt from the Japanese version's source with a newer compiler, its
 * globals in small data. No name entry and no ending: their modes are an
 * empty return, so their handlers and routines here are 0. No game
 * played while it loads */

/* How far before the return of the game's call of SetFarColor after the
 * course's passes their two calls are (rr_gfx.c's rr_gfx_more) */
#define RRA_GFX_TRACK1_BACK  0x40
#define RRA_GFX_TRACK2_BACK  0x24

/* The game's depth shifts the far block of rr_gfx.c culls at (rr_gfx_cull.S) */
#ifdef __ASSEMBLER__
/* the branches after a car model's two distance tests and where the
 * two models' code meets again (rr_gfx_cull.S) */
#define RRA_LOD_SITES LOD 800249e8, 80024da0, 80024e48
#define RRA_CULL_SITES \
	CULL_CTX 80030f48, $s2, $s2, $s0, 0x2642ffff ; \
	CULL_CTX 80031360, $s2, $s2, $s0, 0x2642ffff ; \
	CULL     80031518, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 80031628, $t1, $v1, $s2, 0x2522ffff ; \
	CULL     80031794, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 800318a8, $t1, $v1, $s2, 0x2522ffff ; \
	CULL     80031a20, $v0, $v0, $v1, 0xae42002c ; \
	CULL     80031bb0, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 80031cd0, $t1, $v1, $s2, 0x2522ffff ; \
	CULL     80031e50, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 80031f54, $t1, $v1, $s2, 0x2522ffff ; \
	CULL     800320cc, $v0, $v0, $v1, 0xae42002c ; \
	CULL     800322ec, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 800325d8, $s0, $s0, $s2, 0x2602ffff ; \
	CULL     80032714, $v0, $v0, $v1, 0xae42002c ; \
	CULL_CTX 80032828, $t0, $v1, $s2, 0x2502ffff ; \
	CULL     800329a0, $v0, $v0, $v1, 0xae42002c ; \
	CULL     80032c34, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 80032f44, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     80033178, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80033478, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     8003366c, $v0, $v0, $v1, 0xae22002c ; \
	CULL_OTZ 8004bea8, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 8004c68c, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 8004c884, $v0, $v1, $v0, 0x2443ffff
#endif

/* Fast I/O (rr_fio.c): the calls RR30's loading routine (0x8002ffac)
 * fetches a file's sectors and asks how many are still to come with
 * (CdRead, CdReadSync), and the register its CdlFILE is in at the first:
 * s0 (16), where the other discs' routine has it in s1. RR30 has no game
 * played while it loads (RRA_GAL is none) */
#define RRA_CDREAD           0x800428b8
#define RRA_CDREADSYNC       0x80042a54
#define RRA_FIO_FILE         16

/* Widescreen (rr_ws.c): the modes whose pictures are a race's (the race,
 * its demo and its replay), and the race's list: DrawOTag's start and
 * the table's from the frame, the table's places (704 from its +0x70),
 * and the HUD's places, the last two (the game's own pictures put it in
 * the one but last, FPS Unlock's pictures between ticks in both) */
#define RRA_WS_RACE_MODES    1, 9, 29
#define RRA_WS_LISTS         {0x70u, 0x70u, 0x2c0u, 2u, {0x2beu, 0x2bfu, 0u}}

#endif
