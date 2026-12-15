/* The addresses the field's code (ff_fps.S, ff_build.c, ff_real.c) names,
 * for the NTSC-U disc and for the PAL one (FF_PAL set: build.sh builds
 * the code once for each). The field module's code is at the same
 * addresses in both; the kernel's routines and data, and the field
 * module's data, are elsewhere, and not by one shift: each PAL address
 * was read from the instruction of the PAL game that names it, where the
 * NTSC-U game names the NTSC-U one (ff7/README.md 12.1). Included by C
 * and by the assembler. */
#ifndef FF_ADDR_H
#define FF_ADDR_H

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
#define FA_FADE_B       FF_PICK(0x80074f8a, 0x80074e6e)
#define FA_BUF_INDEX    FF_PICK(0x80075dec, 0x80075ccc)
#define FA_MENU_OT      FF_PICK(0x8007e7a0, 0x8007e680)
#define FA_DRAWENV      FF_PICK(0x8007eaac, 0x8007e98c)
#define FA_DISPENV      FF_PICK(0x8007eb68, 0x8007ea48)
#define FA_WINDOW       FF_PICK(0x800832a0, 0x80083174)
#define FA_CBMODE       FF_PICK(0x80095dd4, 0x80095ca8)
#define FA_MOVIE_BG     FF_PICK(0x8009a060, 0x80062ef0)
#define FA_ACTORS       FF_PICK(0x8009ac1c, 0x8009aae8)
#define FA_NO_SCENE     FF_PICK(0x8009ac2c, 0x8009aaf8)
#define FA_MENU_ON      FF_PICK(0x8009ac40, 0x8009ab0c)
#define FA_FADE_A       FF_PICK(0x8009ac42, 0x8009ab0e)
#define FA_MODULE       FF_PICK(0x8009c560, 0x8009c42c)
#define FA_HELD         FF_PICK(0x8009c6d8, 0x8009c5a4)

/* the field module's data */
#define FA_DROPS        FF_PICK(0x800e42d8, 0x800e42f0)
#define FA_FRAME        FF_PICK(0x800e4df0, 0x800e4e08)
#define FA_MOVIE        FF_PICK(0x80114488, 0x801144a0)
#define FA_BLINK        FF_PICK(0x801144d8, 0x801144f0)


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

#endif
