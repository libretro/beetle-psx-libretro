#!/usr/bin/env python3
"""Loops that only wait end at the very turn, though compiled code passes the
turns that are all alike. Each pass has a timer make an interrupt at random
and waits for it: on the interrupt register, on a word that the handler
writes, on both, in loops of several shapes; then for the GPU to have drawn
and for a DMA to have ended, also with several registers read in a turn.
After each loop a timer that counts the
processor's cycles goes into a sum: a turn more or less changes it. Among
them are loops that must not be passed: one that counts its turns, one that
waits on a timer's counter, one that follows a pointer.

With "port" the waits are on the controllers' port instead, as the kernel's
are: for a byte to have come, one to be gone, a device's answer, at a baud
rate at random and with words and halves read.

usage: gen_wait_exe.py <exe> [port]

Result words follow lightrec_host's convention."""
import struct
import sys

BASE = 0x80010000
PORT = sys.argv[2:] == ["port"]
PASSES = 150 if PORT else 400
FLAG = 0x800e0000                       # written by the handler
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

def next_random():                      # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 11)))   # $9: its better bits

def add(reg):                           # $18: the sum
    code.extend((r(0, 0, 18, 8, 5), r(2, 0, 18, 18, 27), r(37, 18, 8, 18),
                 r(33, 18, reg, 18)))

def clock():                            # timer 0: the processor's cycles
    code.extend((i(37, 20, 9, 0x100), 0))
    add(9)

def arm():                              # an interrupt from timer 2, at random
    code.append(i(41, 20, 0, 0x124))
    next_random()
    code.extend((i(12, 9, 9, 0x0fff), i(9, 9, 9, 0x40), i(41, 20, 9, 0x128)))
    code.extend((i(43, 20, 0, 0x70), i(43, 23, 0, 0),
                 i(9, 0, 9, 0x0010), i(41, 20, 9, 0x124)))

def enable(on):                         # MTC0 SR: the handler, or not
    code.extend((i(9, 0, 9, 0x401 if on else 0), 0x40896000, 0, 0))

# the handler: acknowledges, counts in the word, goes back
handler = [i(15, 0, 26, 0x1f80), i(43, 26, 0, 0x1070), i(15, 0, 26, FLAG >> 16),
           i(35, 26, 27, 0), 0, i(9, 27, 27, 1), i(43, 26, 27, 0),
           0x401a7000, 0, r(8, 26, 0, 0), 0x42000010]

code.extend((0x40806000, 0))
code.extend(li(20, 0x1f801000))
code.extend(li(23, FLAG))
code.extend(li(24, 0x800f0000))
code.extend(li(16, 0x1234567))
code.extend(li(22, 0x80000000))
for n, word in enumerate(handler):
    code.extend(li(9, word))
    code.append(i(43, 22, 9, 0x80 + 4 * n))
code.extend((i(9, 0, 9, 0x40), i(43, 20, 9, 0x74)))     # timer 2's alone
code.extend((i(43, 23, 23, 4), i(41, 20, 0, 0x104)))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))                          # DPCR
code.append(i(9, 0, 17, PASSES))
code.extend(li(10, 0x800c0000))
code.extend(li(11, 0x02123456))
code.extend(li(12, 0x00200040))
for n in range(17):                     # rectangles for the DMA
    code.extend((i(43, 10, 11, 12 * n), i(43, 10, 0, 12 * n + 4),
                 i(43, 10, 12, 12 * n + 8)))
labels["loop"] = len(code)

if PORT:
    # the mode, select a device, a baud rate at random
    code.extend((i(9, 0, 9, 0x000d), i(41, 20, 9, 0x48)))
    next_random()
    code.extend((i(12, 9, 9, 0x7f), i(9, 9, 9, 0x21), i(41, 20, 9, 0x4e),
                 i(9, 0, 9, 0x1003), i(41, 20, 9, 0x4a)))
    for n, byte in enumerate((0x01, 0x42, 0x00, 0x00, 0x00)):
        load = (37, 35, 37, 33, 37)[n]  # LHU, LW, LH
        arm()
        # (a byte is taken in once the one before has been read)
        code.extend((i(36, 20, 9, 0x40), i(9, 0, 9, byte), i(40, 20, 9, 0x40)))
        if n & 1:                       # the byte on its way, first
            wait = label()
            code.extend((i(load, 20, 9, 0x44), 0, i(12, 9, 9, 1)))
            branch(4, 9, 0, wait)
            clock()
        if n == 2:                      # the address made each time
            wait = label()
            code.extend((i(15, 0, 10, 0x1f80), i(37, 10, 10, 0x1044), 0,
                         i(12, 10, 10, 2)))
            branch(4, 10, 0, wait)
        else:
            wait = label()
            code.extend((i(load, 20, 9, 0x44), 0, i(12, 9, 9, 2)))
            branch(4, 9, 0, wait)
        clock()
        code.extend((i(36, 20, 9, 0x40), 0))
        add(9)
        # its answer, or the timer's interrupt where there is none
        arm()
        wait = label()
        code.extend((i(37, 20, 9, 0x44), i(35, 20, 10, 0x70), i(12, 9, 9, 0x80),
                     i(12, 10, 10, 0x40), r(37, 9, 10, 9)))
        branch(4, 9, 0, wait)
        clock()
        code.extend((i(37, 20, 9, 0x44), 0))
        add(9)
        arm()                           # and until it is over
        wait = label()
        code.extend((i(37, 20, 9, 0x44), 0, i(12, 9, 9, 0x80)))
        branch(5, 9, 0, wait)
        clock()
    code.append(i(41, 20, 0, 0x4a))
    branch(4, 0, 0, "next")

