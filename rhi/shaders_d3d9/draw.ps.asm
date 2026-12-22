; A pixel a primitive draws.
;   v0:   the colour; alpha 1 when the pixel is dithered
;   c0.x: one over the size of a dither pattern's cell, in pixels
;   c0.y: what is blended is this much and once less, its five bits cut
;         again: 0, or -0.75 for a quarter
;   c0.z: 1 draws only the texels that are blended, those with the mask
;         bit, -1 only the others, 0 all
;   c0.w: the mask bit the GPU sets on what it draws
;   c7.x: what the five bits are multiplied by for the picture, which keeps
;         them in the top of a byte: 8 / 255, or half of it
; Textured, by TEXTURED and one of BPP4, BPP8 or neither (15 bits):
;   v1:    the texture coordinates over the depth, and one over the depth,
;          which are what is even across the screen; without PGXP the depth
;          is 1
;   v2:    the least and the greatest of the coordinates
;   v3:    the page's place in VRAM, and the CLUT's
;   v4:    the texture window's size and its place in the page
;   s0:    the VRAM texture (A1R5G5B5 as the word lies; point, wrap)
; Everything is a whole number, or one in 256ths at most, below 2^16,
; which a float holds exactly; a quarter is added before a frc or a floor
; so that what the interpolation is off by does not matter.
ps_3_0
dcl_color0 v0
.if TEXTURED
dcl_texcoord0 v1.xyz
dcl_texcoord1 v2
dcl_texcoord2 v3
dcl_texcoord3 v4
.endif
dcl vPos.xy
def c1, 255, 0.5, 0.25, 31
def c2, 0, 8, 0.125, 0.015625
def c3, 2, 4, -4, 1
def c6, 32, 128, 0, 0.75
.if TEXTURED
def c4, 0.0009765625, 0.001953125, 0.0625, 16
def c5, 31, 31, 31, 1
.endif
.if TEXTURED
dcl_2d s0
.endif
; r7: the colour, eight bits a channel
mad r7.xyz, v0, c1.x, c1.y
frc r1.xyz, r7
sub r7.xyz, r7, r1
.if TEXTURED
; r0.xy: the texel, within the primitive's own and then the window
rcp r0.z, v1.z
mad r0.xy, v1, r0.z, c1.y
frc r1.xy, r0
sub r0.xy, r0, r1
max r0.xy, r0, v2
min r0.xy, r0, v2.zwzw
add r0.xy, r0, c1.z
rcp r1.x, v4.x
rcp r1.y, v4.y
mul r0.xy, r0, r1
frc r0.xy, r0
mad r0.xy, r0, v4, v4.zwzw
; r1: where its word is sampled; r2.w: which part of the word it is
.if BPP4
mul r0.x, r0.x, c1.z
.endif
.if BPP8
mul r0.x, r0.x, c1.y
.endif
frc r2.w, r0.x
add r1.xy, r0, v3
mul r1.x, r1.x, c4.x
mul r1.y, r1.y, c4.y
mov r1.zw, c6.z
texldl r3, r1, s0
.if BPP4
; r3: the word's fields, whole: x the high five bits, y the middle, z the
; low, w the top bit
mad r3, r3, c5, c1.y
frc r4, r3
sub r3, r3, r4
; r4: its four nibbles, the lowest first
mul r5.x, r3.z, c4.z
frc r5.y, r5.x
sub r5.x, r5.x, r5.y
mul r4.x, r5.y, c4.w
mul r5.z, r3.y, c2.z
frc r5.w, r5.z
sub r5.z, r5.z, r5.w
mad r4.y, r5.w, c4.w, r5.x
mul r5.x, r3.x, c1.z
frc r5.y, r5.x
sub r5.x, r5.x, r5.y
mad r4.z, r5.y, c4.w, r5.z
mad r4.w, r3.w, c2.y, r5.x
; r5.x: the texel's
sub r6.x, r2.w, c1.z
cmp r5.x, r6.x, r4.y, r4.x
sub r6.x, r2.w, c1.y
cmp r5.x, r6.x, r4.z, r5.x
sub r6.x, r2.w, c6.w
cmp r5.x, r6.x, r4.w, r5.x
.endif
.if BPP8
mad r3, r3, c5, c1.y
frc r4, r3
sub r3, r3, r4
; r4.xy: the word's two bytes, the low one first
mul r5.x, r3.y, c2.z
frc r5.y, r5.x
sub r5.x, r5.x, r5.y
mul r5.y, r5.y, c2.y
mad r4.x, r5.y, c6.x, r3.z
mad r4.y, r3.x, c3.y, r5.x
mad r4.y, r3.w, c6.y, r4.y
sub r6.x, r2.w, c1.y
cmp r5.x, r6.x, r4.y, r4.x
.endif
.if CLUT
; r3: the CLUT's word for it
add r1.x, r5.x, v3.z
add r1.x, r1.x, c1.y
mul r1.x, r1.x, c4.x
add r1.y, v3.w, c1.y
mul r1.y, r1.y, c4.y
mov r1.zw, c6.z
texldl r3, r1, s0
.endif
mad r3, r3, c5, c1.y
frc r4, r3
sub r3, r3, r4
; a word of nought is not drawn
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
; nor one that is not this pass's
sub r4.y, r3.w, c1.y
mul r4.y, r4.y, c0.z
min r4, r4.x, r4.y
texkill r4
; a texel's channel times the colour's over 16, whole
mul r7.xyz, r7, r3.zyxw
mad r7.xyz, r7, c4.z, c2.w
frc r1.xyz, r7
sub r7.xyz, r7, r1
.endif
; r0.x: the dither pattern's -4 to 3. Its rows are 0 4 1 5, 6 2 7 3,
; 1 5 0 4, 7 3 6 2 less 4: 4 (x0 ^ y0) + 2 y0 + (x1 ^ y1), of the low two
; bits of x and y
mul r0.xy, vPos, c0.x
frc r1.xy, r0
sub r0.xy, r0, r1
mul r0.zw, r0.xyxy, c1.z
frc r0.zw, r0
sub r1.zw, r0, c1.y
cmp r1.zw, r1, c3.w, c6.z
mul r0.xy, r0, c1.y
frc r0.xy, r0
add r0.xy, r0, r0
sub r1.x, r0.x, r0.y
sub r1.y, r1.z, r1.w
mul r0.x, r1_abs.x, c3.y
mad r0.x, r0.y, c3.x, r0.x
add r0.x, r0.x, r1_abs.y
add r0.x, r0.x, c3.z
mul r0.x, r0.x, v0.w
; five bits a channel
add r7.xyz, r7, r0.x
mad r1.xyz, r7, c2.z, c2.w
frc r2.xyz, r1
sub r1.xyz, r1, r2
max r1.xyz, r1, c6.z
min r1.xyz, r1, c1.w
.if TEXTURED
mad r2.x, r3.w, c0.y, c3.w
.else
add r2.x, c0.y, c3.w
.endif
mad r1.xyz, r1, r2.x, c2.w
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r1.xyz, r1, c7.x
.if TEXTURED
max r1.w, r3.w, c0.w
.else
mov r1.w, c0.w
.endif
mov oC0, r1
