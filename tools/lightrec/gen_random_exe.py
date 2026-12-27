#!/usr/bin/env python3
"""Random programs: arithmetic, loads and stores, branches with and without a
link, and branches in the delay slots of branches. Every program starts from
registers of its own and ends at the same place; all its registers and HI, LO
go into one sum, which the loop makes anew in every pass. The console has one
right answer, so every CPU mode must give the same sum.

What they load and store is in RAM, in any segment and mirror, or in the
scratchpad, at an address the code makes or one it has loaded. Some also store
over code, in branches' delay slots too: a word of their own or of a program
before them, or part of it, as it is there already, so that the instruction
cache does not matter.

usage: gen_random_exe.py out.exe [seed] [programs]

Left out, as Lightrec does not have them: opcodes that read a register in the
delay slot of the load that writes it, and exceptions in delay slots."""
import random
import struct
import sys

BASE = 0x80010000
DATA = 0x800f1000           # what programs load and store: 256 bytes
SCRATCH = 0x1f800000        # or here
REGS = 0x800f1200           # where a program leaves its registers
RESULT = 0x800f0000
LENGTH = 48
SEED = int(sys.argv[2]) if len(sys.argv) > 2 else 1
COUNT = int(sys.argv[3]) if len(sys.argv) > 3 else 1200
rnd = random.Random(SEED)

