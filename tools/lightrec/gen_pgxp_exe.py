#!/usr/bin/env python3
"""PS-X EXE: precise corners moved about by loads and stores of every width,
and by moves to the GTE's registers and back.

Every frame projects corners with the GTE, moves them between registers, its
own and the GTE's, RAM and the scratchpad as words and as halves, among plain
numbers, bytes and zeros that are moved and stored over them the same way, and
draws triangles of the words that hold a corner's two halves in the end,
whichever they are. (Not 0: Lightrec stores $zero for a register it knows to
be 0, whose places PGXP has.) What PGXP has for each such word shows in where
the triangle's edges are at a higher resolution. The camera moves by one unit
a frame. The last corners are left for the next frame to draw, in parts of RAM
and the scratchpad that nothing else is stored in: what a state has to keep.

usage: gen_pgxp_exe.py out.exe [seed]"""
import random
import struct
import sys

BASE = 0x80010000
RAM = 0x80060000
SCRATCH = 0x1f800000
rnd = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
WORDS = 12                      # in either
KEPT = 0x200                    # from there on, three words in either
REGS = list(range(8, 16))       # what is moved about
# Of the GTE's: words the projection leaves alone, one of them of a FIFO, and
# a half of one
DATA = [2, 4, 6, 20, 3]
CONTROL = [8, 9, 16, 17]
GPU, AT_RAM, AT_SCRATCH, TICK, T = 16, 17, 18, 19, 24
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def emit(*words):
    code.extend(words)

def li(rt, value):
    emit(i(15, 0, rt, value >> 16), i(13, rt, rt, value))

def here():
    return BASE + 4 * len(code)

def cop2(op, rt, rd):           # MFC2, CFC2, MTC2, CTC2: 0, 2, 4, 6
    return 18 << 26 | op << 21 | rt << 16 | rd << 11

# What follows is code of its own: compiled apart, and again once it is known
# where its accesses go
def apart():
    emit(3 << 26 | (BACK >> 2) & 0x3ffffff, 0)

def gp0(value):
    li(T, value)
    emit(i(43, GPU, T, 0))

def gp1(value):
    li(T, value)
    emit(i(43, GPU, T, 4))

def ready():
    li(25, 1 << 26)
    emit(i(35, GPU, T, 4), 0, T << 21 | 25 << 16 | T << 11 | 0x24,
         i(4, T, 0, -4), 0)

# What a half of a word is: a corner's x or y, a small number, or neither
X, Y, SMALL, OTHER = range(4)

def place(half):
    return half in (X, Y, SMALL)

regs = {n: (OTHER, OTHER) for n in REGS}
mem = {}
data = {n: (OTHER, OTHER) for n in DATA}
fifo = [(OTHER, OTHER)] * 3
control = {n: (OTHER, OTHER) for n in CONTROL}

def where():
    n = rnd.randrange(2 * WORDS)
    return n, (AT_RAM if n < WORDS else AT_SCRATCH), 4 * (n % WORDS)

def project():
    li(T, (rnd.randrange(-300, 300) & 0xffff) << 16
       | rnd.randrange(-400, 400) & 0xffff)
    emit(cop2(4, T, 0), i(9, 0, T, rnd.randrange(700, 1500)), cop2(4, T, 1),
         0, 0x4a180001, 0, 0)
    fifo[:] = fifo[1:] + [(X, Y)]

def step():
    kind = rnd.randrange(38)
    n, base, at = where()
    r = rnd.choice(REGS)
    half = rnd.randrange(2)
    if kind < 4:                                        # a corner
        project()
        if rnd.randrange(2):
            emit(cop2(0, r, 14), 0)
            regs[r] = (X, Y)
        else:
            emit(i(58, base, 14, at))                   # SWC2
            mem[n] = (X, Y)
    elif kind < 7:
        emit(i(35, base, r, at), 0)                     # LW
        regs[r] = mem[n]
    elif kind < 11:
        emit(i(43, base, r, at))                        # SW
        mem[n] = regs[r]
    elif kind < 13:                                     # LH, LHU
        emit(i(rnd.choice((33, 37)), base, r, at + 2 * half), 0)
        regs[r] = (mem[n][half],                        # and 0 or -1
                   SMALL if place(mem[n][half]) else OTHER)
    elif kind < 16:                                     # SH
        emit(i(41, base, r, at + 2 * half))
        mem[n] = ((regs[r][0], mem[n][1]) if not half
                  else (mem[n][0], regs[r][0]))
    elif kind == 16:                                    # LB, LBU
        emit(i(rnd.choice((32, 36)), base, r, at + rnd.randrange(4)), 0)
        regs[r] = (OTHER, OTHER)
    elif kind == 17:                                    # SB
        emit(i(40, base, r, at + 2 * half))
        mem[n] = tuple(OTHER if k == half else mem[n][k] for k in range(2))
    elif kind == 18:                                    # a plain place
        li(r, rnd.randrange(1, 200) << 16 | rnd.randrange(1, 300))
        regs[r] = (SMALL, SMALL)
    elif kind < 22:                                     # MTC2
        g = rnd.choice(DATA)
        emit(cop2(4, r, g), 0)
        data[g] = regs[r] if g != 3 else (OTHER, OTHER)
    elif kind < 24:                                     # MFC2
        g = rnd.choice(DATA)
        emit(cop2(0, r, g), 0)
        regs[r] = data[g]
    elif kind < 26:                                     # CTC2, CFC2
        g = rnd.choice(CONTROL)
        if kind == 24:
            emit(cop2(6, r, g), 0)
            control[g] = regs[r]
        else:
            emit(cop2(2, r, g), 0)
            regs[r] = control[g]
    elif kind == 26:                                    # LWC2
        g = rnd.choice(DATA)
        emit(i(50, base, g, at), 0)
        data[g] = mem[n] if g != 3 else (OTHER, OTHER)
    elif kind == 27:                                    # SWC2
        g = rnd.choice(DATA)
        emit(i(58, base, g, at))
        mem[n] = data[g]
    elif kind < 31:                                     # ADDU r, other, $zero
        other = rnd.choice(REGS)
        emit(other << 21 | r << 11 | 0x21)
        regs[r] = regs[other]
    elif kind < 33:                                     # a corner's x in
        # front of a number that was a halfword in all of these
        xs = [n for n in REGS if regs[n][0] in (X, Y)]
        if not xs:
            return
        x = rnd.choice(xs)
        g = rnd.choice(DATA[:-1])
        c = rnd.choice(CONTROL)
        other, last = rnd.sample([n for n in REGS if n != x], 2)
        emit(i(37, base, other, at + 2 * half), 0,
             cop2(4, other, g), 0, cop2(0, last, g), 0,
             last << 21 | other << 11 | 0x21,
             cop2(6, other, c), 0, cop2(2, last, c), 0,
             i(43, base, last, at), i(41, base, x, at))
        number = SMALL if place(mem[n][half]) else OTHER
        regs[other] = regs[last] = data[g] = control[c] = (mem[n][half], number)
        mem[n] = (regs[x][0], number)
    elif kind < 36:                                     # SWC2 of a position
        k = rnd.randrange(3)
        emit(i(58, base, 12 + k, at))
        mem[n] = fifo[k]
    elif kind == 36:                                    # MTC2 to one
        k = rnd.randrange(3)
        emit(cop2(4, r, 12 + k), 0)
        fifo[k] = regs[r]
    else:                                               # and zero
        emit(i(43, base, 0, at))
        mem[n] = (SMALL, SMALL)

