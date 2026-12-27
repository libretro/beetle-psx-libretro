#!/usr/bin/env python3
"""Textured triangles through the GTE, for the software renderer's perspective-
correct spans. Each pass projects three random points (RTPT), stores what comes
out in a packet, as games do, so that PGXP has the depths, and has the GPU draw
it by DMA with random texture coordinates, colours, texture mode, blending,
dithering and mask bits; some draw into the texture they read. At the end the
screen is read back and summed.

With "sprites" after the output's name each pass draws a textured sprite
instead: of every size, over the clip rectangle's edges, flipped, from odd
texels, through texture windows, wider than a texture, into its own texture.
The time that each takes the GPU goes into the sum too.

Result words follow lightrec_host's convention."""
import struct
import sys

BASE = 0x80010000
SPRITES = len(sys.argv) > 2 and sys.argv[2] == "sprites"
PASSES = 1500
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

def label():
    name = "L%d" % len(labels)
    labels[name] = len(code)
    return name

def lw(rt, base, off):
    code.extend((i(35, base, rt, off), 0))

def sw(rt, base, off):
    code.append(i(43, base, rt, off))

def next_random():                      # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 9)))    # $9: its better bits

def field(rt, bits, shift, base):       # rt = (random & bits) + base << shift
    next_random()
    code.extend((i(12, 9, rt, bits), i(9, rt, rt, base), r(0, 0, rt, rt, shift)))

def gpu_ready(bit):
    wait = label()
    lw(14, 20, 0x814)
    code.extend(li(15, bit))
    code.append(r(36, 14, 15, 14))
    branch(4, 14, 0, wait)

def gp0(value, first=True):             # a command, or a word of one
    if first:
        gpu_ready(1 << 26)
    code.extend(li(8, value))
    sw(8, 20, 0x810)

code.extend(li(8, 0x40000000))
code.extend((0x40886000, 0, 0, 0))                       # the GTE on
code.extend(li(20, 0x1f801000))
code.extend(li(21, 0x80040000))                          # the packet
code.extend(li(24, 0x800f0000))
code.extend(li(16, 0x1234567))
code.extend(li(8, 0x0fffffff))
sw(8, 20, 0xf0)                                          # DPCR
sw(0, 20, 0x814)                                         # GP1: reset
for reg, value in ((0, 0x1000), (1, 0), (2, 0x1000), (3, 0), (4, 0x1000),
                   (5, 0), (6, 0), (7, 0), (24, 160 << 16), (25, 120 << 16),
                   (26, 320), (27, 0), (28, 0)):
    code.extend(li(8, value))
    code.append(0x48c80000 | reg << 11)
