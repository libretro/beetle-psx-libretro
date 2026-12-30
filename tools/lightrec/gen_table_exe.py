#!/usr/bin/env python3
"""Ordering tables cleared by DMA and lists of mostly empty packets sent by it,
some of which draw and have the next wait, of random lengths and at random places, mirrors of RAM and addresses that are
not a word's among them. How long each takes, where the channel is part of the
way and what is in RAM after go into a sum.

Result words follow lightrec_host's convention.

usage: gen_table_exe.py out.exe"""
import struct
import sys

BASE = 0x80010000
PASSES = 260
code = []
labels = {}
fixups = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def branch(op, rs, rt, name, slot=0):
    fixups.append((len(code), op, rs, rt, name))
    code.extend((0, slot))

def label(name=None):
    name = name or "L%d" % len(labels)
    labels[name] = len(code)
    return name

def rnd():                              # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 9)))    # $9: its better bits

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

def clock():                            # timer 0: the processor's cycles
    code.extend((i(37, 20, 9, 0x100), 0))
    add(9)

def run(channel, control):              # start it, look twice, wait for it
    code.extend((i(41, 20, 0, 0x100),))
    code.extend(li(9, control))
    code.append(i(43, 20, 9, channel + 8))
    for _ in range(2):
        rnd()
        code.append(i(12, 9, 9, 0x1ff))
        turn = label()
        branch(5, 9, 0, turn, i(9, 9, 9, -1))
        code.extend((i(35, 20, 9, channel), 0))
        add(9)
        code.extend((i(35, 20, 9, channel + 8), 0))
        add(9)
    wait = label()
    code.extend((i(35, 20, 9, channel + 8), 0, i(15, 0, 10, 0x0100),
                 r(36, 9, 10, 9)))
    branch(5, 9, 0, wait)
    clock()
    code.extend((i(35, 20, 9, channel), 0))
    add(9)

code.extend((0x40806000, 0))            # MTC0 $zero, SR
code.extend(li(20, 0x1f801000))
code.extend(li(24, 0x800f0000))
code.extend(li(16, 0x1234567))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))         # DPCR
code.extend(li(9, 0x04000002))
code.append(i(43, 20, 9, 0x814))        # the GPU's DMA: to it
for word in (0xe3000000, 0xe4000000 | 511 << 10 | 1023):
    code.extend(li(9, word))
    code.append(i(43, 20, 9, 0x810))    # the drawing area: all of VRAM
code.append(i(9, 0, 17, PASSES))

label("loop")
# a table of 1 to 1024 entries, its last in 0x80100000 to 0x8010ffff, at any
# of the mirrors, now and then the bits below a word's in the address
rnd()
code.extend((i(12, 9, 21, 0x3ff), i(9, 21, 21, 1)))     # $21: entries
rnd()
code.extend((i(12, 9, 22, 0x7ffc), i(15, 0, 10, 0x0010), r(37, 22, 10, 22),
             i(13, 22, 22, 0x8000)))                    # $22: its last
rnd()
code.extend((i(12, 9, 11, 3), r(0, 0, 11, 11, 21), i(12, 9, 12, 0x700)))
branch(5, 12, 0, "aligned", r(37, 22, 11, 11))
code.extend((r(2, 0, 9, 12, 12), i(12, 12, 12, 3), r(37, 11, 12, 11)))
label("aligned")
code.extend((i(43, 20, 11, 0xe0), i(43, 20, 21, 0xe4)))
run(0xe0, 0x11000002)
# what it wrote, and the words around it
code.extend((r(0, 0, 21, 10, 2), r(35, 22, 10, 11), i(15, 0, 10, 0x8000),
             r(33, 11, 10, 11), i(9, 21, 12, 3)))
turn = label()
code.extend((i(35, 11, 9, 0), i(9, 11, 11, 4)))
add(9)
branch(5, 12, 0, turn, i(9, 12, 12, -1))
# packets of one to four words that do nothing into some of its entries, each
# hung in before what the entry led to
rnd()
code.extend((i(12, 9, 23, 0xf), i(15, 0, 25, 0x8012)))  # $23 of them, at $25
label("packet")
branch(4, 23, 0, "packed", i(9, 23, 23, -1))
rnd()
code.extend((r(27, 9, 21, 0), 0x5010, r(0, 0, 10, 10, 2)))
code.extend((r(35, 22, 10, 11), i(15, 0, 10, 0x8000), r(33, 11, 10, 11),
             i(35, 11, 13, 0), i(12, 9, 12, 3), i(9, 12, 12, 1),
             r(0, 0, 12, 14, 24), r(37, 13, 14, 13), i(43, 25, 13, 0)))
code.extend((r(0, 0, 25, 13, 8), r(2, 0, 13, 13, 8), i(43, 11, 13, 0),
             i(43, 25, 0, 4), i(43, 25, 0, 8), i(43, 25, 0, 12),
             i(43, 25, 0, 16)))
# one of three words is a rectangle, up to 511 by 127, that takes its time
code.append(i(9, 0, 10, 3))
branch(5, 12, 10, "nothing")
rnd()
code.extend((i(15, 0, 10, 0x6000), i(43, 25, 10, 4), i(15, 0, 10, 0x007f),
             i(13, 10, 10, 0x01ff), r(36, 9, 10, 10), i(43, 25, 10, 12)))
label("nothing")
branch(4, 0, 0, "packet", i(9, 25, 25, 20))
label("packed")
code.append(i(43, 20, 22, 0xa0))
run(0xa0, 0x01000401)

code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
branch(4, 17, 0, "end")
fixups.append((len(code), 2, 0, 0, "loop"))
code.extend((0, 0))
label("end")
branch(4, 0, 0, "end")

for pc, op, rs, rt, name in fixups:
    if op == 2:
        code[pc] = 2 << 26 | (BASE + 4 * labels[name]) >> 2 & 0x3ffffff
    else:
        code[pc] = i(op, rs, rt, labels[name] - pc - 1)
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
