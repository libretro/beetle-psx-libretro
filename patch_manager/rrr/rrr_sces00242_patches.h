/* ---- Ridge Racer Revolution (Europe), SCES-00242 ----------------------
 *
 * The patches of SLUS-00214 (rrr_slus00214_patches.h, which says what
 * each does), the same code built for this version's addresses
 * (rrr_sces00242.h) and these tables at them: each word the tables
 * replace is the one SLUS-00214 has at the same place in the same
 * routine, found by matching the two executables routine by routine
 * (README.md). FPS Unlock's code and state are in patch memory
 * (0x808c0000). The game ticks 25 times a second, in two of the PAL
 * console's fields. */
#include "rrr_sces00242_fps_code.h"
/* The Real FPS type (real/real_sces00242.py, the USA disc's found again) */
#include "rrr_sces00242_real_code.h"
typedef char rrr_pal_real_phase_fits[
   RRR_PAL_REAL_PHASE == RRR_PAL_FPS_STATE + 0x17FCu ? 1 : -1];
#include "rrr_sces00242_gal_code.h"

#define RRR_PAL_VSYNC    JAL(RRR_PAL_FPS_CODE + 0x00)
#define RRR_PAL_WAIT     JAL(RRR_PAL_FPS_CODE + 0x08)
#define RRR_PAL_PAD      JAL(RRR_PAL_FPS_CODE + 0x10)
#define RRR_PAL_CD       JAL(RRR_PAL_FPS_CODE + 0x18)
#define RRR_PAL_MUSIC    JAL(RRR_PAL_FPS_CODE + 0x20)
#define RRR_PAL_TIME     JAL(RRR_PAL_FPS_CODE + 0x28)
#define RRR_PAL_DISPATCH JAL(RRR_PAL_FPS_CODE + 0x30)
#define RRR_PAL_SPIN     JAL(RRR_PAL_FPS_CODE + 0x38)
#define RRR_PAL_SWING    JAL(RRR_PAL_FPS_CODE + 0x40)
#define RRR_PAL_ROTOR    JAL(RRR_PAL_FPS_CODE + 0x48)
#define RRR_PAL_STREAM   JAL(RRR_PAL_FPS_CODE + 0x50)
/* the calls that draw, in the order of rr_calls in rrr_fps.c */
#define RRR_PAL_CALL(i)  JAL(RRR_PAL_FPS_CODE + 0x58 + 8 * (i))
#define RRR_PAL_VIEW          RRR_PAL_CALL(0)
#define RRR_PAL_CAR           RRR_PAL_CALL(1)
#define RRR_PAL_CAR_LIT       RRR_PAL_CALL(2)
#define RRR_PAL_GAUGES        RRR_PAL_CALL(3)
#define RRR_PAL_FADE          RRR_PAL_CALL(4)
#define RRR_PAL_TIME_UP       RRR_PAL_CALL(5)
#define RRR_PAL_COURSE        RRR_PAL_CALL(6)
#define RRR_PAL_ROADSIDE      RRR_PAL_CALL(7)
#define RRR_PAL_CARS          RRR_PAL_CALL(8)
#define RRR_PAL_MIRROR        RRR_PAL_CALL(9)
#define RRR_PAL_FLYER_B       RRR_PAL_CALL(10)
#define RRR_PAL_FLYER_C       RRR_PAL_CALL(11)
#define RRR_PAL_FLYER_A       RRR_PAL_CALL(12)
#define RRR_PAL_TICKER        RRR_PAL_CALL(13)
#define RRR_PAL_WINDOW        RRR_PAL_CALL(14)
#define RRR_PAL_LOGO          RRR_PAL_CALL(15)
#define RRR_PAL_REPLAY_CARS   RRR_PAL_CALL(16)
#define RRR_PAL_REPLAY_TEXT   RRR_PAL_CALL(17)
#define RRR_PAL_CREDITS       RRR_PAL_CALL(18)
#define RRR_PAL_CREDITS_CARS  RRR_PAL_CALL(19)
#define RRR_PAL_BOARD         RRR_PAL_CALL(20)
#define RRR_PAL_BANNER        RRR_PAL_CALL(21)
/* after the calls */
/* rrr_gal.c's, in patch memory; the entry here that it took the place
 * of (after the 22 calls) is left to what was in it when a state was
 * made */
#define RRR_PAL_GALAXIAN JAL(RRR_PAL_GAL_WAIT)
/* jal VSync */
#define RRR_PAL_OLD      0x0C018F0Bu

