"""Ridge Racer (USA), SCUS-94300: the Real FPS type's edits of the race's
logic for a tick of half the length, as real_edits.py has them for the
Turbo Mode Bonus Disc's RR30, each found again in this version's code (an
older compiler: the same logic, other registers and instructions in
places; see ../README.md, "Real"). The edit kinds are real_edits.py's,
with ('j', addr, helper), a jump to a helper in place.
The phase and the birds' steps are in the last words of the FPS code's
state page (RRA_FPS_STATE, 0x801f8000, in the game's RAM); the routines
moved and the helpers are in patch memory."""
from asm import asm


def I(s):
    return asm([s])[0]


# The version: this disc's addresses; real_sces00001.py runs this file with
# its own (C_OVERRIDE), each routine where it is in that disc's code
C = globals().get('C_OVERRIDE') or dict(
    names=('Ridge Racer (USA), SCUS-94300', 'RR_REAL', 'rr_real',
           'scus94300_real_writes'),
    phase=0x801F8FFC,        # the last word of the FPS code's state
    race_frame=0x80176AE4,   # RRA_RACE_FRAME
    smooth=0x80079FA8,       # the gp+40 of RR30 (half_smooth)
    rec=0x8002A99C,          # the replay's recording
    table=0x80010108,        # the speed routine's jump table
    # the at each count's store uses (lui at, hi), by the helper's name
    his={'p_sub_rf': 0x8017, 'p_add_8008': 0x8008, 'p_sub_8013': 0x8013,
         'p_add_v1_8013': 0x8013, 'p_v0_v1_801e': 0x801E,
         'p_v1_v0_801e': 0x801E},
    delta={})                # routine start (here) -> its offset there


def hi_lo(a):
    return (a + 0x8000) >> 16, a - (((a + 0x8000) >> 16) << 16)


BASE = 0x808D0000
REAL_PHASE = C['phase']
# the game's random numbers come from the BIOS's rand (A(2Fh)), whose seed
# is the BIOS's own: with the Real type the game's stub of it calls the
# same generator here, with a seed rr_fps.c can keep
RAND_SEED = 0x808CFFF0
PH_HI, PH_LO = hi_lo(REAL_PHASE)
NAMES = C['names']
RF_HI, RF_LO = hi_lo(C['race_frame'])
SM_HI, SM_LO = hi_lo(C['smooth'])


def ph(r='$1'):
    # the phase into r
    return ['lui %s,0x%x' % (r, PH_HI), 'lw %s,%d(%s)' % (r, PH_LO, r), 'nop']


PHASE_LOAD = asm(ph())
PHASE_HALF = asm(ph() + ['addu $2,$2,$1', 'sra $2,$2,1'])
PHASE_HALF_V1 = asm(ph() + ['addu $3,$3,$1', 'sra $3,$3,1'])
ADDU_V0_AT = I('addu $2,$2,$1')
SUBU_V0_AT = I('subu $2,$2,$1')


def w(addr, new, old):
    return ('w', addr, I(new) if isinstance(new, str) else new,
            I(old) if isinstance(old, str) else old)


def fifth(at, n, src, dst):
    """The game's "move 1/5 of the gap a tick", here x 20 / 100 or x 2 /
    10 by a division: 1 - sqrt(0.8) of it a tick, x 0x360da3a4 >> 33
    rounded to the nearest, as RR30's (real_edits.py, fifth). n words from
    at (the multiply's first word to the mflo) replaced in place"""
    words = asm(['lui $1,0x360d', 'ori $1,$1,0xa3a4', 'mult %s,$1' % src,
                 'mfhi %s' % dst, 'addiu %s,%s,1' % (dst, dst),
                 'sra %s,%s,1' % (dst, dst)])
    return [('blk', at, words + [0] * (n - len(words)))]


