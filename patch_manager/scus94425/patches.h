/* Spyro 2: Ripto's Rage! (USA) */
#include "geometry_code.h"
#include "widescreen_code.h"
#include "fps_code.h"

#define RIPTO_PROJECT(pc, mode) {pc, PATCH_MANAGER_RTPS_##mode, 0x4A180001u}
#define RIPTO_PACK(pc, target) {pc, J(target), J((pc) + 0x14u)}
#define RIPTO_FACE(pc, kind) {pc, PATCH_MANAGER_NCLIP_WORD | ((kind) << 8), 0x4B400006u}

static const patch_manager_write_t ripto_geometry_writes[] = {
   /* Both near meshes pack the camera in quarter units. Their
    * close projections repeat the same point at sixteen times scale. */
   RIPTO_PROJECT(0x800246B0u, TERRAIN),
   /* The first visible line is 12. The integer renderer rejects
    * an edge ending there, but its subpixel position can still
    * cover part of that line. Keep it in every terrain pass. */
   {0x8002462Cu, 0x3C09000Cu, 0x3C09000Du},
   {0x80025490u, 0x3C09000Cu, 0x3C09000Du},
   {0x80026134u, 0x3C0A000Cu, 0x3C0A000Du},
   {0x80026888u, 0x3C0A000Cu, 0x3C0A000Du},
   {0x800273C4u, 0x3C0A000Cu, 0x3C0A000Du},
   {0x80027FECu, 0x3C0A000Cu, 0x3C0A000Du},
   {0x80028750u, 0x3C03000Cu, 0x3C03000Du},
   {0x8002891Cu, 0x3C03000Cu, 0x3C03000Du},
   {0x80028BB0u, 0x3C0A000Cu, 0x3C0A000Du},
   {0x80049948u, J(RIPTO_SHADOW), 0x000D6A42u},
   RIPTO_PROJECT(0x80024718u, TERRAIN),
   RIPTO_PROJECT(0x800247BCu, TERRAIN),
   RIPTO_PROJECT(0x80024874u, X16),
   RIPTO_PROJECT(0x80025510u, TERRAIN),
   RIPTO_PROJECT(0x80025570u, TERRAIN),
   RIPTO_PROJECT(0x8002560Cu, TERRAIN),
   RIPTO_PROJECT(0x800256BCu, X16),
   RIPTO_PROJECT(0x80028C2Cu, FAR),
   RIPTO_PROJECT(0x80028C88u, FAR),
   RIPTO_PROJECT(0x80028CF4u, FAR),
   /* Separate triangle and quad passes for subdivision and clipping. */
   {0x80026140u, J(RIPTO_PROJECT_0), 0x4A180001u},
   {0x80026894u, J(RIPTO_PROJECT_1), 0x4A180001u},
   {0x800273D0u, J(RIPTO_PROJECT_2), 0x4A180001u},
   {0x80027FF8u, J(RIPTO_PROJECT_3), 0x4A180001u},
   RIPTO_PACK(0x80026114u, RIPTO_PACK_0),
   RIPTO_PACK(0x80026194u, RIPTO_PACK_1),
   RIPTO_PACK(0x80026868u, RIPTO_PACK_2),
   RIPTO_PACK(0x800268E8u, RIPTO_PACK_3),
   RIPTO_PACK(0x800273A4u, RIPTO_PACK_4),
   RIPTO_PACK(0x80027424u, RIPTO_PACK_5),
   RIPTO_PACK(0x80027FCCu, RIPTO_PACK_6),
   RIPTO_PACK(0x8002804Cu, RIPTO_PACK_7),
   /* Screen-space averaging would discard the projected centre
    * and its depth when perspective correction is in use. */
   {0x80026218u, J(RIPTO_CENTRE), 0x18200024u},
   {0x800274B0u, J(RIPTO_CENTRES), 0x18200044u},
   /* Limit precise winding to the emitters. The sky clipper uses
    * the integer result to classify intersections. */
   RIPTO_FACE(0x80024AD0u, 4),
   RIPTO_FACE(0x80024B14u, 4),
   RIPTO_FACE(0x80025018u, 4),
   RIPTO_FACE(0x800264C4u, 4),
   RIPTO_FACE(0x800264F4u, 4),
   RIPTO_FACE(0x80026BE4u, 4),
   RIPTO_FACE(0x800278ECu, 4),
   RIPTO_FACE(0x8002791Cu, 4),
   RIPTO_FACE(0x800283ACu, 4),
   RIPTO_FACE(0x80028EACu, 4),
   RIPTO_FACE(0x80028EDCu, 4),
   RIPTO_FACE(0x80042B28u, 3),
   RIPTO_FACE(0x80042B70u, 3),
   RIPTO_FACE(0x80042D28u, 3),
   RIPTO_FACE(0x80044E98u, 0),
   RIPTO_FACE(0x80044EF4u, 0),
   RIPTO_FACE(0x8004512Cu, 0),
   RIPTO_FACE(0x80046074u, 1),
   RIPTO_FACE(0x800460B4u, 1),
   RIPTO_FACE(0x8004630Cu, 1)
};
#undef RIPTO_PROJECT
#undef RIPTO_PACK
#undef RIPTO_FACE

