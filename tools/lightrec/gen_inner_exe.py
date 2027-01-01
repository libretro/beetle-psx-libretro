#!/usr/bin/env python3
"""A program whose main loop is inside of a block, and never leaves it but
where a run ends: it is gone back to at an entry point of its own. Its loads
and stores are tagged as they first run, and the block has to be compiled
again with the tags though nothing jumps to its start any more.

Each turn counts a word of RAM and one of the scratchpad on, and the word
after the iteration count is set if one is not what it is to be."""
import struct
import sys

BASE = 0x80010000
RESULT = 0x800F

def i(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def r(rs, rt, rd, fn):  return (rs << 21) | (rt << 16) | (rd << 11) | fn
ZERO, T0, T1, T2, T3, S0, S1, S2, S3 = 0, 8, 9, 10, 11, 16, 17, 18, 19
ADDIU, LUI, LW, SW, BNE = 9, 15, 35, 43, 5

code = [
    i(LUI, 0, S1, RESULT),
    i(LUI, 0, S2, 0x1f80),
    i(LUI, 0, S3, 0x8004),
    i(ADDIU, ZERO, S0, 0),
    i(SW, S1, ZERO, 8),
    i(ADDIU, ZERO, T0, 2),
]
# Two turns of a loop: the block is jumped into, not to its start
first = len(code)
code += [i(ADDIU, T0, T0, -1)]
code += [i(BNE, T0, ZERO, first - len(code) - 1), 0]
code += [i(SW, S2, ZERO, 0), i(SW, S3, ZERO, 0)]
loop = len(code)
code += [
    i(LW, S2, T1, 0),
    i(LW, S3, T2, 0),
    i(ADDIU, S0, S0, 1),
    i(ADDIU, T1, T1, 1),
    i(ADDIU, T2, T2, 1),
    i(SW, S2, T1, 0),
    i(SW, S3, T2, 0),
    r(T1, S0, T1, 0x26),            # xor
    r(T2, S0, T2, 0x26),
    r(T1, T2, T1, 0x25),            # or
    i(LW, S1, T3, 8),
    i(SW, S1, S0, 4),
    r(T3, T1, T3, 0x25),
    i(SW, S1, T3, 8),
]
code += [(2 << 26) | (((BASE + 4 * loop) >> 2) & 0x3ffffff), 0]

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * (-len(text) % 0x800)
hdr = bytearray(0x800)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0x801ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
