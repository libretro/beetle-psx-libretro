#!/usr/bin/env python3
"""PS-X EXE that draws lines of every slope once, and the picture they make
(line_lanes.sh). The picture comes from the console's own walk: one pixel
for each step along the longer axis, from left to right.
usage: gen_line_exe.py out.exe out.ppm"""
import random, struct, sys
BASE = 0x80010000
WIDTH, HEIGHT = 320, 240
S1, T0 = 17, 8
code = []
def li32(r, v):
    code.append((0xF << 26) | (r << 16) | (v >> 16))
    code.append((0xD << 26) | (r << 21) | (r << 16) | (v & 0xffff))
def send(v, reg=0):
    li32(T0, v); code.append((0x2B << 26) | (S1 << 21) | (T0 << 16) | reg)
def step(delta, steps):
    d = delta << 32
    if d < 0: return -((-d + steps - 1) // steps)
    return (d + steps - 1) // steps if d > 0 else 0
picture = bytearray(WIDTH * HEIGHT * 3)
def line(x0, y0, x1, y1, color):
    send(0x40000000 | color)
    send((y0 & 0xffff) << 16 | (x0 & 0xffff)); send((y1 & 0xffff) << 16 | (x1 & 0xffff))
    steps = max(abs(x1 - x0), abs(y1 - y0))
    if x0 >= x1: x0, y0, x1, y1 = x1, y1, x0, y0
    dx = step(x1 - x0, steps) if steps else 0
    dy = step(y1 - y0, steps) if steps else 0
    x = (x0 << 32) + (1 << 31) - 1024
    y = (y0 << 32) + (1 << 31) - (1024 if dy < 0 else 0)
    for _ in range(steps + 1):
        px, py = x >> 32, y >> 32
        if 0 <= px < WIDTH and 0 <= py < HEIGHT:
            at = (py * WIDTH + px) * 3
            picture[at:at + 3] = struct.pack('<I', color)[:3]
        x += dx; y += dy
li32(S1, 0x1F801810)
for v in (0x00000000, 0x03000000, 0x08000001, 0x06C60260, 0x07040010): send(v, 4)
send(0xE1000400); send(0xE3000000); send(0xE4000000 | (239 << 10) | 319)
send(0xE5000000); send(0xE6000000)
send(0x02000000); send(0); send(240 << 16 | 320)
rng = random.Random(1)
for i in range(300):
    color = rng.randrange(1, 1 << 15)
    color = (color & 31) << 3 | (color >> 5 & 31) << 11 | (color >> 10) << 19
    x, y = rng.randrange(-20, 340), rng.randrange(-20, 260)
    reach = 90 if i % 3 == 0 else 14
    line(x, y, x + rng.randrange(-reach, reach + 1), y + rng.randrange(-reach, reach + 1), color)
code += [0x1000FFFF, 0]
text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * (-len(text) % 0x800)
header = bytearray(0x800); header[0:8] = b'PS-X EXE'
struct.pack_into('<4I', header, 0x10, BASE, 0, BASE, len(text))
struct.pack_into('<I', header, 0x30, 0x801FFFF0)
open(sys.argv[1], 'wb').write(bytes(header) + text)
open(sys.argv[2], 'wb').write(b'P6\n%d %d\n255\n' % (WIDTH, HEIGHT) + bytes(picture))
