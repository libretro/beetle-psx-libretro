#!/usr/bin/env python3
"""Is a frame of gen_keep_exe.py's "magnified" filtered as it should be?

Works out every pixel of the picture from the noise the content uploads:
the texels around the place a pixel takes its texture from, a native
pixel's top left corner having the coordinate the GPU gives it and a
texel's middle being at a whole number, weighted by how near they are; a
word of nought is not drawn and has no part in the colour, and where less
than half is drawn the grey behind is seen. SABR, xBR and JINC2 are the
OpenGL and Vulkan renderers' (rhi/shaders_vulkan/vram.h), worked out anew
here with the places as above; where one of the choices they make is so
close that a float may make the other, either will do. A channel may be one of its 32
steps off. The sprite, one to one, is the texels themselves.

usage: filter_model.py frame.ppm scale bilinear|3-point|nearest|SABR|xBR|JINC2"""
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

few = [0] * 3 + [0x03ff] * 6 + [0x7c1f] * 5 + [0x9084] * 2

def texel(depth, u, v):
    if depth == 3:
        return few[(page[v * 256 + (u >> 2)] >> (4 * (u & 3))) & 15]
    word = page[v * 256 + (u >> (2 - depth))]
    if depth == 0:
        return clut4[(word >> (4 * (u & 3))) & 15]
    if depth == 1:
        return clut8[(word >> (8 * (u & 1))) & 255]
    return word

def rgb(t): return tuple(((t >> s) & 31) / 31. for s in (0, 5, 10))
def lerp(a, b, m): return tuple(x + (y - x) * m for x, y in zip(a, b))
def smooth(a, b, x):
    x = min(max((x - a) / (b - a), 0.), 1.)
    return x * x * (3 - 2 * x)

# The choices too close to call, in the order they are come to: what each is
# to be taken for this time, and those that were new
choices, taken = [], [0]
def less(a, b):
    if abs(a - b) >= 2e-5:
        return a < b
    if taken[0] == len(choices):
        choices.append(False)
    taken[0] += 1
    return choices[taken[0] - 1]
def every_way(f):
    """What f() makes with every such choice made either way"""
    del choices[:]
    out = []
    while len(out) < 512:
        taken[0] = 0
        out.append(f())
        del choices[taken[0]:]
        while choices and choices[-1]:
            choices.pop()
        if not choices:
            break
        choices[-1] = True
    return out

def sabr(at, tu, tv):
    bu, bv = math.floor(tu + .5), math.floor(tv + .5)
    x, y = tu + .5 - bu, tv + .5 - bv
    def P(dx, dy):
        t = at(bu + dx, bv + dy)
        return rgb(t) + ((1. if t else 0.),)
    here, up, left, down, right = P(0, 0), P(0, -1), P(-1, 0), P(0, 1), P(1, 0)
    lum = lambda c: .21 * c[0] + .72 * c[1] + .07 * c[2]
    df = lambda c: abs(lum(here) - lum(c))
    corners = ((down, right, smooth(1.1, 1.9, y + x)), (right, up, smooth(.1, .9, x - y)),
               (up, left, smooth(-.9, -.1, -y - x)), (left, down, smooth(.1, .9, y - x)))
    steps = [(b if less(df(b), df(a)) else a, m) for a, b, m in corners]
    def far(order):
        c = here
        for a, m in order:
            c = lerp(c, a, m)
        return sum(abs(p - q) for p, q in zip(c[:3], here[:3])), c
    one, two = far(steps), far(steps[::-1])
    c = one[1] if less(two[0], one[0]) else two[1]
    return tuple(k / max(c[3], 1e-9) for k in c[:3]) + (c[3],)

