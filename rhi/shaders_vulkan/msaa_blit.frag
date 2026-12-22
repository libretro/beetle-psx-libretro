#version 450

/* A VRAM to VRAM copy inside the multisampled scaled framebuffer, sample
 * for sample: what blit_vram.comp does with -DMSAA -DSCALED, drawn. The
 * source is a second image holding what the copy reads (and, with
 * -DMASKED, what it writes over), since a pass cannot sample its own
 * target. Using gl_SampleID runs this once per sample. */
layout(set = 0, binding = 1) uniform sampler2DMS uSource;

layout(location = 0) flat in ivec2 vDelta;
layout(location = 1) flat in int vForce;
layout(location = 0) out vec4 FragColor;

layout(push_constant, std430) uniform Registers
{
	vec2 inv_size;
	ivec2 size;
} registers;

void main()
{
	ivec2 dst = ivec2(gl_FragCoord.xy);
	/* A copy spans at most one VRAM extent: one step wraps it. */
	ivec2 src = dst + vDelta;
	src -= registers.size * ivec2(greaterThanEqual(src, registers.size));
	src += registers.size * ivec2(lessThan(src, ivec2(0)));
	vec4 value = texelFetch(uSource, src, gl_SampleID);
	if (vForce != 0)
		value.a = 1.0;
#ifdef MASKED
	if (!(texelFetch(uSource, dst, gl_SampleID).a < 0.5))
		discard;
#endif
	FragColor = value;
}
