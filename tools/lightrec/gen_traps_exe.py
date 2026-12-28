#!/usr/bin/env python3
"""Exceptions that are a jump's: one to an address between two words, and one
of the instruction in a delay slot, whose address is the branch's, with what
CAUSE has of it. The handler adds up what it is told of each and registers
that the program sets and nothing but the handler reads. An MTC0 and one of a
coprocessor that is switched on, in delay slots, make none.

Result words follow lightrec_host's convention.

usage: gen_traps_exe.py out.exe"""
import struct
import sys

BASE = 0x80010000
PASSES = 40
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def add(reg):                           # $18: the sum
    return [r(0, 0, 18, 27, 5), r(2, 0, 18, 18, 27), r(37, 18, 27, 18),
            r(33, 18, reg, 18)]

def here(ahead=0):
    return BASE + 4 * (len(code) + ahead)

# the handler: BadVaddr of an address error alone, which others leave as it
# was; CAUSE, EPC, $31, $2 and $3; on at $30
handler = [0x401a6800, 0, i(12, 26, 26, 0x7c), i(9, 26, 26, -0x10),
           i(5, 26, 0, 7), 0, 0x401a4000, 0, *add(26)]
for source in ((0x401a6800, 0, *add(26)), (0x401a7000, 0, *add(26)),
               add(31), add(2), add(3), (r(8, 30, 0, 0), 0x42000010)):
    handler.extend(source)

code.extend((0x40806000, 0))
code.extend(li(24, 0x800f0000) + li(25, 0x80000000))
for n, word in enumerate(handler):
    code.extend(li(9, word) + [i(43, 25, 9, 0x80 + 4 * n)])
code.append(i(9, 0, 17, PASSES))
loop = len(code)

def trap(body, regs):
    """body(at): the instructions, given their address. What comes after them
    is not run. $30, $2 and $3 are set anew right after: the compiler must
    still have them for the handler."""
    for reg, value in regs.items():
        code.extend(li(reg, value))
    code.extend((i(9, 0, 2, len(code)), i(9, 17, 3, 5)))
    at = len(code)
    code.extend((0, 0))
    code.extend(body(here()))
    code.extend((i(9, 0, 2, 1), i(9, 0, 3, 2), i(9, 0, 30, 3),
                 i(9, 18, 18, 0x111)))
    code[at:at + 2] = li(30, here())
    code.extend(add(31))

for offset in (1, 2, 3, 5):
    trap(lambda at: [r(8, 12, 0, 0), i(9, 0, 3, 9)], {12: BASE + offset})
    trap(lambda at: [r(9, 12, 0, 31), i(9, 0, 3, 9)], {12: BASE + offset})
    trap(lambda at: li(12, BASE + 0x40 + offset) + [r(8, 12, 0, 0), 0], {})

SLOTS = (0x64123456, 0x0000000c, 0x0000000d, 0x0085003f, 0x44000000,
         0xc1890000, 0x4c000000, 0xec000000)
BRANCHES = [lambda at, op=op, rs=rs, rt=rt: i(op, rs, rt, 2)
            for op, rs, rt in
            ((4, 0, 0), (4, 13, 14), (5, 13, 14), (5, 0, 0), (5, 13, 13),
             (6, 13, 0), (6, 14, 0), (7, 13, 0), (7, 14, 0),
             (1, 13, 0), (1, 14, 0), (1, 13, 1), (1, 14, 1),
             (1, 13, 0x10), (1, 14, 0x10), (1, 13, 0x11), (1, 14, 0x11))]
BRANCHES += [lambda at: 2 << 26 | (at + 12 & 0xfffffff) >> 2,
             lambda at: 3 << 26 | (at + 12 & 0xfffffff) >> 2,
             lambda at: r(8, 14, 0, 0), lambda at: r(9, 14, 0, 31),
             lambda at: r(9, 14, 0, 2)]
for slot in SLOTS:
    for branch in BRANCHES:
        trap(lambda at: [branch(at), slot, i(9, 0, 3, 1)],
             {13: 0xfffffff0, 14: BASE + 0x1000})
for alone in SLOTS:                     # and not in one
    trap(lambda at: [alone], {})
    # between two that the compiler makes one of
    trap(lambda at: [r(0, 0, 13, 2, 16), alone, r(3, 0, 2, 2, 16)],
         {13: 0x12348765})

# none: SR is written, and CU1 makes COP1 one that does nothing
code.extend(li(9, 0x20000000))
for slot in (0x40896000, 0x44000000, 0x40806000):
    code.extend(li(12, here(5)) + [r(9, 12, 0, 31), slot,
                                   i(9, 18, 18, 0x222)] + add(31))

code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
code.extend(li(9, 400000))              # (for the compiler's thread)
code.extend((i(5, 9, 0, -1), i(9, 9, 9, -1)))
code.extend((i(4, 17, 0, 3), 0,
             2 << 26 | ((BASE + 4 * loop) >> 2) & 0x3ffffff, 0))
code.extend((i(4, 0, 0, -1), 0))

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
