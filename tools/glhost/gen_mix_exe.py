#!/usr/bin/env python3
"""PS-X EXE for mix_lanes.sh: 200 random commands over a background, of the
kinds asked for, joined by +. Triangles, quads and rectangles always; with
  line (and polylines), tex, gouraud, semi, mask, window, dither: as in
  gen_prim_exe.py; fill, copy, load (GP0 02h, 80h, A0h); area, off (the
  drawing area and offset change); out (vertices off the edge of VRAM);
  self (textures from what was drawn, beside where they are drawn to);
  selfclut (palettes from what was drawn); rects (rectangles alone, which
  come out the same at every internal resolution); flat2d (rectangles and
  upright quads with their texture along them, alone); late (the mask bit is not
  asked for until three quarters of it are drawn); again (drawn anew after
  every readback, so that it goes on for as long as the content runs);
  field (480 lines, interlaced: the GPU draws on those of one field).
The top left 256x256 of VRAM is then read into RAM at 100000h over and over.
usage: gen_mix_exe.py out.exe <kinds> [seed]
To narrow a failure down: NP=<n> draws only the first n commands, SKIP=<list>
leaves those out, SHOW=<n> prints the last n."""
import os, random, struct, sys
BASE = 0xA0010000
DEST = 0xA0100000
GP0 = 0x1F801810
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T2, T3, T4, T5, T6, T7 = 0, 8, 9, 10, 11, 12, 13, 14, 15
S0, S1, S2, S3, S4 = 16, 17, 18, 19, 20
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, v >> 16)); emit(ori(r, r, v & 0xffff))
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return (y << 16) | x


KIND = sys.argv[2]
SEED = int(sys.argv[3]) if len(sys.argv) > 3 else 1
random.seed(SEED)
def wait_ready():
    li32(T3, 1 << 26)
    w = here()
    emit(lw(T1, S1, 4)); emit(NOP)
    emit(and_(T1, T1, T3))
    emit(beq(T1, ZERO, (w - here() - 4) >> 2)); emit(NOP)

li32(S1, GP0)
gp1(0x00000000)                        # reset
gp1(0x03000000)                        # display enable
gp1(0x08000025 if 'field' in KIND.split('+') else 0x08000001)   # 320x240 NTSC
gp0(0xE3000000)                        # draw area top-left
gp0(0xE4000000 | (511 << 10) | 1023)   # draw area bottom-right
gp0(0xE5000000)                        # draw offset
gp0(0xE6000000)

