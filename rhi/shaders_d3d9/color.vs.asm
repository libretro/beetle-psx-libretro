; A primitive given in pixels with a colour at each vertex.
;   c0: as rect.vs.asm
vs_3_0
dcl_position v0
dcl_color0 v1
dcl_position o0
dcl_color0 o1
def c4, 0, 1, 0, 0
mad o0.xy, v0, c0, c0.zwzw
mov o0.zw, c4.xxxy
mov o1, v1
