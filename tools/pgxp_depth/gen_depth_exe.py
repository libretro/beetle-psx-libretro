#!/usr/bin/env python3
"""PS-X EXE: a scene for the PGXP depth buffer lanes (tools/pgxp_depth/lanes.sh).

The default 320x240 scene draws and displays at (0, 0) each VBlank:
  - a grey background fill
  - two opaque raw-textured triangles put through the GTE (RTPS), sent
    from the register MFC2 filled: A from the red texture, near on its
    left and far on its right; B, drawn after it, from the green texture,
    far on its left and near on its right. In painter order B covers A;
    with the depth buffer A wins its near half.
  - a small near triangle, D, from the blue texture (page 12, x 768)
  - a third GTE triangle, C, crossing A and B at a constant depth,
    textured from where D was just drawn: the renderer must end its pass
    to read what is pending there (on Vulkan a feedback split, the depth
    group carried across it), and C is then depth tested against A and B.
  - in frames 4 to 7 of every 8, a flat untextured GTE triangle, E, after
    C: the pass after the split ends a depth group in its middle.
The scene is otherwise the same every frame; the camera's translation moves by one
unit a frame (mod 64) so the frames differ.

The equal and nearer variants draw two overlapping polygons and write guest
GP0 readback probes to RAM for the native-read pass-split test.

With groups, pairs of triangles at two depths, the farther one drawn last:
one after the other, where the nearer one stays; with a flat triangle
elsewhere between them, or so much farther that it begins a depth group,
where the last one is on top. Nothing moves.

With noise, a floor and a wall of noise in perspective are drawn instead,
two quads, so that a texel off is another colour; nothing moves.

usage: gen_depth_exe.py out.exe [equal|nearer|noise|groups]"""
import struct, sys

BASE = 0xA0010000
GP0 = 0x1F801810
I_STAT = 0x1F801070
H = 256

