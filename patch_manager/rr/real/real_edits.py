"""Ridge Racer Turbo Mode Bonus Disc (SLUS-90049, RR30/RIDGE.EXE): the Real
FPS type's edits of the race's logic for a tick of half the length, in RR30's
units (see ../README.md, "Real").
Each routine: (start, end, [edits]). Edit kinds:
  ('w', addr, new_word, old_word)    the same word count, in place
  ('blk', addr, [words])             words in place from addr
  ('jal', addr, helper)              a call of a helper below in place
  ('ib', addr, [words])              words before addr (branches to addr
                                     land on them)
  ('rep', addr, count, [words])      count words from addr replaced by more
  ('table', addr, count)             a jump table into the routine
A routine with words added runs from patch memory (reloc.py); its callers
are pointed there. Comments say what each does, and where RR60 (the
disc's 60 Hz Ridge Racer) does the same."""

def sra(rd,rt,sa): return (rt<<16)|(rd<<11)|(sa<<6)|0x03
def srl(rd,rt,sa): return (rt<<16)|(rd<<11)|(sa<<6)|0x02
def addu(rd,rs,rt): return (rs<<21)|(rt<<16)|(rd<<11)|0x21
def lui(rt,imm): return (0x0f<<26)|(rt<<16)|imm
def ori(rt,rs,imm): return (0x0d<<26)|(rs<<21)|(rt<<16)|imm
V0,V1,A0,A1,A2,T0=2,3,4,5,6,8
from asm import asm

# the phase into at and the step in v1 or v0 halved by it (see below)
PHASE_HALF_V1=asm(['lui $1,0x808c','lw $1,0xffc($1)','nop','addu $3,$3,$1','sra $3,$3,1'])
PHASE_HALF_V0=asm(['lui $1,0x808c','lw $1,0xffc($1)','nop','addu $2,$2,$1','sra $2,$2,1'])
PHYSICS=(0x80022540,0x80022dc4,[
   # +0xac's step from the car's state, (v*k)>>17 rounded toward 0:
   # half a step a tick, >>18 (RR60 0x80024c24/0x80024c38)
   ('w',0x80022754,lui(V0,3),lui(V0,1)),
   ('w',0x80022768,sra(V1,V1,0x12),sra(V1,V1,0x11)),
   # the other branch, (v*k)>>16: >>17, its bias 0x1ffff (RR60 0x80024c54..64)
   ('w',0x80022784,lui(V0,1),ori(V0,0,0xffff)),
   ('ib',0x80022788,[ori(V0,V0,0xffff)]),
   ('w',0x80022790,sra(V1,V1,0x11),sra(V1,V1,0x10)),
   # yaw (+0x38 of the car, 12 bits) += 3 * yaw rate, capped: half of it a
   # tick, rounded toward 0 (RR60 0x80024cb4..c8)
   ('ib',0x800227dc,[srl(V0,V1,31),addu(V1,V1,V0),sra(V1,V1,1)]),
   # position += velocity (+0x60, +0x68) >> 8 rounded toward 0: the stock
   # step halved, down on even ticks and up on odd ones (a shift of 9
   # held a slow car still, as at the start, where >> 8 moves it)
   ('ib',0x80022824,PHASE_HALF_V1),
   ('ib',0x8002284c,PHASE_HALF_V1),
   # in the air: height += vertical speed / 8 -> / 16, gravity 12 -> 6
   # a tick (RR60 0x80024dc8/0x80024dd0/0x80024de4)
   ('w',0x800228e0,0x2463000f,0x24630007),
   ('w',0x800228e8,sra(V1,V1,4),sra(V1,V1,3)),
   ('w',0x800228fc,0x24420006,0x2442000c),
   # ticks in the air: a long jump's sound after 16 -> 31 (RR60 0x80024e1c),
   # its landing effect after 21 -> 41. The air time / 3 kept in gp+716
   # stays / 3: twice the ticks, so the landing boost it counts down lasts
   # as long, and the speed routine takes half of it a tick (below)
   ('w',0x80022934,0x2842001f,0x28420010),
   ('w',0x8002296c,0x28630029,0x28630015),
   # (a hit on the course's side, 0x80022d40: the push back (0x80030474),
   # +0xb0 x 0.8 and the velocity +0xa0 x 0.7, stay as they are: they
   # are an event, not a tick's decay, and a car grazing a wall hits it
   # as often a second either way. RR60 keeps them too)
])

