#!/usr/bin/env python3
"""Code that comes out of VRAM: a picture with a function in it is uploaded,
a DMA reads it back over the one before, and the function is called, which
has to be the new one each time: each has numbers of its own, and is in one
of a few places.

Result words follow lightrec_host's convention.

usage: gen_readcode_exe.py out.exe"""
import random
import struct
import sys

BASE = 0x80010000
TO = 0x80120000
PASSES = 24
FILL = BASE + 8                         # as much code as the cache holds
rnd = random.Random(9)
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

code.extend((4 << 26 | 1028, 0))        # over it
code.extend([i(9, 8, 8, 1)] * 1025 + [0x03e00008, 0])
code.extend((0x40806000, 0))
code.extend(li(20, 0x1f801000))
code.extend(li(24, 0x800f0000))
code.append(i(43, 20, 0, 0x74))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))                         # DPCR
loop = len(code)
for n in range(PASSES):
    w, h = rnd.choice(((16, 8), (64, 2), (33, 4), (128, 1), (7, 20)))
    words = w * h // 2
    at = rnd.choice((1, 20, 41))
    picture = [0x03e00008, 0] * (words // 2) + [0] * (words & 1)
    picture[at:at + 7] = [i(9, 18, 18, rnd.randrange(1, 9999)),
                          r(0, 0, 18, 8, 7), r(38, 18, 8, 18),
                          i(14, 18, 18, rnd.randrange(65536)),
                          0x03e00008, i(9, 18, 18, n), 0]
    x, y = rnd.randrange(1024), rnd.randrange(512)
    code.extend(li(9, 0x04000002) + [i(43, 20, 9, 0x814)])
    gp0(0xa0000000)
    gp0(y << 16 | x)
    gp0(h << 16 | w)
    for word in picture:
        gp0(word)
    if w * h & 1:
        gp0(0)
    until(0x814, 0x10000000, True)
    code.extend(li(9, 0x04000003) + [i(43, 20, 9, 0x814)])
    gp0(0xc0000000)
    gp0(y << 16 | x)
    gp0(h << 16 | w)
    until(0x814, 0x08000000, True)
    block = rnd.choice([b for b in (1, 2, 7, 16, 32, words) if not words % b])
    code.extend(li(9, TO) + [i(43, 20, 9, 0xa0)])
    code.extend(li(9, words // block << 16 | block) + [i(43, 20, 9, 0xa4)])
    code.extend(li(9, 0x01000200) + [i(43, 20, 9, 0xa8)])
    until(0xa8, 0x01000000, False)
    # the instruction cache gets other code first
    code.extend((3 << 26 | (FILL >> 2) & 0x3ffffff, 0))
    code.extend(li(9, TO + 4 * at))
    code.extend((r(9, 9, 0, 31), 0) * 2)
code.extend((i(43, 24, 18, 0), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
# (every pass has the same sum to begin with)
code.extend((i(9, 0, 18, 0),
             2 << 26 | ((BASE + 4 * loop) >> 2) & 0x3ffffff, 0))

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
