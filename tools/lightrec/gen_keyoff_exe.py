#!/usr/bin/env python3
"""Key-off program, run with the CPU overclocked: each iteration keys
voices 0-7 on together, waits for their envelopes to reach the top, keys
them off one at a time with back-to-back writes to KOFF (all within one
sample of the SPU's), waits, and reads each voice's envelope (ENVX). A
voice still sounding is the program's own failure: with the CPU faster
than the console, writes that come within one sample must each be taken,
or a game keying its voices off one by one leaves all but the last
playing. Checks itself (lightrec_host selfcheck): +8 the error word, +12
the voices left and the iteration."""
import struct, sys
BASE = 0xA0010000; RESULT = 0xA00F0000
SPU = 0x1F801C00
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def sh(rt, rs, off):    return (0x29 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lhu(rt, rs, off):   return (0x25 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def orr(rd, rs, rt):    return (rs << 21) | (rt << 16) | (rd << 11) | 0x25
NOP = 0
ZERO, T0, T1, T2, T3, S0, S1, S2 = 0, 8, 9, 10, 11, 16, 17, 18
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, v >> 16)); emit(ori(r, r, v & 0xffff))
def wait(n):
    li32(T0, n)
    p = here()
    emit(addiu(T0, T0, -1))
    emit(bne(T0, ZERO, (p - here() - 4) >> 2))
    emit(NOP)

li32(S1, SPU); li32(S2, RESULT)
emit(addiu(S0, ZERO, 0))
emit(sw(ZERO, S2, 8))
li32(T0, 0xC000); emit(sh(T0, S1, 0x1AA))          # SPUCNT: on, unmuted
li32(T0, 0x3FFF); emit(sh(T0, S1, 0x180)); emit(sh(T0, S1, 0x182))
for v in range(8):
    o = v * 16
    li32(T0, 0x3FFF); emit(sh(T0, S1, o + 0)); emit(sh(T0, S1, o + 2))
    li32(T0, 0x1000); emit(sh(T0, S1, o + 4))      # pitch
    li32(T0, 0x0200); emit(sh(T0, S1, o + 6))      # start (0x1000)
    li32(T0, 0x000F); emit(sh(T0, S1, o + 8))      # fastest attack, top sustain
    li32(T0, 0x0000); emit(sh(T0, S1, o + 10))     # sustain held, fastest release
loop = here()
li32(T0, 0x00FF); emit(sh(T0, S1, 0x188)); emit(sh(ZERO, S1, 0x18A))
wait(200000)
# off one by one, back to back
for v in range(8):
    li32(T0, 1 << v); emit(sh(T0, S1, 0x18C)); emit(sh(ZERO, S1, 0x18E))
wait(200000)
# voices still sounding
emit(addiu(T2, ZERO, 0))
for v in range(8):
    emit(lhu(T1, S1, v * 16 + 0x0C)); emit(NOP)
    emit(beq(T1, ZERO, 3)); emit(NOP)
    emit(ori(T2, T2, 1 << v))
    emit(NOP)
skip = len(code); emit(0); emit(NOP)
emit(addiu(T0, ZERO, 1)); emit(sw(T0, S2, 8))
emit(sw(T2, S2, 12)); emit(sw(S0, S2, 16))
code[skip] = beq(T2, ZERO, (len(code) - skip - 1))
emit(addiu(S0, S0, 1)); emit(sw(S0, S2, 4))
emit(j(loop)); emit(NOP)
text = b''.join(struct.pack('<I', w) for w in code); text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE); struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text)); struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
