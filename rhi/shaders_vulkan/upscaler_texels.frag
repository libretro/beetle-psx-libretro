#version 450
layout(location = 0) in highp vec3 vCurrent;
layout(location = 1) in highp vec3 vBefore;
layout(location = 2) in highp vec2 vUV;
layout(location = 3) flat in highp float vOrder;
layout(location = 4) flat in highp uvec4 vTexture;
layout(location = 0) out vec2 FragMotion;
layout(location = 1) out float FragDepth;
/* 1 where a translucent primitive is the last drawn */
layout(location = 2) out float FragTranslucent;

/* VRAM at native resolution */
layout(set = 0, binding = 0) uniform highp usampler2D uFramebuffer;

layout(push_constant, std430) uniform Registers
{
   layout(offset = 8) float translucent;
} registers;

uint vram(uvec2 at)
{
   return texelFetch(uFramebuffer, ivec2(at & uvec2(1023u, 511u)), 0).x & 0xffffu;
}

void main()
{
   /* From where it is to where it was, as DLSS, FSR and XeSS take it and
    * the frontend passes it on */
   highp vec2 motion = vBefore.xy / vBefore.z - vCurrent.xy / vCurrent.z;
   uint page         = vTexture.x;
   uint depth        = (page >> 19u) & 3u; /* 0 untextured, 1: 4 bpp, 2: 8, 3: 15 */
   float translucent = registers.translucent;

   if (depth != 0u)
   {
      uint shift  = 3u - depth;
      highp vec2 uvv = vUV;
      if ((page & (1u << 22u)) != 0u)
         uvv = clamp(uvv, vec2(vTexture.w & 255u, (vTexture.w >> 8u) & 255u),
               vec2((vTexture.w >> 16u) & 255u, vTexture.w >> 24u));
      uvec2 uv    = (uvec2(ivec2(uvv)) & uvec2(vTexture.z & 255u, (vTexture.z >> 8u) & 255u))
            | uvec2((vTexture.z >> 16u) & 255u, vTexture.z >> 24u);
      uint texel  = vram(uvec2(page & 1023u, (page >> 10u) & 511u) + uvec2(uv.x >> shift, uv.y));
      if (shift != 0u)
      {
         uint bpp = 16u >> shift;
         texel    = (texel >> (bpp * (uv.x & ((1u << shift) - 1u)))) & ((1u << bpp) - 1u);
         texel    = vram(uvec2((vTexture.y & 1023u) + texel, vTexture.y >> 16u));
      }
      /* see-through: what is behind it shows, and has the motion */
      if (texel == 0u)
         discard;
      /* the texels with bit 15 are the ones blended */
      if ((texel & 0x8000u) == 0u)
         translucent = 0.0;
   }

   /* (what stands still does so exactly) */
   FragMotion      = max(abs(motion.x), abs(motion.y)) < 1.0 / 512.0 ? vec2(0.0) : motion;
   /* PGXP's depth: a w of 1 is none */
   FragDepth       = vCurrent.z > 1.0001 ? vCurrent.z / (vCurrent.z + 512.0) : vOrder;
   FragTranslucent = translucent;
}