emit(4 << 26 | 3, 0)                                    # over it
BACK = here()
emit(31 << 21 | 8, 0)                                   # JR $ra
li(GPU, 0x1f801810)
li(AT_RAM, RAM)
li(AT_SCRATCH, SCRATCH)
li(T, 0x40000000)
emit(0x40986000, 0, 0)                                  # MTC0 $24, SR
li(T, 0x1000)
for reg in (0, 2, 4):
    emit(cop2(6, T, reg))
for reg in (1, 3, 5, 6, 7, 27, 28):
    emit(cop2(6, 0, reg))
for reg, value in ((24, 160 << 16), (25, 120 << 16), (26, 256)):
    li(T, value)
    emit(cop2(6, T, reg))
for value in (0x00000000, 0x03000000, 0x08000001, 0x05000000,
              0x06000000 | (0x260 + 320 * 8) << 12 | 0x260,
              0x07000000 | (0x10 + 240) << 10 | 0x10):
    gp1(value)
for value in (0xe1000000, 0xe3000000, 0xe4000000 | 239 << 10 | 319,
              0xe5000000):
    gp0(value)
emit(i(9, 0, TICK, 0))

frame = here()
ready()
for value in (0x02202020, 0, 240 << 16 | 320):
    gp0(value)
emit(i(12, TICK, T, 63), cop2(6, T, 5))                 # TRX
for base in (AT_RAM, AT_SCRATCH):
    gp0(0x20408040)
    for n in range(3):
        emit(i(35, base, T, KEPT + 4 * n), 0, i(43, GPU, T, 0))
for n in range(2 * WORDS):
    emit(i(43, AT_RAM if n < WORDS else AT_SCRATCH, 0, 4 * (n % WORDS)))
    mem[n] = (SMALL, SMALL)
for r in REGS:
    emit(i(9, 0, r, 1))
    regs[r] = (SMALL, SMALL)
for _ in range(16):
    for n in range(24):
        if n % 6 == 0:
            apart()
        step()
    corners = [n for n in mem if all(map(place, mem[n]))
               and mem[n] != (SMALL, SMALL)]
    if len(corners) < 3:
        continue
    ready()
    gp0(0x20000000 | rnd.getrandbits(24) | 0x404040)
    for n in rnd.sample(corners, 3):
        emit(i(35, AT_RAM if n < WORDS else AT_SCRATCH, T, 4 * (n % WORDS)),
             0, i(43, GPU, T, 0))
for base in (AT_RAM, AT_SCRATCH):
    for n in range(3):
        project()
    for n in range(3):
        emit(i(58, base, 12 + n, KEPT + 4 * n))
li(25, 0x1f801070)
emit(i(43, 25, 0, 0))
emit(i(35, 25, T, 0), 0, i(12, T, T, 1), i(4, T, 0, -4), 0)
emit(i(9, TICK, TICK, 1), 2 << 26 | (frame >> 2) & 0x3ffffff, 0)

text = b"".join(struct.pack("<I", word) for word in code)
text += bytes(-len(text) % 2048)
assert BASE + len(text) <= (RAM & 0xffffffff)
hdr = bytearray(2048)
hdr[:8] = b"PS-X EXE"
struct.pack_into("<I", hdr, 0x10, BASE)
struct.pack_into("<I", hdr, 0x18, BASE)
struct.pack_into("<I", hdr, 0x1c, len(text))
struct.pack_into("<I", hdr, 0x30, 0x801ffff0)
with open(sys.argv[1], "wb") as output:
    output.write(hdr + text)
