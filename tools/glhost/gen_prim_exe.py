#!/usr/bin/env python3
"""PS-X EXE for prim_lanes.sh: 200 random primitives over a background, of
the kinds asked for, joined by +:
  line, quad (else triangles); axis (quads square to the screen, or half of one); gouraud;
  tex (4, 8 and 15 bits a texel), with raw, grey (neutral modulation), one
  (a texel a pixel), flipped, window; semi (a random blend each); mask (set
  and test the mask bit); dither; folded (quads whose halves lie on each
  other); apart (small ones, most of them on a grid where none touch).
The top left 256x256 of VRAM is then read into RAM at 100000h over and over.
usage: gen_prim_exe.py out.exe <kinds> [seed]"""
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


KIND = sys.argv[2]
SEED = int(sys.argv[3]) if len(sys.argv) > 3 else 1
random.seed(SEED)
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

def upload(x, y, w, h):
    """w x h halfwords of noise, none of them transparent"""
    wait_ready()
    gp0(0xA0000000); gp0(xy(x, y)); gp0(xy(w, h))
    li32(T1, 0x2545F491 ^ (x * 77)); li32(S2, w * h // 2)
    li32(T4, 0x00010001)
    top = here()
    for op, n in ((0, 13), (2, 17), (0, 5)):              # xorshift32
        emit((T1 << 16) | (T2 << 11) | (n << 6) | op)
        emit((T1 << 21) | (T2 << 16) | (T1 << 11) | 0x26)
    emit((T1 << 21) | (T4 << 16) | (T2 << 11) | 0x25)     # or
    emit(sw(T2, S1, 0))
    emit(addiu(S2, S2, -1))
    emit(bne(S2, ZERO, (top - here() - 4) >> 2)); emit(NOP)
upload(512, 0, 256, 256)
upload(0, 480, 256, 1)
wait_ready()
gp0(0x02402010); gp0(xy(0, 0)); gp0(xy(256, 256))        # background

R = random.randrange
def col(): return sum((R(32) << 3) << (8 * c) for c in range(3))
def col8(): return R(1 << 24)
def pt(cx, cy, r): return max(0, min(255, cx + R(-r, r + 1))), max(0, min(255, cy + R(-r, r + 1)))
opts = set(KIND.split('+'))
for i in range(200):
    wait_ready()
    depth = R(3); abr = R(4)
    tp = (abr << 5) | (depth << 7) | 8
    dith = 0x200 if 'dither' in opts else 0
    gp0(0xE1000400 | dith | tp)
    gp0(0xE2000000 | (R(1 << 20) if 'window' in opts and R(3) == 0 else 0))
    gp0(0xE6000000 | (random.choice((0, 0, 1, 2, 3)) if 'mask' in opts else 0))
    semi = R(2) if 'semi' in opts else 0
    clut = (480 << 6) | 0
    cx, cy = R(256), R(256); r = random.choice((6, 20, 60))
    if 'apart' in opts and i % 8:
        cx, cy, r = 9 + 18 * (i % 14), 9 + 18 * (i // 14), 8
    if 'line' in opts:
        g = R(2) if 'gouraud' in opts else 0
        gp0((0x40 | (g << 4) | (semi << 1)) << 24 | (col8() if 'dither' in opts else col()))
        gp0(xy(*pt(cx, cy, r)))
        if g: gp0(col())
        gp0(xy(*pt(cx, cy, r)))
        continue
    quad = 1 if 'quad' in opts else 0
    tex = 1 if 'tex' in opts else 0
    g = 1 if 'gouraud' in opts else 0
    raw = 1 if 'raw' in opts else 0
    n = 4 if quad else 3
    if 'axis' in opts:
        x0, y0 = pt(cx, cy, r); x1, y1 = min(255, x0 + R(1, 60)), min(255, y0 + R(1, 60))
        P = [(x0, y0), (x1, y0), (x0, y1), (x1, y1)]
        u0, v0 = R(190), R(190)
        if 'one' in opts: u1, v1 = u0 + x1 - x0, v0 + y1 - y0
        else: u1, v1 = R(256), R(256)
        if 'flipped' in opts and R(2): u0, u1 = u1, u0
        if 'flipped' in opts and R(2): v0, v1 = v1, v0
        T = [(u0, v0), (u1, v0), (u0, v1), (u1, v1)]
        if not quad: k = R(4); del P[k], T[k]
    else:
        P = [pt(cx, cy, r) for _ in range(n)]
        if 'folded' in opts: P[3] = pt(*P[0], 3)
        T = [(R(256), R(256)) for _ in range(n)]
    c0 = 0x808080 if tex and 'grey' in opts else col8() if 'dither' in opts else col()
    gp0((0x20 | (g << 4) | (quad << 3) | (tex << 2) | (semi << 1) | raw) << 24 | c0)
    for k in range(n):
        if g and k: gp0(col8())
        gp0(xy(*P[k]))
        if tex:
            u, v = T[k]; gp0(((clut if k == 0 else tp if k == 1 else 0) << 16) | (v << 8) | u)
gp0(0xE2000000)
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
