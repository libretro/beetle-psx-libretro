/* ---- Ridge Racer Revolution (USA), SLUS-00214 --------------------------
 *
 * FPS Unlock, as Ridge Racer's: a race, the race the title screen gives
 * way to, a replay and the drive under the credits are drawn at every
 * vertical blank of a console running at 60, 90 or 120 of them a second,
 * the cars, the things flying over the course and the view in between
 * where a tick found them and where it left them. rrr_fps.c is
 * the code and says how.
 *
 * The writes point the game at that code: every call of VSync(); the
 * loop's wait for the frame's end; its reading of the pad, its ticks of
 * the CD, the music and the time played, its call of the mode's handler
 * and its work on the course's data; the handlers' calls that draw (the
 * course, what stands by it, the cars, the rear-view mirror, the flying
 * things, the gauges, the board held up at the start and what is written
 * on the screen), with the views' settings and their drawing of the
 * player's car; and three rotations that go by the tick's count. */
#include "rrr_fps_code.h"
#include "rrr_gal_code.h"
/* Fast I/O: the game's files brought in from the disc image in one call,
 * in place of the first word of each of the two routines it loads a file
 * with. rrr_fio.c is the code and says how */
#include "rrr_fio_code.h"
/* The Real FPS type (real/real_slus00214.py): the race's logic for a tick
 * a field, its phase in the FPS code's state */
#include "rrr_slus00214_real_code.h"
typedef char rrr_real_phase_fits[
   RRR_REAL_PHASE == RRR_FPS_STATE + 0x17FCu ? 1 : -1];

#define RRR_VSYNC    JAL(RRR_FPS_CODE + 0x00)
#define RRR_WAIT     JAL(RRR_FPS_CODE + 0x08)
#define RRR_PAD      JAL(RRR_FPS_CODE + 0x10)
#define RRR_CD       JAL(RRR_FPS_CODE + 0x18)
#define RRR_MUSIC    JAL(RRR_FPS_CODE + 0x20)
#define RRR_TIME     JAL(RRR_FPS_CODE + 0x28)
#define RRR_DISPATCH JAL(RRR_FPS_CODE + 0x30)
#define RRR_SPIN     JAL(RRR_FPS_CODE + 0x38)
#define RRR_SWING    JAL(RRR_FPS_CODE + 0x40)
#define RRR_ROTOR    JAL(RRR_FPS_CODE + 0x48)
#define RRR_STREAM   JAL(RRR_FPS_CODE + 0x50)
/* the calls that draw, in the order of rr_calls in rrr_fps.c */
#define RRR_CALL(i)  JAL(RRR_FPS_CODE + 0x58 + 8 * (i))
#define RRR_VIEW          RRR_CALL(0)
#define RRR_CAR           RRR_CALL(1)
#define RRR_CAR_LIT       RRR_CALL(2)
#define RRR_GAUGES        RRR_CALL(3)
#define RRR_FADE          RRR_CALL(4)
#define RRR_TIME_UP       RRR_CALL(5)
#define RRR_COURSE        RRR_CALL(6)
#define RRR_ROADSIDE      RRR_CALL(7)
#define RRR_CARS          RRR_CALL(8)
#define RRR_MIRROR        RRR_CALL(9)
#define RRR_FLYER_B       RRR_CALL(10)
#define RRR_FLYER_C       RRR_CALL(11)
#define RRR_FLYER_A       RRR_CALL(12)
#define RRR_TICKER        RRR_CALL(13)
#define RRR_WINDOW        RRR_CALL(14)
#define RRR_LOGO          RRR_CALL(15)
#define RRR_REPLAY_CARS   RRR_CALL(16)
#define RRR_REPLAY_TEXT   RRR_CALL(17)
#define RRR_CREDITS       RRR_CALL(18)
#define RRR_CREDITS_CARS  RRR_CALL(19)
#define RRR_BOARD         RRR_CALL(20)
#define RRR_BANNER        RRR_CALL(21)
/* after the calls */
/* rrr_gal.c's, in patch memory; the entry here that it took the place
 * of (after the 22 calls) is left to what was in it when a state was
 * made */
#define RRR_GALAXIAN JAL(RRR_GAL_WAIT)
/* jal VSync */
#define RRR_OLD      0x0C018E79u

