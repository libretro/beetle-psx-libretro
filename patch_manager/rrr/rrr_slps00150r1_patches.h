/* ---- Ridge Racer Revolution (Japan) (Rev 1), SLPS-00150 ---------------
 *
 * As rrr_slps00150_patches.h, for the Rev 1 disc's executable, at its
 * addresses (rrr_slps00150r1.h). The options are the first version's:
 * the patches are in the same order with the same settings. */
#include "rrr_slps00150r1_fps_code.h"
/* The Real FPS type (real/real_slps00150r1.py, the USA disc's found again) */
#include "rrr_slps00150r1_real_code.h"
typedef char rrr_jp1_real_phase_fits[
   RRR_JP1_REAL_PHASE == RRR_JP1_FPS_STATE + 0x17FCu ? 1 : -1];
#include "rrr_slps00150r1_gal_code.h"

#define RRR_JP1_VSYNC    JAL(RRR_JP1_FPS_CODE + 0x00)
#define RRR_JP1_WAIT     JAL(RRR_JP1_FPS_CODE + 0x08)
#define RRR_JP1_PAD      JAL(RRR_JP1_FPS_CODE + 0x10)
#define RRR_JP1_CD       JAL(RRR_JP1_FPS_CODE + 0x18)
#define RRR_JP1_MUSIC    JAL(RRR_JP1_FPS_CODE + 0x20)
#define RRR_JP1_TIME     JAL(RRR_JP1_FPS_CODE + 0x28)
#define RRR_JP1_DISPATCH JAL(RRR_JP1_FPS_CODE + 0x30)
#define RRR_JP1_SPIN     JAL(RRR_JP1_FPS_CODE + 0x38)
#define RRR_JP1_SWING    JAL(RRR_JP1_FPS_CODE + 0x40)
#define RRR_JP1_ROTOR    JAL(RRR_JP1_FPS_CODE + 0x48)
#define RRR_JP1_STREAM   JAL(RRR_JP1_FPS_CODE + 0x50)
/* the calls that draw, in the order of rr_calls in rrr_fps.c */
#define RRR_JP1_CALL(i)  JAL(RRR_JP1_FPS_CODE + 0x58 + 8 * (i))
#define RRR_JP1_VIEW          RRR_JP1_CALL(0)
#define RRR_JP1_CAR           RRR_JP1_CALL(1)
#define RRR_JP1_CAR_LIT       RRR_JP1_CALL(2)
#define RRR_JP1_GAUGES        RRR_JP1_CALL(3)
#define RRR_JP1_FADE          RRR_JP1_CALL(4)
#define RRR_JP1_TIME_UP       RRR_JP1_CALL(5)
#define RRR_JP1_COURSE        RRR_JP1_CALL(6)
#define RRR_JP1_ROADSIDE      RRR_JP1_CALL(7)
#define RRR_JP1_CARS          RRR_JP1_CALL(8)
#define RRR_JP1_MIRROR        RRR_JP1_CALL(9)
#define RRR_JP1_FLYER_B       RRR_JP1_CALL(10)
#define RRR_JP1_FLYER_C       RRR_JP1_CALL(11)
#define RRR_JP1_FLYER_A       RRR_JP1_CALL(12)
#define RRR_JP1_TICKER        RRR_JP1_CALL(13)
#define RRR_JP1_WINDOW        RRR_JP1_CALL(14)
#define RRR_JP1_LOGO          RRR_JP1_CALL(15)
#define RRR_JP1_REPLAY_CARS   RRR_JP1_CALL(16)
#define RRR_JP1_REPLAY_TEXT   RRR_JP1_CALL(17)
#define RRR_JP1_CREDITS       RRR_JP1_CALL(18)
#define RRR_JP1_CREDITS_CARS  RRR_JP1_CALL(19)
#define RRR_JP1_BOARD         RRR_JP1_CALL(20)
#define RRR_JP1_BANNER        RRR_JP1_CALL(21)
/* after the calls */
/* rrr_gal.c's, in patch memory; the entry here that it took the place
 * of (after the 22 calls) is left to what was in it when a state was
 * made */
#define RRR_JP1_GALAXIAN JAL(RRR_JP1_GAL_WAIT)
/* jal VSync */
#define RRR_JP1_OLD      0x0C018E44u

