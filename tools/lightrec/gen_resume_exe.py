#!/usr/bin/env python3
"""A store into code that has run, made between two instructions that belong
together: a constant or a sign extension in two steps, a load and its
extension, a constant and the branch on it; then opcodes at random. The compiled block stops at such
a store and the code goes on from there, where every register has to be what
the instructions before it made it. A break between the two likewise.

The store gives a function the constant it returns in this pass, so what it
returns next shows that the code written is the code that runs.

Result and error words follow lightrec_host's selfcheck convention; on error
+12 holds the failing case, +16 the value seen."""
import random
import struct
import sys

BASE = 0x80010000
code = []
symbols = {}
fixups = []
zero, v0, v1, a0, a1, t0, t1, t2, t9, s0, s1, s2, s7, ra = (
    0, 2, 3, 4, 5, 8, 9, 10, 25, 16, 17, 18, 23, 31)
HALF = 0x80100000

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def shift(rt, rd, sa, fn):
    return rt << 16 | rd << 11 | sa << 6 | fn

def move(rd, rs):
    return rs << 21 | rd << 11 | 0x21

def emit(*ops):
    code.extend(ops)

def label(name):
    symbols[name] = len(code)

def jump(op, name, slot=0):
    fixups.append((len(code), op, 0, 0, name))
    emit(0, slot)

def branch(op, rs, rt, name, slot=0):
    fixups.append((len(code), op, rs, rt, name))
    emit(0, slot)

def li(rt, value):
    emit(i(15, 0, rt, value >> 16), i(13, rt, rt, value))

def store(addr, value):
    li(a0, addr)
    li(t0, value)
    emit(i(43, a0, t0, 0))

lui, ori, addiu = 15, 13, 9
SLL, SRA = 0, 3
patch = i(43, s1, t9, 0)                # sw $t9, 0($s1)

# $a0 = 0xff80 | 0x7e0000, $a1 -> that in memory; the result in $v0
CASES = (
    ((i(lui, 0, v0, 0x1234), patch, i(ori, v0, v0, 0x5678)), 0x12345678),
    ((i(lui, 0, v0, 0x1235), patch, i(addiu, v0, v0, -1)), 0x1234ffff),
    ((shift(a0, v0, 16, SLL), patch, shift(v0, v0, 16, SRA)), 0xffffff80),
    ((shift(a0, a0, 16, SLL), patch, shift(a0, v0, 16, SRA),
      move(a0, zero)), 0xffffff80),
    ((shift(a0, t0, 24, SLL), patch, shift(t0, v0, 24, SRA),
      move(t0, zero)), 0xffffff80),
    ((i(37, a1, v0, 0), 0, shift(v0, v0, 16, SLL), patch,
      shift(v0, v0, 16, SRA)), 0xffffff80),
    ((i(37, a1, t0, 0), patch, shift(t0, t0, 16, SLL),
      shift(t0, v0, 16, SRA), move(t0, zero)), 0xffffff80),
    # bnez $t0, +3 with $t0 set anew in its delay slot
    ((i(addiu, 0, v0, 1), i(addiu, 0, t0, 1), patch, i(5, t0, 0, 3),
      i(addiu, 0, t0, 0), 0, i(addiu, 0, v0, 2), 0), 1),
    ((i(lui, 0, v0, 0x1234), 0x0000004d, i(ori, v0, v0, 0x5678), patch),
     0x12345678),
    # 0x80000000 - 1 is positive
    ((shift(a0, v0, 24, SLL), patch, i(addiu, v0, v0, -1),
      shift(v0, v0, 24, SRA)), 0x7f),
    ((i(lui, 0, v0, 0x1234), 0x60000000, i(ori, v0, v0, 0x5678), patch),
     0x12345678),
)

HALF_VALUE = 0x007eff80