static const patch_manager_write_t slus00214_fps_writes[] = {
   /* the loop: CD, music, time played, handler, wait (the VSync(0) after
    * it goes), pad */
   {0x80019C68u, RRR_CD, 0x0C00F3A3u},
   {0x80019C70u, RRR_MUSIC, 0x0C009384u},
   {0x80019C78u, RRR_TIME, 0x0C00F636u},
   {0x80019D00u, RRR_STREAM, 0x0C00C708u},
   {0x80019CC4u, RRR_DISPATCH, 0x0040F809u},
   {0x80019E10u, RRR_WAIT, 0x0C018E79u},
   {0x80019E30u, 0x00000000u, 0x0C018E79u},
   {0x80019E68u, RRR_PAD, 0x0C010065u},
   /* what turns by the tick's count beside the course and over it */
   {0x8003753Cu, RRR_SPIN, 0x0C0149F7u},
   {0x80037BB4u, RRR_SWING, 0x0C017973u},
   {0x8003456Cu, RRR_ROTOR, 0x0C0149DBu},
   /* the handlers' calls that draw, and the views' settings and cars */
   {0x8002C0FCu, RRR_VIEW, 0x0C014A2Fu},
   {0x8002CDACu, RRR_VIEW, 0x0C014A2Fu},
   {0x8002CF44u, RRR_VIEW, 0x0C014A2Fu},
   {0x8002D058u, RRR_VIEW, 0x0C014A2Fu},
   {0x8002D1D8u, RRR_VIEW, 0x0C014A2Fu},
   {0x8002D4C0u, RRR_VIEW, 0x0C014A2Fu},
   {0x8003C47Cu, RRR_VIEW, 0x0C014A2Fu},
   {0x8002C154u, RRR_CAR, 0x0C006D98u},
   {0x8002CE20u, RRR_CAR, 0x0C006D98u},
   {0x8002D4FCu, RRR_CAR, 0x0C006D98u},
   {0x8003C4D4u, RRR_CAR, 0x0C006D98u},
   {0x8002C13Cu, RRR_CAR_LIT, 0x0C00ECB6u},
   {0x8002CE08u, RRR_CAR_LIT, 0x0C00ECB6u},
   {0x8002D4E4u, RRR_CAR_LIT, 0x0C00ECB6u},
   {0x8003C4BCu, RRR_CAR_LIT, 0x0C00ECB6u},
   {0x800244E0u, RRR_GAUGES, 0x0C004E4Bu},
   {0x80024484u, RRR_FADE, 0x0C00645Eu},
   {0x800272E4u, RRR_FADE, 0x0C00645Eu},
   {0x800313C8u, RRR_FADE, 0x0C00645Eu},
   {0x800244D0u, RRR_TIME_UP, 0x0C00BB24u},
   {0x800244F0u, RRR_COURSE, 0x0C010C8Cu},
   {0x80052720u, RRR_COURSE, 0x0C010C8Cu},
   {0x8002721Cu, RRR_COURSE, 0x0C010C8Cu},
   {0x800313E0u, RRR_COURSE, 0x0C010C8Cu},
   {0x800244F8u, RRR_ROADSIDE, 0x0C008438u},
   {0x80052728u, RRR_ROADSIDE, 0x0C008438u},
   {0x80027224u, RRR_ROADSIDE, 0x0C008438u},
   {0x800313E8u, RRR_ROADSIDE, 0x0C008438u},
   {0x80024508u, RRR_CARS, 0x0C007CD7u},
   {0x80052730u, RRR_CARS, 0x0C007CD7u},
   {0x80024510u, RRR_MIRROR, 0x0C012854u},
   {0x80024560u, RRR_FLYER_B, 0x0C00D0F7u},
   {0x80024568u, RRR_FLYER_C, 0x0C00D36Du},
   {0x80024570u, RRR_FLYER_A, 0x0C00D4D5u},
   {0x80031430u, RRR_FLYER_A, 0x0C00D4D5u},
   {0x800245A4u, RRR_TICKER, 0x0C00E8DCu},
   {0x80052738u, RRR_TICKER, 0x0C00E8DCu},
   {0x80027234u, RRR_TICKER, 0x0C00E8DCu},
   {0x80031438u, RRR_TICKER, 0x0C00E8DCu},
   {0x800247BCu, RRR_WINDOW, 0x0C00B7DEu},
   {0x80052744u, RRR_LOGO, 0x0C011D75u},
   {0x8002722Cu, RRR_REPLAY_CARS, 0x0C007CFFu},
   {0x80027244u, RRR_REPLAY_TEXT, 0x0C0120ABu},
   {0x800313D8u, RRR_CREDITS, 0x0C00C2F7u},
   {0x800313F0u, RRR_CREDITS_CARS, 0x0C007D11u},
   {0x80023C20u, RRR_BOARD, 0x0C00BF68u},
   {0x80023D34u, RRR_BOARD, 0x0C00BF68u},
   {0x8002436Cu, RRR_BANNER, 0x0C00BAD4u},
   /* VSync() */
   {0x80018424u, RRR_VSYNC, RRR_OLD}, {0x80025940u, RRR_VSYNC, RRR_OLD},
   {0x80029E8Cu, RRR_VSYNC, RRR_OLD}, {0x80029F1Cu, RRR_VSYNC, RRR_OLD},
   {0x80029F30u, RRR_VSYNC, RRR_OLD}, {0x80029FA8u, RRR_GALAXIAN, RRR_OLD},
   {0x8002A28Cu, RRR_VSYNC, RRR_OLD}, {0x8002A2A0u, RRR_VSYNC, RRR_OLD},
   {0x8002DA84u, RRR_VSYNC, RRR_OLD}, {0x80031C54u, RRR_VSYNC, RRR_OLD},
   {0x80031CDCu, RRR_VSYNC, RRR_OLD}, {0x80059BB4u, RRR_VSYNC, RRR_OLD},
   {0x80059BECu, RRR_VSYNC, RRR_OLD}, {0x80060248u, RRR_VSYNC, RRR_OLD},
   {0x80060280u, RRR_VSYNC, RRR_OLD}, {0x800603FCu, RRR_VSYNC, RRR_OLD},
   {0x80060430u, RRR_VSYNC, RRR_OLD}, {0x80060798u, RRR_VSYNC, RRR_OLD},
   {0x800607E4u, RRR_VSYNC, RRR_OLD}, {0x80060C04u, RRR_VSYNC, RRR_OLD},
   {0x80060C6Cu, RRR_VSYNC, RRR_OLD}, {0x80060CC4u, RRR_VSYNC, RRR_OLD},
   {0x80060E2Cu, RRR_VSYNC, RRR_OLD}, {0x80060F08u, RRR_VSYNC, RRR_OLD},
   {0x80061250u, RRR_VSYNC, RRR_OLD}, {0x800612F0u, RRR_VSYNC, RRR_OLD},
   {0x8006132Cu, RRR_VSYNC, RRR_OLD}
};

