#!/usr/bin/env python3
"""When interrupts come, to the turn of a loop. Each pass sets a timer and the
SPU's interrupt at random, counts the turns until the interrupt register shows
something, and adds that count, the timers, the SPU's status and the GPU's to
a sum. The processor does not stop for a timer or a sample that cannot make an
interrupt; an event that comes late for that changes the sum.

Result words follow lightrec_host's selfcheck convention."""
import struct
import sys

BASE = 0x80010000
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

def next_random():                      # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 11)))   # $9: its better bits

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

# the modes: none, target, overflow, both, once, by the lines, by eight
MODES = (0x0000, 0x0058, 0x0060, 0x0078, 0x0018, 0x0158, 0x0258, 0x0050)

code.extend((0x40806000, 0))            # MTC0 $zero, SR
code.extend(li(20, 0x1f801000))
code.extend(li(23, 0x800f0000))
code.extend(li(16, 0x1234567))
code.extend(li(21, 0x1f801c00))
code.extend((i(9, 0, 8, 0x3fff), i(41, 21, 8, 0x180), i(41, 21, 8, 0x182)))
labels["modes"] = None
table = len(code)
code.extend((0, 0))
labels["loop"] = len(code)
next_random()
code.extend((i(12, 9, 10, 3), i(9, 0, 11, 3)))          # which timer
branch(5, 10, 11, "which")
code.append(i(9, 0, 10, 2))
labels["which"] = len(code)
code.extend((r(0, 0, 10, 10, 4), r(33, 20, 10, 10)))
next_random()
code.extend((i(12, 9, 11, 0x1fff), i(9, 11, 11, 16), i(41, 10, 11, 0x108)))
next_random()
code.extend((i(12, 9, 11, 7), r(0, 0, 11, 11, 1), r(33, 11, 22, 11),
             i(37, 11, 11, 0), 0, i(41, 10, 11, 0x104)))
next_random()                                           # the SPU's own
code.extend((i(12, 9, 11, 0x7f), i(41, 21, 11, 0x1a4), i(12, 9, 12, 0x100),
             i(9, 0, 11, 0xc000 - 0x10000)))
branch(4, 12, 0, "quiet")
code.append(i(13, 11, 11, 0x40))
labels["quiet"] = len(code)
code.extend((i(41, 21, 11, 0x1aa), i(43, 20, 0, 0x70), i(9, 0, 13, 0)))
code.append(i(9, 0, 14, 3000))
labels["wait"] = len(code)
code.extend((i(37, 20, 15, 0x70), i(9, 13, 13, 1)))     # LHU
branch(5, 15, 0, "came")
branch(5, 13, 14, "wait")
labels["came"] = len(code)
add(13)
add(15)
for device, offset in ((20, 0x100), (20, 0x110), (20, 0x120), (20, 0x104),
                       (20, 0x114), (20, 0x124), (21, 0x1ae)):
    code.extend((i(37, device, 9, offset), 0))
    add(9)
code.extend((i(35, 20, 9, 0x814), 0))
add(9)
code.extend((i(43, 20, 0, 0x70), i(43, 23, 18, 0), i(35, 23, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 23, 9, 4)))
branch(4, 0, 0, "loop")
code[table:table + 2] = li(22, BASE + 4 * len(code))
for n in range(0, 8, 2):
    code.append(MODES[n] | MODES[n + 1] << 16)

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