HELPERS = {
    # speed += (s2 - s1) / 2 a tick, rounded by the phase
    # (less the engine's loss against the wheels, taken whole: below)
    'speed_step': ['lui $1,0x808d', 'lw $1,-8($1)', 'nop', 'subu $2,$2,$1'] +
    ph() + ['andi $1,$1,1', 'addu $2,$2,$1', 'sra $2,$2,1',
                          'jr $31', 'addu $2,$3,$2'],
    # the slip += |a0| / 2: at holds the address its store uses
    'slip_step': ph('$25') + ['andi $25,$25,1', 'addu $2,$2,$25',
                              'sra $2,$2,1', 'jr $31', 'addu $3,$3,$2'],
    # 0x80079fa8 = (it + target) / 2 a tick: 1 - 1/sqrt(2) of the gap
    'half_smooth': ['lui $25,0x%x' % SM_HI, 'lw $25,%d($25)' % SM_LO, 'nop',
                    'subu $2,$2,$25', 'subu $2,$2,$25',
                    'sll $24,$2,6', 'sll $1,$2,3', 'addu $24,$24,$1',
                    'sll $1,$2,1', 'addu $24,$24,$1', 'addu $24,$24,$2',
                    'sra $1,$24,31', 'andi $1,$1,255', 'addu $24,$24,$1',
                    'sra $24,$24,8', 'jr $31', 'addu $2,$25,$24'],
    # the race handler's count (0x80176ae4): += the phase (toggled here);
    # v1 for its "== 2" the count before, on the tick it moves, else
    # 0xffff. at is left as the handler set it
    'rf_tick': ['lui $25,0x%x' % PH_HI, 'lw $24,%d($25)' % PH_LO, 'nop',
                'xori $24,$24,1', 'sw $24,%d($25)' % PH_LO,
                'addu $2,$3,$24', 'addiu $24,$24,-1', 'andi $24,$24,0xffff',
                'jr $31', 'or $3,$3,$24'],
    # the count for an "== N" event: as it is on the tick it moved, else
    # 0xffff
    'rf_ev_a0': ph() + ['lui $4,0x%x' % RF_HI, 'lhu $4,%d($4)' % RF_LO,
                        'addiu $1,$1,-1', 'andi $1,$1,0xffff', 'jr $31',
                        'or $4,$4,$1'],
    'rf_ev_v1': ph() + ['lui $3,0x%x' % RF_HI, 'lhu $3,%d($3)' % RF_LO,
                        'addiu $1,$1,-1', 'andi $1,$1,0xffff', 'jr $31',
                        'or $3,$3,$1'],
    # a0 = the lap's ticks (+0xdc[lap]) + phase
    'lap_tick': ['lw $4,220($16)'] + ph() + ['jr $31', 'addu $4,$4,$1'],
}


def pstep(name, op, rd, rs):
    # rd = rs op phase, at put back as the code left it (lui at,hi)
    HELPERS[name] = ph() + ['%s $%d,$%d,$1' % (op, rd, rs), 'jr $31',
                            'lui $1,0x%x' % C['his'][name]]


pstep('p_sub_rf', 'subu', 2, 2)
pstep('p_add_8008', 'addu', 2, 2)
pstep('p_sub_8013', 'subu', 2, 2)
pstep('p_add_v1_8013', 'addu', 3, 3)
pstep('p_v0_v1_801e', 'subu', 2, 3)
pstep('p_v1_v0_801e', 'subu', 3, 2)


def dec_helper(n, R):
    # R = v1 decayed by (2^n-1)/2^n over two ticks (real_edits.py's)
    r = '$%d' % R
    return ['sra $24,$3,31', 'xor $25,$3,$24', 'subu $25,$25,$24',
            'addiu $1,$25,%d' % ((1 << n) - 1), 'sra $1,$1,%d' % n,
            'lui %s,0x%x' % (r, PH_HI), 'lw %s,%d(%s)' % (r, PH_LO, r), 'nop',
            'addu $1,$1,%s' % r, 'sra $1,$1,1',
            'subu $25,$25,$1', 'xor %s,$25,$24' % r, 'jr $31',
            'subu %s,%s,$24' % (r, r)]


