; MDEC YUV Chroma Filter: the display in 24 bits a pixel, its colour
; smoothed. The MDEC decodes a movie's colour at half its size and repeats
; it two by two: here what is between two such is a mix of them, with the
; brightness as it is. As sample_bpp24_yuv of the OpenGL renderer.
;   v0.xy: the pixel within the display, in native pixels
;   c0:    one over the size of s0 (x, y)
;   s0:    the display's pixels, and two more each way (scan24.ps.asm;
;          linear, clamp): in the corner of four it is their average
ps_3_0
dcl_texcoord0 v0.xy
def c1, 0.5, 1, 2, 0
def c2, 0.299, 0.587, 0.114, 0.25
def c3, -0.14713, -0.28886, 0.436, 0
def c4, 0.615, -0.51499, -0.10001, 0
def c5, 0, -0.39465, 2.03211, 0
def c6, 1.13983, -0.58060, 0, 0
dcl_2d s0
; r0.xy: the pixel, whole; r1.xy: half the one before it, and r1.zw how far
; that is into its two: 0 or a half
frc r1.xy, v0
sub r0.xy, v0, r1
sub r1.xy, r0, c1.y
mul r1.xy, r1, c1.x
frc r1.zw, r1.xyxy
sub r1.xy, r1, r1.zwzw
; r2: the corners of the twos around it: x, y of the first, of the last.
; There is none before the display's first.
add r2, r1.xyxy, r1.xyxy
add r2.zw, r2, c1.z
max r2, r2, c1.w
add r2, r2, c1.y
mul r2, r2, c0.xyxy
; r1.zw: how much there is of the last
add r1.zw, r1, c2.w
mov r3.zw, c1.w
mov r3.xy, r2
texldl r4, r3, s0
mov r3.xy, r2.zyzw
texldl r5, r3, s0
lrp r6.xyz, r1.z, r5, r4
mov r3.xy, r2.xwzw
texldl r4, r3, s0
mov r3.xy, r2.zwzw
texldl r5, r3, s0
lrp r7.xyz, r1.z, r5, r4
lrp r4.xyz, r1.w, r7, r6
; the pixel itself
add r3.xy, r0, c1.x
mul r3.xy, r3, c0
texldl r5, r3, s0
dp3 r0.x, r5, c2
dp3 r0.y, r4, c3
dp3 r0.z, r4, c4
mad r1.xyz, r0.y, c5, r0.x
mad r1.xyz, r0.z, c6, r1
mov r1.w, c1.y
mov oC0, r1