SPEED=(0x8002046c,0x80020fac,[
   # (a jump table at 0x80018138 points into it: relocated with it)
   ('table',0x80018138,8),
   # (its two "time left < 30" stay: the time left keeps 30 Hz units)
   # the pedal's ramp, 25 a tick to 256: 12 (256 in the same time)
   ('w',0x8002054c,0x2442fff4,0x2442ffe7),
   ('w',0x80020568,0x2462000c,0x24620019),
   # the engine's smoothing of gp+724 toward gp+680, 1/8 or 1/16 of the
   # gap a tick, rounded toward 0: the stock step halved, down on even
   # ticks and up on odd ones (a step of 1/16 or 1/32 stopped short of the
   # stock one's end, 15 under it where the stock one stops 7 under)
   ('ib',0x8002088c,PHASE_HALF_V0),
   # the landing boost, 20 x gp+716 a tick: 10 x, with gp+716 twice as many
   # ticks (the speed's delta is halved below, so this is per stock tick)
   ('w',0x80020c84,0x00031840,0x00031880),
   # speed += (s2 - s0) / 2 a tick, rounded down on even ticks and up on
   # odd ones, so two ticks add what one did (RR60 halves it by its
   # doubled units). jal at the subu's place, the subu in its delay slot
   ('jal',0x80020c98,'speed_step'),
   ('w',0x80020c9c,0x02501023,0x00621021),
   # gp+700 (a slip the sound reads) += |a0| / 2, its decay 0x40000 -> 0x20000
   ('jal',0x80020984,'slip_step'),
   ('w',0x80020988,0x00000000,0xaf8302bc),
   ('w',0x800209a8,lui(V0,0xfffe),lui(V0,0xfffc)),
   # the engine's push, +0xa4 = (speed x gear) >> 20 (one transmission) or
   # >> 17 (the other), rounded toward 0: the velocity +0xa0 is the sum of
   # it and the old velocity (0x800298f4), so it is added a tick. Half a
   # tick: the stock push, halved down on even ticks and up on odd ones,
   # so two fields add it whole (a shift of one more lost the half that
   # the truncation drops, 3% off the top speed)
   ('ib',0x80020d24,PHASE_HALF_V1),
   ('ib',0x80020d74,PHASE_HALF_V1),
   # +0xa0's decay, x 996/1000 (one transmission) or x 94/100 (the other) a
   # tick: their square roots, 998/1000 and 97/100 (RR60 0x80022fc8 and
   # 0x80023020 do the same). ('rep', first, old count, new words)
   ('rep',0x80020d04,5,asm(['sll $2,$3,10','sll $1,$3,4','subu $2,$2,$1',
      'sll $1,$3,3','subu $2,$2,$1','sll $1,$3,1','subu $2,$2,$1','addiu $2,$2,250'])),
   ('rep',0x80020d54,5,asm(['sll $2,$3,6','sll $1,$3,5','addu $2,$2,$1',
      'addu $2,$2,$3','addiu $2,$2,25'])),
   # in the air +0xa4 x 143/160 a tick: 151/160 (RR60 keeps 143)
   ('rep',0x80020da0,4,asm(['sll $2,$3,7','sll $1,$3,4','addu $2,$2,$1',
      'sll $1,$3,3','addu $2,$2,$1','subu $2,$2,$3','addiu $2,$2,40'])),
   # gp+40 = (gp+40 + target) / 2 a tick: 1 - 1/sqrt(2) of the gap a tick
   ('jal',0x80020948,'half_smooth'),
   ('w',0x8002094c,0x00000000,0x00431021),
   ('w',0x80020950,0x00000000,0x00021043),
])

# Helpers in patch memory. Free in the routines that call them: at, t8, t9.
# The race tick (RACE_FRAME, u16 at 0x8006f5f4) gives the rounding parity.
REAL_PHASE=0x808c0ffc  # the last word of rr_fps.c's state (rr): the tick's phase, 1 on the tick the race's 30 Hz count moves
HELPERS={
 'speed_step':['lui $1,0x808c','lw $1,0xffc($1)','nop','andi $1,$1,1',
   'addu $2,$2,$1','sra $2,$2,1','jr $31','addu $2,$3,$2'],
 'slip_step':['lui $1,0x808c','lw $1,0xffc($1)','nop','andi $1,$1,1',
   'addu $2,$2,$1','sra $2,$2,1','addu $3,$3,$2','jr $31','sw $3,700($28)'],
 'half_smooth':['lw $25,40($28)','nop','subu $2,$2,$25','subu $2,$2,$25',
   'sll $24,$2,6','sll $1,$2,3','addu $24,$24,$1','sll $1,$2,1',
   'addu $24,$24,$1','addu $24,$24,$2','sra $1,$24,31','andi $1,$1,255',
   'addu $24,$24,$1','sra $24,$24,8','jr $31','addu $2,$25,$24'],
}

