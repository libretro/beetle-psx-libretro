/* ---- Ridge Racer Revolution (Japan), SLPS-00150 -----------------------
 *
 * The patches of SLUS-00214 (rrr_slus00214_patches.h, which says what
 * each does), the same code built for this version's addresses
 * (rrr_slps00150.h) and these tables at them: each word the tables
 * replace is the one SLUS-00214 has at the same place in the same
 * routine, found by matching the two executables routine by routine
 * (README.md). FPS Unlock's code and state are in patch memory
 * (0x808c0000).
 *
 * The disc's Rev 1 has the same serial and another executable
 * (rrr_slps00150r1_patches.h): Patch Manager takes the version whose
 * word at its id address is in memory (slps00150_game, below). */
#include "rrr_slps00150_fps_code.h"
/* The Real FPS type (real/real_slps00150.py, the USA disc's found again) */
#include "rrr_slps00150_real_code.h"
typedef char rrr_jp_real_phase_fits[
   RRR_JP_REAL_PHASE == RRR_JP_FPS_STATE + 0x17FCu ? 1 : -1];
#include "rrr_slps00150_gal_code.h"

#define RRR_JP_VSYNC    JAL(RRR_JP_FPS_CODE + 0x00)
#define RRR_JP_WAIT     JAL(RRR_JP_FPS_CODE + 0x08)
#define RRR_JP_PAD      JAL(RRR_JP_FPS_CODE + 0x10)
#define RRR_JP_CD       JAL(RRR_JP_FPS_CODE + 0x18)
#define RRR_JP_MUSIC    JAL(RRR_JP_FPS_CODE + 0x20)
#define RRR_JP_TIME     JAL(RRR_JP_FPS_CODE + 0x28)
#define RRR_JP_DISPATCH JAL(RRR_JP_FPS_CODE + 0x30)
#define RRR_JP_SPIN     JAL(RRR_JP_FPS_CODE + 0x38)
#define RRR_JP_SWING    JAL(RRR_JP_FPS_CODE + 0x40)
#define RRR_JP_ROTOR    JAL(RRR_JP_FPS_CODE + 0x48)
#define RRR_JP_STREAM   JAL(RRR_JP_FPS_CODE + 0x50)
/* the calls that draw, in the order of rr_calls in rrr_fps.c */
#define RRR_JP_CALL(i)  JAL(RRR_JP_FPS_CODE + 0x58 + 8 * (i))
#define RRR_JP_VIEW          RRR_JP_CALL(0)
#define RRR_JP_CAR           RRR_JP_CALL(1)
#define RRR_JP_CAR_LIT       RRR_JP_CALL(2)
#define RRR_JP_GAUGES        RRR_JP_CALL(3)
#define RRR_JP_FADE          RRR_JP_CALL(4)
#define RRR_JP_TIME_UP       RRR_JP_CALL(5)
#define RRR_JP_COURSE        RRR_JP_CALL(6)
#define RRR_JP_ROADSIDE      RRR_JP_CALL(7)
#define RRR_JP_CARS          RRR_JP_CALL(8)
#define RRR_JP_MIRROR        RRR_JP_CALL(9)
#define RRR_JP_FLYER_B       RRR_JP_CALL(10)
#define RRR_JP_FLYER_C       RRR_JP_CALL(11)
#define RRR_JP_FLYER_A       RRR_JP_CALL(12)
#define RRR_JP_TICKER        RRR_JP_CALL(13)
#define RRR_JP_WINDOW        RRR_JP_CALL(14)
#define RRR_JP_LOGO          RRR_JP_CALL(15)
#define RRR_JP_REPLAY_CARS   RRR_JP_CALL(16)
#define RRR_JP_REPLAY_TEXT   RRR_JP_CALL(17)
#define RRR_JP_CREDITS       RRR_JP_CALL(18)
#define RRR_JP_CREDITS_CARS  RRR_JP_CALL(19)
#define RRR_JP_BOARD         RRR_JP_CALL(20)
#define RRR_JP_BANNER        RRR_JP_CALL(21)
/* after the calls */
/* rrr_gal.c's, in patch memory; the entry here that it took the place
 * of (after the 22 calls) is left to what was in it when a state was
 * made */