static const patch_manager_write_t sces00242_fps_writes[] = {
   /* the loop: CD, music, time played, handler, wait (the VSync(0) after
    * it goes), pad */
   {0x80019B8Cu, RRR_PAL_CD, 0x0C00F43Bu},
   {0x80019B94u, RRR_PAL_MUSIC, 0x0C0093BEu},
   {0x80019B9Cu, RRR_PAL_TIME, 0x0C00F6CEu},
   {0x80019C24u, RRR_PAL_STREAM, 0x0C00C79Fu},
   {0x80019BE8u, RRR_PAL_DISPATCH, 0x0040F809u},
   {0x80019D34u, RRR_PAL_WAIT, 0x0C018F0Bu},
   {0x80019D54u, 0x00000000u, 0x0C018F0Bu},
   {0x80019D8Cu, RRR_PAL_PAD, 0x0C0100FCu},
   /* what turns by the tick's count beside the course and over it */
   {0x80037798u, RRR_PAL_SPIN, 0x0C014A89u},
   {0x80037E10u, RRR_PAL_SWING, 0x0C017A05u},
   {0x800347C8u, RRR_PAL_ROTOR, 0x0C014A6Du},
   /* the handlers' calls that draw, and the views' settings and cars */
   {0x8002C300u, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002CFB0u, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002D148u, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002D25Cu, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002D3DCu, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002D6C4u, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8003C6DCu, RRR_PAL_VIEW, 0x0C014AC1u},
   {0x8002C358u, RRR_PAL_CAR, 0x0C006D61u},
   {0x8002D024u, RRR_PAL_CAR, 0x0C006D61u},
   {0x8002D700u, RRR_PAL_CAR, 0x0C006D61u},
   {0x8003C734u, RRR_PAL_CAR, 0x0C006D61u},
   {0x8002C340u, RRR_PAL_CAR_LIT, 0x0C00ED42u},
   {0x8002D00Cu, RRR_PAL_CAR_LIT, 0x0C00ED42u},
   {0x8002D6E8u, RRR_PAL_CAR_LIT, 0x0C00ED42u},
   {0x8003C71Cu, RRR_PAL_CAR_LIT, 0x0C00ED42u},
   {0x800245C8u, RRR_PAL_GAUGES, 0x0C004E58u},
   {0x8002456Cu, RRR_PAL_FADE, 0x0C00647Eu},
   {0x800273CCu, RRR_PAL_FADE, 0x0C00647Eu},
   {0x80031624u, RRR_PAL_FADE, 0x0C00647Eu},
   {0x800245B8u, RRR_PAL_TIME_UP, 0x0C00BBA5u},
   {0x800245D8u, RRR_PAL_COURSE, 0x0C010D23u},
   {0x80052968u, RRR_PAL_COURSE, 0x0C010D23u},
   {0x80027304u, RRR_PAL_COURSE, 0x0C010D23u},
   {0x8003163Cu, RRR_PAL_COURSE, 0x0C010D23u},
   {0x800245E0u, RRR_PAL_ROADSIDE, 0x0C008438u},
   {0x80052970u, RRR_PAL_ROADSIDE, 0x0C008438u},
   {0x8002730Cu, RRR_PAL_ROADSIDE, 0x0C008438u},
   {0x80031644u, RRR_PAL_ROADSIDE, 0x0C008438u},
   {0x800245F0u, RRR_PAL_CARS, 0x0C007CD7u},
   {0x80052978u, RRR_PAL_CARS, 0x0C007CD7u},
   {0x800245F8u, RRR_PAL_MIRROR, 0x0C0128EBu},
   {0x80024648u, RRR_PAL_FLYER_B, 0x0C00D18Eu},
   {0x80024650u, RRR_PAL_FLYER_C, 0x0C00D404u},
   {0x80024658u, RRR_PAL_FLYER_A, 0x0C00D56Cu},
   {0x8003168Cu, RRR_PAL_FLYER_A, 0x0C00D56Cu},
   {0x8002468Cu, RRR_PAL_TICKER, 0x0C00E968u},
   {0x80052980u, RRR_PAL_TICKER, 0x0C00E968u},
   {0x8002731Cu, RRR_PAL_TICKER, 0x0C00E968u},
   {0x80031694u, RRR_PAL_TICKER, 0x0C00E968u},
   {0x800248A4u, RRR_PAL_WINDOW, 0x0C00B85Fu},
   {0x8005298Cu, RRR_PAL_LOGO, 0x0C011E0Cu},
   {0x80027314u, RRR_PAL_REPLAY_CARS, 0x0C007CFFu},
   {0x8002732Cu, RRR_PAL_REPLAY_TEXT, 0x0C012142u},
   {0x80031634u, RRR_PAL_CREDITS, 0x0C00C378u},
   {0x8003164Cu, RRR_PAL_CREDITS_CARS, 0x0C007D11u},
   {0x80023CD0u, RRR_PAL_BOARD, 0x0C00BFE9u},
   {0x80023DE4u, RRR_PAL_BOARD, 0x0C00BFE9u},
   {0x80024454u, RRR_PAL_BANNER, 0x0C00BB55u},
   /* VSync() */
   {0x800184A4u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80025A28u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80029F74u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x8002A004u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x8002A018u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x8002A090u, RRR_PAL_GALAXIAN, RRR_PAL_OLD},
   {0x8002A374u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x8002A388u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x8002DC88u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80031EB0u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80031F38u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80059DFCu, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80059E34u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80060490u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x800604C8u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80060644u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80060678u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x800609E0u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80060A2Cu, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80060E4Cu, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80060EB4u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80060F0Cu, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80061074u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80061150u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80061498u, RRR_PAL_VSYNC, RRR_PAL_OLD}, {0x80061538u, RRR_PAL_VSYNC, RRR_PAL_OLD},
   {0x80061574u, RRR_PAL_VSYNC, RRR_PAL_OLD}
};

