/* ---- Ridge Racer (Japan), SLPS-00001 ------------------------------
 *
 * The patches of SCUS-94300 (patch_manager.c, which says what each does),
 * the same code built for this version's addresses (rr_slps00001.h) and these
 * tables at them: each word the tables replace is the one SCUS-94300 has
 * at the same place in the same routine, found by matching the two
 * executables routine by routine. */
#include "rr_slps00001_fps_code.h"
#include "rr_slps00001_gal_code.h"
#include "rr_slps00001_gfx_code.h"
#include "rr_slps00001_fio_code.h"
#include "rr_slps00001_ws_code.h"
#include "rr_slps00001_skip_code.h"
/* The Real FPS type (real/real_slps00001.py): the race's logic for a tick
 * a field, its phase in the FPS code's state before the patch's own count
 * of blanks */
#include "rr_slps00001_real_code.h"
typedef char rr_jp_real_phase_fits[
   RR_JP_REAL_PHASE == RR_JP_FPS_STATE + 0xFECu ? 1 : -1];

static const patch_manager_group_t slps00001_fps_groups[] = {
   {slps00001_real_writes, COUNT(slps00001_real_writes), {0u, 0u},
      rr_jp_real_code, RR_JP_REAL_CODE, COUNT(rr_jp_real_code), 1}
};

#define RR_JP_VSYNC      JAL(RR_JP_FPS_CODE + 0x00)
#define RR_JP_WAIT       JAL(RR_JP_FPS_CODE + 0x08)
#define RR_JP_PAD        JAL(RR_JP_FPS_CODE + 0x10)
#define RR_JP_CD         JAL(RR_JP_FPS_CODE + 0x18)
#define RR_JP_SOUND      JAL(RR_JP_FPS_CODE + 0x20)
#define RR_JP_DISPATCH   JAL(RR_JP_FPS_CODE + 0x28)
#define RR_JP_TRACK1     JAL(RR_JP_FPS_CODE + 0x30)
#define RR_JP_TRACK2     JAL(RR_JP_FPS_CODE + 0x38)
#define RR_JP_SCENERY1   JAL(RR_JP_FPS_CODE + 0x40)
#define RR_JP_SCENERY2   JAL(RR_JP_FPS_CODE + 0x48)
#define RR_JP_SPIN       JAL(RR_JP_FPS_CODE + 0x50)
#define RR_JP_SWING      JAL(RR_JP_FPS_CODE + 0x58)
#define RR_JP_WINDOW     JAL(RR_JP_FPS_CODE + 0x60)
#define RR_JP_GALRAND    JAL(RR_JP_FPS_CODE + 0x70)
#define RR_JP_STREAM     JAL(RR_JP_FPS_CODE + 0x78)
#define RR_JP_ROTOR      JAL(RR_JP_FPS_CODE + 0x80)
#define RR_JP_NAMERING   JAL(RR_JP_FPS_CODE + 0x88)
#define RR_JP_NAMEBACK   JAL(RR_JP_FPS_CODE + 0x90)
#define RR_JP_NAMEVIEW   JAL(RR_JP_FPS_CODE + 0x98)
#define RR_JP_NAMEWAVE   JAL(RR_JP_FPS_CODE + 0xA0)
#define RR_JP_NAMETILT   JAL(RR_JP_FPS_CODE + 0xA8)
#define RR_JP_ROLL       JAL(RR_JP_FPS_CODE + 0xB0)
#define RR_JP_GALAXIAN   JAL(RR_JP_GAL_WAIT)
#define RR_JP_GFX_CELLS  JAL(RR_JP_GFX_CODE + 0x00)
#define RR_JP_GFX_MORE   JAL(RR_JP_GFX_CODE + 0x08)
#define RR_JP_GEOM_PARAM 0x80820008u
#define RR_JP_GEOM_CODE  0x80820010u

