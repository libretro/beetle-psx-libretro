#version 450

/* Rectangles of the multisampled scaled framebuffer, drawn where a device
 * cannot store to a multisampled image from a compute shader
 * (device_can_store_multisampled): the VRAM to VRAM copies
 * (msaa_blit.frag) and the fill from native VRAM (msaa_fill.frag). */

/* xy: a corner, in the target's pixels. zw: where the copy reads from,
 * less where it writes, in pixels. */
layout(location = 0) in vec4 aRect;
/* 1: the copy sets the mask bit */
layout(location = 1) in float aForce;

layout(location = 0) flat out ivec2 vDelta;
layout(location = 1) flat out int vForce;

layout(push_constant, std430) uniform Registers
{
	vec2 inv_size;   /* one over the target's size */
	ivec2 size;
} registers;

void main()
{
	gl_Position = vec4(aRect.xy * registers.inv_size * 2.0 - 1.0, 0.0, 1.0);
	vDelta = ivec2(aRect.zw);
	vForce = int(aForce);
}
