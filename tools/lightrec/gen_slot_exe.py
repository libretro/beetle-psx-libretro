#!/usr/bin/env python3
"""A load, or a move from the GTE, in the delay slot of a branch, and every
pair of opcodes after it: one that reads the register, loads to it again,
merges with it, writes it, stores it or leaves it alone. The pair is where
the branch falls through to or where it leads, back or forth, in the block
or out of it, and the opcode after the pair reads the register.

Each of them goes into a sum, which is to be the same on any CPU."""
import struct
import sys

BASE = 0x80010000
PASSES = 24
REG, SEEN, SUM, COUNT, PASS, DATA, RESULT = 8, 9, 16, 10, 17, 18, 19
VALUE = [0x80040000 + 0x10 * k for k in range(8)]   # what is loaded: addresses

code = []
def i(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def r(rs, rt, rd, fn, sa=0): return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn
def li(rt, v): code.extend([i(15, 0, rt, v >> 16), i(13, rt, rt, v)])
def lw(rt, rs, imm): return i(35, rs, rt, imm)
def sw(rt, rs, imm): return i(43, rs, rt, imm)
ADDIU, BNE = 9, 5

READ = r(SEEN, REG, SEEN, 0x21)
AFTER = [
    0,
    READ,
    lw(REG, DATA, 8),               # again
    lw(REG, REG, 4),                # from where it points
    i(34, DATA, REG, 14),           # lwl
    i(38, DATA, REG, 17),           # lwr
    i(ADDIU, 0, REG, 0x120),        # written
    i(ADDIU, REG, REG, 4),          # both
    sw(REG, DATA, 0x40),
    0x48000000 | (REG << 16) | (1 << 11),       # mfc2
]
SLOT = [
    lw(REG, DATA, 4),
    i(34, DATA, REG, 6),
    0x48000000 | (REG << 16) | (3 << 11),
]

def valid(slot, pair):
    """A word merged from two is no address to load from"""
    if slot == SLOT[1] or AFTER[4] in pair or AFTER[5] in pair:
        return [AFTER[2] if c == AFTER[3] else c for c in pair]
    return pair

def fragment(slot, pair, other, back, inside):
    """pair: where the branch falls through to; other: where it leads"""
    if back:    # (that is gone through before)
        other = valid(slot, other + pair)[:2]
    pair, other = valid(slot, pair), valid(slot, other)
    li(REG, VALUE[5])
    tail = [READ, sw(REG, DATA, 0x44)]
    if back:
        code.append(i(ADDIU, 0, COUNT, 3))
        code.extend([0] if inside else [i(4, 0, 0, 1), 0])
        top = len(code)
        code.extend(other + tail)
        code.append(i(ADDIU, COUNT, COUNT, -1))
        code.append(i(BNE, COUNT, 0, top - len(code) - 1))
        code.append(slot)
        code.extend(pair + tail)
    else:
        # taken every second pass
        code.append(i(12, PASS, COUNT, 1))
        # (too far to be in the same block: a jump ends that)
        skip = pair + tail + ([] if inside else [(2 << 26), 0])
        code.append(i(BNE, COUNT, 0, len(skip) + 1))
        code.append(slot)
        at = len(code)
        code.extend(skip)
        if not inside:
            code[at + len(skip) - 2] |= ((BASE + 4 * len(code)) >> 2) & 0x3ffffff
        code.extend(other + tail)
    # the sum, a turn to the left at a time
    code.extend([r(0, SUM, 11, 0, 1), r(0, SUM, SUM, 2, 31), r(SUM, 11, SUM, 0x25),
                 r(SUM, SEEN, SUM, 0x21), lw(11, DATA, 0x40), 0,
                 r(SUM, 11, SUM, 0x26)])

li(DATA, 0x80040100)
li(RESULT, 0x800F0000)
code.extend([0x40086000, 0])        # the GTE on
li(9, 0x40000000)
code.extend([r(8, 9, 8, 0x25), 0x40886000, 0, 0])
for k, v in enumerate(VALUE):       # [v + 4] is an address too
    li(8, v)
    li(9, VALUE[(3 * k + 1) % 8])
    code.extend([sw(9, 8, 4), sw(8, DATA, 4 * k)])
li(8, VALUE[2]); code.append(0x48800000 | (8 << 16) | (1 << 11))
li(8, VALUE[6]); code.append(0x48800000 | (8 << 16) | (3 << 11))
code.extend([i(ADDIU, 0, SUM, 0), i(ADDIU, 0, SEEN, 0), i(ADDIU, 0, PASS, PASSES)])

top = len(code)
n = 0
for back in (1, 0):
    for inside in (1, 0):
        for a in range(len(AFTER)):
            for b in range(len(AFTER)):
                slot = SLOT[n % 5 if n % 5 < 3 else 0]
                mix = [AFTER[(a * 7 + b * 3 + n) % len(AFTER)], AFTER[(a + b) % 4]]
                fragment(slot, [AFTER[a], AFTER[b]], mix, back, inside)
                fragment(slot, mix, [AFTER[a], AFTER[b]], back, inside)
                n += 1
code.append(i(ADDIU, PASS, PASS, -1))
code.append(i(4, PASS, 0, 3))
code.append(0)
code.append((2 << 26) | (((BASE + 4 * top) >> 2) & 0x3ffffff))
code.append(0)
code.append(sw(SUM, RESULT, 0))
code.append(i(ADDIU, 0, COUNT, 0))
loop = len(code)
code.extend([i(ADDIU, COUNT, COUNT, 1), sw(COUNT, RESULT, 4),
             (2 << 26) | (((BASE + 4 * loop) >> 2) & 0x3ffffff), 0])

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * (-len(text) % 0x800)
assert len(text) < 0x30000
hdr = bytearray(0x800)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0x801ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
