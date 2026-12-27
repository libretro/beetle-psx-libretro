#!/usr/bin/env python3
"""Random use of the SPU: values at random in registers at random, voices keyed
on at random places (the capture buffers and the reverb's memory among them),
modulated, noisy, swept, looping or not, the reverb and the SPU's interrupt on
and off, and waits of any length between. What is read back from the SPU goes
into the numbers that follow, so one wrong value changes everything after.

With "dma", blocks of memory go to the SPU by DMA too, over what is played.

usage: gen_sound_exe.py <exe> <seed> [dma]"""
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

def label(name):
    labels[name] = len(code)

def rnd():                              # $16: x = x * 5 + 0x3039, a word
    code.extend((r(0, 0, 16, 8, 2), r(33, 16, 8, 16), i(9, 16, 16, 0x3039),
                 r(2, 0, 16, 9, 9)))    # $9: its better bits

def port(value, offset):                # to the SPU's register at offset
    code.append(i(41, 21, value, offset))

code.extend((0x40806000, 0))            # MTC0 $zero, SR
code.extend(li(16, 0x1234567 + 7919 * int(sys.argv[2])))
code.extend(li(21, 0x1f801c00))
code.extend(li(9, 0xc000))
port(9, 0x1aa)
code.extend((i(9, 0, 9, 0x3fff),))
for offset in (0x180, 0x182, 0x184, 0x186, 0x1b0, 0x1b2):
    port(9, offset)
# blocks of noise all over: a transfer address, eight halves
code.append(i(9, 0, 17, 1500))
label("fill")
rnd()
port(9, 0x1a6)
code.extend(li(9, 0xc010))
port(9, 0x1aa)
rnd()
code.append(i(12, 9, 9, 0x077c))        # the block's shift, filter and flags
port(9, 0x1a8)
for n in range(7):
    rnd()
    port(9, 0x1a8)
code.append(i(9, 0, 10, 40))
label("sent")
branch(5, 10, 0, "sent", i(9, 10, 10, -1))
branch(5, 17, 0, "fill", i(9, 17, 17, -1))

label("loop")
rnd()
code.append(i(12, 9, 10, 0xf))          # what to do
for k in range(8):
    code.append(i(9, 0, 11, k))
    branch(4, 10, 11, "do%d" % k)
# mostly a voice's registers, each with a value it can have
rnd()
code.extend((i(12, 9, 10, 0x1fe), i(11, 10, 11, 0x180)))
branch(4, 11, 0, "loop")
code.append(r(33, 21, 10, 10))
rnd()
code.append(i(41, 10, 9, 0))
branch(4, 0, 0, "wait")
label("do0")                            # key some on
rnd()
port(9, 0x188)
rnd()
port(9, 0x18a)
branch(4, 0, 0, "wait")
label("do1")                            # and some off
rnd()
port(9, 0x18c)
rnd()
port(9, 0x18e)
branch(4, 0, 0, "wait")
label("do2")                            # control: on, not muted, mostly
rnd()
code.extend((i(12, 9, 10, 0x3f85), i(13, 10, 10, 0xc000)))
port(10, 0x1aa)
rnd()
code.append(i(12, 9, 10, 0x1f))
branch(5, 10, 0, "wait")
rnd()                                   # (the interrupt, or anything)
port(9, 0x1a4)
rnd()
code.append(i(12, 9, 9, 0xffcf))
port(9, 0x1aa)
branch(4, 0, 0, "wait")
label("do3")                            # a register of the reverb's, or where
rnd()
code.extend((i(12, 9, 10, 0x3e), r(33, 21, 10, 10)))
rnd()
code.append(i(41, 10, 9, 0x1c0))
rnd()
code.append(i(12, 9, 10, 7))
branch(5, 10, 0, "wait")
rnd()
port(9, 0x1a2)
branch(4, 0, 0, "wait")
label("do4")                            # modulation, noise, reverb
for offset in (0x190, 0x192, 0x194, 0x196, 0x198, 0x19a):
    rnd()
    port(9, offset)
branch(4, 0, 0, "wait")
label("do5")                            # a voice that sounds, from anywhere
rnd()
code.extend((i(12, 9, 10, 0x1f0), i(11, 10, 11, 0x180)))
branch(4, 11, 0, "loop")
code.append(r(33, 21, 10, 10))
for offset, mask in ((0, 0x3fff), (2, 0x3fff), (4, 0x1fff), (6, 0xffff),
                     (8, 0x80ff), (10, 0xdfdf), (14, 0xffff)):
    rnd()
    code.extend((i(12, 9, 9, mask), i(41, 10, 9, offset)))
branch(4, 0, 0, "loop")
label("do6")                            # look at a register
rnd()
code.extend((i(12, 9, 10, 0x3fe), r(33, 21, 10, 10), i(37, 10, 11, 0), 0,
             r(33, 16, 11, 16)))
branch(4, 0, 0, "loop")
label("do7")                            # at a voice's level, or where it is
rnd()
if len(sys.argv) > 3:                   # and a transfer, if the last is done
    code.extend((i(15, 0, 12, 0x1f80), i(35, 12, 10, 0x10c8), i(15, 0, 11, 0x100),
                 r(36, 10, 11, 10)))
    branch(5, 10, 0, "wait")
    code.extend(li(10, 0x000b0000))
    code.append(i(43, 12, 10, 0x10f0))  # DPCR: this channel
    rnd()
    port(9, 0x1a6)
    code.extend(li(10, 0xc0a0))
    port(10, 0x1aa)
    rnd()
    code.extend((i(12, 9, 10, 0x7ffc), i(15, 0, 11, 1), r(33, 10, 11, 10),
                 i(43, 12, 10, 0x10c0)))
    rnd()
    code.extend((i(12, 9, 10, 0x1f), i(9, 10, 10, 1), r(0, 0, 10, 10, 16),
                 i(13, 10, 10, 0x10), i(43, 12, 10, 0x10c4)))
    code.extend(li(10, 0x01000201))
    code.append(i(43, 12, 10, 0x10c8))
    branch(4, 0, 0, "wait")
code.extend((i(12, 9, 10, 0x1f0), r(33, 21, 10, 10), i(37, 10, 11, 0xc), 0,
             r(33, 16, 11, 16), i(37, 10, 11, 0xe), 0, r(33, 16, 11, 16)))
label("wait")
rnd()
code.extend((i(12, 9, 10, 3),))
branch(5, 10, 0, "loop")
rnd()
code.append(i(12, 9, 10, 0x3fff))
label("turn")
branch(5, 10, 0, "turn", i(9, 10, 10, -1))
branch(4, 0, 0, "loop")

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
