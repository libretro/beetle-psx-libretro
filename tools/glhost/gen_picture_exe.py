#!/usr/bin/env python3
"""Builds the PS-X EXE for what is drawn from a picture drawn earlier
(filter_lanes.sh, msaa_lanes.sh and color_lanes.sh). Drawn once, on a white
screen, all as raw 16-bit textures:

(16,16)   a white triangle drawn on colour 0, which is transparent: with or
          without multi-sampling nothing of it is seen on the white
(160,16)  64x64 of small drawn rectangles at their own size, and
(240,16)  the same from a VRAM copy of it
(16,144)  a 32x32 uploaded texture at twice its size, and
(96,144)  the same from a VRAM copy of it
(176,144) the same from a copy that took drawn pixels along beside it
(160,80)  the uploaded texture tinted, and
(240,80)  the same from that last copy

With "fade": 16 grey bars, of 1, 3, 5... of 31, and parts of them drawn on
themselves again: rows 40-79 forty times at a shade of 127, 90-129 ten times
at 144, and 140-179 forty times at 128, which is as it is."""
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


def wait_ready():
    li32(T3, 1 << 26)
    w = here()
    emit(lw(T1, S1, 4)); emit(NOP)
    emit(and_(T1, T1, T3))
    emit(beq(T1, ZERO, (w - here() - 4) >> 2)); emit(NOP)

random.seed(1)
def level(): return random.randrange(32)
def rect(x, y, w, h, color):
    wait_ready(); gp0(0x60000000 | color); gp0(xy(x, y)); gp0(xy(w, h))
def copy(sx, sy, dx, dy, w, h):
    wait_ready(); gp0(0x80000000); gp0(xy(sx, sy)); gp0(xy(dx, dy)); gp0(xy(w, h))
def picture(x, y, size, page, texels, command=0x2D808080):
    """The texels of a page as a quad on the screen."""
    clut = 0
    wait_ready()
    gp0(command)
    for i in range(4):
        a, b = i & 1, i >> 1
        gp0(xy(x + a * size, y + b * size))
        gp0((clut if i == 0 else (0x100 | (page // 64)) if i == 1 else 0) << 16
            | (b * texels) << 8 | a * texels)

li32(S1, GP0)
gp1(0x00000000)                        # reset
gp1(0x03000000)                        # display enable
gp1(0x08000001)                        # 320x240 NTSC
gp0(0xE1000400)
gp0(0xE3000000)                        # draw area top-left
gp0(0xE4000000 | (511 << 10) | 1023)   # draw area bottom-right
gp0(0xE5000000)                        # draw offset
gp0(0xE6000000)
wait_ready()
gp0(0x02000000); gp0(xy(320, 0)); gp0(xy(704, 512))
gp0(0x02F8F8F8); gp0(xy(0, 0)); gp0(xy(320, 240))
if 'fade' in sys.argv[2:]:
    for i in range(16):
        grey = (i * 2 + 1) << 3
        rect(i * 16, 0, 16, 240, grey << 16 | grey << 8 | grey)
    for shade, y, times in ((127, 40, 40), (144, 90, 10), (128, 140, 40)):
        for k in range(times):
            wait_ready()
            gp0(0x2C000000 | shade << 16 | shade << 8 | shade)
            for i in range(4):
                gp0(xy((i & 1) * 255, y + (i >> 1) * 40))
                gp0(((0x100 << 16) if i == 1 else 0) | (y + (i >> 1) * 40) << 8 | (i & 1) * 255)
    loop = here()                      # (and nothing of the other scene)
    emit(j(loop)); emit(NOP)
wait_ready()
gp0(0x20F8F8F8); gp0(xy(520, 8)); gp0(xy(624, 30)); gp0(xy(532, 120))
for y in range(0, 64, 2):
    for x in range(0, 64, 2):
        rect(640 + x, y, 2, 2, level() << 19 | level() << 11 | level() << 3 | 8)
copy(640, 0, 704, 0, 64, 64)
wait_ready()
gp0(0xA0000000); gp0(xy(768, 0)); gp0(xy(40, 40))
for i in range(40 * 40 // 2):
    gp0(random.randrange(1, 0x8000) | random.randrange(1, 0x8000) << 16)
copy(768, 0, 832, 0, 40, 40)
rect(808, 0, 8, 40, 0xF800)
copy(768, 0, 897, 0, 48, 40)            # (the texels do not line up)
copy(897, 0, 960, 0, 48, 40)
picture(16, 16, 128, 512, 128)
picture(160, 16, 64, 640, 64)
picture(240, 16, 64, 704, 64)
picture(16, 144, 64, 768, 32)
picture(96, 144, 64, 832, 32)
picture(176, 144, 64, 960, 32)
picture(160, 80, 64, 768, 32, 0x2C5A9070)
picture(240, 80, 64, 960, 32, 0x2C5A9070)
loop = here()
emit(j(loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