/* The code's setting is loops a tick: vertical blanks in two fields, as
 * Ridge Racer's. A Real at the console's rate and 60: a tick of the race
 * a field, the whole of it in each, at a CPU clock of 270% */
static const patch_manager_value_t slus00214_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "60fps",     2, 0,   60000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "90fps",     3, 0,   90000,  340, 2},
   {"119.65", "119.65fps", 4, 120, 0,      450, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 450, 2},
   {"120",    "120fps",    4, 0,   120000, 450, 2}
};

/* The first version, in memory the program clears as it starts; the
 * second, without Galaxian */
static const uint32_t slus00214_fps_old_code[] = {
   0x801F4000u, 0x801FC800u
};

/* The waits the interpreter passes the turns of */
/* libetc's VSync(): its wait for the count of vertical blanks, given up
 * after its turns */
static const uint32_t slus00214_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x2484224Cu,
   0x0C010018u, 0x00000000u, 0x0C015864u, 0x00002021u, 0x34040003u,
   0x0C015880u, 0x00002821u, 0x08018EEEu, 0x00000000u, 0x3C028007u,
   0x8C426A58u, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t slus00214_loops[] = {
   {0x80063B54u, slus00214_loop_vsync, COUNT(slus00214_loop_vsync)}
};

static const patch_manager_shared_t slus00214_waits = {
   slus00214_loops, COUNT(slus00214_loops)
};

