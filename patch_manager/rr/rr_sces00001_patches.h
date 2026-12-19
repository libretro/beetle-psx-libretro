/* ---- Ridge Racer (Europe), SCES-00001 -----------------------------
 *
 * The patches of SCUS-94300 (patch_manager.c, which says what each does),
 * the same code built for this version's addresses (rr_sces00001.h) and these
 * tables at them: each word the tables replace is the one SCUS-94300 has
 * at the same place in the same routine, found by matching the two
 * executables routine by routine. */
#include "rr_sces00001_fps_code.h"
#include "rr_sces00001_gal_code.h"
#include "rr_sces00001_gfx_code.h"
#include "rr_sces00001_fio_code.h"
#include "rr_sces00001_ws_code.h"
#include "rr_sces00001_skip_code.h"
/* The Real FPS type (real/real_sces00001.py): the race's logic for a tick
 * a field, its phase in the FPS code's state */
#include "rr_sces00001_real_code.h"
typedef char rr_pal_real_phase_fits[
   RR_PAL_REAL_PHASE == RR_PAL_FPS_STATE + 0xFFCu ? 1 : -1];

static const patch_manager_group_t sces00001_fps_groups[] = {
   {sces00001_real_writes, COUNT(sces00001_real_writes), {0u, 0u},
      rr_pal_real_code, RR_PAL_REAL_CODE, COUNT(rr_pal_real_code), 1}
};

#define RR_PAL_VSYNC      JAL(RR_PAL_FPS_CODE + 0x00)
#define RR_PAL_WAIT       JAL(RR_PAL_FPS_CODE + 0x08)
#define RR_PAL_PAD        JAL(RR_PAL_FPS_CODE + 0x10)
#define RR_PAL_CD         JAL(RR_PAL_FPS_CODE + 0x18)
#define RR_PAL_SOUND      JAL(RR_PAL_FPS_CODE + 0x20)
#define RR_PAL_DISPATCH   JAL(RR_PAL_FPS_CODE + 0x28)
#define RR_PAL_TRACK1     JAL(RR_PAL_FPS_CODE + 0x30)
#define RR_PAL_TRACK2     JAL(RR_PAL_FPS_CODE + 0x38)
#define RR_PAL_SCENERY1   JAL(RR_PAL_FPS_CODE + 0x40)
#define RR_PAL_SCENERY2   JAL(RR_PAL_FPS_CODE + 0x48)
#define RR_PAL_SPIN       JAL(RR_PAL_FPS_CODE + 0x50)
#define RR_PAL_SWING      JAL(RR_PAL_FPS_CODE + 0x58)
#define RR_PAL_WINDOW     JAL(RR_PAL_FPS_CODE + 0x60)
#define RR_PAL_GALRAND    JAL(RR_PAL_FPS_CODE + 0x70)
#define RR_PAL_STREAM     JAL(RR_PAL_FPS_CODE + 0x78)
#define RR_PAL_ROTOR      JAL(RR_PAL_FPS_CODE + 0x80)
#define RR_PAL_NAMERING   JAL(RR_PAL_FPS_CODE + 0x88)
#define RR_PAL_NAMEBACK   JAL(RR_PAL_FPS_CODE + 0x90)
#define RR_PAL_NAMEVIEW   JAL(RR_PAL_FPS_CODE + 0x98)
#define RR_PAL_NAMEWAVE   JAL(RR_PAL_FPS_CODE + 0xA0)
#define RR_PAL_NAMETILT   JAL(RR_PAL_FPS_CODE + 0xA8)
#define RR_PAL_ROLL       JAL(RR_PAL_FPS_CODE + 0xB0)
#define RR_PAL_GALAXIAN   JAL(RR_PAL_GAL_WAIT)
#define RR_PAL_GFX_CELLS  JAL(RR_PAL_GFX_CODE + 0x00)
#define RR_PAL_GFX_MORE   JAL(RR_PAL_GFX_CODE + 0x08)
#define RR_PAL_GEOM_PARAM 0x80820008u
#define RR_PAL_GEOM_CODE  0x80820010u

