#!/usr/bin/env python3
"""Random use of the root counters: every mode, targets near and far, counters
written past them, and what is read of the three and of their interrupts after
a while, short or of many lines: the same however much the core counts at once.

Result words follow lightrec_host's convention.

usage: gen_timers_exe.py out.exe [seed]"""
import random
import struct
import sys

BASE = 0x80010000
PASSES = 10
STEPS = 100
rng = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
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

def far(limit):
    return min(limit, int(2 ** rng.uniform(0, 17)))

code.extend((0x40806000, 0))
code.extend(li(24, 0x800f0000) + li(25, 0x1f801100) + li(23, 0x1f801070))
code.append(i(9, 0, 17, PASSES))
loop = len(code)
# those the display's lines and its blank clear, start and stop, over lines
for timer, mode in [(t, m | more) for t in (0, 16) for m in (1, 3, 5, 7)
                    for more in (0, 0x08, 0x58, 0x100)]:
    code.extend(li(9, 700) + [i(41, 25, 9, timer + 8)])
    code.extend(li(9, mode) + [i(41, 25, 9, timer + 4)])
    for wait in (300, 1500, 9000):
        code.extend(li(9, wait) + [i(5, 9, 0, -1), i(9, 9, 9, -1),
                                   i(37, 25, 9, timer), 0])
        add(9)
for _ in range(STEPS):
    timer = 16 * rng.randrange(3)
    if rng.randrange(4):                # one is set
        code.extend(li(9, rng.randrange(0x400)) + [i(41, 25, 9, timer + 4)])
        code.extend(li(9, far(0xffff)) + [i(41, 25, 9, timer + 8)])
    if not rng.randrange(3):
        value = 0xffff - far(0xffff) if rng.randrange(2) else far(0xffff)
        code.extend(li(9, value) + [i(41, 25, 9, timer)])
    code.extend(li(9, 1 + (far(12000) if rng.randrange(8) else far(40000))))
    code.extend((i(5, 9, 0, -1), i(9, 9, 9, -1)))
    for at in rng.sample(range(3), rng.randrange(1, 4)):
        code.extend((i(37, 25, 9, 16 * at), 0))
        add(9)
        if rng.randrange(2):
            code.extend((i(37, 25, 9, 16 * at + 4), 0))
            add(9)
    code.extend((i(35, 23, 9, 0), 0, i(12, 9, 9, 0x70)))
    add(9)
    code.extend((i(9, 0, 10, ~0x70), i(43, 23, 10, 0)))
code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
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
