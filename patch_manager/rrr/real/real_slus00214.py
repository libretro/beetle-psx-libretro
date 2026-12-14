"""Ridge Racer Revolution (USA), SLUS-00214: the Real FPS type's edits of
the race's logic for a tick of half the length (see ../README.md, "Real").
The method is Ridge Racer's (../../rr/README.md, "Real: every version"),
its edits found again in this game's code: each routine from the Ridge
Racer build whose code is closer (RR30, ../../rr/real/real_edits.py, or the
USA disc, ../../rr/real/real_scus94300.py), and what this game does of
its own (its drift, two of what flies, the slide's score) worked out here.
The edit kinds are real_edits.py's, with ('j', addr, helper), a jump to a
helper in place. Made by ../../rr/real/gen_real.py:

   PYTHONPATH=. python3 ../../rr/real/gen_real.py RIDGE.EXE real_slus00214 \
      > ../rrr_slus00214_real_code.h

RIDGE.EXE is the disc's game (SLUS_002.14 loads it). The phase and the
"Real in" word are the last two words of the FPS code's state
(RRA_FPS_STATE + 0x17f8); the routines moved, the helpers and what the
edits keep from a field for the next (0x808cffe8..0x808cfff8) are in
patch memory."""
from asm import asm


def I(s):
    return asm([s])[0]


def hi_lo(a):
    return (a + 0x8000) >> 16, a - (((a + 0x8000) >> 16) << 16)


# The version: this disc's addresses. real_<serial>.py runs this file with
# its own (C_OVERRIDE): its data's addresses, the "lui at" the game's
# stores of each count use (his), and its map of this disc's code to its
# own (map, word: see moved())
C = globals().get('C_OVERRIDE') or dict(
    names=('Ridge Racer Revolution (USA), SLUS-00214', 'RRR_REAL', 'rrr_real',
           'slus00214_real_writes'),
    phase=0x801F77FC,          # the FPS code's state + 0x17fc
    race_frame=0x801DC940,     # the race's count of ticks
    smooth=0x80070E0C,         # the engine's smoothed target
    table=0x80010000,          # the speed routine's jump table
    his={'p_sub_rf': 0x801E, 'p_add_8008': 0x8008, 'p_sub_8019': 0x8019,
         'p_v0_v1_801e': 0x801E, 'p_v1_v0_801e': 0x801E,
         'p_v0_v1_8019': 0x8019, 'p_add_801e': 0x801E, 'pk': 0x801E},
    ld={'ld_after': 0x801DD398, 'ld_shake': 0x801DDD94,
        'ld_flash': 0x801DCAA4})
NAMES = C['names']
BASE = 0x808D0000
REAL_PHASE = C['phase']
RACE_FRAME = C['race_frame']
SMOOTH = C['smooth']
RAND_SEED = 0x808CFFF0
A0TERM = 0x808CFFF8
VEL_OLD = 0x808CFFE8             # the player's velocity at the tick's start
VEL_REST = 0x808CFFEC            # what is left of its tick's loss
PH_HI, PH_LO = hi_lo(REAL_PHASE)
RF_HI, RF_LO = hi_lo(RACE_FRAME)
SM_HI, SM_LO = hi_lo(SMOOTH)
RS_HI, RS_LO = hi_lo(RAND_SEED)

# The demo's and the credits' calls of what they share with the race keep
# the stock code: they run a tick a frame, as Interpolated has them
def M(a):
    # an address of this disc's code where it is in the version's
    return C['map'](a) if C.get('map') else a


KEEP = tuple(M(a) for a in (
    0x8001F620, 0x8001F6C8,       # the title screen's race, its CPU cars
    0x8001F7C0, 0x8001F868,       # the credits' drive, its CPU cars
    0x80031428))                  # the credits' airship (flyer C)


def ph(r='$1'):
    # the phase into r
    return ['lui %s,0x%x' % (r, PH_HI), 'lw %s,%d(%s)' % (r, PH_LO, r), 'nop']


PHASE_LOAD = asm(ph())
PHASE_HALF = asm(ph() + ['addu $2,$2,$1', 'sra $2,$2,1'])
PHASE_HALF_V1 = asm(ph() + ['addu $3,$3,$1', 'sra $3,$3,1'])
ADDU_V0_AT = I('addu $2,$2,$1')
SUBU_V0_AT = I('subu $2,$2,$1')


# The velocity's loss in two halves (SPEED, at 0x8001318c, where both
# decays have stored the stock result at +0xa4)
VEL_STEP = ['lui $25,0x808d', 'lw $24,%d($25)' % (VEL_OLD - 0x808D0000),
            'lw $3,72($16)', 'lui $1,0x%x' % PH_HI, 'lw $1,%d($1)' % PH_LO,
            'subu $24,$24,$3', 'bnez $1,1f',
            'lw $3,%d($25)' % (VEL_OLD - 0x808D0000),
            'srl $1,$24,1', 'subu $24,$24,$1',
            'sw $24,%d($25)' % (VEL_REST - 0x808D0000), 'b 2f',
            'subu $3,$3,$1',
            '1: lw $24,%d($25)' % (VEL_REST - 0x808D0000), 'nop',
            'subu $3,$3,$24',
            '2: sw $3,72($16)']


