/* The addresses the field's code (ff_fps.S, ff_build.c, ff_real.c) names,
 * for the NTSC-U disc and for the PAL one (FF_PAL set: build.sh builds
 * the code once for each). The field module's code is at the same
 * addresses in both; the kernel's routines and data, and the field
 * module's data, are elsewhere, and not by one shift: each PAL address
 * was read from the instruction of the PAL game that names it, where the
 * NTSC-U game names the NTSC-U one (ff7/README.md 12.1). Included by C
 * and by the assembler. The International release's (FF_INT) and the
 * original Japanese one's (FF_JP) are tables of their own. */
#ifndef FF_ADDR_H
#define FF_ADDR_H

#if defined(FF_INT)
/* the International release (SLPS-01057): ff7/README.md 12.3 */
#define FA_VSYNC         0x8003cd14
#define FA_DRAWSYNC      0x80043c10
#define FA_CLEARIMAGE    0x80043da4
#define FA_LOADIMAGE     0x80043e38
#define FA_DRAWOTAG      0x80044174
#define FA_PUTDRAWENV    0x800441e8
#define FA_WINDOWSDRAW   0x800138c8
#define FA_VSYNC_LAST    0x800502f8
#define FA_VCOUNT        0x800513b8
#define FA_GPU_Q_IN      0x80062b54
#define FA_GPU_Q_OUT     0x80062b58
#define FA_FIELD3_ARG    0x8007152c
#define FA_SCROLL        0x800718b0
#define FA_CAMERA        0x80071ca8
#define FA_ENT_BASE      0x80074d0c
#define FA_ACTOR         0x80074d18
#define FA_BUF_INDEX     0x80075c50
#define FA_MENU_OT       0x8007de04
#define FA_DRAWENV       0x8007e110
#define FA_DISPENV       0x8007e1cc
#define FA_WINDOW        0x800828f8
#define FA_MESSAGES      0x8001f18c
#define FA_MESSAGE_ROOM  0x80077dc8
#define FA_MESSAGE_BYTES 0x3000
#define FA_SCRIPTS       0x8009bd30
#define FA_FADE_ON       0x800718c0
#define FA_FADE_STEP     0x800137dc
#define FA_SWIRL         0x80014080
#define FA_PUTDISPENV    0x800442e4
/* the menus' turns to their next picture: where the kernel's PutDispEnv goes
 * back to, the first of the two display environments, the first of the two
 * lists, how far apart these are. The results after a fight, the main menu,
 * the shop, the names, the save screen's two, the party */
#define FA_MENUS \
   {0x80022b6c, 0x800705c4, 0x800695e0, 0x50}, \
   {0x80024c9c, 0x800705c4, 0x800696d8, 0x50}, \
   {0x801d4034, 0x801d9214, 0x801d6d54, 0x04}, \
   {0x801d13f0, 0x801d97fc, 0x801d96f0, 0x04}, \
   {0x801d18e0, 0x801e37d8, 0x801e38bc, 0x04}, \
   {0x801d4f64, 0x801e3f50, 0x801e3dc4, 0x10}, \
   {0x801d1b8c, 0x801d20e8, 0x801d1ff0, 0x04}
/* the opening's credits: the same, of their loop's turn */
#define FA_CREDITS {0x800a22d0, 0x800ae658, 0x800ae6c0, 4}
/* the stars after the roll: the first of their two lists, of the two arrays of
 * their lines, how far apart these are, and how many */
#define FA_STARS {0x800adda0, 0x800ab588, 0x1400, 0x100}
#define FA_CBMODE        0x8009542c
#define FA_MOVIE_BG      0x80062e74
#define FA_ACTORS        0x8009a26c
/* the actor the view follows, and nonzero where a script moves the view */
#define FA_FOLLOW        0x80095c38
#define FA_VIEW_MOVED    0x80099750
/* a move of the view by a script: where from (x, and at +4, +8 and +0xc x
 * to, y from and y to), its steps, the next one, and the sine table */