HELPERS['dec32_v0'] = dec_helper(5, 2)
HELPERS['dec32_a0'] = dec_helper(5, 4)
HELPERS['dec16_v0'] = dec_helper(4, 2)


def mul_helper(r, k, sh):
    r = '$%d' % r
    return ['sra $1,%s,31' % r, 'xor %s,%s,$1' % (r, r),
            'subu %s,%s,$1' % (r, r), 'ori $24,$0,%d' % k,
            'mult %s,$24' % r, 'mflo %s' % r, 'nop', 'nop',
            'sra %s,%s,%d' % (r, r, sh), 'xor %s,%s,$1' % (r, r), 'jr $31',
            'subu %s,%s,$1' % (r, r)]


HELPERS['mul181_v0'] = mul_helper(2, 181, 8)
HELPERS['cam_k_v1'] = mul_helper(3, 8781, 16)
HELPERS['cam_k_v0'] = mul_helper(2, 8781, 16)


def gate(target):
    # on to target when the phase is 1, else back
    return ['raw'] + asm(ph()) + [0x10200003, 0,
                                  0x08000000 | ((target >> 2) & 0x03FFFFFF),
                                  0, 0x03E00008, 0]


# The replay's recording (0x8002a99c): on the phase-1 ticks
HELPERS['rec_gate'] = gate(C['rec'])

# rand: the BIOS's generator, its seed here
HELPERS['rand'] = ['lui $9,0x%x' % ((RAND_SEED + 0x8000) >> 16),
                   'lw $2,%d($9)' % (RAND_SEED - (((RAND_SEED + 0x8000) >> 16) << 16)),
                   'lui $3,0x41c6', 'ori $3,$3,0x4e6d', 'mult $2,$3',
                   'mflo $2', 'addiu $2,$2,12345',
                   'sw $2,%d($9)' % (RAND_SEED - (((RAND_SEED + 0x8000) >> 16) << 16)),
                   'srl $2,$2,16', 'jr $31', 'andi $2,$2,0x7fff']
RAND = (0x80040FB0, 0x80040FC0, [
    ('j', 0x80040FB0, 'rand'),
    w(0x80040FB4, 0, 'jr $10'),
])

PHYSICS = (0x8001BD80, 0x8001C68C, [
    # +0xac's step: (v*k)>>8 then x a0 >> 9 (one branch) or not, then >> 8
    # rounded toward 0, the both: >> 18 and >> 17 in all
    w(0x8001C004, 'addiu $3,$3,511', 'addiu $3,$3,255'),
    w(0x8001C00C, 'sra $3,$3,9', 'sra $3,$3,8'),
    # yaw += 3 * yaw rate: half of it a tick, rounded toward 0
    ('ib', 0x8001C058, asm(['srl $2,$3,31', 'addu $3,$3,$2', 'sra $3,$3,1'])),
    # position += velocity >> 8 rounded toward 0: the stock step halved,
    # down on even ticks and up on odd ones
    ('ib', 0x8001C0A0, PHASE_HALF_V1),
    ('ib', 0x8001C0C4, PHASE_HALF_V1),
    # in the air: height += vertical speed / 8 -> / 16, gravity 12 -> 6
    w(0x8001C15C, 'addiu $3,$3,15', 'addiu $3,$3,7'),
    w(0x8001C164, 'sra $3,$3,4', 'sra $3,$3,3'),
    w(0x8001C178, 'addiu $2,$2,6', 'addiu $2,$2,12'),
    # ticks in the air: the long jump's sound after 16 -> 31, the landing
    # effect after 21 -> 41
    w(0x8001C1B8, 'slti $2,$2,31', 'slti $2,$2,16'),
    w(0x8001C20C, 'slti $2,$2,41', 'slti $2,$2,21'),
    # the automatic gearbox, a gear up over 6400 rpm or down under 3500 -
    # 200 x (6 - gear) once a tick: on phase-0 fields it sees 5000 rpm
    ('ib', 0x8001BE8C, PHASE_LOAD + asm(['subu $1,$0,$1', 'addiu $5,$5,-5000',
                                         'and $5,$5,$1', 'addiu $5,$5,5000'])),
])

