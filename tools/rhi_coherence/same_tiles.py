#!/usr/bin/env python3
"""Whether the shapes that gen_keep_exe.py's `redrawn` draws by way of a
texture are, at the internal resolution, those it draws at once.

usage: same_tiles.py frame.ppm scale"""
import sys

TILE = (48, 40)
DRAWN = (8, 8)
# The tiles of the picture, and whether from right to left
SAME = (((72, 8), False), ((136, 8), False), ((200, 8), False), ((264, 8), True), ((8, 64), False),
        ((72, 64), False), ((136, 64), False), ((200, 64), False), ((264, 64), False), ((264, 176), False))

name, scale = sys.argv[1], int(sys.argv[2])
data = open(name, 'rb').read()
head = data.split(None, 4)
width, height = int(head[1]), int(head[2])
data = data[len(data) - width * height * 3:]


def tile(at, flipped=False):
    rows = []
    for y in range(at[1] * scale, (at[1] + TILE[1]) * scale):
        row = data[(y * width + at[0] * scale) * 3:(y * width + (at[0] + TILE[0]) * scale) * 3]
        row = [row[i:i + 3] for i in range(0, len(row), 3)]
        rows.append(row[::-1] if flipped else row)
    return rows


drawn = tile(DRAWN)
# (as many pixels of a shape's own as there are only above 1x)
blocks = sum(any(drawn[y + j][x + i] != drawn[y][x] for j in range(scale) for i in range(scale))
             for y in range(0, len(drawn), scale) for x in range(0, len(drawn[0]), scale))
if scale > 1 and blocks < 40:
    sys.exit('the shapes have no edges finer than 1x')
wrong = 0
for at, flipped in SAME:
    other = tile(at, flipped)
    n = sum(a != b for p, q in zip(drawn, other) for a, b in zip(p, q))
    if n:
        print('at (%d,%d): %d pixels are not the shapes drawn at once' % (at[0], at[1], n))
        wrong = 1
if wrong:
    sys.exit(1)
print('%d shapes by way of a texture are as drawn at once at %dx' % (len(SAME), scale))