static const patch_manager_write_t sces00001_fps_writes[] = {
   {0x80011F04u, RR_PAL_CD, 0x0C00E9C1u},
   {0x80011F0Cu, RR_PAL_SOUND, 0x0C00EBA0u},
   {0x80011F38u, RR_PAL_DISPATCH, 0x0040F809u},
   {0x80011F50u, RR_PAL_WAIT, 0x0C013C5Fu},
   {0x80011F8Cu, 0x00000000u, 0x0C013C5Fu},
   {0x80011F94u, RR_PAL_PAD, 0x0C00B913u},
   {0x80015598u, RR_PAL_TRACK1, 0x0C00D1D5u},
   {0x800155B8u, RR_PAL_TRACK2, 0x0C00D2DCu},
   {0x8001564Cu, RR_PAL_SCENERY1, 0x0C00DB80u},
   {0x8001565Cu, RR_PAL_SCENERY2, 0x0C0057CEu},
   {0x80012930u, RR_PAL_TRACK1, 0x0C00D1D5u},
   {0x80012950u, RR_PAL_TRACK2, 0x0C00D2DCu},
   {0x80012D48u, RR_PAL_SCENERY1, 0x0C00DB80u},
   {0x80012D58u, RR_PAL_SCENERY2, 0x0C0057CEu},
   {0x800167F8u, RR_PAL_SPIN, 0x0C00613Fu},
   {0x80016F20u, RR_PAL_SWING, 0x0C012584u},
   {0x80015CB4u, RR_PAL_ROLL, 0x0C00615Au},
   {0x8001584Cu, RR_PAL_WINDOW, 0x0C00A587u},
   {0x8002E188u, RR_PAL_GALAXIAN, 0x0C013C5Fu},
   {0x8002D98Cu, RR_PAL_GALRAND, 0x0C0105F9u},
   {0x80011F48u, RR_PAL_STREAM, 0x0C00E032u},
   {0x80039230u, RR_PAL_ROTOR, 0x0C006124u},
   {0x8003C584u, RR_PAL_NAMERING, 0x0C00EF39u},
   {0x8003C58Cu, RR_PAL_NAMEBACK, 0x0C006661u},
   {0x8003BD8Cu, RR_PAL_NAMEVIEW, 0x0C006175u},
   {0x8003BF00u, RR_PAL_NAMEWAVE, 0x0C012584u},
   {0x8003BFACu, RR_PAL_NAMETILT, 0x0C012584u},
   {0x8003C020u, RR_PAL_SWING, 0x0C012584u},
   {0x8002E0DCu, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8002E16Cu, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8002E2FCu, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8002E310u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x800334A8u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x800380FCu, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x80038184u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x800383C0u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x80038468u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x80044360u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x80044394u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004B7F4u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004B838u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004BA38u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004BA78u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004BE08u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004BE58u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C2B4u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C328u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C380u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C4E8u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C5F0u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C944u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004C9E4u, RR_PAL_VSYNC, 0x0C013C5Fu},
   {0x8004CA20u, RR_PAL_VSYNC, 0x0C013C5Fu}
};

