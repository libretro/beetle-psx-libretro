/* ---- Ridge Racer Turbo Mode Bonus Disc (USA), SLUS-90049 ----------------
 *
 * The disc's menu starts one of two games: RR30/RIDGE.EXE, the original
 * Ridge Racer rebuilt (the Japanese version's source, a newer compiler,
 * linked at 0x80018000), and RR60, Namco's own 60 fps Turbo Mode. These
 * are the original's: FPS Unlock, Code Optimizations, Graphics
 * Enhancements and Geometry Correction, SCUS-94300's code built with
 * rr_slus90049.h and these tables at its addresses. Its words
 * are in memory only while RR30 runs, so nothing is written in the menu or
 * in RR60. RR30 has no name entry, no ending and no game played while it
 * loads (a plain picture), so their words are not here. */
#include "rr_slus90049_fps_code.h"
#include "rr_slus90049_gfx_code.h"
#include "rr_slus90049_fio_code.h"
#include "rr_slus90049_ws_code.h"
#include "rr_slus90049_rr60_fio_code.h"

#define RR_BONUS_VSYNC      JAL(RR_BONUS_FPS_CODE + 0x00)
#define RR_BONUS_WAIT       JAL(RR_BONUS_FPS_CODE + 0x08)
#define RR_BONUS_PAD        JAL(RR_BONUS_FPS_CODE + 0x10)
#define RR_BONUS_CD         JAL(RR_BONUS_FPS_CODE + 0x18)
#define RR_BONUS_SOUND      JAL(RR_BONUS_FPS_CODE + 0x20)
#define RR_BONUS_DISPATCH   JAL(RR_BONUS_FPS_CODE + 0x28)
#define RR_BONUS_TRACK1     JAL(RR_BONUS_FPS_CODE + 0x30)
#define RR_BONUS_TRACK2     JAL(RR_BONUS_FPS_CODE + 0x38)
#define RR_BONUS_SCENERY1   JAL(RR_BONUS_FPS_CODE + 0x40)
#define RR_BONUS_SCENERY2   JAL(RR_BONUS_FPS_CODE + 0x48)
#define RR_BONUS_SPIN       JAL(RR_BONUS_FPS_CODE + 0x50)
#define RR_BONUS_SWING      JAL(RR_BONUS_FPS_CODE + 0x58)
#define RR_BONUS_WINDOW     JAL(RR_BONUS_FPS_CODE + 0x60)
#define RR_BONUS_GALRAND    JAL(RR_BONUS_FPS_CODE + 0x70)
#define RR_BONUS_STREAM     JAL(RR_BONUS_FPS_CODE + 0x78)
#define RR_BONUS_ROTOR      JAL(RR_BONUS_FPS_CODE + 0x80)
#define RR_BONUS_ROLL       JAL(RR_BONUS_FPS_CODE + 0xB0)
#define RR_BONUS_GFX_CELLS  JAL(RR_BONUS_GFX_CODE + 0x00)
#define RR_BONUS_GFX_MORE   JAL(RR_BONUS_GFX_CODE + 0x08)
#define RR_BONUS_GEOM_PARAM 0x80820008u
#define RR_BONUS_GEOM_CODE  0x80820010u

/* The Real FPS type (real/real_edits.py): the race's logic for a tick a
 * field, its phase in the FPS code's state */
#include "rr_slus90049_real_code.h"
typedef char rr_bonus_real_phase_fits[
   RR_BONUS_REAL_PHASE == RR_BONUS_FPS_STATE + 0xFFCu ? 1 : -1];

/* The settings, as the other versions' with a Real at the console's rate
 * and 60 (and at 50 on a PAL console): a tick of the race a field, the
 * whole of it in each, which takes the CPU at 270% (240% is the least a
 * race was seen to need) */
static const patch_manager_value_t slus90049_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "60fps",     2, 0,   60000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "90fps",     3, 0,   90000,  340, 2},
   {"119.65", "119.65fps", 4, 120, 0,      450, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 450, 2},
   {"120",    "120fps",    4, 0,   120000, 450, 2}
};
static const patch_manager_value_t slus90049_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "50fps",           2, 0,   50000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "75fps",           3, 0,   75000,  340, 2},
   {"119.65", "99.52fps",        4, 120, 0,      450, 2},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 450, 2},
   {"120",    "100fps",          4, 0,   100000, 450, 2}
};

