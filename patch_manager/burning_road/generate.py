"""Build Burning Road's resident hooks for every version (burning_road.h).

usage: generate.py [--exe VERSION=PATH ...] [--cross mipsel-linux-gnu-]

The guest code is built once per version with that version's addresses.
Given a version's original PS-X EXE, every hooked site and the road loads
are checked against it first.
"""

import argparse
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parent
# Widescreen: Ridge Racer's code (../rr/rr_ws.c), each version's addresses.
# What it keeps, its buffers of the game's 2D narrowed, then its code; the
# code before it (widescreen.c's, the code at 0x80824020 and, before that,
# 0x80820020 + n * 0x1000) is old code, the game's words that led into it
# put back (its gone sites)
WS_STATE = 0x80800000
WS_HUD_BYTES = 0x2000
WS_LIST_BYTES = 0xc800
WS_CODE = 0x8082a000
WS_END = 0x80830000
WS_STATE_WORDS = (0x100 + 0x80 + 2 * WS_HUD_BYTES + 2 * WS_LIST_BYTES) // 4
WS_LD = '''OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   . = 0x%08x;
   .state : { rr_ws = .; . += 0x100; rr_ws_prim_buf = .; . += 0x80;
              rr_ws_hud_buf = .; . += 2 * 0x%x; rr_ws_list_buf = .; . += 2 * 0x%x;
              rr_ws_end = .; }
   ASSERT(. <= 0x%08x, "Widescreen's buffers run into its code")
   . = 0x%08x;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   ASSERT(. <= 0x%08x, "Widescreen's code runs into what comes after it")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rr_ws, not in .bss")
}
''' % (WS_STATE, WS_HUD_BYTES, WS_LIST_BYTES, WS_CODE, WS_CODE, WS_END)
# the entry points rr_ws_stubs.S gives, 8 bytes each: the race loop's
# ClearOTagR, DrawOTag's call of the GPU's driver, any other ClearOTagR,
# then (unused here) Wipeout's four, then DrawPrim's calls
WS_ENTRY_CLEAR, WS_ENTRY_OTAG, WS_ENTRY_GALCLEAR, WS_ENTRY_PRIM = 0x00, 0x08, 0x10, 0x38
WS_ENTRIES = ('rr_ws_entry_clear', 'rr_ws_entry_otag', 'rr_ws_entry_galclear',
              'rr_ws_entry_facing', 'rr_ws_entry_cull', 'rr_ws_entry_sprite',
              'rr_ws_entry_picture', 'rr_ws_entry_prim')
# DrawOTag's call of the GPU's driver (jalr v0), 0x58 into it
WS_OTAG_AT = 0x58
WS_OTAG_OLD = 0x0040f809
# the old Widescreen's code, whose sites are put back
WIDESCREEN_CODE = 0x80824020
SAVE_OVERWRITE_CODE = 0x80825020
# Fast I/O: the request's four words, then its code
FASTIO_REQUEST = 0x80828000
# ... and the request to the SPU's port, after it
FASTIO_SPU_REQUEST = 0x80828010
# ... and the word that says br_fastio_track's free section is open
FASTIO_FREE_ON = 0x80828020
FASTIO_CODE = 0x80828030
# Geometry Correction: its param word, then its code
GEOMETRY_PARAM = 0x80826000
GEOMETRY_CODE = 0x80826010
# Leave 0x80827000 for earlier versions of Fast I/O.
WAIT_PARAM = 0x80829000
WAIT_CODE = WAIT_PARAM + 0x10
# FPS Unlock in patch memory: code, then the kept registers and the words
# beside them, the state, and the stack (its top)
FPS_CODE = 0x80844000
FPS_REGS = 0x80848000
FPS_STATE = 0x80830000
FPS_STACK_TOP = 0x80860000
FPS_TICK_LINES = 525
# Graphics Enhancements in patch memory: its state (zeroed when it is put
# in; param at +4), the words its entries keep, the copy of the game's
# block drawer, the far tables, the stack (its top), the code, the ring
GFX_STATE = 0x80860000
GFX_STATE_WORDS = 256
GFX_KEEP = 0x80860400
# FPS Unlock's words for it: its count of ticks it made pictures for, and
# 1 while it projects the tick again (gfx.c)
GFX_COVER = 0x80860540
GFX_SKIP = 0x80860544
GFX_COPY = 0x80861000
GFX_FAR = 0x80864000
# Power of two including the end tag, so a link gives the table's base.
GFX_FAR_N = 2047
GFX_STACK_TOP = 0x80870000
GFX_CODE = 0x80874000
GFX_RING = 0x80880000
GFX_RING_BYTES = 0xd0000
# The blocks' bounds (gfx.c), 4 halfwords each for 1024, after the ring.
GFX_REACH = GFX_RING + GFX_RING_BYTES
assert GFX_REACH + 1024 * 8 <= 0x80a00000
GFX_BLOCK_MOST = 0x8000
# The game's cell lists can end before its last face bucket. Back up by
# one cell diagonal (at most 18,066 units) plus margin for the view's
# pitch. Keep the same far end and 64 units per bucket.
GFX_OVERLAP = 320
GFX_NEAR = (5742 - 8 * GFX_OVERLAP) // 2
GFX_BUCKETS = 1023 + GFX_OVERLAP
assert GFX_BUCKETS <= GFX_FAR_N
assert GFX_FAR % ((GFX_FAR_N + 1) * 4) == 0
# the drawer's six depth sites (sra v0, v0, 1 for a triangle's AVSZ3, 5
# for a quad's sum of SZ) and, 12 bytes on, each test of the bucket
# (sltiu v0, v0, 5743); the primitive cursor's lui; lw t3 and lui at;
# sw t3; the same offsets in every version
GFX_DEPTH = ((0x28c, 1), (0x420, 5), (0x914, 1), (0xd94, 1), (0x12a4, 5), (0x1828, 5))
GFX_CURSOR = (0xe4, 0x20c0)
# Type 7 quads: the four vertex indices, the accepted face and the next face.
GFX_QUAD = 0x171c
GFX_KEEP_QUAD = 0x1840
GFX_NEXT_QUAD = 0x20ac
# The turning model drawer's textured quads (windmill blades).
TURN_FLAG = 0xba0
# The nop before the shift. Its delay slot keeps the game's shift.
TURN_DEPTH = 0xbcc
GFX_LD = '''SECTIONS
{
  . = 0x%08x;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.sdata*) *(.bss*) *(.sbss*) }
  br_gfx = 0x%08x;
  br_gfx_cur_f = br_gfx + 8;
  br_gfx_keep = 0x%08x;
  br_gfx_model_ra = br_gfx_keep + 0x100;
  br_gfx_stack_top = 0x%08x;
  ASSERT(. <= 0x%08x, "Graphics Enhancements' code runs into its ring")
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
''' % (GFX_CODE, GFX_STATE, GFX_KEEP, GFX_STACK_TOP, GFX_RING)
FPS_LD = '''SECTIONS
{
  . = 0x%08x;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.sdata*) *(.bss*) *(.sbss*) }
  br_regs = 0x%08x;
  br_game_sp = br_regs + 34 * 4;
  br_call_fn = br_game_sp + 4;
  br_call_sp = br_game_sp + 8;
  br_call_ra = br_game_sp + 12;
  br_state = 0x%08x;
  br_sets = br_state + 0x1000;
  br_stack_top = 0x%08x;
  ASSERT(. <= br_regs, "FPS Unlock's code runs into its registers")
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
''' % (FPS_CODE, FPS_REGS, FPS_STATE, FPS_STACK_TOP)
ROAD_OLD = 0x8FA40358            # lw a0, 0x358(sp)
ROAD_NEW = 0x3404166E            # li a0, 0x166e

# The menus' draw-OT callers, then the hooks shared by every version.
MENU_SUBMITS = 7