static const patch_manager_write_t sces00001_gfx_writes[] = {
   {0x8001554Cu, RR_PAL_GFX_CELLS, 0x0C0049ABu},
   {0x800128E4u, RR_PAL_GFX_CELLS, 0x0C0049ABu},
   {0x800155D8u, RR_PAL_GFX_MORE, 0x0C011BBCu},
   {0x80012970u, RR_PAL_GFX_MORE, 0x0C011BBCu},
   {0x80021038u, 0x28621A00u, 0x28620D00u},
   {0x800213FCu, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rr/rr_gfx_cull.S) */
   {0x8002103Cu, J(RR_PAL_GFX_LOD_FULL), 0x104000EFu},
   {0x80021400u, J(RR_PAL_GFX_LOD_SIMPLE), 0x1040002Au},
   {0x800214ACu, J(RR_PAL_GFX_LOD_DONE), 0x12C00003u},
   {0x80034A38u, J(RR_PAL_GFX_CULL_80034A38), 0x00529007u},
   {0x80034E48u, J(RR_PAL_GFX_CULL_80034E48), 0x00529007u},
   {0x80035008u, J(RR_PAL_GFX_CULL_80035008), 0x00621007u},
   {0x80035118u, J(RR_PAL_GFX_CULL_80035118), 0x00434807u},
   {0x80035280u, J(RR_PAL_GFX_CULL_80035280), 0x00621007u},
   {0x80035390u, J(RR_PAL_GFX_CULL_80035390), 0x00434807u},
   {0x80035504u, J(RR_PAL_GFX_CULL_80035504), 0x00621007u},
   {0x80035698u, J(RR_PAL_GFX_CULL_80035698), 0x00621007u},
   {0x800357BCu, J(RR_PAL_GFX_CULL_800357BC), 0x00434807u},
   {0x80035938u, J(RR_PAL_GFX_CULL_80035938), 0x00621007u},
   {0x80035A38u, J(RR_PAL_GFX_CULL_80035A38), 0x00434807u},
   {0x80035BACu, J(RR_PAL_GFX_CULL_80035BAC), 0x00621007u},
   {0x80035DDCu, J(RR_PAL_GFX_CULL_80035DDC), 0x00621007u},
   {0x800360D8u, J(RR_PAL_GFX_CULL_800360D8), 0x00508007u},
   {0x8003623Cu, J(RR_PAL_GFX_CULL_8003623C), 0x00621007u},
   {0x8003633Cu, J(RR_PAL_GFX_CULL_8003633C), 0x00434007u},
   {0x800364B0u, J(RR_PAL_GFX_CULL_800364B0), 0x00621007u},
   {0x80036650u, J(RR_PAL_GFX_CULL_80036650), 0x00621007u},
   {0x80036938u, J(RR_PAL_GFX_CULL_80036938), 0x00508007u},
   {0x80036A7Cu, J(RR_PAL_GFX_CULL_80036A7C), 0x00621007u},
   {0x80036B8Cu, J(RR_PAL_GFX_CULL_80036B8C), 0x00434007u},
   {0x80036D00u, J(RR_PAL_GFX_CULL_80036D00), 0x00621007u},
   {0x80036F94u, J(RR_PAL_GFX_CULL_80036F94), 0x00621007u},
   {0x8003729Cu, J(RR_PAL_GFX_CULL_8003729C), 0x00518807u},
   {0x800374D8u, J(RR_PAL_GFX_CULL_800374D8), 0x00621007u},
   {0x800377D4u, J(RR_PAL_GFX_CULL_800377D4), 0x00518807u},
   {0x800379C8u, J(RR_PAL_GFX_CULL_800379C8), 0x00621007u},
   {0x800473D8u, J(RR_PAL_GFX_CULL_800473D8), 0x00431007u},
   {0x800475D0u, J(RR_PAL_GFX_CULL_800475D0), 0x00431007u},
   {0x80047D54u, J(RR_PAL_GFX_CULL_80047D54), 0x00431007u}
};