static const patch_manager_shared_t *const slus00214_shared[] = {
   &slus00214_waits
};


/* Graphics Enhancements, as Ridge Racer's: the course, what stands by it
 * and the other cars drawn twice as far, the cars' detailed models twice
 * as far. rrr_gfx.c is the code and says how. The writes: the
 * course routine's calls that make its list and that put the game's
 * stack back after it draws (FPS Unlock's words call the routine itself,
 * and are left alone), the cars' model distances, and the game's depth
 * culls */
#include "rrr_gfx_code.h"

static const patch_manager_write_t slus00214_gfx_writes[] = {
   {0x80043248u, JAL(RRR_GFX_CODE), 0x0C010BDFu},
   {0x80043274u, JAL(RRR_GFX_MORE), 0x0C01103Au},
   /* a car's model by its distance from the camera (the two distances
    * summed): the whole one to 0xd00, the simple one to 0x2500, none
    * past it; in the routine for the race and in the one for the
    * replays. Twice as far */
   {0x8001B778u, 0x28621A00u, 0x28620D00u},
   {0x8001BD4Cu, 0x28624A00u, 0x28622500u},
   {0x8003B3D8u, 0x28621A00u, 0x28620D00u},
   {0x8003BC70u, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rrr_gfx_cull.S) */
   {0x8001B77Cu, J(RRR_GFX_LOD_FULL_8001B77C), 0x10400173u},
   {0x8001BD50u, J(RRR_GFX_LOD_SIMPLE_8001BD50), 0x10400027u},
   {0x8001BDF0u, J(RRR_GFX_LOD_DONE_8001BDF0), 0x12C00003u},
   {0x8003B3DCu, J(RRR_GFX_LOD_FULL_8003B3DC), 0x10400224u},
   {0x8003BC74u, J(RRR_GFX_LOD_SIMPLE_8003BC74), 0x1040007Fu},
   {0x8003BE74u, J(RRR_GFX_LOD_DONE_8003BE74), 0x12E00003u},
   /* the place in the ordering table a depth gives, which in the far
    * block leaves out what the game draws itself
    * (rrr_gfx_cull.S) */
   {0x80053064u, J(RRR_GFX_CULL_80053064), 0x2443FFFFu},
   {0x800532BCu, J(RRR_GFX_CULL_800532BC), 0x2443FFFFu},
   {0x80053508u, J(RRR_GFX_CULL_80053508), 0x2443FFFFu},
   {0x80053BCCu, J(RRR_GFX_CULL_80053BCC), 0x2443FFFFu},
   {0x80053F60u, J(RRR_GFX_CULL_80053F60), 0x2443FFFFu},
   {0x80054144u, J(RRR_GFX_CULL_80054144), 0x2443FFFFu},
   {0x8005439Cu, J(RRR_GFX_CULL_8005439C), 0x2443FFFFu},
   {0x80054564u, J(RRR_GFX_CULL_80054564), 0x2443FFFFu},
   {0x8005488Cu, J(RRR_GFX_CULL_8005488C), 0x2443FFFFu},
   {0x80054B50u, J(RRR_GFX_CULL_80054B50), 0x2443FFFFu},
   {0x80054D40u, J(RRR_GFX_CULL_80054D40), 0x2443FFFFu},
   {0x80054FE4u, J(RRR_GFX_CULL_80054FE4), 0x2443FFFFu},
   {0x8005519Cu, J(RRR_GFX_CULL_8005519C), 0x2443FFFFu},
   {0x80055534u, J(RRR_GFX_CULL_80055534), 0x2443FFFFu},
   {0x80055798u, J(RRR_GFX_CULL_80055798), 0x2443FFFFu},
   {0x8005595Cu, J(RRR_GFX_CULL_8005595C), 0x2443FFFFu},
   {0x80055C94u, J(RRR_GFX_CULL_80055C94), 0x2443FFFFu},
   {0x80055F44u, J(RRR_GFX_CULL_80055F44), 0x2443FFFFu}
};