def upload(x, y, w, h):
    """w x h halfwords of noise, none of them transparent"""
    wait_ready()
    gp0(0xA0000000); gp0(xy(x, y)); gp0(xy(w, h))
    li32(T1, 0x2545F491 ^ (x * 77)); li32(S2, w * h // 2)
    li32(T4, 0x00010001)
    top = here()
    for op, n in ((0, 13), (2, 17), (0, 5)):              # xorshift32
        emit((T1 << 16) | (T2 << 11) | (n << 6) | op)
        emit((T1 << 21) | (T2 << 16) | (T1 << 11) | 0x26)
    emit((T1 << 21) | (T4 << 16) | (T2 << 11) | 0x25)     # or
    emit(sw(T2, S1, 0))
    emit(addiu(S2, S2, -1))
    emit(bne(S2, ZERO, (top - here() - 4) >> 2)); emit(NOP)
start = here()
upload(512, 0, 256, 256)
upload(0, 480, 256, 1)
wait_ready()
gp0(0x02402010); gp0(xy(0, 0)); gp0(xy(256, 256))        # background

NP = int(os.environ.get('NP', '200')); SKIP = set(int(x) for x in os.environ.get('SKIP','').split(',') if x)
R = random.randrange
def col(): return sum((R(32) << 3) << (8 * c) for c in range(3))
opts = set(KIND.split('+'))
held = [None, False]   # the palette of 256 colours, and whether another of 16 came after it
def one(i):
    out = []
    g = out.append
    def pt(cx, cy, r):
        o = 40 if 'out' in opts else 0
        return (max(-o, min(255 + o, cx + R(-r, r + 1))), max(-o, min(255 + o, cy + R(-r, r + 1))))
    def pxy(p): return ((p[1] & 0xffff) << 16) | (p[0] & 0xffff)
    acts = ['rect'] if 'rects' in opts else ['quad', 'rect'] if 'flat2d' in opts else ['tri', 'quad', 'rect', 'rect']
    if 'line' in opts: acts += ['line', 'poly']
    if 'fill' in opts: acts += ['fill']
    if 'copy' in opts: acts += ['copy', 'copy']
    if 'load' in opts: acts += ['load']
    if 'area' in opts: acts += ['area']
    if 'off' in opts: acts += ['off']
    a = random.choice(acts)
    if a == 'fill':
        g(0x02000000 | R(1 << 24)); g(xy(R(256), R(256))); g(xy(R(80), R(60)))
    elif a == 'copy':
        w, h = R(1, 70), R(1, 60)
        S = lambda: (R(256 - w), R(256 - h)) if R(4) else (512 + R(256 - w), R(256 - h))
        p, q = S(), S()
        g(0x80000000); g(xy(*p)); g(xy(*q)); g(xy(w, h))
    elif a == 'load':
        w, h = R(1, 20), R(1, 12)
        x, y = random.choice(((R(236), R(244)), (512 + R(236), R(244)), (R(200), 480)))
        if y == 480: h = 1
        g(0xA0000000); g(xy(x, y)); g(xy(w, h))
        for _ in range((w * h + 1) // 2): g(R(1 << 32))
    elif a == 'area':
        if R(3) == 0: x0, y0, x1, y1 = 0, 0, 1023, 511
        else:
            x0, y0 = R(200), R(200); x1, y1 = x0 + R(10, 150), y0 + R(10, 150)
        g(0xE3000000 | (y0 << 10) | x0); g(0xE4000000 | (y1 << 10) | x1)
    elif a == 'off':
        g(0xE5000000 | ((R(-30, 31) & 0x7ff) << 11) | (R(-30, 31) & 0x7ff))
    else:
        depth = R(3); abr = R(4)
        page = 8 if 'self' not in opts or R(3) else 0
        tp = (abr << 5) | (depth << 7) | page
        g(0xE1000400 | tp | (0x200 if 'dither' in opts else 0))
        g(0xE2000000 | (R(1 << 20) if 'window' in opts and R(3) == 0 else 0))
        g(0xE6000000 | (random.choice((0, 0, 1, 2, 3)) if 'mask' in opts else 0))
        semi = R(2) if 'semi' in opts else 0
        clut = (480 << 6)
        if 'selfclut' in opts and R(4) == 0: clut = (R(256) << 6)
        cx, cy = R(256), R(256); r = random.choice((6, 20, 60))
        tex = R(3) > 0 if 'tex' in opts else 0
        if a == 'quad' and 'flat2d' in opts: tex = 1       # (it always is one)
        lo, um = 0, 256
        if page == 0 and tex:
            # drawn beside what it samples: x from lo on
            lo = (64, 128, 128)[depth]
            if depth == 2: um = 120
            cx = R(lo, 256)
            base_pt = pt
            def pt(a, b, c):
                p = base_pt(a, b, c); return (max(lo, p[0]), p[1])
        if page == 0 and tex and a == 'rect' and depth == 2: page = 8; tp |= 8; out[-3] |= 8; lo = 0
        raw = R(2); gr = R(2) if 'gouraud' in opts else 0
        if a in ('line', 'poly'):
            n = 2 if a == 'line' else R(3, 6)
            g((0x40 | (gr << 4) | ((n > 2) << 3) | (semi << 1)) << 24 | col())
            for k in range(n):
                if gr and k: g(col())
                g(pxy(pt(cx, cy, r)))
            if n > 2: g(0x55555555)
        elif a == 'rect':
            size = R(4)
            x, y = pt(cx, cy, r)
            g((0x60 | (size << 3) | (tex << 2) | (semi << 1) | raw) << 24 | col())
            g(pxy((x, y)))
            if tex: g((clut << 16) | R(1 << 16))
            if size == 0: g(xy(R(1, 80), R(1, 80)))
        elif a == 'quad' and 'flat2d' in opts:
            w, h = R(1, 80), R(1, 80)
            x, y = R(lo, 256 - min(w, 255 - lo)), R(256 - h)
            u, v = R(max(1, um - w)), R(256 - h)
            tex = 1
            g((0x2C | (semi << 1) | raw) << 24 | col())
            for k in range(4):
                g(xy(x + w * (k & 1), y + h * (k >> 1)))
                g(((clut if k == 0 else tp if k == 1 else 0) << 16)
                  | (min(255, v + h * (k >> 1)) << 8) | min(255, u + w * (k & 1)))
        else:
            n = 4 if a == 'quad' else 3
            g((0x20 | (gr << 4) | ((n == 4) << 3) | (tex << 2) | (semi << 1) | raw) << 24 | col())
            for k in range(n):
                if gr and k: g(col())
                g(pxy(pt(cx, cy, r)))
                if tex: g(((clut if k == 0 else tp if k == 1 else 0) << 16) | (R(256) << 8) | R(um))
        if a not in ('line', 'poly') and tex and depth < 2:
            # The hardware renderers have a place for one palette: going back
            # to one of 256 colours after another of 16, which leaves the
            # console the rest of it, has the cache cleared first.
            if depth == 1:
                if held[0] == clut and held[1]: out.insert(0, 0x01000000)
                held[:] = clut, False
            elif held[0] != clut: held[1] = True
    return a, out
for i in range(NP):
    a, out = one(i)
    if i in SKIP: continue
    if os.environ.get('SHOW') and i >= NP - int(os.environ['SHOW']): print(i, a, ' '.join('%08X' % w for w in out[:14]), file=sys.stderr)
    wait_ready()
    if 'late' in opts and i < 150:
        out = [0xE6000000 if w >> 24 == 0xE6 and k < 4 else w for k, w in enumerate(out)]
    for w in out: gp0(w)
gp0(0xE3000000); gp0(0xE4000000 | (511 << 10) | 1023); gp0(0xE5000000)
gp0(0xE2000000)
wait_ready()
gp0(0xE6000000)
loop = here()
gp0(0xC0000000); gp0(xy(0, 0)); gp0(xy(256, 256))       # VRAM to CPU
li32(T3, 0x08000000)                                     # GPUSTAT ready
wait = here()
emit(lw(T1, S1, 4)); emit(NOP)
emit(and_(T1, T1, T3))
emit(beq(T1, ZERO, (wait - here() - 4) >> 2)); emit(NOP)
li32(S2, DEST)
li32(T2, DEST + 256 * 256 * 2)
copy = here()
emit(lw(T1, S1, 0)); emit(NOP)
emit(sw(T1, S2, 0))
emit(addiu(S2, S2, 4))
emit(bne(S2, T2, (copy - here() - 4) >> 2)); emit(NOP)
emit(j(start if 'again' in opts else loop)); emit(NOP)

text = b''.join(struct.pack('<I', w) for w in code)
text += b'\0' * ((-len(text)) % 0x800)
hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
struct.pack_into('<I', hdr, 0x10, BASE)
struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
struct.pack_into('<I', hdr, 0x1c, len(text))
struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
open(sys.argv[1], 'wb').write(bytes(hdr) + text)