def w(addr, new, old):
    return ('w', addr, I(new) if isinstance(new, str) else new,
            I(old) if isinstance(old, str) else old)


def fifth(lui_at, sra_at, subu_at):
    """The game's "move 1/5 of the gap a tick" (x 0x66666667 >> 33, less
    the sign): 1 - sqrt(0.8) of it, x 0x360da3a4 >> 33 rounded to the
    nearest, as RR30's (real_edits.py, fifth); v1 its result, v0 the
    gap's sign"""
    return [w(lui_at, 'lui $3,0x360d', 'lui $3,0x6666'),
            w(lui_at + 4, 'ori $3,$3,0xa3a4', 'ori $3,$3,0x6667'),
            w(sra_at, 'addiu $3,$3,1', 'sra $3,$3,1'),
            w(subu_at, 'sra $3,$3,1', 'subu $3,$3,$2')]


HELPERS = {
    # speed += (a1 - a2) / 2 a tick, rounded by the phase, less the
    # engine's loss against the wheels, taken whole (kept at A0TERM)
    'speed_step': ['lui $1,0x808d', 'lw $1,-8($1)', 'nop', 'subu $2,$2,$1'] +
    ph() + ['andi $1,$1,1', 'addu $2,$2,$1', 'sra $2,$2,1',
                          'jr $31', 'addu $2,$3,$2'],
    # the slip += |a0| / 2: at holds the address its store uses
    'slip_step': ph('$25') + ['andi $25,$25,1', 'addu $2,$2,$25',
                              'sra $2,$2,1', 'jr $31', 'addu $3,$3,$2'],
    # SMOOTH = (it + target) / 2 a tick: 1 - 1/sqrt(2) of the gap
    'half_smooth': ['lui $25,0x%x' % SM_HI, 'lw $25,%d($25)' % SM_LO, 'nop',
                    'subu $2,$2,$25', 'subu $2,$2,$25',
                    'sll $24,$2,6', 'sll $1,$2,3', 'addu $24,$24,$1',
                    'sll $1,$2,1', 'addu $24,$24,$1', 'addu $24,$24,$2',
                    'sra $1,$24,31', 'andi $1,$1,255', 'addu $24,$24,$1',
                    'sra $24,$24,8', 'jr $31', 'addu $2,$25,$24'],
    # the race handler's count: += the phase (toggled here); v0, which
    # its "== 2" reads, the count before on the tick it moves, else
    # 0xffff. at is left as the handler set it
    'rf_tick': ['lui $25,0x%x' % PH_HI, 'lw $24,%d($25)' % PH_LO, 'nop',
                'xori $24,$24,1', 'sw $24,%d($25)' % PH_LO,
                'addu $3,$2,$24', 'addiu $24,$24,-1', 'andi $24,$24,0xffff',
                'jr $31', 'or $2,$2,$24'],
    # the count for the countdown's "== N" events: as it is on the tick it
    # moved, else 0xffff
    'rf_ev_s0': ph() + ['lui $16,0x%x' % RF_HI, 'lhu $16,%d($16)' % RF_LO,
                        'addiu $1,$1,-1', 'andi $1,$1,0xffff', 'jr $31',
                        'or $16,$16,$1'],
    'rf_ev_v1': ph() + ['lui $3,0x%x' % RF_HI, 'lhu $3,%d($3)' % RF_LO,
                        'addiu $1,$1,-1', 'andi $1,$1,0xffff', 'jr $31',
                        'or $3,$3,$1'],
    # a0 = the lap's ticks + phase
    'lap_tick': ph() + ['jr $31', 'addu $4,$2,$1'],
    # the race's two times: a0 = v0 + phase, a1 = v1 + phase
    'race_times': ph() + ['addu $4,$2,$1', 'jr $31', 'addu $5,$3,$1'],
}


def pstep(name, op, rd, rs, hi):
    # rd = rs op phase, at put back as the code left it (lui at,hi)
    HELPERS[name] = ph() + ['%s $%d,$%d,$1' % (op, rd, rs), 'jr $31',
                            'lui $1,0x%x' % hi]


pstep('p_sub_rf', 'subu', 2, 2, C['his']['p_sub_rf'])
pstep('p_add_8008', 'addu', 2, 2, C['his']['p_add_8008'])
pstep('p_sub_8019', 'subu', 2, 2, C['his']['p_sub_8019'])
pstep('p_v0_v1_801e', 'subu', 2, 3, C['his']['p_v0_v1_801e'])
pstep('p_v1_v0_801e', 'subu', 3, 2, C['his']['p_v1_v0_801e'])
pstep('p_v0_v1_8019', 'subu', 2, 3, C['his']['p_v0_v1_8019'])
pstep('p_add_801e', 'addu', 2, 2, C['his']['p_add_801e'])