static const patch_manager_group_t slus90049_fps_groups[] = {
   {slus90049_real_writes, COUNT(slus90049_real_writes), {0u, 0u},
      rr_bonus_real_code, RR_BONUS_REAL_CODE, COUNT(rr_bonus_real_code), 1}
};

static const patch_manager_write_t slus90049_fps_writes[] = {
   {0x80019684u, RR_BONUS_CD, 0x0C00D7D9u},
   {0x8001968Cu, RR_BONUS_SOUND, 0x0C00D931u},
   {0x800196ACu, RR_BONUS_DISPATCH, 0x0040F809u},
   {0x800196C4u, RR_BONUS_WAIT, 0x0C010B0Eu},
   {0x800196FCu, 0x00000000u, 0x0C010B0Eu},
   {0x80019704u, RR_BONUS_PAD, 0x0C00BDEAu},
   {0x8001C4B0u, RR_BONUS_TRACK1, 0x0C00C318u},
   {0x8001C4CCu, RR_BONUS_TRACK2, 0x0C00C420u},
   {0x8001C540u, RR_BONUS_SCENERY1, 0x0C00CAA7u},
   {0x8001C54Cu, RR_BONUS_SCENERY2, 0x0C00737Cu},
   {0x80019E68u, RR_BONUS_TRACK1, 0x0C00C318u},
   {0x80019E84u, RR_BONUS_TRACK2, 0x0C00C420u},
   {0x8001A228u, RR_BONUS_SCENERY1, 0x0C00CAA7u},
   {0x8001A234u, RR_BONUS_SCENERY2, 0x0C00737Cu},
   {0x8001D604u, RR_BONUS_SPIN, 0x0C007BF2u},
   {0x8001DC4Cu, RR_BONUS_SWING, 0x0C00F796u},
   {0x8001CB58u, RR_BONUS_ROLL, 0x0C007C0Du},
   {0x8001C704u, RR_BONUS_WINDOW, 0x0C00B075u},
   {0x800196BCu, RR_BONUS_STREAM, 0x0C00CF4Bu},
   {0x80034D04u, RR_BONUS_ROTOR, 0x0C007BD7u},
   {0x8001976Cu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8002F464u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8002F66Cu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8002F680u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80033D58u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80033DBCu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80034040u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80035ED0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80035EE8u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003D5ACu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003D5E0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003D7E4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003D8D0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003D9C4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8003DB14u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80040598u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800405E4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80040818u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80040864u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80040C68u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80040CC0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80041350u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80041398u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80042354u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80042380u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800423B4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8004258Cu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800425B8u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800426F0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800427A4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800427C0u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80042860u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8004287Cu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800428F4u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x8004290Cu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x800429FCu, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80042A84u, RR_BONUS_VSYNC, 0x0C010B0Eu},
   {0x80042AB4u, RR_BONUS_VSYNC, 0x0C010B0Eu}
};

