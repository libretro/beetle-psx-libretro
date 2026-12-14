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
WIDESCREEN_CODE = 0x80824020
SAVE_OVERWRITE_CODE = 0x80825020
ROAD_OLD = 0x8FA40358            # lw a0, 0x358(sp)
ROAD_NEW = 0x3404166E            # li a0, 0x166e

# The menus' draw-OT callers, then the hooks shared by every version.
MENU_SUBMITS = 7

VERSIONS = {
    'us': {
        'serial': 'SLUS-00324',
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
        'card': (0x8004419c, 0x800441d8),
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
        'card': (0x80043f94, 0x80043fd0),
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
        # Its save routine already skips the create-and-reopen when the
        # save exists; only the failed write leaves a descriptor open.
        'card': (None, 0x80045784),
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


def jal(address):
    return 0x0c000000 | ((address >> 2) & 0x03ffffff)


def widescreen_hooks(v):
    d = v['defs']
    race = v['race']
    hooks = [(pc, 'car_preview_draw', d['BR_CAR_PREVIEW']) for pc in v['car_preview']]
    hooks += [(pc, 'race_leader_piece', d['BR_LEADER_PIECE']) for pc in v['leader']]
    hooks += [(race[0], 'race_begin', d['BR_RACE_BEGIN']),
              (race[1], 'qualify_text', d['BR_QUALIFY_TEXT']),
              (race[2], 'race_submit', d['BR_DRAW_OT']),
              (race[3], 'race_exit', d['BR_RACE_EXIT']),
              (race[4], 'race_pause', d['BR_RACE_PAUSE'])]
    hooks += [(v['pause'][0], 'pause_panel', d['BR_DRAW_PRIM']),
              (v['pause'][1], 'pause_panel', d['BR_DRAW_PRIM']),
              (v['pause'][2], 'pause_text', d['BR_DRAW_PRIM'])]
    hooks += [(pc, 'menu_submit', d['BR_DRAW_OT']) for pc in v['menus']]
    assert len(v['menus']) == MENU_SUBMITS
    return hooks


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

    lines = ['/* Generated by generate.py from widescreen.c and save_overwrite.c. */', '']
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
        road = []
        for pc in v['road']:
            check(version, pc, ROAD_OLD)
            road.append((pc, ROAD_NEW, ROAD_OLD))
        lines += writes(prefix + '_road_writes', road)
        for stem, address, entry, hooks in (
                ('widescreen', WIDESCREEN_CODE, 'race_begin', widescreen_hooks(v)),
                ('save_overwrite', SAVE_OVERWRITE_CODE, 'write_save_block', card_hooks(v))):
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