def ld_ph(name, r, shift=0):
    # r = a word of the game's, and at = the phase (x 2 for shift 1), for
    # a step in a branch's delay slot
    hi, lo = hi_lo(C['ld'][name])
    HELPERS[name] = ['lui $%d,0x%x' % (r, hi), 'lw $%d,%d($%d)' % (r, lo, r)] + \
        ph() + (['sll $1,$1,%d' % shift] if shift else []) + ['jr $31', 'nop']


ld_ph('ld_after', 3)
ld_ph('ld_shake', 2, 1)
ld_ph('ld_flash', 2)


def pk(name, k):
    # v0 += k on the ticks whose phase is 1 (the drift's score), at put
    # back (lui at,0x801e)
    HELPERS[name] = ph() + ['subu $1,$0,$1', 'addiu $25,$0,%d' % k,
                            'and $1,$1,$25', 'addu $2,$2,$1', 'jr $31',
                            'lui $1,0x%x' % C['his']['pk']]


pk('pk_10', 10)
pk('pk_1', 1)
pk('pk_m10', -10)
# v1 += v0 - 8 (v0 a random 0..15) on the ticks whose phase is 1
HELPERS['pk_rand'] = ph() + ['subu $1,$0,$1', 'addiu $2,$2,-8',
                             'and $2,$2,$1', 'jr $31', 'addu $3,$3,$2']


def dec_helper(n, R):
    # R = v1 decayed by (2^n-1)/2^n over two ticks (real_edits.py's)
    r = '$%d' % R
    return ['sra $24,$3,31', 'xor $25,$3,$24', 'subu $25,$25,$24',
            'addiu $1,$25,%d' % ((1 << n) - 1), 'sra $1,$1,%d' % n,
            'lui %s,0x%x' % (r, PH_HI), 'lw %s,%d(%s)' % (r, PH_LO, r), 'nop',
            'addu $1,$1,%s' % r, 'sra $1,$1,1',
            'subu $25,$25,$1', 'xor %s,$25,$24' % r, 'jr $31',
            'subu %s,%s,$24' % (r, r)]


HELPERS['dec16_a2'] = dec_helper(4, 6)


def mul_helper(r, k, sh):
    r = '$%d' % r
    return ['sra $1,%s,31' % r, 'xor %s,%s,$1' % (r, r),
            'subu %s,%s,$1' % (r, r), 'ori $24,$0,%d' % k,
            'mult %s,$24' % r, 'mflo %s' % r, 'nop', 'nop',
            'sra %s,%s,%d' % (r, r, sh), 'xor %s,%s,$1' % (r, r), 'jr $31',
            'subu %s,%s,$1' % (r, r)]


# x sqrt(1/2) = 181/256; 1 - sqrt(3/4) = 8781/65536
HELPERS['mul181_v0'] = mul_helper(2, 181, 8)
HELPERS['cam_k_v0'] = mul_helper(2, 8781, 16)


def gate(target):
    # on to target when the phase is 1, else back
    return ['raw'] + asm(ph()) + [0x10200003, 0,
                                  0x08000000 | ((target >> 2) & 0x03FFFFFF),
                                  0, 0x03E00008, 0]


# The replay's recording (0x8002679c): on the phase-1 ticks
HELPERS['rec_gate'] = gate(M(0x8002679C))

# rand: the BIOS's generator (A(2Fh)), its seed here, where rrr_fps.c
# can keep it
HELPERS['rand'] = ['lui $9,0x%x' % RS_HI, 'lw $2,%d($9)' % RS_LO,
                   'lui $3,0x41c6', 'ori $3,$3,0x4e6d', 'mult $2,$3',
                   'mflo $2', 'addiu $2,$2,12345', 'sw $2,%d($9)' % RS_LO,
                   'srl $2,$2,16', 'jr $31', 'andi $2,$2,0x7fff']
RAND = (0x80056FF0, 0x80057000, [
    ('j', 0x80056FF0, 'rand'),
    w(0x80056FF4, 0, 'jr $10'),
])