#define FA_PAN           0x80075c78
#define FA_PAN_STEPS     0x8009bba8
#define FA_PAN_STEP      0x80075b60
#define FA_SINES         0x800d4dc0
#define FA_NO_SCENE      0x8009a27c
#define FA_MENU_ON       0x8009a290
#define FA_FADE          FA_MENU_ON
#define FA_MODULE        0x8009bbb0
#define FA_HELD          0x8009bd28
#define FA_DROPS         0x800d643c
#define FA_FRAME         0x800d6f54
#define FA_MOVIE         0x801065ec
#define FA_BLINK         0x8010660c
#define FA_EFFECTS       0x800d5a9c
#define FA_ROTMATRIX     0x8003c054
#define FA_B_PTR         0x80151bbc
#define FA_B_IDX         0x800f8764
#define FA_B_COUNTER     0x80151af0
#define FA_B_LEN         0x800f1f2c
#define FA_B_NOCLEAR     0x8016249c
#define FA_B_POOLP       0x80164070
#define FA_B_CAM         0x800faa38
#define FA_B_S0          0x800fb3f0
#define FA_GP            0x80062b94
#define FA_OT_END        0x00062b0c
#define FA_SETGEOM       0x8003b514
#define FA_PUTDISPENV    0x800442e4
#define FA_W_WAIT_RET    0x800a166c
#define FA_W_MODEL_DRAW  0x800c0878
#define FA_W_MODEL_RET   0x800b61f0
#define FA_W_FRAMESTART  0x800a1370
#define FA_W_PRESENT     0x800a141c
#define FA_W_TERRAIN     0x800a71e8
#define FA_W_TERRAIN2    0x800a7e9c
#define FA_W_POS         0x800aa0b0
#define FA_W_PREVPOS     0x800aa140
#define FA_W_MODELS      0x800ab540
#define FA_W_SKY1        0x800ae608
#define FA_W_SKY2        0x800aea18
#define FA_W_SKY0        0x800af374
#define FA_W_OTBASE      0x800bd100
#define FA_W_GEOM        0x800c65bc
#define FA_W_FRAME0      0x800c84c4
#define FA_W_ENV         0x800d05b4
#define FA_W_INDEX       0x800d05b8
#define FA_W_WATER_N     0x800d75bc
#define FA_W_WATER       0x800d75c0
#define FA_W_CAM9        0x800e55dc
#define FA_W_TERRAIN2_ON 0x800e55f8
#define FA_W_SHAKE       0x800e5600
#define FA_W_NO_MODELS   0x800e563c
#define FA_W_CAM0        0x800e5668
#define FA_W_CAM5        0x800e569c
#define FA_W_ENTITY0     0x80109d44
#define FA_W_CAM10       0x801164d8
#define FA_W_DT          0x801164dc
#define FA_W_DT_SITE     0x800a1180
#define FA_W_STEPS       0x800b82fc
#define FA_W_STATE       0x800e563c
#define FA_W_LIST        0x8010ad08
#define FA_W_CURSOR      0x800d05b0
#define FA_W_MAP         0x800e5604
#define FA_W_STORY       0x800e57f4
#define FA_W_FILE        0x800c74b4
#define FA_W_TEXTURES    0x800bd118
#define FA_W_BENT        0x800aa8c8
#define FA_W_LAND_CALL   0x800a8270
#define FA_W_SKY_END     0x8010b050
#define FA_W_SKY_TURN    0x800a1dc0
#define FA_W_SETPLACE    0x800a6994
#define FA_W_BRIDGE      0x800b335c
#define FA_W_SWUNG       0x8010cae4
#define FA_W_RSIN        0x800398ac
#define FA_W_ROTATION    0x8003bdc4
#define FA_W_FX          0x8010d978
#define FA_W_FX_KINDS    0x800c69e0
#define FA_W_FX_DRAW     0x800b4084
#define FA_W_TRAIL       0x8010c3fc
#define FA_W_TRAIL_ON    0x800b0764
#define FA_W_TRAIL_DRAW  0x800b0bc4
#define FA_F_LOGIC_END   0x800a7658
#define FA_F_MODELDRAW   0x800ad590
#define FA_F_BGDRAW      0x800a29a0
#define FA_F_MODELSDRAW  0x800a9e78
#define FA_F_DRAW1       0x800aaa7c
#define FA_F_DRAW2       0x800aa93c
#define FA_F_DRAW3       0x800ab33c
#define FA_F_GAME_RET    0x800a1cd8
#define FA_F_SCRIPT      0x800b99b0
#define FA_F_424C        0x800a35a0
#define FA_F_496C        0x800a3cc0
#define FA_F_4BEC        0x800a3f40
#define FA_F_14D8        0x800a082c
#define FA_F_PAD         0x800a3784
#define FA_F_PASS        0x800a58f8
#define FA_B_FN_STAGE    0x800b9568
#define FA_B_FN_ACTOR    0x800ba598
#define FA_B_EMIT_RET    0x800d2ab4
#define FA_B_EMIT_SKIP   0x800d2cd0
#define FA_B_LOOK        0x80151ce0
#define FA_B_PARTS       0x800f8574
#define FA_B_SHAKES      0x80163f40
#define FA_B_LIGHT       0x800f5f6c
#define FA_B_HIDDEN      0x800f877c
#define FA_B_HELD        0x800faad8
#define FA_B_STATE       0x801515fc
#define FA_B_WINDOWS     0x800f5548
#define FA_B_TURN        0x800f3c9c
#define FA_B_TARGET      0x801590f8
#define FA_B_ICONS       0x800ea774
#define FA_B_COUNTS      0x80163ab4
#define FA_B_RAIN        0x8015e5e4
#define FA_B_STAGE       0x80163a10
#define FA_B_FN_SHADOW   0x800bb030
#define FA_B_FN_LINKOT   0x800d8b58
#define FA_B_WAIT_RET    0x800d8aa0
#define FA_B_POOL0       0x80168000
#define FA_B_POOL1       0x80184000
#elif defined(FF_JP)
/* the original Japanese release (SLPS-00700): ff7/README.md 12.5 */
#define FA_VSYNC         0x8003cc8c
#define FA_DRAWSYNC      0x80043b78
#define FA_CLEARIMAGE    0x80043d0c
#define FA_LOADIMAGE     0x80043da0
#define FA_DRAWOTAG      0x800440dc
#define FA_PUTDRAWENV    0x80044150
#define FA_WINDOWSDRAW   0x8001383c
#define FA_VSYNC_LAST    0x80050270
#define FA_VCOUNT        0x80051330
#define FA_GPU_Q_IN      0x80062acc
#define FA_GPU_Q_OUT     0x80062ad0
#define FA_FIELD3_ARG    0x8007067c
#define FA_SCROLL        0x80070a00
#define FA_CAMERA        0x80070df8
#define FA_ENT_BASE      0x80073e5c
#define FA_ACTOR         0x80073e68
#define FA_BUF_INDEX     0x80074da4
#define FA_MENU_OT       0x8007cf38
#define FA_DRAWENV       0x8007d244
#define FA_DISPENV       0x8007d300
#define FA_WINDOW        0x80081a38
#define FA_MESSAGES      0x8001f03c
#define FA_MESSAGE_ROOM  0x80076efc
#define FA_MESSAGE_BYTES 0x3000
#define FA_SCRIPTS       0x8009ae78
#define FA_FADE_ON       0x80070a10
#define FA_FADE_STEP     0x80013750
#define FA_SWIRL         0x80013ff4
#define FA_PUTDISPENV    0x8004424c
/* the menus' turns to their next picture: where the kernel's PutDispEnv goes
 * back to, the first of the two display environments, the first of the two
 * lists, how far apart these are. The results after a fight, the main menu,
 * the shop, the names, the save screen's two, the party */
