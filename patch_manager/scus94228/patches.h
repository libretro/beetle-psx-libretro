/* Included once per executable. Keep the shared frame hook outside
 * the two independent lists of writes. The native packet allocation
 * used by the ending differs on all three programs. */

/* Spyro keeps a projected vertex in an array, sometimes packing five
 * clip bits below the coordinates. Follow its slot from the projection
 * to the winding test and the draw packet, even when two slots round
 * to the same pixel. The three executables use the same registers. */
static uint32_t SPYRO(sxy_move)(uint32_t pc, uint32_t op)
{
   uint32_t base = (op >> 21) & 31;
   uint32_t reg = (op >> 16) & 31;
   uint32_t off = op & 0xffff;
   int load = (op >> 26) == 0x23;

   if (pc >= SPYRO_TERRAIN(0x2a0ccu) && pc < SPYRO_TERRAIN(0x2a480u))
      return spyro_split_move(op);

   /* The portal clipper works in whole pixels. Its split triangles
    * must agree on each intersection, including the solid backing fan.
    * A lookup by pixel alone can pick a vertex of the surrounding wall. */
   if (!load && pc >= SPYRO_SKY_PC(0x4fc60u) && pc < SPYRO_SKY_PC(0x50ab0u))
   {
      if (base == 30 && reg >= 1 && reg <= 3 && off >= 8 && off <= 24)
         return PATCH_MANAGER_SXY_SCREEN;
      if (base == 18 && reg >= 12 && reg <= 14 && off == 8 + (reg - 12) * 4)
         return PATCH_MANAGER_SXY_SCREEN;
   }

   /* The centre is read before the rim is projected. The round
    * shadow moves it from t6 to v1. The four-sided one keeps t6. */
   if (op == 0x480e7000u)
   {
      if (pc == REGION(0x59b00u, 0x5f1a0u, 0x5e39cu))
         return PATCH_MANAGER_SXY_CAPTURE | 3;
      if (pc == REGION(0x5a250u, 0x5f8f0u, 0x5eaecu))
         return PATCH_MANAGER_SXY_CAPTURE | 14;
      return 0;
   }

   if (pc >= REGION(0x59e64u, 0x5f504u, 0x5e700u) &&
         pc <= REGION(0x59f08u, 0x5f5a8u, 0x5e7a4u))
      return spyro_shadow_move(op);

   /* The four-sided shadow saves three corners from RTPT and a fourth
    * from RTPS, then nudges their Y coordinates by one scanline. */
   if (pc >= REGION(0x5a2e4u, 0x5f984u, 0x5eb80u) &&
         pc < REGION(0x5a3f4u, 0x5fa98u, 0x5ec94u))
   {
      if (load)
         return base == 2 && (reg == 10 || reg == 11) && off <= 4
            ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 3 && reg >= 9 && reg <= 11)
      {
         if (off == 0x3c)
            return PATCH_MANAGER_SXY_PROJECT;
         if (off == 0x40 || (off >= 0x30 && off <= 0x38))
            return PATCH_MANAGER_SXY_FIRST + reg - 9;
      }
      if (base == 9 && reg == 13 && off == 0xfffc)
         return PATCH_MANAGER_SXY_SHIFT_Y;
      if (base == 4 && (reg == 10 || reg == 11 || (reg == 14 && off == 8)))
         return PATCH_MANAGER_SXY_STORE;
   }

   /* Static and animated models, including Spyro's own mesh. */
   if ((pc >= SPYRO_MODEL(0x1fb24u) && pc < SPYRO_MODEL(0x2074cu)) ||
       (pc >= SPYRO_MODEL(0x212ccu) && pc < SPYRO_MODEL(0x21e00u)) ||
       (pc >= SPYRO_TERRAIN(0x24558u) && pc < SPYRO_TERRAIN(0x25300u)))
   {
      if (load)
         return !off && base == reg && ((reg >= 6 && reg <= 9) ||
               (pc >= SPYRO_TERRAIN(0x25188u) && reg >= 1 && reg <= 3))
            ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 30 && off == 0xfffc &&
            (reg == 15 || reg == 16 || reg == 17 || reg == 1))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 24 && ((reg >= 6 && reg <= 9) ||
            (pc >= SPYRO_TERRAIN(0x25188u) && reg >= 1 && reg <= 3)))
         return PATCH_MANAGER_SXY_STORE;
   }

   /* The sprite queue loads $6..$9 through $2..$5. */
   if (pc >= REGION(0x23078u, 0x280b0u, 0x21e0cu) &&
         pc < REGION(0x23800u, 0x28838u, 0x22594u))
   {
      if (load)
         return !off && base >= 2 && base <= 5 && reg == base + 4
            ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 19 && off == 0xfffc && (reg == 1 || reg == 3))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 25 && reg >= 6 && reg <= 9)
         return PATCH_MANAGER_SXY_STORE;
   }

   /* Far terrain stores a position and depth in each eight-byte entry. */
   if (pc >= SPYRO_TERRAIN(0x262c0u) && pc < SPYRO_TERRAIN(0x268c8u))
   {
      if (load)
         return !off && reg >= 1 && reg <= 4 && base == reg + 8
            ? PATCH_MANAGER_SXY_LOAD : 0;
      if (base == 29 && !off && (reg == 2 || reg == 4))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 30 && reg >= 1 && reg <= 4 && off == reg * 8)
         return PATCH_MANAGER_SXY_STORE;
   }

   /* Near terrain uses a word array, then sixteen-byte subdivision
    * records in scratchpad. Both paths emit textured packets. */
   if (pc >= SPYRO_TERRAIN(0x268c8u) && pc < SPYRO_TERRAIN(0x2a648u))
   {
      if (load)
      {
         if (pc < SPYRO_TERRAIN(0x27a64u))
            return !off && reg >= 5 && reg <= 8 && base == reg
               ? PATCH_MANAGER_SXY_LOAD : 0;
         return !(off & 15) && reg >= 1 && reg <= 9
            ? PATCH_MANAGER_SXY_LOAD : 0;
      }
      if ((base == 23 && reg == 2 && (!off || off == 0xfffc)) ||
            (base == 8 && reg == 3 && off == 0xffe0))
         return PATCH_MANAGER_SXY_PROJECT;
      if (base == 30 && reg >= 1 && reg <= 9 &&
            (off == 8 || off == 20 || off == 32 || off == 44))
         return PATCH_MANAGER_SXY_STORE;
   }
   return 0;
}

