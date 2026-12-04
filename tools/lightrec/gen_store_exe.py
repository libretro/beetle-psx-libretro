#!/usr/bin/env python3
"""Builds the PS-X EXE that holds lightrec's run-time guarded stores.

One store site per width (SW, SH, SB) walks a table of base pointers, so
the optimizer cannot place the site and the compiled code tests every
address at run time: RAM through KSEG0, KSEG1, KUSEG and two mirrors, the
scratchpad, an SPU register (the wrapper path), and the first word of a
function the program calls afterwards (code changed under the dynarec).
After each pass the program reads every RAM and scratchpad value back
through another alias of the same memory and calls the patched function;
a wrong value sets the error word, and the iteration count only moves
while every check holds.

Halves and bytes are read back both zero- and sign-extended.

With "spgp", every store and read-back goes through $gp, which with the
dynarec's SP GP option takes lightrec's guarded $sp/$gp path instead.

Result: checksum at 0x800F0000, iterations at +4, error word at +8.
usage: gen_store_exe.py out.exe [spgp]"""
import struct, sys

BASE = 0x80010000
RESULT = 0x800F0000

def I(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def R(rs, rt, rd, sa, fn): return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn
addiu = lambda rt, rs, i: I(9, rs, rt, i)
ori = lambda rt, rs, i: I(0xD, rs, rt, i)
andi = lambda rt, rs, i: I(0xC, rs, rt, i)
lui = lambda rt, i: I(0xF, 0, rt, i)
lw = lambda rt, rs, o: I(0x23, rs, rt, o); sw = lambda rt, rs, o: I(0x2B, rs, rt, o)
lhu = lambda rt, rs, o: I(0x25, rs, rt, o); sh = lambda rt, rs, o: I(0x29, rs, rt, o)
lbu = lambda rt, rs, o: I(0x24, rs, rt, o); sb = lambda rt, rs, o: I(0x28, rs, rt, o)
lh = lambda rt, rs, o: I(0x21, rs, rt, o); lb = lambda rt, rs, o: I(0x20, rs, rt, o)
beq = lambda rs, rt, o: I(4, rs, rt, o); bne = lambda rs, rt, o: I(5, rs, rt, o)
addu = lambda d, s, t: R(s, t, d, 0, 0x21); or_ = lambda d, s, t: R(s, t, d, 0, 0x25)
xor = lambda d, s, t: R(s, t, d, 0, 0x26)
sll = lambda d, t, sa: R(0, t, d, sa, 0); sra = lambda d, t, sa: R(0, t, d, sa, 3)
jr = lambda s: R(s, 0, 0, 0, 8); jalr = lambda s: R(s, 0, 31, 0, 9)
j = lambda t: (2 << 26) | ((t >> 2) & 0x3ffffff)
NOP = 0
ZERO, V0, V1, A0, A1 = 0, 2, 3, 4, 5
T0, T1, T2, T3, T4, T5, T6, T7 = 8, 9, 10, 11, 12, 13, 14, 15
S0, S1, S2, S3, S4, S5, S6, S7 = 16, 17, 18, 19, 20, 21, 22, 23
GP = 28
# The register the stores and read-backs address through
B = GP if len(sys.argv) > 2 and sys.argv[2] == 'spgp' else T0

# (store address, read-back alias or None)
WORDS = [
    (0x80140000, 0xA0140000),   # KSEG0 RAM
    (0xA0140010, 0x80140010),   # KSEG1 RAM
    (0x00140020, 0x80140020),   # KUSEG RAM
    (0x80340030, 0x80140030),   # mirror 1
    (0xA0740040, 0x80140040),   # mirror 3, uncached
    (0x1F800100, 0x9F800100),   # scratchpad
    (0x1F801DC0, None),         # SPU register: the wrapper
]
HALVES = [(a + 0x20, b + 0x20 if b else None) for a, b in WORDS]
BYTES = [(a + 0x31, b + 0x31 if b else None) for a, b in WORDS]

code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
fix = []
def br(mk, rs, rt, name): fix.append((len(code), mk, rs, rt, name)); emit(0)
labels = {}
def bind(n): labels[n] = here()

li(S7, RESULT)
emit(addiu(S6, ZERO, 0))          # iterations
emit(addiu(S5, ZERO, 0))          # checksum
bind('loop')
emit(sll(T0, S6, 8)); emit(xor(S4, T0, S6))   # this pass's value

def store_pass(table_label, n, store, load, mask, error_label, sload=None):
    # store: one site, n bases
    tl = len(code); emit(0); emit(0)            # li S0, table (patched)
    emit(addiu(S1, ZERO, n)); emit(addu(T1, S4, ZERO))
    bind(table_label + '_s')
    emit(lw(B, S0, 0)); emit(addiu(S1, S1, -1))
    emit(store(T1, B, 0))
    emit(addiu(T1, T1, 1))
    br(bne, S1, ZERO, table_label + '_s'); emit(addiu(S0, S0, 8))
    # check through the aliases
    tl2 = len(code); emit(0); emit(0)
    emit(addiu(S1, ZERO, n)); emit(addu(T1, S4, ZERO))
    bind(table_label + '_c')
    emit(lw(B, S0, 4)); emit(NOP)
    br(beq, B, ZERO, table_label + '_n')         # no alias: skip
    emit(NOP)
    emit(load(T2, B, 0)); emit(andi(T3, T1, mask) if mask else addu(T3, T1, ZERO))
    emit(NOP)
    br(bne, T2, T3, error_label); emit(NOP)
    emit(addu(S5, S5, T2))
    if sload:
        sh_ = 16 if mask == 0xffff else 24
        emit(sload(T2, B, 0)); emit(sll(T3, T3, sh_))
        emit(sra(T3, T3, sh_))
        br(bne, T2, T3, error_label); emit(NOP)
        emit(addu(S5, S5, T2))
    bind(table_label + '_n')
    emit(addiu(S1, S1, -1)); emit(addiu(T1, T1, 1))
    br(bne, S1, ZERO, table_label + '_c'); emit(addiu(S0, S0, 8))
    return tl, tl2

w1, w2 = store_pass('w', len(WORDS), sw, lw, 0, 'err')
h1, h2 = store_pass('h', len(HALVES), sh, lhu, 0xffff, 'err', lh)
b1, b2 = store_pass('b', len(BYTES), sb, lbu, 0xff, 'err', lb)

# Patch the function through the same word site's twin: a store whose
# base is the function's address on odd passes and RAM on even ones.
emit(andi(T0, S6, 1))
fn_lui = len(code); emit(0); fn_ori = len(code); emit(0)     # T5 = func
li(T6, 0x80140080)
br(beq, T0, ZERO, 'p_even'); emit(addu(T7, T6, ZERO))
emit(addu(T7, T5, ZERO))
bind('p_even')
emit(andi(T2, S6, 0x7fff)); emit(lui(T3, 0x2402)); emit(or_(T2, T2, T3))   # addiu v0, zero, it
emit(sw(T2, T7, 0))
emit(jalr(T5)); emit(NOP)
# odd: v0 == iteration & 0x7fff; even: v0 holds the last odd pass's value
emit(andi(T0, S6, 1))
br(beq, T0, ZERO, 'p_done'); emit(andi(T2, S6, 0x7fff))
br(bne, V0, T2, 'err'); emit(NOP)
bind('p_done')
emit(addu(S5, S5, V0))
emit(addiu(S6, S6, 1)); emit(sw(S5, S7, 0)); emit(sw(S6, S7, 4))
emit(j(labels['loop'])); emit(NOP)

bind('err')
emit(addiu(T0, ZERO, 1)); emit(sw(T0, S7, 8))
bind('hang')
emit(j(labels['hang'])); emit(NOP)

while here() & 0xff: emit(NOP)
func = here()
emit(addiu(V0, ZERO, 0)); emit(jr(31)); emit(NOP); emit(NOP)

def table(entries):
    addr = here()
    for a, b in entries:
        emit(a); emit(b or 0)
    return addr
tw = table(WORDS); th = table(HALVES); tb = table(BYTES)
for (i1, i2), t in (((w1, w2), tw), ((h1, h2), th), ((b1, b2), tb)):
    for i in (i1, i2):
        code[i] = lui(S0, t >> 16); code[i + 1] = ori(S0, S0, t & 0xffff)
code[fn_lui] = lui(T5, func >> 16); code[fn_ori] = ori(T5, T5, func & 0xffff)
for idx, mk, rs, rt, name in fix:
    code[idx] = mk(rs, rt, (labels[name] - (BASE + 4 * idx) - 4) >> 2)

text = b''.join(struct.pack('<I', w & 0xffffffff) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE); struct.pack_into('<I', hdr, 0x18, BASE)
struct.pack_into('<I', hdr, 0x1c, len(text)); struct.pack_into('<I', hdr, 0x30, 0x801ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