def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def andi(rt, rs, imm):  return (0xC << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def and_(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x24
def mtc0(rt, rd):       return 0x40800000 | (rt << 16) | (rd << 11)
def mtc2(rt, rd):       return 0x48800000 | (rt << 16) | (rd << 11)
def ctc2(rt, rd):       return 0x48C00000 | (rt << 16) | (rd << 11)
def mfc2(rt, rd):       return 0x48000000 | (rt << 16) | (rd << 11)
RTPS = 0x4A180001
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
NOP = 0
ZERO, T0, T1, T4, T5, T7, S1, S5 = 0, 8, 9, 12, 13, 15, 17, 21
code = []
def emit(w): code.append(w)
def here(): return BASE + 4 * len(code)
def li32(r, v): emit(lui(r, (v >> 16) & 0xffff)); emit(ori(r, r, v & 0xffff))
def branch(op, rs, rt, target): emit(op(rs, rt, (target - here() - 4) >> 2)); emit(NOP)
def wait_bit(bit):
    li32(T7, 1 << bit)
    w = here()
    emit(lw(T0, S1, 4)); emit(NOP)
    emit(and_(T0, T0, T7))
    branch(beq, T0, ZERO, w)
def gp0(v): li32(T0, v); emit(sw(T0, S1, 0))
def cmd(v): wait_bit(26); gp0(v)
def gp1(v): li32(T0, v); emit(sw(T0, S1, 4))
def xy(x, y): return ((y & 0xffff) << 16) | (x & 0xffff)

# 15-bit texture pages: page 10 (x 640) red, page 11 (x 704) green,
# page 12 (x 768) blue, page 1 the frame itself (D's corner of it)
TP15 = 2 << 7
def textured_tri(verts, uvs, page, texture_depth=TP15, clut=0):
    """GP0 0x25 (opaque, raw texture) with each vertex from RTPS"""
    cmd(0x25808080)
    for i, ((x, y, z), (u, v)) in enumerate(zip(verts, uvs)):
        li32(T0, xy(x, y)); emit(mtc2(T0, 0))
        li32(T0, z & 0xffff); emit(mtc2(T0, 1))
        emit(NOP); emit(RTPS); emit(NOP); emit(NOP); emit(NOP)
        emit(mfc2(T1, 14)); emit(NOP); emit(NOP)
        emit(sw(T1, S1, 0))
        extra = (clut, page | texture_depth, 0)[i] << 16
        gp0(extra | (v << 8) | u)


def setup():
    li32(S1, GP0)
    # the GTE: on, rotation the identity, H 256, the screen centre (160, 120)
    li32(T0, 0x40000000); emit(mtc0(T0, 12))
    li32(T0, 0x1000); emit(ctc2(T0, 0)); emit(ctc2(T0, 2)); emit(ctc2(T0, 4))
    emit(ctc2(ZERO, 1)); emit(ctc2(ZERO, 3)); emit(ctc2(ZERO, 5)); emit(ctc2(ZERO, 6)); emit(ctc2(ZERO, 7))
    li32(T0, 160 << 16); emit(ctc2(T0, 24))
    li32(T0, 120 << 16); emit(ctc2(T0, 25))
    li32(T0, H); emit(ctc2(T0, 26))
    emit(ctc2(ZERO, 27)); emit(ctc2(ZERO, 28))
    gp1(0x00000000); gp1(0x03000000); gp1(0x08000001)
    gp1(0x05000000)
    gp1(0x06000000 | (0x260 + 320 * 8) << 12 | 0x260)
    gp1(0x07000000 | (0x10 + 240) << 10 | 0x10)
    gp0(0xE1000000)
    gp0(0xE3000000)
    gp0(0xE4000000 | (239 << 10) | 319)
    gp0(0xE5000000)


def interpenetrating():
    # the textures (fill ignores the drawing area)
    cmd(0x020000F8); gp0(xy(640, 0)); gp0(xy(64, 64))
    cmd(0x0200F800); gp0(xy(704, 0)); gp0(xy(64, 64))
    cmd(0x02F80000); gp0(xy(768, 0)); gp0(xy(64, 64))
    emit(addiu(S5, ZERO, 0))                 # frame counter

    frame = here()
    cmd(0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))
    emit(andi(T0, S5, 63)); emit(ctc2(T0, 5))   # TRX: one unit a frame
    textured_tri(((-120, -70, 400), (120, -70, 1600), (-120, 90, 400)),
                 ((0, 0), (63, 0), (0, 63)), 10)
    textured_tri(((-120, -70, 1600), (120, -70, 400), (120, 90, 400)),
                 ((0, 0), (63, 0), (63, 63)), 11)
    textured_tri(((-80, -60, 300), (-40, -60, 300), (-60, -30, 300)),
                 ((0, 0), (63, 0), (32, 63)), 12)
    textured_tri(((-140, 20, 1000), (140, 0, 1000), (0, 110, 1000)),
                 ((28, 69), (62, 69), (45, 94)), 1)
    # E, flat and untextured, in frames 4 to 7 of every 8: the pass after
    # the split ends a depth group in the middle (first in frame 4, after
    # the first frames have run)
    emit(andi(T0, S5, 4)); skip = len(code); emit(0); emit(NOP)
    cmd(0x20F0F0F0)
    for (x, y, z) in ((-60, 100, 500), (60, 100, 500), (0, 130, 500)):
        li32(T0, xy(x, y)); emit(mtc2(T0, 0))
        li32(T0, z); emit(mtc2(T0, 1))
        emit(NOP); emit(RTPS); emit(NOP); emit(NOP); emit(NOP)
        emit(mfc2(T1, 14)); emit(NOP); emit(NOP)
        emit(sw(T1, S1, 0))
    code[skip] = beq(T0, ZERO, (here() - (BASE + 4 * skip) - 4) >> 2)
    li32(T4, I_STAT); emit(sw(ZERO, T4, 0))
    vb = here()
    emit(lw(T0, T4, 0)); emit(NOP)
    emit(andi(T0, T0, 1))
    branch(beq, T0, ZERO, vb)
    emit(addiu(S5, S5, 1))
    emit(j(frame)); emit(NOP)


def upload(x, y, width, height, words):
    cmd(0xa0000000)
    gp0(xy(x, y))
    gp0(xy(width, height))
    for word in words:
        gp0(word)


def read_pixel(x, y, address):
    cmd(0xc0000000)
    gp0(xy(x, y))
    gp0(xy(1, 1))
    wait_bit(27)
    li32(T4, address)
    emit(lw(T1, S1, 0))
    emit(NOP)
    emit(sw(T1, T4, 0))


def textured_screen_tri(verts, uv, page, z=1024, texture_depth=TP15, clut=0):
    # Invert the identity projection from setup(). The chosen depths have
    # integer screen coordinates for this fixture.
    vertices = tuple(((x - 160) * z // H, (y - 120) * z // H, z)
                     for x, y in verts)
    textured_tri(vertices, (uv,) * 3, page, texture_depth, clut)


def equal_depth(nearer):
    # Upload, rather than draw, both sources so red reads native VRAM.
    # Green's longer geometry grows the pass over red's texture read.
    upload(64, 32, 32, 32, [0x001f001f] * 512)
    upload(640, 0, 16, 16, [0x11111111] * 128)
    upload(896, 0, 16, 1, [0x03e00000] + [0] * 7)
    textured_screen_tri(((12, 32), (56, 32), (12, 76)), (4, 44), 1)
    textured_screen_tri(((20, 32), (136, 32), (20, 76)), (4, 4), 10,
                        z=768 if nearer else 1024, texture_depth=0,
                        clut=896 // 16)

    # Read through the guest GPU port. The overlap belongs to the second
    # triangle, and both exclusive pixels prove each draw was present.
    for index, (x, y) in enumerate(((32, 40), (16, 36), (72, 36))):
        read_pixel(x, y, 0x80080000 + 4 * index)
    emit(j(here()))
    emit(NOP)


def noise():
    state = 0x12345678
    words = []
    for _ in range(64 * 64 // 2):
        state ^= (state << 13) & 0xffffffff
        state ^= state >> 17
        state ^= (state << 5) & 0xffffffff
        words.append(state | 0x80008000)
    # (in a loop from memory: an address for each word would not fit)
    cmd(0xa0000000); gp0(xy(640, 0)); gp0(xy(64, 64))
    table = len(code); emit(0); emit(0)
    li32(T5, len(words))
    loop = here()
    emit(lw(T1, T4, 0)); emit(NOP)
    wait_bit(28)
    emit(sw(T1, S1, 0))
    emit(addiu(T4, T4, 4)); emit(addiu(T5, T5, -1))
    emit((5 << 26) | (T5 << 21) | (((loop - here() - 4) >> 2) & 0xffff)); emit(NOP)
    cmd(0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))
    def surface(a, b, c, d):
        uv = ((0, 0), (63, 0), (0, 63), (63, 63))
        textured_tri((a, b, c), uv[:3], 10)
        textured_tri((b, c, d), (uv[1], uv[2], uv[3]), 10)
    surface((-400, 131, 1500), (390, 128, 1530), (-150, 133, 310), (155, 130, 300))
    surface((-150, -103, 301), (-420, -99, 1510), (-151, 80, 300), (-419, 85, 1500))
    emit(j(here())); emit(NOP)
    at = here()
    code[table], code[table + 1] = lui(T4, at >> 16), ori(T4, T4, at & 0xffff)
    code.extend(words)


def groups():
    for x, color in ((640, 0x0000F8), (704, 0x00F800)):
        cmd(0x02000000 | color); gp0(xy(x, 0)); gp0(xy(64, 64))
    def pair(x, z, between=False):
        textured_screen_tri(((x, 40), (x + 64, 50), (x + 10, 110)), (4, 4), 10, z=512)
        if between:
            cmd(0x20F0F0F0); gp0(xy(150, 180)); gp0(xy(200, 190)); gp0(xy(160, 220))
        textured_screen_tri(((x + 30, 30), (x + 70, 90), (x + 5, 80)), (4, 4), 11, z=z)
    frame = here()
    cmd(0x02404040); gp0(xy(0, 0)); gp0(xy(320, 240))
    pair(20, 640)
    pair(110, 640, True)
    pair(200, 1024)
    li32(T4, I_STAT); emit(sw(ZERO, T4, 0))
    vb = here()
    emit(lw(T0, T4, 0)); emit(NOP)
    emit(andi(T0, T0, 1))
    branch(beq, T0, ZERO, vb)
    emit(j(frame)); emit(NOP)


def write_exe(path):
    text = b''.join(struct.pack('<I', w) for w in code)
    text += b'\0' * ((-len(text)) % 0x800)
    hdr = bytearray(0x800); hdr[0:8] = b'PS-X EXE'
    struct.pack_into('<I', hdr, 0x10, BASE)
    struct.pack_into('<I', hdr, 0x18, BASE & 0x9fffffff)
    struct.pack_into('<I', hdr, 0x1c, len(text))
    struct.pack_into('<I', hdr, 0x30, 0xA01ffff0)
    open(path, 'wb').write(bytes(hdr) + text)


if __name__ == "__main__":
    setup()
    if len(sys.argv) == 2:
        interpenetrating()
    elif len(sys.argv) == 3 and sys.argv[2] in ("equal", "nearer"):
        equal_depth(sys.argv[2] == "nearer")
    elif len(sys.argv) == 3 and sys.argv[2] == "noise":
        noise()
    elif len(sys.argv) == 3 and sys.argv[2] == "groups":
        groups()
    else:
        sys.exit("usage: gen_depth_exe.py out.exe [equal|nearer|noise|groups]")
    write_exe(sys.argv[1])