/* Where earlier versions of the code were kept: the first made the
 * cells' list anew each picture, the second did not tell the core its
 * far block's scale (PATCH_MANAGER_GEOMETRY_SCALE_PORT), the third drew
 * every cell again in its far block, the fourth put its primitives in
 * the game's own buffer and drew the cars' farther models in the game's
 * time, the fifth reached 14 cells from the camera, the sixth every
 * zone */
static const uint32_t slus00214_gfx_old_code[] = {
   0x80888000u, 0x80890000u, 0x80898000u, 0x808A0000u, 0x808A8000u,
   0x808B0000u
};

/* The setting is the zones either way of the camera's that are drawn
 * (rrr_gfx.c's rrr_gfx_less has the places with fewer). The GPU's own
 * clock: what the patch draws more is read from patch
 * memory (rrr_gfx.c's buffers), which takes none of the GPU's time, so a
 * race waits for its pictures as it does without the patch */
static const patch_manager_value_t slus00214_gfx_values[] = {
   {"enabled", "ON", 4, 0, 0, 0, 0, 0, 0}
};

/* Geometry Correction: what the game copies a polygon's corners with
 * keeps them known for the vertices they are, as Wipeout's and Ridge
 * Racer's: wipeout/gen_geom.py says how, and makes the code and the
 * writes */
#include "rrr_geom_code.h"

static const patch_manager_value_t slus00214_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

static const patch_manager_group_t slus00214_fps_groups[] = {
   {slus00214_real_writes, COUNT(slus00214_real_writes), {0u, 0u},
      rrr_real_code, RRR_REAL_CODE, COUNT(rrr_real_code), 1}
};

/* jal CdRead: the one call of the two loading routines the core does
 * instead, which the routines still make with their own stack in place
 * and their CdlFILE on it */
#define RRR_FIO_CDREAD_OLD 0x0C017E66u

/* jal CdReadSync: each routine's asking how many sectors are still to
 * come, answered once after a read the core did */
#define RRR_FIO_CDSYNC_OLD 0x0C017E5Eu

static const patch_manager_write_t slus00214_fio_writes[] = {
   {0x8003C700u, JAL(RRR_FIO_CODE), RRR_FIO_CDREAD_OLD},
   {0x8003C7C4u, JAL(RRR_FIO_CODE), RRR_FIO_CDREAD_OLD},
   {0x8003C71Cu, JAL(RRR_FIO_CODE + 0x08), RRR_FIO_CDSYNC_OLD},
   {0x8003C7D0u, JAL(RRR_FIO_CODE + 0x08), RRR_FIO_CDSYNC_OLD},
   /* libcd's own read of a sector of the disc's directory (0x80062064),
    * the same two calls with its position at the same place on its
    * stack: the first file looked for has the volume descriptor, the
    * path table and the directory read */
   {0x800620A0u, JAL(RRR_FIO_CODE), RRR_FIO_CDREAD_OLD},
   {0x800620ACu, JAL(RRR_FIO_CODE + 0x08), RRR_FIO_CDSYNC_OLD},
   /* jal 0x8004deec: the drawing of the screen before a race, which
    * the race is loaded in place of */
   {0x8004DFDCu, JAL(RRR_FIO_CODE + 0x10), 0x0C0137BBu},
   /* jal _bu_init as the game starts, kept for the first thing it does
    * with a card: jal 0x8003fa78 in each of its two card routines */
   {0x8003D8B0u, JAL(RRR_FIO_CODE + 0x18), 0x0C015C20u},
   {0x8003F9BCu, JAL(RRR_FIO_CODE + 0x20), 0x0C00FE9Eu},
   {0x8003FA30u, JAL(RRR_FIO_CODE + 0x20), 0x0C00FE9Eu}
};

/* The boot file's load of the game's executable (0x80081304): its two
 * calls of CdRead (jal 0x80086000), for the executable's first sector
 * and for the rest of it, and the CdReadSync after each (jal
 * 0x80085fe0), as the game's own above */
