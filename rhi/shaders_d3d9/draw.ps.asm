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
; With PICTURE the texture is of the picture instead, a part of a page as
; it was drawn: the coordinates, their limits and the window are in the
; picture's pixels, which are what is said of texels below, and s0 has the
; page from its first pixel on.
;   c7.y:  one over the size of s0
; Filtered, by FILTERED, and BILINEAR or else 3-point.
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
.if PICTURE
def c8, 31.875, 31.875, 31.875, 1
def c9, 0.0625, 0.0625, 0.0625, 0.5
.endif
.if TEXTURED
dcl_2d s0
.endif
; r3: the texel at r0.xy, whole and in the page, its channels whole: x the
; high five bits, y the middle, z the low, w the top bit. It is taken
; within the primitive's own texels and then within the window. Uses r0,
; r1, r2.w and r4 to r6.
.macro fetch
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
.if PICTURE
mul r1.xy, r0, c7.y
mov r1.zw, c6.z
texldl r3, r1, s0
; (red is the low five bits; a channel's are the top of its byte, and
; blending may have left something below them)
mov r3, r3.zyxw
mad r3, r3, c8, c9
.else
frc r2.w, r0.x
add r1.xy, r0, v3
mul r1.x, r1.x, c4.x
mul r1.y, r1.y, c4.y
mov r1.zw, c6.z
texldl r3, r1, s0
.endif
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
.if PICTURE
.else
mad r3, r3, c5, c1.y
.endif
frc r4, r3
sub r3, r3, r4
.endmacro
.macro weigh_first
; a texel, r11.x of it
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
cmp r4.x, r4.x, r11.x, c6.z
mul r8, r3, r4.x
mov r9.x, r4.x
.endmacro
.macro weigh
; r11.x of another
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
cmp r4.x, r4.x, r11.x, c6.z
mad r8, r3, r4.x, r8
add r9.x, r9.x, r4.x
.endmacro
; r7: the colour, eight bits a channel
mad r7.xyz, v0, c1.x, c1.y
frc r1.xyz, r7
sub r7.xyz, r7, r1
.if TEXTURED
.if FILTERED
; r8: the texel, its channels not whole, w what of the texels with the mask
; bit is in it; r8.w and the rest are over r9.x, what of it is drawn: a
; word of nought is not, and has no part in the colour
rcp r0.z, v1.z
.if BILINEAR
; the four texels whose middles are around the place, r10.xy the first,
; r10.zw how far it is from there to the last
mul r0.xy, v1, r0.z
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
mov r0.xy, r10
.use fetch
mov r11.xy, c3.w
sub r11.xy, r11, r10.zwzw
mul r11.x, r11.x, r11.y
.use weigh_first
mov r0.x, r10.x
add r0.x, r0.x, c3.w
mov r0.y, r10.y
.use fetch
sub r11.x, c3.w, r10.w
mul r11.x, r11.x, r10.z
.use weigh
mov r0.x, r10.x
add r0.y, r10.y, c3.w
.use fetch
sub r11.x, c3.w, r10.z
mul r11.x, r11.x, r10.w
.use weigh
add r0.xy, r10, c3.w
.use fetch
mul r11.x, r10.z, r10.w
.use weigh
.else
; three of the four texels whose middles are around the place, those of the
; half of the square between them it is in, cut from the top right to the
; bottom left: r10.xy the first of the four, r10.zw how far it is from
; there to the last, r11.y one less both: from nought up the upper half
mul r0.xy, v1, r0.z
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
sub r11.y, c3.w, r10.z
sub r11.y, r11.y, r10.w
cmp r11.z, r11.y, c6.z, c3.w
add r0.xy, r10, r11.z
.use fetch
mov r11.x, r11_abs.y
.use weigh_first
add r0.x, r10.x, c3.w
mov r0.y, r10.y
.use fetch
sub r11.w, c3.w, r10.w
cmp r11.x, r11.y, r10.z, r11.w
.use weigh
mov r0.x, r10.x
add r0.y, r10.y, c3.w
.use fetch
sub r11.w, c3.w, r10.z
cmp r11.x, r11.y, r10.w, r11.w
.use weigh
.endif
; less than half of it is drawn: it is not
sub r4.x, r9.x, c1.y
; its colour, and whether it has the mask bit
max r9.x, r9.x, c2.w
rcp r9.x, r9.x
mul r3, r8, r9.x
sub r3.w, r3.w, c1.y
cmp r3.w, r3.w, c3.w, c6.z
.else
; r0.xy: the texel
rcp r0.z, v1.z
mad r0.xy, v1, r0.z, c1.y
frc r1.xy, r0
sub r0.xy, r0, r1
.use fetch
; a word of nought is not drawn
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
.endif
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