def xbr(at, tu, tv):
    bu, bv = math.floor(tu + .5), math.floor(tv + .5)
    place = (tu - bu, tv - bv)
    def P(dx, dy):
        t = at(bu + dx, bv + dy)
        inner = abs(dx) < 2 and abs(dy) < 2
        return rgb(t) + ((1. if t else 0.) if inner else float(t >> 15),)
    def D(a, b):
        r, g, bl, o = (p - q for p, q in zip(a, b))
        luma = .2627 * r + .6780 * g + .0593 * bl + .5 * o
        return math.sqrt(luma ** 2 + (.5 / (1 - .0593) * (bl - luma)) ** 2 + (.5 / (1 - .2627) * (r - luma)) ** 2)
    alike = lambda a, b: less(D(a, b), 0.1176470588235294)
    # A corner is worked out as the bottom right one of the block turned:
    # n quarter turns to the right take (x, y) to (-y, x)
    def turn(n, x, y):
        for _ in range(n):
            x, y = -y, x
        return x, y
    def block(n): return lambda x, y: P(*turn(n, x, y))
    kind = []
    for n in range(4):
        Q = block(n)
        E, F, H, I, G, C, DD, B = Q(0, 0), Q(1, 0), Q(0, 1), Q(1, 1), Q(-1, 1), Q(1, -1), Q(-1, 0), Q(0, -1)
        across = D(G, E) + D(E, C) + D(Q(0, 2), I) + D(I, Q(2, 0)) + 4 * D(H, F)
        along = D(DD, H) + D(H, Q(1, 2)) + D(B, F) + D(F, Q(2, 1)) + 4 * D(E, I)
        kind.append(0 if E == F or E == H or not less(across, along) else 2 if less(3.6 * across, along) else 1)
    result = P(0, 0)
    for n in (0, 1, 3, 2):
        if not kind[n]:
            continue
        Q = block(n)
        E, F, H, I, G, C, DD, B = Q(0, 0), Q(1, 0), Q(0, 1), Q(1, 1), Q(-1, 1), Q(1, -1), Q(-1, 0), Q(0, -1)
        FG, HC = D(F, G), D(H, C)
        line = kind[n] == 2 or not (
            (kind[(n + 3) % 4] and not alike(E, G)) or (kind[(n + 1) % 4] and not alike(E, C)) or
            (alike(G, H) and alike(H, I) and alike(I, F) and alike(F, C) and not alike(E, I)))
        down, dx, dy = 1 / math.sqrt(2), 1., -1.
        if line:
            shallow = not less(HC, 2.2 * FG) and E != G and DD != G
            steep = not less(FG, 2.2 * HC) and E != C and B != C
            down = .25 if shallow else .5
            dx, dy = dx + shallow, dy - steep
        # the place, turned back
        px, py = turn((4 - n) % 4, *place)
        beyond = (px * -dy + (py - down) * dx) / math.hypot(dx, dy) * 8
        # (of two just as near, the one the renderers take in that corner)
        first, second = (F, H) if n in (0, 3) else (H, F)
        near = second if less(D(E, second), D(E, first)) else first
        result = lerp(result, near, smooth(-math.sqrt(2) / 2, math.sqrt(2) / 2, beyond))
    return tuple(c / max(result[3], 1e-9) for c in result[:3]) + (result[3],)

def jinc2(at, tu, tv):
    bu, bv = math.floor(tu), math.floor(tv)
    total, sums, middle = 0., [0.] * 4, []
    for y in range(-1, 3):
        for x in range(-1, 3):
            d = math.hypot(tu - bu - x, tv - bv - y)
            wa, wb = 1.382300768, 2.576105976
            w = wa * wb if d == 0 else math.sin(d * wa) * math.sin(d * wb) / (d * d)
            t = at(bu + x, bv + y)
            c = rgb(t) + ((1. if t else 0.),)
            if x in (0, 1) and y in (0, 1):
                middle.append(c)
            total += w
            sums = [s + w * k for s, k in zip(sums, c)]
    c = [s / total for s in sums]
    c = [k + .8 * (min(max(k, min(m[i] for m in middle)), max(m[i] for m in middle)) - k) for i, k in enumerate(c)]
    return tuple(k / max(c[3], 1e-9) for k in c[:3]) + (c[3],)

def filtered(depth, tu, tv, mode, limits):
    u0, v0, u1, v1 = limits
    def at(u, v): return texel(depth, min(max(u, u0), u1), min(max(v, v0), v1))
    if mode in ('SABR', 'xBR', 'JINC2'):
        make = sabr if mode == 'SABR' else xbr if mode == 'xBR' else jinc2
        ways = []
        for c in every_way(lambda: make(at, tu, tv)):
            if abs(c[3] - .5) < 1e-3:
                return None
            ways.append((6, 6, 6) if c[3] < .5 else tuple(min(max(int(k * 31 + 1e-3), 0), 31) for k in c[:3]))
        return ways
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
for x0, y0, size, step, depth in ((16, 16, 64, .25, 0), (96, 16, 64, .25, 1), (176, 16, 64, .25, 2), (256, 16, 64, .25, 3), (16, 96, 64, 1., 2)):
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
            if all(max(abs(a - b) for a, b in zip(got, w)) > 1 for w in (want if isinstance(want, list) else [want])):
                wrong += 1
                if wrong == 1:
                    print('first at (%d,%d): %s for %s' % (x, y, got, want))
if wrong:
    print('%d of %d pixels are not what %s filtering makes' % (wrong, checked, mode))
    sys.exit(1)
print('%d pixels as %s filtering makes them' % (checked, mode))