VERSIONS = {
    'us': {
        'serial': 'SLUS-00324',
        # Fast I/O: the routine that reads sectors for every load
        'fastio_read': 0x8004154c,
        # ... and the stream's reader, with its counts: the bytes left of
        # the file, the sector it stands at and its place
        'fastio_stream': 0x800417e0,
        'fastio_left': 0x8005a7b0,
        'fastio_lba': 0x8005aa18,
        'fastio_place': 0x8005a940,
        # ... and where the loading screen sets how dark it begins
        'fastio_fade': 0x800315b0,
        # ... and the music's pause (CdControlB(CdlPause)) and libcd's
        # CdControl, which CdControlB is 0x284 past
        'fastio_pause': 0x80013bc8,
        # ... and the call of SpuWrite where the race's sounds go to the
        # SPU, SpuWrite, and libspu's transfer mode and address
        'fastio_spu': 0x8002e0c0,
        # ... and the texture pages' unscrambling, with its call, and the
        # track's setting up, with its three calls
        'fastio_xor': 0x80012a58,
        'fastio_xor_call': 0x80012c7c,
        'fastio_track': 0x8001fae0,
        'fastio_track_calls': (0x8003b1e4, 0x8003bd64, 0x8003c658),
        # Graphics Enhancements: the track's block drawer, the race's call after
        # the track's drawing (its site and the routine), what the drawer and
        # its tests read and write (gfx_globals checks each against the code)
        'gfx': {
            'drawer': 0x80020464, 'drawer_end': 0x80022560, 'site': 0x80041104,
            'next': 0x8003f1bc, 'vec_ptr': 0x8005aa3c, 'xyz': 0x800c80e0,
            'cursor': 0x8005a848, 'ot_ptr': 0x8005a96c, 'block_table': 0x8005aa44,
            'block_base': 0x8005a85c, 'view_rot': 0x800c54e0, 'struct_a': 0x8005aab0,
            'word_a': 0x8005ae7c, 'word_b': 0x8005ae80, 'yaw': 0x800b849c,
            'struct_b': 0x8005aa1c, 'cam_x': 0x800c54c8, 'cam_z': 0x800c54d0,
            'zmin': 0x8005aa24, 'zmax': 0x8005aa30, 'cell_z': 0x8005aa38,
            'grid_w': 0x8005a7f8, 'cell_lists': 0x8005aaac, 'lists': 0x8005a934,
            # the models' distance tests (the cars, the traffic, the scenery's
            # objects): (kind, the bnez of the test behind, x, y, its bound,
            # where it leads, where the routine keeps $ra); gfx_model_stubs
            # says what each is
            'models': [('B', 0x80018068, 'a1', 'a0', 129, 0x80018078, 0),
                       ('A', 0x80018410, 'v1', 'a1', 64, 0x80018e10, 52),
                       ('A', 0x80018ee0, 'a0', 'v1', 129, 0x80019768, 48),
                       ('A', 0x8001983c, 'a0', 'v1', 129, 0x8001a184, 52),
                       ('A', 0x8001a604, 'v1', 'a1', 129, 0x8001b2b0, 108),
                       ('A', 0x8001b39c, 'v1', 'a1', 129, 0x8001bf88, 92),
                       ('A', 0x8001c0dc, 'a0', 'v1', 129, 0x8001cc6c, 88)],
        },
        'fastio_spu_write': 0x8004e214,
        'fastio_spu_mode': 0x80059c60,
        'fastio_spu_addr': 0x80059c44,
        'fastio_cd_control': 0x8004ee78,
        # Geometry Correction: the dividers' three leaves (the first of
        # each one's corner loads) and, for the track's five calls of a
        # divider, each corner's two halfword stores into the work area
        # with the offset in the primitive ($t3) it comes from
        'geom_leaves': (0x80047a8c, 0x80047f04, 0x80048428),
        'geom_corners': (
            (0x80020b8c, 0xa6220010, 0x80020b98, 0xa6220012, 8),
            (0x80020ba4, 0xa6220028, 0x80020bb0, 0xa622002a, 12),
            (0x80020bbc, 0xa6220040, 0x80020bc8, 0xa6220042, 16),
            (0x80020bd4, 0xa6220058, 0x80020be4, 0xa622005a, 20),
            (0x800210a0, 0xa622001c, 0x800210ac, 0xa622001e, 8),
            (0x800210b8, 0xa6220034, 0x800210c4, 0xa6220036, 16),
            (0x800210d0, 0xa622004c, 0x80021118, 0xa627004e, 24),
            (0x80021520, 0xa622001c, 0x8002152c, 0xa622001e, 8),
            (0x80021538, 0xa6220034, 0x80021544, 0xa6220036, 16),
            (0x80021550, 0xa622004c, 0x80021590, 0xa627004e, 24),
            (0x80021aa4, 0xa6220010, 0x80021ab0, 0xa6220012, 8),
            (0x80021abc, 0xa6220028, 0x80021ac8, 0xa622002a, 16),
            (0x80021ad4, 0xa6220040, 0x80021ae0, 0xa6220042, 24),
            (0x80021aec, 0xa6220058, 0x80021b38, 0xa628005a, 32),
            (0x80022020, 0xa6890010, 0x8002202c, 0xa6880012, 8),
            (0x80022038, 0xa6870028, 0x80022044, 0xa686002a, 16),
            (0x80022050, 0xa6850040, 0x80022074, 0xa6820042, 24),
            (0x80022088, 0xa6830058, 0x800220c4, 0xa682005a, 32),
        ),
        # ... and the five routines' first box test (slti v0, v0, 48), a
        # face's corners and the beqz after it
        'geom_whole': (
            (0x80020a30, 4, 0x10400017),
            (0x80020ed8, 3, 0x1040001c),
            (0x80021358, 3, 0x1040001c),
            (0x800218c0, 4, 0x1040001b),
            (0x80021e48, 4, 0x10400010),
        ),
        'defs': {
            'BR_OT_FIRST': 0x800b9948, 'BR_PRIM_FIRST': 0x8005d680,
            'BR_PRIM_CURSOR': 0x8005a848, 'BR_DRAW_OT': 0x8004917c,
            'BR_DRAW_PRIM': 0x8004911c, 'BR_CAR_PREVIEW': 0x8001a454,
            'BR_RACE_BEGIN': 0x800135d8, 'BR_QUALIFY_TEXT': 0x8003a010,
            'BR_LEADER_PIECE': 0x80015b48, 'BR_RACE_EXIT': 0x8001358c,
            'BR_RACE_PAUSE': 0x800406d0, 'BR_CARD_OPEN': 0x80045cd8,
            'BR_CARD_WRITE': 0x80045cf8, 'BR_CARD_CLOSE': 0x80045d08,
            'BR_SAVE_EXISTS': 0x8004461c,
        },
        'ready': 0x80013874,
        'road': (0x800221a8, 0x800222b0, 0x800223b8, 0x800224c0),
        'car_preview': (0x80038380, 0x80038388),
        'leader': (0x8003dfcc, 0x8003dfe0, 0x8003e0c8, 0x8003e0dc),
        'race': (0x80041088, 0x80041290, 0x800413d0, 0x8004146c, 0x800413b0),
        'pause': (0x80040848, 0x8004088c, 0x80015ee4),
        'menus': (0x800314c4, 0x80031648, 0x80031810, 0x80031cb8,
                  0x80031d70, 0x80031e20, 0x80039ac0),
        # Widescreen: libgpu's ClearOTagR's calls (the race loop's is the
        # one after race_begin's), and DrawPrim's
        'ws_clears': (0x80031468, 0x800315ec, 0x800317b4, 0x80031ba4,
                      0x80031c4c, 0x800327f4, 0x80032f80, 0x80033528,
                      0x80033b04, 0x80034820, 0x80034e00, 0x80035c5c,
                      0x800365f8, 0x80036b3c, 0x80039488, 0x80041098),
        'ws_prims': (0x80015e7c, 0x80015ee4, 0x80040740, 0x80040790,
                      0x80040848, 0x8004088c, 0x80040c1c, 0x80040c5c),
        'card': (0x8004419c, 0x800441d8),
        # FPS Unlock: the race's DrawSync site, the routines and globals it uses
        'fps_gp_offsets': (572, 1324, 1332, 972),
        'fps': {
            'BR_VIEW': 0x800c54c0,
            'BR_FLAKES': 0x800b5d6c,
            'BR_MODEL_MATRIX': 0x800180fc,
            'BR_OBJECTS': 0x8005a988,
            'BR_IN_VIEW': 0x80017fec,
            'BR_TURN_MODEL': 0x80022560,
            'BR_CAR_PICK': 0x80030210,
            'BR_CAR_PART': 0x800297f4,
            'BR_VIEW_MODEL': 0x8001bfd4,
            'BR_CAR_COUNT': 0x8005a864,
            'BR_PLAYER_ON': 0x8005a8ec,
            'BR_CARS': 0x800cdcac,
            'BR_VIEW_MODEL_ON': 0x8005a8a4,
            'BR_VIEW_CAR': 0x8005aab4,
            'BR_VIEW_MODEL_ARG': 0x800b54c0,
            'BR_GP': 0x8005a5a0,
            'BR_SYNC_SITE': 0x8004121c,
            # the countdown's digit (its counter and stage): the race's call
            # of it, the routine, and what it draws with
            # the race time's last two digits (the HUD's two calls of the
            # digit sprite's routine for them) and the tick count it shows
            'BR_TIME_SITE_TENS': 0x8003e74c, 'BR_TIME_SITE_ONES': 0x8003e764,
            'BR_HUD_DIGIT': 0x80015b48, 'BR_RACE_TIME': 0x8005ab20,
            'BR_COUNT_SITE': 0x8003d43c, 'BR_COUNT_DIGIT': 0x8003d1d4,
            'BR_MODEL_NEW': 0x80017f94, 'BR_MODEL_SHAPE': 0x80017e78,
            'BR_MODEL_PLACE': 0x80017e9c, 'BR_MODEL_TURN': 0x80017eac,
            'BR_MODEL_DRAW': 0x80018e54, 'BR_MODEL_FREE': 0x80017fcc,
            'BR_DRAWSYNC': 0x80048c18,
            'BR_CLEAROTAGR': 0x80049084,
            'BR_PUTDRAWENV': 0x800491f0,
            'BR_TICK_DRAW2': 0x800202d8,
            'BR_TICK_DRAW3': 0x8003d2f4,
            'BR_VIEW0': 0x8003f2d8,
            'BR_VIEW1A': 0x8003efb4,
            'BR_VIEW1B': 0x8003f6fc,
            'BR_VIEW2A': 0x8003f068,
            'BR_VIEW2B': 0x8003fe34,
            'BR_TICK_DRAW4': 0x8003dcb0,
            'BR_TICK_DRAW6': 0x800285e4,
            'BR_TICK_DRAW7': 0x80023284,
            'BR_TICK_DRAW8': 0x80031238,
            'BR_TICK_DRAW9': 0x8003db14,
            'BR_VIEW_MODE': 0x8005aad8,
            'BR_TICK_DRAW9_ON': 0x8005a840,
            'BR_TICK_DRAW9_MODE': 0x8005a9e8,
            'BR_QUALIFY_ON': 0x8005a868,
        },
        # libetc VSync()'s wait for the count of vertical blanks
        'vsync_loop': (0x80045064, (
            0x8fa20010, 0x00000000, 0x2442ffff, 0xafa20010, 0x8fa20010,
            0x00000000, 0x1443000c, 0x00000000, 0x3c048001, 0x24840c54,
            0x0c0147a0, 0x00000000, 0x0c01175a, 0x00002021, 0x34040003,
            0x0c01175e, 0x00002821, 0x08011432, 0x00000000, 0x3c028005,
            0x8c425174, 0x00000000, 0x0044102a, 0x1440ffe8, 0x00000000,
        )),
    },
    'eu': {
        'serial': 'SLES-00345',
        # Fast I/O: the routine that reads sectors for every load
        'fastio_read': 0x80041358,
        # ... and the stream's reader, with its counts: the bytes left of
        # the file, the sector it stands at and its place
        'fastio_stream': 0x800415ec,
        'fastio_left': 0x8005a570,
        'fastio_lba': 0x8005a7d8,
        'fastio_place': 0x8005a700,
        # ... and where the loading screen sets how dark it begins
        'fastio_fade': 0x80031544,
        # ... and the music's pause (CdControlB(CdlPause)) and libcd's
        # CdControl, which CdControlB is 0x284 past
        'fastio_pause': 0x80013cd8,
        # ... and the call of SpuWrite where the race's sounds go to the
        # SPU, SpuWrite, and libspu's transfer mode and address
        'fastio_spu': 0x8002e0a4,
        # ... and the texture pages' unscrambling, with its call, and the
        # track's setting up, with its three calls
        'fastio_xor': 0x800129f0,
        'fastio_xor_call': 0x80012c14,
        'fastio_track': 0x8001fbfc,
        'fastio_track_calls': (0x8003b064, 0x8003bbe4, 0x8003c4d8),
        # Graphics Enhancements: the track's block drawer, the race's call after
        # the track's drawing (its site and the routine), what the drawer and
        # its tests read and write (gfx_globals checks each against the code)
        'gfx': {
            'drawer': 0x80020580, 'drawer_end': 0x8002267c, 'site': 0x80040f08,
            'next': 0x8003efc0, 'vec_ptr': 0x8005a7fc, 'xyz': 0x800c7ea0,
            'cursor': 0x8005a608, 'ot_ptr': 0x8005a72c, 'block_table': 0x8005a804,
            'block_base': 0x8005a61c, 'view_rot': 0x800c52a0, 'struct_a': 0x8005a870,
            'word_a': 0x8005ac3c, 'word_b': 0x8005ac40, 'yaw': 0x800b825c,
            'struct_b': 0x8005a7dc, 'cam_x': 0x800c5288, 'cam_z': 0x800c5290,
            'zmin': 0x8005a7e4, 'zmax': 0x8005a7f0, 'cell_z': 0x8005a7f8,
            'grid_w': 0x8005a5b8, 'cell_lists': 0x8005a86c, 'lists': 0x8005a6f4,
            # the models' distance tests (the cars, the traffic, the scenery's
            # objects): (kind, the bnez of the test behind, x, y, its bound,
            # where it leads, where the routine keeps $ra); gfx_model_stubs
            # says what each is
            'models': [('B', 0x80018184, 'a1', 'a0', 129, 0x80018194, 0),
                       ('A', 0x8001852c, 'v1', 'a1', 64, 0x80018f2c, 52),
                       ('A', 0x80018ffc, 'a0', 'v1', 129, 0x80019884, 48),
                       ('A', 0x80019958, 'a0', 'v1', 129, 0x8001a2a0, 52),
                       ('A', 0x8001a720, 'v1', 'a1', 129, 0x8001b3cc, 108),
                       ('A', 0x8001b4b8, 'v1', 'a1', 129, 0x8001c0a4, 92),
                       ('A', 0x8001c1f8, 'a0', 'v1', 129, 0x8001cd88, 88)],
        },
        'fastio_spu_write': 0x8004dff8,
        'fastio_spu_mode': 0x80059a28,
        'fastio_spu_addr': 0x80059a0c,
        'fastio_cd_control': 0x8004ec5c,
        # Geometry Correction: the dividers' three leaves (the first of
        # each one's corner loads) and, for the track's five calls of a
        # divider, each corner's two halfword stores into the work area
        # with the offset in the primitive ($t3) it comes from
        'geom_leaves': (0x80047870, 0x80047ce8, 0x8004820c),
        'geom_corners': (
            (0x80020ca8, 0xa6220010, 0x80020cb4, 0xa6220012, 8),
            (0x80020cc0, 0xa6220028, 0x80020ccc, 0xa622002a, 12),
            (0x80020cd8, 0xa6220040, 0x80020ce4, 0xa6220042, 16),
            (0x80020cf0, 0xa6220058, 0x80020d00, 0xa622005a, 20),
            (0x800211bc, 0xa622001c, 0x800211c8, 0xa622001e, 8),
            (0x800211d4, 0xa6220034, 0x800211e0, 0xa6220036, 16),
            (0x800211ec, 0xa622004c, 0x80021234, 0xa627004e, 24),
            (0x8002163c, 0xa622001c, 0x80021648, 0xa622001e, 8),
            (0x80021654, 0xa6220034, 0x80021660, 0xa6220036, 16),
            (0x8002166c, 0xa622004c, 0x800216ac, 0xa627004e, 24),
            (0x80021bc0, 0xa6220010, 0x80021bcc, 0xa6220012, 8),
            (0x80021bd8, 0xa6220028, 0x80021be4, 0xa622002a, 16),
            (0x80021bf0, 0xa6220040, 0x80021bfc, 0xa6220042, 24),
            (0x80021c08, 0xa6220058, 0x80021c54, 0xa628005a, 32),
            (0x8002213c, 0xa6890010, 0x80022148, 0xa6880012, 8),
            (0x80022154, 0xa6870028, 0x80022160, 0xa686002a, 16),
            (0x8002216c, 0xa6850040, 0x80022190, 0xa6820042, 24),
            (0x800221a4, 0xa6830058, 0x800221e0, 0xa682005a, 32),
        ),
        # ... and the five routines' first box test (slti v0, v0, 48), a
        # face's corners and the beqz after it
        'geom_whole': (
            (0x80020b4c, 4, 0x10400017),
            (0x80020ff4, 3, 0x1040001c),
            (0x80021474, 3, 0x1040001c),
            (0x800219dc, 4, 0x1040001b),
            (0x80021f64, 4, 0x10400010),
        ),
        'defs': {
            'BR_OT_FIRST': 0x800b9708, 'BR_PRIM_FIRST': 0x8005d440,
            'BR_PRIM_CURSOR': 0x8005a608, 'BR_DRAW_OT': 0x80048f60,
            'BR_DRAW_PRIM': 0x80048f00, 'BR_CAR_PREVIEW': 0x8001a570,
            'BR_RACE_BEGIN': 0x80013570, 'BR_QUALIFY_TEXT': 0x80039e90,
            'BR_LEADER_PIECE': 0x80015c64, 'BR_RACE_EXIT': 0x80013524,
            'BR_RACE_PAUSE': 0x800404d4, 'BR_CARD_OPEN': 0x80045abc,
            'BR_CARD_WRITE': 0x80045adc, 'BR_CARD_CLOSE': 0x80045aec,
            'BR_SAVE_EXISTS': 0x80044400,
        },
        'ready': 0x80013948,
        'road': (0x800222c4, 0x800223cc, 0x800224d4, 0x800225dc),
        'car_preview': (0x80038200, 0x80038208),
        'leader': (0x8003ddec, 0x8003de00, 0x8003dee8, 0x8003defc),
        'race': (0x80040e8c, 0x80041094, 0x800411dc, 0x80041278, 0x800411bc),
        'pause': (0x8004064c, 0x80040690, 0x80016000),
        'menus': (0x80031458, 0x800315dc, 0x800317a4, 0x80031c4c,
                  0x80031d04, 0x80031db4, 0x80039940),
        # Widescreen: libgpu's ClearOTagR's calls (the race loop's is the
        # one after race_begin's), and DrawPrim's
        'ws_clears': (0x800313fc, 0x80031580, 0x80031748, 0x80031b38,
                      0x80031be0, 0x80032788, 0x80032f08, 0x800333b0,
                      0x8003398c, 0x800346a8, 0x80034c88, 0x80035ae4,
                      0x80036480, 0x800369bc, 0x80039308, 0x80040e9c),
        'ws_prims': (0x80015f98, 0x80016000, 0x80040544, 0x80040594,
                      0x8004064c, 0x80040690, 0x80040a20, 0x80040a60),
        'card': (0x80043f94, 0x80043fd0),
        # FPS Unlock: the race's DrawSync site, the routines and globals it uses
        'fps_gp_offsets': (564, 1316, 1324, 964),
        'fps': {
            'BR_VIEW': 0x800c5280,
            'BR_FLAKES': 0x800b5b2c,
            'BR_MODEL_MATRIX': 0x80018218,
            'BR_OBJECTS': 0x8005a748,
            'BR_IN_VIEW': 0x80018108,
            'BR_TURN_MODEL': 0x8002267c,
            'BR_CAR_PICK': 0x800301b4,
            'BR_CAR_PART': 0x80029884,
            'BR_VIEW_MODEL': 0x8001c0f0,
            'BR_CAR_COUNT': 0x8005a624,
            'BR_PLAYER_ON': 0x8005a6ac,
            'BR_CARS': 0x800cda6c,
            'BR_VIEW_MODEL_ON': 0x8005a664,
            'BR_VIEW_CAR': 0x8005a874,
            'BR_VIEW_MODEL_ARG': 0x800b5280,
            'BR_GP': 0x8005a368,
            'BR_SYNC_SITE': 0x80041020,
            # the countdown's digit (its counter and stage): the race's call
            # of it, the routine, and what it draws with
            # the race time's last two digits (the HUD's two calls of the
            # digit sprite's routine for them) and the tick count it shows
            'BR_TIME_SITE_TENS': 0x8003e56c, 'BR_TIME_SITE_ONES': 0x8003e584,
            'BR_HUD_DIGIT': 0x80015c64, 'BR_RACE_TIME': 0x8005a8e0,
            'BR_COUNT_SITE': 0x8003d25c, 'BR_COUNT_DIGIT': 0x8003d054,
            'BR_MODEL_NEW': 0x800180b0, 'BR_MODEL_SHAPE': 0x80017f94,
            'BR_MODEL_PLACE': 0x80017fb8, 'BR_MODEL_TURN': 0x80017fc8,
            'BR_MODEL_DRAW': 0x80018f70, 'BR_MODEL_FREE': 0x800180e8,
            'BR_DRAWSYNC': 0x800489fc,
            'BR_CLEAROTAGR': 0x80048e68,
            'BR_PUTDRAWENV': 0x80048fd4,
            'BR_TICK_DRAW2': 0x800203f4,
            'BR_TICK_DRAW3': 0x8003d174,
            'BR_VIEW0': 0x8003f0dc,
            'BR_VIEW1A': 0x8003edb8,
            'BR_VIEW1B': 0x8003f500,
            'BR_VIEW2A': 0x8003ee6c,
            'BR_VIEW2B': 0x8003fc38,
            'BR_TICK_DRAW4': 0x8003dad0,
            'BR_TICK_DRAW6': 0x80028674,
            'BR_TICK_DRAW7': 0x800233a0,
            'BR_TICK_DRAW8': 0x800311cc,
            'BR_TICK_DRAW9': 0x8003d934,
            'BR_VIEW_MODE': 0x8005a898,
            'BR_TICK_DRAW9_ON': 0x8005a600,
            'BR_TICK_DRAW9_MODE': 0x8005a7a8,
            'BR_QUALIFY_ON': 0x8005a628,
        },
        # libetc VSync()'s wait for the count of vertical blanks
        'vsync_loop': (0x80044e48, (
            0x8fa20010, 0x00000000, 0x2442ffff, 0xafa20010, 0x8fa20010,
            0x00000000, 0x1443000c, 0x00000000, 0x3c048001, 0x24840bec,
            0x0c014719, 0x00000000, 0x0c0116d3, 0x00002021, 0x34040003,
            0x0c0116d7, 0x00002821, 0x080113ab, 0x00000000, 0x3c028005,
            0x8c424f3c, 0x00000000, 0x0044102a, 0x1440ffe8, 0x00000000,
        )),
    },
    'jp': {
        'serial': 'SLPS-00518',
        # Fast I/O: the routine that reads sectors for every load
        'fastio_read': 0x800423c4,
        # ... and the stream's reader, with its counts: the bytes left of
        # the file, the sector it stands at and its place
        'fastio_stream': 0x80042658,
        'fastio_left': 0x8005be18,
        'fastio_lba': 0x8005c088,
        'fastio_place': 0x8005bfa8,
        # ... and where the loading screen sets how dark it begins
        'fastio_fade': 0x800316a4,
        # ... and the music's pause (CdControlB(CdlPause)) and libcd's
        # CdControl, which CdControlB is 0x284 past
        'fastio_pause': 0x80013b14,
        # ... and the call of SpuWrite where the race's sounds go to the
        # SPU, SpuWrite, and libspu's transfer mode and address
        'fastio_spu': 0x8002e1b4,
        # ... and the texture pages' unscrambling, with its call, and the
        # track's setting up, with its three calls
        'fastio_xor': 0x80012994,
        'fastio_xor_call': 0x80012bb8,
        'fastio_track': 0x8001fad8,
        'fastio_track_calls': (0x8003bc30, 0x8003c7b0, 0x8003d0a4),
        # Graphics Enhancements: the track's block drawer, the race's call after
        # the track's drawing (its site and the routine), what the drawer and
        # its tests read and write (gfx_globals checks each against the code)
        'gfx': {
            'drawer': 0x80020458, 'drawer_end': 0x80022554, 'site': 0x80041f78,
            'next': 0x8003fc08, 'vec_ptr': 0x8005c0ac, 'xyz': 0x800c9750,
            'cursor': 0x8005beb0, 'ot_ptr': 0x8005bfd4, 'block_table': 0x8005c0b4,
            'block_base': 0x8005bec4, 'view_rot': 0x800c6b50, 'struct_a': 0x8005c120,
            'word_a': 0x8005c4ec, 'word_b': 0x8005c4f0, 'yaw': 0x800b9b0c,
            'struct_b': 0x8005c08c, 'cam_x': 0x800c6b38, 'cam_z': 0x800c6b40,
            'zmin': 0x8005c094, 'zmax': 0x8005c0a0, 'cell_z': 0x8005c0a8,
            'grid_w': 0x8005be60, 'cell_lists': 0x8005c11c, 'lists': 0x8005bf9c,
            # the models' distance tests (the cars, the traffic, the scenery's
            # objects): (kind, the bnez of the test behind, x, y, its bound,
            # where it leads, where the routine keeps $ra); gfx_model_stubs
            # says what each is
            'models': [('B', 0x80018060, 'a1', 'a0', 129, 0x80018070, 0),
                       ('A', 0x80018408, 'v1', 'a1', 64, 0x80018e08, 52),
                       ('A', 0x80018ed8, 'a0', 'v1', 129, 0x80019760, 48),
                       ('A', 0x80019834, 'a0', 'v1', 129, 0x8001a17c, 52),
                       ('A', 0x8001a5fc, 'v1', 'a1', 129, 0x8001b2a8, 108),
                       ('A', 0x8001b394, 'v1', 'a1', 129, 0x8001bf80, 92),
                       ('A', 0x8001c0d4, 'a0', 'v1', 129, 0x8001cc64, 88)],
        },
        'fastio_spu_write': 0x8004f864,
        'fastio_spu_mode': 0x8005b274,
        'fastio_spu_addr': 0x8005b258,
        'fastio_cd_control': 0x800504c8,
        # Geometry Correction: the dividers' three leaves (the first of
        # each one's corner loads) and, for the track's five calls of a
        # divider, each corner's two halfword stores into the work area
        # with the offset in the primitive ($t3) it comes from
        'geom_leaves': (0x800490dc, 0x80049554, 0x80049a78),
        'geom_corners': (
            (0x80020b80, 0xa6220010, 0x80020b8c, 0xa6220012, 8),
            (0x80020b98, 0xa6220028, 0x80020ba4, 0xa622002a, 12),
            (0x80020bb0, 0xa6220040, 0x80020bbc, 0xa6220042, 16),
            (0x80020bc8, 0xa6220058, 0x80020bd8, 0xa622005a, 20),
            (0x80021094, 0xa622001c, 0x800210a0, 0xa622001e, 8),
            (0x800210ac, 0xa6220034, 0x800210b8, 0xa6220036, 16),
            (0x800210c4, 0xa622004c, 0x8002110c, 0xa627004e, 24),
            (0x80021514, 0xa622001c, 0x80021520, 0xa622001e, 8),
            (0x8002152c, 0xa6220034, 0x80021538, 0xa6220036, 16),
            (0x80021544, 0xa622004c, 0x80021584, 0xa627004e, 24),
            (0x80021a98, 0xa6220010, 0x80021aa4, 0xa6220012, 8),
            (0x80021ab0, 0xa6220028, 0x80021abc, 0xa622002a, 16),
            (0x80021ac8, 0xa6220040, 0x80021ad4, 0xa6220042, 24),
            (0x80021ae0, 0xa6220058, 0x80021b2c, 0xa628005a, 32),
            (0x80022014, 0xa6890010, 0x80022020, 0xa6880012, 8),
            (0x8002202c, 0xa6870028, 0x80022038, 0xa686002a, 16),
            (0x80022044, 0xa6850040, 0x80022068, 0xa6820042, 24),
            (0x8002207c, 0xa6830058, 0x800220b8, 0xa682005a, 32),
        ),
        # ... and the five routines' first box test (slti v0, v0, 48), a
        # face's corners and the beqz after it
        'geom_whole': (
            (0x80020a24, 4, 0x10400017),
            (0x80020ecc, 3, 0x1040001c),
            (0x8002134c, 3, 0x1040001c),
            (0x800218b4, 4, 0x1040001b),
            (0x80021e3c, 4, 0x10400010),
        ),
        'defs': {
            'BR_OT_FIRST': 0x800bafb8, 'BR_PRIM_FIRST': 0x8005ecf0,
            'BR_PRIM_CURSOR': 0x8005beb0, 'BR_DRAW_OT': 0x8004a7cc,
            'BR_DRAW_PRIM': 0x8004a76c, 'BR_CAR_PREVIEW': 0x8001a44c,
            'BR_RACE_BEGIN': 0x80013514, 'BR_QUALIFY_TEXT': 0x8003aa5c,
            'BR_LEADER_PIECE': 0x80015b40, 'BR_RACE_EXIT': 0x800134c8,
            'BR_RACE_PAUSE': 0x8004120c, 'BR_CARD_OPEN': 0x80047328,
            'BR_CARD_WRITE': 0x80047348, 'BR_CARD_CLOSE': 0x80047358,
            'BR_SAVE_EXISTS': 0x80045be0,
        },
        'ready': 0x800137b0,
        'road': (0x8002219c, 0x800222a4, 0x800223ac, 0x800224b4),
        'car_preview': (0x80038c0c, 0x80038c14),
        'leader': (0x8003ea18, 0x8003ea2c, 0x8003eb14, 0x8003eb28),
        'race': (0x80041efc, 0x80042104, 0x80042244, 0x800422e0, 0x80042224),
        'pause': (0x800413bc, 0x80041400, 0x80015edc),
        'menus': (0x800315b8, 0x8003173c, 0x80031904, 0x80032090,
                  0x80032148, 0x800321f8, 0x8003a414),
        # Widescreen: libgpu's ClearOTagR's calls (the race loop's is the
        # one after race_begin's), and DrawPrim's
        'ws_clears': (0x8003155c, 0x800316e0, 0x800318a8, 0x80031edc,
                      0x80032024, 0x80032e6c, 0x800336fc, 0x80033ca4,
                      0x800342c4, 0x80034ff0, 0x80035610, 0x8003646c,
                      0x80036e08, 0x8003734c, 0x80039ddc, 0x80041f0c),
        'ws_prims': (0x80015e74, 0x80015edc, 0x80031d88, 0x8004127c,
                      0x800412cc, 0x800413bc, 0x80041400, 0x80041788,
                      0x8004195c, 0x8004199c),
        # Its save routine already skips the create-and-reopen when the
        # save exists; only the failed write leaves a descriptor open.
        'card': (None, 0x80045784),
        # FPS Unlock: the race's DrawSync site, the routines and globals it uses
        'fps_gp_offsets': (656, 1416, 1424, 1056),
        'fps': {
            'BR_VIEW': 0x800c6b30,
            'BR_FLAKES': 0x800b73dc,
            'BR_MODEL_MATRIX': 0x800180f4,
            'BR_OBJECTS': 0x8005bff4,
            'BR_IN_VIEW': 0x80017fe4,
            'BR_TURN_MODEL': 0x80022554,
            'BR_CAR_PICK': 0x80030304,
            'BR_CAR_PART': 0x800298e8,
            'BR_VIEW_MODEL': 0x8001bfcc,
            'BR_CAR_COUNT': 0x8005becc,
            'BR_PLAYER_ON': 0x8005bf54,
            'BR_CARS': 0x800cf31c,
            'BR_VIEW_MODEL_ON': 0x8005bf0c,
            'BR_VIEW_CAR': 0x8005c124,
            'BR_VIEW_MODEL_ARG': 0x800b6b30,
            'BR_GP': 0x8005bbb4,
            'BR_SYNC_SITE': 0x80042090,
            # the countdown's digit (its counter and stage): the race's call
            # of it, the routine, and what it draws with
            # the race time's last two digits (the HUD's two calls of the
            # digit sprite's routine for them) and the tick count it shows
            'BR_TIME_SITE_TENS': 0x8003f198, 'BR_TIME_SITE_ONES': 0x8003f1b0,
            'BR_HUD_DIGIT': 0x80015b40, 'BR_RACE_TIME': 0x8005c190,
            'BR_COUNT_SITE': 0x8003de88, 'BR_COUNT_DIGIT': 0x8003dc20,
            'BR_MODEL_NEW': 0x80017f8c, 'BR_MODEL_SHAPE': 0x80017e70,
            'BR_MODEL_PLACE': 0x80017e94, 'BR_MODEL_TURN': 0x80017ea4,
            'BR_MODEL_DRAW': 0x80018e4c, 'BR_MODEL_FREE': 0x80017fc4,
            'BR_DRAWSYNC': 0x8004a268,
            'BR_CLEAROTAGR': 0x8004a6d4,
            'BR_PUTDRAWENV': 0x8004a840,
            'BR_TICK_DRAW2': 0x800202cc,
            'BR_TICK_DRAW3': 0x8003dd40,
            'BR_VIEW0': 0x8003fd24,
            'BR_VIEW1A': 0x8003fa00,
            'BR_VIEW1B': 0x80040148,
            'BR_VIEW2A': 0x8003fab4,
            'BR_VIEW2B': 0x80040880,
            'BR_TICK_DRAW4': 0x8003e6fc,
            'BR_TICK_DRAW6': 0x800286d8,
            'BR_TICK_DRAW7': 0x80023278,
            'BR_TICK_DRAW8': 0x8003132c,
            'BR_TICK_DRAW9': 0x8003e560,
            'BR_VIEW_MODE': 0x8005c148,
            'BR_TICK_DRAW9_ON': 0x8005bea8,
            'BR_TICK_DRAW9_MODE': 0x8005c054,
            'BR_QUALIFY_ON': 0x8005bed0,
        },
        # libetc VSync()'s wait for the count of vertical blanks
        'vsync_loop': (0x800466b4, (
            0x8fa20010, 0x00000000, 0x2442ffff, 0xafa20010, 0x8fa20010,
            0x00000000, 0x1443000c, 0x00000000, 0x3c048001, 0x24840b90,
            0x0c014d34, 0x00000000, 0x0c011cee, 0x00002021, 0x34040003,
            0x0c011cf2, 0x00002821, 0x080119c6, 0x00000000, 0x3c028005,
            0x8c426788, 0x00000000, 0x0044102a, 0x1440ffe8, 0x00000000,
        )),
    },
}


