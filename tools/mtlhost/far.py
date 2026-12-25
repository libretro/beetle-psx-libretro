#!/usr/bin/env python3
"""far.py a.ppm b.ppm <delta> <percent>: says how many pixels differ, and how
many by more than <delta> of 255 in a channel; fails when those are more
than <percent> of the picture, or the sizes are not the same."""
import sys


def read(path):
    with open(path, "rb") as f:
        head, size, most, data = f.read().split(b"\n", 3)
    return tuple(map(int, size.split())), data


(size, a), (other, b) = read(sys.argv[1]), read(sys.argv[2])
if size != other or len(a) != len(b):
    print("%dx%d against %dx%d" % (size + other))
    sys.exit(1)
delta, most = int(sys.argv[3]), float(sys.argv[4])
differ = far = worst = 0
for i in range(0, len(a), 3):
    if a[i:i + 3] != b[i:i + 3]:
        d = max(abs(x - y) for x, y in zip(a[i:i + 3], b[i:i + 3]))
        differ += 1
        far += d > delta
        worst = max(worst, d)
total = size[0] * size[1]
print("%d of %d pixels differ, %d by more than %d of 255, at most %d" % (differ, total, far, delta, worst))
sys.exit(far * 100.0 > most * total)
