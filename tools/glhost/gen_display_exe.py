#!/usr/bin/env python3
"""PS-X EXE for display_lanes.sh: VRAM full of a picture that is nowhere the
same twice, shown in one random way after another (GP1 05h to 08h), each for
some six frames: from any place in VRAM, over its edges too, 256 to 640
wide, with ranges wider and narrower than the picture; kinds, joined by +:
  lace (480 lines), rgb24, range (narrower and wider horizontal and vertical
  ranges), pal (PAL's timing, up to 288 lines), stay (one way alone, and for
  good: the first with the lace and rgb24 asked for), drawn (triangles are
  drawn all over VRAM before each, so that the GPU's picture is newer than
  the words that were sent).
usage: gen_display_exe.py out.exe <kinds> [seed]   (SHOW=1 prints the ways)"""
import os, random, struct, sys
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

def upload_all():
    """1024x512 pixels of xorshift noise"""
    wait_ready()
    gp0(0xA0000000); gp0(xy(0, 0)); gp0(xy(0, 0))        # 0: the whole width and height
    li32(T1, 0x2545F491); li32(S2, 1024 * 512 // 2)
    top = here()
    for op, n in ((0, 13), (2, 17), (0, 5)):
        emit((T1 << 16) | (T2 << 11) | (n << 6) | op)
        emit((T1 << 21) | (T2 << 16) | (T1 << 11) | 0x26)
    emit(sw(T1, S1, 0))
    emit(addiu(S2, S2, -1))
    emit(bne(S2, ZERO, (top - here() - 4) >> 2)); emit(NOP)
upload_all()
wait_ready()
R = random.randrange
opts = set(KIND.split('+'))
start = here()
for i in range(12):
    if 'drawn' in opts:
        for _ in range(40):
            wait_ready()
            x, y, w, h = R(960), R(448), R(8, 64), R(8, 64)
            gp0(0x30000000 | R(1 << 24)); gp0(xy(x, y)); gp0(R(1 << 24)); gp0(xy(x + w, y)); gp0(R(1 << 24)); gp0(xy(x, y + h))
    hres = R(5)
    lace = R(2) if 'lace' in opts else 0
    rgb = R(2) if 'rgb24' in opts else 0
    mode = (0x40 if hres == 4 else hres) | (0x24 if lace else 0) | (rgb << 4)
    x, y = R(1024), R(512)
    if R(2): x, y = x & 0x3c0, y & 0x100
    x0, x1 = 0x260, 0x260 + 320 * 8
    y0, y1 = 0x10, 0x100
    if 'pal' in opts: mode |= 8; y0, y1 = 0x23, 0x123
    if 'range' in opts and R(4):
        x0 += R(-60, 200); x1 += R(-300, 100); y0 += R(-10, 40); y1 += R(-60, 1)
    if os.environ.get('SHOW'): print(i, 'mode %02x hres %d lace %d rgb %d at %d,%d h %x-%x v %d-%d' % (mode, hres, lace, rgb, x, y, x0, x1, y0, y1), file=sys.stderr)
    if 'stay' in opts and (('lace' in opts and not lace) or ('rgb24' in opts and not rgb)): continue
    gp1(0x08000000 | mode); gp1(0x05000000 | (y << 10) | x)
    gp1(0x06000000 | (x1 << 12) | x0); gp1(0x07000000 | (y1 << 10) | y0)
    li32(S2, 300000)
    w = here()
    emit(addiu(S2, S2, -1)); emit(bne(S2, ZERO, (w - here() - 4) >> 2)); emit(NOP)
    if 'stay' in opts:
        emit(j(here() - 8)); emit(NOP)
        break
emit(j(start)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
