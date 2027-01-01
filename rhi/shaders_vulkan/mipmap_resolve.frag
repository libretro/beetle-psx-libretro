#version 450
precision highp float;
precision highp int;

#include "hdr.h"
#include "color.h"
#if !defined(HDR)
layout(constant_id = 0) const int COLOR_MODE = 2;
#endif

layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(set = 0, binding = 1) uniform sampler2D uLOD;
layout(location = 0) in vec2 vUV;

layout(push_constant, std430) uniform Registers
{
	vec2 offset;
	vec2 range;
	vec2 uv_min;
	vec2 uv_max;
	float max_bias;
	int   sdr_eotf;       /* reference display transfer: 0 2.4, 1 2.2, 2 sRGB */
	int   src_primaries;  /* authoring display gamut: 0 709, 1 SMPTE-C, 2 EBU, 3 NTSC1953 */
#if defined(HDR)
	float paper_white_nits;
	float peak_nits;      /* display peak, GET_HDR_METADATA max_nits */
	int   expand_gamut;
	int   shoulder;
	/* Display state: PQ(panel black) for the toe, and Rec.2020 -> panel RGB
	 * for gamut compression. Both zero when the frontend does not say. */
	float black_pq;
	mat3  to_panel;
	int   scrgb;          /* 0 HDR10 PQ Rec.2020, 1 linear scRGB FP16 */
#endif
} registers;

/* A level between its texels, up to half of one from the edge of what is
 * displayed. uv_min and uv_max are half a native pixel inside that, and a
 * texel of a level is 2^(level - max_bias) native pixels. */
highp vec3 level_color(float level)
{
	highp vec2 inset = vec2(0.5 / 1024.0, 0.5 / 512.0) *
		(exp2(level - registers.max_bias) - 1.0);
	return textureLod(uTexture, clamp(vUV, registers.uv_min + inset,
		registers.uv_max - inset), level).rgb;
}

void main()
{
	vec2 lod_uv = clamp(vUV, registers.uv_min, registers.uv_max);
	float b = textureLod(uLOD, lod_uv, 0.0).x;
	float lod = registers.max_bias * b;
	float level = floor(lod);
	highp vec3 rgb = level_color(level);
	if (lod > level)
		rgb = mix(rgb, level_color(level + 1.0), lod - level);
#if defined(HDR)
	/* The trilinear resolve interpolates the 8-bit source, producing
	 * sub-8-bit precision that 10-bit output preserves - so no debanding is
	 * needed (or wanted) here; just encode. */
	if (HDR_LINEAR_OUT != 0)
	{
		FragColor = vec4(sdr_to_linear(max(rgb, vec3(0.0)), registers.sdr_eotf), 1.0);
	}
	else
	{
		FragColor = vec4(encode_hdr_output(rgb, registers.paper_white_nits, registers.peak_nits,
		                                   registers.expand_gamut, registers.shoulder,
		                                   registers.sdr_eotf, registers.src_primaries,
		                                   registers.black_pq, registers.to_panel,
		                                   registers.scrgb), 1.0);
	}
#else
	rgb = psx_display_color(rgb, COLOR_MODE);
	FragColor = vec4(sdr_apply_src_primaries(rgb, registers.sdr_eotf,
	                                         registers.src_primaries), 1.0);
#endif
}

