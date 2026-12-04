#version 450
precision highp float;
precision highp int;

layout(constant_id = 0) const bool CLAMP_FOOTPRINT = false;

layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(location = 0) in vec2 vUV;

layout(push_constant, std430) uniform Registers
{
   vec2 offset;
   vec2 range;
   vec2 inv_resolution;
   vec2 uv_min;
   vec2 uv_max;
} registers;

vec4 get_bias(vec3 c00, vec3 c01, vec3 c10, vec3 c11)
{
   // Measure the "energy" (variance) in the pixels.
   // If the pixels are all the same (2D content), use maximum bias, otherwise, taper off quickly back to 0 (edges)
   vec3 avg = 0.25 * (c00 + c01 + c10 + c11);
   float s00 = dot(c00 - avg, c00 - avg);
   float s01 = dot(c01 - avg, c01 - avg);
   float s10 = dot(c10 - avg, c10 - avg);
   float s11 = dot(c11 - avg, c11 - avg);
   // Clamp only the bias (alpha) to [0,1] - this is what fixed the 16F
   // over-smoothing: the bias is negative at edges and the accumulation
   // below (bias.a *= neighbour-average) relies on it staying in range.
   // The colour (rgb) is deliberately left unclamped now so additive
   // highlights (>1.0) survive the adaptive-smoothing path and still glow;
   // variance behaves sensibly with >1.0 (uniform-bright -> smooth,
   // bright-edge -> sharp), and colours are never negative.
   return vec4(avg, clamp(1.0 - log2(1000.0 * (s00 + s01 + s10 + s11) + 1.0), 0.0, 1.0));
}

vec4 get_bias(vec4 c00, vec4 c01, vec4 c10, vec4 c11)
{
   // Measure the "energy" (variance) in the pixels.
   // If the pixels are all the same (2D content), use maximum bias, otherwise, taper off quickly back to 0 (edges)
   float avg = 0.25 * (c00.a + c01.a + c10.a + c11.a);
   vec4 bias = get_bias(c00.rgb, c01.rgb, c10.rgb, c11.rgb);
   bias.a *= avg;
   return bias;
}

vec4 source_texel(ivec2 offset)
{
   /* A fractional mip can straddle the display edge. The atlas only
    * resolves the displayed pixels, so keep every tap in that region. */
   ivec2 size = textureSize(uTexture, 0);
   ivec2 lo = ivec2(floor(registers.uv_min * vec2(size)));
   ivec2 hi = ivec2(ceil(registers.uv_max * vec2(size))) - 1;
   ivec2 texel = 2 * ivec2(gl_FragCoord.xy) + offset;
   return texelFetch(uTexture, clamp(texel, lo, hi), 0);
}

void main()
{
   vec2 uv = vUV - 0.25 * registers.inv_resolution;
#define MIP_TEXEL(x, y) (CLAMP_FOOTPRINT ? source_texel(ivec2(x, y)) : textureLodOffset(uTexture, uv, 0.0, ivec2(x, y)))
#ifdef FIRST_PASS
   vec3 c00 = MIP_TEXEL(0, 0).rgb;
   vec3 c01 = MIP_TEXEL(0, 1).rgb;
   vec3 c10 = MIP_TEXEL(1, 0).rgb;
   vec3 c11 = MIP_TEXEL(1, 1).rgb;
   FragColor = get_bias(c00, c01, c10, c11);
#else
   vec4 c00 = MIP_TEXEL(0, 0);
   vec4 c01 = MIP_TEXEL(0, 1);
   vec4 c10 = MIP_TEXEL(1, 0);
   vec4 c11 = MIP_TEXEL(1, 1);
   FragColor = get_bias(c00, c01, c10, c11);
#endif
#undef MIP_TEXEL
}
