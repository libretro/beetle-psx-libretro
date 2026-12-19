/* Ridge Racer (Europe), SCES-00001: the game's addresses the Ridge Racer patches use. Plain
 * numbers: the C code and the assembly both include it (build.sh) */
#ifndef RR_RR_SCES00001_H
#define RR_RR_SCES00001_H

/* Code the patches call */
#define RRA_VSYNC            0x8004f17c
#define RRA_PADREAD          0x8002e44c
#define RRA_CDTICK           0x8003a704
#define RRA_SOUNDTICK        0x8003ae80
#define RRA_CLEAROTAG        0x8004216c
#define RRA_DRAWOTAG         0x800422f8
#define RRA_DRAWSYNC         0x80041ddc
#define RRA_PUTDRAWENV       0x80042368
#define RRA_PUTDISPENV       0x80042464
#define RRA_RAND             0x800417e4
#define RRA_SINE             0x80049610
#define RRA_SETROTMATRIX     0x80047ae0
#define RRA_SETFARCOLOR      0x80046ef0
#define RRA_RACESIGNS        0x80029870
#define RRA_VIEWMATRIX       0x800185d4
#define RRA_CARDRAW          0x80020f78
#define RRA_ROTATEX          0x80018490
#define RRA_ROTATEY          0x800184fc
#define RRA_ROTATEZ          0x80018568
#define RRA_RACEHUD          0x8001aff4
#define RRA_TRACKDRAW        0x800128dc
#define RRA_ROADSIDEDRAW     0x800161e0
#define RRA_SCENERYDRAW      0x80012cdc
#define RRA_LEADERDRAW       0x80025964
#define RRA_EFFECTSDRAW      0x800189a8
#define RRA_DEMOTITLES       0x8002aea8
#define RRA_REPLAYRESULT     0x8002a18c
#define RRA_SCREENFADE       0x8002a480
#define RRA_TIMEUPTEXT       0x80029dcc
#define RRA_CARSDRAW         0x800258f0
#define RRA_CREDITS          0x8003fdf4
#define RRA_WINDOW           0x8002961c
#define RRA_FACESBACK        0x8001b204
#define RRA_BACKSIGN         0x80029c8c
#define RRA_STREAM           0x800380c8
#define RRA_NAMERING         0x8003bce4
#define RRA_NAMEBACK         0x80019984
#define RRA_GALAXIANGAME     0x8002d640
#define RRA_CELLZONE         0x800158a4
#define RRA_CELLSDRAW        0x800126ac
#define RRA_PASS0            0x800346c0

/* The mode handlers */
#define RRA_RACEHANDLER      0x80014a1c
#define RRA_NAMEHANDLER      0x8003c2d4
#define RRA_DEMOHANDLER      0x8002b1b0
#define RRA_REPLAYHANDLER    0x8002b404
#define RRA_ENDINGHANDLER    0x8003feec

/* Routines the handlers call that the patch leaves out, and where the race handler draws a paused race from the course on */
#define RRA_TRACK1_FN        0x80034754
#define RRA_TRACK2_FN        0x80034b70
#define RRA_SCENERY1_FN      0x80036e00
#define RRA_SCENERY2_FN      0x80015f38
#define RRA_PAUSE_TRACK      0x80014d0c

/* What the game keeps */
#define RRA_VCOUNT           0x8007e574
#define RRA_VSYNC_V          0x8007e5b8
#define RRA_VSYNC_H          0x8007e5b4
#define RRA_FRAME_WAIT       0x80136224
#define RRA_FRAME_BUF        0x801363d8
#define RRA_FRAME0           0x80136e40
#define RRA_GAME_MODE        0x801dca44
#define RRA_RACE_PAUSED      0x801e0d14
#define RRA_RACE_STATE       0x801e2880
#define RRA_RACE_FRAME       0x8017c808
/* The Real type's tick phase (rr_sces00001_real_code.h): the last word of
 * the FPS code's state */
#define RRA_REAL_PHASE       (RRA_FPS_STATE + 0xffc)
/* FPS Unlock's word for Graphics Enhancements, this far before the phase:
 * the picture being drawn is one FPS Unlock draws again (rr_fps.c) */
#define RRA_GFX_SKIP_BACK    0x28
/* The seed of the game's random numbers: the BIOS's rand, which the Real
 * type's words give a seed of their own, in patch memory */
