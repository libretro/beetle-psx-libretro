#!/usr/bin/env python3
"""Builds the PS-X EXE for the texture edge lanes (texel_edge_lanes.sh).

A 4 or 8 bpp texture whose last texel is the last of its VRAM word, in
the last column of VRAM (x 1023): the words a draw samples end there, and
the column after it is column 0, where the 320x240 display area is drawn.
One pass a frame, paced by the VBlank bit of I_STAT. The ways, after the
output path:

  pass    eight times over: a flat quad at the display area's top left,
          then a sprite textured from the last four words of rows 0-15
          (4 bpp, page x 960, u 240-255). Nothing the sprites sample is
          drawn to, so all of it is one render pass
  read    a one pixel wide rectangle drawn over x 1016, rows 0-15, in a
          colour whose 15 bpp word is the same index in every texel and
          steps with the pass, then a sprite textured from that column
          and the one before it (u 220-227), shown at (100,100) through
          a CLUT. Column 1016 is the first of its block in the atlas and
          the last the sprite samples: the picture shows the index drawn
          in this pass, not the one before, only if the words the atlas
          is told reach it
  read8   the same at 8 bpp (page x 896, u 238-241)
  inner   with read or read8: the column is three words further right
          (two at 8 bpp less), inside the block the one before it is in,
          however a rectangle's end is rounded. The pictures are the same
  soft    a 4 bpp texture, red with the mask bit, with 2x2 texel holes of
          the fully transparent texel, on a semi-transparent quad six
          times its size in each of the four blend modes. Every pixel the
          quads touch is a blend with the grey behind it, whatever filter
          the texture has: none is the red itself
  cutout  with soft: neither the red nor the quads are semi-transparent.
          Every pixel is the red or the grey, whatever filter

usage: gen_edge_exe.py out.exe pass | read [inner] | read8 [inner] |
       soft [cutout]"""
import struct, sys
BASE = 0xA0010000
GP0 = 0x1F801810
I_STAT = 0x1F801070
MODES = sys.argv[2:]
for m in MODES:
    if m not in ('pass', 'read', 'read8', 'inner', 'soft', 'cutout'):
        sys.exit('gen_edge_exe.py: unknown way "%s"' % m)
