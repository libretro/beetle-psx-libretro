#version 450

/* A scaled copy of part of one image level into part of another, drawn:
 * for a device layer with no image blit of its own
 * (device_can_blit_images). The viewport is the destination rectangle and
 * Position runs from 0 to 1 across it. */
layout(location = 0) in vec2 Position;
layout(location = 0) out vec2 vUV;

layout(push_constant, std430) uniform Registers
{
	vec2 offset;   /* the source rectangle, in the source level's 0..1 */
	vec2 extent;
	float lod;     /* the source level */
} registers;

void main()
{
	gl_Position = vec4(Position * 2.0 - 1.0, 0.0, 1.0);
	vUV = registers.offset + Position * registers.extent;
}