def jump(address):
    return 0x08000000 | ((address >> 2) & 0x3ffffff)


def jal(address):
    return 0x0c000000 | ((address >> 2) & 0x03ffffff)


def lw(rt, off, base):
    return 0x8c000000 | (base << 21) | (rt << 16) | off


def sw(rt, off, base):
    return 0xac000000 | (base << 21) | (rt << 16) | off


def lwc2(reg, off, base):
    return 0xc8000000 | (base << 21) | (reg << 16) | off


def swc2(reg, off, base):
    return 0xe8000000 | (base << 21) | (reg << 16) | off


def geometry_rows(v, symbols):
    """Every corner the track's dividers copy with the CPU, copied
    through SXY0..2 instead, and the five box tests led to geometry.S
    (see the README's Geometry Correction)."""
    a0, t0, t1, t2, t3, t4, t5, t6, t7, t8 = 4, 8, 9, 10, 11, 12, 13, 14, 15, 24
    ft3, f4, ft4 = v['geom_leaves']
    leaves = (
        (ft3,
         (lw(t4, 16, t0), lw(t5, 16, t1), lw(t6, 16, t2),
          sw(t4, 8, a0), sw(t5, 16, a0), sw(t6, 24, a0)),
         (lwc2(12, 16, t0), lwc2(13, 16, t1), lwc2(14, 16, t2),
          swc2(12, 8, a0), swc2(13, 16, a0), swc2(14, 24, a0))),
        # four corners through three registers: the fourth goes through
        # SXY0 once the first is stored
        (f4,
         (lw(t4, 16, t0), lw(t5, 16, t1), lw(t6, 16, t2), lw(t7, 16, t3),
          sw(t8, 4, a0),
          sw(t4, 8, a0), sw(t5, 12, a0), sw(t6, 16, a0), sw(t7, 20, a0)),
         (lwc2(12, 16, t0), lwc2(13, 16, t1), lwc2(14, 16, t2), sw(t8, 4, a0),
          swc2(12, 8, a0), swc2(13, 12, a0), lwc2(12, 16, t3),
          swc2(14, 16, a0), swc2(12, 20, a0))),
        (ft4,
         (lw(t4, 16, t0), lw(t5, 16, t1), lw(t6, 16, t2), lw(t7, 16, t3),
          sw(t4, 8, a0), sw(t5, 16, a0), sw(t6, 24, a0), sw(t7, 32, a0)),
         (lwc2(12, 16, t0), lwc2(13, 16, t1), lwc2(14, 16, t2),
          swc2(12, 8, a0), lwc2(12, 16, t3),
          swc2(13, 16, a0), swc2(14, 24, a0), swc2(12, 32, a0))),
    )
    rows = []
    for pc_x, old_x, pc_y, old_y, source in v['geom_corners']:
        # sh x, d(base); sh y, d+2(base): lwc2 12, source($t3) in the
        # first's place and swc2 12, d(base) in the second's
        base, d = (old_x >> 21) & 31, old_x & 0xffff
        assert old_x >> 26 == 0x29 and old_y >> 26 == 0x29
        assert (old_y >> 21) & 31 == base and old_y & 0xffff == d + 2
        assert pc_y - pc_x >= 8
        rows.append((pc_x, lwc2(12, source, t3), old_x))
        rows.append((pc_y, swc2(12, d, base), old_y))
    for pc, old, new in leaves:
        rows += [(pc + 4 * k, n, o) for k, (o, n) in enumerate(zip(old, new)) if o != n]
    for pc, corners, split in v['geom_whole']:
        # slti v0, v0, 48; beqz v0, the split
        assert split >> 16 == 0x1040
        entry = symbols['br_geometry_whole_quad' if corners == 4
                        else 'br_geometry_whole_triangle']
        rows.append((pc, jal(entry), 0x28420030))
        rows.append((pc + 4, 0, split))
    return rows