HELPERS.update({
 # the race handler's count: += the phase (toggled here, a tick), stored
 # here; v0 for its "== 3" is the count on the tick it moved, else 0xffff
 'rf_tick':['lui $1,0x808c','lw $25,0xffc($1)','nop','xori $25,$25,1',
   'sw $25,0xffc($1)','addu $2,$2,$25','lui $1,0x8007','sh $2,-2572($1)',
   'addiu $25,$25,-1','andi $25,$25,0xffff','jr $31','or $2,$2,$25'],
 # v0 -= phase / v0 += phase, at put back as the code left it (0x8007....)
 'p_sub':['lui $1,0x808c','lw $1,0xffc($1)','nop','subu $2,$2,$1','jr $31','lui $1,0x8007'],
 'p_add':['lui $1,0x808c','lw $1,0xffc($1)','nop','addu $2,$2,$1','jr $31','lui $1,0x8007'],
 # the count for an "== N" event: as it is on the tick it moved, else 0xffff
 'rf_ev_a0':['lui $1,0x808c','lw $1,0xffc($1)','lui $4,0x8007','lhu $4,-2572($4)',
   'addiu $1,$1,-1','andi $1,$1,0xffff','jr $31','or $4,$4,$1'],
 'rf_ev_v1':['lui $1,0x808c','lw $1,0xffc($1)','lui $3,0x8007','lhu $3,-2572($3)',
   'addiu $1,$1,-1','andi $1,$1,0xffff','jr $31','or $3,$3,$1'],
})

# The race handler (0x8001b9a0): its count (RACE_FRAME, the countdown's
# lights and sounds, when the race starts, ends) and the time left and
# the lap's time move on every other tick, so they keep the stock game's
# 30 Hz units, thresholds and the times shown; its "== N" events fire
# once
RACE=(0x8001b9a0,0x8001c2b0,[
   ('jal',0x8001b9d0,'rf_tick'),
   ('w',0x8001b9d8,0x00000000,0xa422f5f4),
   # paused: the count held (it -= what the entry added)
   ('jal',0x8001bba8,'p_sub'),
   # the lap's time
   ('jal',0x8001bd2c,'p_add'),
   # the countdown's sounds at 120/150/180/210 (0x8001b800)
   ('jal',0x8001be18,'rf_ev_a0'),
   ('w',0x8001be1c,0x00000000,0x9484f5f4),
   # "== 300"
   ('jal',0x8001be40,'rf_ev_v1'),
   ('w',0x8001be44,0x00000000,0x9463f5f4),
   # the time left, both places
   ('jal',0x8001bea0,'p_sub'),
   ('jal',0x8001c058,'p_sub'),
])

def dec_helper(n,R):
    # R = v1 decayed by (2^n-1)/2^n over two ticks: |v1| less half its stock
    # step ceil(|v1|/2^n) a tick, the half rounded by the phase, so the tail
    # (a step of 1) still takes a step every two ticks as the stock game's did
    r='$%d'%R
    return ['sra $24,$3,31','xor $25,$3,$24','subu $25,$25,$24',
      'addiu $1,$25,%d'%((1<<n)-1),'sra $1,$1,%d'%n,
      'lui %s,0x808c'%r,'lw %s,0xffc(%s)'%(r,r),'nop','addu $1,$1,%s'%r,'sra $1,$1,1',
      'subu $25,$25,$1','xor %s,$25,$24'%r,'jr $31','subu %s,%s,$24'%(r,r)]
HELPERS['dec32_v0']=dec_helper(5,2)
HELPERS['dec32_a0']=dec_helper(5,4)
HELPERS['dec16_v0']=dec_helper(4,2)
PHASE_HALF=asm(['lui $1,0x808c','lw $1,0xffc($1)','nop','addu $2,$2,$1','sra $2,$2,1'])

