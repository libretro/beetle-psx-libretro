#!/usr/bin/env python3
"""A function that is written anew in every pass and called about a frame
later: with states that are gone back to in between, its code is the next
pass's for a while and this one's again, and what it returns has to be this
pass's all the time. One other function never changes. The last words of the
patches' memory, whose end a state does not have where it is clear, are this
pass's from the call to the wait for the next, and clear in that one.

usage: gen_ahead_exe.py out.exe address-of-the-function

Result and error words follow lightrec_host's selfcheck convention; on error
+12 holds what was returned, +16 the pass."""
import struct
import sys

BASE = 0x80010000
FUNCTION = int(sys.argv[2], 0)
RESULT = 0x800f0000
LAST = 0x809ffff0
v0, a0, a1, t0, t1, t2, s0, s1, s2, s3, s7, ra = 2, 4, 5, 8, 9, 10, 16, 17, 18, 19, 23, 31
code = []

def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)

def li(rt, value):
    code.extend((i(15, 0, rt, value >> 16), i(13, rt, rt, value)))

def call(reg):
    code.extend((reg << 21 | ra << 11 | 9, 0))

def error(rs, rt):                      # unless they are the same
    code.extend((i(4, rs, rt, 6), 0, i(43, s7, v0, 12), i(43, s7, s2, 16),
                 i(43, s7, ra, 8), i(4, 0, 0, -1), 0))

def wait(reg, base, mask):              # base + (reg * 1021 & mask) turns
    code.extend((i(9, 0, t0, 1021), reg << 21 | t0 << 16 | 25, t1 << 11 | 18,
                 i(12, t1, t1, mask)))
    li(t2, base)
    code.extend((t1 << 21 | t2 << 16 | t1 << 11 | 33,
                 i(5, t1, 0, -1), i(9, t1, t1, -1)))

li(s7, RESULT)
code.extend(i(43, s7, 0, 4 * n) for n in range(5))
li(s0, FUNCTION)
li(a0, 0x03e00008)                      # jr $ra
code.extend((i(43, s0, a0, 0), i(9, 0, s2, 0)))
li(a1, LAST)
li(s3, BASE)
same = len(code) - 1
li(s1, 0x24020000)                      # addiu $v0, $zero, the pass
loop = len(code)
code.extend((i(9, s2, s2, 1), i(12, s2, s2, 0x7fff),
             s1 << 21 | s2 << 16 | t0 << 11 | 37, i(43, s0, t0, 4)))
code.extend((i(35, a1, v0, 0), 0))
error(v0, 0)
code.append(i(43, a1, s2, 0))
call(s0)
error(v0, s2)
wait(s2, 20000, 0x7fff)
for _ in range(4):
    call(s0)
    error(v0, s2)
call(s3)
code.append(i(9, 0, t0, 77))
error(v0, t0)
code.extend((i(35, a1, v0, 0), 0))
error(v0, s2)
code.append(i(43, a1, 0, 0))
code.extend((i(35, s7, t0, 4), 0, i(9, t0, t0, 1), i(43, s7, t0, 4)))
wait(s2, 5000, 0x3fff)
code.extend((2 << 26 | (BASE // 4 + loop) & 0x3ffffff, 0))
at = BASE + 4 * len(code)
code.extend((ra << 21 | 8, i(9, 0, v0, 77)))
code[same - 1:same + 1] = (i(15, 0, s3, at >> 16), i(13, s3, s3, at))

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