def random_case(rnd):
    """Opcodes on $t0-$t3 with stores among them, and the sum of the four"""
    ops = [i(ori, 0, r, 0) for r in range(8, 12)]
    reg = dict.fromkeys(range(8, 12), 0)
    ext = lambda v, bits: (v & ((1 << bits) - 1)) - ((v >> bits - 1 & 1) << bits)

    def step():
        d, s = rnd.randrange(8, 12), rnd.randrange(8, 12)
        n, imm = rnd.randrange(14), rnd.randrange(0x10000)
        if n == 0:
            return i(lui, 0, d, imm), d, imm << 16
        if n == 1:
            return i(ori, d, d, imm), d, reg[d] | imm
        if n == 2:
            return i(addiu, d, d, imm), d, reg[d] + ext(imm, 16)
        if n == 3:
            sa = rnd.choice((16, 24))
            return shift(s, d, sa, SLL), d, reg[s] << sa
        if n == 4:
            sa = rnd.choice((16, 24))
            return shift(s, d, sa, SRA), d, ext(reg[s], 32) >> sa
        if n == 5:
            return i(12, s, d, 0xffff), d, reg[s] & 0xffff
        if n == 6:
            return s << 21 | d << 16 | d << 11 | 0x26, d, reg[s] ^ reg[d]
        if n == 7:
            return i(addiu, 0, d, imm & 3), d, imm & 3
        if n == 8:
            return s << 21 | d << 16 | d << 11 | 0x23, d, reg[s] - reg[d]
        if n == 9:
            return shift(s, d, 16, 2), d, reg[s] >> 16
        if n == 10:
            return (s << 21 | d << 16 | d << 11 | 0x2a, d,
                    int(ext(reg[s], 32) < ext(reg[d], 32)))
        if n == 11:
            return (s << 21 | d << 16 | d << 11 | 0x2b, d,
                    int(reg[s] < reg[d]))
        if n == 12:
            return s << 21 | d << 16 | d << 11 | 0x21, d, reg[s] + reg[d]
        return i(rnd.choice((36, 37)), a1, d, 0), d, None

    for _ in range(24):
        if rnd.randrange(3) == 0:
            ops.append(patch)
            continue
        op, d, value = step()
        if rnd.randrange(6) == 0 and value is not None:
            # a branch over one opcode, this one in its delay slot
            r = rnd.randrange(8, 12)
            taken = reg[r] != 0
            reg[d] = value & 0xffffffff
            ops += [i(5, r, 0, 2), op]
            op, d, value = step()
            while value is None:
                op, d, value = step()
            ops.append(op)
            if not taken:
                reg[d] = value & 0xffffffff
            continue
        ops.append(op)
        if value is None:
            value = HALF_VALUE & (0xff if op >> 26 == 36 else 0xffff)
            ops.append(rnd.choice((0, patch)))
        reg[d] = value & 0xffffffff
    ops += [move(v0, 8)] + [r << 21 | v0 << 16 | v0 << 11 | 0x21
                            for r in (9, 10, 11)]
    return ops, sum(reg.values()) & 0xffffffff

rnd = random.Random(1)
CASES += tuple(random_case(rnd) for _ in range(int(sys.argv[2])
                                               if len(sys.argv) > 2 else 48))

li(s7, 0x800f0000)
emit(0x40806000, 0)                     # mtc0 $zero, SR: RAM's vectors
for n, word in enumerate((
        0x401a7000,                     # mfc0 $k0, EPC
        0,
        i(addiu, 26, 26, 4),
        0x03400008,                     # jr $k0
        0x42000010)):                   # rfe
    store(0x80000080 + 4 * n, word)
store(HALF, HALF_VALUE)
emit(move(s2, zero))

label("loop")
for n, (ops, expected) in enumerate(CASES):
    fixups.append((len(code), "hi", 0, s1, "victim"))
    fixups.append((len(code) + 1, "lo", s1, s1, "victim"))
    emit(0, 0)
    li(a0, HALF_VALUE)
    li(a1, HALF)
    emit(i(addiu, s2, s2, 1), i(12, s2, s2, 0x7fff))
    emit(i(lui, 0, t9, 0x2402), s2 << 21 | t9 << 16 | t9 << 11 | 0x25)
    emit(move(t0, zero), move(v0, zero))
    jump(3, f"case{n}")
    li(t1, expected)
    emit(i(addiu, 0, v1, n))
    branch(5, v0, t1, "error")
    # run enough for the function to be compiled again
    for _ in range(3):
        jump(3, "victim")
        branch(5, v0, s2, "error", i(addiu, 0, v1, 0x1000 + n))

emit(i(35, s7, s0, 4), 0)
emit(i(addiu, s0, s0, 1), i(43, s7, s0, 4))
jump(2, "loop")

label("error")
emit(i(43, s7, v1, 12), i(43, s7, v0, 16))
emit(i(addiu, 0, v1, 1), i(43, s7, v1, 8))
label("halt")
jump(2, "halt")

for n, (ops, expected) in enumerate(CASES):
    label(f"case{n}")
    emit(*ops)
    emit(ra << 21 | 8, 0)

emit(*([0] * 8))
label("victim")
emit(i(addiu, 0, v0, 0), ra << 21 | 8, 0)

for pc, op, rs, rt, name in fixups:
    dest = symbols[name]
    address = BASE + 4 * dest
    if op == "hi":
        code[pc] = i(lui, 0, rt, address >> 16)
    elif op == "lo":
        code[pc] = i(ori, rs, rt, address)
    elif op in (2, 3):
        code[pc] = (op << 26) | ((BASE // 4 + dest) & 0x3ffffff)
    else:
        code[pc] = i(op, rs, rt, dest - pc - 1)
text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