# "Move 1/5 of the gap a tick" (x 0x66666667 >> 33, toward 0): 1 - sqrt(0.8)
# of it a tick, x 0x360da3a4 >> 33
# rounded to the nearest, not toward 0: toward 0 the smaller step stops
# short of a gap under 10 (the stock step under 5), which held the
# heading back a field or two at the start of every turn. Rounded, it
# moves from a gap of 5 as the stock step does. round_at: the sra of the
# high word and the subu after it, with their registers
def fifth(lui_at, reg, round_at=None, rd=5, rs=3):
    e=[('w',lui_at,0x3c000000|(reg<<16)|0x360d,0x3c000000|(reg<<16)|0x6666),
       ('w',lui_at+4,0x34000000|(reg<<21)|(reg<<16)|0xa3a4,0x34000000|(reg<<21)|(reg<<16)|0x6667)]
    if round_at:
        sra_at, subu_at = round_at
        e+=[('w',sra_at,0x24000000|(rs<<21)|(rd<<16)|1,sra(rd,rs,1)),
            ('w',subu_at,sra(rd,rd,1),(rd<<21)|(2<<16)|(rd<<11)|0x23)]
    return e

# The drive-model handlers the speed routine calls by the car's state
# (+0xb4): 0 grip, 1 sliding, 2 recovering, 3 wheelspin at the start
H_GRIP=(0x80029aa8,0x80029de4,fifth(0x80029ad8,3,(0x80029af0,0x80029af8))+[
   # the ticks the slide's trigger has been held: every other tick
   ('jal',0x80029dac,'p_add'),
])
H_SLIDE=(0x8002a2a0,0x8002a9b0,[
   # the slide's energy (0x8006f6e4) drained by half of each stock step:
   ('w',0x8002a3bc,0x246301ff,0x246300ff),
   ('w',0x8002a3c8,sra(V1,V1,9),sra(V1,V1,8)),
   ('w',0x8002a408,0x00031840,0x00031880),
   # the yaw rate gp+824's push from the steering, half a tick
   ('w',0x8002a490,0x001010c0,0x00101100),
   # its decay x 31/32 (dec32), and the turn toward the course it gets
   # added: half a tick, rounded by the phase
   ('jal',0x8002a4d8,'dec32_v0'),
   ('w',0x8002a4dc,0,0x00431023),
   ('w',0x8002a4e0,0,0x04410002),
   ('w',0x8002a4e8,0,0x2442001f),
   ('w',0x8002a4f4,0,0x00021143),
   ('ib',0x8002a508,PHASE_HALF),
   ('w',0x8002a520,sra(V0,V0,2),sra(V0,V0,1)),
   # heading += yaw rate / 256 a tick: / 512
   ('w',0x8002a56c,0x246301ff,0x246300ff),
   ('w',0x8002a574,sra(V1,V1,9),sra(V1,V1,8)),
   # the energy: -64 a tick, the angle's square >> 16, the gap / 64, the
   # speed under half of +0x9c / 8, +0xca x 4: each half
   ('w',0x8002a590,0x2442ffe0,0x2442ffc0),
   ('w',0x8002a5cc,sra(V0,A0,0x11),sra(V0,A0,0x10)),
   ('w',0x8002a5e0,sra(V0,A1,7),sra(V0,A1,6)),
   ('w',0x8002a5e4,0x24a5007f,0x24a5003f),
   ('w',0x8002a5e8,sra(V0,A1,7),sra(V0,A1,6)),
   ('w',0x8002a620,0x2442000f,0x24420007),
   ('w',0x8002a624,sra(V0,V0,4),sra(V0,V0,3)),
   ('w',0x8002a640,0x00021040,0x00021080),
   # out of energy: the yaw rate x 15/16 a tick (dec16)
   ('jal',0x8002a660,'dec16_v0'),
   ('w',0x8002a664,0,0x00431023),
   ('w',0x8002a668,0,0x04410002),
   ('w',0x8002a670,0,0x2442000f),
   ('w',0x8002a674,0,0x00021103),
])
# the slide angle +0xa8 toward its target, 1/5 a tick (0x8002a18c)
H_SLIDE_ANGLE=(0x8002a18c,0x8002a2a0,fifth(0x8002a25c,3,(0x8002a274,0x8002a278),4,6))
H_RECOVER=(0x8002a9b0,0x8002ac68,fifth(0x8002a9dc,3,(0x8002a9f4,0x8002a9fc))+[
   ('jal',0x8002abd4,'p_add'),
   # gp+820 and gp+832 x 31/32 a tick (dec32): it ends when both are 0
   ('jal',0x8002abf8,'dec32_a0'),
   ('w',0x8002abfc,0,0x00431023),
   ('w',0x8002ac00,0,0x04410002),
   ('w',0x8002ac08,0,0x2442001f),
   ('w',0x8002ac10,0,0x00022143),
   ('jal',0x8002ac18,'dec32_v0'),
   ('w',0x8002ac1c,0,0x00431023),
   ('w',0x8002ac20,0,0x04410002),
   ('w',0x8002ac28,0,0x2442001f),
   ('w',0x8002ac2c,0,0x00021143),
])
H_SPIN=(0x8002ac68,0x8002aed0,fifth(0x8002ac94,3,(0x8002acac,0x8002acb4))+[
   # the wheelspin's energy (0x8006f6dc) less +0xca and +0xc8 + 8 a tick:
   # half of each
   ('ib',0x8002adfc,[sra(V0,V0,1)]),
   ('ib',0x8002ae0c,[sra(1,16,1)]),
   ('w',0x8002ae0c,0x00411023,0x00501023),
])