#include "rrr_boot_code.h"
static const patch_manager_write_t slus00214_boot_writes[] = {
   {0x80081370u, JAL(RRR_BOOT_CODE), 0x0C021800u},
   {0x8008143Cu, JAL(RRR_BOOT_CODE), 0x0C021800u},
   {0x80081380u, JAL(RRR_BOOT_CODE + 0x08), 0x0C0217F8u},
   {0x8008144Cu, JAL(RRR_BOOT_CODE + 0x08), 0x0C0217F8u},
   /* its libcd's read of a sector of the directory (0x80088908) */
   {0x80088944u, JAL(RRR_BOOT_CODE), 0x0C021800u},
   {0x80088950u, JAL(RRR_BOOT_CODE + 0x08), 0x0C0217F8u}
};

/* Fast I/O is in two programs, the boot file and the game it loads,
 * each in memory without the other: a group for each, with its code,
 * and no words of the patch's own */
static const patch_manager_group_t slus00214_fio_groups[] = {
   {slus00214_fio_writes, COUNT(slus00214_fio_writes), {0u, 0u},
      rrr_fio_code, RRR_FIO_CODE, COUNT(rrr_fio_code), 0},
   {slus00214_boot_writes, COUNT(slus00214_boot_writes), {0u, 0u},
      rrr_boot_code, RRR_BOOT_CODE, COUNT(rrr_boot_code), 0}
};

/* Skip Galaga '88 Minigame at Start: the game played while the disc
 * loads is left out while Fast I/O brings the files (rrr_skip.S). The
 * load's calls of that game's frame (jal 0x8002a014) and of its frame's
 * end (jal 0x80029f14), every one of them but the frame its start
 * draws; the call that turns the screen on with that frame on it (jal
 * SetDispMask at 0x8002A284), which the title does for itself; the two
 * words the load first reads the pad with once
 * the files are in (lui v0, 0x801e; lhu v0, -0x2e1a(v0)); and the two it
 * reads the game's state with as it waits for the end to be played out
 * (lui v0, 0x801e; lw v0, -0x1cec(v0)) */
#include "rrr_skip_code.h"
#define RRR_SKIP_FRAME_OLD 0x0C00A805u
#define RRR_SKIP_END_OLD   0x0C00A7C5u
static const patch_manager_write_t slus00214_skip_writes[] = {
   {0x8003C6C8u, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C6E8u, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C708u, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C734u, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C948u, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C97Cu, JAL(RRR_SKIP_CODE), RRR_SKIP_FRAME_OLD},
   {0x8003C6D0u, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C6F0u, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C710u, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C73Cu, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C950u, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C984u, JAL(RRR_SKIP_CODE + 0x08), RRR_SKIP_END_OLD},
   {0x8003C914u, JAL(RRR_SKIP_CODE + 0x10), 0x3C02801Eu},
   {0x8003C918u, 0x00000000u, 0x9442D1E6u},
   {0x8003C98Cu, JAL(RRR_SKIP_CODE + 0x18), 0x3C02801Eu},
   {0x8003C990u, 0x00000000u, 0x8C42E314u},
   {0x8002A284u, JAL(RRR_SKIP_CODE + 0x20), 0x0C015D40u}
};

/* Widescreen: Ridge Racer's code (rr/rr_ws.c) for this version: the
 * game's loop's first ClearOTag, that of the game played while it loads,
 * and DrawOTag's call of the GPU's driver */
#include "rrr_ws_code.h"

