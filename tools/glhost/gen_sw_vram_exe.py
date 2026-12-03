#!/usr/bin/env python3
"""Builds the PS-X EXE for sw_vram_verify.sh: every way the Software renderer
writes VRAM, each outside the drawing area the others use, so a path that
does not mark the rows it writes leaves a changed page a capture skips.

Each pass of the loop, with S0 counting passes:
  - a flat quad in a drawing area of rows 0-63
  - a fill (GP0 02h) of rows 300-331
  - a VRAM copy (GP0 80h) of rows 0-15 to rows 400-415
  - a CPU upload (GP0 A0h) of a 16x4 block at row 480
  - the drawing area moved to rows 200-231, a quad there, and moved back
each in a colour taken from S0, so every pass changes all of them.
usage: gen_sw_vram_exe.py out.exe"""
import struct, sys
BASE = 0xA0010000
GP0 = 0x1F801810
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def andi(rt, rs, imm):  return (0xC << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def or_(rd, rs, rt):    return (rs << 21) | (rt << 16) | (rd << 11) | 0x25
def sll(rd, rt, sa):    return (rt << 16) | (rd << 11) | (sa << 6)
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T2, T3 = 0, 8, 9, 10, 11
S0, S1, S2 = 16, 17, 18
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp0r(r): emit(sw(r, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x
def wait_ready():
    """GPUSTAT bit 26: ready to receive a command (the previous one done)."""
    li32(T3, 1 << 26)
    w = here()
    emit(lw(T1, S1, 4)); emit(NOP)
    emit(and_(T1, T1, T3))
    emit(beq(T1, ZERO, (w - here() - 4) >> 2)); emit(NOP)
def colour(cmd, shift):
    """cmd | a 24-bit colour from S0 into T2."""
    emit(sll(T2, S0, shift)); li32(T1, 0xffffff); emit(and_(T2, T2, T1))
    li32(T1, cmd); emit(or_(T2, T2, T1))
def area(y0, y1):
    wait_ready()
    gp0(0xE3000000 | (y0 << 10))
    gp0(0xE4000000 | (y1 << 10) | 1023)
def quad(x, y, shift):
    wait_ready()
    colour(0x28000000, shift); gp0r(T2)
    for vx, vy in ((x, y), (x + 64, y), (x, y + 24), (x + 64, y + 24)):
        gp0(xy(vx, vy))

li32(S1, GP0)
gp1(0x00000000)                        # reset
gp1(0x03000000)                        # display enable
gp1(0x08000001)                        # 320x240 NTSC
emit(addiu(S0, ZERO, 0))
loop = here()
emit(addiu(S0, S0, 1))
area(0, 63)
quad(8, 4, 3)
wait_ready()
colour(0x02000000, 5); gp0r(T2)        # fill
gp0(xy(64, 300)); gp0(xy(128, 32))
wait_ready()
gp0(0x80000000); gp0(xy(0, 0)); gp0(xy(32, 400)); gp0(xy(96, 16))
wait_ready()
gp0(0xA0000000); gp0(xy(200, 480)); gp0(xy(16, 4))
emit(andi(T2, S0, 0x7fff))
emit(sll(T1, T2, 16)); emit(or_(T2, T2, T1))
for _ in range(16 * 4 // 2):
    gp0r(T2)
area(200, 231)
quad(300, 204, 7)
area(0, 63)
emit(j(loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA00ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
