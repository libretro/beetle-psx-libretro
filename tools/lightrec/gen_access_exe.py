#!/usr/bin/env python3
"""Builds a PS-X EXE of random loads and stores for the lightrec harness.

usage: gen_access_exe.py out.exe seed

Each access is made through a base register that has another address every
pass: RAM in all segments, its mirrors, the scratchpad, the BIOS (loads), a
register of the DMA controller (words). So what lightrec found an access to be
on its first run is not what it is later. Sizes, signs, offsets, the unaligned
pairs, $sp and $gp as the base, and accesses in a branch's delay slot are all
mixed. Code is written over by unaligned stores as well. What was loaded goes into a sum; after PASSES the sum over the memory
is added, the result is stored and the program stops, so it is the same in
the dynarec and in both interpreters whatever their timing."""
import random, struct, sys

BASE = 0xA0010000
RESULT = 0xA00F0000
PASSES = 600
OPS = 40

rng = random.Random(int(sys.argv[2]))

def I(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def R(rs, rt, rd, sa, fn): return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn
ZERO, V0, V1, T0, T1, T2, T3, S0, S1, S2, S3, S4, GP, SP = 0, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19, 20, 28, 29
NOP = 0
LOADS = {'lb': (0x20, 1), 'lh': (0x21, 2), 'lwl': (0x22, 1), 'lw': (0x23, 4),
         'lbu': (0x24, 1), 'lhu': (0x25, 2), 'lwr': (0x26, 1)}
STORES = {'sb': (0x28, 1), 'sh': (0x29, 2), 'swl': (0x2A, 1), 'sw': (0x2B, 4), 'swr': (0x2E, 1)}
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li(r, v): emit(I(0xF, 0, r, v >> 16)); emit(I(0xD, r, r, v))
def lw(rt, rs, o): return I(0x23, rs, rt, o)
def sw(rt, rs, o): return I(0x2B, rs, rt, o)
def addiu(rt, rs, i): return I(9, rs, rt, i)
def addu(rd, rs, rt): return R(rs, rt, rd, 0, 0x21)
def xor(rd, rs, rt): return R(rs, rt, rd, 0, 0x26)

DATA = 0x00040000       # 4 KB of RAM the accesses are in
RAM = [seg + m * 0x200000 + DATA for seg in (0, 0x80000000, 0xA0000000) for m in range(4)]
SCRATCH = [0x1f800000, 0x9f800000]
BIOS = [0x1fc00000, 0x9fc00000, 0xbfc00000]
DPCR = 0x1f8010f0

li(S1, RESULT)
li(S0, PASSES)
emit(addiu(S2, ZERO, 0))        # sum
table_lui = len(code); emit(0); emit(0)     # S3: the table of bases
loop = here()
table = []                      # [op][8 bases]
for n in range(OPS):
    store = rng.random() < 0.45
    name = rng.choice(list(STORES if store else LOADS))
    op, size = (STORES if store else LOADS)[name]
    base = rng.choice([T0, T0, T0, SP, GP])
    imm = rng.randrange(-256, 256) * size
    bases = []
    for k in range(8):
        kind = rng.random()
        if k == 0 and rng.random() < 0.5: kind = 0.0
        if kind < 0.6:
            a, room = rng.choice(RAM), 4096
        elif kind < 0.85 or (store and kind < 0.95):
            a, room = rng.choice(SCRATCH), 1024
        elif not store and kind < 0.95:
            a, room = rng.choice(BIOS), 4096
        elif size == 4:
            a, room = DPCR, 4
        else:
            a, room = rng.choice(RAM), 4096
        a += rng.randrange(0, room // size) * size
        bases.append((a - imm) & 0xffffffff)
    table.append(bases)
    # base = table[n][pass & 7]
    emit(I(0xC, S0, T1, 7)); emit(R(0, T1, T1, 2, 0))
    emit(addu(T1, T1, S3))
    emit(lw(base, T1, 32 * n))
    emit(addiu(V0, S2, n))              # what is stored; what lwl/lwr leave
    w = I(op, base, V0, imm)
    if rng.random() < 0.3:              # in the delay slot, taken or not
        emit(I(0xC, S0, T2, rng.choice([1, 2])))
        emit(I(rng.choice([4, 5]), T2, ZERO, 2)); emit(w)
        emit(addiu(S2, S2, 1))
        emit(NOP)
    else:
        emit(w)
        emit(NOP)
    if not store:
        emit(addu(S2, S2, V0))
        emit(R(0, S2, T2, 7, 0)); emit(xor(S2, S2, T2))
# Code whose first bytes are written to by swl/swr, from two bytes before it:
# at an address that is known where it is compiled, and at one that is not
patches = []
for known in (True, False):
    patches.append((len(code), known)); emit(0); emit(0)            # T0: two before it
    if not known: emit(xor(T0, T0, S0)); emit(xor(T0, T0, S0))
    emit(R(0, S0, T1, 16, 0))                # its immediate is the pass
    emit(I(0x2E, T0, T1, 0)); emit(I(0x2A, T0, T1, 3))
    emit(I(4, ZERO, ZERO, 1)); emit(NOP)     # another block
    emit(addu(V0, S2, ZERO))
    patches.append((len(code), None)); emit(0); emit(NOP)           # jal
    emit(addu(S2, V0, ZERO))
emit(addiu(S0, S0, -1))
emit(I(5, S0, ZERO, (loop - here() - 4) >> 2)); emit(NOP)
for start, words in ((0x80000000 + DATA, 1024), (0x1f800000, 256)):
    li(T0, start); emit(addiu(T1, ZERO, words))
    l = here()
    emit(lw(T2, T0, 0)); emit(addiu(T1, T1, -1)); emit(addu(S2, S2, T2))
    emit(R(0, S2, T3, 5, 0)); emit(xor(S2, S2, T3))
    emit(I(5, T1, ZERO, (l - here() - 4) >> 2)); emit(addiu(T0, T0, 4))
emit(sw(S2, S1, 0)); emit(addiu(T0, ZERO, PASSES)); emit(sw(T0, S1, 4))
end = here(); emit(I(4, ZERO, ZERO, -1)); emit(NOP)
for n in range(0, len(patches), 2):
    emit(NOP)
    at, target = patches[n][0], here()
    code[at] = I(0xF, 0, T0, (target - 2) >> 16); code[at + 1] = I(0xD, T0, T0, target - 2)
    code[patches[n + 1][0]] = (3 << 26) | ((target >> 2) & 0x3ffffff)
    emit(addiu(V0, V0, 0)); emit(R(31, 0, 0, 0, 8)); emit(NOP)      # addiu, jr $ra
t = here(); code[table_lui] = I(0xF, 0, S3, t >> 16); code[table_lui + 1] = I(0xD, S3, S3, t)
for bases in table: code.extend(bases)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
