#version 450
layout(constant_id = 8) const int EXPANDED_COLOR = 0;

#include "common.h"
#include "hdr.h"

/* Native VRAM into every sample of the multisampled scaled framebuffer:
 * what resolve.comp does with -DMSAA -DSCALED, drawn. Nothing here is per
 * sample, so one invocation writes all of a pixel's samples. */
layout(set = 0, binding = 1) uniform usampler2D uUnscaled;

layout(location = 0) out vec4 FragColor;

layout(push_constant, std430) uniform Registers
{
	vec2 inv_size;
	ivec2 size;
} registers;

void main()
{
	vec2 uv = gl_FragCoord.xy * registers.inv_size;
	uint value = textureLod(uUnscaled, uv, 0.0).x;
	FragColor = abgr1555_color(value, EXPANDED_COLOR != 0);
}