# The CPU cars (0x800283e8, all twelve, their contact with the player
# included) update on the phase-1 ticks only: stock behaviour at 30 Hz,
# drawn where they last are (council 2-1, 2026-12-14: port them later)
def gate(target):
    # on to target when the phase is 1, else back
    return ['raw',0x3c01808c,0x8c210ffc,0x00000000,0x10200003,
      0x00000000,0x08000000|((target>>2)&0x03ffffff),0x00000000,0x03e00008,0x00000000]
HELPERS['cpu_gate']=gate(0x800283e8)
# The replay's recording (0x8002d880): the player's and the leader's place
# and angles each tick into 1800 entries (0x8002d680), which the replay
# plays back an entry a tick: recorded on the phase-1 ticks, it holds the
# stock game's minute and plays at its speed
HELPERS['rec_gate']=gate(0x8002d880)
# (the CPU cars ran on the phase-1 ticks only (cpu_gate) until their
# logic was ported: they tick every field now)
RACE[2].extend([('jal',0x8001c5f0,'rec_gate')])
HELPERS.update({
 'p_sub_v1':['lui $1,0x808c','lw $1,0xffc($1)','nop','subu $3,$3,$1','jr $31','lui $1,0x8007'],
 'p_add_v1':['lui $1,0x808c','lw $1,0xffc($1)','nop','addu $3,$3,$1','jr $31','lui $1,0x8007'],
 # 0x8006f5ce + 1 - phase into v1: the handler's "v0 = v1 - 1" stores it
 # less the phase
 'ld_f5ce':['lui $3,0x8007','lhu $3,-2610($3)','lui $1,0x808c','lw $1,0xffc($1)',
   'addiu $3,$3,1','jr $31','subu $3,$3,$1'],
 # a0 = the lap's ticks (+0xdc[lap]) + phase
 'lap_tick':['lw $4,220($16)','lui $1,0x808c','lw $1,0xffc($1)','nop','jr $31','addu $4,$4,$1'],
})
RACE[2].extend([
   # a timer (0x8006f5ce) counted down while not 0
   ('jal',0x8001bd40,'ld_f5ce'),
   ('w',0x8001bd44,0,0x9463f5ce),
   # the lap's own time (+0xdc[lap]) and the race's (0x8006f5c4)
   ('jal',0x8001c074,'lap_tick'),
   ('w',0x8001c07c,0,0x24840001),
   ('jal',0x8001c094,'p_add_v1'),
   # the count down 0x8006f63c after the race (twice)
   ('jal',0x8001c124,'p_sub'),
   ('jal',0x8001c1b0,'p_sub_v1'),
])

def mul_helper(r, k, sh):
    # register r = r x k >> sh, rounded toward 0 (t8 and at used)
    r='$%d'%r
    return ['sra $1,%s,31'%r,'xor %s,%s,$1'%(r,r),'subu %s,%s,$1'%(r,r),
      'ori $24,$0,%d'%k,'mult %s,$24'%r,'mflo %s'%r,'nop','nop',
      'sra %s,%s,%d'%(r,r,sh),'xor %s,%s,$1'%(r,r),'jr $31','subu %s,%s,$1'%(r,r)]
# x sqrt(1/2) = 181/256
HELPERS['mul181_v0']=mul_helper(2,181,8)
# 1 - sqrt(3/4) = 8781/65536
HELPERS['cam_k_v1']=mul_helper(3,8781,16)

