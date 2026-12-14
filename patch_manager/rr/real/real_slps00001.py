"""Ridge Racer (Japan), SLPS-00001: the Real FPS type, real_scus94300.py's
edits found again in this disc's code. Its code is the USA disc's logic
with other registers and constants in places (the Japanese version's own
build): each edit's address is where the routines lined up (AMAP), and the
edits whose words differ are this disc's own (FIX). Its FPS code keeps its
own count of vertical blanks in the state page's last two words
(RRA_OLD_LIBETC), so the phase is the word before them."""
import os
from asm import asm


def I(s):
    return asm([s])[0]


RANGES = {
    0x800265D0: (0x80026CA8, 0x80026E7C),
    0x800143CC: (0x80014C2C, 0x80015AAC),
    0x800195B0: (0x80019CF4, 0x8001AA60),
    0x8001A9A4: (0x8001B0CC, 0x8001B284),
    0x8001B9D4: (0x8001C0E4, 0x8001C490),
    0x8001BD80: (0x8001C490, 0x8001CD90),
    0x800228A0: (0x80022F88, 0x8002362C),
    0x80023B48: (0x80024230, 0x80024728),
    0x800267A4: (0x80026E7C, 0x8002721C),
    0x80026F24: (0x800275F0, 0x80027734),
    0x80027074: (0x80027734, 0x80027F60),
    0x800278A4: (0x80027F60, 0x80028294),
    0x80027BE4: (0x80028294, 0x80028578),
    0x8002B520: (0x8002BBA0, 0x8002C500),
    0x800334B4: (0x80033438, 0x80033584),
    0x80033600: (0x80033584, 0x80033708),
    0x80038328: (0x800382A0, 0x80038968),
    0x80038C74: (0x80038BB4, 0x80038F24),
    0x8003922C: (0x8003916C, 0x800394C4),
    0x80040FB0: (0x800497C8, 0x800497D8),}

