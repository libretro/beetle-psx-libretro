#!/usr/bin/env python3
"""Opcodes at random, their result known from a model of the processor here:
arithmetic, multiplications and divisions, loads with their delay and in
delay slots, unaligned loads and stores, branches of every kind over a few
opcodes, short loops, and stores over code that has run, at which a compiled
block is left. Constants the compiler can follow and values it can not. Before those the
ones that went wrong once.

usage: gen_model_exe.py out.exe [cases [seed [early]]]
With "early" there are also opcodes that read a register right after a load
to it, and see what was there before.

Result and error words follow lightrec_host's selfcheck convention; on error
+12 holds the failing case (0x1000 more: the function written over), +16
the value seen."""
import random
import struct
import sys

BASE = 0x80010000
DATA = 0x80100000
WORDS = 8
M = 0xffffffff
v0, v1, a0, a1, a2, t9, s0, s1, s2, s7, ra = (
    2, 3, 4, 5, 6, 25, 16, 17, 18, 23, 31)
REGS = range(8, 14)                     # $t0-$t5
COUNT = 14                              # $t6, a loop's
A0 = 0x8c7eff80
EARLY = len(sys.argv) > 4
GTE_ON = 1 << 30                        # in the status register
# COP0's: what can be written of each; 15 is the processor's number. There is
# none from 16 on: a move from or to one does nothing
WRITTEN = {3: M, 5: M, 7: 0xff80003f, 9: M, 11: M, 12: 0xf27fff3f}

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

PATCH = i(43, s1, t9, 0)                # sw $t9, 0($s1)
ADDU = 0x21

def ext(v, bits=32):
    v &= (1 << bits) - 1
    return v - ((v >> bits - 1) << bits)

def reads(w, n):
    """Whether an opcode takes register n's value (LWL and LWR are there
    for a load that has not landed)"""
    op, rs, rt = w >> 26, w >> 21 & 31, w >> 16 & 31
    if n == rs and not (op in (15, 16, 18)
                        or op == 0 and w & 63 in (0, 2, 3, 16, 18)):
        return True
    return n == rt and (op == 0 and w & 63 not in (16, 17, 18, 19)
                        or op in (4, 5) or op >= 40
                        or op in (16, 18) and not move_read(w))

def gte(move, t, d):
    """MFC2, CFC2, MTC2 or CTC2 (0, 2, 4, 6)"""
    return 18 << 26 | move << 21 | t << 16 | d << 11

def cop0(move, t, d):
    """MFC0 or MTC0 (0, 4)"""
    return 16 << 26 | move << 21 | t << 16 | d << 11

def move_read(w):
    """Whether it is a move from a coprocessor"""
    return w >> 26 == 18 and w >> 21 & 31 in (0, 2) \
        or w >> 26 == 16 and w >> 21 & 31 == 0

def early(ops):
    """Whether an opcode reads a register right after a load to it, on any
    path"""
    branches = (1, 4, 5, 6, 7)
    for k, w in enumerate(ops):
        if w >> 26 not in (32, 33, 34, 35, 36, 37, 38) and not move_read(w):
            continue
        after = [k + 1]
        if k and ops[k - 1] >> 26 in branches:
            after.append(k + ext(ops[k - 1], 16))
        if any(reads(ops[n], w >> 16 & 31) for n in after if n < len(ops)):
            return True
    return False