static const patch_manager_write_t slps00150r1_fps_writes[] = {
   /* the loop: CD, music, time played, handler, wait (the VSync(0) after
    * it goes), pad */
   {0x80019C14u, RRR_JP1_CD, 0x0C00F386u},
   {0x80019C1Cu, RRR_JP1_MUSIC, 0x0C009369u},
   {0x80019C24u, RRR_JP1_TIME, 0x0C00F619u},
   {0x80019CACu, RRR_JP1_STREAM, 0x0C00C6EDu},
   {0x80019C70u, RRR_JP1_DISPATCH, 0x0040F809u},
   {0x80019DBCu, RRR_JP1_WAIT, 0x0C018E44u},
   {0x80019DDCu, 0x00000000u, 0x0C018E44u},
   {0x80019E14u, RRR_JP1_PAD, 0x0C010048u},
   /* what turns by the tick's count beside the course and over it */
   {0x800374D0u, RRR_JP1_SPIN, 0x0C0149C2u},
   {0x80037B48u, RRR_JP1_SWING, 0x0C01793Eu},
   {0x80034500u, RRR_JP1_ROTOR, 0x0C0149A6u},
   /* the handlers' calls that draw, and the views' settings and cars */
   {0x8002C090u, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002CD40u, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002CED8u, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002CFECu, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002D16Cu, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002D454u, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8003C408u, RRR_JP1_VIEW, 0x0C0149FAu},
   {0x8002C0E8u, RRR_JP1_CAR, 0x0C006D83u},
   {0x8002CDB4u, RRR_JP1_CAR, 0x0C006D83u},
   {0x8002D490u, RRR_JP1_CAR, 0x0C006D83u},
   {0x8003C460u, RRR_JP1_CAR, 0x0C006D83u},
   {0x8002C0D0u, RRR_JP1_CAR_LIT, 0x0C00EC99u},
   {0x8002CD9Cu, RRR_JP1_CAR_LIT, 0x0C00EC99u},
   {0x8002D478u, RRR_JP1_CAR_LIT, 0x0C00EC99u},
   {0x8003C448u, RRR_JP1_CAR_LIT, 0x0C00EC99u},
   {0x80024474u, RRR_JP1_GAUGES, 0x0C004E36u},
   {0x80024418u, RRR_JP1_FADE, 0x0C006449u},
   {0x80027278u, RRR_JP1_FADE, 0x0C006449u},
   {0x8003135Cu, RRR_JP1_FADE, 0x0C006449u},
   {0x80024464u, RRR_JP1_TIME_UP, 0x0C00BB09u},
   {0x80024484u, RRR_JP1_COURSE, 0x0C010C74u},
   {0x8005264Cu, RRR_JP1_COURSE, 0x0C010C74u},
   {0x800271B0u, RRR_JP1_COURSE, 0x0C010C74u},
   {0x80031374u, RRR_JP1_COURSE, 0x0C010C74u},
   {0x8002448Cu, RRR_JP1_ROADSIDE, 0x0C008423u},
   {0x80052654u, RRR_JP1_ROADSIDE, 0x0C008423u},
   {0x800271B8u, RRR_JP1_ROADSIDE, 0x0C008423u},
   {0x8003137Cu, RRR_JP1_ROADSIDE, 0x0C008423u},
   {0x8002449Cu, RRR_JP1_CARS, 0x0C007CC2u},
   {0x8005265Cu, RRR_JP1_CARS, 0x0C007CC2u},
   {0x800244A4u, RRR_JP1_MIRROR, 0x0C0127FDu},
   {0x800244F4u, RRR_JP1_FLYER_B, 0x0C00D0DCu},
   {0x800244FCu, RRR_JP1_FLYER_C, 0x0C00D352u},
   {0x80024504u, RRR_JP1_FLYER_A, 0x0C00D4BAu},
   {0x800313C4u, RRR_JP1_FLYER_A, 0x0C00D4BAu},
   {0x80024538u, RRR_JP1_TICKER, 0x0C00E8BFu},
   {0x80052664u, RRR_JP1_TICKER, 0x0C00E8BFu},
   {0x800271C8u, RRR_JP1_TICKER, 0x0C00E8BFu},
   {0x800313CCu, RRR_JP1_TICKER, 0x0C00E8BFu},
   {0x80024750u, RRR_JP1_WINDOW, 0x0C00B7C3u},
   {0x80052670u, RRR_JP1_LOGO, 0x0C011D4Eu},
   {0x800271C0u, RRR_JP1_REPLAY_CARS, 0x0C007CEAu},
   {0x800271D8u, RRR_JP1_REPLAY_TEXT, 0x0C012054u},
   {0x8003136Cu, RRR_JP1_CREDITS, 0x0C00C2DCu},
   {0x80031384u, RRR_JP1_CREDITS_CARS, 0x0C007CFCu},
   {0x80023BB4u, RRR_JP1_BOARD, 0x0C00BF4Du},
   {0x80023CC8u, RRR_JP1_BOARD, 0x0C00BF4Du},
   {0x80024300u, RRR_JP1_BANNER, 0x0C00BAB9u},
   /* VSync() */
   {0x800183D0u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x800258D4u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80029E20u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80029EB0u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80029EC4u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80029F3Cu, RRR_JP1_GALAXIAN, RRR_JP1_OLD},
   {0x8002A220u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x8002A234u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x8002DA18u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80031BE8u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80031C70u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80059AE0u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80059B18u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80060174u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x800601ACu, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80060328u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x8006035Cu, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x800606C4u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80060710u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80060B30u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80060B98u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80060BF0u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80060D58u, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x80060E34u, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x8006117Cu, RRR_JP1_VSYNC, RRR_JP1_OLD}, {0x8006121Cu, RRR_JP1_VSYNC, RRR_JP1_OLD},
   {0x80061258u, RRR_JP1_VSYNC, RRR_JP1_OLD}
};