static const patch_manager_write_t sces00001_geometry_writes[] = {
   {0x80034888u, 0x10600065u, 0x10600061u},
   {0x8003488Cu, 0x00009821u, 0x00029E03u},
   {0x80034894u, 0x82330009u, 0x00000000u},
   {0x80034C98u, 0x10600065u, 0x10600061u},
   {0x80034C9Cu, 0x0000A021u, 0x0002A603u},
   {0x80034CA4u, 0x82340009u, 0x00000000u},
   {0x80035F18u, 0x1040006Cu, 0x10400061u},
   {0x80035F1Cu, 0x0000A821u, 0x00000000u},
   {0x80036778u, 0x1040006Cu, 0x10400061u},
   {0x8003677Cu, 0x0000A821u, 0x00000000u},
   {0x80037614u, 0x1040006Cu, 0x10400061u},
   {0x80037618u, 0x0000A821u, 0x00000000u},
   {0x800370D4u, 0x1040006Au, 0x10400067u},
   {0x8004895Cu, 0xC8AE005Cu, 0x8CAE005Cu},
   {0x80048960u, 0xE88E0008u, 0x8CAF0060u},
   {0x80048964u, 0xC8AE0060u, 0xAC8E0008u},
   {0x80048968u, 0xE88E0018u, 0xAC8F0018u},
   {0x80042210u, J(RR_PAL_GEOM_CODE), 0x03E00008u}
};

static const uint32_t sces00001_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x248419BCu,
   0x0C010285u, 0x00000000u, 0x0C013C5Bu, 0x00002021u, 0x34040003u,
   0x0C013B18u, 0x00002821u, 0x08013CD4u, 0x00000000u, 0x3C028008u,
   0x8C42E574u, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};

#define RR_PAL_LOOP_VSYNC 0x8004F2ECu

static const patch_manager_loop_t sces00001_loops[] = {
   {RR_PAL_LOOP_VSYNC, sces00001_loop_vsync, COUNT(sces00001_loop_vsync)}
};

static const patch_manager_shared_t sces00001_waits = {
   sces00001_loops, COUNT(sces00001_loops)
};

static const patch_manager_shared_t *const sces00001_shared[] = {
   &sces00001_waits
};

static const uint32_t sces00001_geometry_code[] = {
   0x3C018013u, /* lui   $at, the frame's word */
   0x8C2163D8u, /* lw    $at, the frame        */
   0x00000000u, /* nop                        */
   0x24210B6Cu, /* addiu $at, $at, 0x0b6c     */
   0x14220002u, /* bne   $at, $v0, the jr     */
   0x3C011F80u, /* lui   $at, 0x1f80          */
   0xAC21206Cu, /* sw    $at, 0x206c($at)     a picture begins */
   0x03E00008u, /* jr    $ra                  */
   0x00000000u  /* nop                        */
};

/* Fast I/O (rr_fio.c): the loading routine's call of CdRead and of
 * CdReadSync, as on SCUS-94300 */
static const patch_manager_write_t sces00001_fio_writes[] = {
   {0x80032CA0u, JAL(RR_PAL_FIO_CODE), 0x0C012BE0u},
   {0x80032CBCu, JAL(RR_PAL_FIO_CODE + 0x08), 0x0C012BD8u},
   /* the load's last loop asking how long the game played while the
    * disc loads has run: rr_fio_gal */
   {0x80033080u, JAL(RR_PAL_FIO_CODE + 0x10), 0x0C00B393u}
};

/* Skip Galaxian Minigame at Start (rr_skip.S): the load's calls of the
 * game's frame and of its frame's end, every one but the frame its start
 * draws to no screen, and the last loop's read of the pad */
static const patch_manager_write_t sces00001_skip_writes[] = {
   {0x80032C68u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80032C88u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80032CA8u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80032CE4u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80033094u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80038398u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x800383DCu, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80038458u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80038484u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x800385A0u, JAL(RR_PAL_SKIP_CODE), 0x0C00B87Fu},
   {0x80032C70u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80032C90u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80032CB0u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80032CECu, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x8003309Cu, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x800383D4u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80038418u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x8003847Cu, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80038598u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x80038650u, JAL(RR_PAL_SKIP_CODE + 0x08), 0x0C00B859u},
   {0x800330A4u, JAL(RR_PAL_SKIP_CODE + 0x10), 0x3C02801Eu},
   {0x800330A8u, 0x00000000u, 0x9442CAFEu}
};