static const patch_manager_write_t ripto_wide_writes[] = {
   {0x8001C354u, J(RIPTO_CAMERA), 0xA5C2000Au},
   {0x8001469Cu, JAL(RIPTO_PAUSE), JAL(0x8004DF84u)},
   {0x80014A44u, JAL(RIPTO_PAUSE), JAL(0x8004DF84u)},
   {0x80029278u, J(RIPTO_SKY), 0x48015800u},
   {0x8001B33Cu, J(RIPTO_JOIN), 0x03E00008u},
   {0x80015928u, J(RIPTO_PRESENT), 0xAC820000u},
   {0x80015950u, J(RIPTO_WAIT), 0xAE020000u},
   {0x8001596Cu, JAL(RIPTO_SINGLE), JAL(0x80058EDCu)},
   {0x8004D67Cu, J(RIPTO_BARS), 0x1040002Au},
   {0x800144D4u, JAL(RIPTO_DIALOG), JAL(0x800155A0u)},
   {0x8001565Cu, J(RIPTO_COUNTERS), JAL(0x80053E78u)},
   {0x800156F4u, J(RIPTO_WORLD), 0x03E00008u}
};

static const patch_manager_write_t ripto_fps_writes[] = {
   {0x80011AFCu, JAL(RIPTO_FPS), JAL(0x800156FCu)},
   {0x800158D0u, JAL(RIPTO_SYNC), JAL(0x800557E4u)},
   {0x8001598Cu, JAL(RIPTO_FLIP), JAL(0x80055CA0u)},
   /* Allow one whole VBlank even at the maximum CPU frequency. */
   {0x80058FACu, 0x24050010u, 0x24050001u}
};

/* This SDK has the timeout message pointer in the call's delay slot. */
static const uint32_t ripto_vsync[] = {
   0x8FA20010u, 0, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u, 0,
   0x1443000Bu, 0, 0x3C048001u, 0x0C0170D1u, 0x2484145Cu, 0x0C016C05u,
   0x00002021u, 0x24040003u, 0x0C016C09u, 0x00002821u, 0x08016437u, 0,
   0x3C028006u, 0x8C426618u, 0, 0x0044102Au, 0x1440FFE9u, 0
};
static const patch_manager_loop_t ripto_loops[] = {
   {0x8005907Cu, ripto_vsync, COUNT(ripto_vsync)}
};
static const patch_manager_shared_t ripto_waits = {
   ripto_loops, COUNT(ripto_loops)
};
static const patch_manager_shared_t *const ripto_shared[] = {&ripto_waits};