# The car's body (0x80014f6c, the race handler's call; RR30's)
PHYSICS = (0x80014F6C, 0x800159FC, [
    # the gearbox's lock after a change (0x801dc95c), 4 ticks: down on
    # phase-1 ticks
    ('ib', 0x80014FB4, PHASE_LOAD),
    w(0x80014FB4, 'subu $2,$2,$1', 'addiu $2,$2,-1'),
    # the automatic gearbox, a gear up over 6500 rpm or down under 3500 -
    # 200 x (6 - gear) once a tick: on phase-0 fields it sees 5000 rpm
    ('ib', 0x800150C0, PHASE_LOAD + asm(['subu $1,$0,$1', 'addiu $4,$4,-5000',
                                         'and $4,$4,$1', 'addiu $4,$4,5000'])),
    # +0x54's step, (v*k)>>17 and >>16 rounded toward 0: >>18 and >>17
    w(0x800153AC, 'lui $2,3', 'lui $2,1'),
    w(0x800153C0, 'sra $2,$4,18', 'sra $2,$4,17'),
    w(0x800153E0, 'lui $2,1', 'ori $2,$0,0xffff'),
    ('ib', 0x800153E4, asm(['ori $2,$2,0xffff'])),
    w(0x800153EC, 'sra $2,$4,17', 'sra $2,$4,16'),
    # yaw += 3 * yaw rate: half of it a tick, rounded toward 0
    ('ib', 0x80015438, asm(['srl $2,$3,31', 'addu $3,$3,$2', 'sra $3,$3,1'])),
    # position += velocity >> 8 rounded toward 0: the stock step halved
    # by the phase
    ('ib', 0x80015480, PHASE_HALF),
    ('ib', 0x800154A8, PHASE_HALF),
    # in the air: the ticks +1 a tick (counted on; read below), height +=
    # vertical speed / 8 -> / 16, gravity 12 -> 6
    w(0x80015554, 'addiu $4,$4,15', 'addiu $4,$4,7'),
    w(0x8001555C, 'sra $2,$4,4', 'sra $2,$4,3'),
    w(0x80015570, 'addiu $2,$2,6', 'addiu $2,$2,12'),
    # ticks in the air: the long jump's sound after 16 -> 31, the landing
    # effect after 21 -> 41
    w(0x800155A8, 'slti $2,$2,31', 'slti $2,$2,16'),
    w(0x800155F8, 'slti $3,$3,41', 'slti $3,$3,21'),
])

# The engine and the speed (0x80012618, the physics' call; the USA
# disc's)
SPEED = (0x80012618, 0x800133B8, [
    ('table', C['table'], 8),
    # the pedal's ramp, 25 a tick to 256: 12
    w(0x800126F0, 'addiu $2,$2,-12', 'addiu $2,$2,-25'),
    w(0x80012710, 'addiu $2,$3,12', 'addiu $2,$3,25'),
    # the engine's smoothing, 1/8 or 1/16 of the gap a tick rounded
    # toward 0: the stock step halved by the phase
    ('ib', 0x80012A5C, PHASE_HALF),
    # SMOOTH = (it + target) / 2 a tick
    ('jal', 0x80012B94, 'half_smooth'),
    w(0x80012B98, 0, 'addu $2,$2,$3'),
    w(0x80012B9C, 0, 'sra $2,$2,1'),
    # the slip 0x80194f98 += |a0| / 2, its decay 0x40000 -> 0x20000
    ('jal', 0x80012BD8, 'slip_step'),
    w(0x80012C08, 'lui $2,0xfffe', 'lui $2,0xfffc'),
    # the wheels' spin 0x801de2fc (the engine's rpm lifts by it), its
    # decay 0x10000 a tick: 0x8000
    w(0x80012C38, 'addiu $2,$0,-32768', 'lui $2,0xffff'),
    # the rpm's first loss (a2 at 0x80012cb0), the engine against the
    # wheels, outside a dead zone of -12500..100000: the dead zone halved,
    # the loss taken whole (speed_step), kept at A0TERM
    w(0x80012C6C, 'slti $2,$4,-6249', 'slti $2,$4,-12499'),
    w(0x80012C78, 'lui $2,0', 'lui $2,1'),
    w(0x80012C7C, 'ori $2,$2,0xc350', 'ori $2,$2,0x86a0'),
    ('ib', 0x80012CB0, asm(['lui $1,0x808d', 'sw $6,-8($1)'])),
    # the landing boost, 20 x 0x80194fd0 a tick: 10 x
    w(0x80013078, 'sll $3,$3,1', 'sll $3,$3,2'),
    # speed += (a1 - a2) / 2 a tick, rounded by the phase
    ('jal', 0x80013090, 'speed_step'),
    w(0x80013094, 'subu $2,$5,$6', 'addu $2,$2,$3'),
    # the engine's push, (speed x gear) >> 20 (sliding) or >> 17 (else):
    # the stock push halved by the phase
    ('ib', 0x8001311C, PHASE_HALF_V1),
    ('ib', 0x8001317C, PHASE_HALF),
    # the velocity (+0xa4) x 996/1000 (sliding) or x 941/1000 (else) a
    # tick, truncated: the stock tick's loss, taken from the velocity at
    # the tick's start (kept at VEL_OLD), half of it on the phase-0 field
    # and the rest (kept at VEL_REST) on the phase-1 one. A factor of a
    # field (sqrt(k), or (1 + k) / 2 with half the push) truncated twice
    # held the speed apart from stock's by up to 1.5%, as far as the
    # truncation's dead band is wide
    ('ib', 0x800130D4, asm(['lw $1,72($16)', 'lui $25,0x808d',
                            'sw $1,%d($25)' % (VEL_OLD - 0x808D0000)])),
    ('ib', 0x8001318C, asm(VEL_STEP)),
    # in the air the push x 143/160: 151/160
    ('rep', 0x800131A4, 4, asm(['sll $2,$3,7', 'sll $1,$3,4', 'addu $2,$2,$1',
                                 'sll $1,$3,3', 'addu $2,$2,$1', 'subu $2,$2,$3',
                                 'addiu $2,$2,40'])),
])

