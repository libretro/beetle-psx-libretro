; The picture as it is shown: it keeps a channel's five bits in the top of
; a byte, and below them what blending left there, which the GPU does not
; have. The five bits are widened to eight, their top three repeated below
; them; or not (Internal Color Depth, Native); or with 32 bpp all eight are
; what is shown.
;   c0: the levels a channel has, over one 255th of them; a little; how much
;       of a level is repeated below it; what a level is in 255ths
ps_3_0
dcl_texcoord0 v0.xy
def c2, 0.00392156863, 1, 0, 0
dcl_2d s0
texld r0, v0, s0
mad r1.xyz, r0, c0.x, c0.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r2.xyz, r1, c0.z
frc r3.xyz, r2
sub r2.xyz, r2, r3
mad r1.xyz, r1, c0.w, r2
mul r0.xyz, r1, c2.x
mov r0.w, c2.y
mov oC0, r0
