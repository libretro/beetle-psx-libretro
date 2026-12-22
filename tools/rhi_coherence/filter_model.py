#!/usr/bin/env python3
"""Is a frame of gen_keep_exe.py's "magnified" filtered as it should be?

Works out every pixel of the picture from the noise the content uploads:
the texels around the place a pixel takes its texture from, a native
pixel's top left corner having the coordinate the GPU gives it and a
texel's middle being at a whole number, weighted by how near they are; a
word of nought is not drawn and has no part in the colour, and where less
than half is drawn the grey behind is seen. A channel may be one of its 32
steps off. The sprite, one to one, is the texels themselves.

usage: filter_model.py frame.ppm scale bilinear|3-point|nearest"""
import math, sys

def noise(count, state):
    out = []
    for _ in range((count + 1) // 2):
        state ^= (state << 13) & 0xffffffff
        state ^= state >> 17
        state ^= (state << 5) & 0xffffffff
        out += [state & 0xffff, state >> 16]
    return out

page = noise(256 * 256, 0x12345678)
clut4 = noise(16, 0x3456789A)
clut4[0:2] = [0, 0x7fff]
clut8 = [0] * 16 + noise(256, 0x56789ABC)[16:]

def texel(depth, u, v):
    word = page[v * 256 + (u >> (2 - depth))]
    if depth == 0:
        return clut4[(word >> (4 * (u & 3))) & 15]
    if depth == 1:
        return clut8[(word >> (8 * (u & 1))) & 255]
    return word

def filtered(depth, tu, tv, mode, limits):
    u0, v0, u1, v1 = limits
    def at(u, v): return texel(depth, min(max(u, u0), u1), min(max(v, v0), v1))
    if mode == 'nearest':
        taps = [(at(math.floor(tu + .5), math.floor(tv + .5)), 1.)]
    elif mode == 'bilinear':
        bu, bv = math.floor(tu), math.floor(tv)
        fu, fv = tu - bu, tv - bv
        taps = [(at(bu, bv), (1 - fu) * (1 - fv)), (at(bu + 1, bv), fu * (1 - fv)),
                (at(bu, bv + 1), (1 - fu) * fv), (at(bu + 1, bv + 1), fu * fv)]
    else:
        # (the three of the half of the square the place is in)
        bu, bv = math.floor(tu), math.floor(tv)
        fu, fv = tu - bu, tv - bv
        if fu + fv <= 1:
            taps = [(at(bu, bv), 1 - fu - fv), (at(bu + 1, bv), fu), (at(bu, bv + 1), fv)]
        else:
            taps = [(at(bu + 1, bv + 1), fu + fv - 1), (at(bu + 1, bv), 1 - fv), (at(bu, bv + 1), 1 - fu)]
    drawn = sum(w for t, w in taps if t)
    if abs(drawn - .5) < 1e-3:
        return None                                   # either way
    if drawn < .5:
        return (6, 6, 6)
    return tuple(int(sum(((t >> s) & 31) * w for t, w in taps) / drawn + 1e-3) for s in (0, 5, 10))

path, scale, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3]
head = open(path, 'rb').read().split(b'\n', 3)
width, height = map(int, head[1].split())
data = head[3]
if (width, height) != (320 * scale, 240 * scale):
    sys.exit('filter_model: %s is %dx%d' % (path, width, height))
wrong = checked = 0
for x0, y0, size, step, depth in ((16, 16, 64, .25, 0), (96, 16, 64, .25, 1), (176, 16, 64, .25, 2), (16, 96, 64, 1., 2)):
    sprite = step == 1.
    limits = (20, 40, 83, 103) if sprite else (20, 40, 36, 56)
    for y in range(y0 * scale, (y0 + size) * scale):
        for x in range(x0 * scale, (x0 + size) * scale):
            px, py = ((x + .5) / scale - .5, (y + .5) / scale - .5)
            want = filtered(depth, 20 + (px - x0) * step, 40 + (py - y0) * step, mode, limits)
            if want is None:
                continue
            at = (y * width + x) * 3
            got = tuple(c >> 3 for c in data[at:at + 3])
            checked += 1
            if max(abs(a - b) for a, b in zip(got, want)) > 1:
                wrong += 1
                if wrong == 1:
                    print('first at (%d,%d): %s for %s' % (x, y, got, want))
if wrong:
    print('%d of %d pixels are not what %s filtering makes' % (wrong, checked, mode))
    sys.exit(1)
print('%d pixels as %s filtering makes them' % (checked, mode))
