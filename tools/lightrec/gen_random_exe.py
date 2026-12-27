#!/usr/bin/env python3
"""Random programs: arithmetic, loads and stores, branches with and without a
link, and branches in the delay slots of branches. Every program starts from
registers of its own and ends at the same place; all its registers and HI, LO
go into one sum, which the loop makes anew in every pass. The console has one
right answer, so every CPU mode must give the same sum.

What they load and store is in RAM, in any segment and mirror, or in the
scratchpad, at an address the code makes or one it has loaded. Some also store
over code, in branches' delay slots too: a word of their own or of a program
before them, or part of it, as it is there already, so that the instruction
cache does not matter.

The GTE's registers are set in every pass and are all in its sum. Between, the
programs move words to and from them, load and store them, over code as well,
and run its commands.

Between them routines are changed and called, uncached for the same reason.

For a disc that has patches (tools/lightrec/gen_patch_disc.py) half of the
programs run from patch memory, some have their data there, and some run in a
free section, of which one that keeps the console's RAM is among them: what
they leave there goes into the sum before it is put back. A routine changed in
one is as before after it.

usage: gen_random_exe.py out.exe [seed] [programs] [patched]

Left out, as Lightrec does not have them: opcodes that read a register in the
delay slot of the load that writes it, and exceptions in delay slots."""
import random
import struct
import sys

BASE = 0x80010000
DATA = 0x800f1000           # what programs load and store: 256 bytes
SCRATCH = 0x1f800000        # or here
REGS = 0x800f1200           # where a program leaves its registers
RESULT = 0x800f0000
PATCH = 0x80800000          # patch memory: its data, and here its programs
PATCH_CODE = PATCH + 0x10000
FREE_PORT = 0x1f802068
LENGTH = 48
SEED = int(sys.argv[2]) if len(sys.argv) > 2 else 1
COUNT = int(sys.argv[3]) if len(sys.argv) > 3 else 1200
PATCHED = len(sys.argv) > 4
SUM = PATCH + 0x800 if PATCHED else RESULT + 32         # while it is made
rnd = random.Random(SEED)

# $22: near a word of code, $23: the word, $24: where a program ends, with room
# for the branches behind it, $25: its memory, $26 and $27: the test's own
OWN = (22, 23, 24, 25, 26, 27)
USED = [n for n in range(1, 32) if n not in OWN]
segments = ((BASE, []), (PATCH_CODE, []))
base, code = segments[0]

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def here():
    return base + 4 * len(code)

def any_reg():
    n = rnd.randrange(32)
    return 0 if n in OWN else n

def number():
    return rnd.choice((0, 1, 2, 0xffffffff, 0x80000000, 0x7fffffff, 0xffff,
                       0x10000, rnd.getrandbits(32), rnd.getrandbits(32),
                       rnd.getrandbits(8), 0xffffffff - rnd.getrandbits(8)))

def arithmetic():
    rs, rt, rd, imm = any_reg(), any_reg(), any_reg(), rnd.getrandbits(16)
    if rnd.randrange(8) == 0:
        imm = 0
    kind = rnd.randrange(30)
    if kind < 8:
        op = 9 + rnd.randrange(7)                       # ADDIU to LUI
        return i(op, 0 if op == 15 else rs, rt, imm)
    if kind < 11:
        return r((0, 2, 3)[kind - 8], 0, rt, rd, rnd.randrange(32))
    if kind < 14:
        return r((4, 6, 7)[kind - 11], rs, rt, rd)
    if kind < 18:
        return r((16, 18)[kind & 1], 0, 0, rd)          # MFHI, MFLO
    if kind < 20:
        return r((17, 19)[kind & 1], rs, 0, 0)          # MTHI, MTLO
    if kind < 24:
        return r(kind + 4, rs, rt, 0)                   # MULT to DIVU
    return r((33, 35, 36, 37, 38, 39, 42, 43)[rnd.randrange(8)], rs, rt, rd)

