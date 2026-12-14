"""Another version's Real from the USA disc's (real_slus00214.py): its code
found by the USA disc's, a few words around each address (the words with
their immediates and jumps' targets left out, branches whole), and the
data its edits use read from its own instructions. C(), given the
version's file and its own entries, makes the C_OVERRIDE that
real_slus00214.py runs with."""
import struct


def load(path):
    d = open(path, 'rb').read()
    t = struct.unpack('<I', d[24:28])[0]
    n = struct.unpack('<I', d[28:32])[0]
    return t, list(struct.unpack('<%dI' % (n // 4), d[0x800:0x800 + n]))


def norm(w):
    op = w >> 26
    if op == 0 or op in (1, 4, 5, 6, 7):
        return w
    if op in (2, 3):
        return op << 26
    return w & 0xFFFF0000


def sx(v):
    return v - 0x10000 if v & 0x8000 else v


def C(usa, path, names, phase, fix=None, W=12, R=0x600, least=22):
    ut, U = load(usa)
    vt, V = load(path)
    NU = [norm(x) for x in U]
    NV = [norm(x) for x in V]
    cache = {}

    def m(a):
        if a not in cache:
            i = (a - ut) // 4
            best = None
            for d in range(-R // 4, R // 4 + 1):
                j = i + d
                if j - W < 0 or j + W >= len(V):
                    continue
                sc = sum(1 for k in range(-W, W + 1) if NU[i + k] == NV[j + k])
                if best is None or sc > best[0] or (sc == best[0]
                                                    and abs(d) < abs(best[1])):
                    best = (sc, d)
            if best[0] < least:
                raise ValueError('%08x: no match (%d)' % (a, best[0]))
            cache[a] = vt + 4 * (i + best[1])
        return cache[a]

    def word(a):
        return V[(a - vt) // 4]

    def data(lui, load):
        # the address a lui and a load of the USA disc's read, in the version
        return ((word(m(lui)) & 0xFFFF) << 16) + sx(word(m(load)) & 0xFFFF)

    def lui_at(*sites):
        # the "lui at" in the delay slot of each site's jal, the same in all
        his = set()
        for a in sites:
            w = word(m(a + 4))
            assert w >> 16 == 0x3C01, '%08x: %08x' % (a, w)
            his.add(w & 0xFFFF)
        assert len(his) == 1, [hex(h) for h in his]
        return his.pop()

    return dict(
        names=names, phase=phase, map=m, word=word, fix=fix or {},
        race_frame=data(0x800232C4, 0x800232C8),
        smooth=data(0x80012B4C, 0x80012B50),
        table=data(0x80012784, 0x80012788),
        his={'p_sub_rf': lui_at(0x800238B8),
             'p_add_8008': lui_at(0x80023A78, 0x80015ED8, 0x80017810),
             'p_sub_8019': lui_at(0x80023A8C, 0x80023CA8, 0x80023E60),
             'p_v0_v1_801e': lui_at(0x80023FD4),
             'p_v1_v0_801e': lui_at(0x800240B4),
             'p_v0_v1_8019': lui_at(0x8002338C, 0x80023588),
             'p_add_801e': lui_at(0x800243AC, 0x80023E38),
             'pk': lui_at(0x80016A84, 0x80016B44, 0x80016C98, 0x80016CB8)},
        ld={'ld_after': data(0x80023F84, 0x80023F88),
            'ld_shake': data(0x80023F68, 0x80023F6C),
            'ld_flash': data(0x800246A0, 0x800246A4)})