static const patch_manager_write_t slus00214_ws_writes[] = {
   {0x80019C4Cu, RR_WS_CLEAR(RRR_WS_CODE),    JAL(0x800579A8u)},
   {0x8002A094u, RR_WS_GALCLEAR(RRR_WS_CODE), JAL(0x800579A8u)},
   {0x80057ADCu, RR_WS_OTAG(RRR_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t slus00214_patches[] = {
   {
      BEETLE_OPT(patch_slus00214_fps),
      "FPS Unlock",
      "Draws races, replays, the title demo, the credits and the game "
      "played while it loads at up to 120 fps at the game's own speed: "
      "cars, camera and the rear-view mirror "
      "move every frame between the game's 30 steps a second, and the "
      "controls are read as often as before. 59.83 and 119.65 are the "
      "console's own rate and twice it; 60, 90, 119.88 and 120 are exact, "
      "for a display at that rate, the game up to 0.3% faster. The CPU "
      "runs at no less than 230%, 340% or 450%, the GPU's rasterizer "
      "at 2x or 4x.",
      slus00214_fps_values,
      slus00214_fps_writes,
      rrr_fps_code,
      RRR_FPS_CODE,
      RRR_FPS_STATE,
      RRR_FPS_STATE,
      slus00214_fps_old_code,
      COUNT(slus00214_fps_old_code),
      COUNT(rrr_fps_code),
      RRR_FPS_STATE_WORDS,
      COUNT(slus00214_fps_values),
      COUNT(slus00214_fps_writes),
      rrr_gal_code,
      RRR_GAL_CODE,
      COUNT(rrr_gal_code),
      PATCH_MANAGER_FPS_TYPE, NULL, 0,
      NULL, slus00214_shared, COUNT(slus00214_shared),
      slus00214_fps_groups, COUNT(slus00214_fps_groups)
   },
   {
      BEETLE_OPT(patch_slus00214_opt),
      "Code Optimizations",
      CO_INFO_SLUS00214,
      pm_on_values,
      NULL,
      NULL,
      0, 0, 0,
      NULL, 0,
      0, 0,
      COUNT(pm_on_values),
      0,
      NULL, 0, 0,
      0, NULL, 0,
      "enabled",
      slus00214_shared,
      COUNT(slus00214_shared)
   },
   {
      BEETLE_OPT(patch_slus00214_gfx),
      "Graphics Enhancements",
      "Draws the course, the scenery and the other cars twice as far "
      "ahead, and shows the cars' detailed models twice as far, so less "
      "appears from nowhere a short way before the car.",
      slus00214_gfx_values,
      slus00214_gfx_writes,
      rrr_gfx_code,
      RRR_GFX_CODE,
      RRR_GFX_STATE,
      RRR_GFX_STATE + 4,
      slus00214_gfx_old_code,
      COUNT(slus00214_gfx_old_code),
      COUNT(rrr_gfx_code),
      RRR_GFX_STATE_WORDS,
      COUNT(slus00214_gfx_values),
      COUNT(slus00214_gfx_writes),
      NULL, 0, 0,
      /* its far block's ordering table, in what it keeps, is in the
       * game's picture: a savestate from an earlier version goes on with
       * it rather than clear it under the picture being drawn */
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_slus00214_geometry),
      "Geometry Correction",
      "Polygons at their exact positions and textures in perspective. "
      "Internal does it for this game alone at a fraction of PGXP's cost, "
      "and sets PGXP's own options aside while it is on; PGXP leaves it to "
      "PGXP's options.",
      slus00214_geometry_values,
      slus00214_geometry_writes,
      rrr_geom_code,
      RRR_GEOM_CODE,
      RRR_GEOM_PARAM,
      RRR_GEOM_PARAM,
      NULL, 0,
      COUNT(rrr_geom_code), 2,
      COUNT(slus00214_geometry_values),
      COUNT(slus00214_geometry_writes),
      NULL, 0, 0,
      0, NULL, 0,
      NULL,
      NULL, 0
   },
   {
      BEETLE_OPT(patch_slus00214_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      NULL,
      NULL,
      0,
      RRR_FIO_STATE,
      RRR_FIO_STATE,
      NULL,
      0,
      0,
      0,
      COUNT(pm_on_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_IMAGE_READ,
      NULL, 0,
      "enabled",
      NULL, 0,
      slus00214_fio_groups, COUNT(slus00214_fio_groups)
   },
   {
      BEETLE_OPT(patch_slus00214_skip),
      "Skip Galaga '88 Minigame at Start",
      "With Fast I/O on: goes from the logos straight to the title, "
      "without the game that is played while the disc loads. Does "
      "nothing while Fast I/O is off or the disc is a real one in a "
      "drive.",
      pm_on_values,
      slus00214_skip_writes,
      rrr_skip_code,
      RRR_SKIP_CODE,
      RRR_SKIP_STATE,
      RRR_SKIP_STATE,
      NULL,
      0,
      COUNT(rrr_skip_code),
      RRR_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(slus00214_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_slus00214_widescreen), slus00214_ws_writes,
         rrr_ws_code, RRR_WS_CODE,
         RRR_WS_STATE, RRR_WS_PARAM,
         RRR_WS_STATE_WORDS, 0)
};