AMAP = {
    0x80026764: 0x80026E3C,
    0x800143FC: 0x80014C5C,
    0x80014794: 0x80014FEC,
    0x800147A8: 0x80015000,
    0x8001486C: 0x800150C4,
    0x80014870: 0x800150C8,
    0x80014894: 0x800150EC,
    0x80014898: 0x800150F0,
    0x800148F4: 0x8001514C,
    0x80014AAC: 0x80015304,
    0x80014AC8: 0x80015320,
    0x80014AD0: 0x80015328,
    0x80014AE8: 0x80015340,
    0x80014B84: 0x800153DC,
    0x80014C10: 0x80015468,
    0x800150B0: 0x80015908,
    0x80019698: 0x80019DD4,
    0x800196B8: 0x80019DF4,
    0x80019A68: 0x8001A19C,
    0x80019B48: 0x8001A280,
    0x80019B4C: 0x8001A284,
    0x80019B50: 0x8001A288,
    0x80019B90: 0x8001A2C8,
    0x80019BC0: 0x8001A2F8,
    0x80019C34: 0x8001A36C,
    0x80019C40: 0x8001A378,
    0x80019C44: 0x8001A37C,
    0x80019CE4: 0x8001A414,
    0x80019F5C: 0x8001A68C,
    0x80019F74: 0x8001A6A4,
    0x80019F78: 0x8001A6A8,
    0x80019FF8: 0x8001A728,
    0x8001A07C: 0x8001A7AC,
    0x8001A0C4: 0x8001A7F4,
    0x8001A0E4: 0x8001A814,
    0x8001A9E0: 0x8001B108,
    0x8001A9E8: 0x8001B110,
    0x8001A9EC: 0x8001B114,
    0x8001BB28: 0x8001C238,
    0x8001BB38: 0x8001C248,
    0x8001BB4C: 0x8001C25C,
    0x8001BB74: 0x8001C284,
    0x8001BB84: 0x8001C294,
    0x8001BB98: 0x8001C2A8,
    0x8001BBB4: 0x8001C2C4,
    0x8001BBB8: 0x8001C2C8,
    0x8001BBBC: 0x8001C2CC,
    0x8001BBD4: 0x8001C2E4,
    0x8001BBE4: 0x8001C2F4,
    0x8001BBE8: 0x8001C2F8,
    0x8001BCD0: 0x8001C3E0,
    0x8001BCD4: 0x8001C3E4,
    0x8001BE8C: 0x8001C59C,
    0x8001C004: 0x8001C714,
    0x8001C00C: 0x8001C71C,
    0x8001C058: 0x8001C768,
    0x8001C0A0: 0x8001C7B0,
    0x8001C0C4: 0x8001C7D4,
    0x8001C15C: 0x8001C86C,
    0x8001C164: 0x8001C874,
    0x8001C178: 0x8001C888,
    0x8001C1B8: 0x8001C8C8,
    0x8001C20C: 0x8001C91C,
    0x80022EB0: 0x80023598,
    0x80023B78: 0x80024260,
    0x80023C00: 0x800242E8,
    0x80023C48: 0x80024330,
    0x80023DF8: 0x800244D4,
    0x80023E04: 0x800244E0,
    0x80023E0C: 0x800244E8,
    0x80023E20: 0x800244FC,
    0x80023EF0: 0x800245CC,
    0x80023F00: 0x800245DC,
    0x80023FA4: 0x80024680,
    0x80026B18: 0x800271E4,
    0x800271A8: 0x80027868,
    0x800271B4: 0x80027874,
    0x800271F4: 0x800278B4,
    0x800272A8: 0x80027968,
    0x800272F0: 0x800279B0,
    0x800272F4: 0x800279B4,
    0x800272F8: 0x800279B8,
    0x80027300: 0x800279C0,
    0x8002730C: 0x800279CC,
    0x80027328: 0x800279E8,
    0x800273B0: 0x80027A68,
    0x800273B8: 0x80027A70,
    0x800273D4: 0x80027A8C,
    0x80027414: 0x80027AC8,
    0x8002748C: 0x80027B44,
    0x80027490: 0x80027B48,
    0x800274AC: 0x80027B64,
    0x800274D0: 0x80027B88,
    0x800274D4: 0x80027B8C,
    0x800274D8: 0x80027B90,
    0x800274E0: 0x80027B98,
    0x800274E4: 0x80027B9C,
    0x80027B3C: 0x800281EC,
    0x80027B64: 0x80028214,
    0x80027B68: 0x80028218,
    0x80027B6C: 0x8002821C,
    0x80027B74: 0x80028224,
    0x80027B80: 0x80028230,
    0x80027B8C: 0x8002823C,
    0x80027B90: 0x80028240,
    0x80027B94: 0x80028244,
    0x80027B9C: 0x8002824C,
    0x80027BA0: 0x80028250,
    0x80027DE8: 0x8002848C,
    0x80027DF8: 0x8002849C,
    0x8002B8E0: 0x8002BF58,
    0x8002B8E8: 0x8002BF60,
    0x8002B8F4: 0x8002BF6C,
    0x80033500: 0x80033484,
    0x80033554: 0x800334D8,
    0x80033594: 0x80033518,
    0x800335C0: 0x80033544,
    0x8003860C: 0x80038544,
    0x80038848: 0x80038780,
    0x80038E24: 0x80038D64,
    0x80038E28: 0x80038D68,
    0x80038E84: 0x80038DC4,
    0x80038EB8: 0x80038DF8,
    0x80038ED8: 0x80038E18,
    0x8003925C: 0x8003919C,
    0x8003936C: 0x800392AC,
    0x80039370: 0x800392B0,
    0x80039394: 0x800392D4,
    0x80039398: 0x800392D8,
    0x800393C4: 0x80039304,
    0x800393E4: 0x80039324,
    0x80039420: 0x80039364,
    0x80040FB0: 0x800497C8,
    0x80040FB4: 0x800497CC,}


