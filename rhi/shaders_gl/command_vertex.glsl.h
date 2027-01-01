#include "shaders_common.h"

#undef command_vertex_name_
#if defined(FILTER_SABR) || defined(FILTER_XBR)
#define command_vertex_name_ command_vertex_xbr
#else
#define command_vertex_name_ command_vertex
#endif

static const char * command_vertex_name_ = GLSL_VERTEX(
// Vertex shader for rendering GPU draw commands in the framebuffer
layout(location = 0) in uvec4 position;
layout(location = 1) in uvec3 color;
layout(location = 2) in uvec4 fog;
layout(location = 3) in uvec2 texture_page;
layout(location = 4) in uvec2 texture_coord;
layout(location = 5) in uvec2 clut;
layout(location = 6) in uint texture_blend_mode;
layout(location = 7) in uint depth_shift;
layout(location = 8) in uint dither;
layout(location = 9) in uint semi_transparent;
layout(location = 10) in uvec4 texture_window;
layout(location = 11) in uvec4 texture_limits;
layout(location = 12) in uint framebuffer_feedback;
layout(location = 13) in uint palette_cached;
layout(location = 14) in uint native_flags;
layout(location = 15) in uvec2 native_uv;

out vec3 frag_shading_color;
flat out uvec2 frag_texture_page;
out vec2 smooth_texture_coord;
flat out uvec2 frag_clut;
flat out uint frag_texture_blend_mode;
flat out uint frag_depth_shift;
flat out uint frag_dither;
flat out uint frag_semi_transparent;
flat out uvec4 frag_texture_window;
flat out uvec4 frag_texture_limits;
flat out uint frag_framebuffer_feedback;
flat out uint frag_palette_cached;
flat out uint frag_native_flags;
)

#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
flat out uvec3 frag_color_origin;
flat out uvec3 frag_color_dx;
flat out uvec3 frag_color_dy;
flat out uvec4 frag_native_uv;
)
#endif

#if defined(FILTER_SABR) || defined(FILTER_XBR)
STRINGIZE(
out vec2 tc;
out vec4 xyp_1_2_3;
out vec4 xyp_6_7_8;
out vec4 xyp_11_12_13;
out vec4 xyp_16_17_18;
out vec4 xyp_21_22_23;
out vec4 xyp_5_10_15;
out vec4 xyp_9_14_9;
)
#endif
STRINGIZE(
void main() {
   vec4 vertex_position = uintBitsToFloat(position);
   if ((native_flags & 2u) != 0u) {
      ivec2 xy = ivec2(int(position.x << 16u) >> 16, int(position.x) >> 16);
      vertex_position = vec4(vec2(xy), uintBitsToFloat(position.z), 1.0);
   }
   vec2 pos = vertex_position.xy;
   // Match the PS1 integer pixel origin only for eligible native geometry.
   if ((native_flags & 12u) != 0u)
      pos += vec2(0.5);

   // Convert VRAM coordinates (0;1023, 0;511) into OpenGL coordinates
   // (-1;1, -1;1)
   float wpos = vertex_position.w;
   float xpos = (pos.x / 512.) - 1.0;
   float ypos = (pos.y / 256.) - 1.0;

   // position.z increases as the primitives near the camera so we
   // reverse the order to match the common GL convention
   float zpos = 1.0 - (vertex_position.z / 32768.);

   gl_Position.xyzw = vec4(xpos * wpos, ypos * wpos, zpos * wpos, wpos);
   //gl_Position.xyzw = vec4(xpos, ypos, zpos, 1.);

   // Glium doesn't support 'normalized' for now
   /* Already in 0..1+ scale (1.0 == 0xFF). May exceed 1.0 when the PGXP
   // precise-colour path supplies the GTE's pre-saturation value. */
   frag_shading_color = uintBitsToFloat(color);
   frag_native_flags = native_flags;
)
#if !defined(FILTER_SABR) && !defined(FILTER_XBR)
STRINGIZE(
   frag_native_uv = (native_flags & 2u) != 0u ?
         uvec4(position.yw, native_uv) : uvec4(native_uv, 0u, 0u);
   frag_color_origin = uvec3(0u);
   frag_color_dx = uvec3(0u);
   frag_color_dy = uvec3(0u);
   if ((native_flags & 1u) != 0u) {
      uvec3 low = uvec3(color.x, color.z, fog.y);
      uvec3 high = uvec3(color.y, fog.x, fog.z);
      frag_color_origin = low & 0xfffffu;
      frag_color_dx = (low >> 20u) | ((high & 0xffu) << 12u);
      frag_color_dy = high >> 8u;
      frag_shading_color = vec3(uvec3(fog.w, fog.w >> 8u,
            fog.w >> 16u) & 255u) / 255.0;
   }
)
#endif
STRINGIZE(

   // Flagged enhanced polygons use half-texel rounding, and so do those on
   // the console's pixels, where a pixel is at a texel, not between two.
   smooth_texture_coord = vec2(texture_coord) +
         vec2((native_flags & 24u) != 0u ? 0.5 : 0.001);
   // Outside native planes and lines, the word holds two signed UV offsets.
   if ((native_flags & 6u) == 0u && native_uv.x != 0u)
      smooth_texture_coord += vec2(ivec2(int(native_uv.x << 16u), int(native_uv.x)) >> 16) * (1.0 / 32768.0);

   frag_texture_page = texture_page;
   frag_clut = clut;
   frag_texture_blend_mode = texture_blend_mode;
   frag_depth_shift = depth_shift;
   frag_dither = dither;
   frag_semi_transparent = semi_transparent;
   frag_texture_window = texture_window;
   frag_texture_limits = texture_limits;
   // Lines are untextured: reuse their unused texture bounds for coverage.
   // This avoids adding a UV varying to the larger SABR/xBR interface.
   if ((native_flags & 4u) != 0u)
      frag_texture_limits.xy = native_uv;
   frag_framebuffer_feedback = framebuffer_feedback;
   frag_palette_cached = palette_cached;
)
#if defined(FILTER_SABR) || defined(FILTER_XBR)
STRINGIZE(
	tc = smooth_texture_coord.xy;
   xyp_1_2_3    = tc.xxxy + vec4(-1.,  0., 1., -2.);
   xyp_6_7_8    = tc.xxxy + vec4(-1.,  0., 1., -1.);
   xyp_11_12_13 = tc.xxxy + vec4(-1.,  0., 1.,  0.);
   xyp_16_17_18 = tc.xxxy + vec4(-1.,  0., 1.,  1.);
   xyp_21_22_23 = tc.xxxy + vec4(-1.,  0., 1.,  2.);
   xyp_5_10_15  = tc.xyyy + vec4(-2., -1., 0.,  1.);
   xyp_9_14_9   = tc.xyyy + vec4( 2., -1., 0.,  1.);
)
#endif
STRINGIZE(
}
);

#undef command_vertex_name_