static const patch_manager_write_t sces00001_ws_writes[] = {
   {0x80011EFCu, RR_WS_CLEAR(RR_PAL_WS_CODE),    JAL(0x8004216Cu)},
   {0x8002E274u, RR_WS_GALCLEAR(RR_PAL_WS_CODE), JAL(0x8004216Cu)},
   {0x8004234Cu, RR_WS_OTAG(RR_PAL_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t sces00001_patches[] = {
   {
      BEETLE_OPT(patch_sces00001_fps),
      "FPS Unlock",
      RR_FPS_INFO,
      scus94300_fps_values,
      sces00001_fps_writes,
      rr_pal_fps_code,
      RR_PAL_FPS_CODE,
      RR_PAL_FPS_STATE,
      RR_PAL_FPS_STATE,
      NULL, 0,
      COUNT(rr_pal_fps_code),
      RR_PAL_FPS_STATE_WORDS,
      COUNT(scus94300_fps_values),
      COUNT(sces00001_fps_writes),
      rr_pal_gal_code,
      RR_PAL_GAL_CODE,
      COUNT(rr_pal_gal_code),
      PATCH_MANAGER_FPS_TYPE,
      rr_real_fps_values_pal, COUNT(rr_real_fps_values_pal),
      NULL, sces00001_shared, COUNT(sces00001_shared),
      sces00001_fps_groups, COUNT(sces00001_fps_groups)
   },
   {
      BEETLE_OPT(patch_sces00001_opt),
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
      sces00001_shared,
      COUNT(sces00001_shared)
   },
   {
      BEETLE_OPT(patch_sces00001_gfx),
      "Graphics Enhancements",
      RR_GFX_INFO,
      scus94300_gfx_values,
      sces00001_gfx_writes,
      rr_pal_gfx_code,
      RR_PAL_GFX_CODE,
      RR_PAL_GFX_STATE,
      RR_PAL_GFX_PARAM,
      scus94300_gfx_old_code,
      COUNT(scus94300_gfx_old_code),
      COUNT(rr_pal_gfx_code),
      RR_PAL_GFX_STATE_WORDS,
      COUNT(scus94300_gfx_values),
      COUNT(sces00001_gfx_writes),
      NULL, 0, 0,
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_sces00001_geometry),
      "Geometry Correction",
      RR_GEOMETRY_INFO,
      scus94300_geometry_values,
      sces00001_geometry_writes,
      sces00001_geometry_code,
      RR_PAL_GEOM_CODE,
      RR_PAL_GEOM_PARAM,
      RR_PAL_GEOM_PARAM,
      NULL, 0,
      COUNT(sces00001_geometry_code), 2,
      COUNT(scus94300_geometry_values),
      COUNT(sces00001_geometry_writes)
   },
   {
      BEETLE_OPT(patch_sces00001_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      sces00001_fio_writes,
      rr_pal_fio_code,
      RR_PAL_FIO_CODE,
      RR_PAL_FIO_STATE,
      RR_PAL_FIO_STATE,
      NULL,
      0,
      COUNT(rr_pal_fio_code),
      RR_PAL_FIO_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(sces00001_fio_writes),
      NULL, 0, 0,
      PATCH_MANAGER_IMAGE_READ,
      NULL, 0,
      "enabled",
      NULL, 0
   },
   {
      BEETLE_OPT(patch_sces00001_skip),
      "Skip Galaxian Minigame at Start",
      RR_SKIP_INFO,
      pm_on_values,
      sces00001_skip_writes,
      rr_pal_skip_code,
      RR_PAL_SKIP_CODE,
      RR_PAL_SKIP_STATE,
      RR_PAL_SKIP_STATE,
      NULL,
      0,
      COUNT(rr_pal_skip_code),
      RR_PAL_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(sces00001_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_sces00001_widescreen), sces00001_ws_writes,
         rr_pal_ws_code, RR_PAL_WS_CODE,
         RR_PAL_WS_STATE, RR_PAL_WS_PARAM,
         RR_PAL_WS_STATE_WORDS, 0)
};
