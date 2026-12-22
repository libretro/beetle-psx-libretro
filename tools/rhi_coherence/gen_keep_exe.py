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
  shapes  the whole picture drawn anew: a grey fill of the display area,
          then with the drawing area all of VRAM a flat triangle and a
          flat quad with slanting edges, a triangle that starts left of
          VRAM, a triangle too wide for the GPU to draw, a shaded triangle
          and a shaded quad. Nothing is textured, blended or dithered
  masked  after the shapes: a flat quad that sets the mask bit, and a
          flat quad over half of it drawn with the mask bit tested, which
          leaves the first one's pixels
  dither  the GPU dithers, which the shaded shapes show
  halves  an upload of 64x64 to (200,40), half its words after one VBlank
          and half after the next, then at once a flat quad beside it on
          the same rows
  reset   a flat quad at (40,40), then GP1(00h), which resets the GPU's
          registers, and the display set up again
  wrap    a flat quad at (40,552) with the drawing area down to row 1023:
          the GPU draws it at (40,40)
  textures  before the first pass, noise in the texture page at (640,0) and
          a CLUT of 16 and one of 256 colours, the first of each nothing;
          then every pass, on grey, polygons and sprites textured from
          it: at 4, 8 and 15 bits a texel, texels and pixels one to one,
          raw and in a colour, the sprites also flipped, across the
          page's edge and in a texture window, one that sets the mask bit
  slanted  the same page on slanting quads and a triangle, shrunk and
          enlarged, in the pass's colour (with dither: dithered)
  retexture  a sprite of the page's words 640-655, then those words
          filled with another colour, then a sprite of them again, then
          they are filled as they were; and a quad textured from the
          part of the display area it is drawn over
  slope   a slanting flat quad and nothing else, with the drawing area all
          of VRAM
  touch   a fill of (0,0)-(15,15) in the colour it has: nothing to see,
          and a write inside the display area every frame

usage: gen_keep_exe.py out.exe [draw] [tri] [fill] [copy] [upload] [beside] [plain] [shapes] [masked] [dither] [halves] [reset] [wrap] [textures]
       [slanted] [retexture] [slope] [touch]"""
import struct, sys
BASE = 0xA0010000
GP0 = 0x1F801810
I_STAT = 0x1F801070
MODES = sys.argv[2:]
for m in MODES:
    if m not in ('draw', 'tri', 'fill', 'copy', 'upload', 'beside', 'plain', 'shapes', 'masked', 'dither', 'halves', 'reset', 'wrap', 'textures', 'slanted', 'retexture', 'slope', 'touch'):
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
def xy(x, y): return ((y & 0xffff) << 16) | (x & 0xffff)
def colored(cmd):
    """A command word with the pass's colour (T4)."""
    li32(T0, cmd); emit(or_(T0, T0, T4)); emit(sw(T0, S1, 0))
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
def registers():
    gp1(0x08000001)                    # 320x240 NTSC
    gp1(0x06000000 | 0x260 | (0xC60 << 12))
    gp1(0x07000000 | 16 | (256 << 10))
    gp1(0x05000000)                    # display at (0,0)
    gp1(0x03000000)                    # display on
    gp0(0xE1000000 | (1 << 10) | ((1 << 9) if 'dither' in MODES else 0))  # drawing to the display area allowed
    gp0(0xE3000000)
    gp0(0xE4000000 | (511 << 10) | 1023)
    gp0(0xE5000000)
    gp0(0xE6000000)
def wait_vblank():
    """Acknowledge VBlank, then wait for the next one."""
    li32(T0, 0xFFFFFFFE); emit(sw(T0, S3, 0))
    vb = here()
    emit(lw(T1, S3, 0)); emit(NOP)
    emit(andi(T1, T1, 1))
    emit(beq(T1, ZERO, (vb - here() - 4) >> 2)); emit(NOP)
def words(count):
    """That many words of the pass's colour (T5) for an upload."""
    emit(addiu(T2, ZERO, 0)); emit(addiu(T6, ZERO, count))
    loop = here()
    wait_bit(28)
    emit(sw(T5, S1, 0))
    emit(addiu(T2, T2, 1))
    emit(bne(T2, T6, (loop - here() - 4) >> 2)); emit(NOP)
registers()
wait_bit(26)
gp0(0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))        # the still picture
wait_bit(26)
gp0(0x020000FF); gp0(xy(96, 32)); gp0(xy(128, 48))       # with a red box in it