gp0(0xe3000000)
gp0(0xe4000000 | 255 << 10 | 639)
gp0(0xe5000000)
# the texture page and the palettes (0..511, 256..511) at random
gp0(0xa0000000)
gp0(256 << 16, False)
gp0(256 << 16 | 512, False)
code.extend(li(10, 512 * 256 // 2 - 1))
fill = label()
next_random()
code.extend((r(0, 0, 16, 9, 7), r(38, 9, 16, 9)))
sw(9, 20, 0x810)
branch(5, 10, 0, fill, i(9, 10, 10, -1))
gp0(0x01000000)

code.extend((i(9, 0, 18, 0), i(9, 0, 8, 0x200)))
sw(8, 20, 0x124)
code.extend(li(17, PASSES))
labels["loop"] = len(code)
if SPRITES:
    code.extend(li(8, 0x0cffffff))
    sw(8, 21, 0)                        # the list: one packet of twelve
    # E1h: the page at (0..., 256), its mode, blending, flips
    field(10, 0x3, 7, 0)
    field(11, 0x63, 0, 0)
    field(12, 0x3, 12, 0)
    code.extend((r(37, 10, 11, 10), r(37, 10, 12, 10), i(13, 10, 10, 0x10),
                 i(15, 0, 9, 0xe100), r(37, 10, 9, 10)))
    sw(10, 21, 4)
    next_random()                       # E2h: a window every fourth time
    code.extend(li(10, 0xe2000000))
    code.append(i(12, 17, 11, 12))
    branch(5, 11, 0, "no window")
    code.extend(li(11, 0x000fffff))
    code.extend((r(36, 16, 11, 11), r(37, 10, 11, 10)))
    labels["no window"] = len(code)
    sw(10, 21, 8)
    field(10, 0x3, 0, 0)                # E6h: the mask bits
    code.extend((i(15, 0, 9, 0xe600), r(37, 10, 9, 10)))
    sw(10, 21, 12)
    field(10, 0x3f, 0, 0)               # E3h: the clip rectangle's corner
    field(11, 0x3f, 10, 0)
    code.extend((r(37, 10, 11, 10), i(15, 0, 9, 0xe300), r(37, 10, 9, 10)))
    sw(10, 21, 16)
    field(12, 0x3, 3, 0)                # GP0(64h..67h, 6Ch.., 74h.., 7Ch..)
    field(11, 0x3, 0, 0x64)
    code.append(r(37, 11, 12, 11))
    next_random()
    code.extend(li(10, 0x00ffffff))
    code.extend((r(36, 16, 10, 10), r(0, 0, 11, 11, 24), r(37, 10, 11, 10)))
    sw(10, 21, 20)
    next_random()                       # x: -100..923, y: -30..225
    code.extend((i(12, 9, 10, 0x3ff), i(9, 10, 10, -100), i(12, 10, 10, 0xffff)))
    field(11, 0xff, 0, -30)
    code.extend((r(0, 0, 11, 11, 16), r(37, 10, 11, 10)))
    sw(10, 21, 24)
    next_random()                       # its coordinates and the palette
    code.append(i(12, 9, 10, 0xffff))
    field(11, 0xff, 22, 0x100)
    code.append(r(37, 10, 11, 10))
    sw(10, 21, 28)
    field(10, 0x1ff, 0, 1)              # its size, or nothing (NOP)
    field(11, 0x3f, 16, 0)
    code.append(r(37, 10, 11, 10))
    branch(4, 12, 0, "sized")
    code.append(i(9, 0, 10, 0))
    labels["sized"] = len(code)
    sw(10, 21, 32)
    for at in (36, 40, 44):
        sw(0, 21, at)
else:
    for n in range(3):
        next_random()                       # x: +-1023, y: +-511
        code.extend((i(12, 9, 10, 0x7ff), i(9, 10, 10, -1023), i(12, 10, 10, 0xffff)))
        next_random()
        code.extend((i(12, 9, 11, 0x3ff), i(9, 11, 11, -511), r(0, 0, 11, 11, 16),
                     r(37, 10, 11, 10), 0x488a0000 | (2 * n) << 11))
        field(10, 0xfff, 0, 0x180)          # z
        code.append(0x488a0000 | (2 * n + 1) << 11)
    code.extend((0, 0, 0x4a280030, 0, 0))   # RTPT
    code.extend(li(8, 0x0cffffff))
    sw(8, 21, 0)                            # the list: one packet of twelve
    # E1h: the page at (0..., 256), its mode, blending, dithering
    field(10, 0x3, 7, 0)
    field(11, 0x3, 5, 0)
    field(12, 0x1, 9, 0)
    field(13, 0x3, 0, 0)
    code.extend((r(37, 10, 11, 10), r(37, 10, 12, 10), r(37, 10, 13, 25),
                 i(13, 25, 25, 0x10), i(15, 0, 9, 0xe100), r(37, 25, 9, 9)))
    sw(9, 21, 4)
    field(10, 0x3, 0, 0)                    # E6h: the mask bits
    code.extend((i(15, 0, 9, 0xe600), r(37, 10, 9, 10)))
    sw(10, 21, 8)
    for n in range(3):                      # GP0(34h..37h)
        next_random()
        code.extend(li(11, 0x00ffffff))
        code.append(r(36, 16, 11, 10))
        if n == 0:
            next_random()
            code.extend((i(12, 9, 11, 3), i(9, 11, 11, 0x34), r(0, 0, 11, 11, 24),
                         r(37, 10, 11, 10)))
        sw(10, 21, 12 + 12 * n)
        code.append(i(58, 21, 12 + n, 16 + 12 * n))          # swc2 SXYn
        next_random()
        code.append(i(12, 9, 10, 0xffff))
        if n == 0:                          # the palette
            field(11, 0xff, 22, 0x100)
            code.append(r(37, 10, 11, 10))
        elif n == 1:                        # the page's word
            code.extend((r(0, 0, 25, 11, 16), r(37, 10, 11, 10)))
        sw(10, 21, 20 + 12 * n)
# a third of them into the texture: E5h, the drawing offset
code.append(i(12, 17, 9, 3))
branch(5, 9, 0, "screen", 0)
code.extend(li(8, 0xe5000000 | 256 << 11))
sw(8, 21, 48)
code.extend(li(9, 0xe4000000 | 511 << 10 | 639))
branch(4, 0, 0, "offset")
labels["screen"] = len(code)
code.extend(li(8, 0xe5000000))
sw(8, 21, 48)
code.extend(li(9, 0xe4000000 | 255 << 10 | 639))
labels["offset"] = len(code)
gpu_ready(1 << 28)
sw(9, 20, 0x810)
sw(8, 20, 0x810)
code.extend(li(8, 0x04000002))
sw(8, 20, 0x814)                        # DMA to GP0
code.extend(li(8, 0x40000))
sw(8, 20, 0xa0)
if SPRITES:
    sw(0, 20, 0x120)                    # timer 2 from 0
sw(0, 20, 0xa4)
code.extend(li(8, 0x01000401))
sw(8, 20, 0xa8)
busy = label()
lw(8, 20, 0xa8)
code.append(r(2, 0, 8, 8, 24))
branch(5, 8, 0, busy)
gpu_ready(1 << 26)
if SPRITES:
    lw(9, 20, 0x120)
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, 9, 18)))
code.append(i(9, 17, 17, -1))
branch(5, 17, 0, "loop")

# back, all of it that was drawn into: 640 x 512
gpu_ready(1 << 28)
sw(0, 20, 0x814)
gp0(0x01000000)
gp0(0xc0000000)
gp0(0, False)
gp0(512 << 16 | 640, False)
code.extend(li(10, 640 * 512 // 2 - 1))
back = label()
gpu_ready(1 << 27)
lw(9, 20, 0x810)
code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
             r(33, 18, 9, 18)))
branch(5, 10, 0, back, i(9, 10, 10, -1))
# and shown, for what an upscale adds: 320 x 240 from the corner
for value in (0x05000000, 0x06c60260, 0x07040010, 0x08000001, 0x03000000):
    code.extend(li(8, value))
    sw(8, 20, 0x814)
sw(18, 24, 0)
code.append(i(9, 0, 9, PASSES))
sw(9, 24, 4)
labels["end"] = len(code)
branch(4, 0, 0, "end")

for pc, op, rs, rt, name in fixups:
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