/* The code's setting is loops a tick: vertical blanks in two fields, as
 * Ridge Racer's */
static const patch_manager_value_t sces00242_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "60fps",     2, 0,   60000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "90fps",     3, 0,   90000,  340, 2},
   {"119.65", "119.65fps", 4, 120, 0,      450, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 450, 2},
   {"120",    "120fps",    4, 0,   120000, 450, 2}
};

/* The waits the interpreter passes the turns of */
/* libetc's VSync(): its wait for the count of vertical blanks, given up
 * after its turns */
static const uint32_t sces00242_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x24842254u,
   0x0C0100AFu, 0x00000000u, 0x0C0158F6u, 0x00002021u, 0x34040003u,
   0x0C015912u, 0x00002821u, 0x08018F80u, 0x00000000u, 0x3C028007u,
   0x8C426CA0u, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t sces00242_loops[] = {
   {0x80063D9Cu, sces00242_loop_vsync, COUNT(sces00242_loop_vsync)}
};

static const patch_manager_shared_t sces00242_waits = {
   sces00242_loops, COUNT(sces00242_loops)
};

static const patch_manager_shared_t *const sces00242_shared[] = {
   &sces00242_waits
};


/* Graphics Enhancements, as Ridge Racer's: the course, what stands by it
 * and the other cars drawn twice as far, the cars' detailed models twice
 * as far. rrr_gfx.c is the code and says how. The writes: the
 * course routine's calls that make its list and that put the game's
 * stack back after it draws (FPS Unlock's words call the routine itself,
 * and are left alone), the cars' model distances, and the game's depth
 * culls */
#include "rrr_sces00242_gfx_code.h"