#define FA_MENUS \
   {0x80022a1c, 0x8006f714, 0x80068704, 0x50}, \
   {0x80024b4c, 0x8006f714, 0x800687fc, 0x50}, \
   {0x801d4034, 0x801d9200, 0x801d6d40, 0x04}, \
   {0x801d13f0, 0x801d9828, 0x801d971c, 0x04}, \
   {0x801d1734, 0x801e37b0, 0x801e3894, 0x04}, \
   {0x801d4bec, 0x801e3f28, 0x801e3d9c, 0x10}, \
   {0x801d1b8c, 0x801d20e8, 0x801d1ff0, 0x04}
/* the opening's credits: the same, of their loop's turn */
#define FA_CREDITS {0x800a1c40, 0x800a5b30, 0x800a5b98, 4}
/* (its ending has no stars) */
#define FA_STARS {0, 0, 0, 0}
#define FA_CBMODE        0x8009456c
#define FA_MOVIE_BG      0x800987f8
#define FA_ACTORS        0x800993b4
/* the actor the view follows, and nonzero where a script moves the view */
#define FA_FOLLOW        0x80094d78
#define FA_VIEW_MOVED    0x80098898
/* a move of the view by a script: where from (x, and at +4, +8 and +0xc x
 * to, y from and y to), its steps, the next one, and the sine table */
