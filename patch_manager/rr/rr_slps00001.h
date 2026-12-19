/* Ridge Racer (Japan), SLPS-00001: the game's addresses the Ridge Racer patches use. Plain
 * numbers: the C code and the assembly both include it (build.sh) */
#ifndef RR_RR_SLPS00001_H
#define RR_RR_SLPS00001_H

/* Code the patches call */
#define RRA_VSYNC            0x80048d60
#define RRA_PADREAD          0x8002e778
#define RRA_CDTICK           0x80039fd4
#define RRA_SOUNDTICK        0x8003a748
#define RRA_CLEAROTAG        0x80045aec
#define RRA_DRAWOTAG         0x80045bec
#define RRA_DRAWSYNC         0x80045790
#define RRA_PUTDRAWENV       0x80045c44
#define RRA_PUTDISPENV       0x80045d64
#define RRA_RAND             0x800497c8
#define RRA_SINE             0x80044d0c
#define RRA_SETROTMATRIX     0x80043470
#define RRA_SETFARCOLOR      0x8003fc08
#define RRA_RACESIGNS        0x80029bbc
#define RRA_VIEWMATRIX       0x800186c8
#define RRA_CARDRAW          0x8002128c
#define RRA_ROTATEX          0x80018584
#define RRA_ROTATEY          0x800185f0
#define RRA_ROTATEZ          0x8001865c
#define RRA_RACEHUD          0x8001b0cc
#define RRA_TRACKDRAW        0x80012e44
#define RRA_ROADSIDEDRAW     0x800163e4
#define RRA_SCENERYDRAW      0x80013240
#define RRA_LEADERDRAW       0x80025c70
#define RRA_EFFECTSDRAW      0x80018a9c
#define RRA_DEMOTITLES       0x8002b1a0
#define RRA_REPLAYRESULT     0x8002a498
#define RRA_SCREENFADE       0x8002a788
#define RRA_TIMEUPTEXT       0x8002a0ec
#define RRA_CARSDRAW         0x80025bfc
#define RRA_CREDITS          0x8003f4b0
#define RRA_WINDOW           0x80029978
#define RRA_FACESBACK        0x8001b2d4
#define RRA_BACKSIGN         0x80029fb0
#define RRA_STREAM           0x800379c0
#define RRA_NAMERING         0x8003b59c
#define RRA_NAMEBACK         0x80019a78
#define RRA_GALAXIANGAME     0x8002d964
#define RRA_CELLZONE         0x80015aac
#define RRA_CELLSDRAW        0x80012c14
#define RRA_PASS0            0x80033fbc

/* The mode handlers */
#define RRA_RACEHANDLER      0x80014c2c
#define RRA_NAMEHANDLER      0x8003bb88
#define RRA_DEMOHANDLER      0x8002b4a8
#define RRA_REPLAYHANDLER    0x8002b6f4
#define RRA_ENDINGHANDLER    0x8003f5a8

/* Routines the handlers call that the patch leaves out, and where the race handler draws a paused race from the course on */
#define RRA_TRACK1_FN        0x80034050
#define RRA_TRACK2_FN        0x8003446c
#define RRA_SCENERY1_FN      0x800366fc
#define RRA_SCENERY2_FN      0x8001613c
#define RRA_PAUSE_TRACK      0x80014f18

/* What the game keeps */
#define RRA_VCOUNT           0x808c0ffc
#define RRA_VSYNC_V          0x808c0ff4
#define RRA_VSYNC_H          0x80077438
#define RRA_FRAME_WAIT       0x8012cdb8
#define RRA_FRAME_BUF        0x8012cf68
#define RRA_FRAME0           0x8012d950
#define RRA_GAME_MODE        0x801d34f8
#define RRA_RACE_PAUSED      0x801d77d0
#define RRA_RACE_STATE       0x801d9060
#define RRA_RACE_FRAME       0x80173310
/* The Real type's tick phase (rr_slps00001_real_code.h): the word before
 * the patch's own count of vertical blanks, the state page's last two */
#define RRA_REAL_PHASE       (RRA_FPS_STATE + 0xfec)
/* FPS Unlock's word for Graphics Enhancements, this far before the phase:
 * the picture being drawn is one FPS Unlock draws again (rr_fps.c) */
#define RRA_GFX_SKIP_BACK    0x28
/* The seed of the game's random numbers: the BIOS's rand, which the Real
 * type's words give a seed of their own, in patch memory */