def memory():
    op = rnd.choice((32, 33, 34, 35, 36, 37, 38, 40, 41, 42, 43, 46))
    offset = rnd.randrange(256)
    if op in (33, 37, 41):
        offset &= ~1
    if op in (35, 43):
        offset &= ~3
    return i(op, 25, any_reg(), offset)

# RTPS to NCCT
COMMANDS = (0x01, 0x06, 0x0c, 0x10, 0x11, 0x12, 0x13, 0x14, 0x16, 0x1b, 0x1c,
            0x1e, 0x20, 0x28, 0x29, 0x2a, 0x2d, 0x2e, 0x30, 0x3d, 0x3e, 0x3f)
LZCS = 30                               # the word of code, too: reads as written

def cop2(op, rt, rd):                   # MFC2, CFC2, MTC2, CTC2: 0, 2, 4, 6
    return 18 << 26 | op << 21 | rt << 16 | rd << 11

def gte():
    kind, reg = rnd.randrange(16), rnd.randrange(32)
    offset = rnd.randrange(64) * 4
    if kind < 5:                        # its bits for shift, matrix, vectors
        return [0x4a000000 | rnd.getrandbits(20) & 0xfe400
                | rnd.choice(COMMANDS)]
    if kind < 8:
        return [cop2(rnd.choice((0, 0, 2)), any_reg(), reg), 0]
    if kind < 11:
        op = rnd.choice((4, 4, 6))
        return [cop2(op, any_reg(), 0 if op == 4 and reg == LZCS else reg)]
    if kind < 13:                                       # LWC2
        return [i(50, 25, 0 if reg == LZCS else reg, offset)]
    if kind < 15:
        return [i(58, 25, reg, offset)]                 # SWC2
    return [i(58, 22, LZCS, near)]

def store():                            # to memory, or over the word of code
    if rnd.randrange(8) == 0:
        return i(58, 25, rnd.randrange(32), rnd.randrange(64) * 4)
    if rnd.randrange(2):
        return i(rnd.choice((40, 41, 43, 43)), 25, any_reg(),
                 rnd.randrange(64) * 4)
    if rnd.randrange(8) == 0:
        return i(58, 22, LZCS, near)
    op = rnd.choice((40, 41, 43, 43, 43, 42, 46))       # SWL with its top byte
    return i(op, 22, 23, near + (3 if op == 42 else 0))

def branch():
    ahead, kind = 1 + rnd.randrange(4), rnd.randrange(16)
    if kind == 0:                                       # JR or JALR to the end
        return r(8, 24, 0, 0) if rnd.randrange(2) else r(9, 24, 0, any_reg())
    if kind < 3:                                        # J or JAL
        return (1 + kind) << 26 | ((here() >> 2) + 1 + ahead) & 0x3ffffff
    if kind < 9:
        return i(4 + rnd.randrange(2), any_reg(), any_reg(), ahead)
    if kind < 12:
        return i(6 + rnd.randrange(2), any_reg(), 0, ahead)
    return i(1, any_reg(), rnd.choice((0, 1, 16, 17)), ahead)

def program(kind):                      # 4 to 6 are of all of it, 6 of the GTE most
    end = here() + 4 * (LENGTH + 12)
    while here() < end - 48:
        if kind >= 2 and rnd.randrange(4) == 0:
            code.append(branch())
            if kind >= 4 and rnd.randrange(2):
                code.append(store())
            elif kind != 3:
                code.append(arithmetic())
        elif kind >= 4 and rnd.randrange(8) == 0:
            code.append(store())
        elif kind == 6 and rnd.randrange(3) or kind > 3 and not rnd.randrange(8):
            code.extend(gte())
        elif kind in (1, 4, 5, 6) and rnd.randrange(2):
            word = memory()
            code.append(word)
            if word >> 26 < 40:
                code.append(0)
        else:
            code.append(arithmetic())
    while here() < end:                                 # as far as they go
        code.append(0)