#define RRA_RAND_SEED        0x808cfff0
#define RRA_VIEW             0x801e2888
#define RRA_CAM_X            0x801e2888
#define RRA_CAM_Y            0x801e288c
#define RRA_CAM_Z            0x801e2890
#define RRA_CAM_YAW          0x801e289c
#define RRA_TRACK_MIRROR     0x8017c914
#define RRA_VIEW_MODE        0x800858f8
#define RRA_VIEW_CAR         0x800856bc
#define RRA_PLAYER           0x800856d0
#define RRA_PLAYER_RANK      0x8008579c
#define RRA_CARS             0x801f2b08
#define RRA_RACE_END         0x801e0b48
#define RRA_FADE_WHITE       0x801e18b0
#define RRA_REPLAY_END       0x801e0d34
#define RRA_REPLAY_WON       0x801363c0
#define RRA_NAME_RING        0x801dcb28
#define RRA_NAME_LEAVES      0x8017c630
#define RRA_FLY0             0x801e1614
#define RRA_FLY1             0x801dcae0
#define RRA_FLY2             0x801e1690
#define RRA_FLY10            0x801e14b4
#define RRA_LIST             0x801e0d74
#define RRA_ROWS             0x801e1830
#define RRA_BLOCKS           0x801e1828
#define RRA_SPAN3            0x8007597c
#define RRA_SPAN4            0x80084630
#define RRA_VIEWS16          0x801f2a34
#define RRA_COURSE           0x801f2a54
/* The course chosen (16 bits): the race's course map is 1 for the first
 * three, 2 for the fourth, set at the race's tick 300 (the map before is 0,
 * whose zones reach less far) */
#define RRA_COURSE_SEL       0x80085684
#define RRA_ZONES            0x80075290
#define RRA_FAN              0x8005bcac
#define RRA_GAL              0x8017c64c
#define RRA_GAL_COUNT        0x80136438
#define RRA_GAL_BUFFER       0x801e0cb4
#define RRA_GAL_CLEAR        0x801dcb18

/* struct rr_fps (rr_fps.c) and struct rr_galaxian after it */
#define RRA_FPS_STATE        0x808c0000

/* The race handler's count after time is up at which it writes the
 * text on the screen */
#define RRA_TIMEUP           0xee

/* The race handler's stack frame, which its tail from RRA_PAUSE_TRACK
 * returns through (rr_stubs.S's rr_draw_scene builds it) */
#define RRA_PAUSE_FRAME      0x30

/* How far before the return of the game's call of SetFarColor after the
 * course's passes their two calls are (rr_gfx.c's rr_gfx_more) */
#define RRA_GFX_TRACK1_BACK  0x48
#define RRA_GFX_TRACK2_BACK  0x28

/* The game's depth shifts the far block of rr_gfx.c culls at (rr_gfx_cull.S) */
#ifdef __ASSEMBLER__
/* the branches after a car model's two distance tests and where the
 * two models' code meets again (rr_gfx_cull.S) */
#define RRA_LOD_SITES LOD 8002103c, 80021400, 800214ac
#define RRA_CULL_SITES \
	CULL_CTX 80034a38, $s2, $s2, $s0, 0x2642ffff ; \
	CULL_CTX 80034e48, $s2, $s2, $s0, 0x2642ffff ; \
	CULL     80035008, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035118, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035280, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035390, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035504, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035698, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800357bc, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035938, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035a38, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035bac, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035ddc, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800360d8, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     8003623c, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 8003633c, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     800364b0, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80036650, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80036938, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     80036a7c, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80036b8c, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     80036d00, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80036f94, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 8003729c, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     800374d8, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 800377d4, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     800379c8, $v0, $v0, $v1, 0xae22002c ; \
	CULL_OTZ 800473d8, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 800475d0, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 80047d54, $v0, $v1, $v0, 0x2443ffff
#endif

/* Fast I/O and Skip Galaxian Minigame at Start (rr_fio.c, rr_skip.S):
 * the calls the loading routine fetches a file's sectors and asks how
 * many are still to come with (CdRead, CdReadSync), the game played
 * while the disc loads (its frame and its frame's end), the pad as the
 * load reads it for START, and the ticks that game is given by the drive
 * on a console from its first to the title, measured from a boot
 * through the drive: what Fast I/O gives it too */
#define RRA_CDREAD           0x8004af80
#define RRA_CDREADSYNC       0x8004af60
#define RRA_GAL_FRAME        0x8002e1fc
#define RRA_GAL_FRAME_END    0x8002e164
#define RRA_GAL_PAD          0x801dcafe
/* 25 ticks a second, the PAL console's */
#define RRA_GAL_DRIVE_TICKS  784

/* Widescreen (rr_ws.c): the modes whose pictures are a race's (the race,
 * its demo and its replay), and the race's list: DrawOTag's start and
 * the table's from the frame, the table's places (704 from its +0x70),
 * and the HUD's places, the last two (the game's own pictures put it in
 * the one but last, FPS Unlock's pictures between ticks in both) */
#define RRA_WS_RACE_MODES    1, 9, 29
#define RRA_WS_LISTS         {0x70u, 0x70u, 0x2c0u, 2u, {0x2beu, 0x2bfu, 0u}}

#endif