def xor(rd, rs, rt): return (rs << 21) | (rt << 16) | (rd << 11) | 0x26
def noise(x, y, w, h, seed):
    """w by h pixels of noise (xorshift)."""
    wait_bit(26)
    gp0(0xA0000000); gp0(xy(x, y)); gp0(xy(w, h))
    li32(T2, w * h // 2); li32(T4, seed)
    loop = here()
    emit(sll(T0, T4, 13)); emit(xor(T4, T4, T0))
    emit(srl(T0, T4, 17)); emit(xor(T4, T4, T0))
    emit(sll(T0, T4, 5));  emit(xor(T4, T4, T0))
    wait_bit(28)
    emit(sw(T4, S1, 0))
    emit(addiu(T2, T2, -1))
    emit(bne(T2, ZERO, (loop - here() - 4) >> 2)); emit(NOP)
CLUT4, CLUT8 = (480 << 6) | (512 >> 4), (481 << 6) | (512 >> 4)
def drawmode(depth, flip=0):
    wait_bit(26)
    gp0(0xE1000000 | (1 << 10) | (depth << 7) | 10 | (flip << 12) | ((1 << 9) if 'dither' in MODES else 0))
def sprite(x, y, u, v, w, h, clut, color=None):
    """Raw, or in a colour; None for the pass's."""
    wait_bit(26)
    gp0(0x65000000 if color == 'raw' else 0x64000000 | color)
    gp0(xy(x, y)); gp0((clut << 16) | (v << 8) | u); gp0(xy(w, h))
def textured(depth, clut, *corners, raw=False, page=10):
    """Three or four corners (x, y, u, v)."""
    wait_bit(26)
    cmd = (0x2C000000 if len(corners) == 4 else 0x24000000) | (0x01000000 if raw else 0)
    if raw: gp0(cmd)
    else:   colored(cmd)
    for i, (x, y, u, v) in enumerate(corners):
        gp0(xy(x, y)); gp0(((clut if i == 0 else (depth << 7) | page if i == 1 else 0) << 16) | (v << 8) | u)
def square(x, y, u, v, w, h):
    return (x, y, u, v), (x + w, y, u + w, v), (x, y + h, u, v + h), (x + w, y + h, u + w, v + h)
if any(m in MODES for m in ('textures', 'slanted', 'retexture')):
    noise(640, 0, 256, 256, 0x12345678)
    noise(512, 480, 16, 1, 0x3456789A)
    noise(512, 481, 256, 1, 0x56789ABC)
    # (a CLUT's first colour: a word of nought. Eight bits a texel: 16)
    wait_bit(26)
    gp0(0x02000000); gp0(xy(512, 481)); gp0(xy(16, 1))
    wait_bit(26)
    gp0(0xA0000000); gp0(xy(512, 480)); gp0(xy(2, 1)); gp0(0x7FFF0000)
# pass: the noise takes many frames to send, and its colours want light
emit(addiu(S0, ZERO, 12 if any(m in MODES for m in ('textures', 'slanted')) else 0))
loop = here()
# One pass a frame: acknowledge VBlank, then wait for the next one.
wait_vblank()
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
if 'shapes' in MODES:
    wait_bit(26)
    gp0(0x02303030); gp0(xy(0, 0)); gp0(xy(320, 240))
    wait_bit(26)
    colored(0x20000000); gp0(xy(20, 20)); gp0(xy(150, 45)); gp0(xy(60, 130))
    wait_bit(26)
    colored(0x28000000); gp0(xy(170, 20)); gp0(xy(300, 40)); gp0(xy(160, 110)); gp0(xy(290, 125))
    wait_bit(26)
    gp0(0x2000C0FF); gp0(xy(-20, 100)); gp0(xy(40, 90)); gp0(xy(10, 160))
    wait_bit(26)                       # 1100 wide: the GPU draws none of it
    gp0(0x2000FF00); gp0(xy(-600, 5)); gp0(xy(500, 5)); gp0(xy(0, 15))
    wait_bit(26)
    gp0(0x300000FF); gp0(xy(30, 140)); gp0(0x0000FF00); gp0(xy(140, 150)); gp0(0x00FF0000); gp0(xy(80, 230))
    wait_bit(26)
    colored(0x38000000); gp0(xy(170, 140)); gp0(0x00FFFFFF); gp0(xy(300, 135))
    gp0(0x00000000); gp0(xy(175, 230)); gp0(0x004080C0); gp0(xy(310, 225))
if 'masked' in MODES:
    wait_bit(26)
    gp0(0xE6000001)
    gp0(0x2800FFFF); gp0(xy(100, 60)); gp0(xy(160, 60)); gp0(xy(100, 100)); gp0(xy(160, 100))
    wait_bit(26)
    gp0(0xE6000002)
    colored(0x28000000); gp0(xy(130, 50)); gp0(xy(220, 70)); gp0(xy(130, 110)); gp0(xy(220, 120))
    wait_bit(26)
    gp0(0xE6000000)
if 'halves' in MODES:
    wait_bit(26)
    gp0(0xA0000000); gp0(xy(200, 40)); gp0(xy(64, 64))
    words(1024)
    wait_vblank()
    words(1024)
    quad(40, 40, 64, 64)
if 'reset' in MODES:
    quad(40, 40, 32, 32)
    wait_bit(26)
    gp1(0x00000000)
    registers()
if 'wrap' in MODES:
    area(0, 0, 639, 1023)
    quad(40, 552, 32, 32)
GREY = lambda: (wait_bit(26), gp0(0x02303030), gp0(xy(0, 0)), gp0(xy(320, 240)))
if 'textures' in MODES:
    GREY()
    textured(0, CLUT4, *square(8, 8, 16, 32, 48, 48), raw=True)
    textured(1, CLUT8, *square(64, 8, 16, 32, 48, 48), raw=True)
    textured(2, 0, *square(120, 8, 16, 32, 48, 48), raw=True)
    textured(0, CLUT4, *square(176, 8, 100, 90, 48, 48))
    textured(1, CLUT8, (290, 56, 60, 200), (242, 56, 12, 200), (290, 8, 60, 152), (242, 8, 12, 152), raw=True)
    drawmode(0); sprite(8, 64, 3, 5, 40, 40, CLUT4, 'raw'); sprite(56, 64, 3, 5, 40, 40, CLUT4, 0x4060A0)
    drawmode(1); sprite(104, 64, 3, 5, 40, 40, CLUT8, 'raw'); sprite(152, 64, 3, 5, 40, 40, CLUT8, 0xFF40A0)
    drawmode(2); sprite(200, 64, 3, 5, 40, 40, 0, 'raw'); sprite(248, 64, 3, 5, 40, 40, 0, 0x808080)
    drawmode(0, 1); sprite(8, 112, 70, 5, 40, 40, CLUT4, 'raw')
    drawmode(1, 2); sprite(56, 112, 70, 80, 40, 40, CLUT8, 'raw')
    drawmode(1, 3); sprite(104, 112, 71, 80, 40, 40, CLUT8, 'raw')
    drawmode(0); sprite(152, 112, 230, 240, 60, 40, CLUT4, 'raw')     # past the page's edge
    wait_bit(26)
    gp0(0xE2000000 | 0x1C | (0x1E << 5) | (0x08 << 10) | (0x04 << 15))    # 32 by 16 texels at (64,32)
    drawmode(0); sprite(220, 112, 0, 0, 80, 40, CLUT4, 'raw')
    textured(1, CLUT8, *square(8, 160, 10, 20, 100, 50), raw=True)
    wait_bit(26)
    gp0(0xE2000000)
    gp0(0xE6000001)
    textured(2, 0, *square(120, 160, 30, 60, 60, 50), raw=True)
    wait_bit(26)
    gp0(0xE6000000)
if 'slanted' in MODES:
    GREY()
    textured(0, CLUT4, (10, 10, 0, 0), (140, 25, 60, 0), (5, 100, 0, 50), (150, 110, 60, 50))
    textured(1, CLUT8, (170, 10, 0, 0), (230, 20, 200, 10), (165, 60, 10, 180), (240, 70, 210, 190))
    textured(2, 0, (20, 130, 0, 0), (150, 150, 100, 20), (60, 230, 30, 120))
    textured(0, CLUT4, (180, 120, 0, 0), (300, 120, 60, 0), (180, 220, 0, 50), (300, 220, 60, 50))
if 'retexture' in MODES:
    GREY()
    # (from 4 bits to 15 the GPU's texture cache is emptied)
    drawmode(0); drawmode(2); sprite(20, 20, 0, 0, 16, 16, 0, 'raw')
    wait_bit(26)
    colored(0x02000000); gp0(xy(640, 0)); gp0(xy(16, 16))
    drawmode(0); drawmode(2); sprite(60, 20, 0, 0, 16, 16, 0, 'raw')
    wait_bit(26)
    gp0(0x02F08020); gp0(xy(640, 0)); gp0(xy(16, 16))
    drawmode(0)
    textured(2, 0, *square(30, 28, 20, 20, 48, 48), raw=True, page=0)
    drawmode(0); drawmode(2); sprite(200, 20, 50, 90, 64, 64, 0, 'raw')
if 'slope' in MODES:
    wait_bit(26)
    colored(0x28000000); gp0(xy(40, 40)); gp0(xy(150, 61)); gp0(xy(33, 120)); gp0(xy(130, 133))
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
