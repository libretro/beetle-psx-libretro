#!/usr/bin/env python3
"""Blocks that end in a jump to a known address go there without the
dispatcher, and a store looks at the cached-code flags of the 32 words around
it at once. 64 blocks each jump to the next. Every pass stores to some of
them, at random and in every segment: over their code, beside it, whole words,
halves, bytes and unaligned words, in delay slots and out of them. Every
eighth block writes the code of one of the blocks, at times the very next, in
the delay slot of the jump there. A jump that arrives at old code, or a store
that misses the code it changes, alters the sum.

The sum is of a number of passes, not of a time: every processor gives the
same. Result words follow lightrec_host's convention."""
import struct
import sys

BASE = 0xa0010000
CELLS = 0xa0020000
PASSES = 3000
code = []
labels = {}
fixups = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def j(op, target):
    return op << 26 | (target >> 2 & 0x3ffffff)

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def branch(op, rs, rt, name, slot=0):
    fixups.append((len(code), op, rs, rt, name))
    code.extend((0, slot))

def next_random():                      # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 11)))   # $9: its better bits

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

def cell(rt, every=1):                  # rt: a random block, in some segment
    next_random()
    code.extend((i(12, 9, 10, 64 // every - 1),
                 r(0, 0, 10, 10, {1: 6, 8: 9}[every]),
                 r(2, 0, 9, 11, 7), i(12, 11, 11, 3), r(0, 0, 11, 11, 2),
                 r(33, 11, 22, 11), i(35, 11, 11, 0), 0,
                 r(33, 11, 10, rt)))
    next_random()                       # and what to store in $9

def add_op(rt):                         # rt: ADDIU $v0, $v0, random
    code.extend((i(12, 9, 9, 0xffff), i(15, 0, rt, i(9, 2, 2, 0) >> 16),
                 r(37, rt, 9, rt)))

code.extend((0x40806000, 0))            # MTC0 $zero, SR
code.extend(li(23, 0xa00f0000))
code.extend(li(16, 0x1234567))
table = len(code)
code.extend((0, 0, 0, 0))               # $22: segments, $20: passes
labels["loop"] = len(code)
cell(12)
add_op(13)
code.append(i(43, 12, 13, 0))           # over the first instruction
cell(12)
code.append(i(41, 12, 9, 4))            # half of the second
cell(12)
code.append(i(40, 12, 9, 4))            # a byte of it
cell(12)
add_op(13)
branch(4, 0, 0, "slot", i(43, 12, 13, 0))       # in a delay slot
labels["slot"] = len(code)
cell(14)
cell(15)
cell(12)
add_op(13)
code.extend((i(35, 23, 10, 32), 0))     # (none)
branch(5, 10, 0, "end", i(43, 12, 13, 0))       # in one of a branch not taken,
code.extend((i(35, 14, 24, 4), i(35, 15, 25, 8), i(35, 12, 11, 0), 0))
add(24)                                 # with loads after it
add(25)
add(11)
cell(12)
code.append(i(43, 12, 9, 20))           # beside the code
cell(12)
branch(4, 0, 0, "slot2", i(40, 12, 9, 25))
labels["slot2"] = len(code)
cell(12)
code.extend((i(12, 9, 10, 3), r(33, 12, 10, 12), i(42, 12, 9, 31),
             i(46, 12, 9, 28)))         # SWL, SWR
cell(24, 8)
add_op(25)                              # for the blocks' own store
for n in range(2):
    code.extend((i(9, 0, 2, 0), j(3, CELLS), i(9, 0, 3, 0)))
    add(2)
    add(3)
cell(12)
for n in range(16):
    code.extend((i(12, 12, 13, 0xfff), r(37, 13, 21, 13), i(35, 13, 9, 4 * n), 0))
    add(9)
code.extend((i(43, 23, 18, 0), i(9, 20, 20, -1), i(35, 23, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 23, 9, 4)))
branch(5, 20, 0, "loop")
labels["end"] = len(code)
branch(4, 0, 0, "end")
code[table:table + 4] = (li(22, BASE + 4 * len(code)) + [i(9, 0, 20, PASSES)]
                         + [i(15, 0, 21, CELLS >> 16)])
code.extend(CELLS & 0x1fffffff | s for s in (0, 0x80000000, 0xa0000000, 0x80000000))
for pc, op, rs, rt, name in fixups:
    code[pc] = i(op, rs, rt, labels[name] - pc - 1)

code.extend([0] * ((CELLS - BASE) // 4 - len(code)))
for n in range(64):
    block = [i(9, 2, 2, n), i(14, 2, 2, 0x1111), j(2, CELLS + 64 * (n + 1)),
             i(43, 24, 25, 0) if n % 8 == 7 else i(9, 3, 3, 1)]
    if n == 63:
        block[2] = r(8, 31, 0, 0)
    code.extend(block + [0] * 12)

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE & 0x1fffffff | 0x80000000)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