/* Spyro draws the round shadow as a fan. The rim is projected
 * into pairs of screen position and depth in scratchpad. The first
 * pair is copied to the end to close the ring. Carry the same corner
 * to both triangles even when other vertices round to its pixel. */
static uint32_t ripto_shadow_move(uint32_t op)
{
   switch (op)
   {
      case 0xac8a0000u: /* sw t2,0(a0) */
         return PATCH_MANAGER_SXY_PROJECT;
      case 0x8c2c0000u: /* lw t4,0(at) */
      case 0x8c2e0008u: /* lw t6,8(at) */
         return PATCH_MANAGER_SXY_LOAD;
      case 0xac4c0000u: /* sw t4,0(v0) */
      case 0xad030014u: /* sw v1,20(t0) */
      case 0xad0c001cu: /* sw t4,28(t0) */
      case 0xad0e0024u: /* sw t6,36(t0) */
         return PATCH_MANAGER_SXY_STORE;
   }
   return 0;
}

/* The final screen-space split reloads a packet into $1..$4. It
 * writes midpoint X and Y in separate halfwords before storing each
 * colour. At that store the complete position precedes it by a word.
 * Only the two outer edges on the fourth corner are quad-specific. */
static uint32_t ripto_split_move(uint32_t op)
{
   uint32_t base = (op >> 21) & 31;
   uint32_t reg = (op >> 16) & 31;
   uint32_t off = op & 0xffff;

   if ((op >> 26) == 0x23)
      return base == 28 && reg >= 1 && reg <= 4 && off == 8 + (reg - 1) * 12
         ? PATCH_MANAGER_SXY_LOAD : 0;
   if (base != 15)
      return 0;
   if (reg >= 1 && reg <= 4 && !(off & 15))
      return PATCH_MANAGER_SXY_STORE;
   if (reg == 5)
   {
      switch (off)
      {
         case 0x14: return PATCH_MANAGER_SXY_EDGE(1, 2);
         case 0x34: return PATCH_MANAGER_SXY_EDGE(1, 3);
         case 0x44: return PATCH_MANAGER_SXY_EDGE(2, 3);
         case 0x54: return PATCH_MANAGER_SXY_EDGE(2, 4);
         case 0x74: return PATCH_MANAGER_SXY_EDGE(3, 4);
      }
   }
   return 0;
}

/* A packed screen word on its own cannot distinguish vertices that
 * round to the same pixel. Follow just the draw loops' vertex arrays
 * and packet corners, including those packed with five clip bits. */