# registers to memory, then into the sum: $27 is where to go on
code.extend(li(8, 0x40000000))                          # the GTE on
code.append(0x40886000)                                 # MTC0 $t0, SR
code.extend((0, 0))
start = len(code)
code.extend((0, 0))
collect = here()
code.extend(li(26, REGS))
code.extend(i(43, 26, n, 4 * n) for n in range(32) if n not in OWN)
code.extend((r(16, 0, 0, 8), i(43, 26, 8, 4 * 24), r(18, 0, 0, 8),
             i(43, 26, 8, 4 * 25), i(43, 26, 0, 4 * 26), i(43, 26, 0, 4 * 27)))
code.extend(li(9, SUM))
code.extend((i(35, 9, 10, 0), i(9, 26, 11, 128)))
code.extend((i(35, 26, 8, 0), i(9, 26, 26, 4), r(0, 0, 10, 12, 5),
             r(2, 0, 10, 10, 27), r(37, 10, 12, 10), i(5, 26, 11, -6),
             r(33, 10, 8, 10)))
code.extend((r(8, 27, 0, 0), i(43, 9, 10, 0)))

def add_memory(area):                   # the 256 bytes there, into the sum
    code.extend(li(13, SUM))
    code.extend((i(35, 13, 10, 0), 0))
    code.extend(li(9, area))
    code.extend(li(11, area + 256))
    code.extend((i(35, 9, 8, 0), i(9, 9, 9, 4), r(0, 0, 10, 12, 5),
                 r(2, 0, 10, 10, 27), r(37, 10, 12, 10), i(5, 9, 11, -6),
                 r(33, 10, 8, 10)))
    code.append(i(43, 13, 10, 0))

def jump(address):
    code.extend((2 << 26 | (address >> 2) & 0x3ffffff, 0))

def section(mode):
    code.extend(li(8, FREE_PORT))
    code.extend((i(13, 0, 9, mode), i(43, 8, 9, 0)))

def address_of(reg, value):             # made, or loaded
    if rnd.randrange(2):
        return li(reg, value)
    return li(8, value) + li(9, RESULT) + [i(43, 9, 8, 48), i(35, 9, reg, 48), 0]

def call(cell):                         # what the routine gives, into the sum
    code.extend(li(8, cell | 0x20000000))
    code.extend((r(9, 8, 0, 31), 0))
    code.extend(li(13, SUM))
    code.extend((i(35, 13, 10, 0), 0, r(0, 0, 10, 12, 5), r(33, 10, 12, 10),
                 r(33, 10, 2, 10), i(43, 13, 10, 0)))

def change(cell):                       # what it gives
    value, near = rnd.getrandbits(15), 4 * rnd.randrange(-64, 64)
    code.extend(address_of(22, (cell + 4 - near)
                           | rnd.choice((0, 0, 0x20000000))))
    op = rnd.choice((40, 41, 43, 43, 58))
    code.extend(li(23, i(9, 0, 2, value)))
    store = i(op, 22, 23, near)
    if op == 58:
        code.append(cop2(4, 23, LZCS))
        store = i(op, 22, LZCS, near)
    kind = rnd.randrange(4)
    if kind == 0:                       # in a delay slot, taken or not
        code.extend((i(4, 0, 0, 1), store))
    elif kind == 1:
        code.extend((i(5, 23, 0, 2), store, i(9, 23, 23, 1), 0))
    elif kind == 2:
        code.extend((i(4, 23, 0, 2), store, i(9, 23, 23, 1), 0))
    else:
        code.append(store)

def changes():
    cell = rnd.choice(CELLS)
    change(cell)
    call(cell)
    free = PATCHED and rnd.randrange(3)
    if free:
        section(free)
    change(cell)
    call(cell)
    if free:
        section(0)
        call(cell)

CELLS = []
for where, words in segments[:1 + PATCHED]:
    for n in range(8):
        CELLS.append(where + 4 * len(words))
        words.extend((r(8, 31, 0, 0), i(9, 0, 2, 0)))

