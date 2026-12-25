#!/usr/bin/env python3
"""Divisions by zero that a compiler's check follows (div, bnez over a break
7, and for a signed one the test for 0x80000000 / -1 over a break 6). The
divisor comes from memory. A handler at 0x80000080 returns past the break, so
the quotient and remainder read after the check are the console's: -1, or 1
for a negative dividend, or 0xffffffff without a sign, and the dividend.

Result and error words follow lightrec_host's selfcheck convention; on
error +12 holds the failing check, +16 the value seen."""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
zero, v0, v1, a0, a1, t0, t1, t2, s0, s1, s6, s7, ra = (
    0, 2, 3, 4, 5, 8, 9, 10, 16, 17, 22, 23, 31)
VALUES = 0x80100000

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

def store(addr, value):
    li(a0, addr)
    li(t0, value)
    emit(i(43, a0, t0, 0))

def divide(step, signed, a, b, lo, hi):
    """a / b, both from memory, with the check of the compiler"""
    li(a1, VALUES + 8 * step)
    emit(i(35, a1, s1, 0), i(35, a1, s6, 4), 0)
    emit(r(s1, s6, 0, 0x1a if signed else 0x1b))
    emit(i(5, s6, 0, 2), 0, 0x0007000d)
    if signed:
        emit(0x2401ffff, i(5, s6, 1, 4), 0x3c018000)
        emit(i(5, s1, 1, 2), 0, 0x0006000d)
    emit(r(0, 0, v0, 0x12), r(0, 0, a0, 0x10))
    emit(i(9, 0, v1, step))
    li(t1, lo)
    branch(5, v0, t1, "error")
    emit(r(a0, 0, v0, 0x21))
    li(t1, hi)
    branch(5, v0, t1, "error")

CASES = (
    (1, 1000, 7, 142, 6),
    (1, 0xfffffc18, 7, 0xffffff72, 0xfffffffa),
    (1, 1000, 0, 0xffffffff, 1000),
    (1, 0xfffffc18, 0, 1, 0xfffffc18),
    (1, 0, 0, 0xffffffff, 0),
    (0, 1000, 7, 142, 6),
    (0, 0xfffffc18, 0, 0xffffffff, 0xfffffc18),
    (0, 0, 0, 0xffffffff, 0),
)

li(s7, 0x800f0000)
emit(0x40806000, 0)                 # mtc0 $zero, SR: RAM's vectors
# the handler: past the break and back
for n, word in enumerate((
        0x401a7000,                 # mfc0 $k0, EPC
        0,
        i(9, 26, 26, 4),
        0x03400008,                 # jr $k0
        0x42000010)):               # rfe
    store(0x80000080 + 4 * n, word)
for n, (signed, a, b, lo, hi) in enumerate(CASES):
    store(VALUES + 8 * n, a)
    store(VALUES + 8 * n + 4, b)

label("loop")
for n, case in enumerate(CASES):
    divide(n, *case)

emit(i(35, s7, s0, 4), 0)
emit(i(9, s0, s0, 1), i(43, s7, s0, 4))
jump(2, "loop")

label("error")
emit(i(43, s7, v1, 12), i(43, s7, v0, 16))
emit(i(9, 0, v1, 1), i(43, s7, v1, 8))
label("halt")
jump(2, "halt")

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
