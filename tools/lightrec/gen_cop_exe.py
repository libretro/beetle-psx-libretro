#!/usr/bin/env python3
"""LWC2 and SWC2 with COP2 disabled in SR raise Coprocessor Unusable
(CAUSE.ExcCode 11, CE 2) before the address is looked at, and neither the
word in memory nor the GTE register moves. With COP2 enabled the same
SWC2 stores. ps1-tests cpu/cop testSwc2Disabled on hardware; LWC2 as
LWC0/1/3 and the architecture.

The program installs its own handler at 0x80000080. Run it with Beetle's
interpreter (cpu mode "disabled"): lightrec does not model the
coprocessor usable bits. Result and error words follow lightrec_host's
selfcheck convention; on error +12 holds the failing step, +16 the CAUSE
or value seen."""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
zero, v0, v1, a0, t0, t1, s0, s6, s7, k0, k1 = 0, 2, 3, 4, 8, 9, 16, 22, 23, 26, 27
CANARY = 0x80140000
C_MEM = 0x13572468
K_GTE = 0x2468ace0
SR_COP2 = 0x40000000
CAUSE_COPU2 = (2 << 28) | (11 << 2)

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(rs, rt, rd, fn):
    return rs << 21 | rt << 16 | rd << 11 | fn

def mtc0(rt, rd):
    return 0x10 << 26 | 4 << 21 | rt << 16 | rd << 11

def mfc0(rt, rd):
    return 0x10 << 26 | rt << 16 | rd << 11

def mtc2(rt, rd):
    return 0x12 << 26 | 4 << 21 | rt << 16 | rd << 11

def mfc2(rt, rd):
    return 0x12 << 26 | rt << 16 | rd << 11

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

# handler: +0x20 the last CAUSE, +0x24 exceptions taken; resume after
# the faulting instruction (never in a delay slot here)
handler = [
    i(15, 0, k1, 0x800f),
    mfc0(k0, 13), 0,
    i(43, k1, k0, 0x20),
    i(35, k1, k0, 0x24), 0,
    i(9, k0, k0, 1),
    i(43, k1, k0, 0x24),
    mfc0(k0, 14), 0,
    i(9, k0, k0, 4),
    r(k0, 0, 0, 8),
    0x42000010,                 # rfe
]

emit(mtc0(zero, 12), 0)
li(s7, 0x800f0000)
li(a0, 0x80000080)
for n, word in enumerate(handler):
    li(t0, word)
    emit(i(43, a0, t0, 4 * n))
li(a0, CANARY)

label("loop")
li(t0, SR_COP2)
emit(mtc0(t0, 12), 0)
li(t0, K_GTE)
emit(mtc2(t0, 25), 0, 0)
li(t0, C_MEM)
emit(i(43, a0, t0, 0))
emit(mtc0(zero, 12), 0)

# 1: SWC2, aligned
emit(i(35, s7, s0, 0x24), 0)
emit(i(9, 0, v1, 1))
emit(i(58, a0, 25, 0))
jump(3, "expect_copu")
# 2: SWC2, misaligned: Coprocessor Unusable, not an address error
emit(i(9, 0, v1, 2))
emit(i(58, a0, 25, 1))
jump(3, "expect_copu")
# 3: LWC2
emit(i(9, 0, v1, 3))
emit(i(50, a0, 25, 0))
jump(3, "expect_copu")
# memory and the GTE register as they were
emit(i(9, 0, v1, 4))
emit(i(35, a0, v0, 0), 0)
li(t1, C_MEM)
branch(5, v0, t1, "error")
li(t0, SR_COP2)
emit(mtc0(t0, 12), 0)
emit(i(9, 0, v1, 5))
emit(mfc2(v0, 25), 0)
li(t1, K_GTE)
branch(5, v0, t1, "error")
# 6: enabled, SWC2 stores and raises nothing
emit(i(9, 0, v1, 6))
emit(i(58, a0, 25, 0))
emit(i(35, a0, v0, 0), 0)
branch(5, v0, t1, "error")
emit(i(35, s7, v0, 0x24), 0)
branch(5, v0, s0, "error")

emit(i(35, s7, s6, 4), 0)
emit(i(9, s6, s6, 1), i(43, s7, s6, 4))
jump(2, "loop")

# one more exception since s0, its CAUSE Coprocessor Unusable on COP2
label("expect_copu")
emit(i(9, s0, s0, 1))
emit(i(35, s7, v0, 0x24), 0)
branch(5, v0, s0, "error")
emit(i(35, s7, v0, 0x20), 0)
li(t1, 0x3000007c)
emit(r(v0, t1, v0, 0x24))
li(t1, CAUSE_COPU2)
branch(5, v0, t1, "error")
emit(r(31, 0, 0, 8), 0)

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
