#!/usr/bin/env python3
"""Builds the PS-X EXE for the lightrec lane's single-core shape: more
blocks than the compile queue has slots, each run once (as code that sets a
program up is) and each reading a hardware register, which the first pass
tags for the block to be compiled again; then a counting loop. With no worker a queued block is
compiled when it is asked for again: blocks asked for once must not hold
the queue for good, or the loop is never compiled and runs interpreted.
Stores the iteration count to RESULT + 4 (lightrec_host.c, nosum)."""
import struct, sys

ONESHOT = 512
BASE = 0x80010000
RESULT = 0xA00F0000

def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def jr(rs):             return (rs << 21) | 8
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, S0, S1, S2, K0, K1 = 0, 8, 16, 17, 18, 26, 27

code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)

emit(lui(S1, RESULT >> 16))
emit(addiu(S0, ZERO, 0))
emit(lui(S2, 0x1f80))
for b in range(ONESHOT):
    # a load of a hardware register, which the first pass tags (the block
    # is to be compiled again), and an indirect jump, which ends a block
    # wherever it leads
    nxt = here() + 24
    emit(lw(T0, S2, 0x1070))
    emit(lui(K1, nxt >> 16))
    emit(ori(K1, K1, nxt & 0xffff))
    emit(jr(K1))
    emit(addiu(K0, K0, 1))
    emit(NOP)
loop = here()
emit(addiu(S0, S0, 1))
emit(sw(S0, S1, 4))
emit(j(loop))
emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0x801ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
