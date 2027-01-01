; Adaptive Smoothing. What is displayed is halved down to native size, and
; each size has in its alpha how flat the picture is there: 1 for one
; colour, 0 for an edge. Where it is flat, which is where two dimensional
; art is, a coarser size is shown, read between its texels; where it is not,
; the picture as it is.
; HALVE: the next size, a texel the average of four. FIRST is made from the
; picture itself, as it is shown.
;   c0: as show.ps.asm's (FIRST)
;   c1: from the middle of the four to theirs: -x, -y, x, y
; BLUR: the native size's alpha, weighted 1 2 1 each way, which is four
; reads in the corners between texels.
;   c1: half a texel: -x, -y, x, y
;   c2: the last of what there is, x and y
; neither: the frame. LEVELS2 to LEVELS4: how many times it was halved.
;   c0: as show.ps.asm's
;   c1: how many times it was halved; from what is displayed to where it is
;       in the picture: times; and added, x and y
;   c2: times, y
;   c3 on: the last of what there is of each size, x and y; c7 of the blurred
ps_3_0
dcl_texcoord0 v0.xy
def c8, 0.00392156863, 1, 0, 0.25
def c9, 1000, 1, 2, 3
dcl_2d s0
.if !HALVE
.if !BLUR
dcl_2d s1
dcl_2d s2
.if LEVELS2
dcl_2d s3
.endif
.if LEVELS3
dcl_2d s4
.endif
.if LEVELS4
dcl_2d s5
.endif
.endif
.endif

; \to becomes what \from, of the picture, is on the screen
.macro SHOWN to from
mad r8.xyz, \from, c0.x, c0.y
frc r9.xyz, r8
sub r8.xyz, r8, r9
mul r9.xyz, r8, c0.z
frc r10.xyz, r9
sub r9.xyz, r9, r10
mad r8.xyz, r8, c0.w, r9
mul \to.xyz, r8, c8.x
.endmacro

; \sum gets what \texel is from the average r4 added, squared
.macro ENERGY texel
sub r6.xyz, \texel, r4
dp3 r7.x, r6, r6
add r5.x, r5.x, r7.x
.endmacro

; r0 goes over to size \size, c\last its last, by how far past \from it is
.macro COARSER sampler last from
min r3.xy, v0, \last
mov r3.zw, c8.z
texldl r4, r3, \sampler
sub_sat r5.x, r2.x, \from
lrp r0.xyz, r5.x, r4, r0
.endmacro

.if HALVE
mov r7.zw, c8.z
add r7.xy, v0, c1
texldl r0, r7, s0
add r7.xy, v0, c1.xwzw
texldl r1, r7, s0
add r7.xy, v0, c1.zyzw
texldl r2, r7, s0
add r7.xy, v0, c1.zwzw
texldl r3, r7, s0
.if FIRST
.use SHOWN r0 r0
.use SHOWN r1 r1
.use SHOWN r2 r2
.use SHOWN r3 r3
mov r0.w, c8.y
mov r1.w, c8.y
mov r2.w, c8.y
mov r3.w, c8.y
.endif
add r4, r0, r1
add r4, r4, r2
add r4, r4, r3
mul r4, r4, c8.w
mov r5, c8.z
.use ENERGY r0
.use ENERGY r1
.use ENERGY r2
.use ENERGY r3
mad r5.x, r5.x, c9.x, c9.y
log r5.x, r5.x
sub_sat r5.x, c8.y, r5.x
mul r4.w, r4.w, r5.x
mov oC0, r4
.else
.if BLUR
mov r0.zw, c8.z
add r1, v0.xyxy, c1
min r1, r1, c2.xyxy
mov r0.xy, r1
texldl r2, r0, s0
mov r0.xy, r1.xwzw
texldl r3, r0, s0
add r2.w, r2.w, r3.w
mov r0.xy, r1.zyzw
texldl r3, r0, s0
add r2.w, r2.w, r3.w
mov r0.xy, r1.zwzw
texldl r3, r0, s0
add r2.w, r2.w, r3.w
mul r0, r2.w, c8.w
mov oC0, r0
.else
mul r0.x, v0.x, c1.y
mul r0.y, v0.y, c2.x
add r0.xy, r0, c1.zwzw
mov r0.zw, c8.z
texldl r0, r0, s0
.use SHOWN r0 r0
min r3.xy, v0, c7
mov r3.zw, c8.z
texldl r2, r3, s1
mul r2.x, r2.x, c1.x
.use COARSER s2 c3 c8.z
.if LEVELS2
.use COARSER s3 c4 c9.y
.endif
.if LEVELS3
.use COARSER s4 c5 c9.z
.endif
.if LEVELS4
.use COARSER s5 c6 c9.w
.endif
mov r0.w, c8.y
mov oC0, r0
.endif
.endif