static const patch_manager_write_t sces00242_gfx_writes[] = {
   {0x800434A4u, JAL(RRR_PAL_GFX_CODE), 0x0C010C76u},
   {0x800434D0u, JAL(RRR_PAL_GFX_MORE), 0x0C0110D1u},
   /* a car's model by its distance from the camera (the two distances
    * summed): the whole one to 0xd00, the simple one to 0x2500, none
    * past it; in the routine for the race and in the one for the
    * replays. Twice as far */
   {0x8001B69Cu, 0x28621A00u, 0x28620D00u},
   {0x8001BC70u, 0x28624A00u, 0x28622500u},
   {0x8003B608u, 0x28621A00u, 0x28620D00u},
   {0x8003BEA0u, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rrr_gfx_cull.S) */
   {0x8001B6A0u, J(RRR_PAL_GFX_LOD_FULL_8001B6A0), 0x10400173u},
   {0x8001BC74u, J(RRR_PAL_GFX_LOD_SIMPLE_8001BC74), 0x10400027u},
   {0x8001BD14u, J(RRR_PAL_GFX_LOD_DONE_8001BD14), 0x12C00003u},
   {0x8003B60Cu, J(RRR_PAL_GFX_LOD_FULL_8003B60C), 0x10400224u},
   {0x8003BEA4u, J(RRR_PAL_GFX_LOD_SIMPLE_8003BEA4), 0x1040007Fu},
   {0x8003C0A4u, J(RRR_PAL_GFX_LOD_DONE_8003C0A4), 0x12E00003u},
   /* the place in the ordering table a depth gives, which in the far
    * block leaves out what the game draws itself
    * (rrr_gfx_cull.S) */
   {0x800532ACu, J(RRR_PAL_GFX_CULL_800532AC), 0x2443FFFFu},
   {0x80053504u, J(RRR_PAL_GFX_CULL_80053504), 0x2443FFFFu},
   {0x80053750u, J(RRR_PAL_GFX_CULL_80053750), 0x2443FFFFu},
   {0x80053E14u, J(RRR_PAL_GFX_CULL_80053E14), 0x2443FFFFu},
   {0x800541A8u, J(RRR_PAL_GFX_CULL_800541A8), 0x2443FFFFu},
   {0x8005438Cu, J(RRR_PAL_GFX_CULL_8005438C), 0x2443FFFFu},
   {0x800545E4u, J(RRR_PAL_GFX_CULL_800545E4), 0x2443FFFFu},
   {0x800547ACu, J(RRR_PAL_GFX_CULL_800547AC), 0x2443FFFFu},
   {0x80054AD4u, J(RRR_PAL_GFX_CULL_80054AD4), 0x2443FFFFu},
   {0x80054D98u, J(RRR_PAL_GFX_CULL_80054D98), 0x2443FFFFu},
   {0x80054F88u, J(RRR_PAL_GFX_CULL_80054F88), 0x2443FFFFu},
   {0x8005522Cu, J(RRR_PAL_GFX_CULL_8005522C), 0x2443FFFFu},
   {0x800553E4u, J(RRR_PAL_GFX_CULL_800553E4), 0x2443FFFFu},
   {0x8005577Cu, J(RRR_PAL_GFX_CULL_8005577C), 0x2443FFFFu},
   {0x800559E0u, J(RRR_PAL_GFX_CULL_800559E0), 0x2443FFFFu},
   {0x80055BA4u, J(RRR_PAL_GFX_CULL_80055BA4), 0x2443FFFFu},
   {0x80055EDCu, J(RRR_PAL_GFX_CULL_80055EDC), 0x2443FFFFu},
   {0x8005618Cu, J(RRR_PAL_GFX_CULL_8005618C), 0x2443FFFFu}
};

/* Where earlier versions of the code were kept: the first put its
 * primitives in the game's own buffer and drew the cars' farther models
 * in the game's time, the second reached 14 cells from the camera, the
 * third every zone */
static const uint32_t sces00242_gfx_old_code[] = {
   0x808A0000u, 0x808A8000u, 0x808B0000u
};

/* The setting is the zones either way of the camera's that are drawn
 * (rrr_gfx.c's rrr_gfx_less has the places with fewer). The GPU's own
 * clock: what the patch draws more is read from patch
 * memory (rrr_gfx.c's buffers), which takes none of the GPU's time, so a
 * race waits for its pictures as it does without the patch */
static const patch_manager_value_t sces00242_gfx_values[] = {
   {"enabled", "ON", 4, 0, 0, 0, 0, 0, 0}
};

/* Geometry Correction: what the game copies a polygon's corners with
 * keeps them known for the vertices they are, as Wipeout's and Ridge
 * Racer's: wipeout/gen_geom.py says how, and makes the code and the
 * writes */
#include "rrr_sces00242_geom_code.h"

static const patch_manager_value_t sces00242_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

static const patch_manager_group_t sces00242_fps_groups[] = {
   {sces00242_real_writes, COUNT(sces00242_real_writes), {0u, 0u},
      rrr_pal_real_code, RRR_PAL_REAL_CODE, COUNT(rrr_pal_real_code), 1}
};

/* Fast I/O, as the USA disc's (rrr_slus00214_patches.h says what each
 * word is): the same calls, found by the words around them */
