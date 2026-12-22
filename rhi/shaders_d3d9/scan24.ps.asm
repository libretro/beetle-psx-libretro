; The display in 24 bits a pixel: three bytes a pixel, laid over VRAM's 16
; bit words two bytes a word, low byte first.
;   v0.xy: the pixel within the display, in native pixels
;   c0:    the display's first word in VRAM (x, y), one over VRAM's size
;   s0:    the VRAM texture (A1R5G5B5 as the word lies; point, wrap)
; Pixel x takes bytes 3x, 3x+1, 3x+2 of its row: from word floor(1.5 x),
; both bytes and the next word's low one when x is even, its high byte and
; both of the next word when x is odd. Everything is a whole number below
; 2^16, which a float holds exactly.
ps_3_0
dcl_texcoord0 v0.xy
def c2, 0.5, 1.5, 0.125, 256
def c3, 31, 31, 31, 1
def c4, 0, 1, 4, 128
def c5, 0.00392156863, 0, 0, 0
dcl_2d s0
; r0.xy: the pixel, whole
frc r1.xy, v0
sub r0.xy, v0, r1
; r0.z: 1 for an odd x
mul r1.x, r0.x, c2.x
frc r1.x, r1.x
add r0.z, r1.x, r1.x
; r0.w: the first word
mul r1.x, r0.x, c2.y
frc r1.y, r1.x
sub r0.w, r1.x, r1.y
; r2, r3: where that word and the next are sampled
add r2.x, r0.w, c0.x
add r2.x, r2.x, c2.x
add r3.x, r2.x, c4.y
mul r2.x, r2.x, c0.z
mul r3.x, r3.x, c0.z
add r2.y, r0.y, c0.y
add r2.y, r2.y, c2.x
mul r2.y, r2.y, c0.w
mov r3.y, r2.y
mov r2.zw, c4.x
mov r3.zw, c4.x
texldl r4, r2, s0
texldl r5, r3, s0
; a word's fields, whole: x the high five bits, y the middle, z the low, w
; the top bit
mul r4, r4, c3
add r4, r4, c2.x
frc r7, r4
sub r4, r4, r7
mul r5, r5, c3
add r5, r5, c2.x
frc r7, r5
sub r5, r5, r7
; r6.xy: the first word's low and high byte; r6.zw: the next word's
mul r7.x, r4.y, c2.z
frc r7.y, r7.x
sub r7.z, r7.x, r7.y
mad r6.x, r7.y, c2.w, r4.z
mad r6.y, r4.x, c4.z, r7.z
mad r6.y, r4.w, c4.w, r6.y
mul r7.x, r5.y, c2.z
frc r7.y, r7.x
sub r7.z, r7.x, r7.y
mad r6.z, r7.y, c2.w, r5.z
mad r6.w, r5.x, c4.z, r7.z
mad r6.w, r5.w, c4.w, r6.w
; red, green, blue
lrp r8.xyz, r0.z, r6.yzww, r6.xyzz
mul r8.xyz, r8, c5.x
mov r8.w, c4.y
mov oC0, r8
