#!/usr/bin/env python3
"""GPUSTAT's draw mode bits after GP0(E1h) writes and textured polygons,
with GP1(09h) "allow texture disable" on and off: the ten checks of
ps1-tests gpu/gp0-e1 (all pass on hardware), in its order, and one more
for a polygon's texpage with the allow flag off, which writes the same
bit 11 through the same gate as E1h.

Every GP0 command waits for the GPU to be idle, so the status read is the
state after the command. Result and error words follow lightrec_host's
selfcheck convention; on error +12 holds the failing check, +16 the
status bits seen (tools/gpu_thread/e1.sh)."""
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
zero, v0, v1, a0, a1, t0, t1, s6, s7, ra = 0, 2, 3, 4, 5, 8, 9, 22, 23, 31
GP0 = 0x1f801810
E1_MASK = 0x87ff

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

def gp0(word):
    li(a1, word)
    jump(3, "gp0")

def gp1(word):
    li(a1, word)
    emit(i(43, s6, a1, 4))

def polygon(tpage):
    """POLY_FT4: 32x32, UV 0..255, CLUT 0, the texpage as given; the
    packet is written whole (a partial one keeps the GPU busy)"""
    jump(3, "idle")
    for word in (0x2c808080, 0x00000000, 0x00000000, 0x00200000,
                 (tpage << 16) | 0x00ff, 0x00000020, 0x0000ff00,
                 0x00200020, 0x0000ffff):
        li(a1, word)
        emit(i(43, s6, a1, 0))
    jump(3, "idle")

def check(step, mask, want):
    """GPUSTAT & mask == want"""
    emit(i(9, 0, v1, step))
    emit(i(35, s6, v0, 4), 0)
    li(t1, mask)
    emit(r(v0, t1, v0, 0x24))
    li(t1, want)
    branch(5, v0, t1, "error")

li(s7, 0x800f0000)
li(s6, GP0)
gp1(0x00000000)
label("loop")
# testWriteZerosToE1
gp1(0x09000000); gp0(0xe1000000); check(1, E1_MASK, 0x0000)
# testWriteOnesToE1
gp1(0x09000000); gp0(0xe1000fff); check(2, E1_MASK, 0x07ff)
# testWriteOnesToE1WithTextureDisable
gp1(0x09000001); gp0(0xe1000fff); check(3, E1_MASK, 0x87ff)
# testTexturedPolygons
gp1(0x09000000); gp0(0xe1000000); polygon(0xffff); check(4, E1_MASK, 0x01ff)
# testTexturedPolygonsTextureDisable
gp1(0x09000001); gp0(0xe1000000); polygon(0xffff); check(5, E1_MASK, 0x81ff)
# testTexturedPolygonsDoesNotChangeOtherBits
gp1(0x09000001); gp0(0xe1000fff); polygon(0x0000); check(6, E1_MASK, 0x0600)
# testTextureDisableBitIsIgnoredWhenNotAllowed
gp1(0x09000000); gp0(0xe1000800); check(7, 0x8000, 0)
# testTextureDisableBitIsWrittenWhenAllowed
gp1(0x09000001); gp0(0xe1000800); check(8, 0x8000, 0x8000)
# testUnsetAllowTextureDisablePreservesBit
gp1(0x09000001); gp0(0xe1000800); gp1(0x09000000); check(9, 0x8000, 0x8000)
# testUnsetAllowTextureDisableClearsBitAfterWrite
gp1(0x09000001); gp0(0xe1000800); gp1(0x09000000); gp0(0xe1000000)
check(10, 0x8000, 0)
# a polygon's texpage through the same gate
gp1(0x09000001); gp0(0xe1000800); gp1(0x09000000); polygon(0x0800)
check(11, 0x8000, 0)

emit(i(35, s7, t0, 4), 0)
emit(i(9, t0, t0, 1), i(43, s7, t0, 4))
jump(2, "loop")

# one GP0 word, the GPU idle (GPUSTAT bit 26) before and after
label("gp0")
li(t1, 1 << 26)
label("wait0")
emit(i(35, s6, t0, 4), 0)
emit(r(t0, t1, t0, 0x24))
branch(4, t0, 0, "wait0")
emit(i(43, s6, a1, 0))
label("idle")
li(t1, 1 << 26)
label("wait1")
emit(i(35, s6, t0, 4), 0)
emit(r(t0, t1, t0, 0x24))
branch(4, t0, 0, "wait1")
emit(r(ra, 0, 0, 8), 0)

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