static const patch_manager_write_t slps00001_fps_writes[] = {
   {0x80012458u, RR_JP_CD, 0x0C00E7F5u},
   {0x80012460u, RR_JP_SOUND, 0x0C00E9D2u},
   {0x8001248Cu, RR_JP_DISPATCH, 0x0040F809u},
   {0x800124A4u, RR_JP_WAIT, 0x0C012358u},
   {0x800124E0u, 0x00000000u, 0x0C012358u},
   {0x800124E8u, RR_JP_PAD, 0x0C00B9DEu},
   {0x800157A0u, RR_JP_TRACK1, 0x0C00D014u},
   {0x800157C0u, RR_JP_TRACK2, 0x0C00D11Bu},
   {0x80015854u, RR_JP_SCENERY1, 0x0C00D9BFu},
   {0x80015864u, RR_JP_SCENERY2, 0x0C00584Fu},
   {0x80012E98u, RR_JP_TRACK1, 0x0C00D014u},
   {0x80012EB8u, RR_JP_TRACK2, 0x0C00D11Bu},
   {0x800132ACu, RR_JP_SCENERY1, 0x0C00D9BFu},
   {0x800132BCu, RR_JP_SCENERY2, 0x0C00584Fu},
   {0x80016990u, RR_JP_SPIN, 0x0C00617Cu},
   {0x80017040u, RR_JP_SWING, 0x0C011343u},
   {0x80015EB8u, RR_JP_ROLL, 0x0C006197u},
   {0x80015A54u, RR_JP_WINDOW, 0x0C00A65Eu},
   {0x8002E4B4u, RR_JP_GALAXIAN, 0x0C012358u},
   {0x8002DCB8u, RR_JP_GALRAND, 0x0C0125F2u},
   {0x8001249Cu, RR_JP_STREAM, 0x0C00DE70u},
   {0x80038AE0u, RR_JP_ROTOR, 0x0C006161u},
   {0x8003BE38u, RR_JP_NAMERING, 0x0C00ED67u},
   {0x8003BE40u, RR_JP_NAMEBACK, 0x0C00669Eu},
   {0x8003B644u, RR_JP_NAMEVIEW, 0x0C0061B2u},
   {0x8003B7B8u, RR_JP_NAMEWAVE, 0x0C011343u},
   {0x8003B864u, RR_JP_NAMETILT, 0x0C011343u},
   {0x8003B8D8u, RR_JP_SWING, 0x0C011343u},
   {0x8002E408u, RR_JP_VSYNC, 0x0C012358u},
   {0x8002E498u, RR_JP_VSYNC, 0x0C012358u},
   {0x8002E628u, RR_JP_VSYNC, 0x0C012358u},
   {0x8002E63Cu, RR_JP_VSYNC, 0x0C012358u},
   {0x800379F4u, RR_JP_VSYNC, 0x0C012358u},
   {0x80037A7Cu, RR_JP_VSYNC, 0x0C012358u},
   {0x80037CB8u, RR_JP_VSYNC, 0x0C012358u},
   {0x80037D60u, RR_JP_VSYNC, 0x0C012358u},
   {0x80053538u, RR_JP_VSYNC, 0x0C012358u},
   {0x80053548u, RR_JP_VSYNC, 0x0C012358u},
   {0x80053560u, RR_JP_VSYNC, 0x0C012358u},
   {0x80053578u, RR_JP_VSYNC, 0x0C012358u}
};