/* The code's setting is loops a tick: vertical blanks in two fields, as
 * Ridge Racer's */
static const patch_manager_value_t slps00150r1_fps_values[] = {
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
static const uint32_t slps00150r1_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x248421F8u,
   0x0C00FFFBu, 0x00000000u, 0x0C01582Fu, 0x00002021u, 0x34040003u,
   0x0C01584Bu, 0x00002821u, 0x08018EB9u, 0x00000000u, 0x3C028007u,
   0x8C4269B4u, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t slps00150r1_loops[] = {
   {0x80063A80u, slps00150r1_loop_vsync, COUNT(slps00150r1_loop_vsync)}
};

static const patch_manager_shared_t slps00150r1_waits = {
   slps00150r1_loops, COUNT(slps00150r1_loops)
};

static const patch_manager_shared_t *const slps00150r1_shared[] = {
   &slps00150r1_waits
};


/* Graphics Enhancements, as Ridge Racer's: the course, what stands by it
 * and the other cars drawn twice as far, the cars' detailed models twice
 * as far. rrr_gfx.c is the code and says how. The writes: the
 * course routine's calls that make its list and that put the game's
 * stack back after it draws (FPS Unlock's words call the routine itself,
 * and are left alone), the cars' model distances, and the game's depth
 * culls */
#include "rrr_slps00150r1_gfx_code.h"

static const patch_manager_write_t slps00150r1_gfx_writes[] = {
   {0x800431E8u, JAL(RRR_JP1_GFX_CODE), 0x0C010BC7u},
   {0x80043214u, JAL(RRR_JP1_GFX_MORE), 0x0C011022u},
   /* a car's model by its distance from the camera (the two distances
    * summed): the whole one to 0xd00, the simple one to 0x2500, none
    * past it; in the routine for the race and in the one for the
    * replays. Twice as far */
   {0x8001B724u, 0x28621A00u, 0x28620D00u},
   {0x8001BCF8u, 0x28624A00u, 0x28622500u},
   {0x8003B364u, 0x28621A00u, 0x28620D00u},
   {0x8003BBFCu, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rrr_gfx_cull.S) */
   {0x8001B728u, J(RRR_JP1_GFX_LOD_FULL_8001B728), 0x10400173u},
   {0x8001BCFCu, J(RRR_JP1_GFX_LOD_SIMPLE_8001BCFC), 0x10400027u},
   {0x8001BD9Cu, J(RRR_JP1_GFX_LOD_DONE_8001BD9C), 0x12C00003u},
   {0x8003B368u, J(RRR_JP1_GFX_LOD_FULL_8003B368), 0x10400224u},
   {0x8003BC00u, J(RRR_JP1_GFX_LOD_SIMPLE_8003BC00), 0x1040007Fu},
   {0x8003BE00u, J(RRR_JP1_GFX_LOD_DONE_8003BE00), 0x12E00003u},
   /* the place in the ordering table a depth gives, which in the far
    * block leaves out what the game draws itself
    * (rrr_gfx_cull.S) */
   {0x80052F90u, J(RRR_JP1_GFX_CULL_80052F90), 0x2443FFFFu},
   {0x800531E8u, J(RRR_JP1_GFX_CULL_800531E8), 0x2443FFFFu},
   {0x80053434u, J(RRR_JP1_GFX_CULL_80053434), 0x2443FFFFu},
   {0x80053AF8u, J(RRR_JP1_GFX_CULL_80053AF8), 0x2443FFFFu},
   {0x80053E8Cu, J(RRR_JP1_GFX_CULL_80053E8C), 0x2443FFFFu},
   {0x80054070u, J(RRR_JP1_GFX_CULL_80054070), 0x2443FFFFu},
   {0x800542C8u, J(RRR_JP1_GFX_CULL_800542C8), 0x2443FFFFu},
   {0x80054490u, J(RRR_JP1_GFX_CULL_80054490), 0x2443FFFFu},
   {0x800547B8u, J(RRR_JP1_GFX_CULL_800547B8), 0x2443FFFFu},
   {0x80054A7Cu, J(RRR_JP1_GFX_CULL_80054A7C), 0x2443FFFFu},
   {0x80054C6Cu, J(RRR_JP1_GFX_CULL_80054C6C), 0x2443FFFFu},
   {0x80054F10u, J(RRR_JP1_GFX_CULL_80054F10), 0x2443FFFFu},
   {0x800550C8u, J(RRR_JP1_GFX_CULL_800550C8), 0x2443FFFFu},
   {0x80055460u, J(RRR_JP1_GFX_CULL_80055460), 0x2443FFFFu},
   {0x800556C4u, J(RRR_JP1_GFX_CULL_800556C4), 0x2443FFFFu},
   {0x80055888u, J(RRR_JP1_GFX_CULL_80055888), 0x2443FFFFu},
   {0x80055BC0u, J(RRR_JP1_GFX_CULL_80055BC0), 0x2443FFFFu},
   {0x80055E70u, J(RRR_JP1_GFX_CULL_80055E70), 0x2443FFFFu}
};

/* Where earlier versions of the code were kept: the first put its
 * primitives in the game's own buffer and drew the cars' farther models
 * in the game's time, the second reached 14 cells from the camera, the
 * third every zone */
static const uint32_t slps00150r1_gfx_old_code[] = {
   0x808A0000u, 0x808A8000u, 0x808B0000u
};

/* The setting is the zones either way of the camera's that are drawn
 * (rrr_gfx.c's rrr_gfx_less has the places with fewer). The GPU's own
 * clock: what the patch draws more is read from patch
 * memory (rrr_gfx.c's buffers), which takes none of the GPU's time, so a
 * race waits for its pictures as it does without the patch */
static const patch_manager_value_t slps00150r1_gfx_values[] = {
   {"enabled", "ON", 4, 0, 0, 0, 0, 0, 0}
};

/* Geometry Correction: what the game copies a polygon's corners with
 * keeps them known for the vertices they are, as Wipeout's and Ridge
 * Racer's: wipeout/gen_geom.py says how, and makes the code and the
 * writes */
#include "rrr_slps00150r1_geom_code.h"

static const patch_manager_value_t slps00150r1_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

static const patch_manager_group_t slps00150r1_fps_groups[] = {
   {slps00150r1_real_writes, COUNT(slps00150r1_real_writes), {0u, 0u},
      rrr_jp1_real_code, RRR_JP1_REAL_CODE, COUNT(rrr_jp1_real_code), 1}
};

/* Fast I/O, as the USA disc's (rrr_slus00214_patches.h says what each
 * word is): the same calls, found by the words around them */
#include "rrr_slps00150r1_fio_code.h"
#define RRR_JP1_FIO_CDREAD_OLD 0x0C017E31u
#define RRR_JP1_FIO_CDSYNC_OLD 0x0C017E29u
static const patch_manager_write_t slps00150r1_fio_writes[] = {
   {0x8003C68Cu, JAL(RRR_JP1_FIO_CODE), RRR_JP1_FIO_CDREAD_OLD},
   {0x8003C750u, JAL(RRR_JP1_FIO_CODE), RRR_JP1_FIO_CDREAD_OLD},
   {0x8003C6A8u, JAL(RRR_JP1_FIO_CODE + 0x08), RRR_JP1_FIO_CDSYNC_OLD},
   {0x8003C75Cu, JAL(RRR_JP1_FIO_CODE + 0x08), RRR_JP1_FIO_CDSYNC_OLD},
   {0x80061FCCu, JAL(RRR_JP1_FIO_CODE), RRR_JP1_FIO_CDREAD_OLD},
   {0x80061FD8u, JAL(RRR_JP1_FIO_CODE + 0x08), RRR_JP1_FIO_CDSYNC_OLD},
   {0x8004DE6Cu, JAL(RRR_JP1_FIO_CODE + 0x10), 0x0C01375Fu},
   {0x8003D83Cu, JAL(RRR_JP1_FIO_CODE + 0x18), 0x0C015BEBu},
   {0x8003F948u, JAL(RRR_JP1_FIO_CODE + 0x20), 0x0C00FE81u},
   {0x8003F9BCu, JAL(RRR_JP1_FIO_CODE + 0x20), 0x0C00FE81u}
};

#include "rrr_slps00150r1_boot_code.h"
static const patch_manager_write_t slps00150r1_boot_writes[] = {
   {0x80081370u, JAL(RRR_JP1_BOOT_CODE), 0x0C021800u},
   {0x8008143Cu, JAL(RRR_JP1_BOOT_CODE), 0x0C021800u},
   {0x80081380u, JAL(RRR_JP1_BOOT_CODE + 0x08), 0x0C0217F8u},
   {0x8008144Cu, JAL(RRR_JP1_BOOT_CODE + 0x08), 0x0C0217F8u},
   {0x80088944u, JAL(RRR_JP1_BOOT_CODE), 0x0C021800u},
   {0x80088950u, JAL(RRR_JP1_BOOT_CODE + 0x08), 0x0C0217F8u}
};

static const patch_manager_group_t slps00150r1_fio_groups[] = {
   {slps00150r1_fio_writes, COUNT(slps00150r1_fio_writes), {0u, 0u},
      rrr_jp1_fio_code, RRR_JP1_FIO_CODE, COUNT(rrr_jp1_fio_code), 0},
   {slps00150r1_boot_writes, COUNT(slps00150r1_boot_writes), {0u, 0u},
      rrr_jp1_boot_code, RRR_JP1_BOOT_CODE, COUNT(rrr_jp1_boot_code), 0}
};

/* Skip Galaga '88 Minigame at Start, as the USA disc's */
#include "rrr_slps00150r1_skip_code.h"
#define RRR_JP1_SKIP_FRAME_OLD 0x0C00A7EAu
#define RRR_JP1_SKIP_END_OLD   0x0C00A7AAu
static const patch_manager_write_t slps00150r1_skip_writes[] = {
   {0x8003C654u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C674u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C694u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C6C0u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C8D4u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C908u, JAL(RRR_JP1_SKIP_CODE), RRR_JP1_SKIP_FRAME_OLD},
   {0x8003C65Cu, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C67Cu, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C69Cu, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C6C8u, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C8DCu, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C910u, JAL(RRR_JP1_SKIP_CODE + 0x08), RRR_JP1_SKIP_END_OLD},
   {0x8003C8A0u, JAL(RRR_JP1_SKIP_CODE + 0x10), 0x3C02801Eu},
   {0x8003C8A4u, 0x00000000u, 0x9442D142u},
   {0x8003C918u, JAL(RRR_JP1_SKIP_CODE + 0x18), 0x3C02801Eu},
   {0x8003C91Cu, 0x00000000u, 0x8C42E270u},
   {0x8002A218u, JAL(RRR_JP1_SKIP_CODE + 0x20), 0x0C015D0Bu}
};

/* Widescreen: Ridge Racer's code (rr/rr_ws.c) for this version: the
 * game's loop's first ClearOTag, that of the game played while it loads,
 * and DrawOTag's call of the GPU's driver */
#include "rrr_slps00150r1_ws_code.h"

static const patch_manager_write_t slps00150r1_ws_writes[] = {
   {0x80019BF8u, RR_WS_CLEAR(RRR_JP1_WS_CODE),    JAL(0x800578D4u)},
   {0x8002A028u, RR_WS_GALCLEAR(RRR_JP1_WS_CODE), JAL(0x800578D4u)},
   {0x80057A08u, RR_WS_OTAG(RRR_JP1_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t slps00150r1_patches[] = {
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
      slps00150r1_fps_values,
      slps00150r1_fps_writes,
      rrr_jp1_fps_code,
      RRR_JP1_FPS_CODE,
      RRR_JP1_FPS_STATE,
      RRR_JP1_FPS_STATE,
      NULL, 0,
      COUNT(rrr_jp1_fps_code),
      RRR_JP1_FPS_STATE_WORDS,
      COUNT(slps00150r1_fps_values),
      COUNT(slps00150r1_fps_writes),
      rrr_jp1_gal_code,
      RRR_JP1_GAL_CODE,
      COUNT(rrr_jp1_gal_code),
      PATCH_MANAGER_FPS_TYPE, NULL, 0,
      NULL, slps00150r1_shared, COUNT(slps00150r1_shared),
      slps00150r1_fps_groups, COUNT(slps00150r1_fps_groups)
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
      slps00150r1_shared,
      COUNT(slps00150r1_shared)
   },
   {
      BEETLE_OPT(patch_slps00150_gfx),
      "Graphics Enhancements",
      "Draws the course, the scenery and the other cars twice as far "
      "ahead, and shows the cars' detailed models twice as far, so less "
      "appears from nowhere a short way before the car.",
      slps00150r1_gfx_values,
      slps00150r1_gfx_writes,
      rrr_jp1_gfx_code,
      RRR_JP1_GFX_CODE,
      RRR_JP1_GFX_STATE,
      RRR_JP1_GFX_STATE + 4,
      slps00150r1_gfx_old_code,
      COUNT(slps00150r1_gfx_old_code),
      COUNT(rrr_jp1_gfx_code),
      RRR_JP1_GFX_STATE_WORDS,
      COUNT(slps00150r1_gfx_values),
      COUNT(slps00150r1_gfx_writes),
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
      slps00150r1_geometry_values,
      slps00150r1_geometry_writes,
      rrr_jp1_geom_code,
      RRR_JP1_GEOM_CODE,
      RRR_JP1_GEOM_PARAM,
      RRR_JP1_GEOM_PARAM,
      NULL, 0,
      COUNT(rrr_jp1_geom_code), 2,
      COUNT(slps00150r1_geometry_values),
      COUNT(slps00150r1_geometry_writes),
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
      RRR_JP1_FIO_STATE,
      RRR_JP1_FIO_STATE,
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
      slps00150r1_fio_groups, COUNT(slps00150r1_fio_groups)
   },
   {
      BEETLE_OPT(patch_slps00150_skip),
      "Skip Galaga '88 Minigame at Start",
      "With Fast I/O on: goes from the logos straight to the title, "
      "without the game that is played while the disc loads. Does "
      "nothing while Fast I/O is off or the disc is a real one in a "
      "drive.",
      pm_on_values,
      slps00150r1_skip_writes,
      rrr_jp1_skip_code,
      RRR_JP1_SKIP_CODE,
      RRR_JP1_SKIP_STATE,
      RRR_JP1_SKIP_STATE,
      NULL,
      0,
      COUNT(rrr_jp1_skip_code),
      RRR_JP1_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(slps00150r1_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_slps00150r1_widescreen), slps00150r1_ws_writes,
         rrr_jp1_ws_code, RRR_JP1_WS_CODE,
         RRR_JP1_WS_STATE, RRR_JP1_WS_PARAM,
         RRR_JP1_WS_STATE_WORDS, 0)
};

/* The Rev 1 executable, which Patch Manager takes for SLPS-00150 while
 * VSync()'s second word is this one's (patch_manager.c's games) */
static const patch_manager_game_t slps00150r1_game = {
   "SLPS-00150", slps00150r1_patches, COUNT(slps00150r1_patches),
   NULL, 0x80063914u, 0x8C4269ECu
};