#define FA_PAN           0x80074dac
#define FA_PAN_STEPS     0x8009acf0
#define FA_PAN_STEP      0x80074cb0
#define FA_SINES         0x800de840
#define FA_NO_SCENE      0x800993c4
#define FA_MENU_ON       0x800993d8
#define FA_FADE          FA_MENU_ON
#define FA_MODULE        0x8009acf8
#define FA_HELD          0x8009ae70
#define FA_DROPS         0x800e3af8
#define FA_FRAME         0x800e4608
#define FA_MOVIE         0x80113984
#define FA_BLINK         0x801139d4
#define FA_EFFECTS       0x800df51c
#define FA_ROTMATRIX     0x8003bfcc
#define FA_B_PTR         0x80151844
#define FA_B_IDX         0x800f8400
#define FA_B_COUNTER     0x80151788
#define FA_B_LEN         0x800f1ee4
#define FA_B_NOCLEAR     0x80162120
#define FA_B_POOLP       0x80163cf0
#define FA_B_CAM         0x800fa6d4
#define FA_B_S0          0x800fb088
#define FA_GP            0x80062b0c
#define FA_OT_END        0x00062a84
#define FA_SETGEOM       0x8003b48c
#define FA_PUTDISPENV    0x8004424c
#define FA_W_WAIT_RET    0x800a1668
#define FA_W_MODEL_DRAW  0x800bfee8
#define FA_W_MODEL_RET   0x800b60e4
#define FA_W_FRAMESTART  0x800a136c
#define FA_W_PRESENT     0x800a1418
#define FA_W_TERRAIN     0x800a71dc
#define FA_W_TERRAIN2    0x800a7e90
#define FA_W_POS         0x800aa0d4
#define FA_W_PREVPOS     0x800aa164
#define FA_W_MODELS      0x800ab564
#define FA_W_SKY1        0x800ae604
#define FA_W_SKY2        0x800aea14
#define FA_W_SKY0        0x800af370
#define FA_W_OTBASE      0x800bcf70
#define FA_W_GEOM        0x800c5c2c
#define FA_W_FRAME0      0x800c7b34
#define FA_W_ENV         0x800cfc24
#define FA_W_INDEX       0x800cfc28
#define FA_W_WATER_N     0x800d742c
#define FA_W_WATER       0x800d7430
#define FA_W_CAM9        0x800e544c
#define FA_W_TERRAIN2_ON 0x800e5468
#define FA_W_SHAKE       0x800e5470
#define FA_W_NO_MODELS   0x800e54ac
#define FA_W_CAM0        0x800e54d8
#define FA_W_CAM5        0x800e550c
#define FA_W_ENTITY0     0x80109bb4
#define FA_W_CAM10       0x80116344
#define FA_W_DT          0x80116348
#define FA_W_DT_SITE     0x800a117c
#define FA_W_STEPS       0x800b8164
#define FA_W_STATE       0x800e54ac
#define FA_W_LIST        0x8010ab78
#define FA_W_CURSOR      0x800cfc20
#define FA_W_MAP         0x800e5474
#define FA_W_STORY       0x800e5664
#define FA_W_FILE        0x800c6b24
#define FA_W_TEXTURES    0x800bcf88
#define FA_W_BENT        0x800aa8ec
#define FA_W_LAND_CALL   0x800a8294
#define FA_W_SKY_END     0x8010aec0
#define FA_W_SKY_TURN    0x800a1dbc
#define FA_W_SETPLACE    0x800a6988
#define FA_W_BRIDGE      0x800b3358
#define FA_W_SWUNG       0x8010c954
#define FA_W_RSIN        0x80039824
#define FA_W_ROTATION    0x8003bd3c
#define FA_W_FX          0x8010d7e8
#define FA_W_FX_KINDS    0x800c6050
#define FA_W_FX_DRAW     0x800b4080
#define FA_W_TRAIL       0x8010c26c
#define FA_W_TRAIL_ON    0x800b0760
#define FA_W_TRAIL_DRAW  0x800b0bc0
#define FA_F_LOGIC_END   0x800a8268
#define FA_F_MODELDRAW   0x800add50
#define FA_F_BGDRAW      0x800a35c8
#define FA_F_MODELSDRAW  0x800aaa88
#define FA_F_DRAW1       0x800ab68c
#define FA_F_DRAW2       0x800ab54c
/* (the field draws nothing after FieldDraw2: no FieldDraw3) */
#define FA_F_GAME_RET    0x800a291c
#define FA_F_SCRIPT      0x800ba170
#define FA_F_424C        0x800a41c8
#define FA_F_496C        0x800a48e8
#define FA_F_4BEC        0x800a4b68
#define FA_F_14D8        0x800a14a0
#define FA_F_PAD         0x800a43ac
#define FA_F_PASS        0x800a6508
#define FA_B_FN_STAGE    0x800b9d08
#define FA_B_FN_ACTOR    0x800bad38
#define FA_B_EMIT_RET    0x800d2e90
#define FA_B_EMIT_SKIP   0x800d30ac
#define FA_B_LOOK        0x80151964
#define FA_B_PARTS       0x800f8210
#define FA_B_SHAKES      0x80163bc0
#define FA_B_LIGHT       0x800f5e3c
#define FA_B_HIDDEN      0x800f8418
#define FA_B_HELD        0x800fa774
#define FA_B_STATE       0x80151294
#define FA_B_WINDOWS     0x800f5418
#define FA_B_TURN        0x800f3b6c
#define FA_B_TARGET      0x80158d7c
#define FA_B_ICONS       0x800ea798
#define FA_B_COUNTS      0x80163734
#define FA_B_RAIN        0x8015e268
#define FA_B_STAGE       0x80163690
#define FA_B_FN_SHADOW   0x800bb7d0
#define FA_B_FN_LINKOT   0x800d8f34
#define FA_B_WAIT_RET    0x800d8e7c
#define FA_B_POOL0       0x80168000
#define FA_B_POOL1       0x80184000
/* the field's frame struct: 0x18C bytes shorter, from its ordering
 * tables' end (offset 0x4000) on */
#define FA_FRAME_SIZE    0x17710
#define FA_FRAME_HI      0x18c
#define FA_NO_DRAW3      1
#else