static const patch_manager_write_t slus90049_gfx_writes[] = {
   {0x8001C46Cu, RR_BONUS_GFX_CELLS, 0x0C0066F9u},
   {0x80019E1Cu, RR_BONUS_GFX_CELLS, 0x0C0066F9u},
   {0x8001C4E8u, RR_BONUS_GFX_MORE, 0x0C00F9B6u},
   {0x80019EA0u, RR_BONUS_GFX_MORE, 0x0C00F9B6u},
   {0x800249E4u, 0x28621A00u, 0x28620D00u},
   {0x80024D9Cu, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rr/rr_gfx_cull.S) */
   {0x800249E8u, J(RR_BONUS_GFX_LOD_FULL), 0x104000ECu},
   {0x80024DA0u, J(RR_BONUS_GFX_LOD_SIMPLE), 0x10400029u},
   {0x80024E48u, J(RR_BONUS_GFX_LOD_DONE), 0x12C00003u},
   {0x80030F48u, J(RR_BONUS_GFX_CULL_80030F48), 0x00529007u},
   {0x80031360u, J(RR_BONUS_GFX_CULL_80031360), 0x00529007u},
   {0x80031518u, J(RR_BONUS_GFX_CULL_80031518), 0x00621007u},
   {0x80031628u, J(RR_BONUS_GFX_CULL_80031628), 0x00434807u},
   {0x80031794u, J(RR_BONUS_GFX_CULL_80031794), 0x00621007u},
   {0x800318A8u, J(RR_BONUS_GFX_CULL_800318A8), 0x00434807u},
   {0x80031A20u, J(RR_BONUS_GFX_CULL_80031A20), 0x00621007u},
   {0x80031BB0u, J(RR_BONUS_GFX_CULL_80031BB0), 0x00621007u},
   {0x80031CD0u, J(RR_BONUS_GFX_CULL_80031CD0), 0x00434807u},
   {0x80031E50u, J(RR_BONUS_GFX_CULL_80031E50), 0x00621007u},
   {0x80031F54u, J(RR_BONUS_GFX_CULL_80031F54), 0x00434807u},
   {0x800320CCu, J(RR_BONUS_GFX_CULL_800320CC), 0x00621007u},
   {0x800322ECu, J(RR_BONUS_GFX_CULL_800322EC), 0x00621007u},
   {0x800325D8u, J(RR_BONUS_GFX_CULL_800325D8), 0x00508007u},
   {0x80032714u, J(RR_BONUS_GFX_CULL_80032714), 0x00621007u},
   {0x80032828u, J(RR_BONUS_GFX_CULL_80032828), 0x00434007u},
   {0x800329A0u, J(RR_BONUS_GFX_CULL_800329A0), 0x00621007u},
   {0x80032C34u, J(RR_BONUS_GFX_CULL_80032C34), 0x00621007u},
   {0x80032F44u, J(RR_BONUS_GFX_CULL_80032F44), 0x00518807u},
   {0x80033178u, J(RR_BONUS_GFX_CULL_80033178), 0x00621007u},
   {0x80033478u, J(RR_BONUS_GFX_CULL_80033478), 0x00508007u},
   {0x8003366Cu, J(RR_BONUS_GFX_CULL_8003366C), 0x00621007u},
   {0x8004BEA8u, J(RR_BONUS_GFX_CULL_8004BEA8), 0x00431007u},
   {0x8004C68Cu, J(RR_BONUS_GFX_CULL_8004C68C), 0x00431007u},
   {0x8004C884u, J(RR_BONUS_GFX_CULL_8004C884), 0x00431007u}
};

/* Geometry Correction: SCUS-94300's words (patch_manager.c) where this
 * rebuild has them. The far branch of each routine that splits faces
 * goes to the clamp of the counts with them 0; this compiler put the
 * second subtraction after the first clamp, which then subtracts the
 * slt's 0. It has no routine like SCUS-94300's 0x80035620, whose callers
 * are among the modes it left out */
static const patch_manager_write_t slus90049_geometry_writes[] = {
   /* 0x80030c60, counts in $s4 and $s3 */
   {0x80030D94u, 0x10400065u, 0x10400061u},
   {0x80030D98u, 0x00009821u, 0x00039E03u},
   {0x80030DA0u, 0x82330009u, 0x00000000u},
   /* 0x80031080, the other way round */
   {0x800311A8u, 0x10400066u, 0x10400062u},
   {0x800311ACu, 0x0000A021u, 0x0003A603u},
   {0x800311B4u, 0x82340009u, 0x00000000u},
   /* what stands by the course: $s5 and $s1 or $s4 */
   {0x80032414u, 0x1040006Du, 0x10400062u},
   {0x80032418u, 0x0000A821u, 0x00000000u},
   {0x800332B4u, 0x1040006Du, 0x10400062u},
   {0x800332B8u, 0x0000A821u, 0x00000000u},
   /* the one count: to the negu $s4 */
   {0x80032D74u, 0x1040006Cu, 0x10400069u},
   /* the strip's copies, through SXY2 */
   {0x8003F290u, 0xC8AE005Cu, 0x8CAE005Cu},
   {0x8003F294u, 0xE88E0008u, 0x8CAF0060u},
   {0x8003F298u, 0xC8AE0060u, 0xAC8E0008u},
   {0x8003F29Cu, 0xE88E0018u, 0xAC8F0018u},
   /* ClearOTag's return, its delay slot the stack's addiu */
   {0x8003B478u, J(RR_BONUS_GEOM_CODE), 0x03E00008u}
};

