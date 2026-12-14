"""Makes ../rr_slus90049_real_code.h, the Real FPS type of the Turbo Mode
Bonus Disc (SLUS-90049): the race's logic for a tick of half the length.

   python3 gen_real.py RIDGE.EXE > ../rr_slus90049_real_code.h

RIDGE.EXE is RR30/RIDGE.EXE of the disc. The header is kept in the tree:
the core's build needs none of this. Needs mipsel-linux-gnu binutils for
the helpers (asm.py). The edits are real_edits.py, the routines with words
added are moved to patch memory by reloc.py."""
import sys

from reloc import Reloc, load_exe, callers
from asm import asm
import real_edits as R

# patch memory: the routines moved and the helpers
BASE = 0x808D0000


def jal(t):
    return 0x0C000000 | ((t >> 2) & 0x03FFFFFF)


def flat(mem, edits):
    out = []
    for e in edits:
        if e[0] == 'blk':
            for k, w in enumerate(e[2]):
                out.append(('w', e[1] + 4 * k, w, mem[e[1] + 4 * k]))
        else:
            out.append(e)
    return out


def main():
    mem = load_exe(sys.argv[1])
    code = []
    writes = []
    hel = {}
    for name, lines in R.HELPERS.items():
        hel[name] = BASE + 4 * len(code)
        code += lines[1:] if lines and lines[0] == 'raw' else asm(lines)
    rout = [R.FLY_HELI, R.FLY_PLANE, R.FLY_BIRDS, R.CPU_SPEED, R.CPU_MOVE, R.GROUND, R.PITCH, R.H_GRIP, R.H_SLIDE_ANGLE, R.H_SLIDE, R.H_RECOVER, R.H_SPIN,
            R.SPEED, R.PHYSICS, R.RACE, R.STEER, R.CAMERA, R.GAUGES]
    moved = [(s, e) for s, e, ed in rout
             if any(x[0] in ('ib', 'ia', 'rep', 'table') for x in ed)]
    built = {}
    for s, e, edits in rout:
        edits = flat(mem, edits)
        if (s, e) in moved:
            r = Reloc(mem, s, e)
            for x in edits:
                if x[0] == 'table':
                    r.jump_table(x[1], x[2])
                elif x[0] == 'rep':
                    a, n, new = x[1], x[2], x[3]
                    for k in range(n):
                        r.replace_word(a + 4 * k, new[k] if k < len(new) else 0)
                    if len(new) > n:
                        r.insert_after(a + 4 * (n - 1), new[n:])
                elif x[0] == 'w':
                    assert mem[x[1]] == x[3], hex(x[1])
                    r.replace_word(x[1], x[2])
                elif x[0] == 'ib':
                    r.insert_before(x[1], x[2])
                elif x[0] == 'ia':
                    r.insert_after(x[1], x[2])
                elif x[0] == 'jal':
                    r.replace_word(x[1], jal(hel[x[2]]))
            # its calls of routines moved before it: to where they went
            for t, tat in built.items():
                for c in callers(mem, t):
                    if s <= c < e and not any(x[0] == 'w' and x[1] == c
                                              for x in edits):
                        r.replace_word(c, jal(tat))
            at = BASE + 4 * len(code)
            out, _ = r.build(at)
            code += out
            built[s] = at
            for c in callers(mem, s):
                if not any(a <= c < b for a, b in moved):
                    writes.append((c, jal(at), mem[c]))
            writes += r.table_writes
        else:
            for x in edits:
                if x[0] == 'w':
                    assert mem[x[1]] == x[3], hex(x[1])
                    writes.append((x[1], x[2], x[3]))
                elif x[0] == 'jal':
                    writes.append((x[1], jal(hel[x[2]]), mem[x[1]]))
    print("/* Made by real/gen_real.py from RR30/RIDGE.EXE: do not edit. */")
    print("#define RR_BONUS_REAL_CODE 0x%08Xu" % BASE)
    print("#define RR_BONUS_REAL_PHASE 0x%08Xu" % R.REAL_PHASE)
    print("static const uint32_t rr_bonus_real_code[] = {")
    for i in range(0, len(code), 6):
        print("   " + " ".join("0x%08Xu," % w for w in code[i:i + 6]))
    print("};")
    print("/* the race's logic into it, then the word that tells the FPS")
    print(" * Unlock's code the type is in (beside the phase) */")
    print("static const patch_manager_write_t slus90049_real_writes[] = {")
    for w in writes:
        print("   {0x%08Xu, 0x%08Xu, 0x%08Xu}," % w)
    print("   {0x%08Xu, 1u, 0u}" % (R.REAL_PHASE - 4))
    print("};")


main()