# $23: a word of code, $24: where a program ends, with room for the branches
# behind it, $25: its memory, $26 and $27: the test's own
OWN = (23, 24, 25, 26, 27)
USED = [n for n in range(1, 32) if n not in OWN]
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def r(fn, rs, rt, rd, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def here():
    return BASE + 4 * len(code)

def any_reg():
    n = rnd.randrange(32)
    return 0 if n in OWN else n

def number():
    return rnd.choice((0, 1, 2, 0xffffffff, 0x80000000, 0x7fffffff, 0xffff,
                       0x10000, rnd.getrandbits(32), rnd.getrandbits(32),
                       rnd.getrandbits(8), 0xffffffff - rnd.getrandbits(8)))

def arithmetic():
    rs, rt, rd, imm = any_reg(), any_reg(), any_reg(), rnd.getrandbits(16)
    if rnd.randrange(8) == 0:
        imm = 0
    kind = rnd.randrange(30)
    if kind < 8:
        op = 9 + rnd.randrange(7)                       # ADDIU to LUI
        return i(op, 0 if op == 15 else rs, rt, imm)
    if kind < 11:
        return r((0, 2, 3)[kind - 8], 0, rt, rd, rnd.randrange(32))
    if kind < 14:
        return r((4, 6, 7)[kind - 11], rs, rt, rd)
    if kind < 18:
        return r((16, 18)[kind & 1], 0, 0, rd)          # MFHI, MFLO
    if kind < 20:
        return r((17, 19)[kind & 1], rs, 0, 0)          # MTHI, MTLO
    if kind < 24:
        return r(kind + 4, rs, rt, 0)                   # MULT to DIVU
    return r((33, 35, 36, 37, 38, 39, 42, 43)[rnd.randrange(8)], rs, rt, rd)

def memory():
    op = rnd.choice((32, 33, 34, 35, 36, 37, 38, 40, 41, 42, 43, 46))
    offset = rnd.randrange(256)
    if op in (33, 37, 41):
        offset &= ~1
    if op in (35, 43):
        offset &= ~3
    return i(op, 25, any_reg(), offset)

def store():                            # to memory, or over the word of code
    if rnd.randrange(2):
        return i(rnd.choice((40, 41, 43, 43)), 25, any_reg(),
                 rnd.randrange(64) * 4)
    op = rnd.choice((40, 41, 43, 43, 43, 42, 46))       # SWL with its top byte
    return i(op, 24, 23, at + (3 if op == 42 else 0))

def branch():
    ahead, kind = 1 + rnd.randrange(4), rnd.randrange(16)
    if kind == 0:                                       # JR or JALR to the end
        return r(8, 24, 0, 0) if rnd.randrange(2) else r(9, 24, 0, any_reg())
    if kind < 3:                                        # J or JAL
        return (1 + kind) << 26 | ((here() >> 2) + 1 + ahead) & 0x3ffffff
    if kind < 9:
        return i(4 + rnd.randrange(2), any_reg(), any_reg(), ahead)
    if kind < 12:
        return i(6 + rnd.randrange(2), any_reg(), 0, ahead)
    return i(1, any_reg(), rnd.choice((0, 1, 16, 17)), ahead)

def program(kind):                      # 4 and 5 are of all of it
    end = here() + 4 * (LENGTH + 12)
    while here() < end - 48:
        if kind >= 2 and rnd.randrange(4) == 0:
            code.append(branch())
            if kind >= 4 and rnd.randrange(2):
                code.append(store())
            elif kind != 3:
                code.append(arithmetic())
        elif kind >= 4 and rnd.randrange(8) == 0:
            code.append(store())
        elif kind in (1, 4, 5) and rnd.randrange(2):
            word = memory()
            code.append(word)
            if word >> 26 < 40:
                code.append(0)
        else:
            code.append(arithmetic())
    while here() < end:                                 # as far as they go
        code.append(0)

# registers to memory, then into the sum: $27 is where to go on
code.append(0x40806000)                                 # MTC0 $zero, SR
code.append(0)
start = len(code)
code.extend((0, 0))
collect = here()
code.extend(li(26, REGS))
code.extend(i(43, 26, n, 4 * n) for n in range(32) if n not in OWN)
code.extend((r(16, 0, 0, 8), i(43, 26, 8, 4 * 24), r(18, 0, 0, 8),
             i(43, 26, 8, 4 * 25), i(43, 26, 0, 4 * 26), i(43, 26, 0, 4 * 27)))
code.extend(li(9, RESULT))
code.extend((i(35, 9, 10, 32), i(9, 26, 11, 128)))
code.extend((i(35, 26, 8, 0), i(9, 26, 26, 4), r(0, 0, 10, 12, 5),
             r(2, 0, 10, 10, 27), r(37, 10, 12, 10), i(5, 26, 11, -6),
             r(33, 10, 8, 10)))
code.extend((r(8, 27, 0, 0), i(43, 9, 10, 32)))

code[start] = 2 << 26 | (here() >> 2) & 0x3ffffff
loop = here()
code.extend(li(9, RESULT))                              # a new sum
code.append(i(43, 9, 0, 32))
code.extend(li(9, DATA))                                # and new memory
code.extend(li(8, SCRATCH))
code.extend(i(43, base, 9, 4 * n) for n in range(64) for base in (9, 8))
for n in range(COUNT):
    base = rnd.choice((DATA, DATA, DATA & 0x1fffffff, DATA | 0x20000000,
                       DATA + 0x200000 * rnd.randrange(4), SCRATCH,
                       SCRATCH | 0x80000000))
    loaded = rnd.randrange(2)
    if loaded:
        code.extend(li(8, base) + li(9, RESULT))
        code.extend((i(43, 9, 8, 48), i(35, 9, 25, 48)))
    code.extend(li(8, number()))
    code.append(r(17, 8, 0, 0))
    code.extend(li(8, number()))
    code.append(r(19, 8, 0, 0))
    for reg in USED:
        code.extend(li(reg, number()))
    if not loaded:
        code.extend(li(25, base))
    code.extend(li(24, here() + 4 * (4 + LENGTH)))
    at = -4 * rnd.randrange(1, LENGTH if rnd.randrange(2) else 200)
    code.extend((i(35, 24, 23, at), 0))
    program(n % 6)
    code.extend(li(27, here() + 16))
    code.extend((2 << 26 | (collect >> 2) & 0x3ffffff, 0))
code.extend(li(13, RESULT))
code.extend((i(35, 13, 10, 32), 0))
for base in (DATA, SCRATCH):                            # its memory, too
    code.extend(li(9, base))
    code.extend(li(11, base + 256))
    code.extend((i(35, 9, 8, 0), i(9, 9, 9, 4), r(0, 0, 10, 12, 5),
                 r(2, 0, 10, 10, 27), r(37, 10, 12, 10), i(5, 9, 11, -6),
                 r(33, 10, 8, 10)))
code.extend((i(43, 13, 10, 0), i(35, 13, 8, 4), 0, i(9, 8, 8, 1),
             i(43, 13, 8, 4), 2 << 26 | (loop >> 2) & 0x3ffffff, 0))

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
assert BASE + len(text) <= RESULT, "too many programs"
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
