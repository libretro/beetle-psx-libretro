; A texture at one of its sizes, for a page of replaced textures.
;   c1.x: which size
ps_3_0
dcl_texcoord0 v0.xy
def c2, 0, 0, 0, 0
dcl_2d s0
mov r0.xy, v0
mov r0.z, c2.x
mov r0.w, c1.x
texldl r0, r0, s0
mov oC0, r0
