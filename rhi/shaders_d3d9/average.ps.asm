; Supersampling: the picture in native pixels, each the average of all there
; is of it above 1x, as light - what is shown put through the display's
; curve, averaged, and put back. ACROSS averages a row's into a half float
; picture that is as high as before, which this without it averages a
; column's of into the frame: twice as many texels read as the scale is, not
; its square.
;   i0.x: the internal resolution
;   c1: from the middle of the texels to the first, x and y; to the next, x
;       and y
;   c2: one over the internal resolution; 1 / 255; of the curve near black,
;       1 / 12.92 or 12.92
;   c3: the curve: what is added, and times what, before the power (ACROSS)
;       or after it; the power; where what is near black ends, or -1
; ACROSS:
;   c0: the colour as it is shown: show.ps.asm
ps_3_0
dcl_texcoord0 v0.xy
def c4, 0, 0, 0, 1
dcl_2d s0
add r4.xy, v0, c1
mov r4.zw, c4.x
mov r5, c4.x
rep i0
texldl r0, r4, s0
.if ACROSS
mad r1.xyz, r0, c0.x, c0.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r2.xyz, r1, c0.z
frc r3.xyz, r2
sub r2.xyz, r2, r3
mad r1.xyz, r1, c0.w, r2
mul r1.xyz, r1, c2.y
mad r2.xyz, r1, c3.y, c3.x
pow r3.x, r2.x, c3.z
pow r3.y, r2.y, c3.z
pow r3.z, r2.z, c3.z
mul r0.xyz, r1, c2.z
sub r1.xyz, r1, c3.w
cmp r0.xyz, r1, r3, r0
.endif
add r5.xyz, r5, r0
add r4.xy, r4, c1.zwzw
endrep
mul r1.xyz, r5, c2.x
.if ACROSS
.else
pow r3.x, r1.x, c3.z
pow r3.y, r1.y, c3.z
pow r3.z, r1.z, c3.z
mad r3.xyz, r3, c3.y, c3.x
mul r0.xyz, r1, c2.z
sub r2.xyz, r1, c3.w
cmp r1.xyz, r2, r3, r0
.endif
mov r1.w, c4.w
mov oC0, r1