# The velocity (0x800159fc, the handlers' call): |velocity + push| as the
# square root of the vectors' sum >> 6, a quarter (16) added first
VEL = (0x800159FC, 0x80015BBC, [
    ('ib', 0x80015B78, asm(['addiu $2,$2,16'])),
])

H_GRIP = (0x80015BBC, 0x80015F14,
          fifth(0x80015BE8, 0x80015C04, 0x80015C08) + [
              # the ticks the slide's trigger is held (0x8007c498)
              ('jal', 0x80015ED8, 'p_add_8008'),
          ])

H_RECOVER = (0x800175D8, 0x800178B8,
             fifth(0x80017604, 0x80017620, 0x80017624) + [
                 ('jal', 0x80017810, 'p_add_8008'),
                 # 0x8007d040 and 0x801ddd90 x 2/3 a tick (x 2 x
                 # 0x55555556 >> 32): sqrt(2/3)
                 w(0x80017800, 'lui $5,0x6882', 'lui $5,0x5555'),
                 w(0x8001782C, 'lui $5,0x6882', 'lui $5,0x5555'),
                 w(0x80017838, 'ori $5,$5,0xf5c3', 'ori $5,$5,0x5556'),
             ])

H_SPIN = (0x800165E8, 0x8001685C,
          fifth(0x80016614, 0x80016630, 0x80016634) + [
              # the wheelspin's energy (0x80195030) less +0xce and
              # +0xcc + 8 a tick: half of each
              ('ib', 0x8001677C, asm(['sra $2,$2,1'])),
              ('ib', 0x8001678C, asm(['sra $1,$17,1'])),
              w(0x8001678C, 'subu $2,$2,$1', 'subu $2,$2,$17'),
          ])


def div_half(div_at, num, den):
    # x / D a tick taken off x: x / 2D a field, with D / 2 added to x so
    # two fields take what one tick took (truncation's half unit a field)
    return [('ib', div_at, asm(['sra $1,$%d,1' % den, 'addu $1,$%d,$1' % num,
                                'sll $%d,$%d,1' % (den, den)])),
            w(div_at, 'div $0,$1,$%d' % den, 'div $0,$%d,$%d' % (num, den))]


# The drift (0x8001685c, sliding), this game's own: 0x80194cf4 picks its
# entry (0) or the drift itself, whose energy is 0x801dc924
H_SLIDE = (0x8001685C, 0x800175D8,
           # the entry: the velocity +0xa4 and the rpm +0x88 less / (k +
           # 128 or 80) and / (k + 256 or 160) a tick
           div_half(0x8001696C, 5, 3) + div_half(0x800169B4, 5, 3) +
           div_half(0x800169E8, 4, 2) + [
               # the drift's score 0x801dc91c: +10, +1, -8 + a random 0..15
               # and +-10 a tick, on phase-1 ticks
               ('jal', 0x80016A84, 'pk_10'),
               ('jal', 0x80016B44, 'pk_1'),
               ('jal', 0x80016C40, 'pk_rand'),
               w(0x80016C44, 0, 'addu $3,$3,$2'),
               ('jal', 0x80016C98, 'pk_10'),
               ('jal', 0x80016CB8, 'pk_m10'),
               # heading += yaw rate 0x80195028 / 256 a tick: / 512 (the
               # yaw rate's push, the turn since the last tick x 16, is
               # half a field already: the turn is)
               w(0x80016C0C, 'addiu $2,$2,511', 'addiu $2,$2,255'),
               w(0x80016C14, 'sra $2,$2,9', 'sra $2,$2,8'),
           ] + fifth(0x80016DC4, 0x80016DDC, 0x80016DE0) + [
               # the drift (its yaw rate's push and heading as the entry's):
               # its energy less (2048 - |yaw rate|) x 125 / 8,
               # 100 x (400 - speed) under 400, 256, the angle's square >>
               # 16, (0x3600 - |yaw rate|) / 64, the speed under half of
               # +0xa0 / 8 and +0xce x 4 a tick: half of each
               w(0x80016F38, 'addiu $3,$3,511', 'addiu $3,$3,255'),
               w(0x80016F44, 'sra $3,$3,9', 'sra $3,$3,8'),
               w(0x80016FB0, 'sll $3,$3,1', 'sll $3,$3,2'),
               w(0x80017098, 'addiu $3,$3,511', 'addiu $3,$3,255'),
               w(0x800170A0, 'sra $3,$3,9', 'sra $3,$3,8'),
               w(0x800170BC, 'addiu $2,$2,-128', 'addiu $2,$2,-256'),
               w(0x800170F0, 'sra $2,$3,17', 'sra $2,$3,16'),
               w(0x80017118, 'sra $2,$4,7', 'sra $2,$4,6'),
               w(0x8001711C, 'addiu $4,$4,127', 'addiu $4,$4,63'),
               w(0x80017120, 'sra $2,$4,7', 'sra $2,$4,6'),
               w(0x80017164, 'addiu $2,$2,15', 'addiu $2,$2,7'),
               w(0x80017168, 'sra $2,$2,4', 'sra $2,$2,3'),
               w(0x80017190, 'sll $2,$2,1', 'sll $2,$2,2'),
               # out of energy: the yaw rate x 15/16 a tick
               ('jal', 0x800171B4, 'dec16_a2'),
               w(0x800171B8, 0, 'subu $6,$2,$3'),
               w(0x800171C4, 0, 'addiu $6,$6,15'),
               w(0x8001722C, 'addu $2,$6,$0', 'sra $2,$6,4'),
           ] + fifth(0x800173A4, 0x800173BC, 0x800173C0))

