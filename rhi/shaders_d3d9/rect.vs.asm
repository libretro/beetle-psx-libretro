; A rectangle or triangle given in pixels, with a texture coordinate
; given in texels.
;   c0: x and y scale and offset from pixels to clip space, the half pixel
;       Direct3D 9 puts a pixel's centre off by included:
;       (2/W, -2/H, -1 - 1/W, 1 + 1/H)
;   c1: one over the texture's size
vs_3_0
dcl_position v0
dcl_texcoord0 v1
dcl_position o0
dcl_texcoord0 o1.xy
def c4, 0, 1, 0, 0
mad o0.xy, v0, c0, c0.zwzw
mov o0.zw, c4.xxxy
mul o1.xy, v1, c1