static const spyro_layout_t SPYRO(layout) = {
   {SPYRO_FRAME, JAL(SPYRO_FRAME_ENTRY), JAL(SPYRO_CAMERA_FN)},
   {NULL, 0, {0, 0}, SPYRO(near_code) +
         (SPYRO_FRAME_ENTRY - SPYRO_NEAR_CODE) / 4u, SPYRO_FRAME_ENTRY,
      (SPYRO_FRAME_END - SPYRO_FRAME_ENTRY) / 4u, 0},
   SPYRO_LIMIT, SPYRO_CURSOR, SPYRO_SPRITES, SPYRO_OVERFLOW,
   SPYRO_MODE, SPYRO_CUTSCENE, SPYRO_FIRST_ENV, SPYRO_ENDING_BYTES, SPYRO_CAMERA_POS,
   /* PAL programs an offset 256-line window. Follow it directly.
    * NTSC scans 240 lines and draws between lines 8 and 231. */
   {REGION(0, 1, 0), REGION(1, 2, 1), REGION(8, 0, 8), REGION(231, 287, 231)},
   SPYRO(sxy_move)
};

#define SPYRO_NCLIP(address, emitter) \
   {address, PATCH_MANAGER_NCLIP_WORD | ((emitter) << 8), 0x4b400006u}