def widescreen_gone(v):
    """The sites the old Widescreen (widescreen.c) led into its code and
    this one leaves alone: put back to the game's own where a state from
    an earlier core has them (its pause's DrawPrim calls are this one's
    too)."""
    d = v['defs']
    race = v['race']
    rows = [(pc, d['BR_CAR_PREVIEW']) for pc in v['car_preview']]
    rows += [(pc, d['BR_LEADER_PIECE']) for pc in v['leader']]
    rows += [(race[0], d['BR_RACE_BEGIN']), (race[1], d['BR_QUALIFY_TEXT']),
             (race[2], d['BR_DRAW_OT']), (race[3], d['BR_RACE_EXIT']),
             (race[4], d['BR_RACE_PAUSE'])]
    rows += [(pc, d['BR_DRAW_OT']) for pc in v['menus']]
    assert len(v['menus']) == MENU_SUBMITS
    return [(pc, 0, jal(original)) for pc, original in rows]


def build_ws(tool, tmp, v):
    """Ridge Racer's ../rr/rr_ws.c for one version: its code, and the
    words written."""
    d = v['defs']
    ot = d['BR_OT_FIRST']
    header = Path(tmp) / 'br_ws.h'
    header.write_text(f'''/* Burning Road's addresses for ../rr/rr_ws.c (generate.py) */
/* libgpu's ClearOTagR: the race loop's call of it is the code's clear
 * entry, every other call of it its other clear's */
#define RRA_CLEAROTAG        0x{v['fps']['BR_CLEAROTAGR']:08x}u
/* the frames: the ordering tables of the two buffers */
#define RRA_WS_FRAME_AT(i)   (0x{ot:08x}u + (i) * 0x{4 * 0x1770:x}u)
#define RRA_WS_FRAME         RRA_WS_FRAME_AT(0)
#define RRA_WS_WIDTH         320
#define RRA_WS_HEIGHT        240
/* the race's list: sent from the table's last place, 0x1770 places, the
 * HUD in the first (the front), drawn last */
#define RRA_WS_LISTS         {{0x{4 * 0x176f:x}u, 0u, 0x1770u, 1u, {{0u, 0u, 0u}}}}
#define RRA_WS_HUD_BURNING   1
#define RRA_WS_HUD_EDGES     1
#define RRA_WS_HUD_LETTER(width, height, y) \\
   ((width) == 9u && (height) == 17u && (s16)(y) >= 185)
/* DrawPrim, for its pause's panel and text */
#define RRA_WS_PRIM          0x{d['BR_DRAW_PRIM']:08x}u
#define RR_WS_HUD_BYTES      0x{WS_HUD_BYTES:x}u
#define RR_WS_LIST_BYTES     0x{WS_LIST_BYTES:x}u
''', encoding='ascii')
    ld = Path(tmp) / 'br_ws.ld'
    ld.write_text(WS_LD, encoding='ascii')
    flags = ['-EL', '-mips1', '-msoft-float', '-mno-abicalls', '-fno-pic', '-G0',
             '-mno-check-zero-division', '-ffreestanding', '-nostdlib', '-fno-builtin',
             '-fno-asynchronous-unwind-tables', '-O2', '-std=c89', '-pedantic',
             '-Wall', '-Wextra', '-Werror', '-include', str(header)]
    obj = str(Path(tmp) / 'rr_ws.o')
    stubs = str(Path(tmp) / 'rr_ws_stubs.o')
    elf = str(Path(tmp) / 'rr_ws.elf')
    binary = Path(tmp) / 'rr_ws.bin'
    tool('gcc', *flags, '-c', ROOT.parent / 'rr' / 'rr_ws.c', '-o', obj)
    tool('gcc', *flags, '-c', ROOT.parent / 'rr' / 'rr_ws_stubs.S', '-o', stubs)
    tool('ld', '-EL', '-T', str(ld), stubs, obj, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = {}
    for row in tool('nm', elf, capture_output=True, text=True).stdout.splitlines():
        f = row.split()
        if len(f) == 3:
            syms[f[2]] = int(f[0], 16)
    for k, name in enumerate(WS_ENTRIES):
        assert syms[name] == WS_CODE + 8 * k, (name, hex(syms[name]))
    assert syms['rr_ws'] == WS_STATE
    code = binary.read_bytes()
    words = list(struct.unpack('<%dI' % (len(code) // 4), code))
    clear = v['race'][0] + 0x10
    assert clear in v['ws_clears']
    rows = [(pc, jal(WS_CODE + (WS_ENTRY_CLEAR if pc == clear else WS_ENTRY_GALCLEAR)),
             jal(v['fps']['BR_CLEAROTAGR'])) for pc in v['ws_clears']]
    rows.append((d['BR_DRAW_OT'] + WS_OTAG_AT, jal(WS_CODE + WS_ENTRY_OTAG), WS_OTAG_OLD))
    rows += [(pc, jal(WS_CODE + WS_ENTRY_PRIM), jal(d['BR_DRAW_PRIM'])) for pc in v['ws_prims']]
    assert (syms['rr_ws_end'] - syms['rr_ws']) // 4 == WS_STATE_WORDS
    return words, rows


def card_hooks(v):
    d = v['defs']
    open_pc, write_pc = v['card']
    hooks = []
    if open_pc is not None:
        hooks.append((open_pc, 'open_save_file', d['BR_CARD_OPEN']))
    hooks.append((write_pc, 'write_save_block', d['BR_CARD_WRITE']))
    return hooks


def build(tool, stem, address, entry, defs, tmp):
    obj = str(Path(tmp) / (stem + '.o'))
    elf = str(Path(tmp) / (stem + '.elf'))
    binary = Path(tmp) / (stem + '.bin')
    tool('gcc', '-Os', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic',
         '-G0', '-ffreestanding', '-fno-builtin', '-fno-unwind-tables',
         '-fno-asynchronous-unwind-tables', '-fno-strict-aliasing',
         '-Wall', '-Wextra', '-Werror',
         *[f'-D{k}=0x{a:08x}u' for k, a in sorted(defs.items())],
         '-c', ROOT / (stem + '.c'), '-o', obj)
    tool('ld', '-Ttext', hex(address), '-e', entry, obj, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '-S', '--defined-only', elf, capture_output=True, text=True).stdout
    symbols, end = {}, address
    for row in syms.splitlines():
        f = row.split()
        if len(f) == 4 and f[2] in 'tT':
            symbols[f[3]] = int(f[0], 16)
            end = max(end, int(f[0], 16) + int(f[1], 16))
    # the linker's section padding differs between toolchains
    data = binary.read_bytes()[:end - address]
    return [w[0] for w in struct.iter_unpack('<I', data)], symbols


def build_fps(tool, defs, tmp):
    cflags = ['-Os', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic',
              '-G0', '-ffreestanding', '-fno-builtin', '-fno-unwind-tables',
              '-fno-asynchronous-unwind-tables', '-fno-strict-aliasing', '-Wall', '-Wextra', '-Werror']
    objs = []
    for stem, suffix in (('fps', '.S'), ('fps', '.c')):
        obj = str(Path(tmp) / (stem + suffix + '.o'))
        u = 'u' if suffix == '.c' else ''
        tool('gcc', *cflags, *[f'-D{k}=0x{a:08x}{u}' for k, a in sorted(defs.items())],
             '-c', ROOT / (stem + suffix), '-o', obj)
        objs.append(obj)
    ld = Path(tmp) / 'fps.ld'
    ld.write_text(FPS_LD)
    elf = str(Path(tmp) / 'fps.elf')
    binary = Path(tmp) / 'fps.bin'
    tool('ld', '-T', str(ld), '-e', 'br_entry_sync', *objs, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '-S', '--defined-only', elf, capture_output=True, text=True).stdout
    symbols, end = {}, FPS_CODE
    for row in syms.splitlines():
        f = row.split()
        if len(f) >= 3 and f[-2] in 'tT':
            symbols[f[-1]] = int(f[0], 16)
            if len(f) == 4:
                end = max(end, int(f[0], 16) + int(f[1], 16))
    data = binary.read_bytes()
    data = data[:max(end - FPS_CODE, len(data.rstrip(b'\0')) + 3 & ~3)]
    return [w[0] for w in struct.iter_unpack('<I', data)], symbols


def gfx_globals(word_at, v, draw2):
    """What Graphics Enhancements reads from each place in the game's
    code (gfx.c's BR_GFX_*), found from the words that name it"""
    def s16(x):
        return x - 0x10000 if x & 0x8000 else x

    def pair(pc):
        hi, lo = word_at(pc), word_at(pc + 4)
        assert hi >> 26 == 0x0f, hex(pc)
        return ((hi & 0xffff) << 16) + s16(lo & 0xffff) & 0xffffffff

    def target(pc):
        w = word_at(pc)
        assert w >> 26 == 3, hex(pc)
        return 0x80000000 | (w & 0x03ffffff) << 2

    g = v['gfx']
    dr = g['drawer']
    assert target(draw2 + 0x150) == dr
    assert word_at(g['drawer_end'] - 8) == 0x03e00008
    cull, frustum = target(dr + 0x58), target(dr + 0x94)
    found = {'vec_ptr': pair(dr + 0x60), 'xyz': pair(dr + 0xac),
             'cursor': pair(dr + GFX_CURSOR[0]), 'ot_ptr': pair(dr + 0xf0),
             'block_table': pair(dr + 0x8), 'block_base': pair(dr + 0x44),
             'view_rot': pair(dr + 0xdc), 'struct_a': pair(dr + 0x138),
             'word_a': pair(dr + 0x198), 'word_b': pair(dr + 0x1a8),
             'yaw': pair(cull + 0x2c), 'cam_x': pair(cull + 0xc), 'cam_z': pair(cull + 0x34),
             'struct_b': pair(frustum + 0x4),
             'zmin': pair(draw2 + 0x4c), 'zmax': pair(draw2 + 0x68),
             'cell_z': pair(draw2 + 0xbc), 'grid_w': pair(draw2 + 0xf4),
             'cell_lists': pair(draw2 + 0x104), 'lists': pair(draw2 + 0x158)}
    assert pair(dr + GFX_CURSOR[1]) == found['cursor']
    turn = v['fps']['BR_TURN_MODEL']
    assert pair(turn) == g['ot_ptr'] and pair(turn + 0x28) == g['cursor']
    assert word_at(turn + 0x10) == 0x00809821  # s3 = model
    assert word_at(turn + 0x17c) == 0x34420002  # reached face loop
    assert word_at(turn + 0x48) == 0x24550400  # s5 = ot + 256 words
    assert word_at(turn + TURN_DEPTH + 4) == 0x00021043
    assert word_at(turn + TURN_DEPTH + 8) == 0xafa20034
    assert word_at(turn + TURN_DEPTH + 16) == 0x2c42166f
    pick = v['fps']['BR_CAR_PICK']
    assert pair(pick + 0x44) == g['cursor'] + 0x34
    assert pair(pick + 0x7c) == g['ot_ptr'] + 0x10
    light = target(turn + 0x15c)
    first = v['defs']['BR_OT_FIRST']
    assert pair(turn + 0x168) == first - 0x20
    assert pair(target(light + 0xa4) + 0xc8) == first - 0x4c
    for name, address in found.items():
        assert g[name] == address, (name, hex(g[name]), hex(address))
    for off, word in ((GFX_QUAD, 0x96020003), (GFX_QUAD + 0x14, 0x96020005),
                      (GFX_QUAD + 0x28, 0x96020007), (GFX_QUAD + 0xac, 0x96020009),
                      (GFX_KEEP_QUAD, 0x00406021), (GFX_NEXT_QUAD, 0x26520028)):
        assert word_at(dr + off) == word, hex(dr + off)
    for off, shift in GFX_DEPTH:
        assert word_at(dr + off) == 0x00021003 | shift << 6, hex(dr + off)
        assert word_at(dr + off + 4) == 0xafa20358, hex(dr + off + 4)
        assert word_at(dr + off + 12) == 0x2c42166f, hex(dr + off + 12)
    for kind, pc, x, y, bound, past, ra in g['models']:
        words = gfx_model_words(kind, x, y, bound)
        start = pc - 8
        for k, w in enumerate(words):
            if w is not None:
                assert word_at(start + 4 * k) == w, (hex(start + 4 * k), hex(word_at(start + 4 * k)))
        if kind == 'A':
            assert word_at(pc + 12) == 0x10400000 | ((past - pc - 16) >> 2 & 0xffff), hex(pc)
        else:
            assert past == pc + 16, hex(pc)
        if ra:
            # the routine's sw ra, ra(sp), after its only change of $sp
            at = pc
            while word_at(at) >> 16 != 0x27bd:
                at -= 4
            assert word_at(at) & 0x8000, hex(at)
            assert any(word_at(a) == 0xafbf0000 | ra for a in range(at, pc, 4)), hex(pc)
    # the site: the jal of the routine after the track's drawing
    assert word_at(g['site'] - 8) == jal(draw2)
    assert word_at(g['site']) == jal(g['next'])


REGS = ('zero', 'at', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3', 't4', 't5',
        't6', 't7', 's0', 's1', 's2', 's3', 's4', 's5', 's6', 's7', 't8', 't9', 'k0', 'k1',
        'gp', 'sp', 'fp', 'ra')


def gfx_model_words(kind, x, y, bound):
    """A model's distance test as the game has it: the test behind the
    camera, the branch past the model, then the depth less the radius
    against 24,000 (slti v0, v0, 24000). Kind A: addu v0, x, y; slti v0,
    v0, bound; bnez v0, past; subu v0, x, y; slti; beqz v0, past. Kind B
    (the scenery's object test, which returns 0 or 1): addu v1, x, y;
    slti v1, v1, bound; bnez v1, past (its return); move v0, zero; subu
    v0, x, y; slti."""
    X, Y = REGS.index(x), REGS.index(y)
    if kind == 'A':
        return [0x00000021 | X << 21 | Y << 16 | 2 << 11, 0x28420000 | bound,
                None, 0x00000023 | X << 21 | Y << 16 | 2 << 11, 0x28425dc0]
    return [0x00000021 | X << 21 | Y << 16 | 3 << 11, 0x28630000 | bound,
            None, 0x00001021, 0x00000023 | X << 21 | Y << 16 | 2 << 11, 0x28425dc0]


def gfx_model_stubs(v):
    """gfx.S's stubs for the models' distance tests (gfx_models.h): the
    bnez of the test behind becomes a jal of one, its delay slot's word
    runs as before. Behind: on to where the bnez led, as it would have.
    In front, the depth less the radius is halved for the game's test of
    it against 24,000, so the models are drawn to 48,000.

    Kind A (a model's drawer) halves $v0, which the delay slot has made
    it. A model the game would not draw, and now does, is drawn in a
    free section: the routine's saved $ra (at ra($sp)) is pointed at
    br_gfx_model_back_<n>, which closes it and goes on to the routine's
    caller. Kind B (the scenery's test, which returns 0 or 1 and draws
    nothing) returns before the subu with x moved to y plus half of
    x - y (x is not read after it); the drawer it leads to is kind A."""
    rows = []
    for n, (kind, pc, x, y, bound, past, ra) in enumerate(v['gfx']['models']):
        slot = f'br_gfx_model_ra + {4 * n}'
        rows += [f'\t.globl br_gfx_model_{n}', f'br_gfx_model_{n}:']
        if pc == v['defs']['BR_CAR_PREVIEW'] + 0x1b0:
            assert kind == 'A' and (x, y, ra) == ('v1', 'a1', 108)
            rows += ['\tBR_WHEEL_ORDER']
        rows += [f'\taddu\t$at, ${x}, ${y}', f'\tslti\t$at, $at, {bound}',
                 '\tbnez\t$at, 1f']
        if kind == 'A':
            rows += ['\tslti\t$at, $v0, 24000', '\tbnez\t$at, 2f', '\tsra\t$v0, $v0, 1',
                     '\tslti\t$at, $v0, 24000', '\tbeqz\t$at, 2f', '\tnop',
                     # once in a call: a routine that draws more than one
                     # model is in its section already
                     f'\tlw\t$at, {ra}($sp)',
                     f'\tlui\t$v0, %hi(br_gfx_model_back_{n})',
                     f'\taddiu\t$v0, $v0, %lo(br_gfx_model_back_{n})',
                     '\tbeq\t$at, $v0, 3f', '\tnop',
                     f'\tsw\t$v0, {ra}($sp)',
                     f'\tlui\t$v0, %hi({slot})',
                     f'\tsw\t$at, %lo({slot})($v0)',
                     '\tlui\t$at, 0x1f80', '\tsw\t$at, 0x2068($at)',
                     f'3:\tsubu\t$v0, ${x}, ${y}', '\tsra\t$v0, $v0, 1',
                     '2:\tjr\t$ra', '\tnop']
        else:
            rows += [f'\tsubu\t$at, ${x}, ${y}', '\tsra\t$at, $at, 1', '\tjr\t$ra',
                     f'\taddu\t${x}, ${y}, $at']
        rows += [f'1:\tj\t0x{past:08x}', '\tnop']
        if kind == 'A':
            rows += [f'br_gfx_model_back_{n}:', '\tlui\t$at, 0x1f80',
                     '\tsw\t$zero, 0x2068($at)', f'\tlui\t$at, %hi({slot})',
                     f'\tlw\t$at, %lo({slot})($at)', '\tnop', '\tjr\t$at', '\tnop']
    return rows


def build_gfx(tool, tmp, v, draw2, watch):
    """gfx.S and gfx.c for one version: the code, and the site's write"""
    g = v['gfx']
    dr = g['drawer']
    defs = {'BR_GFX_DRAWER': dr, 'BR_GFX_DRAWER_END': g['drawer_end'],
            'BR_GFX_TURN': v['fps']['BR_TURN_MODEL'],
            'BR_GFX_PICK': v['fps']['BR_CAR_PICK'],
            'BR_GFX_OBJECTS': v['fps']['BR_OBJECTS'],
            'BR_GFX_COURSE': v['fps']['BR_VIEW_MODE'],
            'BR_GFX_CURSOR': g['cursor'],
            'BR_GFX_SITE': g['site'], 'BR_GFX_NEXT': g['next'],
            'BR_GFX_WS': WS_STATE, 'BR_GFX_CARS': v['fps']['BR_CARS'],
            'BR_GFX_VIEW_CAR': v['fps']['BR_VIEW_CAR'],
            'BR_GFX_QUAD': GFX_QUAD, 'BR_GFX_KEEP_QUAD': GFX_COPY + GFX_KEEP_QUAD,
            'BR_GFX_NEXT_QUAD': GFX_COPY + GFX_NEXT_QUAD,
            'BR_GFX_NEAR': GFX_NEAR, 'BR_GFX_BUCKETS': GFX_BUCKETS,
            'BR_GFX_OVERLAP': GFX_OVERLAP,
            'BR_GFX_FAR_N': GFX_FAR_N, 'BR_GFX_FAR': GFX_FAR,
            'BR_GFX_COPY': GFX_COPY, 'BR_GFX_RING': GFX_RING,
            'BR_GFX_RING_BYTES': GFX_RING_BYTES, 'BR_GFX_BLOCK_MOST': GFX_BLOCK_MOST,
            'BR_GFX_WATCH_N': len(watch), 'BR_GFX_REACH': GFX_REACH,
            'BR_GFX_COVER': GFX_COVER, 'BR_GFX_SKIP': GFX_SKIP, 'BR_GFX_OT_FIRST': v['defs']['BR_OT_FIRST'],
            # the block's place and what 0x8001808c makes of it: the
            # drawer's copy at xyz, the rotated place at xyz + 56
            'BR_GFX_XYZ': g['xyz'] - 8, 'BR_GFX_XYZ_WORDS': 20}
    for name in ('vec_ptr', 'ot_ptr', 'block_table', 'block_base', 'view_rot',
                 'struct_a', 'struct_b', 'word_a', 'word_b', 'yaw', 'cam_x', 'cam_z',
                 'zmin', 'zmax', 'cell_z', 'grid_w', 'cell_lists', 'lists'):
        defs['BR_GFX_' + name.upper()] = g[name]
    sites = Path(tmp) / 'gfx_sites.h'
    rows = ['static const u16 br_gfx_cursor_at[2] = {%s};'
            % ', '.join(str(off // 4) for off in GFX_CURSOR),
            'static const u16 br_gfx_depth_at[6] = {%s};'
            % ', '.join(str(off // 4) for off, _ in GFX_DEPTH),
            'static const u16 br_gfx_depth_shift[6] = {%s};'
            % ', '.join(str(shift) for _, shift in GFX_DEPTH),
            'static const u16 br_gfx_test_at[6] = {%s};'
            % ', '.join(str((off + 12) // 4) for off, _ in GFX_DEPTH),
            'static const u16 br_gfx_watch_at[%d] = {%s};'
            % (len(watch), ', '.join(str((pc - dr) // 4) for pc in watch))]
    sites.write_text('\n'.join(rows) + '\n')
    (Path(tmp) / 'gfx_models.h').write_text('\n'.join(gfx_model_stubs(v)) + '\n')
    cflags = ['-Os', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic',
              '-G0', '-ffreestanding', '-fno-builtin', '-fno-unwind-tables',
              '-fno-asynchronous-unwind-tables', '-fno-strict-aliasing', '-Wall', '-Wextra',
              '-Werror', '-I', str(tmp)]
    objs = []
    for suffix in ('.S', '.c'):
        obj = str(Path(tmp) / ('gfx' + suffix + '.o'))
        u = 'u' if suffix == '.c' else ''
        tool('gcc', *cflags, *[f'-D{k}=0x{a:08x}{u}' for k, a in sorted(defs.items())],
             '-c', ROOT / ('gfx' + suffix), '-o', obj)
        objs.append(obj)
    ld = Path(tmp) / 'gfx.ld'
    ld.write_text(GFX_LD)
    elf = str(Path(tmp) / 'gfx.elf')
    binary = Path(tmp) / 'gfx.bin'
    tool('ld', '-T', str(ld), '-e', 'br_gfx_entry_race', *objs, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '-S', '--defined-only', elf, capture_output=True, text=True).stdout
    symbols, end = {}, GFX_CODE
    for row in syms.splitlines():
        f = row.split()
        if len(f) >= 3 and f[-2] in 'tT':
            symbols[f[-1]] = int(f[0], 16)
            if len(f) == 4:
                end = max(end, int(f[0], 16) + int(f[1], 16))
    assert symbols['br_gfx_entry_race'] == GFX_CODE
    assert symbols['br_gfx_entry_fps'] == GFX_CODE + 8
    data = binary.read_bytes()
    data = data[:max(end - GFX_CODE, len(data.rstrip(b'\0')) + 3 & ~3)]
    words = [w[0] for w in struct.iter_unpack('<I', data)]
    rows = [(g['site'], jal(GFX_CODE), jal(g['next']))]
    # A blade beyond 32767 can saturate IR3 while its SZ is still valid.
    # Test SZ instead. Keep the game's bucket on the normal pass.
    turn = v['fps']['BR_TURN_MODEL']
    rows += [(turn + TURN_FLAG, 0x3c030004, 0x3c030040),
             (turn + TURN_DEPTH, jal(symbols['br_gfx_turn_depth']), 0x00000000)]
    for n, (kind, pc, _, _, _, past, _) in enumerate(g['models']):
        bnez = 0x14000000 | (2 if kind == 'A' else 3) << 21 | ((past - pc - 4) >> 2 & 0xffff)
        rows.append((pc, jal(symbols[f'br_gfx_model_{n}']), bnez))
    return words, rows


def build_wait(tool, tmp, branch):
    """The race's wait for the scanline counter, in Code Optimizations."""
    obj = str(Path(tmp) / 'wait.o')
    elf = str(Path(tmp) / 'wait.elf')
    binary = Path(tmp) / 'wait.bin'
    tool('gcc', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic',
         f'-DBR_WAIT_BRANCH=0x{branch:08x}', '-c', ROOT / 'wait.S', '-o', obj)
    tool('ld', '-Ttext', hex(WAIT_CODE), '-e', 'br_wait', obj, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '-S', elf, capture_output=True, text=True).stdout
    size = next(int(row.split()[1], 16) for row in syms.splitlines() if row.endswith(' br_wait'))
    assert WAIT_CODE + size <= 0x8082a000
    return [w[0] for w in struct.iter_unpack('<I', binary.read_bytes()[:size])]


def build_geometry(tool, tmp):
    """geometry.S, the same for every version."""
    obj = str(Path(tmp) / 'geometry.o')
    elf = str(Path(tmp) / 'geometry.elf')
    binary = Path(tmp) / 'geometry.bin'
    tool('gcc', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic', '-G0',
         f'-DBR_GEOMETRY_PARAM=0x{GEOMETRY_PARAM:08x}', '-c', ROOT / 'geometry.S', '-o', obj)
    tool('ld', '-Ttext', hex(GEOMETRY_CODE), '-e', 'br_geometry_whole_triangle', obj, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '--defined-only', elf, capture_output=True, text=True).stdout
    symbols = {f[2]: int(f[0], 16) for f in (row.split() for row in syms.splitlines())
               if len(f) == 3 and f[1] in 'tT'}
    data = binary.read_bytes()
    words = [w[0] for w in struct.iter_unpack('<I', data[:len(data) & ~3])]
    # the linker's section padding differs between toolchains
    while words and words[-1] == 0:
        words.pop()
    return words, symbols


def build_fastio(tool, tmp, v):
    """fastio.S for one version: its code, and the words written."""
    obj = str(Path(tmp) / 'fastio.o')
    elf = str(Path(tmp) / 'fastio.elf')
    binary = Path(tmp) / 'fastio.bin'
    read = v['fastio_read']
    # the stream reader's fill begins 0x64 into it with lui s1; lw s1,
    # the buffer's size, and its loop ends 0x140 in
    fill = v['fastio_stream'] + 0x64
    size = v['fastio_left'] + 0x1a0
    w0 = 0x3c110000 | ((size + 0x8000) >> 16)
    w1 = 0x8e310000 | (size & 0xffff)
    tool('gcc', '-march=r3000', '-mabi=32', '-msoft-float', '-mno-abicalls', '-fno-pic', '-G0',
         f'-DBR_FASTIO_REQUEST=0x{FASTIO_REQUEST:08x}',
         f'-DBR_FASTIO_SPU_REQUEST=0x{FASTIO_SPU_REQUEST:08x}',
         f'-DBR_FASTIO_FREE_ON=0x{FASTIO_FREE_ON:08x}',
         f'-DBR_FASTIO_XOR=0x{v["fastio_xor"]:08x}',
         f'-DBR_FASTIO_TRACK=0x{v["fastio_track"]:08x}',
         f'-DBR_FASTIO_SPU_WRITE=0x{v["fastio_spu_write"]:08x}',
         f'-DBR_FASTIO_SPU_MODE=0x{v["fastio_spu_mode"]:08x}',
         f'-DBR_FASTIO_SPU_ADDR=0x{v["fastio_spu_addr"]:08x}',
         f'-DBR_FASTIO_SPU_ON=0x{v["fastio_spu"] + 0x18:08x}',
         f'-DBR_FASTIO_BACK=0x{read + 8:08x}',
         f'-DBR_FASTIO_STREAM_W0=0x{w0:08x}', f'-DBR_FASTIO_STREAM_W1=0x{w1:08x}',
         f'-DBR_FASTIO_STREAM_BACK=0x{fill + 8:08x}',
         f'-DBR_FASTIO_STREAM_ON=0x{v["fastio_stream"] + 0x140:08x}',
         f'-DBR_FASTIO_LEFT=0x{v["fastio_left"]:08x}',
         f'-DBR_FASTIO_LBA=0x{v["fastio_lba"]:08x}',
         f'-DBR_FASTIO_PLACE=0x{v["fastio_place"]:08x}',
         f'-DBR_FASTIO_CD_CONTROL=0x{v["fastio_cd_control"]:08x}',
         f'-DBR_FASTIO_CD_CONTROL_B=0x{v["fastio_cd_control"] + 0x284:08x}',
         '-c', ROOT / 'fastio.S', '-o', obj)
    tool('ld', '-Ttext', hex(FASTIO_CODE), '-e', 'br_fastio_read', obj, '-o', elf)
    tool('objcopy', '-O', 'binary', '-j', '.text', elf, binary)
    syms = tool('nm', '--defined-only', elf, capture_output=True, text=True).stdout
    symbols = {f[2]: int(f[0], 16) for f in (row.split() for row in syms.splitlines())
               if len(f) == 3 and f[1] in 'tT'}
    data = binary.read_bytes()
    words = [w[0] for w in struct.iter_unpack('<I', data[:len(data) & ~3])]
    while words and words[-1] == 0:
        words.pop()
    # addiu sp, sp, -40; sw s0, 24(sp): a jump to the code and a nop
    rows = [(read, jump(symbols['br_fastio_read']), 0x27bdffd8),
            (read + 4, 0, 0xafb00018),
            (fill, jump(symbols['br_fastio_stream']), w0),
            (fill + 4, 0, w1),
            # the copy out of the buffer, 0x4c before the read routine:
            # move v0, a2; beqz v0, its end
            (read - 0x4c, jump(symbols['br_fastio_copy']), 0x00c01021),
            (read - 0x48, 0, 0x10400008),
            # the loading screen comes up from 0xfe of darkness, 16 a
            # vertical blank, before the load begins (ori v0, zero,
            # 0xfe): the code says from where
            (v['fastio_fade'], jal(symbols['br_fastio_fade']), 0x340200fe),
            # the music's pause: jal CdControlB
            (v['fastio_pause'], jal(symbols['br_fastio_pause']),
             jal(v['fastio_cd_control'] + 0x284)),
            # the sounds to the SPU: jal SpuWrite, then the wait for the
            # transfer (jal SpuIsTransferCompleted; move a0, zero; beqz
            # v0, back to it; nop), past which the code goes
            (v['fastio_spu'], jal(symbols['br_fastio_spu']),
             jal(v['fastio_spu_write'])),
            # the texture pages' unscrambling: jal it
            (v['fastio_xor_call'], jal(symbols['br_fastio_xor']),
             jal(v['fastio_xor']))]
    # the track's setting up: jal it, a call a course
    rows += [(site, jal(symbols['br_fastio_track']), jal(v['fastio_track']))
             for site in v['fastio_track_calls']]
    return words, rows


def array(name, words):
    lines = [f'static const uint32_t {name}[] = {{']
    for i in range(0, len(words), 6):
        lines.append('   ' + ', '.join(f'0x{w:08x}u' for w in words[i:i+6]) + ',')
    return lines + ['};', '']


def writes(name, rows):
    return ([f'static const patch_manager_write_t {name}[] = {{']
            + [f'   {{0x{a:08x}u, 0x{n:08x}u, 0x{o:08x}u}},' for a, n, o in rows]
            + ['};', ''])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--exe', action='append', default=[], metavar='VERSION=PATH',
                        help='check the hooks against an original executable (us, eu, jp)')
    parser.add_argument('--cross', default='mipsel-linux-gnu-',
                        help='tool prefix (default: %(default)s)')
    args = parser.parse_args()

    def tool(name, *parameters, **options):
        return subprocess.run([args.cross + name, *parameters], check=True, **options)

    exes = {}
    for spec in args.exe:
        version, path = spec.split('=', 1)
        exe = Path(path).read_bytes()
        assert exe[:8] == b'PS-X EXE', path
        exes[version] = exe

    def word_at(version, pc):
        exe = exes[version]
        resident, = struct.unpack_from('<I', exe, 0x18)
        return struct.unpack_from('<I', exe, 2048 + pc - resident)[0]

    def check(version, pc, word):
        if version in exes:
            found = word_at(version, pc)
            assert found == word, (version, hex(pc), hex(found), hex(word))

    lines = ['/* Generated by generate.py from ../rr/rr_ws.c, save_overwrite.c, fastio.S, geometry.S, wait.S, fps.S, fps.c, gfx.S and gfx.c. */', '',
             f'#define BURNING_ROAD_WS_STATE 0x{WS_STATE:08x}u',
             f'#define BURNING_ROAD_WS_STATE_WORDS {WS_STATE_WORDS}u',
             f'#define BURNING_ROAD_WS_CODE 0x{WS_CODE:08x}u',
             f'#define BURNING_ROAD_WS_OLD_CODE 0x{WIDESCREEN_CODE:08x}u',
             f'#define BURNING_ROAD_FPS_CODE 0x{FPS_CODE:08x}u',
             f'#define BURNING_ROAD_FPS_STATE 0x{FPS_STATE:08x}u', '']
    with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
        gwords, gsyms = build_geometry(tool, tmp)
    lines += [f'#define BURNING_ROAD_FASTIO_REQUEST 0x{FASTIO_REQUEST:08x}u',
              f'#define BURNING_ROAD_FASTIO_CODE 0x{FASTIO_CODE:08x}u', '']
    lines += [f'#define BURNING_ROAD_GFX_STATE 0x{GFX_STATE:08x}u',
              f'#define BURNING_ROAD_GFX_STATE_WORDS {GFX_STATE_WORDS}u',
              f'#define BURNING_ROAD_GFX_CODE 0x{GFX_CODE:08x}u', '']
    lines += [f'#define BURNING_ROAD_GEOMETRY_PARAM 0x{GEOMETRY_PARAM:08x}u',
              f'#define BURNING_ROAD_GEOMETRY_CODE 0x{GEOMETRY_CODE:08x}u', '']
    lines += array('burning_road_geometry_code', gwords)
    lines += [f'#define BURNING_ROAD_WAIT_PARAM 0x{WAIT_PARAM:08x}u',
              f'#define BURNING_ROAD_WAIT_CODE 0x{WAIT_CODE:08x}u', '']
    for version, v in VERSIONS.items():
        prefix = f'burning_road_{version}'
        # ready: the SetGeomOffset call (a JAL) the executable is loaded with
        if version in exes:
            assert word_at(version, v['ready']) >> 26 == 3, (version, 'ready')
        lines.append(f'/* {v["serial"]} */')
        lines.append(f'#define BURNING_ROAD_{version.upper()}_READY 0x{v["ready"]:08x}u')
        lines.append('')
        loop_pc, loop_words = v['vsync_loop']
        for k, word in enumerate(loop_words):
            check(version, loop_pc + 4 * k, word)
        lines.append(f'#define BURNING_ROAD_{version.upper()}_LOOP_VSYNC 0x{loop_pc:08x}u')
        lines.append('')
        lines += array(prefix + '_loop_vsync', list(loop_words))
        fd = dict(v['fps'])
        branch = fd['BR_SYNC_SITE'] + 0x48
        # GetRCnt's argument, test against 507, branch back and delay slot.
        for k, word in enumerate((0x34840001, 0x284201fb, 0x1440fffc, 0x3c04f200)):
            check(version, branch - 8 + 4 * k, word)
        with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
            lines += array(prefix + '_wait_code', build_wait(tool, tmp, branch))
        lines += writes(prefix + '_wait_writes', [(branch, jump(WAIT_CODE), 0x1440fffc)])
        # the tick's buffer index, draw and display environments and table,
        # at $gp offsets that differ between the versions
        for name, off in zip(('BR_BUFFER', 'BR_DRAWENV_AT', 'BR_DISPENV_AT', 'BR_OT_AT'),
                             v['fps_gp_offsets']):
            fd[name] = fd['BR_GP'] + off
        fd.update({'BR_SYNC_RET': fd['BR_SYNC_SITE'] + 8, 'BR_TICK_LINES': FPS_TICK_LINES,
                   'BR_CAR_MODEL': v['defs']['BR_CAR_PREVIEW'], 'BR_CAR_SIZE': 0x114,
                   'BR_SUBMIT_SITE': v['race'][2],
                   'BR_RACE_BEGIN': v['defs']['BR_RACE_BEGIN'],
                   'BR_DRAW_OT': v['defs']['BR_DRAW_OT'],
                   'BR_QUALIFY_TEXT': v['defs']['BR_QUALIFY_TEXT'],
                   # Graphics Enhancements' site, its jal when the patch is
                   # in, and its entry for the pictures between ticks
                   'BR_GFX_SITE': v['gfx']['site'], 'BR_GFX_JAL': jal(GFX_CODE),
                   'BR_GFX_COVER': GFX_COVER, 'BR_GFX_SKIP': GFX_SKIP,
                   'BR_GFX_FPS': GFX_CODE + 8})
        check(version, fd['BR_SYNC_SITE'], jal(fd['BR_DRAWSYNC']))
        check(version, fd['BR_COUNT_SITE'], jal(fd['BR_COUNT_DIGIT']))
        time_sites = (fd.pop('BR_TIME_SITE_TENS'), fd.pop('BR_TIME_SITE_ONES'))
        for site in time_sites:
            check(version, site, jal(fd['BR_HUD_DIGIT']))
        with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
            fwords, fsyms = build_fps(tool, fd, tmp)
        lines += array(prefix + '_fps_code', fwords)
        lines += writes(prefix + '_fps_writes',
                        [(fd['BR_SYNC_SITE'], jal(fsyms['br_entry_sync']), jal(fd['BR_DRAWSYNC'])),
                         (fd['BR_COUNT_SITE'], jal(fsyms['br_entry_count']),
                          jal(fd['BR_COUNT_DIGIT'])),
                         (time_sites[0], jal(fsyms['br_entry_time_tens']),
                          jal(fd['BR_HUD_DIGIT'])),
                         (time_sites[1], jal(fsyms['br_entry_time_ones']),
                          jal(fd['BR_HUD_DIGIT']))])
        with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
            fastio_words, fastio = build_fastio(tool, tmp, v)
        for pc, _, old in fastio:
            check(version, pc, old)
        # past the wait for the transfer after SpuWrite: a call and a
        # beqz v0 back to it
        if version in exes:
            assert (word_at(version, v['fastio_spu'] + 8) >> 26 == 3
                    and word_at(version, v['fastio_spu'] + 0x10) >> 16 == 0x1040), (version, 'spu wait')
        lines += array(prefix + '_fastio_code', fastio_words)
        lines += writes(prefix + '_fastio_writes', fastio)
        geometry = geometry_rows(v, gsyms)
        for pc, _, old in geometry:
            check(version, pc, old)
        lines += writes(prefix + '_geometry_writes', geometry)
        road = []
        for pc in v['road']:
            check(version, pc, ROAD_OLD)
            road.append((pc, ROAD_NEW, ROAD_OLD))
        lines += writes(prefix + '_road_writes', road)
        gfx = v['gfx']
        if version in exes:
            gfx_globals(lambda pc: word_at(version, pc), v, v['fps']['BR_TICK_DRAW2'])
        # the drawer's words the other patches write: the copy is made again
        # when one of them changes
        watch = sorted(pc for pc, _, _ in geometry + road
                       if gfx['drawer'] <= pc < gfx['drawer_end'])
        with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
            gfx_words, gfx_rows = build_gfx(tool, tmp, v, v['fps']['BR_TICK_DRAW2'], watch)
        for pc, _, old in gfx_rows:
            check(version, pc, old)
        lines += array(prefix + '_gfx_code', gfx_words)
        lines += writes(prefix + '_gfx_writes', gfx_rows)
        with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
            ws_words, ws_rows = build_ws(tool, tmp, v)
        for pc, _, old in ws_rows:
            check(version, pc, old)
        gone = widescreen_gone(v)
        for pc, _, old in gone:
            check(version, pc, old)
        lines += array(f'{prefix}_widescreen_code', ws_words)
        lines += writes(f'{prefix}_widescreen_writes', ws_rows)
        lines += writes(f'{prefix}_widescreen_gone', gone)
        for stem, address, entry, hooks in (
                ('save_overwrite', SAVE_OVERWRITE_CODE, 'write_save_block', card_hooks(v)),):
            with TemporaryDirectory(prefix='burning-road-mips-') as tmp:
                words, symbols = build(tool, stem, address, entry, v['defs'], tmp)
            rows = []
            for pc, name, original in hooks:
                check(version, pc, jal(original))
                rows.append((pc, jal(symbols[name]), jal(original)))
            lines += array(f'{prefix}_{stem}_code', words)
            lines += writes(f'{prefix}_{stem}_writes', rows)
    (ROOT / 'burning_road.h').write_text('\n'.join(lines), encoding='ascii', newline='\n')


if __name__ == '__main__':
    main()
