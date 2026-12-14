"""Ridge Racer Revolution (Europe), SCES-00242: the USA disc's Real
(real_slus00214.py) found again in this disc's RIDGE.EXE (version.py).
Made by ../../rr/real/gen_real.py, given the USA disc's RIDGE.EXE too:

   RRR_USA=USA/RIDGE.EXE PYTHONPATH=. python3 ../../rr/real/gen_real.py \\
      RIDGE.EXE real_sces00242 > ../rrr_sces00242_real_code.h

A PAL game, it ticks 25 times a second, and some of its steps are the
USA disc's x 6/5, worked out where they are added (x 6 x 0x66666667 >>
33, toward 0): the speed's step, the place's step from the velocity
and the CPU cars' move along their heading. The halving goes after the
x 6/5 there (fix, by the USA disc's address), and the gravity is 14 a
tick (7)."""
import os
import sys
import version


def fix(g):
    w, asm = g['w'], g['asm']
    return {
        # the speed's step (a1 - a2) x 6/5: the engine's loss taken whole
        # before it, the step halved by the phase after it
        0x80013090: [('ib', 0x800130A4, asm(['lui $1,0x808d', 'lw $1,-8($1)',
                                             'nop', 'subu $3,$3,$1'])),
                     ('ib', 0x800130C8, g['PHASE_HALF_V1'])],
        0x80013094: [],
        # the place's step from the velocity, x 6/5 >> 8
        0x80015480: [('ib', 0x800154C8, g['PHASE_HALF'])],
        0x800154A8: [('ib', 0x80015504, g['PHASE_HALF'])],
        # in the air: gravity 14 a tick, 7
        0x80015570: [w(0x800155CC, 'addiu $2,$2,7', 'addiu $2,$2,14')],
        # the CPU cars' steps along their heading, kept and added x 6/5
        0x8001E794: [('ib', 0x8001E700, g['PHASE_HALF'])],
        0x8001E7C8: [('ib', 0x8001E74C, g['PHASE_HALF'])],
    }


C_OVERRIDE = version.C(
    os.environ['RRR_USA'], sys.argv[1],
    ('Ridge Racer Revolution (Europe), SCES-00242', 'RRR_PAL_REAL',
     'rrr_pal_real', 'sces00242_real_writes'),
    0x808C17FC, fix, least=0)
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'real_slus00214.py')).read())