#ifdef FF_PAL
#define FF_PICK(ntsc, pal) pal
#else
#define FF_PICK(ntsc, pal) ntsc
#endif

/* kernel routines */
#define FA_VSYNC        FF_PICK(0x8003cedc, 0x8003cda8)
#define FA_DRAWSYNC     FF_PICK(0x80043dd8, 0x80043ca4)
#define FA_CLEARIMAGE   FF_PICK(0x80043f6c, 0x80043e38)
#define FA_LOADIMAGE    FF_PICK(0x80044000, 0x80043ecc)
#define FA_DRAWOTAG     FF_PICK(0x8004433c, 0x80044208)
#define FA_PUTDRAWENV   FF_PICK(0x800443b0, 0x8004427c)
#define FA_WINDOWSDRAW  FF_PICK(0x800138ec, 0x80013908)

/* kernel data */
#define FA_VSYNC_LAST   FF_PICK(0x800504a8, 0x80050374)
#define FA_VCOUNT       FF_PICK(0x80051568, 0x80051434)
#define FA_GPU_Q_IN     FF_PICK(0x80062d04, 0x80062bd0)
#define FA_GPU_Q_OUT    FF_PICK(0x80062d08, 0x80062bd4)
#define FA_FIELD3_ARG   FF_PICK(0x800716c4, 0x800715a8)
#define FA_SCROLL       FF_PICK(0x80071a48, 0x8007192c)
#define FA_CAMERA       FF_PICK(0x80071e40, 0x80071d24)
#define FA_ENT_BASE     FF_PICK(0x80074ea4, 0x80074d88)
#define FA_ACTOR        FF_PICK(0x80074eb0, 0x80074d94)
/* the second actor record's +0x56, which the field module reaches as
 * a record of 0x84 bytes from FA_ACTOR */
#define FA_BUF_INDEX    FF_PICK(0x80075dec, 0x80075ccc)
#define FA_MENU_OT      FF_PICK(0x8007e7a0, 0x8007e680)
#define FA_DRAWENV      FF_PICK(0x8007eaac, 0x8007e98c)
#define FA_DISPENV      FF_PICK(0x8007eb68, 0x8007ea48)
#define FA_WINDOW       FF_PICK(0x800832a0, 0x80083174)
/* the drawing of the message windows (their records, how many, the table's
 * entry, the frame), the room its packets are in, so many bytes a frame, and
 * where the scripts' state is, which has the frame in its first byte */
#define FA_MESSAGES     FF_PICK(0x8001f1bc, 0x8001f1d8)
#define FA_MESSAGE_ROOM FF_PICK(0x80077f64, 0x80077e44)
#define FA_MESSAGE_BYTES 0x3400
#define FA_SCRIPTS      FF_PICK(0x8009c6e0, 0x8009c5ac)
/* the way out of a scene: which fade it is, 0 for none, and the vertical
 * blank callback's step of it */
#define FA_FADE_ON      FF_PICK(0x80071a58, 0x8007193c)
#define FA_FADE_STEP    FF_PICK(0x80013800, 0x8001381c)
/* its part of the swirl into a fight */
#define FA_SWIRL        FF_PICK(0x800140a4, 0x800140c0)
/* the kernel's routine that turns the display */
#define FA_PUTDISPENV   FF_PICK(0x800444ac, 0x80044378)
/* the menus' turns to their next picture: where the kernel's PutDispEnv goes
 * back to, the first of the two display environments, the first of the two
 * lists, how far apart these are. The results after a fight, the main menu,
 * the shop, the names, the save screen's two, the party */
#ifdef FF_PAL
#define FA_MENUS \
   {0x80022bc4, 0x80070640, 0x8006965c, 0x50}, \
   {0x80024d18, 0x80070640, 0x80069754, 0x50}, \
   {0x801d4230, 0x801d95cc, 0x801d710c, 0x04}, \
   {0x801d1428, 0x801d9848, 0x801d973c, 0x04}, \
   {0x801d1888, 0x801e3774, 0x801e3858, 0x04}, \
   {0x801d4dd0, 0x801e3eec, 0x801e3d60, 0x10}, \
   {0x801d1bf0, 0x801d21fc, 0x801d2104, 0x04}
#else
#define FA_MENUS \
   {0x80022b9c, 0x8007075c, 0x8006974c, 0x50}, \
   {0x80024cf0, 0x8007075c, 0x80069844, 0x50}, \
   {0x801d4224, 0x801d95c0, 0x801d7100, 0x04}, \
   {0x801d1428, 0x801d9848, 0x801d973c, 0x04}, \
   {0x801d1888, 0x801e3774, 0x801e3858, 0x04}, \
   {0x801d4dd0, 0x801e3eec, 0x801e3d60, 0x10}, \
   {0x801d1bf0, 0x801d21fc, 0x801d2104, 0x04}