static const uint32_t slus90049_geometry_code[] = {
   0x3C018007u, /* lui   $at, the frame's word */
   0x8C21F5D0u, /* lw    $at, the frame        */
   0x00000000u, /* nop                        */
   0x24210B6Cu, /* addiu $at, $at, 0x0b6c     */
   0x14220002u, /* bne   $at, $v0, the jr     */
   0x3C011F80u, /* lui   $at, 0x1f80          */
   0xAC21206Cu, /* sw    $at, 0x206c($at)     a picture begins */
   0x03E00008u, /* jr    $ra                  */
   0x00000000u  /* nop                        */
};

static const uint32_t slus90049_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Bu, 0x00000000u, 0x3C048002u, 0x0C0105DAu,
   0x248492BCu, 0x0C00E43Au, 0x00002021u, 0x24040003u, 0x0C010B92u,
   0x00002821u, 0x08010B8Eu, 0x00000000u, 0x3C028007u, 0x8C42E92Cu,
   0x00000000u, 0x0044102Au, 0x1440FFE9u, 0x00000000u
};

static const patch_manager_loop_t slus90049_loops[] = {
   {0x80042DD8u, slus90049_loop_vsync, COUNT(slus90049_loop_vsync)}
};

static const patch_manager_shared_t slus90049_waits = {
   slus90049_loops, COUNT(slus90049_loops)
};

static const patch_manager_shared_t *const slus90049_shared[] = {
   &slus90049_waits
};

/* Fast I/O (rr_fio.c): RR30's loading routine (0x8002ffac) has no game
 * played while it loads; its call of CdRead, with the file in s0, and of
 * CdReadSync, answered once after a read the core did */
static const patch_manager_write_t slus90049_fio_writes[] = {
   {0x8002FFECu, JAL(RR_BONUS_FIO_CODE), 0x0C010A2Eu},
   {0x8002FFF8u, JAL(RR_BONUS_FIO_CODE + 0x08), 0x0C010A95u}
};

/* Turbo Mode (RR60): every call of CdRead, each to its own entry of
 * rr_fio_sites.S (RRA_FIO_SITES), and every call of CdReadSync after one */
static const patch_manager_write_t slus90049_rr60_fio_writes[] = {
   {0x800400BCu, JAL(RR_BONUS60_FIO_CODE + 0x08), 0x0C015FBCu},
   {0x800401DCu, JAL(RR_BONUS60_FIO_CODE + 0x10), 0x0C015FBCu},
   {0x800402F8u, JAL(RR_BONUS60_FIO_CODE + 0x18), 0x0C015FBCu},
   {0x80040414u, JAL(RR_BONUS60_FIO_CODE + 0x20), 0x0C015FBCu},
   {0x80040558u, JAL(RR_BONUS60_FIO_CODE + 0x28), 0x0C015FBCu},
   {0x8004068Cu, JAL(RR_BONUS60_FIO_CODE + 0x30), 0x0C015FBCu},
   {0x800407A8u, JAL(RR_BONUS60_FIO_CODE + 0x38), 0x0C015FBCu},
   {0x80040824u, JAL(RR_BONUS60_FIO_CODE + 0x40), 0x0C015FBCu},
   {0x800409D8u, JAL(RR_BONUS60_FIO_CODE + 0x48), 0x0C015FBCu},
   {0x80040AA4u, JAL(RR_BONUS60_FIO_CODE + 0x50), 0x0C015FBCu},
   {0x80057738u, JAL(RR_BONUS60_FIO_CODE + 0x58), 0x0C015FBCu},
   {0x800400C8u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x800401F8u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80040314u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80040430u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80040574u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x800406A8u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x800407B4u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80040830u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x800409F4u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80040AB0u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u},
   {0x80057744u, JAL(RR_BONUS60_FIO_CODE), 0x0C016023u}
};