SPEED = (0x800195B0, 0x8001A330, [
    ('table', C['table'], 8),
    # the pedal's ramp, 25 a tick to 256: 12
    w(0x80019698, 'addiu $2,$2,-12', 'addiu $2,$2,-25'),
    w(0x800196B8, 'addiu $2,$3,12', 'addiu $2,$3,25'),
    # the engine's smoothing, 1/8 or 1/16 of the gap a tick rounded toward
    # 0: the stock step halved by the phase, so it stops where stock does
    ('ib', 0x80019A68, PHASE_HALF),
    # the landing boost, 20 x 0x80130f00 a tick: 10 x
    w(0x80019F5C, 'sll $2,$2,1', 'sll $2,$2,2'),
    # speed += (s2 - s1) / 2 a tick, rounded by the phase
    ('jal', 0x80019F74, 'speed_step'),
    w(0x80019F78, 'subu $2,$18,$17', 'addu $2,$2,$3'),
    # the slip 0x80130eb4 += |a0| / 2, its decay 0x40000 -> 0x20000
    ('jal', 0x80019B90, 'slip_step'),
    w(0x80019BC0, 'lui $2,0xfffe', 'lui $2,0xfffc'),
    # the engine's push, (speed x gear) >> 8 >> 5 >> 7 (one transmission)
    # or >> 4 (the other), stored at 0x8001a0c4: the stock push halved,
    # down on even ticks and up on odd ones, so two fields add it whole
    ('ib', 0x8001A0C4, asm(ph() + ['addu $4,$4,$1', 'sra $4,$4,1'])),
    # the velocity's decay x 996/1000 or x 94/100: 998/1000 and 97/100;
    # in the air the push x 143/160: 151/160
    ('rep', 0x80019FF8, 5, asm(['sll $2,$3,10', 'sll $1,$3,4', 'subu $2,$2,$1',
                                 'sll $1,$3,3', 'subu $2,$2,$1', 'sll $1,$3,1',
                                 'subu $2,$2,$1', 'addiu $2,$2,250'])),
    ('rep', 0x8001A07C, 5, asm(['sll $2,$3,6', 'sll $1,$3,5', 'addu $2,$2,$1',
                                 'addu $2,$2,$3', 'addiu $2,$2,25'])),
    ('rep', 0x8001A0E4, 4, asm(['sll $2,$3,7', 'sll $1,$3,4', 'addu $2,$2,$1',
                                 'sll $1,$3,3', 'addu $2,$2,$1', 'subu $2,$2,$3',
                                 'addiu $2,$2,40'])),
    # the rpm's first loss (s1 at 0x80019ce4), the engine against the
    # wheels, from the change of rpm x gear since the last tick outside a
    # dead zone of -12500..100000: a field's change is half a tick's, so
    # the dead zone is halved, and the loss is taken whole (speed_step),
    # as a gear change brings it all in one field. Kept at 0x808cfff8
    w(0x80019C34, 'slti $2,$4,-6249', 'slti $2,$4,-12499'),
    w(0x80019C40, 'lui $2,0', 'lui $2,1'),
    w(0x80019C44, 'ori $2,$2,0xc350', 'ori $2,$2,0x86a0'),
    ('ib', 0x80019CE4, asm(['lui $1,0x808d', 'sw $17,-8($1)'])),
    # 0x80079fa8 = (it + target) / 2 a tick: 1 - 1/sqrt(2) of the gap
    ('jal', 0x80019B48, 'half_smooth'),
    w(0x80019B4C, 0, 'addu $2,$2,$3'),
    w(0x80019B50, 0, 'sra $2,$2,1'),
])