# The wheel's turn and the body's roll (0x80014b94; RR30's)
STEER = (0x80014B94, 0x80014F6C, [
    w(0x80014D28, 'slti $2,$3,-4480', 'slti $2,$3,-4095'),
    w(0x80014D74, 'slti $2,$3,4481', 'slti $2,$3,4096'),
    w(0x80014D38, 'addiu $2,$3,-640', 'addiu $2,$3,-1280'),
    w(0x80014D84, 'addiu $2,$3,640', 'addiu $2,$3,1280'),
    w(0x80014D4C, 'addiu $2,$2,-3', 'addiu $2,$2,-6'),
    w(0x80014D98, 'addiu $2,$2,3', 'addiu $2,$2,6'),
    ('jal', 0x80014DB4, 'mul181_v0'),
    w(0x80014DB8, 0, 'addu $2,$2,$3'),
    w(0x80014DBC, 0, 'sra $2,$2,1'),
    w(0x80014DD4, 'sll $2,$3,4', 'sll $2,$3,3'),
    w(0x80014DE4, 'addiu $2,$2,15', 'addiu $2,$2,7'),
    w(0x80014DE8, 'sra $2,$2,4', 'sra $2,$2,3'),
    w(0x80014ED0, 'addiu $2,$2,1', 'addiu $2,$2,3'),
    w(0x80014ED4, 'sra $2,$2,1', 'sra $2,$2,2'),
])

# The view (0x8002b3b4): the chase view's yaw 0x8007c824 1/4 of the way
# to the car's a tick, in both of its modes: 1 - sqrt(3/4)
CAMERA = (0x8002B3B4, 0x8002C290, [
    ('jal', 0x8002B9FC, 'cam_k_v0'),
    w(0x8002BA04, 0, 'addiu $2,$2,3'),
    w(0x8002BA10, 0, 'sra $2,$2,2'),
    ('jal', 0x8002BF04, 'cam_k_v0'),
    w(0x8002BF0C, 0, 'addiu $2,$2,3'),
    w(0x8002BF18, 0, 'sra $2,$2,2'),
])

# The body's dip (0x80017e68): +1 a tick to 16 (8), -2 to -16, x 3/4
PITCH = (0x80017E68, 0x80017FB4, [
    ('ib', 0x80017EB4, PHASE_LOAD),
    ('w', 0x80017EB4, ADDU_V0_AT, I('addiu $2,$2,1')),
    ('ib', 0x80017F08, PHASE_LOAD),
    ('w', 0x80017F08, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x80017F48, 'addiu $2,$2,-1', 'addiu $2,$2,-2'),
    ('rep', 0x80017F74, 6, asm(['sra $1,$3,31', 'xor $2,$3,$1', 'subu $2,$2,$1',
                                 'ori $24,$0,221', 'mult $2,$24', 'mflo $2',
                                 'nop', 'nop', 'sra $2,$2,8', 'xor $2,$2,$1',
                                 'subu $2,$2,$1'])),
])

# The rev counter's needle 0x8007c4c0, 1/4 of the way to the rpm a tick
GAUGES = (0x8001392C, 0x80013BB4, [
    ('jal', 0x80013964, 'cam_k_v0'),
    w(0x8001396C, 0, 'addiu $2,$2,3'),
    w(0x80013970, 0, 'sra $2,$2,2'),
])