static uint32_t ripto_sxy_move(uint32_t pc, uint32_t op)
{
   uint32_t base = (op >> 21) & 31;
   uint32_t reg = (op >> 16) & 31;
   uint32_t off = op & 0xffff;

   if (pc >= 0x28514 && pc < 0x28980)
      return ripto_split_move(op);
   /* Terrain arrays, subdivision scratchpad and far mesh. */
   if (pc >= 0x246b0 && pc < 0x29168)
   {
      if ((op >> 26) == 0x23)
      {
         if (pc < 0x25d00)
            return base == reg && reg >= 5 && reg <= 8 && !off ? PATCH_MANAGER_SXY_LOAD : 0;
         if (pc < 0x28c2c)
            return reg && reg <= 9 && !(off & 15) ? PATCH_MANAGER_SXY_LOAD : 0;
         return reg >= 1 && reg <= 4 && !off ? PATCH_MANAGER_SXY_LOAD : 0;
      }
      if ((base == 23 && reg == 2 && (!off || off == 0xfffc)) ||
          (base == 8 && reg == 3 && off == 0xffe0) ||
          (pc >= 0x28c2c && base == 29 && !off && (reg == 2 || reg == 4)))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 30 && reg >= 1 && reg <= 9 &&
          (pc < 0x28c2c ? (off == 8 || off == 20 || off == 32 || off == 44)
                        : (off == 8 || off == 16 || off == 24 || off == 32)))
         return PATCH_MANAGER_SXY_STORE;
   }
   /* The three model emitters unpack into a1..t0. */
   if ((pc >= 0x423d4 && pc < 0x42e80) || (pc >= 0x4471c && pc < 0x453a0) ||
       (pc >= 0x45f00 && pc < 0x46520))
   {
      if ((op >> 26) == 0x23)
         return base == reg && reg >= 5 && reg <= 8 && !off ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 30 && (off == 4 || off == 0xfffc) &&
            (reg == 1 || reg == 17 || reg == 18))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 24 && reg >= 5 && reg <= 8)
         return PATCH_MANAGER_SXY_STORE;
   }
   /* Small models use the same packed format with separate address
    * and vertex registers. */
   if (pc >= 0x47590 && pc < 0x47cf0)
   {
      if ((op >> 26) == 0x23)
         return base >= 1 && base <= 4 && reg == base + 4 && !off ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 24 && off == 0xfffc && (reg == 4 || reg == 6))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 29 && reg >= 5 && reg <= 8)
         return PATCH_MANAGER_SXY_STORE;
   }
   /* The particle emitter offsets all four corners from SXY2. */
   if (pc >= 0x487b0 && pc < 0x487d0 && (op >> 26) == 0x2b &&
       base == 30 && (reg == 1 || reg == 2) && !(off & 7))
      return PATCH_MANAGER_SXY_OFFSET;

   /* Save the centre in its packet register, v1 or t4. */
   if (pc == 0x4985c && op == 0x480e7000u)
      return PATCH_MANAGER_SXY_CAPTURE | 3;
   if (pc == 0x49c98 && op == 0x480c7000u)
      return PATCH_MANAGER_SXY_CAPTURE | 12;

   if (pc >= 0x498b4 && pc <= 0x49950)
      return ripto_shadow_move(op);

   /* The smaller shadows project four corners, shift the nearest
    * and farthest in opposite directions, then repeat the first. */
   if (pc >= 0x49cec && pc <= 0x49e58)
   {
      if ((op >> 26) == 0x23)
         return base == 1 && ((!off && (reg == 5 || reg == 7)) ||
               (off == 4 && reg == 8)) ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 10 && reg >= 6 && reg <= 9 && off == (reg - 6) * 4)
         return reg == 9 ? PATCH_MANAGER_SXY_PROJECT : PATCH_MANAGER_SXY_FIRST + reg - 6;
      if ((base == 3 && reg == 5 && !off) || (base == 4 && reg == 6 && !off))
         return PATCH_MANAGER_SXY_SHIFT_Y;
      if (base == 1 && reg == 5 && off == 16)
         return PATCH_MANAGER_SXY_STORE;
      if (base == 28 && ((reg == 12 && off == 8) || (reg == 7 && off == 16) ||
            (reg == 8 && off == 24)))
         return PATCH_MANAGER_SXY_STORE;
   }

   /* Indexed fans load their centre from the first scratchpad
    * entry. Each pair of indices selects two more projected points. */
   if (pc >= 0x4ab40 && pc <= 0x4abc4)
   {
      if ((op >> 26) == 0x23)
         return (base == 25 && reg == 10 && !off) ||
               (base == reg && (reg == 4 || reg == 5) && off == 4)
            ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 3 && reg == 4 && off == 0xfffc)
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 24 && ((reg == 10 && off == 8) ||
            (reg == 4 && off == 16) || (reg == 5 && off == 24)))
         return PATCH_MANAGER_SXY_STORE;
   }

   /* Adjacent textured triangles share two points of a strip. */
   if (pc >= 0x4b4cc && pc < 0x4b6dc)
   {
      if ((op >> 26) == 0x23)
         return base == 20 && reg >= 1 && reg <= 4 &&
               off == ((reg * 8 - 24) & 0xffff) ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 20 && reg == 1 && !off)
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 30 && ((reg == 1 && off == 8) ||
            ((reg == 2 || reg == 3) && off == 16) || (reg == 4 && off == 24)))
         return PATCH_MANAGER_SXY_STORE;
   }
   return 0;
}