#include "rrr_sces00242_fio_code.h"
#define RRR_PAL_FIO_CDREAD_OLD 0x0C017EF8u
#define RRR_PAL_FIO_CDSYNC_OLD 0x0C017EF0u
static const patch_manager_write_t sces00242_fio_writes[] = {
   {0x8003C960u, JAL(RRR_PAL_FIO_CODE), RRR_PAL_FIO_CDREAD_OLD},
   {0x8003CA24u, JAL(RRR_PAL_FIO_CODE), RRR_PAL_FIO_CDREAD_OLD},
   {0x8003C97Cu, JAL(RRR_PAL_FIO_CODE + 0x08), RRR_PAL_FIO_CDSYNC_OLD},
   {0x8003CA30u, JAL(RRR_PAL_FIO_CODE + 0x08), RRR_PAL_FIO_CDSYNC_OLD},
   {0x800622E8u, JAL(RRR_PAL_FIO_CODE), RRR_PAL_FIO_CDREAD_OLD},
   {0x800622F4u, JAL(RRR_PAL_FIO_CODE + 0x08), RRR_PAL_FIO_CDSYNC_OLD},
   {0x8004E224u, JAL(RRR_PAL_FIO_CODE + 0x10), 0x0C01384Du},
   {0x8003DB10u, JAL(RRR_PAL_FIO_CODE + 0x18), 0x0C015CB2u},
   {0x8003FC18u, JAL(RRR_PAL_FIO_CODE + 0x20), 0x0C00FF35u},
   {0x8003FC8Cu, JAL(RRR_PAL_FIO_CODE + 0x20), 0x0C00FF35u}
};

#include "rrr_sces00242_boot_code.h"
static const patch_manager_write_t sces00242_boot_writes[] = {
   {0x80081570u, JAL(RRR_PAL_BOOT_CODE), 0x0C0218ADu},
   {0x8008163Cu, JAL(RRR_PAL_BOOT_CODE), 0x0C0218ADu},
   {0x80081580u, JAL(RRR_PAL_BOOT_CODE + 0x08), 0x0C0218A5u},
   {0x8008164Cu, JAL(RRR_PAL_BOOT_CODE + 0x08), 0x0C0218A5u},
   {0x80088AACu, JAL(RRR_PAL_BOOT_CODE), 0x0C0218ADu},
   {0x80088AB8u, JAL(RRR_PAL_BOOT_CODE + 0x08), 0x0C0218A5u}
};

static const patch_manager_group_t sces00242_fio_groups[] = {
   {sces00242_fio_writes, COUNT(sces00242_fio_writes), {0u, 0u},
      rrr_pal_fio_code, RRR_PAL_FIO_CODE, COUNT(rrr_pal_fio_code), 0},
   {sces00242_boot_writes, COUNT(sces00242_boot_writes), {0u, 0u},
      rrr_pal_boot_code, RRR_PAL_BOOT_CODE, COUNT(rrr_pal_boot_code), 0}
};

/* Skip Galaga '88 Minigame at Start, as the USA disc's */
#include "rrr_sces00242_skip_code.h"
#define RRR_PAL_SKIP_FRAME_OLD 0x0C00A83Fu
#define RRR_PAL_SKIP_END_OLD   0x0C00A7FFu
static const patch_manager_write_t sces00242_skip_writes[] = {
   {0x8003C928u, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003C948u, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003C968u, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003C994u, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003CBA8u, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003CBDCu, JAL(RRR_PAL_SKIP_CODE), RRR_PAL_SKIP_FRAME_OLD},
   {0x8003C930u, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003C950u, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003C970u, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003C99Cu, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003CBB0u, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003CBE4u, JAL(RRR_PAL_SKIP_CODE + 0x08), RRR_PAL_SKIP_END_OLD},
   {0x8003CB74u, JAL(RRR_PAL_SKIP_CODE + 0x10), 0x3C02801Eu},
   {0x8003CB78u, 0x00000000u, 0x9442D432u},
   {0x8003CBECu, JAL(RRR_PAL_SKIP_CODE + 0x18), 0x3C02801Eu},
   {0x8003CBF0u, 0x00000000u, 0x8C42E560u},
   {0x8002A36Cu, JAL(RRR_PAL_SKIP_CODE + 0x20), 0x0C015DD2u}
};

/* Widescreen: Ridge Racer's code (rr/rr_ws.c) for this version: the
 * game's loop's first ClearOTag, that of the game played while it loads,
 * and DrawOTag's call of the GPU's driver */
#include "rrr_sces00242_ws_code.h"