#endif
/* the opening's credits: the same, of their loop's turn */
#ifdef FF_PAL
#define FA_CREDITS {0x800a2b74, 0x800af774, 0x800af7dc, 4}
/* the stars after the roll: the first of their two lists, of the two arrays of
 * their lines, how far apart these are, and how many */
#define FA_STARS {0x800aeebc, 0x800ac6a4, 0x1400, 0x100}
#else
#define FA_CREDITS {0x800a2798, 0x800af398, 0x800af400, 4}
#define FA_STARS {0x800aeae0, 0x800ac2c8, 0x1400, 0x100}
#endif
#define FA_CBMODE       FF_PICK(0x80095dd4, 0x80095ca8)
#define FA_MOVIE_BG     FF_PICK(0x8009a060, 0x80062ef0)
#define FA_ACTORS       FF_PICK(0x8009ac1c, 0x8009aae8)
/* the actor the view follows, and nonzero where a script moves the view */
#define FA_FOLLOW       FF_PICK(0x800965e0, 0x800964b4)
#define FA_VIEW_MOVED   FF_PICK(0x8009a100, 0x80099fcc)
/* a move of the view by a script: where from (x, and at +4, +8 and +0xc x
 * to, y from and y to), its steps, the next one, and the sine table */
#define FA_PAN          FF_PICK(0x80075e14, 0x80075cf4)
#define FA_PAN_STEPS    FF_PICK(0x8009c558, 0x8009c424)
#define FA_PAN_STEP     FF_PICK(0x80075cf8, 0x80075bdc)
#define FA_SINES        FF_PICK(0x800df120, 0x800df138)
#define FA_NO_SCENE     FF_PICK(0x8009ac2c, 0x8009aaf8)
#define FA_MENU_ON      FF_PICK(0x8009ac40, 0x8009ab0c)
#define FA_FADE         FA_MENU_ON
#define FA_MODULE       FF_PICK(0x8009c560, 0x8009c42c)
#define FA_HELD         FF_PICK(0x8009c6d8, 0x8009c5a4)

/* the field module's data */
#define FA_DROPS        FF_PICK(0x800e42d8, 0x800e42f0)
#define FA_FRAME        FF_PICK(0x800e4df0, 0x800e4e08)
#define FA_MOVIE        FF_PICK(0x80114488, 0x801144a0)
#define FA_BLINK        FF_PICK(0x801144d8, 0x801144f0)
#define FA_EFFECTS      FF_PICK(0x800dfdfc, 0x800dfe14)
/* the world's fields of a tick, and where its entering stores them */
#define FA_W_DT         FF_PICK(0x8011650c, 0x801164d0)
#define FA_W_DT_SITE    FF_PICK(0x800a1180, 0x800a1174)
/* its count of the ticks walked, with the encounters' roll */
#define FA_W_STEPS      FF_PICK(0x800b832c, 0x800b82f0)
/* its state (1 walked about), and the first of its scripts' entities
 * (each one's first word the next) */
#define FA_W_STATE      FF_PICK(0x800e566c, 0x800e5630)
#define FA_W_LIST       FF_PICK(0x8010ad38, 0x8010acfc)


/* the battle's (bt_fps.S, bt_build.c): the battle module's code is at
 * the same addresses in both, its data 0x14 higher on a PAL disc */
#define FA_ROTMATRIX    FF_PICK(0x8003c21c, 0x8003c0e8)
#define FA_B_PTR        FF_PICK(0x801517c0, 0x801517d4)
#define FA_B_IDX        FF_PICK(0x800f8368, 0x800f837c)
#define FA_B_COUNTER    FF_PICK(0x801516f4, 0x80151708)
#define FA_B_LEN        FF_PICK(0x800f19a4, 0x800f19b8)
#define FA_B_NOCLEAR    FF_PICK(0x801620a0, 0x801620b4)
#define FA_B_POOLP      FF_PICK(0x80163c74, 0x80163c88)
#define FA_B_CAM        FF_PICK(0x800fa63c, 0x800fa650)
#define FA_B_S0         FF_PICK(0x800faff4, 0x800fb008)
/* the library's small data ($gp) and its terminating OT node */
#define FA_GP           FF_PICK(0x80062d44, 0x80062c10)
#define FA_OT_END       FF_PICK(0x00062cbc, 0x00062b88)

/* The world map (WORLD.BIN at 0x800A0000): the PAL module is 12 bytes
 * shorter up to 0x800A80A8 and 60 bytes from there on, code and data */
