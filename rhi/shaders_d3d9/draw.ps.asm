; A pixel a primitive draws: the interpolated colour cut to the five bits
; a channel VRAM keeps (a byte's top five), widened to eight as vram.ps.asm
; widens them, and the mask bit.
;   c0.w: the mask bit the GPU sets on what it draws
ps_3_0
dcl_color0 v0
def c1, 31.875, 0.015625, 0.25, 8
def c2, 0.00392156863, 0, 0, 0
mad r1.xyz, v0, c1.x, c1.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r2.xyz, r1, c1.z
frc r3.xyz, r2
sub r2.xyz, r2, r3
mad r1.xyz, r1, c1.w, r2
mul r1.xyz, r1, c2.x
mov r1.w, c0.w
mov oC0, r1
