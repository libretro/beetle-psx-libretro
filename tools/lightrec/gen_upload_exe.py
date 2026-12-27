#!/usr/bin/env python3
"""Pictures that DMA sends to VRAM: rectangles of random sizes at random
places, over VRAM's right and lower edges too, of odd widths, in blocks of
random lengths, with the mask bit set or tested or not. Each is sent with
more words behind it, the first of a rectangle to fill, then a part of VRAM
is read back. That and the time each one took go into a sum.

Between them the MDEC decodes noise, by DMA both ways, for some time, and is
reset wherever it is then: what it left in RAM goes into the sum as well.

Without branches between them, they make one block for the compiler with more
branches in it than it takes in one, and that covers blocks made before it.

Result words follow lightrec_host's convention.

usage: gen_upload_exe.py out.exe [long]"""
import random
import struct
import sys

BASE = 0x80010000
PASSES = 12
COUNT = 160
DATA = 0x80100000
rnd = random.Random(5)
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def gp0(value):
    code.extend(li(9, value) + [i(43, 20, 9, 0x810)])

def until(offset, mask, equal):         # a register's bits set, or not
    code.extend(li(10, mask))
    code.extend((i(35, 20, 9, offset), 0, r(36, 9, 10, 9),
                 i(4 if equal else 5, 9, 0, -4), 0))

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

code.extend((0x40806000, 0))
code.extend(li(20, 0x1f801000))
code.extend(li(24, 0x800f0000))
code.extend((i(43, 20, 0, 0x74), i(41, 20, 0, 0x104)))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))                         # DPCR
for word in (0x00000000, 0x04000002, 0x08000001, 0x03000000):
    code.extend(li(9, word) + [i(43, 20, 9, 0x814)])
for word in (0xe1000400, 0xe3000000, 0xe407ffff, 0xe5000000, 0x02000000, 0,
             0x01ff03f0):
    gp0(word)
# noise to send, some of it like a command that interrupts
code.extend(li(9, DATA) + li(10, DATA + 0x40000) + li(11, 0x2545f491))
code.extend((r(0, 0, 11, 12, 13), r(38, 11, 12, 11), r(2, 0, 11, 12, 17),
             r(38, 11, 12, 11), r(0, 0, 11, 12, 5), r(38, 11, 12, 11),
             i(43, 9, 11, 0), i(9, 9, 9, 4), i(5, 9, 10, -9), 0))
