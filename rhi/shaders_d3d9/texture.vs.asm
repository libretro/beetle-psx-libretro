; A textured primitive given in VRAM's pixels.
;   c0: as rect.vs.asm
; Its depth, nought to one, is the position's z.
; Passed on as they are: the colour (its alpha says whether the pixels are
; dithered), the texture coordinates and one over the depth, by which
; they are divided already, the least and the greatest of them,
; the page's and the CLUT's place in VRAM, and the texture window's size
; and place in the page.
vs_3_0
dcl_position v0
dcl_color0 v1
dcl_texcoord0 v2
dcl_texcoord1 v3
dcl_texcoord2 v4
dcl_texcoord3 v5
dcl_position o0
dcl_color0 o1
dcl_texcoord0 o2.xyz
dcl_texcoord1 o3
dcl_texcoord2 o4
dcl_texcoord3 o5
def c4, 0, 1, 0, 0
mad o0.xy, v0, c0, c0.zwzw
mov o0.z, v0.z
mov o0.w, c4.y
mov o1, v1
mov o2.xyz, v2
mov o3, v3
mov o4, v4
mov o5, v5
