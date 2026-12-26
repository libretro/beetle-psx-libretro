#!/usr/bin/env python3
"""Interrupts that are waiting when the processor can go on are taken at once,
wherever its next stop would be. One is a timer's that comes while a DMA holds
the processor: not one turn of the loop after it may go by. The other is the
VBlank's, at which a frame of the core ends: its handler reads the clocks
since then from timer 1, which counts in the VBlank alone. The third is a
timer's that is set for a moment before the stop the processor was on its way
to as the timer was written: the handler reads the timer, which counts on.

Result and error words follow lightrec_host's selfcheck convention; on error
+12 holds 1, 2 or 3 for which of them, +16 the turns or clocks."""
import struct
import sys

BASE = 0x80010000
LATE = 50                   # clocks: a turn of the loop and the way there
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

# $20: the devices, $23: the results, $13: the turns, $14: set by the handler
code.extend((0x40806000, 0))                            # MTC0 $zero, SR
code.extend(li(20, 0x1f801000))
code.extend(li(23, 0x800f0000))
code.extend((i(43, 20, 0, 0x74), i(43, 20, 0, 0x70)))
code.extend(li(8, 0x80000080))                          # the handler there
code.extend(li(9, 0))
handler_at = len(code) - 2
code.append(i(9, 0, 10, 16))
labels["copy"] = len(code)
code.extend((i(35, 9, 11, 0), i(9, 9, 9, 4), i(43, 8, 11, 0),
             i(9, 10, 10, -1)))
branch(5, 10, 0, "copy", i(9, 8, 8, 4))
code.extend(li(8, 0x08000000))
code.append(i(43, 20, 8, 0xf0))                         # DMA 6 on
code.extend((i(9, 0, 8, 5), i(41, 20, 8, 0x114)))       # timer 1: in VBlank
code.extend(li(8, 0x401))
code.extend((0x40886000, 0, i(9, 0, 12, 0)))            # SR: interrupts on

labels["loop"] = len(code)
# a timer's interrupt some way into a DMA of 0x1000 words
code.extend((i(9, 0, 8, 0x40), i(43, 20, 8, 0x74), i(9, 0, 14, 0)))
code.extend(li(8, 0x801c0000))
code.extend((i(43, 20, 8, 0xe0), i(9, 0, 8, 0x1000), i(43, 20, 8, 0xe4)))
code.extend((i(9, 12, 12, 37), i(12, 12, 12, 0x3ff), i(9, 12, 8, 400)))
code.extend((i(41, 20, 8, 0x128), i(9, 0, 8, 0x10), i(41, 20, 8, 0x124)))
code.extend(li(8, 0x11000002))
branch(4, 0, 0, "after", i(43, 20, 8, 0xe8))            # with the DMA's start
code.append(0)
labels["after"] = len(code)
code.append(i(9, 0, 13, 0))
labels["turn"] = len(code)
branch(4, 14, 0, "turn", i(9, 13, 13, 1))               # until it has come
# the first turn is the one it is taken before or in
code.extend((i(9, 0, 9, 1), i(11, 13, 10, 3)))
branch(4, 10, 0, "error", r(37, 13, 0, 11))
code.append(i(41, 20, 0, 0x124))
# the VBlank's
code.extend((i(43, 20, 0, 0x70), i(9, 0, 8, 1), i(9, 0, 14, 0),
             i(43, 20, 8, 0x74)))
labels["wait"] = len(code)
branch(4, 14, 0, "wait")
code.extend((i(9, 0, 9, 2), i(11, 15, 10, LATE)))
branch(4, 10, 0, "error", r(37, 15, 0, 11))
# the timer's, 60 clocks on, a different way into the stop's stretch each time
labels["soon"] = len(code)
code.extend((i(43, 20, 0, 0x70), i(9, 0, 8, 0x40), i(9, 0, 14, 0),
             i(43, 20, 8, 0x74)))
code.extend((i(9, 22, 22, 7), i(12, 22, 22, 0x7f), r(37, 22, 0, 8)))
labels["phase"] = len(code)
code.append(i(9, 8, 8, -1))
branch(7, 8, 0, "phase")
code.extend((i(9, 0, 8, 60), i(41, 20, 8, 0x128),
             i(9, 0, 8, 0x10), i(41, 20, 8, 0x124)))
labels["until"] = len(code)
branch(4, 14, 0, "until", i(9, 13, 13, 1))             # (no idle loop)
code.extend((i(41, 20, 0, 0x124), i(9, 0, 9, 3), i(9, 16, 11, -60),
             i(10, 11, 10, LATE)))
branch(4, 10, 0, "error")
code.extend((i(9, 21, 21, 1), i(12, 21, 8, 15)))
branch(5, 8, 0, "soon")
code.extend((i(35, 23, 8, 4), 0, i(9, 8, 8, 1)))
branch(4, 0, 0, "loop", i(43, 23, 8, 4))
labels["error"] = len(code)
code.extend((i(43, 23, 9, 12), i(43, 23, 11, 16), i(9, 0, 8, 1),
             i(43, 23, 8, 8)))
labels["halt"] = len(code)
branch(4, 0, 0, "halt")
code[handler_at:handler_at + 2] = li(9, BASE + 4 * len(code))
code.extend(li(26, 0x1f801000))
code.extend((i(37, 26, 15, 0x110), i(9, 0, 14, 1),      # $15: timer 1
             i(37, 26, 16, 0x120),                      # $16: timer 2
             i(43, 26, 0, 0x74), i(43, 26, 0, 0x70),    # none, until asked for
             0x401b7000, 0, r(8, 27, 0, 0), 0x42000010)) # to EPC, RFE
code.extend([0] * 8)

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