# The wheel's turn and the body's roll the view leans with (0x800221f0,
# the physics routine's call; the physics steers by it too): +0x74 moves
# 1280 a tick while steering,
# halves a tick when let go (quarters in the air); gp+692 (the roll)
# +-6 a tick, x 7/8 a tick. Half the steps, the square roots of the
# factors (181/256 for 1/2, 15/16 for 7/8, 1/2 for 1/4)
STEER=(0x800221f0,0x80022540,[
   # (it steps while under 4096: by 640 it stops at 4480, by 1280 at
   # 5120. It steps while under 4481 now, to stop at 5120 as before)
   ('w',0x80022338,0x2862ee80,0x2862f001),
   ('w',0x8002237c,0x28621181,0x28621000),
   ('w',0x80022348,0x2462fd80,0x2462fb00),
   ('w',0x8002238c,0x24620280,0x24620500),
   ('w',0x80022358,0x2442fffd,0x2442fffa),
   ('w',0x8002239c,0x24420003,0x24420006),
   ('jal',0x800223b4,'mul181_v0'),
   ('w',0x800223b8,0,0x00431021),
   ('w',0x800223bc,0,0x00021043),
   ('w',0x800223d0,0x00031100,0x000310c0),
   ('w',0x800223e0,0x2442000f,0x24420007),
   ('w',0x800223e4,0x00021103,0x000210c3),
   ('w',0x800224bc,0x24420001,0x24420003),
   ('w',0x800224c0,0x00021043,0x00021083),
])

# The chase view (0x8002e21c, mode 3): its yaw gp+888 moves 1/4 of the
# way to the car's a tick: 1 - sqrt(3/4) of it
CAMERA=(0x8002e21c,0x8002e8d0,[
   ('jal',0x8002e514,'cam_k_v1'),
   ('w',0x8002e51c,0,0x24630003),
   ('w',0x8002e524,0,0x00031883),
])

PHASE_LOAD=asm(['lui $1,0x808c','lw $1,0xffc($1)','nop'])

# The body on the road (0x80030a74, the physics routine's call): the
# physics rebuilds the body's place and angles from the road each tick,
# and this adds offsets to them: the wheels' gaps x 4 to the pitch +0x28
# and the roll +0x20 (0x8006f6c4), 0.3 of them and |sin(roll)| / 64 to the
# height. Offsets, not steps: they stay. Only +0xac's share of the push is
# a step a tick, and it is half already, as the push is
GROUND=(0x80030a74,0x80030bc8,[])

# The body's dip (0x8003092c, a leaf: the physics routine's call): an
# offset 0x8006f6cc added to the roll +0x20 (rebuilt from the road each
# tick, so it is added whole), which ramps +1 a tick to 16 (8) at the end
# of the time or under the throttle, -2 a tick to -16, and x 3/4 a tick
# otherwise: the ramp on phase-1 ticks, -1, x 221/256 (the square root)
PITCH=(0x8003092c,0x80030a74,[
   ('ib',0x80030978,PHASE_LOAD),
   ('w',0x80030978,0x00411021,0x24420001),
   ('ib',0x800309cc,PHASE_LOAD),
   ('w',0x800309cc,0x00411021,0x24420001),
   ('w',0x80030a0c,0x2442ffff,0x2442fffe),
   ('rep',0x80030a38,6,asm(['sra $1,$3,31','xor $2,$3,$1','subu $2,$2,$1',
      'ori $24,$0,221','mult $2,$24','mflo $2','nop','nop','sra $2,$2,8',
      'xor $2,$2,$1','subu $2,$2,$1'])),
])

# The rev counter's needle gp+736 (0x80021478, the gauges): 1/4 of the
# way to the rpm a tick, now 1 - sqrt(3/4)
HELPERS['cam_k_v0']=mul_helper(2,8781,16)
GAUGES=(0x80021478,0x800215cc,[
   ('jal',0x800214a8,'cam_k_v0'),
   ('w',0x800214b0,0,0x24420003),
   ('w',0x800214b4,0,0x00021083),
])

PHASE_HALF_V1=PHASE_LOAD+asm(['addu $3,$3,$1','sra $3,$3,1'])