#define FA_SETGEOM      FF_PICK(0x8003b6dc, 0x8003b5a8)
#define FA_PUTDISPENV   FF_PICK(0x800444ac, 0x80044378)
#define FA_W_WAIT_RET   FF_PICK(0x800a166c, 0x800a1660)
#define FA_W_MODEL_DRAW FF_PICK(0x800c08a8, 0x800c086c)
#define FA_W_MODEL_RET  FF_PICK(0x800b6220, 0x800b61e4)
#define FA_W_FRAMESTART FF_PICK(0x800a1370, 0x800a1364)
#define FA_W_PRESENT    FF_PICK(0x800a141c, 0x800a1410)
#define FA_W_TERRAIN    FF_PICK(0x800a71e8, 0x800a71dc)
#define FA_W_TERRAIN2   FF_PICK(0x800a7e9c, 0x800a7e90)
#define FA_W_POS        FF_PICK(0x800aa0e0, 0x800aa0a4)
#define FA_W_PREVPOS    FF_PICK(0x800aa170, 0x800aa134)
#define FA_W_MODELS     FF_PICK(0x800ab570, 0x800ab534)
#define FA_W_SKY1       FF_PICK(0x800ae638, 0x800ae5fc)
#define FA_W_SKY2       FF_PICK(0x800aea48, 0x800aea0c)
#define FA_W_SKY0       FF_PICK(0x800af3a4, 0x800af368)
#define FA_W_OTBASE     FF_PICK(0x800bd130, 0x800bd0f4)
#define FA_W_GEOM       FF_PICK(0x800c65ec, 0x800c65b0)
#define FA_W_FRAME0     FF_PICK(0x800c84f4, 0x800c84b8)
#define FA_W_ENV        FF_PICK(0x800d05e4, 0x800d05a8)
#define FA_W_INDEX      FF_PICK(0x800d05e8, 0x800d05ac)
#define FA_W_WATER_N    FF_PICK(0x800d75ec, 0x800d75b0)
#define FA_W_WATER      FF_PICK(0x800d75f0, 0x800d75b4)
#define FA_W_CAM9       FF_PICK(0x800e560c, 0x800e55d0)
#define FA_W_TERRAIN2_ON FF_PICK(0x800e5628, 0x800e55ec)
#define FA_W_SHAKE      FF_PICK(0x800e5630, 0x800e55f4)
#define FA_W_NO_MODELS  FF_PICK(0x800e566c, 0x800e5630)
#define FA_W_CAM0       FF_PICK(0x800e5698, 0x800e565c)
#define FA_W_CAM5       FF_PICK(0x800e56cc, 0x800e5690)
#define FA_W_ENTITY0    FF_PICK(0x80109d74, 0x80109d38)
#define FA_W_CAM10      FF_PICK(0x80116508, 0x801164cc)
/* where its next packet goes, its map (0 the land above the sea), how far
 * the story has changed the land, the land's file on the disc (its sector
 * and bytes), its textures (a word each, CLUT and page), and how far down
 * its bend puts a model */
#define FA_W_CURSOR     FF_PICK(0x800d05e0, 0x800d05a4)
#define FA_W_MAP        FF_PICK(0x800e5634, 0x800e55f8)
#define FA_W_STORY      FF_PICK(0x800e5824, 0x800e57e8)
#define FA_W_FILE       FF_PICK(0x800c74e4, 0x800c74a8)
#define FA_W_TEXTURES   FF_PICK(0x800bd148, 0x800bd10c)
#define FA_W_BENT       FF_PICK(0x800aa8f8, 0x800aa8bc)
/* the jal of its land's drawing, in the frame's build */
#define FA_W_LAND_CALL  FF_PICK(0x800a82a0, 0x800a8264)
/* where its sky ends on the screen, which its clouds are drawn by, and the
 * routine called once it is known */
#define FA_W_SKY_END    FF_PICK(0x8010b080, 0x8010b044)
#define FA_W_SKY_TURN   FF_PICK(0x800a1dc0, 0x800a1db4)
/* its setting of the place its land is drawn about; a tile's hanging bridge
 * (0 for none), how often one has swung, and the sine and the rotation it
 * swings by */
#define FA_W_SETPLACE   FF_PICK(0x800a6994, 0x800a6988)
#define FA_W_BRIDGE     FF_PICK(0x800b338c, 0x800b3350)
#define FA_W_SWUNG      FF_PICK(0x8010cb14, 0x8010cad8)
#define FA_W_RSIN       FF_PICK(0x80039a74, 0x80039940)
#define FA_W_ROTATION   FF_PICK(0x8003bf8c, 0x8003be58)
/* the small things the world map draws besides its models, wakes, dust and
 * prints: their list, with the ones that ended in the tick and the last of
 * those in the next two words, what the kinds of them go through, and their
 * drawing. The snake's shadow the same: where the newest of its places is,
 * with the places before it, whether it is near, its drawing */
#define FA_W_FX         FF_PICK(0x8010d9a8, 0x8010d96c)
#define FA_W_FX_KINDS   FF_PICK(0x800c6a10, 0x800c69d4)
#define FA_W_FX_DRAW    FF_PICK(0x800b40b4, 0x800b4078)
#define FA_W_TRAIL      FF_PICK(0x8010c42c, 0x8010c3f0)
#define FA_W_TRAIL_ON   FF_PICK(0x800b0794, 0x800b0758)
#define FA_W_TRAIL_DRAW FF_PICK(0x800b0bf4, 0x800b0bb8)

