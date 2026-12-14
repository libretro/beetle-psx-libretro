"""Ridge Racer (Europe), SCES-00001: the Real FPS type, real_scus94300.py's
edits where they are in this disc's code. Its code is the USA disc's,
each routine moved (the offsets below, found by matching the routines'
words with the addresses masked out, every edited word checked), and its
data elsewhere (the addresses below, read from its code at the edits)."""
import os

_cfg = dict(
    names=('Ridge Racer (Europe), SCES-00001', 'RR_PAL_REAL', 'rr_pal_real',
           'sces00001_real_writes'),
    phase=0x808C0FFC,        # the FPS code's state is in patch memory here
    race_frame=0x8017C808,
    smooth=0x8007EF24,
    rec=0x8002AD2C,
    table=0x80010108,
    his={'p_sub_rf': 0x8018, 'p_add_8008': 0x8008, 'p_sub_8013': 0x8013,
         'p_add_v1_8013': 0x8013, 'p_v0_v1_801e': 0x801E,
         'p_v1_v0_801e': 0x801E},
    delta={0x80040FB0: 0x834,
           0x80038328: 0x688, 0x80038C74: 0x688, 0x8003922C: 0x688,
           0x800334B4: 0x688, 0x80033600: 0x688,
           0x800228A0: 0x3C8, 0x80023B48: 0x3C8, 0x800265D0: 0x3C8,
           0x800267A4: 0x3C8,
           0x80026F24: 0x3C8, 0x80027074: 0x3C8, 0x800278A4: 0x3C8,
           0x80027BE4: 0x3C8,
           0x800195B0: 0x650, 0x8001BD80: 0x650, 0x800143CC: 0x650,
           0x8001B9D4: 0x650, 0x8001A9A4: 0x650,
           0x8002B520: 0x390})
_src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                    'real_scus94300.py')
_ns = {'C_OVERRIDE': _cfg, '__file__': _src}
exec(compile(open(_src).read(), _src, 'exec'), _ns)
globals().update({k: v for k, v in _ns.items()
                  if k in ('BASE', 'REAL_PHASE', 'NAMES', 'HELPERS',
                           'ROUTINES', 'RAND_SEED')})