# The velocity (0x800265d0, the handlers' call): |velocity + push| as the
# square root of the vectors' sum, >> 6, truncated: stock loses half a unit
# a tick to that on average, two fields a whole one, which held a car in
# the wheelspin back. It adds a quarter (16 >> 6) first
VEL = (0x800265D0, 0x800267A4, [
    ('ib', 0x80026764, asm(['addiu $2,$2,16'])),
])

H_GRIP = (0x800267A4, 0x80026B50,
          fifth(0x800267D0, 15, '$2', '$3') + [
              # the ticks the slide's trigger is held (0x8007f124)
              ('jal', 0x80026B18, 'p_add_8008'),
          ])

H_SLIDE = (0x80027074, 0x800278A4, [
    # the slide's energy (0x80176ac8) drained by half of each stock step
    w(0x800271A8, 'addiu $3,$3,511', 'addiu $3,$3,255'),
    w(0x800271B4, 'sra $3,$3,9', 'sra $3,$3,8'),
    w(0x800271F4, 'sll $2,$2,1', 'sll $2,$2,2'),
    # the yaw rate 0x80130f64's push from the steering, half (and the
    # other branch's add of it / 32: / 64)
    w(0x800272A8, 'sll $16,$5,3', 'sll $16,$5,4'),
    # its decay x 31/32, and the turn added: half, rounded by the phase
    ('jal', 0x800272F0, 'dec32_v0'),
    w(0x800272F4, 0, 'subu $2,$2,$3'),
    ('w', 0x800272F8, 0, 0x04410002),
    w(0x80027300, 0, 'addiu $2,$2,31'),
    w(0x8002730C, 0, 'sra $2,$2,5'),
    ('ib', 0x80027328, PHASE_HALF),
    # heading += yaw rate / 256 a tick: / 512
    w(0x800273B0, 'addiu $3,$3,511', 'addiu $3,$3,255'),
    w(0x800273B8, 'sra $3,$3,9', 'sra $3,$3,8'),
    # the energy: -64 a tick, the angle's square >> 16, the gap / 64, the
    # speed under half of +0x44 / 8, +0xca x 4: each half
    w(0x800273D4, 'addiu $2,$2,-32', 'addiu $2,$2,-64'),
    w(0x80027414, 'addiu $5,$5,8191', 'addiu $5,$5,4095'),
    w(0x80027418, 'sra $5,$5,13', 'sra $5,$5,12'),
    w(0x80027440, 'addiu $4,$4,511', 'addiu $4,$4,255'),
    w(0x80027444, 'sra $4,$4,9', 'sra $4,$4,8'),
    w(0x8002748C, 'addiu $2,$2,15', 'addiu $2,$2,7'),
    w(0x80027490, 'sra $2,$2,4', 'sra $2,$2,3'),
    w(0x800274AC, 'sll $2,$2,1', 'sll $2,$2,2'),
    # out of energy: the yaw rate x 15/16 a tick
    ('jal', 0x800274D0, 'dec16_v0'),
    w(0x800274D4, 0, 'subu $2,$2,$3'),
    ('w', 0x800274D8, 0, 0x04410002),
    w(0x800274E0, 0, 'addiu $2,$2,15'),
    w(0x800274E4, 0, 'sra $2,$2,4'),
])

H_SLIDE_ANGLE = (0x80026F24, 0x80027074, fifth(0x80027014, 13, '$2', '$2'))

H_RECOVER = (0x800278A4, 0x80027BE4,
             fifth(0x800278D0, 15, '$2', '$3') + [
                 ('jal', 0x80027B3C, 'p_add_8008'),
                 # 0x80080424 and 0x801db684 x 31/32 a tick
                 ('jal', 0x80027B64, 'dec32_a0'),
                 w(0x80027B68, 0, 'subu $4,$2,$3'),
                 ('w', 0x80027B6C, 0, 0x04810002),
                 w(0x80027B74, 0, 'addiu $4,$4,31'),
                 w(0x80027B80, 0, 'sra $4,$4,5'),
                 ('jal', 0x80027B8C, 'dec32_v0'),
                 w(0x80027B90, 0, 'subu $2,$2,$3'),
                 ('w', 0x80027B94, 0, 0x04410002),
                 w(0x80027B9C, 0, 'addiu $2,$2,31'),
                 w(0x80027BA0, 0, 'sra $2,$2,5'),
             ])

