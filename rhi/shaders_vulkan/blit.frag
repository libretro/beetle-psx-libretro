#version 450

/* See blit.vert. The sampler says how texels are filtered. */
layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 FragColor;

layout(push_constant, std430) uniform Registers
{
	vec2 offset;
	vec2 extent;
	float lod;
} registers;

void main()
{
	FragColor = textureLod(uSource, vUV, registers.lod);
}