static const patch_manager_write_t SPYRO(geometry_writes)[] = {
   /* The untextured terrain and the nearer textured terrain are
    * different meshes. Their face centres can straddle the switch
    * without their edges meeting. Start the far mesh two more bands
    * early, in both the sector test (depth / 16) and the face test
    * (depth / 128). Keep the far draw limit and its ordering bias:
    * the textured ground still draws over the overlap. */
   {SPYRO_TERRAIN(0x80025B68u), 0x20210300u, 0x20210100u},
   {SPYRO_TERRAIN(0x80026224u), 0x2273FFA0u, 0x2273FFE0u},
   /* Optional terrain splits for texture detail. Preserve the
    * game's separate path for faces that need clipping. */
   {SPYRO_TERRAIN(0x80026D04u), J(SPYRO_FAR_QUAD), 0x0561002Cu},
   {SPYRO_TERRAIN(0x80026D34u), J(SPYRO_QUAD), 0x1D600020u},
   {SPYRO_TERRAIN(0x80027284u), J(SPYRO_TRIANGLE), 0x1D600022u},
   /* Reserve room for the two lists even when more walls use
    * the finer grid. The quad and triangle passes share a list. */
   {SPYRO_TERRAIN(0x80026D84u), J(SPYRO_QUEUE_QUAD), 0x1D600004u},
   {SPYRO_TERRAIN(0x800272D8u), J(SPYRO_QUEUE_TRI), 0x1D600004u},
   {SPYRO_TERRAIN(0x80028584u), J(SPYRO_QUEUE_QUADS), 0x203F1E00u},
   {SPYRO_TERRAIN(0x800294FCu), J(SPYRO_QUEUE_TRIS), 0x23FF1E00u},
   /* Keep the texture grid stable across the two detail passes. */
   {SPYRO_TERRAIN(0x80026D78u), J(SPYRO_CLOSE_QUAD), 0x1D60FFF0u},
   /* Blend the centre in object space as the 2x2 mesh takes over. */
   {SPYRO_TERRAIN(0x80027914u), J(SPYRO_DETAIL_CENTRE), 0x8E610004u},
   /* Retain the original draw order when splitting only for detail. */
   {SPYRO_TERRAIN(0x80027BFCu), J(SPYRO_QUAD_LINKS), 0x320E007Fu},
   {SPYRO_TERRAIN(0x8002826Cu), J(SPYRO_TRIANGLE_LINKS), 0x320E007Fu},
   {SPYRO_TERRAIN(0x80027D44u), J(SPYRO_QUAD_EDGE), 0xAFC30000u},
   {SPYRO_TERRAIN(0x80027EF0u), J(SPYRO_QUAD_PIECE), 0xAFC30000u},
   {SPYRO_TERRAIN(0x800283A4u), J(SPYRO_TRIANGLE_EDGE), 0xAFC30000u},
   {SPYRO_TERRAIN(0x80028544u), J(SPYRO_TRIANGLE_PIECE), 0xAFC20000u},
   /* Drop the priority offset at an exposed step on a split quad. */
   {SPYRO_TERRAIN(0x80027BD4u), J(SPYRO_SPLIT_ORDER), 0x000D6902u},
   /* Leave the projected centres in the two subdivision passes. */
   {SPYRO_TERRAIN(0x80027B3Cu), J(SPYRO_CENTRE), 0x18200024u},
   {SPYRO_TERRAIN(0x80028D34u), J(SPYRO_CENTRES), 0x18200044u},
   /* Keep the fractional camera translation for both terrain meshes. */
   {SPYRO_TERRAIN(0x800262C0u), PATCH_MANAGER_RTPS_FAR, 0x4A180001u},
   {SPYRO_TERRAIN(0x800268C8u), PATCH_MANAGER_RTPS_TERRAIN, 0x4A180001u},
   {SPYRO_TERRAIN(0x80026930u), PATCH_MANAGER_RTPS_TERRAIN, 0x4A180001u},
   {SPYRO_TERRAIN(0x800269CCu), PATCH_MANAGER_RTPS_TERRAIN, 0x4A180001u},
   {SPYRO_TERRAIN(0x80027A64u), J(SPYRO_PROJECT_0), 0x4A180001u},
   {SPYRO_TERRAIN(0x80028180u), J(SPYRO_PROJECT_1), 0x4A180001u},
   {SPYRO_TERRAIN(0x80028C54u), J(SPYRO_PROJECT_2), 0x4A180001u},
   {SPYRO_TERRAIN(0x800299B0u), J(SPYRO_PROJECT_3), 0x4A180001u},
   /* Here the game projects the same point again in sixteenth units,
    * keeping its first SZ but taking the new SXY. */
   {SPYRO_TERRAIN(0x80026A84u), PATCH_MANAGER_RTPS_X16, 0x4A180001u},
   /* Each close pass has a prologue and a loop for scaled vertices. */
#define SPYRO_PACK(site, target) {site, J(target), J((site) + 0x14u)}
   SPYRO_PACK(SPYRO_TERRAIN(0x80027A38u), SPYRO_PACK_0),
   SPYRO_PACK(SPYRO_TERRAIN(0x80027AB8u), SPYRO_PACK_1),
   SPYRO_PACK(SPYRO_TERRAIN(0x80028154u), SPYRO_PACK_2),
   SPYRO_PACK(SPYRO_TERRAIN(0x800281D4u), SPYRO_PACK_3),
   SPYRO_PACK(SPYRO_TERRAIN(0x80028C28u), SPYRO_PACK_4),
   SPYRO_PACK(SPYRO_TERRAIN(0x80028CA8u), SPYRO_PACK_5),
   SPYRO_PACK(SPYRO_TERRAIN(0x80029984u), SPYRO_PACK_6),
   SPYRO_PACK(SPYRO_TERRAIN(0x80029A04u), SPYRO_PACK_7),
#undef SPYRO_PACK
   /* Solid background and the clipper shared with the detailed sky. */
   {SPYRO_SKY_PC(0x8004FE4Cu), J(SPYRO_INTERSECT), 0x000319C0u},
   {SPYRO_SKY_PC(0x8004FE50u), 0, 0x20630040u},
   {SPYRO_SKY_PC(0x8004FF2Cu), J(SPYRO_PORTAL), 0x02649820u},
   /* One depth bucket for the solid portal and the detailed sky. */
   {SPYRO_SKY_PC(0x80051634u), J(SPYRO_PORTAL_DEPTH), 0x28620100u},
   /* Horizontal expansion of the detailed portal sky. */
   {SPYRO_SKY_PC(0x80051934u), J(SPYRO_PORTAL_SIDE), 0x8CA30000u},
   /* Actors and secondary actors. */
   SPYRO_NCLIP(REGION(0x8002008C, 0x800250C4, 0x8001EE18), 0),
   SPYRO_NCLIP(REGION(0x800200E0, 0x80025118, 0x8001EE6C), 0),
   SPYRO_NCLIP(REGION(0x80020384, 0x800253BC, 0x8001F110), 0),
   SPYRO_NCLIP(REGION(0x80021858, 0x80026890, 0x800205E4), 1),
   SPYRO_NCLIP(REGION(0x800218A0, 0x800268D8, 0x8002062C), 1),
   SPYRO_NCLIP(REGION(0x80021B60, 0x80026B98, 0x800208EC), 1),
   /* Sprite primitive queue and Spyro's model. */
   SPYRO_NCLIP(REGION(0x80023328, 0x80028360, 0x800220BC), 2),
   SPYRO_NCLIP(REGION(0x80023354, 0x8002838C, 0x800220E8), 2),
   SPYRO_NCLIP(REGION(0x80023560, 0x80028598, 0x800222F4), 2),
   SPYRO_NCLIP(REGION(0x80023760, 0x80028798, 0x800224F4), 2),
   SPYRO_NCLIP(REGION(0x80024CEC, 0x80029D24, 0x80023D64), 3),
   SPYRO_NCLIP(REGION(0x80024D1C, 0x80029D54, 0x80023D94), 3),
   SPYRO_NCLIP(REGION(0x80024EF0, 0x80029F28, 0x80023F68), 3),
   SPYRO_NCLIP(REGION(0x800251A8, 0x8002A1E0, 0x80024220), 3),
   /* World chunk polygons and their subdivision paths. */
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80026418u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80026448u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80026618u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80026c44u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80026c88u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x800271ecu), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80027e08u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80027e40u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x800284ecu), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80029308u), 4),
   SPYRO_NCLIP(SPYRO_TERRAIN(0x80029340u), 4),
   SPYRO_NCLIP(REGION(0x80029F40, 0x8002EF78, 0x80028FB8), 4),
   /* Flame trail and actor drop shadows. Portal sky uses NCLIP to
    * classify vertices for clipping, and keeps the integer result. */
   SPYRO_NCLIP(REGION(0x80059090, 0x8005E730, 0x8005D6F8), 5),
   SPYRO_NCLIP(REGION(0x800590F4, 0x8005E794, 0x8005D75C), 5),
   SPYRO_NCLIP(REGION(0x80059158, 0x8005E7F8, 0x8005D7C0), 5),
   SPYRO_NCLIP(REGION(0x800591BC, 0x8005E85C, 0x8005D824), 5),
   SPYRO_NCLIP(REGION(0x8005A2E0, 0x8005F980, 0x8005EB7C), 5),
   /* Static object sorting in the two model lists. */
   {SPYRO_MODEL(0x8001F41Cu), J(SPYRO_PAD), 0x10A0001Cu},
   {SPYRO_MODEL(0x80020BC8u), J(SPYRO_PAD_ALT), 0x10A0001Cu}
};