# The CPU cars (0x800b9918, twelve of 0x114 bytes; the routines below
# take the car's +0x58 as s0, so s0+0x30 is the car's +0x88)
# Their speed (0x800263d0): the target and the step it moves by a tick
# are picked from the car's tables; the step is added a tick: half of it,
# rounded by the phase
CPU_SPEED=(0x800263d0,0x80026998,[
   ('ib',0x80026904,PHASE_HALF_V1),
])

# Their move (0x80027498): the speed's step at the start (+0x100 / 3 a
# tick: / 6), the move along their heading (speed x cos, sin >> 16 a
# tick: >> 17), the move across the road (x sin >> 11: >> 12, four
# places), in the air (+0xec, the fall's speed, +10 a tick: +5; the
# height + it / 8: / 16; the ticks in the air +1 on phase-1 ticks), the
# bounce after a landing (its count down on phase-1 ticks, the angle it
# adds a tick halved) and the wheels' turn (+ the speed a tick: half)
CPU_MOVE=(0x80027498,0x80027900,[
   ('w',0x800274c4,0x3c022aaa,0x3c025555),
   ('w',0x800274cc,0x3442aaab,0x34425556),
   # (the move along the heading: the stock step halved by the phase)
   ('ib',0x8002751c,PHASE_LOAD+asm(['addu $2,$2,$1','sra $2,$2,1'])),
   ('ib',0x80027548,PHASE_LOAD+asm(['addu $2,$2,$1','sra $2,$2,1'])),
   ('w',0x800275d4,0x24630fff,0x246307ff),
   ('w',0x800275d8,sra(V1,V1,0xc),sra(V1,V1,0xb)),
   ('w',0x80027608,0x24630fff,0x246307ff),
   ('w',0x80027610,sra(V1,V1,0xc),sra(V1,V1,0xb)),
   ('w',0x80027648,0x24630fff,0x246307ff),
   ('w',0x8002764c,sra(V1,V1,0xc),sra(V1,V1,0xb)),
   ('w',0x8002767c,0x24630fff,0x246307ff),
   ('w',0x80027684,sra(V1,V1,0xc),sra(V1,V1,0xb)),
   ('ib',0x800276d0,PHASE_LOAD),
   ('w',0x800276d0,0x00411021,0x24420001),
   ('w',0x800276dc,0x2463000f,0x24630007),
   ('w',0x800276e4,sra(V1,V1,4),sra(V1,V1,3)),
   ('w',0x800276f8,0x24420005,0x2442000a),
   ('ib',0x800277a4,PHASE_LOAD+asm(['addu $2,$2,$1','sra $2,$2,1'])),
   ('ib',0x800277b4,PHASE_LOAD),
   ('w',0x800277b4,0x00411023,0x2442ffff),
   ('ib',0x80027858,PHASE_HALF_V1),
])

