; A part of the picture as it is, its mask bit also set where the GPU sets
; it on all it writes.
;   c0.w: that mask bit
ps_3_0
dcl_texcoord0 v0.xy
dcl_2d s0
texld r0, v0, s0
max r0.w, r0.w, c0.w
mov oC0, r0