/* Fast I/O's two parts: RR30's and Turbo Mode's, each in while its own
 * game is in memory (never both) */
static const patch_manager_group_t slus90049_fio_groups[] = {
   {slus90049_fio_writes, COUNT(slus90049_fio_writes), {0u, 0u},
      rr_bonus_fio_code, RR_BONUS_FIO_CODE, COUNT(rr_bonus_fio_code), 0},
   {slus90049_rr60_fio_writes, COUNT(slus90049_rr60_fio_writes), {0u, 0u},
      rr_bonus60_fio_code, RR_BONUS60_FIO_CODE, COUNT(rr_bonus60_fio_code), 0}
};

static const patch_manager_write_t slus90049_ws_writes[] = {
   {0x8001967Cu, RR_WS_CLEAR(RR_BONUS_WS_CODE),    JAL(0x8003B3B8u)},
   {0x8003B5E0u, RR_WS_OTAG(RR_BONUS_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t slus90049_patches[] = {
   {
      BEETLE_OPT(patch_slus90049_fps),
      "FPS Unlock",
      RR_FPS_INFO,
      slus90049_fps_values,
      slus90049_fps_writes,
      rr_bonus_fps_code,
      RR_BONUS_FPS_CODE,
      RR_BONUS_FPS_STATE,
      RR_BONUS_FPS_STATE,
      NULL, 0,
      COUNT(rr_bonus_fps_code),
      RR_BONUS_FPS_STATE_WORDS,
      COUNT(slus90049_fps_values),
      COUNT(slus90049_fps_writes),
      NULL, 0, 0,
      PATCH_MANAGER_FPS_TYPE,
      slus90049_fps_values_pal, COUNT(slus90049_fps_values_pal),
      NULL, slus90049_shared, COUNT(slus90049_shared),
      slus90049_fps_groups, COUNT(slus90049_fps_groups)
   },
   {
      BEETLE_OPT(patch_slus90049_opt),
      "Code Optimizations",
      RR_CO_INFO,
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
      slus90049_shared,
      COUNT(slus90049_shared)
   },
   {
      BEETLE_OPT(patch_slus90049_gfx),
      "Graphics Enhancements",
      RR_GFX_INFO,
      scus94300_gfx_values,
      slus90049_gfx_writes,
      rr_bonus_gfx_code,
      RR_BONUS_GFX_CODE,
      RR_BONUS_GFX_STATE,
      RR_BONUS_GFX_PARAM,
      scus94300_gfx_old_code,
      COUNT(scus94300_gfx_old_code),
      COUNT(rr_bonus_gfx_code),
      RR_BONUS_GFX_STATE_WORDS,
      COUNT(scus94300_gfx_values),
      COUNT(slus90049_gfx_writes),
      NULL, 0, 0,
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_slus90049_geometry),
      "Geometry Correction",
      RR_GEOMETRY_INFO,
      scus94300_geometry_values,
      slus90049_geometry_writes,
      slus90049_geometry_code,
      RR_BONUS_GEOM_CODE,
      RR_BONUS_GEOM_PARAM,
      RR_BONUS_GEOM_PARAM,
      NULL, 0,
      COUNT(slus90049_geometry_code), 2,
      COUNT(scus94300_geometry_values),
      COUNT(slus90049_geometry_writes)
   },
   {
      BEETLE_OPT(patch_slus90049_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      NULL,
      NULL,
      0,
      RR_BONUS_FIO_STATE,
      RR_BONUS_FIO_STATE,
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
      slus90049_fio_groups, COUNT(slus90049_fio_groups)
   },
   RR_WS_PATCH(BEETLE_OPT(patch_slus90049_widescreen), slus90049_ws_writes,
         rr_bonus_ws_code, RR_BONUS_WS_CODE,
         RR_BONUS_WS_STATE, RR_BONUS_WS_PARAM,
         RR_BONUS_WS_STATE_WORDS, PATCH_MANAGER_WIDESCREEN_IN)
};