code.append(i(9, 0, 17, PASSES))
loop = len(code)
for n in range(COUNT):
    if len(sys.argv) < 3:               # ends the compiler's block
        code.extend((2 << 26 | (BASE + 4 * len(code) + 8 >> 2) & 0x3ffffff, 0))
    x, y = rnd.randrange(1024), rnd.randrange(512)
    w = rnd.choice((1, 2, 3, 16, 24, 24, 33, 64, rnd.randrange(1, 300)))
    h = rnd.choice((1, 2, 3, 16, 60, rnd.randrange(1, 100)))
    words = (w * h + 1) // 2
    block = rnd.choice((1, 2, 7, 8, 16, 16, 16, 32, 61))
    blocks = max(1, words // block)
    direct = words - blocks * block     # what is left, by the processor
    if direct < 0:
        block, blocks, direct = 1, words, 0
    gp0(0xe6000000 | rnd.choice((0, 0, 0, 1, 2, 3)))
    code.extend((i(37, 20, 21, 0x100), 0))
    gp0(0xa0000000)
    gp0(y << 16 | x)
    gp0((h & 0x1ff) << 16 | w & 0x3ff)
    source = DATA + 4 * rnd.randrange(0x4000)
    before = rnd.randrange(direct + 1) if direct else 0
    for k in range(min(before, 40)):
        gp0(rnd.getrandbits(32))
    sent = min(before, 40)
    code.extend(li(9, source) + [i(43, 20, 9, 0xa0)])
    code.extend(li(9, blocks << 16 | block) + [i(43, 20, 9, 0xa4)])
    code.extend(li(9, 0x01000201) + [i(43, 20, 9, 0xa8)])
    until(0xa8, 0x01000000, False)
    rest = direct - sent                # the end of it, in a loop
    if rest:
        code.extend(li(9, rest) + li(10, 0x1f123456))
        code.extend((i(43, 20, 10, 0x810), i(9, 9, 9, -1), i(5, 9, 0, -3),
                     i(9, 10, 10, 0x77)))
    until(0x814, 0x10000000, True)
    code.extend((i(37, 20, 9, 0x100), 0, r(35, 9, 21, 9), i(12, 9, 9, 0xffff)))
    add(9)
    if n % 4 == 3:                      # some of it back
        gp0(0xe6000000)
        w, h = rnd.choice((16, 64, 200)), rnd.choice((2, 8, 24))
        gp0(0xc0000000)
        gp0((y & 511) << 16 | x)
        gp0(h << 16 | w)
        until(0x814, 0x08000000, True)
        code.extend(li(10, w * h // 2))
        code.extend((i(35, 20, 9, 0x810), i(9, 10, 10, -1),
                     r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                     i(5, 10, 0, -6), r(33, 18, 9, 18)))
    if n % 5 == 4:                      # the MDEC
        length = rnd.choice((8, 16, 32, 32))
        count = rnd.randrange(4, 60)
        for offset, value in ((0x824, 0x80000000), (0x824, 0x60000000)):
            code.extend(li(9, value) + [i(43, 20, 9, offset)])
        for table, first in ((0x40000001, 0), (0x60000000, 0x80)):
            code.extend(li(9, table) + [i(43, 20, 9, 0x820)])
            code.extend(li(9, DATA + 0x100 * n + first) + [i(43, 20, 9, 0x80)])
            code.extend(li(9, 0x00010020) + [i(43, 20, 9, 0x84)])
            code.extend(li(9, 0x01000201) + [i(43, 20, 9, 0x88)])
            until(0x88, 0x01000000, False)
        code.extend(li(9, 1 << 29 | rnd.randrange(16) << 25
                       | count * 32) + [i(43, 20, 9, 0x820)])
        code.extend(li(9, DATA + 4 * rnd.randrange(0x4000)))
        code.append(i(43, 20, 9, 0x80))
        code.extend(li(9, count << 16 | 32) + [i(43, 20, 9, 0x84)])
        code.extend(li(9, 0x01000201) + [i(43, 20, 9, 0x88)])
        code.extend(li(9, 0x80180000 + 4 * rnd.randrange(64)))
        code.append(i(43, 20, 9, 0x90))
        code.extend(li(9, 0x01000000 | length) + [i(43, 20, 9, 0x94)])
        code.extend(li(9, 0x01000200) + [i(43, 20, 9, 0x98)])
        code.extend(li(9, rnd.randrange(500, 30000)))
        code.extend((i(5, 9, 0, -1), i(9, 9, 9, -1)))
        code.extend((i(43, 20, 0, 0x88), i(43, 20, 0, 0x98)))
        code.extend((i(35, 20, 9, 0x90), 0))
        add(9)
        code.extend(li(9, 0x80000000) + [i(43, 20, 9, 0x824)])
        code.extend(li(10, 0x80180000) + li(11, 0x80184000))
        code.extend((i(35, 10, 9, 0), i(9, 10, 10, 4), r(0, 0, 18, 8, 5),
                     r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                     i(5, 10, 11, -6), r(33, 18, 9, 18)))
code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
code.extend((i(4, 17, 0, 3), 0,
             2 << 26 | ((BASE + 4 * loop) >> 2) & 0x3ffffff, 0))
code.extend((i(4, 0, 0, -1), 0))

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
assert BASE + len(text) < 0x800f0000
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
