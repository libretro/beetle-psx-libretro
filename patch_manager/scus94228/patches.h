/* Included once per executable. Keep the shared frame hook outside
 * the two independent lists of writes. The native packet allocation
 * used by the ending differs on all three programs. */
static const spyro_layout_t SPYRO(layout) = {
   {SPYRO_FRAME, JAL(SPYRO_GEOMETRY_CODE), JAL(SPYRO_CAMERA_FN)},
   {NULL, 0, {0, 0}, SPYRO(geometry_code), SPYRO_GEOMETRY_CODE,
      (SPYRO_QUAD - SPYRO_GEOMETRY_CODE) / 4u, 0},
   SPYRO_LIMIT, SPYRO_CURSOR, SPYRO_SPRITES, SPYRO_OVERFLOW,
   SPYRO_MODE, SPYRO_CUTSCENE, SPYRO_FIRST_ENV, SPYRO_ENDING_BYTES, SPYRO_CAMERA_POS,
   /* PAL programs an offset 256-line window. Follow it directly.
    * NTSC scans 240 lines and draws between lines 8 and 231. */
   {REGION(0, 1, 0), REGION(1, 2, 1), REGION(8, 0, 8), REGION(231, 287, 231)}, NULL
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
   /* Optional terrain splits for texture detail. The near-plane
    * checks before these branches still send faces for clipping. */
   {SPYRO_TERRAIN(0x80026D34u), J(SPYRO_QUAD), 0x1D600020u},
   {SPYRO_TERRAIN(0x80027284u), J(SPYRO_TRIANGLE), 0x1D600022u},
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

static const patch_manager_patch_t SPYRO(patches)[] = {
   {
      BEETLE_OPT(patch_scus94228_geometry),
      "Geometry Correction",
      "Corrects geometry gaps and texture warping. Automatically applies "
      "the required PGXP settings while enabled.",
      spyro_geometry_values,
      SPYRO(geometry_writes),
      SPYRO(geometry_code), SPYRO_GEOMETRY_CODE,
      SPYRO_WINDING_BUDGET, SPYRO_GEOMETRY_PARAM,
      NULL, 0,
      COUNT(SPYRO(geometry_code)), 1,
      COUNT(spyro_geometry_values), COUNT(SPYRO(geometry_writes)),
      NULL, 0, 0,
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
      NULL, 0, COUNT(SPYRO(fps_code)), 10,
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