def _fix(g):
    ph, PH, PHV1 = g['ph'], g['PHASE_HALF'], g['PHASE_HALF_V1']
    fifth = g['fifth']
    w = g['w']
    return {
        # the physics: the +0xac step's last shift in v0; the position's
        # step in v0
        0x8001C004: [w(0x8001C714, 'addiu $2,$2,511', 'addiu $2,$2,255')],
        0x8001C00C: [w(0x8001C71C, 'sra $2,$2,9', 'sra $2,$2,8')],
        0x8001C0A0: [('ib', 0x8001C7B0, PH)],
        0x8001C0C4: [('ib', 0x8001C7D4, PH)],
        # the speed: its step is s2 - s0 here, the push in v1, the engine's
        # loss in s0
        0x80019F74: [('jal', 0x8001A6A4, 'speed_step')],
        0x80019F78: [w(0x8001A6A8, 'subu $2,$18,$16', 'addu $2,$2,$3')],
        0x8001A0C4: [('ib', 0x8001A7F4, PHV1)],
        0x80019CE4: [('ib', 0x8001A414, asm(['lui $1,0x808d',
                                              'sw $16,-8($1)']))],
        # "1/5 of the gap": a division by 5 here, v0 to v0
        0x800267D0: fifth(0x80026EA8, 12, '$2', '$2'),
        0x80027014: fifth(0x800276D8, 12, '$2', '$2'),
        0x800278D0: fifth(0x80027F8C, 12, '$2', '$2'),
        0x80027C10: fifth(0x800282C0, 12, '$2', '$2'),
        # the slide: its energy x 4 in v1; the yaw rate's push s0 x 16, the
        # other branch's s0 / 2 (/ 4); the angle's square >> 4 >> 12; the
        # gap / 64 in a1
        0x800271F4: [w(0x800278B4, 'sll $3,$3,1', 'sll $3,$3,2')],
        0x800272A8: [w(0x80027968, 'sll $2,$16,3', 'sll $2,$16,4'),
                     w(0x80027A04, 'sra $2,$2,2', 'sra $2,$2,1')],
        0x80027414: [w(0x80027AC8, 'addiu $4,$4,8191', 'addiu $4,$4,4095')],
        0x80027418: [w(0x80027AD8, 'sra $2,$4,13', 'sra $2,$4,12')],
        0x80027440: [w(0x80027AF0, 'addiu $5,$5,127', 'addiu $5,$5,63')],
        0x80027444: [w(0x80027AF8, 'sra $3,$5,7', 'sra $3,$5,6')],
        # recovering: the first decay's steps in v0
        0x80027B64: [('jal', 0x80028214, 'dec32_a0')],
        0x80027B68: [w(0x80028218, 0, 'subu $2,$2,$3')],
        0x80027B6C: [('w', 0x8002821C, 0, 0x04410002)],
        0x80027B74: [w(0x80028224, 0, 'addiu $2,$2,31')],
        0x80027B80: [w(0x80028230, 0, 'sra $4,$2,5')],
        # the race handler: paused, the count less one
        0x80014604: [('jal', 0x80014E60, 'p_sub_rf')],
        # the chase view: its step in v0
        0x8002B8E0: [('jal', 0x8002BF58, 'cam_k_v0')],
        0x8002B8E8: [w(0x8002BF60, 0, 'addiu $2,$2,3')],
        0x8002B8F4: [w(0x8002BF6C, 0, 'sra $2,$2,2')],
        # the CPU cars: along the heading, the second in v0; across the
        # road x sin >> 11 in one shift, four places
        0x80023C48: [('ib', 0x80024330, PH)],
        0x80023CD8: [w(0x800243C0, 'addiu $3,$3,4095', 'addiu $3,$3,2047')],
        0x80023CE4: [w(0x800243CC, 'sra $3,$3,12', 'sra $3,$3,11')],
        0x80023D18: [w(0x800243FC, 'addiu $3,$3,4095', 'addiu $3,$3,2047')],
        0x80023D20: [w(0x80024404, 'sra $3,$3,12', 'sra $3,$3,11')],
        0x80023D64: [w(0x80024444, 'addiu $3,$3,4095', 'addiu $3,$3,2047')],
        0x80023D70: [w(0x80024450, 'sra $3,$3,12', 'sra $3,$3,11')],
        0x80023DA4: [w(0x80024480, 'addiu $2,$2,4095', 'addiu $2,$2,2047')],
        0x80023DAC: [w(0x80024488, 'sra $2,$2,12', 'sra $2,$2,11')],
        # the helicopter: its step in s3, its ease's divisor in s2
        0x8003860C: [('ib', 0x80038544, asm(ph() + ['addu $19,$19,$1',
                                                     'sra $19,$19,1']))],
        0x80038848: [('ib', 0x80038780, asm(['addu $18,$18,$18',
                                              'addiu $18,$18,-1']))],
        # the airliner's moves
        0x80038E84: [w(0x80038DC4, 'sra $2,$4,17', 'sra $2,$4,16')],
        0x80038EB8: [w(0x80038DF8, 'sra $2,$6,17', 'sra $2,$6,16')],
        0x80038ED8: [w(0x80038E18, 'sra $3,$5,17', 'sra $3,$5,16')],
    }


_cfg = dict(
    names=('Ridge Racer (Japan), SLPS-00001', 'RR_JP_REAL', 'rr_jp_real',
           'slps00001_real_writes'),
    phase=0x808C0FEC,
    race_frame=0x80173310,
    smooth=0x80077140,
    rec=0x8002B024,
    table=0x80010108,
    his={'p_sub_rf': 0x8017, 'p_add_8008': 0x8008, 'p_sub_8013': 0x8013,
         'p_add_v1_8013': 0x8013, 'p_v0_v1_801e': 0x801D,
         'p_v1_v0_801e': 0x801D},
    delta={}, ranges=RANGES, amap=AMAP, fix=None)
_src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                    'real_scus94300.py')


_cfg['fix'] = _fix
_ns = {'C_OVERRIDE': _cfg, '__file__': _src}
exec(compile(open(_src).read(), _src, 'exec'), _ns)
globals().update({k: v for k, v in _ns.items()
                  if k in ('BASE', 'REAL_PHASE', 'NAMES', 'HELPERS',
                           'ROUTINES', 'RAND_SEED')})
