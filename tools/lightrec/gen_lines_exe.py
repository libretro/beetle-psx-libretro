#!/usr/bin/env python3
"""When the display's lines are seen. Each pass gives the display a vertical
range, a mode (NTSC, PAL, interlaced) and the timers a way to count at random,
then counts its turns to the vertical blank's interrupt, to one of a timer
that counts lines or is started and stopped by them, and to the GPU's own,
which a command makes after some drawing. The processor does not stop where a
line ends that it sees nothing of; one stop too late or too early changes the
sum.

With "irq" after the output's name the interrupts are taken instead, by a
handler that leaves all but one of those pending: with the processor's own
switch on, off for a while and on again, and with I_MASK written while some
are pending. Where each is taken goes into the sum.

Result words follow lightrec_host's convention."""
import struct
import sys

BASE = 0x80010000
PASSES = 150
IRQ = len(sys.argv) > 2 and sys.argv[2] == "irq"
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

def turns(bits, most=0x7fff):            # until one of them, or so many turns
    code.extend((i(43, 20, 0, 0x70), i(9, 0, 13, 0), i(9, 0, 14, most)))
    wait = label()
    done = "D%d" % len(labels)
    code.extend((i(35, 20, 15, 0x70), i(9, 13, 13, 1), i(12, 15, 15, bits)))
    branch(5, 15, 0, done)
    branch(5, 13, 14, wait)
    labels[done] = len(code)
    add(13)
    add(15)

code.extend((0x40806000, 0))
code.extend(li(20, 0x1f801000))
code.extend(li(24, 0x800f0000))
code.extend(li(16, 0x1234567))
code.extend((i(43, 20, 0, 0x74), i(41, 20, 0, 0x104)))
code.extend(li(9, 0x0fffffff))
code.append(i(43, 20, 9, 0xf0))                          # DPCR
code.extend(li(9, 0x03000000))                           # the display on
code.append(i(43, 20, 9, 0x814))
code.append(i(9, 0, 17, PASSES))
if IRQ:
    # $19: the handler's sum, $22: the turns so far. It acknowledges the
    # lowest bit alone
    code.extend(li(8, 0x80000080))
    for at, word in enumerate((
            i(35, 20, 26, 0x70), r(0, 0, 19, 27, 5), r(2, 0, 19, 19, 27),
            r(37, 27, 19, 19), r(33, 19, 26, 19), r(33, 19, 22, 19),
            r(35, 0, 26, 27), r(36, 27, 26, 27), r(39, 27, 0, 27),
            i(43, 20, 27, 0x70), 0x401a7000, 0, r(8, 26, 0, 0), 0x42000010)):
        code.extend(li(9, word))
        code.append(i(43, 8, 9, 4 * at))
    code.extend((i(9, 0, 19, 0), i(9, 0, 22, 0)))
labels["loop"] = len(code)

# GP1(07h): from a line, to another (as far as the field's end and past it)
next_random()
code.extend((i(12, 9, 10, 0x3f), i(9, 10, 10, 8)))
next_random()
code.extend((i(12, 9, 9, 0x7f), i(9, 9, 9, 200), r(0, 0, 9, 9, 10),
             r(37, 9, 10, 10), i(15, 0, 11, 0x0700), r(37, 10, 11, 10),
             i(43, 20, 10, 0x814)))
# GP1(08h): the mode; mostly as it was
next_random()
code.append(i(12, 9, 10, 3))
branch(5, 10, 0, "same")
next_random()
code.extend((i(12, 9, 9, 0x2d), i(15, 0, 11, 0x0800), r(37, 9, 11, 9),
             i(43, 20, 9, 0x814)))
labels["same"] = len(code)
if IRQ:
    def stretch(bits):                  # so many turns
        next_random()
        code.append(i(12, 9, 10, bits))
        wait = label()
        code.append(i(9, 22, 22, 1))
        branch(5, 10, 0, wait, i(9, 10, 10, -1))
    def mask():
        next_random()
        code.extend((i(12, 9, 9, 0x71), i(43, 20, 9, 0x74)))
    def switch(on):                     # the processor's own
        code.extend((i(9, 0, 9, 0x401 if on else 0), 0x40896000, 0, 0))
    # (mostly no timer looks at the lines: the processor goes past them)
    code.extend((i(41, 20, 0, 0x104), i(41, 20, 0, 0x114)))
    for timer, mode in ((2, 0x258), (0, 0x159), (1, 0x158)):
        at = 0x100 + 0x10 * timer
        if timer == 0:
            next_random()
            code.append(i(12, 9, 9, 3))
            branch(5, 9, 0, "plain")
        code.extend((i(9, 0, 9, mode), i(41, 20, 9, at + 4)))
        next_random()
        code.extend((i(12, 9, 9, 0x3ff), i(9, 9, 9, 0x40),
                     i(41, 20, 9, at + 8)))
    labels["plain"] = len(code)
    mask()
    switch(True)
    stretch(0x3fff)
    mask()
    stretch(0x7ff)
    switch(False)
    stretch(0xfff)
    switch(True)
    stretch(0x7ff)
    code.append(i(43, 20, 0, 0x74))     # some come to be pending unseen
    stretch(0x1fff)
    mask()
    stretch(0x3fff)
    switch(False)
    code.append(i(43, 20, 0, 0x74))
    add(19)
    add(22)
    branch(4, 0, 0, "pass")
turns(1)                                # the vertical blank
code.extend((i(35, 20, 9, 0x814), 0))
add(9)
clock()
# a timer that the lines count or gate, its interrupt at a random count
for timer, modes in ((1, (0x158, 0x59, 0x5b, 0x150)), (0, (0x59, 0x5b, 0x158, 0x5d))):
    at = 0x100 + 0x10 * timer
    next_random()
    code.append(i(12, 9, 10, 3))
    for n, mode in enumerate(modes):
        code.append(i(9, 0, 11, n))
        branch(5, 10, 11, "m%d%d" % (timer, n), i(9, 0, 12, mode))
        branch(4, 0, 0, "set%d" % timer)
        labels["m%d%d" % (timer, n)] = len(code)
    labels["set%d" % timer] = len(code)
    code.append(i(41, 20, 12, at + 4))
    next_random()
    code.extend((i(12, 9, 9, 0x7f), i(9, 9, 9, 3), i(41, 20, 9, at + 8)))
    turns(0x10 << timer, 0x1800)
    code.extend((i(37, 20, 9, at), 0, i(41, 20, 0, at + 4)))
    add(9)
    clock()
# the GPU's interrupt, after a fill
code.extend(li(10, 0x02000000))
next_random()
code.extend((i(12, 9, 9, 0xff), i(43, 20, 10, 0x810), i(43, 20, 0, 0x810),
             r(0, 0, 9, 9, 16), i(13, 9, 9, 0x100), i(43, 20, 0, 0x70),
             i(43, 20, 9, 0x810), i(15, 0, 9, 0x1f00), i(43, 20, 9, 0x810)))
turns(2, 0x1000)
code.extend((i(15, 0, 9, 0x0200), i(43, 20, 9, 0x814)))
clock()
# and some lines of nothing at all, then what the timers and the GPU show
next_random()
code.append(i(12, 9, 10, 0x3fff))
wait = label()
branch(5, 10, 0, wait, i(9, 10, 10, -1))
for offset in (0x110, 0x120, 0x814, 0x70):
    code.extend((i(35, 20, 9, offset), 0))
    add(9)

labels["pass"] = len(code)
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
