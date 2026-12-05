#!/usr/bin/env python3
"""One load site whose base is a RAM canary on some iterations and a
read/write hardware register (DMA2 MADR) on others: the loaded value and
the registers live across the load must hold on every path. The first
access is RAM, so the interpreter's pass tags the load IO_DIRECT and it is
compiled as the guarded direct load, whose wrapper path then serves MADR.

Result and error words follow lightrec_host's selfcheck convention."""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
live = (8, 9, 10, 11)
v0, v1, a0, a1, a2, t4, s6, s7, ra = 2, 3, 4, 5, 6, 12, 22, 23, 31
RAM_CANARY = 0x80140000
MADR = 0x1f8010a0
K_RAM = 0x00135790
K_IO = 0x00246800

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

li(s7, 0x800f0000)
li(a0, RAM_CANARY)
li(a1, K_RAM)
emit(i(43, a0, a1, 0))
li(a0, MADR)
li(a1, K_IO)
emit(i(43, a0, a1, 0))
emit(i(9, 0, s6, 2))
label("loop")
emit(i(12, s6, a2, 1))
branch(4, a2, 0, "ram")
li(a0, MADR)
li(t4, K_IO)
jump(2, "run")
label("ram")
li(a0, RAM_CANARY)
li(t4, K_RAM)
label("run")
emit(i(9, s6, a1, 0))
jump(3, "probe")
emit(i(43, s7, s6, 4), i(9, s6, s6, 1))
jump(2, "loop")
label("error")
emit(i(43, s7, a0, 12), i(43, s7, v0, 16), i(43, s7, t4, 20))
emit(i(9, 0, v1, 1), i(43, s7, v1, 8))
label("halt")
jump(2, "halt")
label("probe")
for n, reg in enumerate(live, 1):
    emit(i(9, a1, reg, n))
emit(r(a0, 0, v1, 0x21))
emit(i(35, a0, v0, 0), 0)
branch(5, v0, t4, "error")
branch(5, a0, v1, "error")
for n, reg in enumerate(live, 1):
    emit(i(9, a1, v1, n))
    branch(5, reg, v1, "error")
emit(r(ra, 0, 0, 8), 0)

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
