/* Ridge Racer (USA), SCUS-94300: the game's addresses the Ridge Racer patches use. Plain
 * numbers: the C code and the assembly both include it (build.sh) */
#ifndef RR_RR_SCUS94300_H
#define RR_RR_SCUS94300_H

/* The one routine the game loads a file with: a CdlFILE (its position on
 * the disc in binary coded decimal, then its length) and where it goes.
 * RR_LOADFILE_FRAME is the first word of it, which Fast I/O writes over
 * and its code runs in its place */
#define RRA_LOADFILE         0x800328a8
#define RR_LOADFILE_FRAME    -0x28

/* Code the patches call */
#define RRA_VSYNC            0x8004e824
#define RRA_PADREAD          0x8002e0bc
#define RRA_CDTICK           0x8003a07c
#define RRA_SOUNDTICK        0x8003a7f8
#define RRA_CLEAROTAG        0x800418bc
#define RRA_DRAWOTAG         0x80041a48
#define RRA_DRAWSYNC         0x80041538
#define RRA_PUTDRAWENV       0x80041ab8
#define RRA_PUTDISPENV       0x80041c10
#define RRA_RAND             0x80040fb0
#define RRA_SINE             0x80048e54
#define RRA_SETROTMATRIX     0x80047324
#define RRA_SETFARCOLOR      0x80046734
#define RRA_RACESIGNS        0x8002952c
#define RRA_VIEWMATRIX       0x80017f84
#define RRA_CARDRAW          0x80020bb0
#define RRA_ROTATEX          0x80017e40
#define RRA_ROTATEY          0x80017eac
#define RRA_ROTATEZ          0x80017f18
#define RRA_RACEHUD          0x8001a9a4
#define RRA_TRACKDRAW        0x800125e0
#define RRA_ROADSIDEDRAW     0x80015b90
#define RRA_SCENERYDRAW      0x800129e0
#define RRA_LEADERDRAW       0x8002559c
#define RRA_EFFECTSDRAW      0x80018358
#define RRA_DEMOTITLES       0x8002ab18
#define RRA_REPLAYRESULT     0x80029e10
#define RRA_SCREENFADE       0x8002a100
#define RRA_TIMEUPTEXT       0x80029a5c
#define RRA_CARSDRAW         0x80025528
#define RRA_CREDITS          0x8003f5c0
#define RRA_WINDOW           0x800292e8
#define RRA_FACESBACK        0x8001abb4
#define RRA_BACKSIGN         0x80029920
#define RRA_STREAM           0x80037a40
#define RRA_NAMERING         0x8003b65c
#define RRA_NAMEBACK         0x80019334
#define RRA_GALAXIANGAME     0x8002d2b0
#define RRA_CELLZONE         0x80015254
#define RRA_CELLSDRAW        0x800123b0
#define RRA_PASS0            0x80034038

/* The mode handlers */
#define RRA_RACEHANDLER      0x800143cc
#define RRA_NAMEHANDLER      0x8003bc4c
#define RRA_DEMOHANDLER      0x8002ae20
#define RRA_REPLAYHANDLER    0x8002b074
#define RRA_ENDINGHANDLER    0x8003f6b8

/* Routines the handlers call that the patch leaves out, and where the race handler draws a paused race from the course on */
#define RRA_TRACK1_FN        0x800340cc
#define RRA_TRACK2_FN        0x800344e8
#define RRA_SCENERY1_FN      0x80036778
#define RRA_SCENERY2_FN      0x800158e8
#define RRA_PAUSE_TRACK      0x800146bc

/* What the game keeps */
#define RRA_VCOUNT           0x8007961c
#define RRA_VSYNC_V          0x80079660
#define RRA_VSYNC_H          0x8007965c
#define RRA_FRAME_WAIT       0x80130cf0
#define RRA_FRAME_BUF        0x80130ea4
#define RRA_FRAME0           0x80131114
#define RRA_GAME_MODE        0x801d6d28
#define RRA_RACE_PAUSED      0x801db000
#define RRA_RACE_STATE       0x801dcb7c
#define RRA_RACE_FRAME       0x80176ae4
/* The Real type's tick phase (rr_scus94300_real_code.h): the last word of
 * the FPS code's state */
#define RRA_REAL_PHASE       (RRA_FPS_STATE + 0xffc)
/* FPS Unlock's word for Graphics Enhancements, this far before the phase:
 * the picture being drawn is one FPS Unlock draws again (rr_fps.c) */
#define RRA_GFX_SKIP_BACK    0x28
/* The seed of the game's random numbers: the BIOS's rand, which the Real
 * type's words give a seed of their own, in patch memory */
