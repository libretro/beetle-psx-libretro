"""Ridge Racer Revolution (Japan) (Rev 1), SLPS-00150: the USA disc's Real
(real_slus00214.py) found again in this disc's RIDGE.EXE (version.py).
Made by ../../rr/real/gen_real.py, given the USA disc's RIDGE.EXE too:

   RRR_USA=USA/RIDGE.EXE PYTHONPATH=. python3 ../../rr/real/gen_real.py \\
      RIDGE.EXE real_slps00150r1 > ../rrr_slps00150r1_real_code.h"""
import os
import sys
import version

C_OVERRIDE = version.C(
    os.environ['RRR_USA'], sys.argv[1],
    ('Ridge Racer Revolution (Japan) (Rev 1), SLPS-00150', 'RRR_JP1_REAL',
     'rrr_jp1_real', 'slps00150r1_real_writes'),
    0x808C17FC)
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'real_slus00214.py')).read())