class Model:
    """What a case's opcodes do on the console"""
    def __init__(self):
        self.reg = [0] * 32
        self.reg[a0], self.reg[a1], self.reg[a2] = A0, DATA, DATA
        self.hi = self.lo = 0
        self.gte = [0] * 64
        self.cop0 = [0] * 32
        self.cop0[12], self.cop0[15] = GTE_ON, 2
        self.mem = bytearray(4 * WORDS)

    def word(self, address):
        n = address - DATA & ~3
        return n, int.from_bytes(self.mem[n:n + 4], "little")

    def run(self, ops):
        pc, target, self.late = 0, None, None
        while pc < len(ops):
            after, target = target, None
            old = self.late
            jump, write, load = self.step(ops[pc])
            # the load before lands now, unless this opcode writes there
            if old and not (write and write[0] == old[0]) \
                    and not (load and load[0] == old[0]):
                self.reg[old[0]] = old[1]
            if write:
                self.reg[write[0]] = write[1] & M
            self.reg[0] = 0
            if jump is not None:
                target = pc + 1 + jump
            self.late = load
            pc = pc + 1 if after is None else after

    def step(self, w):
        reg = self.reg
        op, rs, rt = w >> 26, reg[w >> 21 & 31], reg[w >> 16 & 31]
        t, d, sa, fn = w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w & 63
        imm, simm = w & 0xffff, ext(w, 16)
        if op == 0:
            if fn == 0x10:
                return None, (d, self.hi), None
            if fn == 0x12:
                return None, (d, self.lo), None
            if fn == 0x11:
                self.hi = rs
            elif fn == 0x13:
                self.lo = rs
            elif fn in (0x18, 0x19):
                v = ext(rs) * ext(rt) if fn == 0x18 else rs * rt
                self.lo, self.hi = v & M, v >> 32 & M
            elif fn in (0x1a, 0x1b):
                a, b = (ext(rs), ext(rt)) if fn == 0x1a else (rs, rt)
                if b:
                    q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
                    self.lo, self.hi = q & M, a - q * b & M
                else:
                    self.lo, self.hi = 1 if a < 0 else M, a & M
            else:
                v = {0: lambda: rt << sa, 2: lambda: rt >> sa,
                     3: lambda: ext(rt) >> sa, 4: lambda: rt << (rs & 31),
                     6: lambda: rt >> (rs & 31),
                     7: lambda: ext(rt) >> (rs & 31),
                     0x21: lambda: rs + rt, 0x23: lambda: rs - rt,
                     0x24: lambda: rs & rt, 0x25: lambda: rs | rt,
                     0x26: lambda: rs ^ rt, 0x27: lambda: ~(rs | rt),
                     0x2a: lambda: int(ext(rs) < ext(rt)),
                     0x2b: lambda: int(rs < rt)}[fn]()
                return None, (d, v) if d else None, None
            return None, None, None
        if op in (1, 4, 5, 6, 7):
            taken = {1: ext(rs) >= 0 if t & 1 else ext(rs) < 0, 4: rs == rt,
                     5: rs != rt, 6: ext(rs) <= 0, 7: ext(rs) > 0}[op]
            return simm if taken else None, None, None
        if 9 <= op <= 15:
            v = {9: rs + simm, 10: int(ext(rs) < simm),
                 11: int(rs < (simm & M)), 12: rs & imm, 13: rs | imm,
                 14: rs ^ imm, 15: imm << 16}[op]
            return None, (t, v), None
        if w == PATCH:
            return None, None, None
        if op == 16:
            move = w >> 21 & 31
            if move & 16:
                if w & 31 == 16:        # RFE
                    sr = self.cop0[12]
                    self.cop0[12] = sr & ~15 | sr >> 2 & 15
            elif move == 4 and d < 16:
                self.cop0[d] ^= (self.cop0[d] ^ rt) & WRITTEN.get(d, 0)
            elif move == 0 and d < 16:
                return None, None, (t, self.cop0[d])
            return None, None, None
        if op == 18:
            move = w >> 21 & 31
            if move & 25:               # no such one
                return None, None, None
            n = d + 32 * (move >> 1 & 1)
            if move_read(w):
                return None, None, (t, self.gte[n])
            self.gte[n] = rt
            return None, None, None
        address = rs + simm & M
        n, v = self.word(address)
        s = 8 * (address & 3)
        if op in (32, 33, 36, 37, 35):
            bits = {0: 8, 1: 16, 3: 32}[op & 3]
            v = v >> s & (1 << bits) - 1
            return None, None, (t, ext(v, bits) & M if op < 35 else v)
        if op in (34, 38):              # a load not landed yet is seen
            had = self.late[1] if self.late and self.late[0] == t else rt
            if op == 34:
                v = v << 24 - s & M | had & (1 << 24 - s) - 1
            else:
                v = v >> s | had & ~(M >> s) & M
            return None, None, (t, v)
        if op == 42:
            v = v & ~(M >> 24 - s) | rt >> 24 - s
        elif op == 46:
            v = v & (1 << s) - 1 | rt << s & M
        else:
            mask = {40: 0xff, 41: 0xffff, 43: M}[op] << s
            v = v & ~mask | rt << s & mask
        self.mem[n:n + 4] = (v & M).to_bytes(4, "little")
        return None, None, None

# REGIMM's without a link, all 30: bit 16 says which of two one is
BRANCHES = tuple(t for t in range(32) if t & 30 != 16) + (0, 1) * 15