if sum(m in MODES for m in ('pass', 'read', 'read8', 'soft')) != 1:
    sys.exit(__doc__)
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
def texpage(page, depth):
    wait_bit(26)
    gp0(0xE1000000 | (page // 64) | (depth << 7) | (1 << 10))
def upload_words(x, y, w, h, words):
    wait_bit(26)
    gp0(0xA0000000); gp0(xy(x, y)); gp0(xy(w, h))
    for v in words:
        wait_bit(28)
        gp0(v)
CLUT_X, CLUT_Y = 0, 480
CLUT = (CLUT_Y << 6) | (CLUT_X // 16)
def sprite(x, y, u, v, w, h):
    """Raw textured rectangle."""
    wait_bit(26)
    gp0(0x65000000); gp0(xy(x, y)); gp0((CLUT << 16) | (v << 8) | u); gp0(xy(w, h))

li32(S1, GP0)
li32(S3, I_STAT)
gp1(0x00000000)                        # reset
gp1(0x08000001)                        # 320x240 NTSC
gp1(0x06000000 | 0x260 | (0xC60 << 12))
gp1(0x07000000 | 16 | (256 << 10))
gp1(0x05000000)                        # display at (0,0)
gp1(0x03000000)                        # display on
gp0(0xE1000000 | (1 << 10))
gp0(0xE3000000)
gp0(0xE4000000 | (511 << 10) | 1023)
gp0(0xE5000000)
gp0(0xE6000000)
wait_bit(26)
gp0(0x02808080 if 'soft' in MODES else 0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))        # the background
# CLUT: sixteen colours, each its own
pal = [(k * 2) | ((31 - k * 2) << 5) | ((k * 3 % 32) << 10) for k in range(16)]
if 'soft' in MODES:
    pal[0:2] = [0x0000, 0x001F if 'cutout' in MODES else 0x801F]
upload_words(CLUT_X, CLUT_Y, 16, 1, [pal[i] | (pal[i + 1] << 16) for i in range(0, 16, 2)])
if 'pass' in MODES:
    # the texture: index 3 in every texel of words 1020-1023, rows 0-15
    upload_words(1020, 0, 4, 16, [0x33333333] * 32)
if 'soft' in MODES:
    upload_words(960, 0, 4, 16, [0x10011001 if (y & 3) in (1, 2) else 0x11111111 for y in range(16) for _ in range(2)])

EIGHT = 'read8' in MODES
INNER = 'inner' in MODES
emit(addiu(S0, ZERO, 0))                                 # pass
loop = here()
li32(T0, 0xFFFFFFFE); emit(sw(T0, S3, 0))
vb = here()
emit(lw(T1, S3, 0)); emit(NOP)
emit(andi(T1, T1, 1))
emit(beq(T1, ZERO, (vb - here() - 4) >> 2)); emit(NOP)
emit(addiu(S0, S0, 1))
if 'pass' in MODES:
    area(0, 0, 319, 239)
    for k in range(8):
        wait_bit(26)
        gp0(0x28000000 | (0x203040 + k * 0x10)); gp0(xy(0, 0)); gp0(xy(32, 0)); gp0(xy(0, 32)); gp0(xy(32, 32))
        texpage(960, 0)
        sprite(40 + 20 * k, 40, 240, 0, 16, 16)
elif 'soft' in MODES:
    area(0, 0, 319, 239)
    wait_bit(26)
    gp0(0x02808080); gp0(xy(0, 0)); gp0(xy(320, 240))
    for k in range(4):
        x, y = 20 + 150 * (k & 1), 10 + 115 * (k >> 1)
        wait_bit(26)
        gp0(0x2D000000 if 'cutout' in MODES else 0x2F000000)
        gp0(xy(x, y));           gp0(CLUT << 16)
        gp0(xy(x + 96, y));      gp0((((960 // 64) | (k << 5) | (1 << 10)) << 16) | 15)
        gp0(xy(x, y + 96));      gp0(15 << 8)
        gp0(xy(x + 96, y + 96)); gp0((15 << 8) | 15)
else:
    # n = (pass & 3) + 1; the word with n in every texel, as a 24 bpp
    # colour whose 15 bpp word it is
    emit(andi(T4, S0, 3)); emit(addiu(T4, T4, 1))
    if EIGHT:
        emit(sll(T5, T4, 8)); emit(or_(T5, T5, T4))                      # n * 0x0101
    else:
        emit(sll(T5, T4, 4)); emit(or_(T5, T5, T4))
        emit(sll(T6, T5, 8)); emit(or_(T5, T5, T6))                      # n * 0x1111
    emit(andi(T4, T5, 31)); emit(sll(T4, T4, 3))                         # red
    emit(srl(T6, T5, 5)); emit(andi(T6, T6, 31)); emit(sll(T6, T6, 11)); emit(or_(T4, T4, T6))
    emit(srl(T6, T5, 10)); emit(andi(T6, T6, 31)); emit(sll(T6, T6, 19)); emit(or_(T4, T4, T6))
    if EIGHT:
        col, u, w, page, depth = (1014, 234, 4, 896, 1) if INNER else (1016, 238, 4, 896, 1)
    else:
        col, u, w, page, depth = (1019, 232, 8, 960, 0) if INNER else (1016, 220, 8, 960, 0)
    area(0, 0, 1023, 255)
    wait_bit(26)
    li32(T0, 0x60000000); emit(or_(T0, T0, T4)); emit(sw(T0, S1, 0))
    gp0(xy(col, 0)); gp0(xy(1, 16))
    texpage(page, depth)
    sprite(100, 100, u, 0, w, 16)
emit(j(loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA00ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