static const patch_manager_write_t slps00001_gfx_writes[] = {
   {0x80015754u, RR_JP_GFX_CELLS, 0x0C004B05u},
   {0x80012E4Cu, RR_JP_GFX_CELLS, 0x0C004B05u},
   {0x800157E0u, RR_JP_GFX_MORE, 0x0C00FF02u},
   {0x80012ED8u, RR_JP_GFX_MORE, 0x0C00FF02u},
   {0x8002134Cu, 0x28621A00u, 0x28620D00u},
   {0x8002170Cu, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rr/rr_gfx_cull.S) */
   {0x80021350u, J(RR_JP_GFX_LOD_FULL), 0x104000EEu},
   {0x80021710u, J(RR_JP_GFX_LOD_SIMPLE), 0x1040002Au},
   {0x800217BCu, J(RR_JP_GFX_LOD_DONE), 0x12C00003u},
   {0x80034334u, J(RR_JP_GFX_CULL_80034334), 0x00529007u},
   {0x80034744u, J(RR_JP_GFX_CULL_80034744), 0x00529007u},
   {0x80034904u, J(RR_JP_GFX_CULL_80034904), 0x00621007u},
   {0x80034A14u, J(RR_JP_GFX_CULL_80034A14), 0x00434807u},
   {0x80034B7Cu, J(RR_JP_GFX_CULL_80034B7C), 0x00621007u},
   {0x80034C8Cu, J(RR_JP_GFX_CULL_80034C8C), 0x00434807u},
   {0x80034E00u, J(RR_JP_GFX_CULL_80034E00), 0x00621007u},
   {0x80034F94u, J(RR_JP_GFX_CULL_80034F94), 0x00621007u},
   {0x800350B8u, J(RR_JP_GFX_CULL_800350B8), 0x00434807u},
   {0x80035234u, J(RR_JP_GFX_CULL_80035234), 0x00621007u},
   {0x80035334u, J(RR_JP_GFX_CULL_80035334), 0x00434807u},
   {0x800354A8u, J(RR_JP_GFX_CULL_800354A8), 0x00621007u},
   {0x800356D8u, J(RR_JP_GFX_CULL_800356D8), 0x00621007u},
   {0x800359D4u, J(RR_JP_GFX_CULL_800359D4), 0x00508007u},
   {0x80035B38u, J(RR_JP_GFX_CULL_80035B38), 0x00621007u},
   {0x80035C38u, J(RR_JP_GFX_CULL_80035C38), 0x00434007u},
   {0x80035DACu, J(RR_JP_GFX_CULL_80035DAC), 0x00621007u},
   {0x80035F4Cu, J(RR_JP_GFX_CULL_80035F4C), 0x00621007u},
   {0x80036234u, J(RR_JP_GFX_CULL_80036234), 0x00508007u},
   {0x80036378u, J(RR_JP_GFX_CULL_80036378), 0x00621007u},
   {0x80036488u, J(RR_JP_GFX_CULL_80036488), 0x00434007u},
   {0x800365FCu, J(RR_JP_GFX_CULL_800365FC), 0x00621007u},
   {0x80036894u, J(RR_JP_GFX_CULL_80036894), 0x00621007u},
   {0x80036B9Cu, J(RR_JP_GFX_CULL_80036B9C), 0x00518807u},
   {0x80036DD8u, J(RR_JP_GFX_CULL_80036DD8), 0x00621007u},
   {0x800370D4u, J(RR_JP_GFX_CULL_800370D4), 0x00518807u},
   {0x800372C8u, J(RR_JP_GFX_CULL_800372C8), 0x00621007u},
   {0x8004263Cu, J(RR_JP_GFX_CULL_8004263C), 0x00431007u},
   {0x80042834u, J(RR_JP_GFX_CULL_80042834), 0x00431007u},
   {0x800438F8u, J(RR_JP_GFX_CULL_800438F8), 0x00431007u}
};

static const patch_manager_write_t slps00001_geometry_writes[] = {
   {0x80034184u, 0x10600065u, 0x10600061u},
   {0x80034188u, 0x00009821u, 0x00029E03u},
   {0x80034190u, 0x82330009u, 0x00000000u},
   {0x80034594u, 0x10600065u, 0x10600061u},
   {0x80034598u, 0x0000A021u, 0x0002A603u},
   {0x800345A0u, 0x82340009u, 0x00000000u},
   {0x80035814u, 0x1040006Cu, 0x10400061u},
   {0x80035818u, 0x0000A821u, 0x00000000u},
   {0x80036074u, 0x1040006Cu, 0x10400061u},
   {0x80036078u, 0x0000A821u, 0x00000000u},
   {0x80036F14u, 0x1040006Cu, 0x10400061u},
   {0x80036F18u, 0x0000A821u, 0x00000000u},
   {0x800369D4u, 0x1040006Au, 0x10400067u},
   {0x80044410u, 0xC8AE005Cu, 0x8CAE005Cu},
   {0x80044414u, 0xE88E0008u, 0x8CAF0060u},
   {0x80044418u, 0xC8AE0060u, 0xAC8E0008u},
   {0x8004441Cu, 0xE88E0018u, 0xAC8F0018u},
   {0x80045B38u, J(RR_JP_GEOM_CODE), 0x03E00008u}
};