static const patch_manager_value_t ripto_geometry_values[] = {
   {"enabled", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL_PRECISE}
};

static const spyro_layout_t ripto_layout = {
   {0x8001577Cu, JAL(RIPTO_FRAME), JAL(0x8001C2F8u)},
   {NULL, 0, {0, 0}, ripto_geometry_code, RIPTO_FRAME,
      (RIPTO_PACK_0 - RIPTO_FRAME) / 4u, 0},
   /* The top 12 KiB are workspace, not a descending sprite list.
    * The shared winding guard leaves 16 KiB below the limit. */
   0x80067034u, 0x80067030u, 0x80067034u, 0x800670C8u,
   0x800681C8u, 0, 0x80069928u, 0, 0x80067EACu,
   {0, 1, 12, 227}, ripto_sxy_move
};

static const patch_manager_patch_t ripto_patches[] = {
   {
      BEETLE_OPT(patch_scus94425_geometry), "Geometry Correction",
      "Stabilizes terrain and corrects texture warping. Uses internal "
      "geometry correction in place of the PGXP settings while enabled.",
      ripto_geometry_values, ripto_geometry_writes, ripto_geometry_code,
      RIPTO_FRAME, SPYRO_WINDING_BUDGET, RIPTO_GEOMETRY_PARAM, NULL, 0,
      COUNT(ripto_geometry_code), 1,
      COUNT(ripto_geometry_values), COUNT(ripto_geometry_writes),
      NULL, 0, 0, PATCH_MANAGER_STATE_KEPT | PATCH_MANAGER_PERSPECTIVE_PARAM |
      PATCH_MANAGER_EXACT_WORDS
   },
   {
      BEETLE_OPT(patch_scus94425_widescreen), "Widescreen (Restart)",
      "Expands the field of view and removes black borders while "
      "preserving menu and HUD proportions. Set RetroArch's aspect "
      "ratio to Core Provided.",
      pm_widescreen_values, ripto_wide_writes, ripto_widescreen_code,
      RIPTO_CAMERA, RIPTO_WIDE_STATE, SPYRO_WS_PARAM, NULL, 0,
      COUNT(ripto_widescreen_code), 7,
      COUNT(pm_widescreen_values), COUNT(ripto_wide_writes),
      NULL, 0, 0, PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_WIDESCREEN_IN |
      PATCH_MANAGER_EXACT_WORDS, NULL, 0, PM_WIDESCREEN_AUTO
   },
   {
      BEETLE_OPT(patch_scus94425_fps), "FPS Unlock",
      "Smooths gameplay through frame interpolation without changing "
      "game speed or input timing. Automatically raises emulated CPU "
      "speed to at least 200%.",
      ripto_fps_values, ripto_fps_writes, ripto_fps_code,
      RIPTO_FPS, RIPTO_FPS_STATE, RIPTO_FPS_STATE, NULL, 0,
      COUNT(ripto_fps_code), 10, COUNT(ripto_fps_values), COUNT(ripto_fps_writes),
      NULL, 0, 0, PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_EXACT_WORDS |
      PATCH_MANAGER_STATE_KEPT, NULL, 0, NULL, ripto_shared, COUNT(ripto_shared)
   },
   {
      BEETLE_OPT(patch_scus94425_opt), "Code Optimizations",
      "Reduces CPU usage while waiting for the next frame. "
      "Automatically enabled by FPS Unlock.",
      pm_on_values, NULL, NULL, 0, 0, 0, NULL, 0, 0, 0,
      COUNT(pm_on_values), 0, NULL, 0, 0, 0, NULL, 0,
      "enabled", ripto_shared, COUNT(ripto_shared)
   }
};
