#!/usr/bin/env python3
"""Lists of commands of every kind that DMA sends to the GPU, none to five in
a packet, whose words go in as many at a time as the DMA's clock has them. How
long each list takes and what some of the picture is go into a sum: a command
run a word early or late, or a word that is lost, changes it.

Result words follow lightrec_host's convention.

usage: gen_list_exe.py out.exe"""
import random
import struct
import sys

BASE = 0x80010000
PASSES = 24
COUNT = 120
rnd = random.Random(11)
code = []
lists = []
fixups = []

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

def color():
    return rnd.getrandbits(24)

def place():
    return rnd.randrange(-20, 300) << 16 & 0x07ff0000 | rnd.randrange(-20, 400) & 0x7ff

def near(at, size):
    y, x = at >> 16, at & 0xffff
    return (y + rnd.randrange(size) & 0x7ff) << 16 | (x + rnd.randrange(size) & 0x7ff)

def command():
    kind = rnd.choice("ppppppprrrlLeeenN1fcu")
    if kind == "p":                     # a polygon
        op = 0x20 | rnd.randrange(32)
        at = place()
        size = rnd.choice((8, 30, 30, 120))
        words = []
        for v in range(4 if op & 8 else 3):
            if v == 0:
                words.append(op << 24 | color())
            elif op & 16:
                words.append(color())
            words.append(near(at, size))
            if op & 4:
                extra = (0x7fc0 & rnd.getrandbits(15), rnd.randrange(3) << 7
                         | rnd.randrange(4) << 5 | rnd.randrange(16), 0, 0)[v]
                words.append(extra << 16 | rnd.getrandbits(16))
        return words
    if kind == "r":                     # a rectangle
        op = 0x60 | rnd.randrange(32)
        words = [op << 24 | color(), place()]
        if op & 4:
            words.append(rnd.getrandbits(15) << 16 | rnd.getrandbits(16))
        if not op & 0x18:
            words.append(rnd.randrange(60) << 16 | rnd.randrange(80))
        return words
    if kind == "l":                     # a line
        op = 0x40 | rnd.choice((0, 2, 16, 18))
        at = place()
        return [op << 24 | color(), at] + [color()] * (op >> 4 & 1) + [near(at, 90)]
    if kind == "L":                     # lines
        op = 0x48 | rnd.choice((0, 2, 16, 18))
        at = place()
        words = [op << 24 | color(), at]
        for _ in range(rnd.randrange(1, 9)):
            if op & 16:
                words.append(color())
            words.append(near(at, 60))
        return words + [0x55555555]
    if kind == "e":                     # what the ones after are drawn with
        return [rnd.choice((0xe1000400 | rnd.getrandbits(9) | rnd.getrandbits(1) << 9,
                            0xe2000000 | rnd.getrandbits(20),
                            0xe3000000 | rnd.choice((0, rnd.randrange(60) << 10
                                                     | rnd.randrange(80))),
                            0xe4000000 | rnd.choice((0x7ffff,
                                                     rnd.randrange(100, 230) << 10
                                                     | rnd.randrange(150, 310))),
                            0xe5000000,
                            0xe6000000 | rnd.choice((0, 0, 1, 2))))]
    if kind == "f":                     # a fill
        return [0x02000000 | color(), rnd.randrange(512) << 16 | rnd.randrange(1024),
                rnd.randrange(40) << 16 | rnd.randrange(100)]
    if kind == "c":                     # a copy
        return [0x80000000, rnd.randrange(512) << 16 | rnd.randrange(1024),
                rnd.randrange(300) << 16 | rnd.randrange(400),
                rnd.randrange(1, 20) << 16 | rnd.randrange(1, 50)]
    if kind == "u":                     # a picture
        w, h = rnd.randrange(1, 40), rnd.randrange(1, 12)
        return ([0xa0000000, rnd.randrange(512) << 16 | rnd.randrange(1024), h << 16 | w]
                + [rnd.getrandbits(32) for _ in range((w * h + 1) // 2)])
    return [{"n": 0, "N": 0x03000000, "1": 0x1f000000}[kind] if rnd.random() < .7
            else 0x01000000]            # nothing, an interrupt, the caches

code.extend((0x40806000, 0))
code.extend(li(20, 0x1f801000))
code.extend(li(24, 0x800f0000))
code.extend((i(43, 20, 0, 0x74), i(41, 20, 0, 0x104)))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))                         # DPCR
for word in (0x00000000, 0x04000002, 0x08000001, 0x03000000):
    code.extend(li(9, word) + [i(43, 20, 9, 0x814)])
for word in (0xe1000400, 0xe3000000, 0xe407ffff, 0xe5000000, 0x02000000, 0,
             0x01ff03f0, 0x02305070, 0x00100100, 0x00800200):
    gp0(word)
code.append(i(9, 0, 17, PASSES))
loop = len(code)
for n in range(COUNT):
    code.extend((2 << 26 | (BASE + 4 * len(code) + 8 >> 2) & 0x3ffffff, 0))
    packets = []
    for _ in range(rnd.randrange(3, 12)):
        packets.append([])
        for _ in range(rnd.choice((0, 1, 1, 1, 2, 3, 5))):
            packets[-1].extend(command())
    code.append(i(43, 20, 0, 0x70))
    until(0x814, 0x10000000, True)
    code.extend((i(37, 20, 21, 0x100), 0))
    fixups.append((len(code), len(lists)))
    code.extend((0, 0, i(43, 20, 9, 0xa0), i(43, 20, 0, 0xa4)))
    code.extend(li(9, 0x01000401) + [i(43, 20, 9, 0xa8)])
    until(0xa8, 0x01000000, False)
    code.extend((i(37, 20, 9, 0x100), 0, r(35, 9, 21, 9), i(12, 9, 9, 0xffff)))
    add(9)
    until(0x814, 0x10000000, True)
    code.extend((i(37, 20, 9, 0x100), 0, r(35, 9, 21, 9), i(12, 9, 9, 0xffff)))
    add(9)
    code.extend((i(35, 20, 9, 0x70), 0, i(12, 9, 9, 2)))
    add(9)
    lists.append(packets)
    if n % 4 == 3:                      # some of the picture back
        until(0x814, 0x04000000, True)
        gp0(0xc0000000)
        gp0(rnd.randrange(0, 260) << 16 | rnd.randrange(0, 300))
        gp0(24 << 16 | 64)
        until(0x814, 0x08000000, True)
        code.extend(li(10, 64 * 24 // 2))
        code.extend((i(35, 20, 9, 0x810), i(9, 10, 10, -1),
                     r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                     i(5, 10, 0, -6), r(33, 18, 9, 18)))
code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
code.extend((i(4, 17, 0, 3), 0,
             2 << 26 | ((BASE + 4 * loop) >> 2) & 0x3ffffff, 0))
code.extend((i(4, 0, 0, -1), 0))

for at, number in fixups:               # the lists, after the code
    code[at:at + 2] = li(9, BASE + 4 * len(code) & 0xffffff)
    packets = lists[number]
    for k, packet in enumerate(packets):
        after = BASE + 4 * (len(code) + 1 + len(packet)) & 0xffffff
        code.append(len(packet) << 24
                    | (0xffffff if k == len(packets) - 1 else after))
        code.extend(packet)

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
