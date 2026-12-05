#!/usr/bin/env python3
"""A 24-bit display whose first line is VRAM's last row (y 511), its start
column swept over 1000..1023 so that, for one of every six, a 4-pixel
group of the native scanout ends exactly on the row's last byte. Such a
group must not read the byte after it: past the end of VRAM on this row.
The program checks nothing itself; AddressSanitizer does (lightrec lane
2). Result words follow lightrec_host's selfcheck convention."""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
zero, a0, a1, t0, t1, s0, s1, s7 = 0, 4, 5, 8, 9, 16, 17, 23
GP1 = 0x1f801814

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(rs, rt, rd, fn):
    return rs << 21 | rt << 16 | rd << 11 | fn

def emit(*ops):
    code.extend(ops)

def label(name):
    symbols[name] = len(code)

def jump(op, name, slot=0):
    fixups.append((len(code), op, 0, 0, name))
    emit(0, slot)

def branch(op, rs, rt, name, slot=0):
    fixups.append((len(code), op, rs, rt, name))
    emit(0, slot)

def li(rt, value):
    emit(i(15, 0, rt, value >> 16), i(13, rt, rt, value))

def gp1(word):
    li(t0, word)
    emit(i(43, a0, t0, 0))

li(s7, 0x800f0000)
li(a0, GP1)
gp1(0x00000000)                          # reset
gp1(0x08000011)                          # 320 wide, 24-bit
gp1(0x06000000 | 0x260 | (0xc60 << 12))  # horizontal range
gp1(0x07000000 | 16 | (256 << 10))       # vertical range
gp1(0x03000000)                          # display on

label("sweep")
li(s0, 1000)
label("column")
li(t0, 0x05000000 | (511 << 10))
emit(r(t0, s0, t1, 0x25))
emit(i(43, a0, t1, 0))
# about a frame at this column
li(s1, 120000)
label("wait")
emit(i(9, s1, s1, -1))
branch(5, s1, 0, "wait")
emit(i(35, s7, t0, 4), 0)
emit(i(9, t0, t0, 1), i(43, s7, t0, 4))
emit(i(9, s0, s0, 1))
li(t1, 1024)
branch(5, s0, t1, "column")
jump(2, "sweep")

for pc, op, rs, rt, name in fixups:
    dest = symbols[name]
    if op in (2, 3):
        code[pc] = (op << 26) | ((BASE // 4 + dest) & 0x3ffffff)
    else:
        code[pc] = i(op, rs, rt, dest - pc - 1)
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