#define RRR_JP_GALAXIAN JAL(RRR_JP_GAL_WAIT)
/* jal VSync */
#define RRR_JP_OLD      0x0C018ECFu

static const patch_manager_write_t slps00150_fps_writes[] = {
   /* the loop: CD, music, time played, handler, wait (the VSync(0) after
    * it goes), pad */
   {0x80019C54u, RRR_JP_CD, 0x0C00F396u},
   {0x80019C5Cu, RRR_JP_MUSIC, 0x0C009379u},
   {0x80019C64u, RRR_JP_TIME, 0x0C00F629u},
   {0x80019CECu, RRR_JP_STREAM, 0x0C00C6FDu},
   {0x80019CB0u, RRR_JP_DISPATCH, 0x0040F809u},
   {0x80019DFCu, RRR_JP_WAIT, 0x0C018ECFu},
   {0x80019E1Cu, 0x00000000u, 0x0C018ECFu},
   {0x80019E54u, RRR_JP_PAD, 0x0C010058u},
   /* what turns by the tick's count beside the course and over it */
   {0x80037510u, RRR_JP_SPIN, 0x0C0149D2u},
   {0x80037B88u, RRR_JP_SWING, 0x0C01794Eu},
   {0x80034540u, RRR_JP_ROTOR, 0x0C0149B6u},
   /* the handlers' calls that draw, and the views' settings and cars */
   {0x8002C0D0u, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002CD80u, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002CF18u, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002D02Cu, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002D1ACu, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002D494u, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8003C448u, RRR_JP_VIEW, 0x0C014A0Au},
   {0x8002C128u, RRR_JP_CAR, 0x0C006D93u},
   {0x8002CDF4u, RRR_JP_CAR, 0x0C006D93u},
   {0x8002D4D0u, RRR_JP_CAR, 0x0C006D93u},
   {0x8003C4A0u, RRR_JP_CAR, 0x0C006D93u},
   {0x8002C110u, RRR_JP_CAR_LIT, 0x0C00ECA9u},
   {0x8002CDDCu, RRR_JP_CAR_LIT, 0x0C00ECA9u},
   {0x8002D4B8u, RRR_JP_CAR_LIT, 0x0C00ECA9u},
   {0x8003C488u, RRR_JP_CAR_LIT, 0x0C00ECA9u},
   {0x800244B4u, RRR_JP_GAUGES, 0x0C004E46u},
   {0x80024458u, RRR_JP_FADE, 0x0C006459u},
   {0x800272B8u, RRR_JP_FADE, 0x0C006459u},
   {0x8003139Cu, RRR_JP_FADE, 0x0C006459u},
   {0x800244A4u, RRR_JP_TIME_UP, 0x0C00BB19u},
   {0x800244C4u, RRR_JP_COURSE, 0x0C010C84u},
   {0x8005268Cu, RRR_JP_COURSE, 0x0C010C84u},
   {0x800271F0u, RRR_JP_COURSE, 0x0C010C84u},
   {0x800313B4u, RRR_JP_COURSE, 0x0C010C84u},
   {0x800244CCu, RRR_JP_ROADSIDE, 0x0C008433u},
   {0x80052694u, RRR_JP_ROADSIDE, 0x0C008433u},
   {0x800271F8u, RRR_JP_ROADSIDE, 0x0C008433u},
   {0x800313BCu, RRR_JP_ROADSIDE, 0x0C008433u},
   {0x800244DCu, RRR_JP_CARS, 0x0C007CD2u},
   {0x8005269Cu, RRR_JP_CARS, 0x0C007CD2u},
   {0x800244E4u, RRR_JP_MIRROR, 0x0C01280Du},
   {0x80024534u, RRR_JP_FLYER_B, 0x0C00D0ECu},
   {0x8002453Cu, RRR_JP_FLYER_C, 0x0C00D362u},
   {0x80024544u, RRR_JP_FLYER_A, 0x0C00D4CAu},
   {0x80031404u, RRR_JP_FLYER_A, 0x0C00D4CAu},
   {0x80024578u, RRR_JP_TICKER, 0x0C00E8CFu},
   {0x800526A4u, RRR_JP_TICKER, 0x0C00E8CFu},
   {0x80027208u, RRR_JP_TICKER, 0x0C00E8CFu},
   {0x8003140Cu, RRR_JP_TICKER, 0x0C00E8CFu},
   {0x80024790u, RRR_JP_WINDOW, 0x0C00B7D3u},
   {0x800526B0u, RRR_JP_LOGO, 0x0C011D5Eu},
   {0x80027200u, RRR_JP_REPLAY_CARS, 0x0C007CFAu},
   {0x80027218u, RRR_JP_REPLAY_TEXT, 0x0C012064u},
   {0x800313ACu, RRR_JP_CREDITS, 0x0C00C2ECu},
   {0x800313C4u, RRR_JP_CREDITS_CARS, 0x0C007D0Cu},
   {0x80023BF4u, RRR_JP_BOARD, 0x0C00BF5Du},
   {0x80023D08u, RRR_JP_BOARD, 0x0C00BF5Du},
   {0x80024340u, RRR_JP_BANNER, 0x0C00BAC9u},
   /* VSync() */
   {0x80018410u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80025914u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80029E60u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80029EF0u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80029F04u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80029F7Cu, RRR_JP_GALAXIAN, RRR_JP_OLD},
   {0x8002A260u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x8002A274u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x8002DA58u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80031C28u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80031CB0u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80059B20u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80059B58u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060174u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x800601A8u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060394u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x800603C4u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060740u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80060780u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060BC8u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80060C3Cu, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060C84u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80060DE0u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80060ED8u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80061228u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x800612C8u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x800612F4u, RRR_JP_VSYNC, RRR_JP_OLD}, {0x80061408u, RRR_JP_VSYNC, RRR_JP_OLD},
   {0x80061434u, RRR_JP_VSYNC, RRR_JP_OLD}
};

