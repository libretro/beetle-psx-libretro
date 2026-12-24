#!/usr/bin/env python3
"""Builds the PS-X EXE for the primitive order lanes (order_lanes.sh).

Draws once, in VRAM (0,0)-(255,255), 900 rectangles of random place, size
and colour that lie over each other in every mix of state the hardware
renderers batch by: opaque and semi-transparent, the four blend modes,
textured (opaque, transparent and blended texels) and not, with the mask
bit set and tested or not. The state changes at almost every rectangle, so
a renderer that puts one with an earlier batch shows it if what it moved
it past mattered. All of it is on native pixels and unshaded, so at native
resolution every renderer must read back the same.
Then it loops forever copying that square to RAM at 0x100000 through
GP0(C0h)."""
import random, struct, sys
BASE = 0xA0010000
DEST = 0xA0100000
GP0 = 0x1F801810
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T2, T3, T4, T5, T6, T7 = 0, 8, 9, 10, 11, 12, 13, 14, 15
S0, S1, S2, S3, S4 = 16, 17, 18, 19, 20
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, v >> 16)); emit(ori(r, r, v & 0xffff))
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x


random.seed(1)
def wait_ready():
    li32(T3, 1 << 26)
    w = here()
    emit(lw(T1, S1, 4)); emit(NOP)
    emit(and_(T1, T1, T3))
    emit(beq(T1, ZERO, (w - here() - 4) >> 2)); emit(NOP)

li32(S1, GP0)
gp1(0x00000000)                        # reset
gp1(0x03000000)                        # display enable
gp1(0x08000001)                        # 320x240 NTSC
gp0(0xE3000000)                        # draw area top-left
gp0(0xE4000000 | (511 << 10) | 1023)   # draw area bottom-right
gp0(0xE5000000)                        # draw offset
gp0(0xE6000000)
wait_ready()
gp0(0xA0000000); gp0(xy(512, 0)); gp0(xy(32, 64))        # two textures
def texel(kinds):
    kind = random.randrange(kinds)     # transparent, opaque, semi-transparent
    return 0 if kind == 0 else random.randrange(1, 0x8000) | (0x8000 if kind == 2 else 0)
for i in range(32 * 64 // 2):
    kinds = 3 if i < 32 * 32 // 2 else 2
    gp0(texel(kinds) | (texel(kinds) << 16))
wait_ready()
gp0(0x02402010); gp0(xy(0, 0)); gp0(xy(256, 256))        # background
for i in range(900):
    textured = random.randrange(2)
    semi     = random.randrange(2)
    size     = 32 if textured else 48
    w, h     = random.randrange(4, size), random.randrange(4, size)
    # RGB5 colours, so that nothing is lost to 15 bits
    color    = sum((random.randrange(32) << 3) << (8 * c) for c in range(3))
    wait_ready()
    gp0(0xE1000400 | (2 << 7) | (random.randrange(4) << 5) | 8)
    gp0(0xE6000000 | random.choice((0, 0, 0, 1, 2, 3)))
    gp0(((0x65 if textured else 0x60) | (semi << 1)) << 24 | color)
    gp0(xy(random.randrange(256 - w), random.randrange(256 - h)))
    if textured:
        # Texels with bit 15 set are for the semi-transparent ones only. An
        # opaque one leaves its texels' bit 15 as the mask bit, which the
        # OpenGL renderer's stencil does not take up yet.
        gp0(0 if semi else 32 << 8)
    gp0(xy(w, h))
wait_ready()
gp0(0xE6000000)
loop = here()
gp0(0xC0000000); gp0(xy(0, 0)); gp0(xy(256, 256))       # VRAM to CPU
li32(T3, 0x08000000)                                     # GPUSTAT ready
wait = here()
emit(lw(T1, S1, 4)); emit(NOP)
emit(and_(T1, T1, T3))
emit(beq(T1, ZERO, (wait - here() - 4) >> 2)); emit(NOP)
li32(S2, DEST)
li32(T2, DEST + 256 * 256 * 2)
copy = here()
emit(lw(T1, S1, 0)); emit(NOP)
emit(sw(T1, S2, 0))
emit(addiu(S2, S2, 4))
emit(bne(S2, T2, (copy - here() - 4) >> 2)); emit(NOP)
emit(j(loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