# What flies over the course. It ran on phase-1 ticks only at first; it
# ticks every field now:
# - the helicopter (0x80034554, at 0x801dc280): it moves along its path
#   by s2 a tick (1, 2, 4 or 16 by its distance): (s2 + phase) / 2 now;
#   its place eases toward the path's by 1/s3 a tick (s3 12, or 4 near
#   the path's ends): 1/(2 s3 - 1) now, the square root's step; its
#   angles turn by the path's rates x s2
FLY_HELI=(0x80034554,0x80034ba8,[
   ('ib',0x800347ac,PHASE_LOAD+asm(['addu $18,$18,$1','sra $18,$18,1'])),
   ('ib',0x800349cc,asm(['addu $19,$19,$19','addiu $19,$19,-1'])),
])
# - the airliner (0x80034dc8, at 0x801dc118): its count of ticks to 1800
#   on phase-1 ticks, its place + its velocity x 200 >> 16 a tick (>> 17)
FLY_PLANE=(0x80034dc8,0x80035104,[
   ('ib',0x80034f74,PHASE_LOAD),
   ('w',0x80034f78,0x00411021,0x24420001),
   ('w',0x80034fc0,sra(V1,A0,0x11),sra(V1,A0,0x10)),
   ('w',0x80034fec,sra(V1,5,0x11),sra(V1,5,0x10)),
   ('w',0x80035008,sra(V0,A0,0x11),sra(V0,A0,0x10)),
])
# - the eight others (0x80035358, 0x34 bytes from 0x801dc300): their
#   count of ticks gp+948 and each one's on phase-1 ticks, a new one tried
#   for (a random number) on phase-0 ticks only, so as often a second; the
#   step along their path halved, rounded by the phase; their place eases
#   to the path's by 1/16 a tick: 1/32
# Their step along their path (v0, the path's step for the segment p
# is in; p in v1): as the stock tick's, over its two fields. Phase 0 adds
# half of it and keeps the rest + 1 for phase 1 (a word a bird, s3, at
# 0x808c0fd8, past rr_fps.c's state), adding none if half would take the
# bird past its path's end (-12(s0)), which only a phase-1 field ends;
# phase 1 adds the rest (none after a phase 0 that started the bird), so
# a bird that crosses into another segment halfway keeps the step it
# started the tick with, as stock
BIRD_STEP=[
   'lui $25,0x808c','lw $24,0xffc($25)','sll $1,$19,2','addu $25,$25,$1',
   'bnez $24,1f','sra $24,$2,1',
   'addu $1,$3,$24','sra $1,$1,12','sw $2,0xfd8($25)','lw $2,-12($16)','nop',
   'slt $1,$1,$2','bnez $1,3f','nop','move $24,$0',
   '3: lw $2,0xfd8($25)','nop','subu $2,$2,$24','addiu $2,$2,1',
   'sw $2,0xfd8($25)','b 2f','move $2,$24',
   '1: lw $1,0xfd8($25)','nop','beqz $1,2f','move $2,$0',
   'sw $0,0xfd8($25)','addiu $2,$1,-1',
   '2: nop',
]
FLY_BIRDS=(0x80035358,0x80035688,[
   ('ib',0x80035390,PHASE_LOAD),
   ('w',0x80035390,0x00411021,0x24420001),
   ('w',0x80035484,0x2442001f,0x2442000f),
   ('w',0x80035488,sra(V0,V0,5),sra(V0,V0,4)),
   ('w',0x800354ac,0x2442001f,0x2442000f),
   ('w',0x800354b0,sra(V0,V0,5),sra(V0,V0,4)),
   ('ib',0x800354dc,PHASE_LOAD),
   ('w',0x800354dc,0x00411021,0x24420001),
   ('ib',0x800354fc,asm(BIRD_STEP)),
   ('ib',0x80035538,PHASE_LOAD+asm(['or $2,$2,$1'])),
])

# The automatic gearbox (the physics routine): a gear up over 6400 rpm, down
# under 3500 - 200 x (6 - gear), once a tick. A field ticking it moves the
# gear again before the rpm has fallen from the last change (1 to 3 at the
# start), so on phase-0 fields it sees 5000 rpm, which changes nothing
PHYSICS[2].append(('ib', 0x80022644, PHASE_LOAD + asm(['subu $1,$0,$1',
   'addiu $4,$4,-5000', 'and $4,$4,$1', 'addiu $4,$4,5000'])))

# The rpm's first loss (s0 at 0x80020a68): the engine against the wheels,
# from the change of rpm x gear since the last tick (a0), outside a dead
# zone of -12500..100000 (one transmission). A change since the last
# field is half a tick's, so the dead zone is halved, and the loss is
# taken whole, not halved with the rest of the step: else a gear change
# (all of its change in one field) brought the rpm down half as far, and
# the car ran on at the higher rpm, faster. Kept for speed_step at
# 0x808cfff8
SPEED[2].extend([
   ('w',0x800209e4,0x2882e797,0x2882cf2d),
   ('w',0x80020a00,lui(V0,0),lui(V0,1)),
   ('w',0x80020a04,ori(V0,V0,0xc350),ori(V0,V0,0x86a0)),
   ('ib',0x80020a68,asm(['lui $1,0x808d','sw $16,-8($1)'])),
])
HELPERS['speed_step']=['lui $1,0x808d','lw $1,-8($1)','nop','subu $2,$2,$1']+HELPERS['speed_step']

# The velocity (0x800298f4, the handlers' call): |velocity + push| as the
# square root of the vectors' sum, >> 6, truncated: stock loses half a unit
# a tick to that on average, two fields a whole one, which held a car in
# the wheelspin back. It adds a quarter (16 >> 6) first
VEL=(0x800298f4,0x80029aa8,[
   ('ib',0x80029a64,asm(['addiu $2,$2,16'])),
])
ROUTINES=[VEL,FLY_HELI,FLY_PLANE,FLY_BIRDS,CPU_SPEED,CPU_MOVE,GROUND,PITCH,H_GRIP,
   H_SLIDE_ANGLE,H_SLIDE,H_RECOVER,H_SPIN,SPEED,PHYSICS,RACE,STEER,CAMERA,GAUGES]