#define RRA_RAND_SEED        0x808cfff0
#define RRA_VIEW             0x801dcb84
#define RRA_CAM_X            0x801dcb84
#define RRA_CAM_Y            0x801dcb88
#define RRA_CAM_Z            0x801dcb8c
#define RRA_CAM_YAW          0x801dcb98
#define RRA_TRACK_MIRROR     0x80176bf8
#define RRA_VIEW_MODE        0x800803bc
#define RRA_VIEW_CAR         0x80080180
#define RRA_PLAYER           0x80080194
#define RRA_PLAYER_RANK      0x80080260
#define RRA_CARS             0x801ece34
#define RRA_RACE_END         0x801dae2c
#define RRA_FADE_WHITE       0x801dbbac
#define RRA_REPLAY_END       0x801db020
#define RRA_REPLAY_WON       0x80130e8c
#define RRA_NAME_RING        0x801d6e0c
#define RRA_NAME_LEAVES      0x80176904
#define RRA_FLY0             0x801db910
#define RRA_FLY1             0x801d6dc4
#define RRA_FLY2             0x801db98c
#define RRA_FLY10            0x801db7b0
#define RRA_LIST             0x801db060
#define RRA_ROWS             0x801dbb2c
#define RRA_BLOCKS           0x801dbb24
#define RRA_SPAN3            0x80070a34
#define RRA_SPAN4            0x8007f0f4
#define RRA_VIEWS16          0x801ecd60
#define RRA_COURSE           0x801ecd80
/* The course chosen (16 bits): the race's course map is 1 for the first
 * three, 2 for the fourth, set at the race's tick 300 (the map before is 0,
 * whose zones reach less far) */
#define RRA_COURSE_SEL       0x80080148
#define RRA_ZONES            0x80070348
#define RRA_FAN              0x80056d64
#define RRA_GAL              0x80176920
#define RRA_GAL_COUNT        0x80130f0c
#define RRA_GAL_BUFFER       0x801daf98
#define RRA_GAL_CLEAR        0x801d6dfc

/* struct rr_fps (rr_fps.c) and struct rr_galaxian after it */
#define RRA_FPS_STATE        0x801f8000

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
#define RRA_LOD_SITES LOD 80020c74, 80021038, 800210e4
#define RRA_CULL_SITES \
	CULL_CTX 800343b0, $s2, $s2, $s0, 0x2642ffff ; \
	CULL_CTX 800347c0, $s2, $s2, $s0, 0x2642ffff ; \
	CULL     80034980, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80034a90, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80034bf8, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80034d08, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80034e7c, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035010, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035134, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     800352b0, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800353b0, $t1, $v1, $s1, 0x2522ffff ; \
	CULL     80035524, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035754, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035a50, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     80035bb4, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80035cb4, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     80035e28, $v0, $v0, $v1, 0xae22002c ; \
	CULL     80035fc8, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 800362b0, $s0, $s0, $s1, 0x2602ffff ; \
	CULL     800363f4, $v0, $v0, $v1, 0xae22002c ; \
	CULL_CTX 80036504, $t0, $v1, $s1, 0x2502ffff ; \
	CULL     80036678, $v0, $v0, $v1, 0xae22002c ; \
	CULL     8003690c, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 80036c14, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     80036e50, $v0, $v0, $v1, 0xae02002c ; \
	CULL_CTX 8003714c, $s1, $s1, $s0, 0x2622ffff ; \
	CULL     80037340, $v0, $v0, $v1, 0xae22002c ; \
	CULL_OTZ 80046c1c, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 80046e14, $v0, $v1, $v0, 0x2443ffff ; \
	CULL_OTZ 80047598, $v0, $v1, $v0, 0x2443ffff
#endif

#endif

/* The call the loading routine fetches a file's sectors with, which is
 * the one thing of its the core does instead (rr_fio.c). Everything
 * else it does it still does: the game it plays while it loads, drawn
 * and stepped by it, the position it sets and the wait that follows */
#define RRA_CDREAD           0x8004a7c8

/* The routine the loading asks how many sectors are still to come with
 * (CdReadSync). After a read the core did, it is answered for once by
 * rr_fio.c: libcd was never told of that read, so its own answer would
 * be that the read before it has timed out, and it would start that one
 * again through the drive */
#define RRA_CDREADSYNC       0x8004a7a8

/* The game played while the disc loads: its frame (drawn into the buffer
 * not on the screen) and its wait for the frame's end, which every step
 * of the load calls, the count of its ticks (the first word of what
 * RRA_GAL points at), and the pad as the load's last loop reads it for
 * START. rr_skip.S and rr_fio.c */
#define RRA_GAL_FRAME        0x8002de6c
#define RRA_GAL_FRAME_END    0x8002ddd4
#define RRA_GAL_PAD          0x801d6de2
/* The ticks that game is given by the drive on a console, from its
 * first to the title: what Fast I/O gives it too */
#define RRA_GAL_DRIVE_TICKS  850

/* Widescreen (rr_ws.c): the modes whose pictures are a race's (the race,
 * its demo and its replay), and the race's list: DrawOTag's start and
 * the table's from the frame, the table's places (704 from its +0x70),
 * and the HUD's places, the last two (the game's own pictures put it in
 * the one but last, FPS Unlock's pictures between ticks in both) */
#define RRA_WS_RACE_MODES    1, 9, 29
#define RRA_WS_LISTS         {0x70u, 0x70u, 0x2c0u, 2u, {0x2beu, 0x2bfu, 0u}}
