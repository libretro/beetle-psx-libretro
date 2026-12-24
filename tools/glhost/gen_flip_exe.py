#!/usr/bin/env python3
"""PS-X EXE for flip_lanes.sh: textured rectangles, mirrored in x, y, both
or not (GP0(E1h) bits 12 and 13), at every kind of coordinate: odd and even,
running over the page's edge, through a texture window, in 4, 8 and 15 bits
a texel. The top left 256x256 of VRAM is then read into RAM at 100000h over
and over.
usage: gen_flip_exe.py out.exe [plain]  (plain: none is mirrored)"""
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


PLAIN = 'plain' in sys.argv[2:]
random.seed(2)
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
for i in range(260):
    size  = random.randrange(4)
    depth = random.randrange(3)
    w, h  = ((random.randrange(1, 90), random.randrange(1, 90)), (1, 1), (8, 8), (16, 16))[size]
    if i % 37 == 5:
        size, w, h = 0, random.randrange(200, 256), random.randrange(100, 200)
    if size == 1:
        size, w, h = 3, 16, 16
    flip  = 0 if PLAIN else random.randrange(4)
    wait_ready()
    # (4 and 8 bits: the noise's low planes, by the palette)
    gp0(0xE1000400 | (flip << 12) | (depth << 7) | 8)
    if random.randrange(5) == 0:
        gp0(0xE2000000 | random.randrange(1 << 20))
    else:
        gp0(0xE2000000)
    gp0((0x65 | (size << 3)) << 24 | 0x808080)
    gp0(xy(random.randrange(256 - w), random.randrange(256 - h)))
    gp0((((480 << 6) | 0) << 16) | random.randrange(65536))
    if size == 0:
        gp0(xy(w, h))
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
