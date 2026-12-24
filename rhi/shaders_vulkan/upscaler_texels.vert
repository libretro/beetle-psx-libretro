#version 450
/* The temporal upscaler's motion vector pass (rhi_upscaler.c): a
 * primitive's triangles where it was drawn, in render pixels, each vertex
 * with the order it was drawn in (tested), its depth for the upscaler, how
 * far it moved from the frame before (the fragment shader hands over the
 * way back), and its texture, whose see-through
 * texels are not drawn. (upscaler_motion.vert/.frag, which do not look at
 * the texture, are what the prebuilt shader packs have.) */
layout(location = 0) in highp vec4 Position; /* x, y, order, depth */
layout(location = 1) in highp vec2 Motion;
layout(location = 2) in highp vec2 W;        /* PGXP's w, and the frame before's */
layout(location = 3) in highp uvec4 Texture; /* u v, page, clut, window */
layout(location = 4) in highp uint Limits;

/* Where it is and where it was, each times its w and with it: under
 * perspective neither goes evenly over the screen */
layout(location = 0) out highp vec3 vCurrent;
layout(location = 1) out highp vec3 vBefore;
layout(location = 2) out highp vec2 vUV;
layout(location = 3) flat out highp float vOrder;
layout(location = 4) flat out highp uvec4 vTexture; /* page, clut, window, limits */

layout(push_constant, std430) uniform Registers
{
   vec2 inv_resolution;
   /* as primitive.vert rasterizes at this scale */
   layout(offset = 16) vec2 offset;
} registers;

void main()
{
   gl_Position = vec4((Position.xy + registers.offset) * registers.inv_resolution * 2.0 - 1.0, Position.z, 1.0) * W.x;
   vCurrent    = vec3(Position.xy, 1.0) * W.x;
   vBefore     = vec3(Position.xy - Motion, 1.0) * W.y;
   /* bit 21: primitive.vert's half texel */
   vUV         = vec2(Texture.x & 0xffffu, Texture.x >> 16u) + vec2((Texture.y & (1u << 21u)) != 0u ? 0.5 : 0.0);
   vOrder      = Position.w;
   vTexture    = uvec4(Texture.yzw, Limits);
}