#undef SPYRO_NCLIP

static const patch_manager_write_t SPYRO(widescreen_writes)[] = {
   /* Reserve both full packet buffers for the wider ending. */
   {REGION(0x80033274, 0x8003842C, 0x800336E0), 0x24040000u, 0x24040001u},
   {REGION(0x80033C8C, 0x80038ED8, 0x80034478), JAL(SPYRO_WIDESCREEN_CODE), JAL(SPYRO_COSINE)},
   {SPYRO_JOIN, J(SPYRO_OVERLAY), REGION(0x3C028007u, 0x3C028008u, 0x3C028008u)},
   /* The sky has its own visibility test before projection. */
   {SPYRO_SKY_PC(0x8004ECB8u), J(SPYRO_SKY),        0x4802D800u},
   {SPYRO_SKY_PC(0x8004F0D4u), J(SPYRO_SKY_FADE),   0x4802D800u},
   {SPYRO_SKY_PC(0x8004F57Cu), J(SPYRO_SKY_PORTAL), 0x4802D800u}
};

static const patch_manager_write_t SPYRO(fps_writes)[] = {
   {SPYRO_DRAW_CALL, JAL(SPYRO_FPS_CODE), JAL(SPYRO_DRAW)},
   {SPYRO_SYNC_CALL, JAL(SPYRO_SYNC), JAL(SPYRO_DRAW_SYNC)},
   {SPYRO_FLIP_CALL, JAL(SPYRO_FLIP), JAL(SPYRO_PUT_DISP)},
   {SPYRO_RESCUE_SYNC_CALL, JAL(SPYRO_SYNC), JAL(SPYRO_DRAW_SYNC)},
   {SPYRO_RESCUE_FLIP_CALL, JAL(SPYRO_FLIP), JAL(SPYRO_PUT_DISP)},
   {SPYRO_FAIRY_SYNC_CALL, JAL(SPYRO_SYNC), JAL(SPYRO_DRAW_SYNC)},
   {SPYRO_FAIRY_FLIP_CALL, JAL(SPYRO_FLIP), JAL(SPYRO_PUT_DISP)},
   /* At 180% the library can exhaust 32768 turns before the next
    * VBlank and wait for the following field instead. Allow 16 times
    * as many turns even at 1000%. Only a1 (timeout) changes. The
    * delay slot still sets a0 (target) to the current count plus one. */
   {REGION(0x8005DC74, 0x800630A4, 0x80062AD0), 0x24050010u, 0x24050001u}
};

