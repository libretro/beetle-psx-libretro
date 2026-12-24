#!/usr/bin/env python3
"""PS-X EXE for states made half way through a quad (runahead_lanes.sh).

Draws a wall of shaded quads forever, each of its own colours, and waits
between the third corner of a quad and the fourth, so nearly every frame
ends, and nearly every state is made, inside one.
usage: gen_quad_exe.py out.exe"""
import struct, sys
BASE = 0xA0010000
GP0 = 0x1F801810
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def addu(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x21
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def or_(rd, rs, rt):    return (rs << 21) | (rt << 16) | (rd << 11) | 0x25
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP, ZERO, T0, T1, T2, T3, S1, S2 = 0, 0, 8, 9, 10, 11, 17, 18
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, v >> 16)); emit(ori(r, r, v & 0xffff))
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x
def color(op, k):
    # S2 counts quads: its colours are new each time
    li32(T1, 0x00f8f8f8); li32(T2, (k * 0x3b1d57) & 0xffffff)
    emit(addu(T2, T2, S2)); emit(and_(T2, T2, T1))
    li32(T1, op << 24); emit(or_(T2, T2, T1)); emit(sw(T2, S1, 0))
li32(S1, GP0)
gp1(0x00000000); gp1(0x03000000); gp1(0x08000001)
gp0(0xE3000000); gp0(0xE4000000 | (239 << 10) | 319)
gp0(0xE5000000); gp0(0xE6000000)
emit(addiu(S2, ZERO, 0))
loop = here()
for i in range(20):
    x, y = (i % 5) * 64, (i // 5) * 60
    color(0x38, 4 * i);     gp0(xy(x, y))
    color(0x00, 4 * i + 1); gp0(xy(x + 64, y))
    color(0x00, 4 * i + 2); gp0(xy(x, y + 60))
    li32(T3, 9000)
    w = here()
    emit(bne(T3, ZERO, (w - here() - 4) >> 2)); emit(addiu(T3, T3, -1))
    color(0x00, 4 * i + 3); gp0(xy(x + 64, y + 60))
    li32(T1, 0x00091311); emit(addu(S2, S2, T1))
emit(j(loop)); emit(NOP)
text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
