; A pixel a primitive draws.
;   v0:   the colour; alpha 1 when the pixel is dithered
;   c0.x: one over the size of a dither pattern's cell, in pixels
;   c0.z: 1 draws only the texels that are blended, those with the mask
;         bit, -1 only the others, 0 all
;   c0.w: the mask bit the GPU sets on what it draws
;   c7.x: what a level is multiplied by for the picture: 8 / 255 for the
;         PlayStation's 32, which it keeps in the top of a byte, 1 / 255 for
;         256; or half of it
;   c7.w: how many levels of the picture's one of c9's is: 1, or 255 / 31
;         where a texture of the picture is drawn into one of 256
;   c7.z: that much more where the mask bit is: 0, or -0.75 of it for a
;         quarter
;   c9:   the levels: how many a colour's 255th is, and a little; the
;         highest; what is added to one times c7 before it is cut again
;   c14.xy: a texel's level times the colour's 128 parts, in 255ths, and what
;         is added before that is cut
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
; Filtered, by FILTERED, and BILINEAR, SABR, XBR, JINC2 or else 3-point.
; With HD a replacement of the texture, s1 (point, clamp, all of its sizes),
; is drawn where it has one, and the texture where it has not: a texel of
; 0, 0, 0, 1 says so. As hd_sample_trilinear of the OpenGL renderer.
;   c15:   how many of the replacement's texels are one word of VRAM across,
;          and one row down; how much of a word a texel is; the last of the
;          replacement's sizes that is not smaller than the texture
;   c16:   the texels of it that are for c17's part of VRAM: x, y, how many
;   c17:   that part's x and y in VRAM; the replacement's width and height
;   i0:    two sizes are mixed, or the largest alone is there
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
; (one instruction reads one constant register, and Windows makes no shader
; of another: numbers used together are together)
def c13, 1, 0, 0.25, 0
.if TEXTURED
def c4, 0.0009765625, 0.001953125, 0.0625, 16
def c5, 31, 1, 0.5, 0
.endif
.if CLUT
def c10, 1024, 32, 1, 32768
.if BPP4
def c11, 0.25, 0.5, 0.75, 16
.else
def c11, 0.25, 0.5, 0.75, 256
.endif
def c12, 0.0625, 0.00390625, 0.000244140625, 0.0000152587890625
.endif
.if PICTURE
def c8, 31.875, 1, 0.0625, 0.5
.endif
.if SABR
def c20, -1, 0, 1, 2
; the luminance of a texel; the 45 degree edges' lines
def c22, 0.07, 0.72, 0.21, 0
def c23, 1.1, 0.1, -0.9, 0.1
def c24, 1, -1, -1, 1
def c25, 1, 1, -1, -1
def c26, 1.25, -2, 3, 0
.endif
.if XBR
def c20, -1, 0, 1, 2
def c21, -2, -1, 0, 1
; luma and two chromas of a texel, by which two are told apart
def c30, 0.00191290323, 0.0218709677, 0.00847419355, 0.5
def c31, 0.0161290323, -0.0116248367, -0.00450419557, -0.265759541
def c32, -0.00129723534, -0.0148317969, 0.0161290323, -0.339075003
; how far apart is alike, and is the same; the thresholds of a dominant and
; of a steep direction
def c33, 0.117647059, 0.003, 3.6, -2.2
def c34, 1.5, 0.70710678, 5.65685425, 0.5
def c35, 0.5, 0.25, -2, 3
def c36, 0.000000000001, 4, 0, 0
.endif
.if JINC2
def c20, -1, 0, 1, 2
; the weight at the square of a distance, a power series in a quarter of
; that less one: sin(1.382300768 d) sin(2.576105976 d) / d^2 to 0.00002, up
; to the square root of 8
def c40, -0.0832697898, 0.474942952, -0.56955874, -0.648656785
def c41, 1.64194548, -1.39605486, 0.691560864, -0.235363036
def c42, 0.0631741732, -0.011958709, 0.8, 64
.endif
.if HD
; (a little, so that a whole number is not below itself)
def c18, 0.00390625, 0.5, 1, -1
def c19, 0.000000000001, 0.001, 31, 0.999
def c20, 0, 0, 0, 0
.endif
.if TEXTURED
dcl_2d s0
.endif
.if HD
dcl_2d s1
.endif
; What a fetch goes by, once: r12.xy one over the window's size, r12.zw a
; quarter of that; r13 the CLUT's place, half a word in; r1.zw nought
.macro prepare
rcp r12.x, v4.x
rcp r12.y, v4.y
mul r12.zw, r12.xyxy, c1.z
mov r1, c6.z
.if CLUT
add r13.xy, v3.zwzw, c1.y
mul r13.y, r13.y, c4.y
.endif
.endmacro
; r3: the texel at r0.xy, whole and in the page, its channels whole: x the
; high five bits, y the middle, z the low, w the top bit. It is taken
; within the primitive's own texels and then within the window. Uses r0,
; r1.xy, r2.w, r4.xy, r5.xy and r6.xyz.
.macro fetch
max r0.xy, r0, v2
min r0.xy, r0, v2.zwzw
mad r0.xy, r0, r12, r12.zwzw
frc r0.xy, r0
mad r0.xy, r0, v4, v4.zwzw
.if PICTURE
mul r1.xy, r0, c7.y
texldl r3, r1, s0
; (red is the low five bits; a channel's are the top of its byte, and
; blending may have left something below them)
mad r3, r3.zyxw, c8.xxxy, c8.zzzw
.else
; r1: where its word is sampled; r2.w: which part of the word it is
.if BPP4
mul r0.x, r0.x, c1.z
.endif
.if BPP8
mul r0.x, r0.x, c1.y
.endif
.if CLUT
frc r2.w, r0.x
.endif
add r0.xy, r0, v3
mul r1.xy, r0, c4
texldl r3, r1, s0
.if CLUT
; the word, whole - its fields first, which come with eight bits'
; exactness from some devices - over what brings its nibble or byte to be
; the highest one below the point
mad r3, r3, c5.xxxy, c5.z
frc r4, r3
sub r3, r3, r4
dp4 r4.x, r3, c10
add r4.x, r4.x, c1.y
.if BPP4
sub r6.xyz, r2.w, c11
cmp r4.y, r6.x, c12.y, c12.x
cmp r4.y, r6.y, c12.z, r4.y
cmp r4.y, r6.z, c12.w, r4.y
.else
sub r6.x, r2.w, c1.y
cmp r4.y, r6.x, c12.w, c12.y
.endif
mul r4.x, r4.x, r4.y
frc r4.x, r4.x
mul r5.x, r4.x, c11.w
frc r5.y, r5.x
sub r5.x, r5.x, r5.y
; r3: the CLUT's word for it
add r1.x, r5.x, r13.x
mul r1.x, r1.x, c4.x
mov r1.y, r13.y
texldl r3, r1, s0
.endif
mad r3, r3, c5.xxxy, c5.z
.endif
frc r4, r3
sub r3, r3, r4
.endmacro
; r14: which of the four texels around the place it is in, the first, the
; one to the right, the one below and the last
.macro own
sub r5.xy, r10.zwzw, c1.y
cmp r5.xy, r5, c13.x, c13.y
sub r5.zw, c3.w, r5.xyxy
mul r14, r5.zxzx, r5.wwyy
.endmacro
; r15.which: whether a texel is drawn, a half, and has the mask bit, one
.macro bit which
mad r4.z, r3.w, c1.y, c1.y
cmp r15.\which, r4.x, r4.z, c6.z
.endmacro
.macro weigh_first
; a texel, r11.x of it
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
.use bit x
cmp r4.x, r4.x, r11.x, c6.z
mul r8, r3, r4.x
mov r9.x, r4.x
.endmacro
.macro weigh which
; r11.x of another
dp3 r4.x, r3, c3.w
add r4.x, r4.x, r3.w
sub r4.x, r4.x, c1.y
.use bit \which
cmp r4.x, r4.x, r11.x, c6.z
mad r8, r3, r4.x, r8
add r9.x, r9.x, r4.x
.endmacro
; r3, the texel the place is in: r7.w its mask bit, or -1 where it is a word
; of nought, which has none. r13.z: what opaque has seen, nothing so far
.macro owned
dp4 r4.x, r3, c3.w
sub r4.x, r4.x, c1.y
cmp r7.w, r4.x, r3.w, -c13.x
mov r13.z, c6.z
.endmacro
; r3.w: 1 for a texel that is drawn, 0 for a word of nought. r13.z: half the
; drawn ones with the mask bit less half of those without
.macro opaque
sub r13.w, r3.w, c1.y
dp4 r3.w, r3, c3.w
sub r3.w, r3.w, c1.y
cmp r13.w, r3.w, r13.w, c13.y
add r13.z, r13.z, r13.w
cmp r3.w, r3.w, c13.x, c13.y
.endmacro
; r7.w: the mask bit, where the texel has none that of most of those seen
.macro most
cmp r4.y, r13.z, c13.x, c13.y
cmp r7.w, r7.w, r7.w, r4.y
.endmacro
; r3 filtered with w how much of it is drawn: what is not has no part in
; the colour, and where it is less than half nothing is drawn. The mask bit
; is the texel's the place is in, or where that is not drawn most of the
; drawn ones' around it: without it the soft edge of something that is
; blended was drawn over what is there.
.macro filtered
sub r4.x, r3.w, c1.y
max r5.x, r3.w, c2.w
rcp r5.x, r5.x
mul r3.xyz, r3, r5.x
mov r3.w, r7.w
.endmacro
.if SABR
; (its lines at 45 degrees, all the other renderers have of it) an edge of
; the texel is blended with a neighbour's colour
.macro texel to
.use fetch
.use opaque
mov \to, r3
.endmacro
.endif
.if XBR
.macro apart d a b
sub r31.xyz, \a, \b
dp3 r31.x, r31, r31
max r31.x, r31.x, c36.x
rsq r31.x, r31.x
rcp \d, r31.x
.endmacro
.macro seen to
dp4 \to.x, r3, c30
dp4 \to.y, r3, c31
dp4 \to.z, r3, c32
.endmacro
; one of the eight around
.macro near place to
add r0.xy, r10, \place
.use fetch
.use opaque
.use seen \to
.endmacro
; one of the twelve farther away, as it is seen in r8
.macro far place
add r0.xy, r10, \place
.use fetch
.use seen r8
.endmacro
.macro sum to a
.use apart r6.x \a r8
add \to, \to, r6.x
.endmacro
; A corner k of the texel, as if it were the bottom right one, E in the
; middle of  A B C  D E F  G H I: a0-a1 F and G, b0-b1 H and C; p and q the
; corners beside it (its top right and bottom left, whose own diagonals are
; q and p); c1 to c4 whether G-H, H-I, I-F and F-C are alike; ds whether D
; is G, bs whether B is C; u and v the place in the texel from its middle,
; to the right and down; the colours x (F) and y (H) and how far from E.
.macro corner k p q a0 a1 b0 b1 c1 c2 c3 c4 ds bs u v x dx y dy
.use apart r6.x \a0 \a1
.use apart r6.y \b0 \b1
; r29.x: a line is drawn, not only the corner cut
sub r29.x, c3.w, r4.\q
mul r29.x, r29.x, r30.\p
sub r29.y, c3.w, r4.\p
mul r29.y, r29.y, r30.\q
mul r29.z, \c1, \c2
mul r29.z, r29.z, \c3
mul r29.z, r29.z, \c4
sub r29.w, c3.w, r4.\k
mul r29.z, r29.z, r29.w
max r29.x, r29.x, r29.y
max r29.x, r29.x, r29.z
cmp r29.x, -r29.x, c13.x, c13.y
sub r29.y, r30.\k, c34.x
cmp r29.x, r29.y, c3.w, r29.x
; r31.x: a shallow one, .y a steep one
mad r31.x, r6.x, c33.w, r6.y
mad r31.y, r6.y, c33.w, r6.x
cmp r31.xy, r31, r29.x, c6.z
mul r31.x, r31.x, r5.\q
mul r31.x, r31.x, \ds
mul r31.y, r31.y, r5.\p
mul r31.y, r31.y, \bs
; how far down the line goes through
cmp r31.z, -r31.x, c35.x, c35.y
cmp r31.z, -r29.x, c34.y, r31.z
add r31.xy, r31, c3.w
; how far the place is beyond it
sub r31.z, \v, r31.z
mul r31.z, r31.z, r31.x
mad r31.z, \u, r31.y, r31.z
dp2add r29.y, r31, r31, c6.z
rsq r29.y, r29.y
mul r31.z, r31.z, r29.y
mad_sat r31.z, r31.z, c34.z, c34.w
mad r29.y, r31.z, c35.z, c35.w
mul r31.z, r31.z, r31.z
mul r31.z, r31.z, r29.y
cmp r31.z, -r30.\k, c6.z, r31.z
sub r29.y, \dy, \dx
cmp r28, r29.y, \x, \y
sub r28, r28, r8
mad r8, r28, r31.z, r8
.endmacro
.endif
.if JINC2
.macro taken x y weight
add r0.x, r10.x, \x
add r0.y, r10.y, \y
.use fetch
.use opaque
mad r16, r3, \weight, r16
.endmacro
; four texels of a row, and their weights in r21
.macro weights y
add r20, r14, \y
mad r20, r20, c13.z, -c13.x
mad r21, r20, c42.y, c42.x
mad r21, r21, r20, c41.w
mad r21, r21, r20, c41.z
mad r21, r21, r20, c41.y
mad r21, r21, r20, c41.x
mad r21, r21, r20, c40.w
mad r21, r21, r20, c40.z
mad r21, r21, r20, c40.y
mad r21, r21, r20, c40.x
dp4 r20.x, r21, c3.w
add r17.x, r17.x, r20.x
.endmacro
.macro row y
.use taken c20.x \y r21.x
.use taken c20.y \y r21.y
.use taken c20.z \y r21.z
.use taken c20.w \y r21.w
.endmacro
.macro middle y
.use taken c20.x \y r21.x
.use taken c20.y \y r21.y
min r18, r18, r3
max r19, r19, r3
.use taken c20.z \y r21.z
min r18, r18, r3
max r19, r19, r3
.use taken c20.w \y r21.w
.endmacro
.endif
.if HD
; \to: what is whole of \from
.macro whole to from
add r0, \from, c18.x
frc r1, r0
sub \to, r0, r1
.endmacro
; The replacement at the size r18.x, halved that often: r19.xy its texels
; to one of the texture's, and r19.zw one over that; r20 those that are for
; the part of VRAM; r21.xy one over its size, r21.zw where the page would
; start in it; r22 the least and the greatest the primitive has of it
.macro hd_size
exp r18.y, -r18.x
mul r19, c15, r18.y
.use whole r19.xy r19
mul r20, c16, r18.y
.use whole r20 r20
mul r21, c17.zwzw, r18.y
.use whole r21 r21
rcp r21.x, r21.x
rcp r21.y, r21.y
sub r21.zw, v3.xyxy, c17.xyxy
mad r21.zw, r21, r19.xyxy, r20.xyxy
mul r19.x, r19.x, c15.z
mul r22.xy, v2, r19
add r22.zw, v2, c18.z
mad r22.zw, r22, r19.xyxy, c18.w
rcp r19.z, r19.x
rcp r19.w, r19.y
.endmacro
; r24: the replacement's texel at r23.xy, in its own texels; r25.x: less
; than nought once one of them was not for this
.macro hd_texel
max r0.xy, r23, r22
min r0.xy, r0, r22.zwzw
mul r0.xy, r0, r19.zwzw
mov r0.zw, c20.x
add r1.xy, r0, c18.x
frc r1.xy, r1
sub r2.xy, r0, r1
mad r2.xy, r2, r26, r26.zwzw
frc r2.xy, r2
mad r2.xy, r2, v4, v4.zwzw
sub r2.xy, r2, c1.z
add r2.xy, r2, r1
mad r0.xy, r2, r19, r21.zwzw
frc r1.xy, r0
sub r0.xy, r0, r1
sub r1.xy, r0, r20
sub r1.zw, r20, r1.xyxy
add r1.zw, r1, c18.w
min r1.xy, r1, r1.zwzw
min r1.x, r1.x, r1.y
min r25.x, r25.x, r1.x
add r0.xy, r0, c18.y
mul r0.xy, r0, r21
mov r0.w, r18.x
texldl r24, r0, s1
dp3 r1.x, r24, c18.z
sub r1.y, r1.x, r24.w
add r1.y, r1.y, c19.w
min r25.x, r25.x, r1.y
.endmacro
; r24 is \much of r28, its w whether it is there at all: 0, 0, 0, 0 is not
.macro hd_add much
add r1.x, r1.x, r24.w
sub r1.x, r1.x, c19.y
cmp r24.w, r1.x, c13.x, c13.y
mad r28, r24, \much, r28
.endmacro
.endif
; r7: the colour, eight bits a channel
mad r7.xyz, v0, c1.x, c1.y
frc r1.xyz, r7
sub r7.xyz, r7, r1
.if TEXTURED
.use prepare
.if SABR
rcp r0.z, v1.z
mad r0.xy, v1, r0.z, c1.y
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
mov r0.xy, r10
.use fetch
.use owned
.use opaque
mov r14, r3
add r0.xy, r10, c20.yx
.use texel r15
add r0.xy, r10, c20.xy
.use texel r16
add r0.xy, r10, c20.yz
.use texel r17
add r0.xy, r10, c20.zy
.use texel r18
; r20: how much brighter or darker the ones above, to the left, below and
; to the right are; r21 which of two neighbours is nearer in that, for the
; corner between them
dp3 r20.x, r15, c22
dp3 r20.y, r16, c22
dp3 r20.z, r17, c22
dp3 r20.w, r18, c22
dp3 r19.x, r14, c22
sub r20, r20, r19.x
sub r21, r20_abs.wxyz, r20_abs.zwxy
cmp r21, r21, c13.x, c13.y
; r22: how far the place is into each corner
mul r22, c24, r10.w
mad r22, c25, r10.z, r22
sub r22, r22, c23
mul_sat r22, r22, c26.x
mad r23, r22, c26.y, c26.z
mul r22, r22, r22
mul r22, r22, r23
lrp r24, r21.x, r17, r18
lrp r25, r21.y, r18, r15
lrp r26, r21.z, r15, r16
lrp r27, r21.w, r16, r17
; the corners one after the other and the other way round: what is farther
; from the texel's own colour
lrp r28, r22.x, r24, r14
lrp r29, r22.y, r25, r28
lrp r28, r22.z, r26, r29
lrp r29, r22.w, r27, r28
lrp r28, r22.w, r27, r14
lrp r30, r22.z, r26, r28
lrp r28, r22.y, r25, r30
lrp r30, r22.x, r24, r28
sub r5.xyz, r14, r29
dp3 r5.x, r5_abs, c3.w
sub r6.xyz, r14, r30
dp3 r6.x, r6_abs, c3.w
sub r5.x, r6.x, r5.x
cmp r3, r5.x, r30, r29
.use most
.use filtered
.else
.if XBR
rcp r0.z, v1.z
mad r0.xy, v1, r0.z, c1.y
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
sub r10.zw, r10, c1.y
mov r0.xy, r10
.use fetch
.use owned
.use opaque
.use seen r18
mov r25, r3
.use near c20.xx r14
.use near c20.yx r15
mov r23, r3
.use near c20.zx r16
.use near c20.xy r17
mov r24, r3
.use near c20.zy r19
mov r26, r3
.use near c20.xz r20
.use near c20.yz r21
mov r27, r3
.use near c20.zz r22
; r28 and r29: what the texel's corners, x top left, y top right, z bottom
; right and w bottom left, are like across the diagonal and along it
mov r28, c6.z
mov r29, c6.z
.use far c20.yw
.use sum r28.z r22
.use sum r28.w r20
.use far c20.wy
.use sum r28.z r22
.use sum r28.y r16
.use far c21.xz
.use sum r28.w r20
.use sum r28.x r14
.use far c21.zx
.use sum r28.x r14
.use sum r28.y r16
.use far c20.zw
.use sum r29.z r21
.use far c20.wz
.use sum r29.z r19
.use far c21.xw
.use sum r29.w r17
.use far c20.xw
.use sum r29.w r21
.use far c21.wx
.use sum r29.y r15
.use far c20.wx
.use sum r29.y r19
.use far c21.xy
.use sum r29.x r17
.use far c21.yx
.use sum r29.x r15
.use most
; r8: D-B, B-F, F-H and H-D; r9: E to A, C, I and G; r11: E to B, F, H and
; D; r12: A-B, B-C, C-F and F-I; r13: I-H, H-G, G-D and D-A
.use apart r8.x r17 r15
.use apart r8.y r15 r19
.use apart r8.z r19 r21
.use apart r8.w r21 r17
.use apart r9.x r18 r14
.use apart r9.y r18 r16
.use apart r9.z r18 r22
.use apart r9.w r18 r20
.use apart r11.x r18 r15
.use apart r11.y r18 r19
.use apart r11.z r18 r21
.use apart r11.w r18 r17
.use apart r12.x r14 r15
.use apart r12.y r15 r16
.use apart r12.z r16 r19
.use apart r12.w r19 r22
.use apart r13.x r22 r21
.use apart r13.y r21 r20
.use apart r13.z r20 r17
.use apart r13.w r17 r14
add r28, r28, r9.wxwx
add r28, r28, r9.yzyz
mad r28, r8, c36.y, r28
add r29, r29, r8.wxwx
add r29, r29, r8.yzyz
mad r29, r9, c36.y, r29
; r30: which corners are cut, 1, or 2 where that is plain
sub r0, r28, r29
cmp r0, r0, c13.y, c13.x
sub r1, r11, c33.y
cmp r1, r1, c13.x, c13.y
mul r0, r0, r1
mul r0, r0, r1.wxyz
mad r1, r28, c33.z, -r29
cmp r1, r1, c3.w, c3.x
mul r30, r0, r1
; r0, r1 and r4: what of r12, r13 and r9 is alike; r2, r3 and r5: what is
; not the same
sub r0, r12, c33.x
cmp r0, r0, c13.y, c13.x
sub r1, r13, c33.x
cmp r1, r1, c13.y, c13.x
sub r4, r9, c33.x
cmp r4, r4, c13.y, c13.x
sub r2, r12, c33.y
cmp r2, r2, c13.x, c13.y
sub r3, r13, c33.y
cmp r3, r3, c13.x, c13.y
sub r5, r9, c33.y
cmp r5, r5, c13.x, c13.y
mov r8, r25
.use corner z y w r19 r20 r21 r16 r1.y r1.x r0.w r0.z r3.z r2.y r10.z r10.w r26 r11.y r27 r11.z
.use corner w z x r21 r14 r17 r22 r1.w r1.z r1.y r1.x r2.x r2.w r10.w -r10.z r24 r11.w r27 r11.z
.use corner y x z r15 r22 r19 r14 r0.w r0.z r0.y r0.x r3.x r3.w -r10.w r10.z r23 r11.x r26 r11.y
.use corner x w y r17 r16 r15 r20 r0.y r0.x r1.w r1.z r2.z r3.y -r10.z -r10.w r23 r11.x r24 r11.w
mov r3, r8
.use filtered
.else
.if JINC2
rcp r0.z, v1.z
mad r0.xy, v1, r0.z, c1.y
frc r10.xy, r0
sub r0.xy, r0, r10
.use fetch
.use owned
rcp r0.z, v1.z
mul r0.xy, v1, r0.z
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
sub r14, r10.z, c20
mul r14, r14, r14
sub r15, r10.w, c20
mul r15, r15, r15
mov r16, c6.z
mov r17, c6.z
mov r18, c42.w
mov r19, c6.z
.use weights r15.x
.use row c20.x
.use weights r15.y
.use middle c20.y
.use weights r15.z
.use middle c20.z
.use weights r15.w
.use row c20.w
rcp r17.x, r17.x
mul r16, r16, r17.x
; most of what goes beyond the four in the middle is taken back
max r18, r16, r18
min r18, r18, r19
sub r18, r18, r16
mad r3, r18, c42.z, r16
.use most
.use filtered
.else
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
.use own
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
.use weigh y
mov r0.x, r10.x
add r0.y, r10.y, c3.w
.use fetch
sub r11.x, c3.w, r10.z
mul r11.x, r11.x, r10.w
.use weigh z
add r0.xy, r10, c3.w
.use fetch
mul r11.x, r10.z, r10.w
.use weigh w
dp4 r5.x, r14, r15
.else
; three of the four texels whose middles are around the place, those of the
; half of the square between them it is in, cut from the top right to the
; bottom left: r10.xy the first of the four, r10.zw how far it is from
; there to the last, r11.y one less both: from nought up the upper half
mul r0.xy, v1, r0.z
frc r10.zw, r0.xyxy
sub r10.xy, r0, r10.zwzw
.use own
; (the first or the last, whichever is taken)
add r14.x, r14.x, r14.w
sub r11.y, c3.w, r10.z
sub r11.y, r11.y, r10.w
cmp r11.z, r11.y, c13.y, c13.x
add r0.xy, r10, r11.z
.use fetch
mov r11.x, r11_abs.y
.use weigh_first
add r0.x, r10.x, c3.w
mov r0.y, r10.y
.use fetch
sub r11.w, c3.w, r10.w
cmp r11.x, r11.y, r10.z, r11.w
.use weigh y
mov r0.x, r10.x
add r0.y, r10.y, c3.w
.use fetch
sub r11.w, c3.w, r10.z
cmp r11.x, r11.y, r10.w, r11.w
.use weigh z
dp3 r5.x, r14, r15
.endif
; less than half of it is drawn: it is not
sub r4.x, r9.x, c1.y
; its colour, and whether it has the mask bit: as the texel the place is in,
; or where that is not drawn as most of what is
max r9.x, r9.x, c2.w
rcp r9.x, r9.x
mul r3, r8, r9.x
sub r3.w, r3.w, c1.y
cmp r3.w, r3.w, c13.x, c13.y
sub r5.y, r5.x, c6.w
cmp r5.y, r5.y, c13.x, c13.y
sub r5.x, r5.x, c1.z
cmp r3.w, r5.x, r5.y, r3.w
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
.endif
.endif
.endif
.if HD
rcp r26.x, v4.x
rcp r26.y, v4.y
mul r26.zw, r26.xyxy, c1.z
; r16: the place in the texture, half a texel on from where the nearest is
; looked for
rcp r0.z, v1.z
mad r16.xy, v1, r0.z, c1.y
; r29: the smaller and the larger size's number, and how much there is of
; the smaller
dsx r17.xy, r16
dsy r17.zw, r16.xyxy
mul r17, r17, c15.xyxy
mul r17.xz, r17, c15.z
mul r17, r17, r17
add r17.xy, r17.xzzw, r17.ywzw
max r17.x, r17.x, r17.y
max r17.x, r17.x, c19.x
log r17.x, r17.x
mul r17.x, r17.x, c18.y
max r17.x, r17.x, c20.x
frc r29.z, r17.x
sub r29.y, r17.x, r29.z
add r29.x, r29.y, c18.z
min r29.xy, r29, c15.w
mul_sat r17.y, r29.x, c18.z
mul r29.z, r29.z, r17.y
; the nearest texel: whether it is blended, and with nothing filtered what
; is drawn where the sizes cannot be mixed. r27: it, r27.x less than nought
; where there is none; r27.y whether it is drawn, half off; r27.z the mask bit
mov r18, c20.x
.use hd_size
mul r23.xy, r16, r19
mov r25.x, c18.z
.use hd_texel
add r1.x, r1.x, r24.w
sub r27.y, r1.x, c19.y
mov r27.x, r25.x
sub r27.z, r24.w, c18.y
cmp r27.z, r27.z, c13.x, c13.y
.if !FILTERED
mul r0.xyz, r24, c19.z
cmp r3.xyz, r27.x, r0.zyxw, r3
cmp r4.x, r27.x, r27.y, r4.x
.endif
; the larger size last; r28 and r31: of one and the other
mov r25.x, c18.z
mov r28, c20.x
mov r18, r29.x
rep i0
mov r31, r28
mov r28, c20.x
.use hd_size
mul r30.xy, r16, r19
frc r30.zw, r30.xyxy
sub r30.zw, r30, c18.y
cmp r17.xy, r30.zwzw, c18.z, c18.w
mov r30.zw, r30_abs
sub r2.zw, c18.z, r30
mul r17.z, r2.z, r2.w
mov r23.xy, r30
.use hd_texel
.use hd_add r17.z
add r23.x, r30.x, r17.x
mov r23.y, r30.y
.use hd_texel
sub r17.w, c18.z, r30.w
mul r17.z, r30.z, r17.w
.use hd_add r17.z
mov r23.x, r30.x
add r23.y, r30.y, r17.y
.use hd_texel
sub r17.w, c18.z, r30.z
mul r17.z, r30.w, r17.w
.use hd_add r17.z
add r23.xy, r30, r17
.use hd_texel
mul r17.z, r30.z, r30.w
.use hd_add r17.z
mov r18.x, r29.y
endrep
lrp r30, r29.z, r31, r28
; what is not there has no part in the colour
max r0.x, r30.w, c19.y
rcp r0.x, r0.x
mul r0.xyz, r30.zyxw, r0.x
mul r0.xyz, r0, c19.z
cmp r3.xyz, r25.x, r0, r3
sub r0.x, r30.w, c18.y
cmp r4.x, r25.x, r0.x, r4.x
; the mask bit: the nearest texel's, or the texture's where there is none
max r0.y, r27.y, r25.x
min r0.y, r0.y, r27.x
cmp r3.w, r0.y, r27.z, r3.w
.endif
; nor one that is not this pass's
sub r4.y, r3.w, c1.y
mul r4.y, r4.y, c0.z
min r4, r4.x, r4.y
texkill r4
; a texel's channel times the colour's over 16, whole
mul r7.xyz, r7, r3.zyxw
mad r7.xyz, r7, c14.x, c14.y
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
cmp r1.zw, r1, c13.x, c13.y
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
; the picture's levels
add r7.xyz, r7, r0.x
mad r1.xyz, r7, c9.x, c9.y
frc r2.xyz, r1
sub r1.xyz, r1, r2
max r1.xyz, r1, c6.z
min r1.xyz, r1, c9.z
.if TEXTURED
mad r2.x, r3.w, c7.z, c7.w
.else
add r2.x, c7.z, c7.w
.endif
mad r1.xyz, r1, r2.x, c9.w
frc r2.xyz, r1
sub r1.xyz, r1, r2
mul r1.xyz, r1, c7.x
.if TEXTURED
max r1.w, r3.w, c0.w
.else
mov r1.w, c0.w
.endif
mov oC0, r1
