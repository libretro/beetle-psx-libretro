#!/usr/bin/env python3
"""Jumps to where there is no memory, which end in an exception there: at
addresses that differ only in their high bits from those of code that is
compiled already, by a register and by a jump whose target is known. The code
at the low ones counts how often it runs, which is as often as it is called.
Then every instruction that is none, each an exception too.

Result words follow lightrec_host's convention.

usage: gen_elsewhere_exe.py out.exe"""
import struct
import sys

BASE = 0x80010000
PASSES = 60
ILLEGAL = ([op << 26 | 0x123456 for op in
            (*range(0x14, 0x20), 0x27, 0x2c, 0x2d, 0x2f, 0x34, 0x35, 0x36,
             0x37, 0x3c, 0x3d, 0x3e, 0x3f)]
           + [0x00850000 | fn for fn in
              (0x01, 0x05, 0x0a, 0x0b, 0x0e, 0x0f, 0x14, 0x15, 0x16, 0x17,
               0x1c, 0x1d, 0x1e, 0x1f, 0x28, 0x29, *range(0x2c, 0x40))]
           # coprocessors that are not there, and what the first has not
           + [op << 26 | 0x01090000 for op in
              (0x11, 0x13, 0x30, 0x31, 0x33, 0x38, 0x39, 0x3b)]
           + [0x42000001, 0x42000002, 0x40080800, 0x40880800, 0x40480000])
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

# the handler: what it was goes into $22, where into $23, and on after the call
handler = [0x401a6800, 0, r(33, 26, 0, 22), 0x401a7000, 0, r(33, 26, 0, 23),
           r(8, 31, 0, 0), 0x42000010]

here = 4                                # the code that is called, compiled soon
code.extend((0, 0, 0, 0))               # (the first goes past them)
code.extend((i(9, 19, 19, 1), r(8, 31, 0, 0), i(9, 21, 21, 3)))
stubs = {}
for opcode in ILLEGAL:
    stubs[opcode] = len(code)
    code.extend((opcode, r(8, 31, 0, 0), 0))
code[0] = 2 << 26 | ((BASE + 4 * len(code)) >> 2) & 0x3ffffff
code.extend((0x40806000, 0))
code.extend(li(24, 0x800f0000) + li(25, 0x80000000))
for n, word in enumerate(handler):
    code.extend(li(9, word) + [i(43, 25, 9, 0x80 + 4 * n)])
code.append(i(9, 0, 17, PASSES))
loop = len(code)
AT = BASE + 4 * here & 0x7fffff
for high in (0x00800000, 0x80800000, 0xa0a00000, 0x81000000, 0x9f000000,
             0xbf000000, 0x1f000000, 0x1f400000, 0x40000000, 0xc0000000):
    for _ in range(2):                  # what is there: it runs
        code.extend(li(9, BASE + 4 * here) + [r(9, 9, 0, 31), 0])
    # (the BIOS's own start is at this offset too)
    code.extend(li(9, high | (0 if high >> 24 & 0x1f == 0x1f else AT)))
    code.extend((r(9, 9, 0, 31), i(9, 0, 22, 0)))
    add(22)
    add(23)
    add(19)
    add(21)
for high in (0x00800000, 0x01000000, 0x0f000000):
    code.extend((3 << 26 | (high | AT) >> 2, i(9, 0, 22, 0)))
    add(22)
    add(23)
    add(19)
for opcode in ILLEGAL:                  # and what is no instruction
    code.extend(li(9, BASE + 4 * stubs[opcode]))
    code.extend((r(9, 9, 0, 31), i(9, 0, 22, 0)))
    add(22)
    add(23)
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