/* The code's setting is loops a tick: vertical blanks in two fields, as
 * Ridge Racer's */
static const patch_manager_value_t slps00150_fps_values[] = {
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
static const uint32_t slps00150_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x24842238u,
   0x0C01000Bu, 0x00000000u, 0x0C01583Fu, 0x00002021u, 0x34040003u,
   0x0C01585Bu, 0x00002821u, 0x08018F44u, 0x00000000u, 0x3C028007u,
   0x8C426BE4u, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t slps00150_loops[] = {
   {0x80063CACu, slps00150_loop_vsync, COUNT(slps00150_loop_vsync)}
};

static const patch_manager_shared_t slps00150_waits = {
   slps00150_loops, COUNT(slps00150_loops)
};

static const patch_manager_shared_t *const slps00150_shared[] = {
   &slps00150_waits
};


/* Graphics Enhancements, as Ridge Racer's: the course, what stands by it
 * and the other cars drawn twice as far, the cars' detailed models twice
 * as far. rrr_gfx.c is the code and says how. The writes: the
 * course routine's calls that make its list and that put the game's
 * stack back after it draws (FPS Unlock's words call the routine itself,
 * and are left alone), the cars' model distances, and the game's depth
 * culls */
#include "rrr_slps00150_gfx_code.h"

static const patch_manager_write_t slps00150_gfx_writes[] = {
   {0x80043228u, JAL(RRR_JP_GFX_CODE), 0x0C010BD7u},
   {0x80043254u, JAL(RRR_JP_GFX_MORE), 0x0C011032u},
   /* a car's model by its distance from the camera (the two distances
    * summed): the whole one to 0xd00, the simple one to 0x2500, none
    * past it; in the routine for the race and in the one for the
    * replays. Twice as far */
   {0x8001B764u, 0x28621A00u, 0x28620D00u},
   {0x8001BD38u, 0x28624A00u, 0x28622500u},
   {0x8003B3A4u, 0x28621A00u, 0x28620D00u},
   {0x8003BC3Cu, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rrr_gfx_cull.S) */
   {0x8001B768u, J(RRR_JP_GFX_LOD_FULL_8001B768), 0x10400173u},
   {0x8001BD3Cu, J(RRR_JP_GFX_LOD_SIMPLE_8001BD3C), 0x10400027u},
   {0x8001BDDCu, J(RRR_JP_GFX_LOD_DONE_8001BDDC), 0x12C00003u},
   {0x8003B3A8u, J(RRR_JP_GFX_LOD_FULL_8003B3A8), 0x10400224u},
   {0x8003BC40u, J(RRR_JP_GFX_LOD_SIMPLE_8003BC40), 0x1040007Fu},
   {0x8003BE40u, J(RRR_JP_GFX_LOD_DONE_8003BE40), 0x12E00003u},
   /* the place in the ordering table a depth gives, which in the far
    * block leaves out what the game draws itself
    * (rrr_gfx_cull.S) */
   {0x80052FD0u, J(RRR_JP_GFX_CULL_80052FD0), 0x2443FFFFu},
   {0x80053228u, J(RRR_JP_GFX_CULL_80053228), 0x2443FFFFu},
   {0x80053474u, J(RRR_JP_GFX_CULL_80053474), 0x2443FFFFu},
   {0x80053B38u, J(RRR_JP_GFX_CULL_80053B38), 0x2443FFFFu},
   {0x80053ECCu, J(RRR_JP_GFX_CULL_80053ECC), 0x2443FFFFu},
   {0x800540B0u, J(RRR_JP_GFX_CULL_800540B0), 0x2443FFFFu},
   {0x80054308u, J(RRR_JP_GFX_CULL_80054308), 0x2443FFFFu},
   {0x800544D0u, J(RRR_JP_GFX_CULL_800544D0), 0x2443FFFFu},
   {0x800547F8u, J(RRR_JP_GFX_CULL_800547F8), 0x2443FFFFu},
   {0x80054ABCu, J(RRR_JP_GFX_CULL_80054ABC), 0x2443FFFFu},
   {0x80054CACu, J(RRR_JP_GFX_CULL_80054CAC), 0x2443FFFFu},
   {0x80054F50u, J(RRR_JP_GFX_CULL_80054F50), 0x2443FFFFu},
   {0x80055108u, J(RRR_JP_GFX_CULL_80055108), 0x2443FFFFu},
   {0x800554A0u, J(RRR_JP_GFX_CULL_800554A0), 0x2443FFFFu},
   {0x80055704u, J(RRR_JP_GFX_CULL_80055704), 0x2443FFFFu},
   {0x800558C8u, J(RRR_JP_GFX_CULL_800558C8), 0x2443FFFFu},
   {0x80055C00u, J(RRR_JP_GFX_CULL_80055C00), 0x2443FFFFu},
   {0x80055EB0u, J(RRR_JP_GFX_CULL_80055EB0), 0x2443FFFFu}
};

/* Where earlier versions of the code were kept: the first put its
 * primitives in the game's own buffer and drew the cars' farther models
 * in the game's time, the second reached 14 cells from the camera, the
 * third every zone */
static const uint32_t slps00150_gfx_old_code[] = {
   0x808A0000u, 0x808A8000u, 0x808B0000u
};

/* The setting is the zones either way of the camera's that are drawn
 * (rrr_gfx.c's rrr_gfx_less has the places with fewer). The GPU's own
 * clock: what the patch draws more is read from patch
 * memory (rrr_gfx.c's buffers), which takes none of the GPU's time, so a
 * race waits for its pictures as it does without the patch */
static const patch_manager_value_t slps00150_gfx_values[] = {
   {"enabled", "ON", 4, 0, 0, 0, 0, 0, 0}
};

/* Geometry Correction: what the game copies a polygon's corners with
 * keeps them known for the vertices they are, as Wipeout's and Ridge
 * Racer's: wipeout/gen_geom.py says how, and makes the code and the
 * writes */
#include "rrr_slps00150_geom_code.h"

static const patch_manager_value_t slps00150_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

static const patch_manager_group_t slps00150_fps_groups[] = {
   {slps00150_real_writes, COUNT(slps00150_real_writes), {0u, 0u},
      rrr_jp_real_code, RRR_JP_REAL_CODE, COUNT(rrr_jp_real_code), 1}
};

/* Fast I/O, as the USA disc's (rrr_slus00214_patches.h says what each
 * word is): the same calls, found by the words around them */
#include "rrr_slps00150_fio_code.h"
#define RRR_JP_FIO_CDREAD_OLD 0x0C017E40u
#define RRR_JP_FIO_CDSYNC_OLD 0x0C017E38u
static const patch_manager_write_t slps00150_fio_writes[] = {
   {0x8003C6CCu, JAL(RRR_JP_FIO_CODE), RRR_JP_FIO_CDREAD_OLD},
   {0x8003C790u, JAL(RRR_JP_FIO_CODE), RRR_JP_FIO_CDREAD_OLD},
   {0x8003C6E8u, JAL(RRR_JP_FIO_CODE + 0x08), RRR_JP_FIO_CDSYNC_OLD},
   {0x8003C79Cu, JAL(RRR_JP_FIO_CODE + 0x08), RRR_JP_FIO_CDSYNC_OLD},
   {0x80062164u, JAL(RRR_JP_FIO_CODE), RRR_JP_FIO_CDREAD_OLD},
   {0x80062170u, JAL(RRR_JP_FIO_CODE + 0x08), RRR_JP_FIO_CDSYNC_OLD},
   {0x8004DEACu, JAL(RRR_JP_FIO_CODE + 0x10), 0x0C01376Fu},
   {0x8003D87Cu, JAL(RRR_JP_FIO_CODE + 0x18), 0x0C015BFBu},
   {0x8003F988u, JAL(RRR_JP_FIO_CODE + 0x20), 0x0C00FE91u},
   {0x8003F9FCu, JAL(RRR_JP_FIO_CODE + 0x20), 0x0C00FE91u}
};

#include "rrr_slps00150_boot_code.h"
static const patch_manager_write_t slps00150_boot_writes[] = {
   {0x80081370u, JAL(RRR_JP_BOOT_CODE), 0x0C021800u},
   {0x8008143Cu, JAL(RRR_JP_BOOT_CODE), 0x0C021800u},
   {0x80081380u, JAL(RRR_JP_BOOT_CODE + 0x08), 0x0C0217F8u},
   {0x8008144Cu, JAL(RRR_JP_BOOT_CODE + 0x08), 0x0C0217F8u},
   {0x80088944u, JAL(RRR_JP_BOOT_CODE), 0x0C021800u},
   {0x80088950u, JAL(RRR_JP_BOOT_CODE + 0x08), 0x0C0217F8u}
};

static const patch_manager_group_t slps00150_fio_groups[] = {
   {slps00150_fio_writes, COUNT(slps00150_fio_writes), {0u, 0u},
      rrr_jp_fio_code, RRR_JP_FIO_CODE, COUNT(rrr_jp_fio_code), 0},
   {slps00150_boot_writes, COUNT(slps00150_boot_writes), {0u, 0u},
      rrr_jp_boot_code, RRR_JP_BOOT_CODE, COUNT(rrr_jp_boot_code), 0}
};

/* Skip Galaga '88 Minigame at Start, as the USA disc's */
#include "rrr_slps00150_skip_code.h"
#define RRR_JP_SKIP_FRAME_OLD 0x0C00A7FAu
#define RRR_JP_SKIP_END_OLD   0x0C00A7BAu
static const patch_manager_write_t slps00150_skip_writes[] = {
   {0x8003C694u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C6B4u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C6D4u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C700u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C914u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C948u, JAL(RRR_JP_SKIP_CODE), RRR_JP_SKIP_FRAME_OLD},
   {0x8003C69Cu, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C6BCu, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C6DCu, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C708u, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C91Cu, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C950u, JAL(RRR_JP_SKIP_CODE + 0x08), RRR_JP_SKIP_END_OLD},
   {0x8003C8E0u, JAL(RRR_JP_SKIP_CODE + 0x10), 0x3C02801Eu},
   {0x8003C8E4u, 0x00000000u, 0x9442D35Eu},
   {0x8003C958u, JAL(RRR_JP_SKIP_CODE + 0x18), 0x3C02801Eu},
   {0x8003C95Cu, 0x00000000u, 0x8C42E48Cu},
   {0x8002A258u, JAL(RRR_JP_SKIP_CODE + 0x20), 0x0C015D1Bu}
};

/* Widescreen: Ridge Racer's code (rr/rr_ws.c) for this version: the
 * game's loop's first ClearOTag, that of the game played while it loads,
 * and DrawOTag's call of the GPU's driver */
#include "rrr_slps00150_ws_code.h"

static const patch_manager_write_t slps00150_ws_writes[] = {
   {0x80019C38u, RR_WS_CLEAR(RRR_JP_WS_CODE),    JAL(0x80057914u)},
   {0x8002A068u, RR_WS_GALCLEAR(RRR_JP_WS_CODE), JAL(0x80057914u)},
   {0x80057A48u, RR_WS_OTAG(RRR_JP_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t slps00150_patches[] = {
   {
      BEETLE_OPT(patch_slps00150_fps),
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
      slps00150_fps_values,
      slps00150_fps_writes,
      rrr_jp_fps_code,
      RRR_JP_FPS_CODE,
      RRR_JP_FPS_STATE,
      RRR_JP_FPS_STATE,
      NULL, 0,
      COUNT(rrr_jp_fps_code),
      RRR_JP_FPS_STATE_WORDS,
      COUNT(slps00150_fps_values),
      COUNT(slps00150_fps_writes),
      rrr_jp_gal_code,
      RRR_JP_GAL_CODE,
      COUNT(rrr_jp_gal_code),
      PATCH_MANAGER_FPS_TYPE, NULL, 0,
      NULL, slps00150_shared, COUNT(slps00150_shared),
      slps00150_fps_groups, COUNT(slps00150_fps_groups)
   },
   {
      BEETLE_OPT(patch_slps00150_opt),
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
      slps00150_shared,
      COUNT(slps00150_shared)
   },
   {
      BEETLE_OPT(patch_slps00150_gfx),
      "Graphics Enhancements",
      "Draws the course, the scenery and the other cars twice as far "
      "ahead, and shows the cars' detailed models twice as far, so less "
      "appears from nowhere a short way before the car.",
      slps00150_gfx_values,
      slps00150_gfx_writes,
      rrr_jp_gfx_code,
      RRR_JP_GFX_CODE,
      RRR_JP_GFX_STATE,
      RRR_JP_GFX_STATE + 4,
      slps00150_gfx_old_code,
      COUNT(slps00150_gfx_old_code),
      COUNT(rrr_jp_gfx_code),
      RRR_JP_GFX_STATE_WORDS,
      COUNT(slps00150_gfx_values),
      COUNT(slps00150_gfx_writes),
      NULL, 0, 0,
      /* its far block's ordering table, in what it keeps, is in the
       * game's picture: a savestate from an earlier version goes on with
       * it rather than clear it under the picture being drawn */
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_slps00150_geometry),
      "Geometry Correction",
      "Polygons at their exact positions and textures in perspective. "
      "Internal does it for this game alone at a fraction of PGXP's cost, "
      "and sets PGXP's own options aside while it is on; PGXP leaves it to "
      "PGXP's options.",
      slps00150_geometry_values,
      slps00150_geometry_writes,
      rrr_jp_geom_code,
      RRR_JP_GEOM_CODE,
      RRR_JP_GEOM_PARAM,
      RRR_JP_GEOM_PARAM,
      NULL, 0,
      COUNT(rrr_jp_geom_code), 2,
      COUNT(slps00150_geometry_values),
      COUNT(slps00150_geometry_writes),
      NULL, 0, 0,
      0, NULL, 0,
      NULL,
      NULL, 0
   },
   {
      BEETLE_OPT(patch_slps00150_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      NULL,
      NULL,
      0,
      RRR_JP_FIO_STATE,
      RRR_JP_FIO_STATE,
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
      slps00150_fio_groups, COUNT(slps00150_fio_groups)
   },
   {
      BEETLE_OPT(patch_slps00150_skip),
      "Skip Galaga '88 Minigame at Start",
      "With Fast I/O on: goes from the logos straight to the title, "
      "without the game that is played while the disc loads. Does "
      "nothing while Fast I/O is off or the disc is a real one in a "
      "drive.",
      pm_on_values,
      slps00150_skip_writes,
      rrr_jp_skip_code,
      RRR_JP_SKIP_CODE,
      RRR_JP_SKIP_STATE,
      RRR_JP_SKIP_STATE,
      NULL,
      0,
      COUNT(rrr_jp_skip_code),
      RRR_JP_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(slps00150_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_slps00150_widescreen), slps00150_ws_writes,
         rrr_jp_ws_code, RRR_JP_WS_CODE,
         RRR_JP_WS_STATE, RRR_JP_WS_PARAM,
         RRR_JP_WS_STATE_WORDS, 0)
};
