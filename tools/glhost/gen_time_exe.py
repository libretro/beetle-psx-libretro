#!/usr/bin/env python3
"""PS-X EXE for timing_lanes.sh: the same 64x64 of a 4-bit texture, which is
what the texture cache holds, on one quad after another for as long as the
content runs, with never another page or palette. The cache stays full from
the first quad on, unless something loses it, and then the quads take longer.
The word at F0000h counts how often the GPU was asked whether it is ready for
the next one, the word after it the quads.
usage: gen_time_exe.py out.exe"""
import struct, sys
BASE = 0x80010000
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T3 = 0, 8, 9, 11
S1, S2, S3, S4 = 17, 18, 19, 20
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, v >> 16)); emit(ori(r, r, v & 0xffff))
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x

li32(S1, 0x1F801810)
li32(S2, 0x800F0000)
emit(addiu(S3, ZERO, 0))
emit(addiu(S4, ZERO, 0))
li32(T3, 1 << 26)
gp1(0x00000000)                        # reset
gp1(0x03000000)                        # display enable
gp1(0x08000001)                        # 320x240 NTSC
gp0(0xE3000000)                        # draw area
gp0(0xE4000000 | (239 << 10) | 319)
gp0(0xE5000000)
gp0(0xE1000400 | 10)                   # the page at x = 640
again = here()
emit(lw(T1, S1, 4))
emit(addiu(S3, S3, 1))
emit(sw(S3, S2, 0))
emit(and_(T1, T1, T3))
emit(beq(T1, ZERO, (again - here() - 4) >> 2)); emit(NOP)
CLUT, PAGE = 500 << 6, 10
gp0(0x2D808080)
gp0(xy(16, 16)); gp0((CLUT << 16) | 0)
gp0(xy(80, 16)); gp0((PAGE << 16) | 63)
gp0(xy(16, 80)); gp0(63 << 8)
gp0(xy(80, 80)); gp0((63 << 8) | 63)
emit(addiu(S4, S4, 1))
emit(sw(S4, S2, 4))
emit(j(again)); emit(NOP)

body = b''.join(struct.pack('<I', w & 0xffffffff) for w in code)
body += b'\0' * (-len(body) % 2048)
hdr = bytearray(2048)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<II', hdr, 0x18, BASE, len(body))
struct.pack_into('<I', hdr, 0x30, 0x801FFF00)
open(sys.argv[1], 'wb').write(bytes(hdr) + body)
