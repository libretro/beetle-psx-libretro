#!/usr/bin/env python3
"""Check a RAM read after one guarded store visits RAM, scratchpad and fallback.

The known RAM canary and the dynamically selected store are separate.
A successful guarded store must leave both the saved value in RAM and the
native registers needed by its continuation intact, the store's own base
register among them (the wrapper path takes JIT_R1, where it can live).

Result and error words follow lightrec_host's selfcheck convention.
"""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
live = (8, 9, 10, 11)
v0, v1, a0, a1, a2, s6, s7, ra = 2, 3, 4, 5, 6, 22, 23, 31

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

def address(target, n):
    if n == 0:
        li(target, 0x80140000)
    elif n == 1:
        li(target, 0x1f800200)
    elif n == 2:
        li(target, 0x80340000)
    else:
        li(target, 0x1f801dc0)

li(s7, 0x800f0000)
emit(i(9, 0, s6, 1))
label("loop")
# Exercise each unknown address from the same store sites.
emit(i(12, s6, a2, 3))
for n in range(3):
    branch(4, a2, 0, f"addr{n}", i(9, a2, a2, -1))
address(a0, 3)
jump(2, "run")
for n in range(3):
    label(f"addr{n}")
    address(a0, n)
    jump(2, "run")
label("run")
emit(i(9, s6, a1, 0))
jump(3, "probe")
# Progress and sum for the host's selfcheck.
emit(i(43, s7, s6, 4), i(9, s6, s6, 1))
jump(2, "loop")
label("error")
emit(i(43, s7, a0, 12), i(43, s7, a1, 16), i(43, s7, v0, 20))
emit(i(9, 0, v0, 1), i(43, s7, v0, 8))
label("halt")
jump(2, "halt")
label("probe")
for n, reg in enumerate(live, 1):
    emit(i(9, a1, reg, n))
li(v1, 0x80160000)
emit(i(43, v1, a1, 0))
emit(r(a0, 0, 12, 0x21))
emit(i(43, a0, a1, 0))
branch(5, a0, 12, "error")
emit(i(35, v1, v0, 0), 0)
branch(5, a1, v0, "error")
for n, reg in enumerate(live, 1):
    emit(i(9, a1, v0, n))
    branch(5, reg, v0, "error")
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