static const uint32_t slps00001_geometry_code[] = {
   0x3C018013u, /* lui   $at, the frame's word */
   0x8C21CF68u, /* lw    $at, the frame        */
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
static const patch_manager_write_t slps00001_fio_writes[] = {
   {0x800329B0u, JAL(RR_JP_FIO_CODE), 0x0C0147E3u},
   {0x800329CCu, JAL(RR_JP_FIO_CODE + 0x08), 0x0C01472Bu},
   /* the call after the last file, which this disc's load ends with:
    * that call, then the game played to the drive's length (rr_fio_wait) */
   {0x80032D1Cu, JAL(RR_JP_FIO_CODE + 0x18), 0x0C005735u}
};

/* Skip Galaxian Minigame at Start (rr_skip.S): the load's calls of the
 * game's frame and of its frame's end, every one but the frame its start
 * draws to no screen */
static const patch_manager_write_t slps00001_skip_writes[] = {
   {0x80032978u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80032998u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x800329B8u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x800329F4u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80037C90u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80037CD4u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80037D50u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80037D7Cu, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80037E98u, JAL(RR_JP_SKIP_CODE), 0x0C00B94Au},
   {0x80032980u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x800329A0u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x800329C0u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x800329FCu, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x80037CCCu, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x80037D10u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x80037D74u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x80037E90u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u},
   {0x80037F40u, JAL(RR_JP_SKIP_CODE + 0x08), 0x0C00B924u}
};

static const patch_manager_write_t slps00001_ws_writes[] = {
   {0x80012450u, RR_WS_CLEAR(RR_JP_WS_CODE),    JAL(0x80045AECu)},
   {0x8002E5A0u, RR_WS_GALCLEAR(RR_JP_WS_CODE), JAL(0x80045AECu)},
   {0x80045C2Cu, RR_WS_OTAG(RR_JP_WS_CODE),     RR_WS_OTAG_OLD}
};

static const patch_manager_patch_t slps00001_patches[] = {
   {
      BEETLE_OPT(patch_slps00001_fps),
      "FPS Unlock",
      RR_FPS_INFO,
      scus94300_fps_values,
      slps00001_fps_writes,
      rr_jp_fps_code,
      RR_JP_FPS_CODE,
      RR_JP_FPS_STATE,
      RR_JP_FPS_STATE,
      NULL, 0,
      COUNT(rr_jp_fps_code),
      RR_JP_FPS_STATE_WORDS,
      COUNT(scus94300_fps_values),
      COUNT(slps00001_fps_writes),
      rr_jp_gal_code,
      RR_JP_GAL_CODE,
      COUNT(rr_jp_gal_code),
      PATCH_MANAGER_FPS_TYPE, rr_fps_values_pal, COUNT(rr_fps_values_pal),
      NULL, NULL, 0,
      slps00001_fps_groups, COUNT(slps00001_fps_groups)
   },
   {
      BEETLE_OPT(patch_slps00001_gfx),
      "Graphics Enhancements",
      RR_GFX_INFO,
      scus94300_gfx_values,
      slps00001_gfx_writes,
      rr_jp_gfx_code,
      RR_JP_GFX_CODE,
      RR_JP_GFX_STATE,
      RR_JP_GFX_PARAM,
      scus94300_gfx_old_code,
      COUNT(scus94300_gfx_old_code),
      COUNT(rr_jp_gfx_code),
      RR_JP_GFX_STATE_WORDS,
      COUNT(scus94300_gfx_values),
      COUNT(slps00001_gfx_writes),
      NULL, 0, 0,
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_slps00001_geometry),
      "Geometry Correction",
      RR_GEOMETRY_INFO,
      scus94300_geometry_values,
      slps00001_geometry_writes,
      slps00001_geometry_code,
      RR_JP_GEOM_CODE,
      RR_JP_GEOM_PARAM,
      RR_JP_GEOM_PARAM,
      NULL, 0,
      COUNT(slps00001_geometry_code), 2,
      COUNT(scus94300_geometry_values),
      COUNT(slps00001_geometry_writes)
   },
   {
      BEETLE_OPT(patch_slps00001_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      slps00001_fio_writes,
      rr_jp_fio_code,
      RR_JP_FIO_CODE,
      RR_JP_FIO_STATE,
      RR_JP_FIO_STATE,
      NULL,
      0,
      COUNT(rr_jp_fio_code),
      RR_JP_FIO_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(slps00001_fio_writes),
      NULL, 0, 0,
      PATCH_MANAGER_IMAGE_READ,
      NULL, 0,
      "enabled",
      NULL, 0
   },
   {
      BEETLE_OPT(patch_slps00001_skip),
      "Skip Galaxian Minigame at Start",
      RR_SKIP_INFO,
      pm_on_values,
      slps00001_skip_writes,
      rr_jp_skip_code,
      RR_JP_SKIP_CODE,
      RR_JP_SKIP_STATE,
      RR_JP_SKIP_STATE,
      NULL,
      0,
      COUNT(rr_jp_skip_code),
      RR_JP_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(slps00001_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_slps00001_widescreen), slps00001_ws_writes,
         rr_jp_ws_code, RR_JP_WS_CODE,
         RR_JP_WS_STATE, RR_JP_WS_PARAM,
         RR_JP_WS_STATE_WORDS, 0)
};