def any_case(rnd):
    reg = lambda: rnd.choice(REGS)
    src = lambda: rnd.choice((0,) + tuple(REGS) * 2)

    def imm():
        return rnd.choice((0, 1, 4, 0x7fff, 0x8000, 0xff00, 0xffff,
                           rnd.randrange(0x10000), rnd.randrange(0x10000)))

    def memory(op):
        size = {0: 1, 1: 2, 2: 1, 3: 4}[op & 3] if op != 46 and op != 38 else 1
        at = rnd.randrange(4 * WORDS // size) * size
        base = rnd.choice((a1, a1, a2))
        return i(op, base, src() if op >= 40 else reg(), at)

    def plain():
        n = rnd.randrange(22)
        if n < 3:
            return [PATCH]
        if n == 20:                     # of 32 bits: VXY0, and R11 and R12
            move = rnd.choice((0, 2, 4, 6))
            return [gte(move, reg() if move < 4 else src(), 0)]
        if n == 21:
            d = rnd.choice((3, 5, 6, 9, 11, 15, rnd.randrange(16, 32)))
            return [rnd.choice((cop0(0, reg(), d), cop0(4, src(), d)))]
        if n < 6:
            return [i(rnd.choice((9, 9, 10, 11, 12, 13, 14)), src(), reg(),
                      imm())]
        if n == 6:
            d = reg()
            return [i(15, 0, d, imm()), i(rnd.choice((9, 13)), d, d, imm())]
        if n < 9:
            return [r(rnd.choice((0, 2, 3)), 0, src(), reg(),
                      rnd.choice((1, 8, 16, 24, 31, rnd.randrange(32))))]
        if n < 12:
            return [r(rnd.choice((4, 6, 7, 0x21, 0x21, 0x23, 0x24, 0x25, 0x26,
                                  0x27, 0x2a, 0x2b)), src(), src(), reg())]
        if n == 12:
            return [r(rnd.choice((0x18, 0x19, 0x1a, 0x1b)), src(), src(), 0)]
        if n == 13:
            return [r(rnd.choice((0x10, 0x12)), 0, 0, reg())]
        if n == 14:
            return [r(rnd.choice((0x11, 0x13)), src(), 0, 0)]
        if n < 17:
            return [memory(rnd.choice((32, 33, 35, 36, 37, 34, 38)))]
        if n == 17:
            d, at = reg(), rnd.randrange(4 * WORDS - 3)
            pair = [i(34, a1, d, at + 3), i(38, a1, d, at)]
            return pair if rnd.randrange(2) else pair[::-1]
        if n == 18:
            d, at = src(), rnd.randrange(4 * WORDS - 3)
            pair = [i(42, a1, d, at + 3), i(46, a1, d, at)]
            return pair if rnd.randrange(2) else pair[::-1]
        return [memory(rnd.choice((40, 41, 43, 42, 46)))]

    def some(n):
        return [op for _ in range(n) for op in plain()]

    # values the compiler does not know, and memory made of them
    ops = [i(15, 0, a2, DATA >> 16)]
    for n, d in enumerate(REGS):
        ops.append(rnd.choice((r(ADDU, a0, 0, d), i(9, a0, d, 0x1111 * n),
                               r(3, 0, a0, d, 4 * n), i(13, 0, d, imm()))))
    for n in range(WORDS):
        ops.append(i(43, a1, rnd.choice(REGS), 4 * n))
    ops += [r(0x11, a0, 0, 0), r(0x13, a0, 0, 0)]
    ops += [gte(4, rnd.choice(REGS), 0), gte(6, rnd.choice(REGS), 0)]
    ops += [cop0(4, rnd.choice(REGS), d) for d in (3, 5, 9, 11)]
    for _ in range(rnd.randrange(4, 10)):
        n = rnd.randrange(6)
        if n < 3:
            ops += some(3)
            continue
        slot = plain()[:1]
        if n == 5:
            body = some(rnd.randrange(1, 4))
            ops += [i(9, 0, COUNT, 3)] + body + [i(9, COUNT, COUNT, -1),
                    i(5, COUNT, 0, -len(body) - 2)] + slot
            continue
        over = some(rnd.randrange(1, 4))
        op = rnd.choice((1, 4, 5, 6, 7))
        t = {1: rnd.choice(BRANCHES), 4: src(), 5: src()}.get(op, 0)
        ops += [i(op, src(), t, len(over) + 1)] + slot + over
    # all of it into $v0; a load has landed by then
    ops += [0, r(0x10, 0, 0, v0), r(0x12, 0, 0, v1), r(ADDU, v0, v1, v0)]
    ops += [r(ADDU, v0, d, v0) for d in REGS]
    for n in range(WORDS):
        ops += [i(35, a1, v1, 4 * n), 0, r(ADDU, v0, v1, v0)]
    return ops

# The fields that opcodes have no use for, of SPECIAL by function and of the
# others by opcode: the console does not look at them
UNUSED = {0: (21,), 2: (21,), 3: (21,), 0x10: (21, 16, 6), 0x12: (21, 16, 6),
          0x11: (16, 11, 6), 0x13: (16, 11, 6), 0x18: (11, 6), 0x19: (11, 6),
          0x1a: (11, 6), 0x1b: (11, 6)}
UNUSED_OP = {6: (16,), 7: (16,), 15: (21,), 16: (0, 6), 18: (0, 6)}

def stray(rnd, w):
    """The opcode, or one that does the same with other bits there"""
    if not w or rnd.randrange(3):
        return w
    op, rs = w >> 26, w >> 21 & 31
    for at in UNUSED_OP.get(op, ()) if op else UNUSED.get(w & 63, (6,)):
        w |= rnd.choice((0, rs) + tuple(REGS)) << at
    return w

def case(rnd):
    while True:
        ops = [stray(rnd, w) for w in any_case(rnd)]
        if EARLY or not early(ops):
            return ops

T0, T1, T2, T3, T4, T5 = REGS

def out(d):
    return r(ADDU, v0, d, v0)

# Each of these went wrong once
FIXED = (
    # a register shifted onto itself by a constant whose low bits are 0
    [i(13, 0, T1, 0x8000), r(3, 0, a0, T3, 12), i(5, T2, T1, 4),
     r(4, T1, T3, T3), out(T0), out(T1), out(T2), out(T3)],
    # the AND of a value extended with its sign and one without
    [r(3, 0, a0, T2, 8), r(ADDU, 0, a0, T5), r(2, 0, T5, T0, 24),
     r(0x24, T2, T5, T4), r(0x13, T5, 0, 0), i(1, T4, 1, 2),
     r(0x12, 0, 0, v1), out(v1)],
    # times 0x80000000, with a sign and without
    [i(9, a0, T3, 13107), i(15, 0, T4, 0x8000), r(0x18, T4, T3, 0),
     r(0x10, 0, 0, v0), r(0x19, T4, T3, 0), r(0x10, 0, 0, T0), out(T0)],
    # 0x80000000 / -1
    [i(15, 0, T0, 0x8000), i(9, 0, T1, 0xffff), r(0x1a, T0, T1, 0),
     r(0x12, 0, 0, v0), r(0x10, 0, 0, T0), out(T0)],
    # what LWL leaves of a known value, by the whole address
    [i(15, 0, a2, DATA >> 16), i(13, 0, T3, 0xcad0), r(ADDU, a0, 0, T5),
     i(34, a2, T3, 15), PATCH,
     r(4, T3, T5, T1), out(T1)],
    # a branch never taken, a load in its delay slot that its target reads
    [r(ADDU, a0, 0, T2), i(13, 0, T3, 0xffff), i(7, 0, 0, 2),
     i(38, a1, T2, 18), i(35, a1, T0, 24), r(0x19, T2, T3, 0),
     r(0x10, 0, 0, v0)],
    # one dropped where another leads to
    [i(5, a0, 0, 2), 0, out(a0), i(1, 0, 0, 2), i(35, a1, T1, 8), 0,
     out(T1), out(a0)],
    # the bits that the status register and the debugger's do not have
    [i(15, 0, T0, 0x4d80), i(13, T0, T0, 0xd5), cop0(4, T0, 12), 0, 0,
     cop0(0, T1, 12), 0, out(T1), i(15, 0, T0, 0x4000), cop0(4, T0, 12), 0, 0,
     i(15, 0, T0, 0x7f), i(13, T0, T0, 0xffff), cop0(4, T0, 7), 0, 0,
     cop0(0, T1, 7), 0, out(T1), cop0(4, 0, 7)],
    # what is neither a move from or to the GTE nor a command of it
    # (RTPS is command 1, and writes to SXY2)
    [i(9, 0, T0, 0x1234), gte(4, T0, 14), 0, gte(5, 0, 14), gte(1, T0, 0) | 1,
     gte(7, 0, 0) | 1, 0, 0, gte(0, T1, 14), 0, out(T0), out(T1)],
    # RFE by its low five bits; what has others there is none
    [i(15, 0, T0, 0x4000), i(13, T0, T0, 0x11), cop0(4, T0, 12), 0, 0,
     0x42000000, 0, 0, cop0(0, T1, 12), 0, out(T1),
     0x43e00010, 0, 0, cop0(0, T1, 12), 0, out(T1),
     i(15, 0, T0, 0x4000), cop0(4, T0, 12), 0],
)
# and these, where a register is read right after a load to it
FIXED_EARLY = (
    # by a store, a branch, the opcode a branch leads to
    [r(ADDU, a0, 0, T0), i(35, a1, T0, 8), i(43, a1, T0, 8), out(T0),
     i(35, a1, T1, 8), 0, out(T1), out(T1)],
    [r(3, 0, a0, T5, 20), i(34, a2, T3, 31), i(6, T3, 0, 4),
     i(46, a1, T1, 1), out(T5), 0, out(v1), 0],
    [i(13, 0, T0, 0xff00), i(7, T0, 0, 3), r(0x25, T4, T0, T5),
     i(34, a1, T2, 3), i(38, a1, T2, 0), r(ADDU, T2, T1, T0), out(T0)],
    # after loads to it in a row
    [r(ADDU, a0, 0, T1), i(38, a1, T1, 14), i(34, a1, T1, 17),
     i(36, a1, T1, 16), r(0, 0, T1, T4, 24), out(T4), out(T1)],
    [r(3, 0, a0, T2, 8), i(38, a1, T2, 21), i(34, a1, T2, 24),
     i(9, T2, T0, 0), out(T0), out(T2)],
    # after a load in a delay slot, taken, not taken and never taken
    [r(ADDU, a0, 0, T3), i(6, T0, 0, 3), i(34, a1, T3, 10),
     r(0x11, T2, 0, 0), r(2, 0, T3, T3, 18), i(37, a1, T3, 28),
     r(0x11, T3, 0, 0), r(0x10, 0, 0, v0)],
    [r(3, 0, a0, T0), i(5, T0, 0, 1), i(32, a2, T0, 16), out(T0), out(T0)],
    [r(3, 0, a0, T0), i(4, T0, 0, 1), i(32, a2, T0, 16), out(T0), out(T0)],
    [r(3, 0, a0, T0), i(5, T0, T0, 2), i(32, a2, T0, 16), out(T0), out(T0)],
    # and a load that landed before the one after it
    [r(ADDU, a0, 0, T2), i(32, a1, T2, 21), r(0x19, T2, T2, 0),
     i(38, a1, T2, 27), i(42, a1, T2, 12), i(35, a1, v0, 12), 0],
)

def result(ops):
    model = Model()
    model.run(ops)
    return model.reg[v0]

code = []
symbols = {}
fixups = []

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

rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
CASES = [case(rnd) for _ in range(int(sys.argv[2])
                                  if len(sys.argv) > 2 else 96)]
CASES[:0] = FIXED + (FIXED_EARLY if EARLY else ())

li(s7, 0x800f0000)
li(t9, 1 << 30)                         # the GTE is on
emit(cop0(4, t9, 12), 0)
emit(r(ADDU, 0, 0, s2))
label("loop")
for n, ops in enumerate(CASES):
    fixups.append((len(code), "hi", 0, s1, "victim"))
    fixups.append((len(code) + 1, "lo", s1, s1, "victim"))
    emit(0, 0)
    li(a0, A0)
    li(a1, DATA)
    emit(i(9, s2, s2, 1), i(12, s2, s2, 0x7fff))
    emit(i(15, 0, t9, 0x2402), r(0x25, s2, t9, t9))
    emit(PATCH)
    jump(3, "clear")
    jump(3, f"case{n}")
    li(a0, result(ops))
    emit(i(9, 0, v1, n))
    branch(5, v0, a0, "error")
    # run enough for the function to be compiled again
    for _ in range(3):
        jump(3, "victim")
        branch(5, v0, s2, "error", i(9, 0, v1, 0x1000 + n))
emit(i(35, s7, s0, 4), 0)
emit(i(9, s0, s0, 1), i(43, s7, s0, 4))
jump(2, "loop")
label("error")
emit(i(43, s7, v1, 12), i(43, s7, v0, 16))
emit(i(9, 0, v1, 1), i(43, s7, v1, 8))
label("halt")
jump(2, "halt")
for n, ops in enumerate(CASES):
    label(f"case{n}")
    emit(*ops)
    emit(r(8, ra, 0, 0), 0)
# what every case finds, set in a block of its own
label("clear")
emit(i(15, 0, a2, DATA >> 16))
emit(*[r(ADDU, 0, 0, d) for d in (v0, v1) + tuple(REGS)])
emit(*[i(43, a1, 0, 4 * n) for n in range(WORDS)])
emit(r(0x11, 0, 0, 0), r(0x13, 0, 0, 0), r(8, ra, 0, 0), 0)
emit(*([0] * 8))
label("victim")
emit(i(9, 0, v0, 0), r(8, ra, 0, 0), 0)

for pc, op, rs, rt, name in fixups:
    dest = symbols[name]
    address = BASE + 4 * dest
    if op == "hi":
        code[pc] = i(15, 0, rt, address >> 16)
    elif op == "lo":
        code[pc] = i(13, rs, rt, address)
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