#define RRA_RAND_SEED        0x808cfff0
#define RRA_VIEW             0x801d9068
#define RRA_CAM_X            0x801d9068
#define RRA_CAM_Y            0x801d906c
#define RRA_CAM_Z            0x801d9070
#define RRA_CAM_YAW          0x801d907c
#define RRA_TRACK_MIRROR     0x801733b8
#define RRA_VIEW_MODE        0x8007c480
#define RRA_VIEW_CAR         0x8007c248
#define RRA_PLAYER           0x8007c258
#define RRA_PLAYER_RANK      0x8007c324
#define RRA_CARS             0x801e9250
#define RRA_RACE_END         0x801d75f8
#define RRA_FADE_WHITE       0x801d8358
#define RRA_REPLAY_END       0x801d77f0
#define RRA_REPLAY_WON       0x8012cf50
#define RRA_NAME_RING        0x801d35d8
#define RRA_NAME_LEAVES      0x80173138
#define RRA_FLY0             0x801d80bc
#define RRA_FLY1             0x801d3590
#define RRA_FLY2             0x801d8138
#define RRA_FLY10            0x801d7f5c
#define RRA_LIST             0x801d7810
#define RRA_ROWS             0x801d82d8
#define RRA_BLOCKS           0x801d82d0
#define RRA_SPAN3            0x80073124
#define RRA_SPAN4            0x8007b1bc
#define RRA_VIEWS16          0x801e91f0
#define RRA_COURSE           0x801e9210
/* The course chosen (16 bits): the race's course map is 1 for the first
 * three, 2 for the fourth, set at the race's tick 300 (the map before is 0,
 * whose zones reach less far) */
#define RRA_COURSE_SEL       0x8007c210
#define RRA_ZONES            0x80072a30
#define RRA_FAN              0x8005944c
#define RRA_GAL              0x80173148
#define RRA_GAL_COUNT        0x8012cfc8
#define RRA_GAL_BUFFER       0x801d7768
#define RRA_GAL_CLEAR        0x801d35c8

/* struct rr_fps (rr_fps.c) and struct rr_galaxian after it */
#define RRA_FPS_STATE        0x808c0000

/* The race handler's count after time is up at which it writes the
 * text on the screen */
#define RRA_TIMEUP           0xdf

/* The race handler's stack frame, which its tail from RRA_PAUSE_TRACK
 * returns through (rr_stubs.S's rr_draw_scene builds it) */
#define RRA_PAUSE_FRAME      0x30

/* The first libetc: VSync() keeps no count of vertical blanks (rr_oldetc.h).
 * RRA_VCOUNT and RRA_VSYNC_V are the patch's own words, at the end of
 * struct rr_fps's page, RRA_VSYNC_H the library's count of lines */
#define RRA_OLD_LIBETC 1

/* How far before the return of the game's call of SetFarColor after the
 * course's passes their two calls are (rr_gfx.c's rr_gfx_more) */
#define RRA_GFX_TRACK1_BACK  0x48
#define RRA_GFX_TRACK2_BACK  0x28

/* The game's depth shifts the far block of rr_gfx.c culls at (rr_gfx_cull.S) */
#ifdef __ASSEMBLER__
/* the branches after a car model's two distance tests and where the
 * two models' code meets again (rr_gfx_cull.S) */
#define RRA_LOD_SITES LOD 80021350, 80021710, 800217bc
#define RRA_CULL_SITES \
	CULL_CTX 80034334, $s2, $s2, $s0, 0x2642ffff ; \
	CULL_CTX 80034744, $s2, $s2, $s0, 0x2642ffff ; \
	CULL     80034904, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80034a14, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80034b7c, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80034c8c, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80034e00, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80034f94, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800350b8, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035234, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035334, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     800354a8, $v0, $v0, $v1, 0xae22002c ; \
	CULL     800356d8, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800359d4, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     80035b38, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035c38, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     80035dac, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035f4c, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80036234, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     80036378, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80036488, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     800365fc, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80036894, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 80036b9c, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     80036dd8, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 800370d4, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     800372c8, $v0, $v0, $v1, 0xae22002c ; \
	CULL_OTZ 8004263c, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 80042834, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 800438f8, $v0, $v1, $v0, 0x2443ffff
#endif

/* Fast I/O and Skip Galaxian Minigame at Start (rr_fio.c, rr_skip.S):
 * the calls the loading routine fetches a file's sectors and asks how
 * many are still to come with (CdRead, CdReadSync), the game played
 * while the disc loads (its frame and its frame's end), the pad as the
 * load reads it for START, and the ticks that game is given by the drive
 * on a console from its first to the title, measured from a boot
 * through the drive: what Fast I/O gives it too */
#define RRA_CDREAD           0x80051f8c
#define RRA_CDREADSYNC       0x80051cac
#define RRA_GAL_FRAME        0x8002e528
#define RRA_GAL_FRAME_END    0x8002e490
#define RRA_GAL_PAD          0x801d35ae
#define RRA_GAL_DRIVE_TICKS  851
/* This disc's load has no last loop (rr_fio.c's rr_fio_wait): the call
 * after the last file, in place of which Fast I/O makes the wait, and
 * the load's last call of the game's frame, its end's 8 bytes on */
#define RRA_GAL_WAIT_AFTER   0x80015cd4
#define RRA_GAL_LAST_FRAME   0x800329f4

/* Widescreen (rr_ws.c): the modes whose pictures are a race's (the race,
 * its demo and its replay), and the race's list: DrawOTag's start and
 * the table's from the frame, the table's places (704 from its +0x70),
 * and the HUD's places, the last two (the game's own pictures put it in
 * the one but last, FPS Unlock's pictures between ticks in both) */
#define RRA_WS_RACE_MODES    1, 9, 29
#define RRA_WS_LISTS         {0x70u, 0x70u, 0x2c0u, 2u, {0x2beu, 0x2bfu, 0u}}

#endif
