#!/usr/bin/env python3
"""DMA channels started with their DPCR enable bit off stay pending while
the CPU keeps running, and run once the bit is set (ps1-tests dma/dpcr
and dma/otc-test, testOtcStandardWithMasterDisabled):

  1. OTC (channel 6, start-immediately): the table is left alone while
     disabled, written once enabled.
  2. GPU block mode (channel 2, to GP0): no transfer and no CPU halt while
     disabled, the transfer completes once enabled.

Each pending check polls CHCR a while and wants the start bit still set;
a CPU halted on a channel that cannot run never comes back to count.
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
DMA = 0x1f801080
DPCR = 0x1f8010f0
GP0 = 0x1f801810
OT = 0x80100000
PKT = 0x80100100
POLLS = 2000
WAIT = 200000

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

def expect_word(step, addr, want):
    emit(i(9, 0, v1, step))
    li(a0, addr)
    emit(i(35, a0, v0, 0), 0)
    li(t1, want)
    branch(5, v0, t1, "error")

def pending(step, ch):
    """CHCR's start bit still set after POLLS reads"""
    emit(i(9, 0, v1, step))
    li(a1, DMA + 0x10 * ch + 8)
    li(t2, POLLS)
    label("pend%d" % step)
    emit(i(35, a1, v0, 0), 0)
    li(t1, 1 << 24)
    emit(r(v0, t1, t0, 0x24))
    branch(4, t0, 0, "error")
    emit(i(9, t2, t2, -1))
    branch(5, t2, 0, "pend%d" % step)

def completes(step, ch):
    """CHCR's start bit clear within WAIT reads"""
    emit(i(9, 0, v1, step))
    li(a1, DMA + 0x10 * ch + 8)
    li(t2, WAIT)
    label("done%d" % step)
    emit(i(35, a1, v0, 0), 0)
    li(t1, 1 << 24)
    emit(r(v0, t1, t0, 0x24))
    branch(4, t0, 0, "ok%d" % step)
    emit(i(9, t2, t2, -1))
    branch(5, t2, 0, "done%d" % step)
    jump(2, "error")
    label("ok%d" % step)

li(s7, 0x800f0000)
store(GP0 + 4, 0x00000000)          # GP1(00h) reset
store(GP0 + 4, 0x04000002)          # GP1(04h) DMA to GP0

label("loop")
store(DPCR, 0x00000000)
# 1: OTC, disabled
for n, word in enumerate((0x11111111, 0x22222222, 0x33333333, 0x44444444)):
    store(OT + 4 * n, word)
store(DMA + 0x60, OT + 12)
store(DMA + 0x64, 4)
store(DMA + 0x68, 0x11000002)
pending(1, 6)
expect_word(2, OT + 12, 0x44444444)
expect_word(3, OT + 0, 0x11111111)
# enabled: the pending table is written
store(DPCR, 0x08000000)
completes(4, 6)
expect_word(5, OT + 12, (OT + 8) & 0xffffff)
expect_word(6, OT + 0, 0x00ffffff)

# 2: GPU block mode, disabled: four GP0 NOPs
for n in range(4):
    store(PKT + 4 * n, 0)
store(DMA + 0x20, PKT)
store(DMA + 0x24, (1 << 16) | 4)
store(DMA + 0x28, 0x01000201)
pending(7, 2)
store(DPCR, 0x08000800)
completes(8, 2)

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