H_SPIN = (0x80027BE4, 0x80027ED4,
          fifth(0x80027C10, 15, '$2', '$3') + [
              # the wheelspin's energy (0x80130f70) less +0xca and
              # +0xc8 + 8 a tick: half of each
              ('ib', 0x80027DE8, asm(['sra $2,$2,1'])),
              ('ib', 0x80027DF8, asm(['sra $1,$17,1'])),
              w(0x80027DF8, 'subu $2,$2,$1', 'subu $2,$2,$17'),
          ])

STEER = (0x8001B9D4, 0x8001BD80, [
    w(0x8001BB28, 'slti $2,$3,-4480', 'slti $2,$3,-4095'),
    w(0x8001BB74, 'slti $2,$3,4481', 'slti $2,$3,4096'),
    w(0x8001BB38, 'addiu $2,$3,-640', 'addiu $2,$3,-1280'),
    w(0x8001BB84, 'addiu $2,$3,640', 'addiu $2,$3,1280'),
    w(0x8001BB4C, 'addiu $2,$2,-3', 'addiu $2,$2,-6'),
    w(0x8001BB98, 'addiu $2,$2,3', 'addiu $2,$2,6'),
    ('jal', 0x8001BBB4, 'mul181_v0'),
    w(0x8001BBB8, 0, 'addu $2,$2,$3'),
    w(0x8001BBBC, 0, 'sra $2,$2,1'),
    w(0x8001BBD4, 'sll $2,$3,4', 'sll $2,$3,3'),
    w(0x8001BBE4, 'addiu $2,$2,15', 'addiu $2,$2,7'),
    w(0x8001BBE8, 'sra $2,$2,4', 'sra $2,$2,3'),
    w(0x8001BCD0, 'addiu $2,$2,1', 'addiu $2,$2,3'),
    w(0x8001BCD4, 'sra $2,$2,1', 'sra $2,$2,2'),
])

CAMERA = (0x8002B520, 0x8002BE8C, [
    ('jal', 0x8002B8E0, 'cam_k_v1'),
    w(0x8002B8E8, 0, 'addiu $3,$3,3'),
    w(0x8002B8F4, 0, 'sra $3,$3,2'),
])

GROUND = (0x80033600, 0x80033784, [])

PITCH = (0x800334B4, 0x80033600, [
    ('ib', 0x80033500, PHASE_LOAD),
    ('w', 0x80033500, ADDU_V0_AT, I('addiu $2,$2,1')),
    ('ib', 0x80033554, PHASE_LOAD),
    ('w', 0x80033554, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x80033594, 'addiu $2,$2,-1', 'addiu $2,$2,-2'),
    ('rep', 0x800335C0, 6, asm(['sra $1,$3,31', 'xor $2,$3,$1', 'subu $2,$2,$1',
                                 'ori $24,$0,221', 'mult $2,$24', 'mflo $2',
                                 'nop', 'nop', 'sra $2,$2,8', 'xor $2,$2,$1',
                                 'subu $2,$2,$1'])),
])

GAUGES = (0x8001A9A4, 0x8001AB5C, [
    ('jal', 0x8001A9E0, 'cam_k_v0'),
    w(0x8001A9E8, 0, 'addiu $2,$2,3'),
    w(0x8001A9EC, 0, 'sra $2,$2,2'),
])

