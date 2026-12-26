#!/usr/bin/env python3
"""A jump to an address where there is no memory, in the middle of a frame:
lightrec gives up there, and the interpreter has to end the frame it was in.
The console raises an exception; the handler goes back to the loop, which
counts on. In the loop, a branch goes to a branch that is never taken:
whatever that is compiled to, it must be there to go to.

Result words follow lightrec_host's selfcheck convention."""
import struct
import sys

BASE = 0x80010000
AT = 20000                  # passes before the jump
code = []
symbols = {}
fixups = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def li(rt, value):
    return [i(15, 0, rt, value >> 16), i(13, rt, rt, value)]

def branch(op, rs, rt, name, slot=0):
    fixups.append((len(code), op, rs, rt, name))
    code.extend((0, slot))

code.extend((0x40806000, 0))                            # MTC0 $zero, SR
handler = [0] * 4
code.extend(li(4, 0x80000080))
for n in range(4):                                      # j loop; rfe
    handler[n] = len(code)
    code.extend((0, 0, i(43, 4, 8, 4 * n)))
code.extend(li(23, 0x800f0000))
code.extend(li(17, AT))
symbols["loop"] = len(code)
code.extend((i(35, 23, 16, 4), 0, i(9, 16, 16, 1), i(43, 23, 16, 4)))
code.append(i(12, 16, 9, 1))                            # odd passes
branch(5, 9, 0, "never")
code.append(0)
symbols["never"] = len(code)
branch(1, 0, 0, "error")                                 # BLTZ $zero
branch(5, 16, 17, "loop")
code.extend(li(8, 0x10000000))
code.extend((8 << 21 | 8, 0))                           # JR
symbols["error"] = len(code)
code.extend((i(9, 0, 3, 1), i(43, 23, 3, 8)))
symbols["halt"] = len(code)
branch(4, 0, 0, "halt")

loop = BASE + 4 * symbols["loop"]
words = li(26, loop) + [26 << 21 | 8, 0x42000010]
for n in range(4):
    code[handler[n]:handler[n] + 2] = li(8, words[n])
for pc, op, rs, rt, name in fixups:
    code[pc] = i(op, rs, rt, symbols[name] - pc - 1)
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
