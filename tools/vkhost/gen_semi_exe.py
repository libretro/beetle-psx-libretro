#!/usr/bin/env python3
"""PS-X EXE for tools/vkhost/sync_lanes.sh: every semi-transparency mode
under every mask setting, each frame at 320x240.

A 16x16 15bpp texture at (640,0) has texels with and without bit 15. A
stripe drawn with the mask bit set crosses the rows. Each of the 16 cells
(mode across, GP0(E6h) mask setting down) holds three overlapping flat
triangles, a Gouraud triangle and two textured quads (modulated and raw),
so one pass mixes fixed-function blends and feedback reads.

  batches  each cell also holds a run of flat primitives in one state:
           three triangles apart from each other, one over two of them,
           two with an edge in common that lie on the same side of it,
           and a quad. A renderer that draws feedback triangles together
           when they cannot cover the same pixel may join the first
           three and the quad's halves, and nothing else
  late     nothing is drawn for the first ten vertical blanks
usage: gen_semi_exe.py out.exe [batches] [late]"""
import struct, sys
BATCHES = 'batches' in sys.argv[2:]
LATE = 'late' in sys.argv[2:]
BASE = 0xA0010000
GP0, I_STAT = 0x1F801810, 0x1F801070
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def andi(rt, rs, imm):  return (0xC << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
ZERO, T0, T1, T4, S1, S5 = 0, 8, 9, 12, 17, 21
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
def branch_back(target): emit(beq(T0, ZERO, ((target - here() - 4) >> 2) & 0xffff)); emit(0)
def gp0(v): li32(T0, v & 0xffffffff); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def cmd(v):
    """A command's first word, once GPUSTAT bit 26 says one is taken."""
    top = here()
    emit(lw(T1, S1, 4)); emit(0)
    li32(T0, 1 << 26); emit(and_(T0, T1, T0))
    branch_back(top)
    gp0(v)
def xy(x, y): return ((y & 0xffff) << 16) | (x & 0xffff)

li32(S1, GP0)
gp1(0x00000000); gp1(0x03000000); gp1(0x08000001); gp1(0x05000000)
gp1(0x06000000 | (0x260 + 320 * 8) << 12 | 0x260)
gp1(0x07000000 | (0x10 + 240) << 10 | 0x10)
cmd(0xE1000000); cmd(0xE3000000); cmd(0xE4000000 | (239 << 10) | 319)
cmd(0xE5000000); cmd(0xE6000000)
cmd(0x01000000); cmd(0xA0000000); gp0(xy(640, 0)); gp0(xy(16, 16))
for y in range(16):
    for x in range(0, 16, 2):
        px = []
        for xx in (x, x + 1):
            c = ((xx * 2) & 31) | (((y * 2) & 31) << 5) | ((((xx + y) * 3) & 31) << 10)
            if (xx ^ y) & 4:
                c |= 0x8000
            px.append(c or 1)
        gp0(px[0] | (px[1] << 16))
emit(addiu(S5, ZERO, 0))

if LATE:
    li32(T4, I_STAT)
    for i in range(10):
        emit(sw(ZERO, T4, 0))
        vb = here()
        emit(lw(T0, T4, 0)); emit(0); emit(andi(T0, T0, 1))
        branch_back(vb)
frame = here()
cmd(0xE6000000)
cmd(0x02404850); gp0(xy(0, 0)); gp0(xy(320, 240))
cmd(0xE6000001)
cmd(0x60206080); gp0(xy(0, 100)); gp0(xy(320, 24))
for mode in range(4):
    for mask in range(4):
        ox, oy = 8 + mode * 78, 8 + mask * 56
        page = 10 | (mode << 5) | (2 << 7)
        cmd(0xE6000000 | mask)
        cmd(0xE1000000 | page)
        for k in range(3):
            cmd(0x22202020 | (0x30 + 0x40 * k) << (8 * k))
            gp0(xy(ox + 6 * k, oy)); gp0(xy(ox + 40 + 6 * k, oy + 4))
            gp0(xy(ox + 10 + 6 * k, oy + 40))
        cmd(0x32F01010); gp0(xy(ox + 20, oy + 2))
        gp0(0x0010F010); gp0(xy(ox + 70, oy + 20))
        gp0(0x001010F0); gp0(xy(ox + 24, oy + 48))
        for k in range(2):
            x0, y0 = ox + 30 + 8 * k, oy + 10 + 6 * k
            cmd(0x2E808080 if k == 0 else 0x2F000000)
            gp0(xy(x0, y0)); gp0(0)
            gp0(xy(x0 + 32, y0)); gp0((page << 16) | 15)
            gp0(xy(x0, y0 + 32)); gp0(15 << 8)
            gp0(xy(x0 + 32, y0 + 32)); gp0((15 << 8) | 15)
        if BATCHES:
            bx, by = ox, oy + 42
            def tri(c, a, b, d):
                cmd(0x22000000 | c); gp0(xy(*a)); gp0(xy(*b)); gp0(xy(*d))
            for k in range(3):
                tri(0x306090, (bx + 12 * k, by), (bx + 12 * k + 9, by), (bx + 12 * k, by + 9))
            tri(0x903060, (bx + 4, by + 2), (bx + 20, by + 2), (bx + 12, by + 10))
            tri(0x609030, (bx + 40, by), (bx + 56, by), (bx + 48, by + 12))
            tri(0x609030, (bx + 40, by), (bx + 56, by), (bx + 48, by + 6))
            cmd(0x2A804020); gp0(xy(bx + 60, by)); gp0(xy(bx + 74, by + 1))
            gp0(xy(bx + 61, by + 12)); gp0(xy(bx + 75, by + 13))
li32(T4, I_STAT); emit(sw(ZERO, T4, 0))
vb = here()
emit(lw(T0, T4, 0)); emit(0); emit(andi(T0, T0, 1))
branch_back(vb)
emit(addiu(S5, S5, 1)); emit(j(frame)); emit(0)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
