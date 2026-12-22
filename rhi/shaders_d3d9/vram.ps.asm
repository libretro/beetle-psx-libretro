; A texel of the VRAM texture as the colour it is: the texture keeps a
; VRAM word as it lies (A1R5G5B5 names the PlayStation's red, the low five
; bits, blue), so red and blue change places. Five bits become eight by
; their top three being repeated below them, worked out here so that it
; does not depend on how a device widens five bits. Alpha is the mask bit.
ps_3_0
dcl_texcoord0 v0.xy
def c1, 31, 0.5, 0.25, 8
def c2, 0.00392156863, 0, 0, 0
dcl_2d s0
texld r0, v0, s0
mad r1.xyz, r0.zyxw, c1.x, c1.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r2.xyz, r1, c1.z
frc r3.xyz, r2
sub r2.xyz, r2, r3
mad r1.xyz, r1, c1.w, r2
mul r1.xyz, r1, c2.x
mov r1.w, r0.w
mov oC0, r1