RACE = (0x800232C4, 0x80024818, [
    ('jal', 0x800232F4, 'rf_tick'),
    # paused: the count held
    ('jal', 0x800238B8, 'p_sub_rf'),
    # the lap's time (0x8007c394) and a timer (0x80194f5c, down to 0)
    ('jal', 0x80023A78, 'p_add_8008'),
    ('jal', 0x80023A8C, 'p_sub_8019'),
    # the countdown's sounds, "== 120 .. 210", twice; the start's "== 300"
    ('jal', 0x80023BC0, 'rf_ev_s0'),
    w(0x80023BC4, 0, 'lhu $16,%d($16)' % RF_LO),
    ('jal', 0x80023CD4, 'rf_ev_s0'),
    w(0x80023CD8, 0, 'lhu $16,%d($16)' % RF_LO),
    ('jal', 0x80023C30, 'rf_ev_v1'),
    w(0x80023C34, 0, 'lhu $3,%d($3)' % RF_LO),
    # the time left (0x80194964), both places
    ('jal', 0x80023CA8, 'p_sub_8019'),
    ('jal', 0x80023E60, 'p_sub_8019'),
    # the lap's own time and the race's two
    ('jal', 0x80023EA8, 'lap_tick'),
    ('jal', 0x80023EF0, 'race_times'),
    # the count down 0x801dd398 after the race (twice)
    ('jal', 0x80023FD4, 'p_v0_v1_801e'),
    ('jal', 0x800240B4, 'p_v1_v0_801e'),
    # the replay's recording
    ('jal', 0x800245C8, 'rec_gate'),
    # the race's time on its other branch (0x801dc94c)
    ('jal', 0x80023E38, 'p_add_801e'),
    # the view's switch, held off 10 ticks after a press (0x80195aac)
    ('jal', 0x8002338C, 'p_v0_v1_8019'),
    ('jal', 0x80023588, 'p_v0_v1_8019'),
    # the ticks over a speed till a voice (0x801ddd28)
    ('jal', 0x800243AC, 'p_add_801e'),
    # 0x801ddd94 (the gauges' shake), -2 a tick to 0
    ('jal', 0x80023F68, 'ld_shake'),
    w(0x80023F6C, 0, 'lw $2,-8812($2)'),
    w(0x80023F78, 'subu $2,$2,$1', 'addiu $2,$2,-2'),
    # the count after the race, its step in a delay slot
    ('jal', 0x80023F84, 'ld_after'),
    w(0x80023F88, 0, 'lw $3,-11368($3)'),
    w(0x80023F94, 'subu $2,$3,$1', 'addiu $2,$3,-1'),
    ('jal', 0x8002415C, 'p_v1_v0_801e'),
    # 0x801dcaa4, from 165 down to 0
    ('jal', 0x800246A0, 'ld_flash'),
    w(0x800246A4, 0, 'lw $2,-13660($2)'),
    w(0x800246B0, 'subu $2,$2,$1', 'addiu $2,$2,-1'),
])

# The board held up at the start (0x8002fda0, the race handler's call):
# it slides in 12 a tick to 120, drops 10 to 60, and back: half a tick
BOARD = (0x8002FDA0, 0x80030E00, [
    w(0x80030208, 'addiu $2,$2,6', 'addiu $2,$2,12'),
    w(0x80030254, 'addiu $2,$2,5', 'addiu $2,$2,10'),
    w(0x8003029C, 'addiu $2,$2,-6', 'addiu $2,$2,-12'),
    w(0x800302E8, 'addiu $2,$2,-5', 'addiu $2,$2,-10'),
])

# The CPU cars (RR30's). Their speed (+0x8c, 48(s0)) steps toward a target
# (16(sp)) a tick, the target from the car ahead's speed among others: it
# steps on the phase-0 field only, whole, so each car sees the others'
# speeds as stock's (they move half of it a field, CPU_MOVE). A half step
# a field had them a half step apart, each target lower, 3% under stock
CPU_SPEED = (0x8001D2D4, 0x8001D974, [
    ('ib', 0x8001D8E4, PHASE_LOAD + asm(['addiu $1,$1,-1', 'and $3,$3,$1'])),
])

CPU_MOVE = (0x8001E710, 0x8001EC54, [
    # +0x104 / 3 a tick: / 6
    w(0x8001E73C, 'lui $2,0x2aaa', 'lui $2,0x5555'),
    w(0x8001E744, 'ori $2,$2,0xaaab', 'ori $2,$2,0x5556'),
    # along the heading: the stock step halved by the phase
    ('ib', 0x8001E794, PHASE_HALF),
    ('ib', 0x8001E7C8, PHASE_HALF),
    # across the road (x sin >> 11): >> 12, four places
    w(0x8001E84C, 'addiu $3,$3,4095', 'addiu $3,$3,2047'),
    w(0x8001E850, 'sra $3,$3,12', 'sra $3,$3,11'),
    w(0x8001E880, 'addiu $3,$3,4095', 'addiu $3,$3,2047'),
    w(0x8001E888, 'sra $3,$3,12', 'sra $3,$3,11'),
    w(0x8001E8C0, 'addiu $3,$3,4095', 'addiu $3,$3,2047'),
    w(0x8001E8C4, 'sra $3,$3,12', 'sra $3,$3,11'),
    w(0x8001E8F4, 'addiu $2,$2,4095', 'addiu $2,$2,2047'),
    w(0x8001E8FC, 'sra $2,$2,12', 'sra $2,$2,11'),
    # in the air: the ticks +1 on phase-1 ticks, the height + the fall's
    # speed / 16, the fall's speed +6 a tick
    ('ib', 0x8001E948, PHASE_LOAD),
    ('w', 0x8001E948, ADDU_V0_AT, I('addiu $2,$2,1')),
    w(0x8001E954, 'addiu $4,$4,15', 'addiu $4,$4,7'),
    w(0x8001E95C, 'sra $2,$4,4', 'sra $2,$4,3'),
    w(0x8001E970, 'addiu $2,$2,6', 'addiu $2,$2,12'),
    # the bounce after a landing: the angle it adds halved, its count down
    # on phase-1 ticks
    ('ib', 0x8001EA18, PHASE_HALF),
    ('ib', 0x8001EA28, PHASE_LOAD),
    ('w', 0x8001EA28, SUBU_V0_AT, I('addiu $2,$2,-1')),
    # the wheels' turn: half the speed a tick
    ('ib', 0x8001EACC, PHASE_HALF_V1),
])