AREAS = [DATA, SCRATCH] + ([PATCH] if PATCHED else [])
BASES = [DATA, DATA, DATA & 0x1fffffff, DATA | 0x20000000, None, SCRATCH,
         SCRATCH | 0x80000000]
if PATCHED:
    BASES += [PATCH, PATCH, PATCH & 0x1fffffff, PATCH | 0x20000000]

code[start] = 2 << 26 | (here() >> 2) & 0x3ffffff
if PATCHED:                                             # its programs there
    code.extend(li(9, PATCH_CODE | 0x20000000))
    copy = len(code)
    code.extend((0,) * 4)
    code.extend((i(35, 8, 10, 0), i(9, 8, 8, 4), i(43, 9, 10, 0),
                 i(5, 8, 11, -4), i(9, 9, 9, 4)))
loop = here()
code.extend(li(9, SUM))                                 # a new sum
code.append(i(43, 9, 0, 0))
for area in AREAS:                                      # and new memory
    code.extend(li(9, DATA))
    code.extend(li(8, area))
    code.extend(i(43, 8, 9, 4 * n) for n in range(64))
for reg in range(64):                                   # the GTE's registers
    code.extend(li(8, number()))
    code.append(cop2(4 + 2 * (reg >> 5), 8, reg & 31))
for n in range(COUNT):
    if rnd.randrange(8) == 0:
        changes()
    free = rnd.choice((0, 0, 0, 0, 1, 2, 2, 2)) if PATCHED else 0
    if free:
        section(free)
    data = rnd.choice(BASES)
    if data is None:
        data = DATA + 0x200000 * rnd.randrange(4)
    # one of the words that follow, or one before them
    where, words = rnd.choice(segments)
    near = 4 * rnd.randrange(-64, 64)
    word = here() + 4 * rnd.randrange(12, 100)
    if words and rnd.randrange(2):
        word = where + 4 * rnd.randrange(max(0, len(words) - 400), len(words))
    word |= rnd.choice((0, 0, 0x20000000))
    known = []
    for reg, value in ((25, data), (22, word - near)):
        if rnd.randrange(2):
            known += li(reg, value)
        else:
            code.extend(li(8, value) + li(9, RESULT))
            code.extend((i(43, 9, 8, 48), i(35, 9, reg, 48)))
    code.extend(li(8, number()))
    code.append(r(17, 8, 0, 0))
    code.extend(li(8, number()))
    code.append(r(19, 8, 0, 0))
    for reg in USED:
        code.extend(li(reg, number()))
    code.extend(known)
    code.extend(li(24, here() + 4 * (5 + LENGTH)))
    code.extend((i(35, 22, 23, near), 0, cop2(4, 23, LZCS)))
    program(n % 7)
    code.extend(li(27, here() + 16))
    jump(collect)
    if free:
        add_memory(data & 0x1fffffff | 0x80000000 if data & 0x800000
                   else SCRATCH if data & 0x10000000 else DATA)
        section(0)
    following = segments[rnd.randrange(2) if PATCHED and n < COUNT - 1 else 0]
    if following[1] is not code:
        jump(following[0] + 4 * len(following[1]))
        base, code = following
for area in AREAS:                                      # its memory, too
    add_memory(area)
code.extend(li(9, DATA))
for reg in range(64):
    code.extend((cop2(2 * (reg >> 5), 8, reg & 31), 0, i(43, 9, 8, 4 * reg)))
add_memory(DATA)
code.extend(li(13, RESULT))
code.extend((i(43, 13, 10, 0), i(35, 13, 8, 4), 0, i(9, 8, 8, 1),
             i(43, 13, 8, 4)))
jump(loop)
if PATCHED:
    code[copy:copy + 4] = (li(8, here())
                           + li(11, here() + 4 * len(segments[1][1])))
    code.extend(segments[1][1])

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
assert BASE + len(text) <= RESULT, "too many programs"
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