static const patch_manager_write_t sces00242_ws_writes[] = {
   {0x80019B70u, RR_WS_CLEAR(RRR_PAL_WS_CODE),    JAL(0x80057BF0u)},
   {0x8002A17Cu, RR_WS_GALCLEAR(RRR_PAL_WS_CODE), JAL(0x80057BF0u)},
   {0x80057D24u, RR_WS_OTAG(RRR_PAL_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t sces00242_patches[] = {
   {
      BEETLE_OPT(patch_sces00242_fps),
      "FPS Unlock",
      "Draws races, replays, the title demo, the credits and the game "
      "played while it loads at up to 100 fps at the game's own speed: "
      "cars, camera and the rear-view mirror "
      "move every frame between the game's 25 steps a second, and the "
      "controls are read as often as before. 49.76 and 99.52 are the "
      "console's own rate and twice it; 50, 75 and 100 are exact, "
      "for a display at that rate, the game up to 0.5% faster. The CPU "
      "runs at no less than 230%, 340% or 450%, the GPU's rasterizer at "
      "2x or 4x.",
      sces00242_fps_values,
      sces00242_fps_writes,
      rrr_pal_fps_code,
      RRR_PAL_FPS_CODE,
      RRR_PAL_FPS_STATE,
      RRR_PAL_FPS_STATE,
      NULL, 0,
      COUNT(rrr_pal_fps_code),
      RRR_PAL_FPS_STATE_WORDS,
      COUNT(sces00242_fps_values),
      COUNT(sces00242_fps_writes),
      rrr_pal_gal_code,
      RRR_PAL_GAL_CODE,
      COUNT(rrr_pal_gal_code),
      PATCH_MANAGER_FPS_TYPE, rr_real_fps_values_pal,
      COUNT(rr_real_fps_values_pal),
      NULL, sces00242_shared, COUNT(sces00242_shared),
      sces00242_fps_groups, COUNT(sces00242_fps_groups)
   },
   {
      BEETLE_OPT(patch_sces00242_opt),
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
      sces00242_shared,
      COUNT(sces00242_shared)
   },
   {
      BEETLE_OPT(patch_sces00242_gfx),
      "Graphics Enhancements",
      "Draws the course, the scenery and the other cars twice as far "
      "ahead, and shows the cars' detailed models twice as far, so less "
      "appears from nowhere a short way before the car.",
      sces00242_gfx_values,
      sces00242_gfx_writes,
      rrr_pal_gfx_code,
      RRR_PAL_GFX_CODE,
      RRR_PAL_GFX_STATE,
      RRR_PAL_GFX_STATE + 4,
      sces00242_gfx_old_code,
      COUNT(sces00242_gfx_old_code),
      COUNT(rrr_pal_gfx_code),
      RRR_PAL_GFX_STATE_WORDS,
      COUNT(sces00242_gfx_values),
      COUNT(sces00242_gfx_writes),
      NULL, 0, 0,
      /* its far block's ordering table, in what it keeps, is in the
       * game's picture: a savestate from an earlier version goes on with
       * it rather than clear it under the picture being drawn */
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_sces00242_geometry),
      "Geometry Correction",
      "Polygons at their exact positions and textures in perspective. "
      "Internal does it for this game alone at a fraction of PGXP's cost, "
      "and sets PGXP's own options aside while it is on; PGXP leaves it to "
      "PGXP's options.",
      sces00242_geometry_values,
      sces00242_geometry_writes,
      rrr_pal_geom_code,
      RRR_PAL_GEOM_CODE,
      RRR_PAL_GEOM_PARAM,
      RRR_PAL_GEOM_PARAM,
      NULL, 0,
      COUNT(rrr_pal_geom_code), 2,
      COUNT(sces00242_geometry_values),
      COUNT(sces00242_geometry_writes),
      NULL, 0, 0,
      0, NULL, 0,
      NULL,
      NULL, 0
   },
   {
      BEETLE_OPT(patch_sces00242_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      NULL,
      NULL,
      0,
      RRR_PAL_FIO_STATE,
      RRR_PAL_FIO_STATE,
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
      sces00242_fio_groups, COUNT(sces00242_fio_groups)
   },
   {
      BEETLE_OPT(patch_sces00242_skip),
      "Skip Galaga '88 Minigame at Start",
      "With Fast I/O on: goes from the logos straight to the title, "
      "without the game that is played while the disc loads. Does "
      "nothing while Fast I/O is off or the disc is a real one in a "
      "drive.",
      pm_on_values,
      sces00242_skip_writes,
      rrr_pal_skip_code,
      RRR_PAL_SKIP_CODE,
      RRR_PAL_SKIP_STATE,
      RRR_PAL_SKIP_STATE,
      NULL,
      0,
      COUNT(rrr_pal_skip_code),
      RRR_PAL_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(sces00242_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_sces00242_widescreen), sces00242_ws_writes,
         rrr_pal_ws_code, RRR_PAL_WS_CODE,
         RRR_PAL_WS_STATE, RRR_PAL_WS_PARAM,
         RRR_PAL_WS_STATE_WORDS, 0)
};