# The CPU cars' tick (0x8001f8b8, the race handler's call): the cars out
# of sight ahead and behind speed up and move along their heading here,
# at their speed x cos, sin >> 16 a tick: the stock steps halved by the
# phase
CPU_RUN = (0x8001F8B8, 0x800206A0, [
    # their speed (+0x8c, -26(s1)) + their acceleration a tick while under
    # 0.8 of their top: on the phase-0 field, whole, as CPU_SPEED's
    ('ib', 0x800203F0, PHASE_LOAD + asm(['addiu $1,$1,-1', 'and $2,$2,$1'])),
    ('ib', 0x800204D4, PHASE_HALF_V1),
    ('ib', 0x8002050C, PHASE_HALF),
])

# What flies over the course:
# - the helicopter (0x80033c34; RR30's): along its path by s2 a tick (4 or
#   16): (s2 + phase) / 2; its place eases to the path's by 1/s3 a tick:
#   1/(2 s3 - 1)
FLY_HELI = (0x80033C34, 0x800343DC, [
    ('ib', 0x80033F58, asm(ph() + ['addu $18,$18,$1', 'sra $18,$18,1'])),
    ('ib', 0x80034178, asm(['addu $19,$19,$19', 'addiu $19,$19,-1'])),
])


# This game's two others (0x800346a8 and 0x80034fa0): their place and
# angles go from a segment's ends by their tick in it (lh +6 of the
# segment, its length): the lengths read twice as long (a sll after each
# read), so the tick, counted every field, goes over a segment as long as
# stock's; their place then + a vector / 4 a tick (rounded toward 0): the
# stock step halved by the phase (a vector / 8 held the slow one still)
FLY_B = (0x800346A8, 0x80034DB4, [
    ('ib', 0x80034A48, asm(['sll $3,$3,1'])),
    ('ib', 0x80034AC8, asm(['sll $4,$4,1'])),
    ('ib', 0x80034B4C, asm(['sll $2,$2,1'])),
    ('ib', 0x80034BC0, asm(['sll $2,$2,1'])),
    ('ib', 0x80034C8C, PHASE_HALF),
    ('ib', 0x80034CA8, PHASE_HALF),
    ('ib', 0x80034CC4, PHASE_HALF),
    # its count of ticks to 450 (or 150): on phase-1 ticks
    ('ib', 0x800349F4, PHASE_LOAD),
    w(0x800349F8, 'addu $2,$2,$1', 'addiu $2,$2,1'),
])

FLY_C = (0x80034FA0, 0x80035354, [
    ('ib', 0x80035000, asm(['sll $2,$2,1'])),
    ('ib', 0x8003513C, asm(['sll $4,$4,1'])),
    ('ib', 0x800351C0, asm(['sll $2,$2,1'])),
    ('ib', 0x80035234, asm(['sll $2,$2,1'])),
    ('ib', 0x80035300, PHASE_HALF),
    ('ib', 0x8003531C, PHASE_HALF),
    ('ib', 0x80035334, PHASE_HALF),
])



def moved(r):
    """A routine and its edits where they are in the version's code (M).
    A word replaced whose old word is not this disc's there: where it is
    taken out (a nop: a load of a word the version keeps elsewhere) the
    version's own; else the version's fix (C['fix'], by this disc's
    address: the edits that take the edit's place, at the version's
    addresses; or a function of this module's names that makes them)"""
    s, e, ed = r
    if not C.get('map'):
        return r
    fix = C.get('fix') or {}
    if callable(fix):
        fix = fix(globals())
    out = []
    for x in ed:
        if x[0] == 'table':
            out.append(x)
            continue
        if x[1] in fix:
            out += fix[x[1]]
            continue
        a = M(x[1])
        if x[0] == 'w':
            v = C['word'](a)
            if v != x[3]:
                if x[2] != 0:
                    raise ValueError('%08x: %08x where this disc has %08x'
                                     % (x[1], v, x[3]))
                x = ('w', x[1], 0, v)
        out.append((x[0], a) + tuple(x[2:]))
    return (M(s), M(e - 4) + 4, out)


ROUTINES = [moved(r) for r in (RAND, VEL, FLY_HELI, FLY_B, FLY_C, CPU_SPEED, CPU_MOVE, CPU_RUN,
            PITCH,
            H_GRIP, H_SLIDE, H_RECOVER, H_SPIN, SPEED, PHYSICS, RACE, STEER,
            CAMERA, GAUGES, BOARD)]