/* Match the whole library loop, including its timeout path. */
static const uint32_t SPYRO(loop_vsync)[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u,
   REGION(0x248415FCu, 0x248451C4u, 0x248408E8u),
   REGION(0x0C018E27u, 0x0C01A344u, 0x0C01A1D7u), 0x00000000u,
   REGION(0x0C01776Au, 0x0C018C76u, 0x0C018B01u), 0x00002021u, 0x24040003u,
   REGION(0x0C01776Eu, 0x0C018C7Au, 0x0C018B05u), 0x00002821u,
   REGION(0x08017766u, 0x08018C72u, 0x08018AFDu), 0x00000000u,
   REGION(0x3C028007u, 0x3C028008u, 0x3C028008u),
   REGION(0x8C4249E0u, 0x8C42AEC8u, 0x8C42E7F4u), 0x00000000u, 0x0044102Au,
   0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t SPYRO(loops)[] = {
   {REGION(0x8005DD34, 0x80063164, 0x80062B90), SPYRO(loop_vsync), COUNT(SPYRO(loop_vsync))}
};
static const patch_manager_shared_t SPYRO(waits) = {
   SPYRO(loops), COUNT(SPYRO(loops))
};
static const patch_manager_shared_t *const SPYRO(shared)[] = {
   &SPYRO(waits)
};

/* A saved draw may still return into the previous code. */
static const uint32_t SPYRO(old_geometry)[] = { 0x80814454u };
static const uint32_t SPYRO(old_fps)[] = { 0x8081d000u };

static const patch_manager_patch_t SPYRO(patches)[] = {
   {
      BEETLE_OPT(patch_scus94228_geometry),
      "Geometry Correction",
      "Corrects geometry gaps and texture warping. Uses internal geometry "
      "correction in place of the PGXP settings while enabled.",
      spyro_geometry_values,
      SPYRO(geometry_writes),
      SPYRO(near_code), SPYRO_NEAR_CODE,
      SPYRO_WINDING_BUDGET, SPYRO_GEOMETRY_PARAM,
      SPYRO(old_geometry), COUNT(SPYRO(old_geometry)),
      COUNT(SPYRO(near_code)), 1,
      COUNT(spyro_geometry_values), COUNT(SPYRO(geometry_writes)),
      SPYRO(geometry_code), SPYRO_GEOMETRY_CODE, COUNT(SPYRO(geometry_code)),
      PATCH_MANAGER_STATE_KEPT | PATCH_MANAGER_PERSPECTIVE_PARAM |
      PATCH_MANAGER_EXACT_WORDS,
      NULL, 0, NULL, NULL, 0, NULL, 0, {0, 0}
   },
   {
      BEETLE_OPT(patch_scus94228_widescreen),
      "Widescreen (Restart)",
      "Expands the field of view and removes black borders while "
      "preserving menu and HUD proportions. Cutscenes remain 4:3. "
      "Set RetroArch's aspect ratio to Core Provided.",
      pm_widescreen_values, SPYRO(widescreen_writes),
      SPYRO(widescreen_code), SPYRO_WIDESCREEN_CODE, 0, SPYRO_WS_PARAM,
      NULL, 0, COUNT(SPYRO(widescreen_code)), 0,
      COUNT(pm_widescreen_values), COUNT(SPYRO(widescreen_writes)),
      NULL, 0, 0, PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_EXACT_WORDS |
      PATCH_MANAGER_WIDESCREEN_IN,
      NULL, 0, PM_WIDESCREEN_AUTO
   },
   {
      BEETLE_OPT(patch_scus94228_fps),
      "FPS Unlock",
      "Smooths gameplay through frame interpolation without changing "
      "game speed or input timing. Automatically raises emulated CPU "
      "speed to at least 180%.",
      spyro_fps_values, SPYRO(fps_writes),
      SPYRO(fps_code), SPYRO_FPS_CODE, SPYRO_FPS_STATE, SPYRO_FPS_STATE,
      SPYRO(old_fps), COUNT(SPYRO(old_fps)), COUNT(SPYRO(fps_code)), 10,
      COUNT(spyro_fps_values), COUNT(SPYRO(fps_writes)),
      NULL, 0, 0, PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_EXACT_WORDS |
      PATCH_MANAGER_STATE_KEPT,
      spyro_fps_values_pal, COUNT(spyro_fps_values_pal),
      NULL, SPYRO(shared), COUNT(SPYRO(shared))
   },
   {
      BEETLE_OPT(patch_scus94228_opt),
      "Code Optimizations",
      "Reduces CPU usage while waiting for the next frame. "
      "Automatically enabled by FPS Unlock.",
      pm_on_values, NULL, NULL,
      0, 0, 0, NULL, 0, 0, 0,
      COUNT(pm_on_values), 0,
      NULL, 0, 0, 0, NULL, 0,
      "enabled", SPYRO(shared), COUNT(SPYRO(shared))
   }
};
