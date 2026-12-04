#!/usr/bin/env python3
"""Builds the PS-X EXE that has lightrec tag I/O loads while workers compile.

64 functions each read an SPU register through a pointer the optimizer
cannot place, past a branch. Every pass rewrites each function's no-op,
encoded two ways in turn, which drops its block, then calls it twice:
the first call skips the load and queues the new block for the workers;
the second runs the load while they compile it, through the generic
wrapper, which tags the load's I/O mode in the block's opcode list. A function returning the wrong value sets the
error word; the iteration count only moves while every check holds.

Result: checksum at 0x800F0000, iterations at +4, error word at +8."""
import struct, sys

BASE = 0x80010000
RESULT = 0x800F0000
SPUREG = 0x1F801D80          # main volume left: reads back what was written
NFUNC = 64

def I(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def R(rs, rt, rd, sa, fn): return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn
addiu = lambda rt, rs, i: I(9, rs, rt, i)
ori = lambda rt, rs, i: I(0xD, rs, rt, i)
lui = lambda rt, i: I(0xF, 0, rt, i)
lw = lambda rt, rs, o: I(0x23, rs, rt, o); sw = lambda rt, rs, o: I(0x2B, rs, rt, o)
lhu = lambda rt, rs, o: I(0x25, rs, rt, o); sh = lambda rt, rs, o: I(0x29, rs, rt, o)
bne = lambda rs, rt, o: I(5, rs, rt, o); beq = lambda rs, rt, o: I(4, rs, rt, o)
andi = lambda rt, rs, i: I(0xC, rs, rt, i)
addu = lambda d, s, t: R(s, t, d, 0, 0x21); or_ = lambda d, s, t: R(s, t, d, 0, 0x25)
sll = lambda d, t, sa: R(0, t, d, sa, 0)
jr = lambda s: R(s, 0, 0, 0, 8); jalr = lambda s: R(s, 0, 31, 0, 9)
j = lambda t: (2 << 26) | ((t >> 2) & 0x3ffffff)
NOP = 0
ZERO, V0, A0, A1 = 0, 2, 4, 5
T0, T1, T2, T3 = 8, 9, 10, 11
S0, S1, S2, S4, S5, S6, S7 = 16, 17, 18, 20, 21, 22, 23

code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
fix = []
labels = {}
def bind(n): labels[n] = here()
def br(mk, rs, rt, name): fix.append((len(code), mk, rs, rt, name)); emit(0)

li(S7, RESULT)
emit(addiu(S6, ZERO, 0))          # iterations
emit(addiu(S5, ZERO, 0))          # checksum
li(T0, RESULT + 0x10)             # the SPU register's address, in memory
li(T1, SPUREG)
emit(sw(T1, T0, 0))
bind('loop')
emit(lw(A0, S7, 0x10))            # A0 = the register, unprovable
emit(addiu(S4, S6, 0x123)); emit(NOP)
emit(sh(S4, A0, 0))               # this pass's value
emit(lhu(S4, A0, 0))              # as the register reads it back
emit(andi(T1, S6, 1))             # S2 = sll $0,$0,0 or addu $0,$0,$0
emit(sll(S2, T1, 5)); emit(or_(S2, S2, T1))
tab_lui = len(code); emit(0); emit(0)        # S0 = function table
emit(addiu(S1, ZERO, 0))
bind('call')
emit(lw(T2, S0, 0)); emit(NOP)
emit(sw(S2, T2, 12))              # rewrite its no-op: a new block
emit(jalr(T2)); emit(addiu(A1, ZERO, 0))
br(bne, V0, S1, 'err'); emit(NOP)
emit(jalr(T2)); emit(addiu(A1, ZERO, 1))
emit(addu(T3, S4, S1))
br(bne, V0, T3, 'err'); emit(NOP)
emit(addu(S5, S5, V0))
emit(addiu(S1, S1, 1)); emit(addiu(T3, ZERO, NFUNC))
br(bne, S1, T3, 'call'); emit(addiu(S0, S0, 4))
emit(addiu(S6, S6, 1)); emit(sw(S5, S7, 0)); emit(sw(S6, S7, 4))
emit(j(labels['loop'])); emit(NOP)

bind('err')
emit(addiu(T0, ZERO, 1)); emit(sw(T0, S7, 8))
bind('hang')
emit(j(labels['hang'])); emit(NOP)

funcs = []
for i in range(NFUNC):
    while here() & 0x3f: emit(NOP)
    funcs.append(here())
    emit(beq(A1, ZERO, 3)); emit(addiu(V0, ZERO, 0))
    emit(lhu(V0, A0, 0)); emit(NOP)
    emit(jr(31)); emit(addiu(V0, V0, i))
table = here()
for f in funcs:
    emit(f)
code[tab_lui] = lui(S0, table >> 16); code[tab_lui + 1] = ori(S0, S0, table & 0xffff)
for idx, mk, rs, rt, name in fix:
    code[idx] = mk(rs, rt, (labels[name] - (BASE + 4 * idx) - 4) >> 2)

text = b''.join(struct.pack('<I', w & 0xffffffff) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE); struct.pack_into('<I', hdr, 0x18, BASE)
struct.pack_into('<I', hdr, 0x1c, len(text)); struct.pack_into('<I', hdr, 0x30, 0x801ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