/* the field module's routines the field's code calls or goes back to,
 * and the battle module's draws (the same addresses on both discs) */
#define FA_F_LOGIC_END   FF_PICK(0x800a8304, 0x800a8304)
#define FA_F_MODELDRAW   FF_PICK(0x800ae23c, 0x800ae23c)
#define FA_F_BGDRAW      FF_PICK(0x800a364c, 0x800a364c)
#define FA_F_MODELSDRAW  FF_PICK(0x800aab24, 0x800aab24)
#define FA_F_DRAW1       FF_PICK(0x800ab728, 0x800ab728)
#define FA_F_DRAW2       FF_PICK(0x800ab5e8, 0x800ab5e8)
#define FA_F_DRAW3       FF_PICK(0x800abfe8, 0x800abfe8)
#define FA_F_GAME_RET    FF_PICK(0x800a2984, 0x800a2984)
#define FA_F_SCRIPT      FF_PICK(0x800ba65c, 0x800ba65c)
#define FA_F_424C        FF_PICK(0x800a424c, 0x800a424c)
#define FA_F_496C        FF_PICK(0x800a496c, 0x800a496c)
#define FA_F_4BEC        FF_PICK(0x800a4bec, 0x800a4bec)
#define FA_F_14D8        FF_PICK(0x800a14d8, 0x800a14d8)
#define FA_F_PAD         FF_PICK(0x800a4430, 0x800a4430)
#define FA_F_PASS        FF_PICK(0x800a65a4, 0x800a65a4)
#define FA_B_FN_STAGE    FF_PICK(0x800b9568, 0x800b9568)
#define FA_B_FN_ACTOR    FF_PICK(0x800ba598, 0x800ba598)
/* the parts draw: past the two words that put into $at where a face that
 * is not drawn goes on, and that place */
#define FA_B_EMIT_RET    0x800d2ab4
#define FA_B_EMIT_SKIP   0x800d2cd0
#define FA_B_LOOK        FF_PICK(0x801518e4, 0x801518f8)
#define FA_B_PARTS       FF_PICK(0x800f8178, 0x800f818c)
#define FA_B_SHAKES      FF_PICK(0x80163b44, 0x80163b58)
#define FA_B_LIGHT       FF_PICK(0x800f5b70, 0x800f5b84)
#define FA_B_HIDDEN      FF_PICK(0x800f8380, 0x800f8394)
#define FA_B_HELD        FF_PICK(0x800fa6dc, 0x800fa6f0)
#define FA_B_STATE       FF_PICK(0x80151200, 0x80151214)
/* the marker over an actor: a byte for each of the menu's windows (2 while
 * it is up), whose turn it is, and the one pointed at */
#define FA_B_WINDOWS     FF_PICK(0x800f514c, 0x800f5160)
#define FA_B_TURN        FF_PICK(0x800f38a0, 0x800f38b4)
#define FA_B_TARGET      FF_PICK(0x80158cfc, 0x80158d10)
/* counted on by every draw of a sign over an actor (asleep, silenced) */
#define FA_B_ICONS       FF_PICK(0x800ea1ec, 0x800ea200)
/* 16 bytes an actor: +2 and +3 the counts over one sentenced or going
 * numb, +12 his state's bits, by which a count, a sign or none is drawn */
#define FA_B_COUNTS      FF_PICK(0x801636b8, 0x801636cc)
/* the rain's drops, and which stage this is */
#define FA_B_RAIN        FF_PICK(0x8015e1e8, 0x8015e1fc)
#define FA_B_STAGE       FF_PICK(0x80163614, 0x80163628)
#define FA_B_FN_SHADOW   FF_PICK(0x800bb030, 0x800bb030)
#define FA_B_FN_LINKOT   FF_PICK(0x800d8b60, 0x800d8b60)
#define FA_B_WAIT_RET    FF_PICK(0x800d8aa8, 0x800d8aa8)
#define FA_B_POOL0       FF_PICK(0x80168000, 0x80168000)
#define FA_B_POOL1       FF_PICK(0x80184000, 0x80184000)
#endif

/* the field's frame struct (FF_JP has its own) */
#ifndef FA_FRAME_SIZE
#define FA_FRAME_SIZE    0x1789c
#define FA_FRAME_HI      0
#endif

/* the swirl into a fight, the same on every release: the fields it has
 * gone, the step it is at, the list of the next one's squares, and the
 * 128 KiB such lists are in */
#define FA_SWIRL_FIELDS  0x8019daa0
#define FA_SWIRL_STEP    0x8019da9c
#define FA_SWIRL_SQUARES 0x8019d5e8
#define FA_SWIRL_LISTS   0x80180000

#endif