RACE = (0x800143CC, 0x80015254, [
    ('jal', 0x800143FC, 'rf_tick'),
    # paused: the count held
    ('jal', 0x80014604, 'p_sub_rf'),
    # the lap's time (0x8007f11c)
    ('jal', 0x80014794, 'p_add_8008'),
    # a timer (0x80130e94) counted down while not 0
    ('jal', 0x800147A8, 'p_sub_8013'),
    # the countdown's sounds, "== 300"
    ('jal', 0x8001486C, 'rf_ev_a0'),
    w(0x80014870, 0, 'lhu $4,%d($4)' % RF_LO),
    ('jal', 0x80014894, 'rf_ev_v1'),
    w(0x80014898, 0, 'lhu $3,%d($3)' % RF_LO),
    # the time left (0x80130c5c), both places
    ('jal', 0x800148F4, 'p_sub_8013'),
    ('jal', 0x80014AAC, 'p_sub_8013'),
    # the lap's own time and the race's (0x80130cc4)
    ('jal', 0x80014AC8, 'lap_tick'),
    w(0x80014AD0, 0, 'addiu $4,$4,1'),
    ('jal', 0x80014AE8, 'p_add_v1_8013'),
    # the count down 0x801dae2c after the race (twice)
    ('jal', 0x80014B84, 'p_v0_v1_801e'),
    ('jal', 0x80014C10, 'p_v1_v0_801e'),
    # the replay's recording
    ('jal', 0x800150B0, 'rec_gate'),
])

CPU_SPEED = (0x800228A0, 0x80022F44, [
    ('ib', 0x80022EB0, PHASE_HALF_V1),
])

CPU_MOVE = (0x80023B48, 0x8002404C, [
    # +0x100 / 3 a tick: / 6
    w(0x80023B78, 'ori $2,$0,6', 'ori $2,$0,3'),
    # along the heading (speed x cos, sin >> 16): the stock step halved by
    # the phase
    ('ib', 0x80023C00, PHASE_HALF),
    ('ib', 0x80023C48, asm(ph() + ['addu $4,$4,$1', 'sra $4,$4,1'])),
    # across the road (x sin >> 11): >> 12, four places
    w(0x80023CD8, 'addiu $3,$3,8191', 'addiu $3,$3,4095'),
    w(0x80023CE4, 'sra $3,$3,13', 'sra $3,$3,12'),
    w(0x80023D18, 'addiu $3,$3,8191', 'addiu $3,$3,4095'),
    w(0x80023D20, 'sra $3,$3,13', 'sra $3,$3,12'),
    w(0x80023D64, 'addiu $3,$3,8191', 'addiu $3,$3,4095'),
    w(0x80023D70, 'sra $3,$3,13', 'sra $3,$3,12'),
    w(0x80023DA4, 'addiu $3,$3,8191', 'addiu $3,$3,4095'),
    w(0x80023DAC, 'sra $3,$3,13', 'sra $3,$3,12'),
    # in the air: the ticks +1 on phase-1 ticks, the height + the fall's
    # speed / 16, the fall's speed +5 a tick
    ('ib', 0x80023DF8, PHASE_LOAD),
    ('w', 0x80023DF8, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x80023E04, 'addiu $3,$3,15', 'addiu $3,$3,7'),
    w(0x80023E0C, 'sra $3,$3,4', 'sra $3,$3,3'),
    w(0x80023E20, 'addiu $2,$2,5', 'addiu $2,$2,10'),
    # the bounce after a landing: the angle it adds halved, its count down
    # on phase-1 ticks
    ('ib', 0x80023EF0, asm(ph() + ['addu $3,$3,$1', 'sra $3,$3,1'])),
    ('ib', 0x80023F00, PHASE_LOAD),
    ('w', 0x80023F00, SUBU_V0_AT, I('addiu $2,$2,-1')),
    # the wheels' turn: half the speed a tick
    ('ib', 0x80023FA4, PHASE_HALF_V1),
])

FLY_HELI = (0x80038328, 0x80038A30, [
    ('ib', 0x8003860C, asm(ph() + ['addu $18,$18,$1', 'sra $18,$18,1'])),
    ('ib', 0x80038848, asm(['addu $19,$19,$19', 'addiu $19,$19,-1'])),
])

