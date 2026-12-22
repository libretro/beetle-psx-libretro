#!/usr/bin/env python3
"""Builds the PS-X EXE for the kept scanout lanes (keep_lanes.sh).

Shows a still picture: the 320x240 display area at (0,0) filled grey with
a red box. Then one pass a frame (paced by the VBlank bit of I_STAT)
writes VRAM in a colour that steps with the pass, by the ways named after
the output path:

  draw    a flat quad over (310,230)-(329,249) with the drawing area
          (319,239)-(639,479): one pixel of it, the display's last, is
          inside the display area
  tri     the same with a flat triangle, which the renderer takes by
          another way than a quad
  fill    GP0(02h) over (0,224)-(15,239), the display's bottom left
  copy    a flat quad drawn at (600,300) with the drawing area around it,
          then GP0(80h) of it to (100,100)
  upload  GP0(A0h) of 16x16 pixels to (200,100)
  beside  every one of those ways, none of them inside the display area:
          quads with the drawing area (320,0)-(639,239), one of them at
          (100,100) and so clipped away, and with the drawing area
          (0,240)-(319,479), where a triangle is drawn too; a fill at (320,240); a copy to (336,240); an
          upload to (352,240). The display area's neighbours on both sides
          are written every frame and the picture stands
  plain   a flat quad at (40,40) inside the display area, with the
          drawing area all of VRAM as it was set before the first pass:
          nothing but the quad says VRAM was written
  touch   a fill of (0,0)-(15,15) in the colour it has: nothing to see,
          and a write inside the display area every frame

usage: gen_keep_exe.py out.exe [draw] [tri] [fill] [copy] [upload] [beside] [plain] [touch]"""
import struct, sys
BASE = 0xA0010000
GP0 = 0x1F801810
I_STAT = 0x1F801070
MODES = sys.argv[2:]
for m in MODES:
    if m not in ('draw', 'tri', 'fill', 'copy', 'upload', 'beside', 'plain', 'touch'):
        sys.exit('gen_keep_exe.py: unknown way "%s"' % m)
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def andi(rt, rs, imm):  return (0xC << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def or_(rd, rs, rt):    return (rs << 21) | (rt << 16) | (rd << 11) | 0x25
def sll(rd, rt, sa):    return (rt << 16) | (rd << 11) | (sa << 6)
def srl(rd, rt, sa):    return (rt << 16) | (rd << 11) | (sa << 6) | 2
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T2, T3, T4, T5, T6 = 0, 8, 9, 10, 11, 12, 13, 14
S0, S1, S3 = 16, 17, 19
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
def wait_bit(bit):
    """GPUSTAT bit 26: ready for a command; bit 28: ready for data."""
    li32(T3, 1 << bit)
    w = here()
    emit(lw(T1, S1, 4)); emit(NOP)
    emit(and_(T1, T1, T3))
    emit(beq(T1, ZERO, (w - here() - 4) >> 2)); emit(NOP)
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x
def area(x0, y0, x1, y1):
    wait_bit(26)
    gp0(0xE3000000 | (y0 << 10) | x0)
    gp0(0xE4000000 | (y1 << 10) | x1)
def quad(x, y, w, h):
    """Flat, in the pass's colour (T4)."""
    wait_bit(26)
    li32(T0, 0x28000000); emit(or_(T0, T0, T4)); emit(sw(T0, S1, 0))
    gp0(xy(x, y)); gp0(xy(x + w, y)); gp0(xy(x, y + h)); gp0(xy(x + w, y + h))
def tri(x, y, w, h):
    wait_bit(26)
    li32(T0, 0x20000000); emit(or_(T0, T0, T4)); emit(sw(T0, S1, 0))
    gp0(xy(x, y)); gp0(xy(x + w, y + h)); gp0(xy(x, y + h))
def fill(x, y):
    wait_bit(26)
    li32(T0, 0x02000000); emit(or_(T0, T0, T4)); emit(sw(T0, S1, 0))
    gp0(xy(x, y)); gp0(xy(16, 16))
def copy(sx, sy, dx, dy):
    wait_bit(26)
    gp0(0x80000000); gp0(xy(sx, sy)); gp0(xy(dx, dy)); gp0(xy(16, 16))
def upload(x, y):
    """16x16 pixels of the pass's colour, as 15 bpp words (T5)."""
    wait_bit(26)
    gp0(0xA0000000); gp0(xy(x, y)); gp0(xy(16, 16))
    emit(addiu(T2, ZERO, 0)); emit(addiu(T6, ZERO, 128))
    loop = here()
    wait_bit(28)
    emit(sw(T5, S1, 0))
    emit(addiu(T2, T2, 1))
    emit(bne(T2, T6, (loop - here() - 4) >> 2)); emit(NOP)

li32(S1, GP0)
li32(S3, I_STAT)
gp1(0x00000000)                        # reset
gp1(0x08000001)                        # 320x240 NTSC
gp1(0x06000000 | 0x260 | (0xC60 << 12))
gp1(0x07000000 | 16 | (256 << 10))
gp1(0x05000000)                        # display at (0,0)
gp1(0x03000000)                        # display on
gp0(0xE1000000 | (1 << 10))            # drawing to the display area allowed
gp0(0xE3000000)
gp0(0xE4000000 | (511 << 10) | 1023)
gp0(0xE5000000)
gp0(0xE6000000)
wait_bit(26)
gp0(0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))        # the still picture
wait_bit(26)
gp0(0x020000FF); gp0(xy(96, 32)); gp0(xy(128, 48))       # with a red box in it

emit(addiu(S0, ZERO, 0))                                 # pass
loop = here()
# One pass a frame: acknowledge VBlank, then wait for the next one.
li32(T0, 0xFFFFFFFE); emit(sw(T0, S3, 0))
vb = here()
emit(lw(T1, S3, 0)); emit(NOP)
emit(andi(T1, T1, 1))
emit(beq(T1, ZERO, (vb - here() - 4) >> 2)); emit(NOP)
emit(addiu(S0, S0, 1))
# Colour 8q+7 in red and green, q the pass & 31: T4 as 24 bpp, T5 as two
# 15 bpp pixels.
emit(andi(T4, S0, 31))
emit(sll(T5, T4, 5)); emit(or_(T5, T5, T4))
emit(sll(T6, T5, 16)); emit(or_(T5, T5, T6))
emit(sll(T4, T4, 3)); emit(ori(T4, T4, 7))
emit(sll(T6, T4, 8)); emit(or_(T4, T4, T6))
if 'touch' in MODES:
    wait_bit(26)
    gp0(0x02404040); gp0(xy(0, 0)); gp0(xy(16, 16))
if 'plain' in MODES:
    quad(40, 40, 32, 32)
if 'draw' in MODES:
    area(319, 239, 639, 479)
    quad(310, 230, 20, 20)
if 'tri' in MODES:
    area(319, 239, 639, 479)
    tri(310, 200, 40, 40)
if 'fill' in MODES:
    fill(0, 224)
if 'copy' in MODES:
    area(592, 296, 623, 327)
    quad(600, 300, 16, 16)
    copy(600, 300, 100, 100)
if 'upload' in MODES:
    upload(200, 100)
if 'beside' in MODES:
    area(320, 0, 639, 239)
    quad(330, 10, 16, 16)
    quad(100, 100, 16, 16)
    area(0, 240, 319, 479)
    quad(10, 250, 16, 16)
    tri(10, 270, 16, 16)
    fill(320, 240)
    copy(330, 10, 336, 240)
    upload(352, 240)
emit(j(loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA00ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
