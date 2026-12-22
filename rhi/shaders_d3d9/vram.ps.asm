; A texel of the VRAM texture as the picture keeps it: the texture keeps a
; VRAM word as it lies (A1R5G5B5 names the PlayStation's red, the low five
; bits, blue), so red and blue change places, and a channel's five bits
; are the top of a byte, nothing below them. They are worked out here so
; that it does not depend on how a device widens five bits. Alpha is the
; mask bit, or c0.w where that is set on all that is written.
ps_3_0
dcl_texcoord0 v0.xy
def c1, 31, 0.5, 0.0313725490, 0
dcl_2d s0
texld r0, v0, s0
mad r1.xyz, r0.zyxw, c1.x, c1.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r1.xyz, r1, c1.z
max r1.w, r0.w, c0.w
mov oC0, r1
