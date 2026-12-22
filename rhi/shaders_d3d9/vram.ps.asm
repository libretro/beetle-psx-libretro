; A texel of the VRAM texture as the colour it is: the texture keeps a
; VRAM word as it lies (A1R5G5B5 names the PlayStation's red, the low five
; bits, blue), so red and blue change places. Alpha is the mask bit.
ps_3_0
dcl_texcoord0 v0.xy
dcl_2d s0
texld r0, v0, s0
mov oC0, r0.zyxw