arm()                                   # the interrupt register, a word
wait = label()
code.extend((i(35, 20, 9, 0x70), 0, i(12, 9, 9, 0x40)))
branch(4, 9, 0, wait)
clock()
arm()                                   # a half, the address made each time
wait = label()
code.extend((i(15, 0, 9, 0x1f80), i(37, 9, 9, 0x1070), 0, i(12, 9, 9, 0x40)))
branch(4, 9, 0, wait)
clock()
arm()                                   # the word the handler writes
enable(True)
wait = label()
code.extend((i(35, 23, 9, 0), 0))
branch(4, 9, 0, wait)
clock()
enable(False)
arm()                                   # its address made each time, two loads
enable(True)
wait = label()
code.extend((i(15, 0, 9, FLAG >> 16), i(35, 9, 10, 0), i(35, 20, 11, 0x74), 0,
             r(42, 0, 10, 10), i(12, 11, 11, 0x40)))
branch(4, 10, 0, wait, r(33, 11, 10, 12))
add(12)
clock()
enable(False)
arm()                                   # one that counts its turns
code.append(i(9, 0, 13, 0))
wait = label()
code.extend((i(35, 20, 9, 0x70), i(9, 13, 13, 1), i(12, 9, 9, 0x40)))
branch(4, 9, 0, wait)
add(13)
clock()
arm()                                   # one that follows a pointer
enable(True)
code.append(r(33, 23, 0, 14))
wait = label()
code.extend((i(35, 14, 9, 0), i(35, 14, 14, 4), 0))
branch(4, 9, 0, wait)
clock()
enable(False)
arm()                                   # a timer's counter
wait = label()
code.extend((i(37, 20, 9, 0x120), 0, i(11, 9, 9, 0x40)))
branch(5, 9, 0, wait)
clock()
# the GPU: a filled rectangle of some size, until it is drawn
next_random()
code.extend(li(10, 0x02123456))
code.extend((i(12, 9, 9, 0xff), i(43, 20, 10, 0x810), i(43, 20, 0, 0x810),
             r(0, 0, 9, 9, 16), i(13, 9, 9, 0x100), i(43, 20, 9, 0x810)))
code.append(i(15, 0, 11, 0x0400))
wait = label()                          # (it looks late in its turn)
code.extend((0, r(33, 11, 0, 12), 0, 0, i(35, 20, 9, 0x814), 0, r(36, 9, 12, 9)))
branch(4, 9, 0, wait)
clock()
# DMA to the GPU: some filled rectangles, until it has taken them
next_random()
code.extend((i(12, 9, 9, 0xf), i(9, 9, 9, 2), r(0, 0, 9, 9, 16),
             i(13, 9, 9, 3), i(43, 20, 9, 0xa4)))
code.extend(li(10, 0x04000002))
code.append(i(43, 20, 10, 0x814))
code.extend(li(10, 0x000c0000))
code.append(i(43, 20, 10, 0xa0))
code.extend(li(10, 0x01000201))
code.extend((i(43, 20, 10, 0xa8), i(15, 0, 11, 0x0100)))
wait = label()
code.extend((0, 0, i(35, 20, 9, 0xa8), 0, r(36, 9, 11, 9)))
branch(5, 9, 0, wait)
clock()
# more than one device in a turn: what a later load has move on is new to the
# next turn alone
def dma():                              # as above, until it has taken them
    next_random()
    code.extend((i(12, 9, 9, 0xf), i(9, 9, 9, 2), r(0, 0, 9, 9, 16),
                 i(13, 9, 9, 3), i(43, 20, 9, 0xa4)))
    code.extend(li(10, 0x000c0000))
    code.append(i(43, 20, 10, 0xa0))
    code.extend(li(10, 0x01000201))
    code.extend((i(43, 20, 10, 0xa8), i(15, 0, 11, 0x0100)))

for offsets in ((0x70, 0xa8), (0xa8, 0x70), (0xf4, 0xa8, 0x70)):
    arm()
    wait = label()
    code.extend(i(35, 20, 12 + n, offset) for n, offset in enumerate(offsets))
    code.extend((0, i(12, 12 + offsets.index(0x70), 9, 0x40)))
    branch(4, 9, 0, wait)
    for n in range(len(offsets)):
        add(12 + n)
    clock()
    dma()
    wait = label()
    code.extend(i(35, 20, 12 + n, offset) for n, offset in enumerate(offsets))
    code.extend((0, r(36, 12 + offsets.index(0xa8), 11, 9)))
    branch(5, 9, 0, wait)
    for n in range(len(offsets)):
        add(12 + n)
    clock()
# code that does not stop runs past the time at which the GPU has drawn what
# the DMA waits for: the DMA goes on at that time
for length in (300, 900, 2100):
    dma()
    code.extend([0] * length)
    code.append(i(35, 20, 12, 0xa0))
    wait = label()
    code.extend((i(35, 20, 9, 0xa8), 0, r(36, 9, 11, 9)))
    branch(5, 9, 0, wait)
    add(12)
    clock()
# into the middle of a loop once the interrupt is there: its branch is taken
# for what was in the register, and the next turn is not like that one
arm()
wait = label()
code.extend((i(35, 20, 9, 0x70), 0, i(12, 9, 9, 0x40)))
branch(4, 9, 0, wait)
branch(5, 17, 0, "into", i(9, 0, 9, 0))
wait = label()
code.extend((i(35, 20, 9, 0x70), 0, i(12, 9, 9, 0x40)))
labels["into"] = len(code)
branch(4, 9, 0, wait)
clock()

labels["next"] = len(code)
code.extend((i(43, 24, 18, 0), i(9, 17, 17, -1), i(35, 24, 9, 4), 0,
             i(9, 9, 9, 1), i(43, 24, 9, 4)))
branch(5, 17, 0, "loop")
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