FLY_PLANE = (0x80038C74, 0x80038FE4, [
    ('ib', 0x80038E24, PHASE_LOAD),
    ('w', 0x80038E28, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x80038E84, 'sra $3,$3,17', 'sra $3,$3,16'),
    w(0x80038EB8, 'sra $5,$5,17', 'sra $5,$5,16'),
    w(0x80038ED8, 'sra $4,$4,17', 'sra $4,$4,16'),
])

# the birds' steps (real_edits.py's BIRD_STEP), the page's base in t9
PH_OFF = REAL_PHASE & 0xFFF
BIRDS_OFF = PH_OFF - 0x24
BIRD_STEP = [
    'lui $25,0x%x' % hi_lo(REAL_PHASE & ~0xFFF)[0],
    'addiu $25,$25,%d' % hi_lo(REAL_PHASE & ~0xFFF)[1], 'lw $24,%d($25)' % PH_OFF,
    'sll $1,$19,2', 'addu $25,$25,$1',
    'bnez $24,1f', 'sra $24,$2,1',
    'addu $1,$3,$24', 'sra $1,$1,12', 'sw $2,%d($25)' % BIRDS_OFF, 'lw $2,-12($16)', 'nop',
    'slt $1,$1,$2', 'bnez $1,3f', 'nop', 'move $24,$0',
    '3: lw $2,%d($25)' % BIRDS_OFF, 'nop', 'subu $2,$2,$24', 'addiu $2,$2,1',
    'sw $2,%d($25)' % BIRDS_OFF, 'b 2f', 'move $2,$24',
    '1: lw $1,%d($25)' % BIRDS_OFF, 'nop', 'beqz $1,2f', 'move $2,$0',
    'sw $0,%d($25)' % BIRDS_OFF, 'addiu $2,$1,-1',
    '2: nop',
]
FLY_BIRDS = (0x8003922C, 0x80039574, [
    ('ib', 0x8003925C, PHASE_LOAD),
    ('w', 0x8003925C, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x8003936C, 'addiu $2,$2,31', 'addiu $2,$2,15'),
    w(0x80039370, 'sra $2,$2,5', 'sra $2,$2,4'),
    w(0x80039394, 'addiu $2,$2,31', 'addiu $2,$2,15'),
    w(0x80039398, 'sra $2,$2,5', 'sra $2,$2,4'),
    ('ib', 0x800393C4, PHASE_LOAD),
    ('w', 0x800393C4, ADDU_V0_AT, I('addiu $2,$2,1')),
    ('ib', 0x800393E4, asm(BIRD_STEP)),
    ('ib', 0x80039420, asm(ph() + ['or $2,$2,$1'])),
])



def moved(r):
    # a routine and its edits where they are in the version's code: the
    # same offsets (delta), or where a version's code differs, its own
    # range (ranges), each edit's address (amap) and the edits of its own
    # that take an edit's place (fix, None for none)
    s, e, ed = r
    fixes = C.get('fix', {})
    if callable(fixes):
        fixes = fixes(globals())
    if s in C.get('ranges', {}):
        out = []
        for x in ed:
            if x[0] == 'table':
                out.append(x)
            elif x[1] in fixes:
                out += fixes[x[1]] or []
            else:
                out.append((x[0], C['amap'][x[1]]) + tuple(x[2:]))
        return C['ranges'][s] + (out,)
    d = C['delta'].get(s, 0)
    return (s + d, e + d,
            [x if x[0] == 'table' else (x[0], x[1] + d) + tuple(x[2:])
             for x in ed])


ROUTINES = [moved(r) for r in (
    RAND, VEL, FLY_HELI, FLY_PLANE, FLY_BIRDS, CPU_SPEED, CPU_MOVE, GROUND, PITCH,
    H_GRIP, H_SLIDE_ANGLE, H_SLIDE, H_RECOVER, H_SPIN, SPEED, PHYSICS, RACE,
    STEER, CAMERA, GAUGES)]
