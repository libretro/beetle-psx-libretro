/* The core on a Direct3D 9 device, through the frontend's device
 * (libretro_d3d9.h). The plan is in rhi/D3D_BACKENDS.md: Direct3D 9 has
 * shader model 3, with no integers, no texel fetches and no compute, so
 * the Vulkan renderer's shaders cannot run on it and this is a renderer
 * of its own.
 *
 * How far it has come: VRAM is on the device and the device makes the
 * frame, but the software rasterizer still draws.
 *
 *  - The VRAM texture, 1024x512 in A1R5G5B5, holds VRAM's words as they
 *    lie. It follows the software rasterizer's VRAM: the emulated GPU
 *    notes the rows each command writes (GPU_TakeWrittenRows), and a
 *    frame brings those rows' blocks over.
 *  - The picture, VRAM as colours at the internal resolution, is a render
 *    target; the marked blocks are drawn into it from the VRAM texture.
 *    This is what the drawing commands are to draw into themselves; until
 *    they do, a higher internal resolution shows the same pixels larger.
 *  - The frame is drawn from the picture, or for a 24 bit display from
 *    the VRAM texture's words, into the frame texture of this sync index,
 *    laid out as the OpenGL renderer lays it out (rhi_display_rect.h).
 *
 * rhi_type stays RHI_SOFTWARE meanwhile, and rhi_intf.c hands this file
 * what a renderer needs of the display registers.
 *
 * The interface's rules, all of which the test host counts breaches of
 * (tools/d3dhost/d3d9host.c):
 *  - the device is touched only between lock_context and unlock_context,
 *    and is never held across video_refresh or the return from retro_run;
 *    nothing here relies on a state from before the device was taken:
 *    every draw sets all it needs;
 *  - wait_sync_index is called before a frame's texture is written, and
 *    never with the device held;
 *  - there is one frame texture for each index the mask has;
 *  - context_destroy leaves nothing of the core's on the device, so the
 *    frontend can reset it.
 *
 * Nothing is made in play: every texture, shader and declaration is made
 * at context_reset.
 *
 * C89. */
#if defined(HAVE_D3D9)

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <libretro_d3d9.h>

#include "libretro_cbs.h"
#include "libretro_options.h"
#include "beetle_psx_globals.h"
#include "mednafen/mednafen.h"
#include "mednafen/psx/gpu.h"
#include "rhi_intf.h"
#include "rhi_resolution.h"
#include "rhi_display_rect.h"
#include "rhi_lib_d3d9.h"

#include "shaders_d3d9/prebuilt/d3d9_shaders.inc"

extern retro_log_printf_t log_cb;
extern enum dither_mode psx_gpu_dither_mode;

#define RHI_D3D9_SYNC_INDICES 32
#define RHI_D3D9_VRAM_W       1024
#define RHI_D3D9_VRAM_H       512
/* A marked block: 32 pixels wide, 16 high */
#define RHI_D3D9_BLOCK_ROWS   (RHI_D3D9_VRAM_H / 16)

struct rhi_d3d9_vertex { float vx_x, vx_y, vx_u, vx_v; };
/* A drawn primitive's vertex: a place in VRAM, in its own pixels, and the
 * command's colour (D3DCOLOR's red is the PlayStation's). */
struct rhi_d3d9_draw_vertex { float dv_x, dv_y; D3DCOLOR dv_color; };

/* What the device is to do to the picture before the next frame, in the
 * order the GPU's commands came: rows to bring over from the software
 * rasterizer's VRAM, or triangles to draw. */
enum { RHI_D3D9_OP_ROWS, RHI_D3D9_OP_TRIANGLES, RHI_D3D9_OP_NONE };
struct rhi_d3d9_op
{
   uint8_t  op_kind;
   uint8_t  op_mask_bit;              /* triangles: the mask bit they set */
   /* rows: op_y0 to op_y1, the whole width. Triangles: what they are
    * clipped to, the last column and row not included. */
   uint16_t op_x0, op_y0, op_x1, op_y1;
   uint32_t op_first_vertex, op_vertices;
};
#define RHI_D3D9_MAX_OPS      4096
#define RHI_D3D9_MAX_VERTICES 49152
static struct rhi_d3d9_op          rhi_d3d9_ops[RHI_D3D9_MAX_OPS];
static struct rhi_d3d9_draw_vertex rhi_d3d9_draw_vertices[RHI_D3D9_MAX_VERTICES];

static struct
{
   const struct retro_hw_render_interface_d3d9 *d3d9_iface;
   IDirect3DDevice9  *d3d9_device;

   /* The frame textures, one for each sync index, all the largest frame's
    * size: a frame shows its own part of one. */
   IDirect3DTexture9 *d3d9_frame[RHI_D3D9_SYNC_INDICES];
   unsigned           d3d9_shown_width, d3d9_shown_height;

   /* VRAM's words: the copy written here, and the one the device samples */
   IDirect3DTexture9 *d3d9_vram_staged;
   IDirect3DTexture9 *d3d9_vram;
   /* VRAM as colours, d3d9_scale times the size */
   IDirect3DTexture9 *d3d9_picture;

   IDirect3DVertexDeclaration9 *d3d9_rect_decl, *d3d9_draw_decl;
   IDirect3DVertexShader9      *d3d9_vs_rect, *d3d9_vs_color;
   IDirect3DPixelShader9       *d3d9_ps_copy, *d3d9_ps_vram, *d3d9_ps_scan24, *d3d9_ps_draw;

   /* The internal resolution the textures are made for, and the one the
    * option asks for */
   unsigned d3d9_scale, d3d9_scale_wanted;

   /* Where VRAM has been written since it was last brought over: a bit
    * for each 32 pixel column of each 16 pixel row of blocks */
   uint32_t d3d9_marked[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_any_marked;

   /* The list of what to do to the picture (rhi_d3d9_ops), and the rows
    * something in it accounts for. d3d9_picture_whole: the list is not to
    * be gone by, and every marked block is brought over instead. */
   unsigned d3d9_op_count, d3d9_draw_vertex_count;
   uint8_t  d3d9_rows_listed[RHI_D3D9_VRAM_H];
   bool     d3d9_picture_whole;
   /* A quad's second and third vertex, the first two of its second
    * triangle */
   struct rhi_d3d9_draw_vertex d3d9_quad_vertex[2];
   bool     d3d9_quad_taken;

   /* The display */
   struct rhi_display_layout d3d9_layout;
   uint32_t d3d9_display_x, d3d9_display_y;
   bool     d3d9_display_24bpp, d3d9_display_off;
   /* What the frontend was last told the frame's size is */
   unsigned d3d9_told_width, d3d9_told_height;
} rhi_d3d9;

static struct retro_hw_render_callback rhi_d3d9_hw_render;

/* ---- options ---- */

static int rhi_d3d9_option_int(const char *key, int otherwise)
{
   struct retro_variable var;
   var.key   = key;
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      return atoi(var.value);
   return otherwise;
}

/* The internal resolution: a power of two, so that VRAM's texture can
 * wrap on a device that wraps only those. */
static unsigned rhi_d3d9_requested_scale(void)
{
   const unsigned asked = psx_requested_resolution(environ_cb);
   unsigned scale = 1;
   while (scale * 2 <= asked && scale < 16)
      scale *= 2;
   return scale;
}

void rhi_d3d9_refresh_variables(void)
{
   struct rhi_display_layout *l = &rhi_d3d9.d3d9_layout;
   struct retro_variable var;
   int      crop = 1, offset;
   unsigned image_crop = 0;
   int      initial, last, initial_pal, last_pal;

   var.key   = BEETLE_OPT(crop_overscan);
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "disabled"))
         crop = 0;
      else if (!strcmp(var.value, "smart"))
         crop = 2;
   }
   var.key   = BEETLE_OPT(image_crop);
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && strcmp(var.value, "disabled"))
      image_crop = (unsigned)atoi(var.value);
   offset      = rhi_d3d9_option_int(BEETLE_OPT(image_offset_cycles), 0);
   initial     = rhi_d3d9_option_int(BEETLE_OPT(initial_scanline), 0);
   last        = rhi_d3d9_option_int(BEETLE_OPT(last_scanline), 239);
   initial_pal = rhi_d3d9_option_int(BEETLE_OPT(initial_scanline_pal), 0);
   last_pal    = rhi_d3d9_option_int(BEETLE_OPT(last_scanline_pal), 287);
   rhi_common_patch_crop(&crop, &offset, &image_crop, &initial, &last, &initial_pal, &last_pal);

   l->layout_crop_overscan        = crop;
   l->layout_image_offset_cycles  = offset;
   l->layout_image_crop           = image_crop;
   l->layout_initial_scanline     = initial;
   l->layout_last_scanline        = last;
   l->layout_initial_scanline_pal = initial_pal;
   l->layout_last_scanline_pal    = last_pal;

   rhi_d3d9.d3d9_scale_wanted = rhi_d3d9_requested_scale();
}

void rhi_d3d9_get_system_av_info(struct retro_system_av_info *info)
{
   const struct rhi_display_layout *l = &rhi_d3d9.d3d9_layout;
   const unsigned scale = rhi_d3d9.d3d9_scale_wanted ? rhi_d3d9.d3d9_scale_wanted : 1;
   memset(info, 0, sizeof(*info));
   info->geometry.base_width   = MEDNAFEN_CORE_GEOMETRY_BASE_W;
   info->geometry.base_height  = MEDNAFEN_CORE_GEOMETRY_BASE_H;
   info->geometry.max_width    = MEDNAFEN_CORE_GEOMETRY_MAX_W * scale;
   info->geometry.max_height   = MEDNAFEN_CORE_GEOMETRY_MAX_H * scale;
   info->geometry.aspect_ratio = rhi_common_get_aspect_ratio(content_is_pal, l->layout_crop_overscan,
         content_is_pal ? l->layout_initial_scanline_pal : l->layout_initial_scanline,
         content_is_pal ? l->layout_last_scanline_pal : l->layout_last_scanline,
         aspect_ratio_setting, false, widescreen_hack, widescreen_hack_aspect_ratio_setting);
   info->timing.fps            = rhi_common_get_timing_fps();
   info->timing.sample_rate    = rhi_common_get_sample_rate();
}

/* ---- the display registers ---- */

void rhi_d3d9_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart)
{
   rhi_d3d9.d3d9_display_x = xstart;
   rhi_d3d9.d3d9_display_y = ystart;
}

void rhi_d3d9_set_horizontal_display_range(uint16_t x1, uint16_t x2)
{
   rhi_d3d9.d3d9_layout.layout_hrange[0] = x1;
   rhi_d3d9.d3d9_layout.layout_hrange[1] = x2;
}

void rhi_d3d9_set_vertical_display_range(uint16_t y1, uint16_t y2)
{
   rhi_d3d9.d3d9_layout.layout_vrange[0] = y1;
   rhi_d3d9.d3d9_layout.layout_vrange[1] = y2;
}

void rhi_d3d9_set_display_mode(bool depth_24bpp, bool is_pal, bool is_480i, int width_mode)
{
   rhi_d3d9.d3d9_display_24bpp          = depth_24bpp;
   rhi_d3d9.d3d9_layout.layout_is_pal   = is_pal;
   rhi_d3d9.d3d9_layout.layout_is_480i  = is_480i;
   rhi_d3d9.d3d9_layout.layout_width_mode = width_mode;
}

void rhi_d3d9_toggle_display(bool status)
{
   rhi_d3d9.d3d9_display_off = status;
}

/* ---- where VRAM was written ---- */

static void rhi_d3d9_mark_all(void)
{
   memset(rhi_d3d9.d3d9_marked, 0xff, sizeof(rhi_d3d9.d3d9_marked));
   rhi_d3d9.d3d9_any_marked        = true;
   /* (and the picture is made of all of it, whatever was listed) */
   rhi_d3d9.d3d9_picture_whole     = true;
   rhi_d3d9.d3d9_op_count          = 0;
   rhi_d3d9.d3d9_draw_vertex_count = 0;
   rhi_d3d9.d3d9_quad_taken        = false;
}

/* A place in the list, or NULL when it is full: then the list is given
 * up and all of VRAM comes over, which is the same picture. */
static struct rhi_d3d9_op *rhi_d3d9_new_op(unsigned vertices)
{
   if (rhi_d3d9.d3d9_picture_whole)
      return NULL;
   if (     rhi_d3d9.d3d9_op_count >= RHI_D3D9_MAX_OPS
         || rhi_d3d9.d3d9_draw_vertex_count + vertices > RHI_D3D9_MAX_VERTICES)
   {
      rhi_d3d9_mark_all();
      return NULL;
   }
   return &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count++];
}

/* Rows @y to @y + @height, past the last row round to the first, were
 * written by the software rasterizer alone: the picture takes them from
 * its VRAM. */
static void rhi_d3d9_list_rows(unsigned y, unsigned height)
{
   struct rhi_d3d9_op *op;
   unsigned row;
   if (!height)
      return;
   y &= RHI_D3D9_VRAM_H - 1;
   if (y + height > RHI_D3D9_VRAM_H)
   {
      rhi_d3d9_list_rows(0, y + height - RHI_D3D9_VRAM_H);
      height = RHI_D3D9_VRAM_H - y;
   }
   for (row = y; row < y + height; row++)
      rhi_d3d9.d3d9_rows_listed[row] = 1;
   /* (a run of draws the device does not do yet is one entry) */
   if (rhi_d3d9.d3d9_op_count)
   {
      op = &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count - 1];
      if (op->op_kind == RHI_D3D9_OP_ROWS && op->op_y0 <= y && op->op_y1 >= y + height)
         return;
   }
   if (!(op = rhi_d3d9_new_op(0)))
      return;
   op->op_kind = RHI_D3D9_OP_ROWS;
   op->op_y0   = (uint16_t)y;
   op->op_y1   = (uint16_t)(y + height);
}

/* Triangles of @count vertices, clipped to (x0, y0)-(x1, y1) with the
 * last column and row included, as the GPU's drawing area is given. The
 * vertices' place comes back, or NULL. */
static struct rhi_d3d9_draw_vertex *rhi_d3d9_list_triangles(unsigned count,
      int x0, int y0, int x1, int y1, bool mask_bit)
{
   struct rhi_d3d9_draw_vertex *vertices;
   struct rhi_d3d9_op *op = NULL;
   int row;
   for (row = y0; row <= y1; row++)
      rhi_d3d9.d3d9_rows_listed[row & (RHI_D3D9_VRAM_H - 1)] = 1;
   if (rhi_d3d9.d3d9_op_count && !rhi_d3d9.d3d9_picture_whole)
   {
      op = &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count - 1];
      if (     op->op_kind != RHI_D3D9_OP_TRIANGLES
            || op->op_mask_bit != (uint8_t)mask_bit
            || op->op_x0 != x0 || op->op_y0 != y0 || op->op_x1 != x1 + 1 || op->op_y1 != y1 + 1
            || rhi_d3d9.d3d9_draw_vertex_count + count > RHI_D3D9_MAX_VERTICES)
         op = NULL;
   }
   if (!op)
   {
      if (!(op = rhi_d3d9_new_op(count)))
         return NULL;
      op->op_kind         = RHI_D3D9_OP_TRIANGLES;
      op->op_mask_bit     = (uint8_t)mask_bit;
      op->op_x0           = (uint16_t)x0;
      op->op_y0           = (uint16_t)y0;
      op->op_x1           = (uint16_t)(x1 + 1);
      op->op_y1           = (uint16_t)(y1 + 1);
      op->op_first_vertex = rhi_d3d9.d3d9_draw_vertex_count;
      op->op_vertices     = 0;
   }
   vertices = &rhi_d3d9_draw_vertices[rhi_d3d9.d3d9_draw_vertex_count];
   op->op_vertices                 += count;
   rhi_d3d9.d3d9_draw_vertex_count += count;
   return vertices;
}

/* A vertex word: 11 bits and their sign for each of x and y. */
static void rhi_d3d9_vertex_place(const PS_GPU *g, uint32_t word, uint32_t color,
      struct rhi_d3d9_draw_vertex *vertex)
{
   const int x = ((int)((word & 0x7ff) ^ 0x400) - 0x400) + g->OffsX;
   const int y = ((int)(((word >> 16) & 0x7ff) ^ 0x400) - 0x400) + g->OffsY;
   vertex->dv_x     = (float)x;
   vertex->dv_y     = (float)y;
   vertex->dv_color = 0xff000000ul | ((color & 0xff) << 16) | (color & 0xff00) | ((color >> 16) & 0xff);
}

/* The GPU draws no triangle 1024 or more wide or 512 or more high. */
static bool rhi_d3d9_triangle_drawn(const struct rhi_d3d9_draw_vertex *v)
{
   unsigned a, b;
   for (a = 0; a < 3; a++)
      for (b = a + 1; b < 3; b++)
      {
         const float dx = v[a].dv_x - v[b].dv_x, dy = v[a].dv_y - v[b].dv_y;
         if (dx >= 1024.0f || dx <= -1024.0f || dy >= 512.0f || dy <= -512.0f)
            return false;
      }
   return true;
}

/* What the device draws itself: a polygon of one colour or shaded, not
 * textured, not blended with what is there, not tested against the mask
 * bit, not dithered, and not in a field's lines only. */
static bool rhi_d3d9_polygon_taken(const PS_GPU *g, uint32_t cc)
{
   return   (cc & 0xe0) == 0x20
         && !(cc & 0x06)
         && !g->MaskEvalAND
         && !((cc & 0x10) && g->dtd && psx_gpu_dither_mode != DITHER_OFF)
         && (g->DisplayMode & 0x24) != 0x24
         /* (rows past the last are the first ones again to the GPU) */
         && g->ClipY1 < RHI_D3D9_VRAM_H;
}

/* Every command that writes VRAM, before the software rasterizer runs it
 * (GPU_WatchCommands). The rasterizer runs them all; here goes into the
 * list what the picture is to have of each. */
static void rhi_d3d9_command(const PS_GPU *g, uint32_t cc, bool cont, const uint32_t *cb)
{
   if (!cb)
      /* (a loaded state's VRAM: nothing listed before it counts) */
      rhi_d3d9_mark_all();
   else if (cont || (cc >= 0x20 && cc <= 0x7f))
   {
      const bool clipped_away = g->ClipX1 < g->ClipX0 || g->ClipY1 < g->ClipY0;
      if (clipped_away)
         return;
      if ((cont && (cc & 0xe0) == 0x20) ? rhi_d3d9.d3d9_quad_taken : rhi_d3d9_polygon_taken(g, cc))
      {
         struct rhi_d3d9_draw_vertex triangle[3], *listed;
         const bool shaded = (cc & 0x10) != 0;
         uint32_t   color;
         unsigned   v = 0;
         if (cont)
         {
            triangle[0] = rhi_d3d9.d3d9_quad_vertex[0];
            triangle[1] = rhi_d3d9.d3d9_quad_vertex[1];
            v           = 2;
            color       = triangle[0].dv_color;
            if (shaded)
               color = *cb++;
            else
               /* (already a D3DCOLOR) */
               color = ((color >> 16) & 0xff) | (color & 0xff00) | ((color & 0xff) << 16);
            rhi_d3d9_vertex_place(g, *cb, color, &triangle[2]);
         }
         else
         {
            color = *cb++;
            for (; v < 3; v++)
            {
               if (v && shaded)
                  color = *cb++;
               rhi_d3d9_vertex_place(g, *cb++, color, &triangle[v]);
            }
         }
         /* (a quad is two triangles, each drawn or not by itself) */
         rhi_d3d9.d3d9_quad_taken     = (cc & 0x08) && !cont;
         rhi_d3d9.d3d9_quad_vertex[0] = triangle[1];
         rhi_d3d9.d3d9_quad_vertex[1] = triangle[2];
         if (     rhi_d3d9_triangle_drawn(triangle)
               && (listed = rhi_d3d9_list_triangles(3, g->ClipX0, g->ClipY0, g->ClipX1, g->ClipY1,
                     g->MaskSetOR != 0)))
            memcpy(listed, triangle, sizeof(triangle));
         return;
      }
      rhi_d3d9.d3d9_quad_taken = false;
      rhi_d3d9_list_rows((unsigned)g->ClipY0, (unsigned)(g->ClipY1 - g->ClipY0 + 1));
   }
   else if (cc == 0x02)
   {
      /* A fill: 16 pixel columns, no clipping, no mask bit. */
      const unsigned x      = cb[1] & 0x3f0;
      const unsigned y      = (cb[1] >> 16) & 0x1ff;
      const unsigned width  = ((cb[2] & 0x3ff) + 0xf) & ~0xfu;
      const unsigned height = (cb[2] >> 16) & 0x1ff;
      struct rhi_d3d9_draw_vertex *listed;
      if (!width || !height)
         return;
      if (     x + width <= RHI_D3D9_VRAM_W && y + height <= RHI_D3D9_VRAM_H
            && (g->DisplayMode & 0x24) != 0x24
            && (listed = rhi_d3d9_list_triangles(6, 0, 0, RHI_D3D9_VRAM_W - 1, RHI_D3D9_VRAM_H - 1, false)))
      {
         const D3DCOLOR color = 0xff000000ul | ((cb[0] & 0xff) << 16) | (cb[0] & 0xff00) | ((cb[0] >> 16) & 0xff);
         const float x0 = (float)x, y0 = (float)y, x1 = (float)(x + width), y1 = (float)(y + height);
         listed[0].dv_x = x0; listed[0].dv_y = y0;
         listed[1].dv_x = x1; listed[1].dv_y = y0;
         listed[2].dv_x = x0; listed[2].dv_y = y1;
         listed[3].dv_x = x1; listed[3].dv_y = y0;
         listed[4].dv_x = x1; listed[4].dv_y = y1;
         listed[5].dv_x = x0; listed[5].dv_y = y1;
         for (cc = 0; cc < 6; cc++)
            listed[cc].dv_color = color;
         return;
      }
      rhi_d3d9_list_rows(y, height);
   }
   else if (cc >= 0x80 && cc <= 0x9f)
   {
      const unsigned height = (cb[3] >> 16) & 0x1ff;
      rhi_d3d9_list_rows((cb[2] >> 16) & 0x1ff, height ? height : RHI_D3D9_VRAM_H);
   }
   else if (cc >= 0xa0 && cc <= 0xbf)
   {
      const unsigned height = (cb[2] >> 16) & 0x1ff;
      rhi_d3d9_list_rows((cb[1] >> 16) & 0x1ff, height ? height : RHI_D3D9_VRAM_H);
   }
}

/* The rows the emulated GPU says were written since the last frame
 * (GPU_TakeWrittenRows): their blocks go into the VRAM texture, the whole
 * width, since a row is all that is known. A row nothing in the list
 * accounts for - a savestate's, a transfer's whose words came after its
 * command - is listed now. */
static void rhi_d3d9_mark_written_rows(void)
{
   uint8_t  rows[RHI_D3D9_VRAM_H];
   unsigned y, first;
   if (GPU_TakeWrittenRows(rows))
   {
      for (y = 0; y < RHI_D3D9_VRAM_H; y++)
         if (rows[y])
         {
            rhi_d3d9.d3d9_marked[y >> 4] = 0xfffffffful;
            rhi_d3d9.d3d9_any_marked     = true;
         }
      for (y = 0; y < RHI_D3D9_VRAM_H; y = first + 1)
      {
         for (first = y; first < RHI_D3D9_VRAM_H && rows[first] && !rhi_d3d9.d3d9_rows_listed[first]; first++)
            ;
         if (first > y)
            rhi_d3d9_list_rows(y, first - y);
      }
   }
   memset(rhi_d3d9.d3d9_rows_listed, 0, sizeof(rhi_d3d9.d3d9_rows_listed));
}

/* ---- the device ---- */

#define RHI_D3D9_RELEASE(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

/* With the device held. */
static void rhi_d3d9_release_all(void)
{
   unsigned i;
   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_frame[i]);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vram_staged);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vram);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_picture);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_rect_decl);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vs_rect);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_copy);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_vram);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_scan24);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_draw_decl);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vs_color);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_draw);
   rhi_d3d9.d3d9_scale = 0;
}

/* With the device held: everything the renderer has on it, at the
 * internal resolution asked for or the largest the device's textures
 * allow. */
static bool rhi_d3d9_make_all(void)
{
   static const D3DVERTEXELEMENT9 rect_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      D3DDECL_END()
   };
   static const D3DVERTEXELEMENT9 draw_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT2,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 8, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
      D3DDECL_END()
   };
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned mask = rhi_d3d9.d3d9_iface->get_sync_index_mask(rhi_d3d9.d3d9_iface->handle);
   unsigned scale = rhi_d3d9.d3d9_scale_wanted ? rhi_d3d9.d3d9_scale_wanted : 1;
   D3DCAPS9 caps;
   unsigned i;

   rhi_d3d9.d3d9_iface->set_texture(rhi_d3d9.d3d9_iface->handle, NULL);
   rhi_d3d9_release_all();

   if (FAILED(IDirect3DDevice9_GetDeviceCaps(device, &caps))
         || caps.PixelShaderVersion < D3DPS_VERSION(3, 0)
         || caps.VertexShaderVersion < D3DVS_VERSION(3, 0))
   {
      if (log_cb)
         log_cb(RETRO_LOG_ERROR, "[D3D9] shader model 3 is needed\n");
      return false;
   }
   while (scale > 1 && (RHI_D3D9_VRAM_W * scale > caps.MaxTextureWidth
            || RHI_D3D9_VRAM_H * scale > caps.MaxTextureHeight))
      scale /= 2;

   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
      if ((mask & (1ul << i)) && FAILED(IDirect3DDevice9_CreateTexture(device,
                  MEDNAFEN_CORE_GEOMETRY_MAX_W * scale, MEDNAFEN_CORE_GEOMETRY_MAX_H * scale, 1,
                  D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_frame[i], NULL)))
         goto failed;
   if (     FAILED(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_SYSTEMMEM, &rhi_d3d9.d3d9_vram_staged, NULL))
         || FAILED(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_vram, NULL))
         || FAILED(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W * scale, RHI_D3D9_VRAM_H * scale, 1,
               D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_picture, NULL))
         || FAILED(IDirect3DDevice9_CreateVertexDeclaration(device, rect_elements, &rhi_d3d9.d3d9_rect_decl))
         || FAILED(IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_code_vs_rect, &rhi_d3d9.d3d9_vs_rect))
         || FAILED(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_copy, &rhi_d3d9.d3d9_ps_copy))
         || FAILED(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_vram, &rhi_d3d9.d3d9_ps_vram))
         || FAILED(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_scan24, &rhi_d3d9.d3d9_ps_scan24))
         || FAILED(IDirect3DDevice9_CreateVertexDeclaration(device, draw_elements, &rhi_d3d9.d3d9_draw_decl))
         || FAILED(IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_code_vs_color, &rhi_d3d9.d3d9_vs_color))
         || FAILED(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_draw, &rhi_d3d9.d3d9_ps_draw)))
      goto failed;

   rhi_d3d9.d3d9_scale = scale;
   /* All of VRAM is to come over. */
   rhi_d3d9_mark_all();
   return true;

failed:
   if (log_cb)
      log_cb(RETRO_LOG_ERROR, "[D3D9] the renderer's textures and shaders could not be made\n");
   rhi_d3d9_release_all();
   return false;
}

static void rhi_d3d9_context_reset(void)
{
   const struct retro_hw_render_interface_d3d9 *iface = NULL;

   rhi_d3d9.d3d9_iface  = NULL;
   rhi_d3d9.d3d9_device = NULL;
   if (     !environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface)
         || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D9
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D9_VERSION
         || !iface->device)
   {
      if (log_cb)
         log_cb(RETRO_LOG_ERROR, "[D3D9] the frontend gave no Direct3D 9 interface\n");
      return;
   }
   rhi_d3d9.d3d9_iface  = iface;
   rhi_d3d9.d3d9_device = iface->device;
   if (!rhi_d3d9.d3d9_scale_wanted)
      rhi_d3d9_refresh_variables();

   iface->lock_context(iface->handle);
   rhi_d3d9_make_all();
   iface->unlock_context(iface->handle);
}

static void rhi_d3d9_context_destroy(void)
{
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   if (!iface)
      return;
   iface->lock_context(iface->handle);
   iface->set_texture(iface->handle, NULL);
   IDirect3DDevice9_SetTexture(rhi_d3d9.d3d9_device, 0, NULL);
   rhi_d3d9_release_all();
   iface->unlock_context(iface->handle);
   rhi_d3d9.d3d9_iface  = NULL;
   rhi_d3d9.d3d9_device = NULL;
}

bool rhi_d3d9_open(bool is_pal)
{
   memset(&rhi_d3d9, 0, sizeof(rhi_d3d9));
   /* (the registers' values at reset, until the game sets its own) */
   rhi_d3d9.d3d9_layout.layout_hrange[0]  = 0x200;
   rhi_d3d9.d3d9_layout.layout_hrange[1]  = 0xC00;
   rhi_d3d9.d3d9_layout.layout_vrange[0]  = 0x10;
   rhi_d3d9.d3d9_layout.layout_vrange[1]  = 0x100;
   rhi_d3d9.d3d9_layout.layout_width_mode = WIDTH_MODE_320;
   rhi_d3d9.d3d9_layout.layout_is_pal     = is_pal;
   rhi_d3d9.d3d9_display_off              = true;
   rhi_d3d9_refresh_variables();

   memset(&rhi_d3d9_hw_render, 0, sizeof(rhi_d3d9_hw_render));
   rhi_d3d9_hw_render.context_type    = RETRO_HW_CONTEXT_D3D9;
   rhi_d3d9_hw_render.version_major   = 9;
   rhi_d3d9_hw_render.version_minor   = 0;
   rhi_d3d9_hw_render.context_reset   = rhi_d3d9_context_reset;
   rhi_d3d9_hw_render.context_destroy = rhi_d3d9_context_destroy;
   rhi_d3d9_hw_render.cache_context   = false;
   if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &rhi_d3d9_hw_render))
      return false;
   GPU_WatchRows(true);
   GPU_WatchCommands(rhi_d3d9_command);
   return true;
}

/* ---- drawing ---- */

/* The state every draw here has: one rectangle, a texture sampled point
 * by point, nothing blended, tested or culled. All of it is set, since
 * the device may come back from the frontend in any state. */
static void rhi_d3d9_begin(IDirect3DTexture9 *target, unsigned width, unsigned height,
      IDirect3DPixelShader9 *shader, IDirect3DTexture9 *texture, float texel_x, float texel_y)
{
   IDirect3DDevice9  *device = rhi_d3d9.d3d9_device;
   IDirect3DSurface9 *surface = NULL;
   D3DVIEWPORT9 viewport;
   float to_clip[4], texel[4];

   if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(target, 0, &surface)) && surface)
   {
      IDirect3DDevice9_SetRenderTarget(device, 0, surface);
      IDirect3DSurface9_Release(surface);
   }
   IDirect3DDevice9_SetDepthStencilSurface(device, NULL);
   viewport.X      = 0;
   viewport.Y      = 0;
   viewport.Width  = width;
   viewport.Height = height;
   viewport.MinZ   = 0.0f;
   viewport.MaxZ   = 1.0f;
   IDirect3DDevice9_SetViewport(device, &viewport);

   IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, D3DZB_FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ZWRITEENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_STENCILENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHATESTENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_FILLMODE, D3DFILL_SOLID);
   IDirect3DDevice9_SetRenderState(device, D3DRS_COLORWRITEENABLE, 0xf);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SRGBWRITEENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CLIPPLANEENABLE, 0);

   IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)texture);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_SRGBTEXTURE, FALSE);

   IDirect3DDevice9_SetVertexDeclaration(device, rhi_d3d9.d3d9_rect_decl);
   IDirect3DDevice9_SetVertexShader(device, rhi_d3d9.d3d9_vs_rect);
   IDirect3DDevice9_SetPixelShader(device, shader);
   /* (rect.vs.asm: pixels to clip space, Direct3D 9's half pixel included) */
   to_clip[0] = 2.0f / (float)width;
   to_clip[1] = -2.0f / (float)height;
   to_clip[2] = -1.0f - 1.0f / (float)width;
   to_clip[3] = 1.0f + 1.0f / (float)height;
   texel[0]   = texel_x;
   texel[1]   = texel_y;
   texel[2]   = 0.0f;
   texel[3]   = 0.0f;
   IDirect3DDevice9_SetVertexShaderConstantF(device, 0, to_clip, 1);
   IDirect3DDevice9_SetVertexShaderConstantF(device, 1, texel, 1);
}

/* The rectangle (x0, y0)-(x1, y1) of the target, in pixels, textured from
 * (u0, v0) to (u1, v1), in the units the begin's texel size is of. */
static void rhi_d3d9_rect(float x0, float y0, float x1, float y1,
      float u0, float v0, float u1, float v1)
{
   struct rhi_d3d9_vertex quad[4];
   quad[0].vx_x = x0; quad[0].vx_y = y0; quad[0].vx_u = u0; quad[0].vx_v = v0;
   quad[1].vx_x = x1; quad[1].vx_y = y0; quad[1].vx_u = u1; quad[1].vx_v = v0;
   quad[2].vx_x = x0; quad[2].vx_y = y1; quad[2].vx_u = u0; quad[2].vx_v = v1;
   quad[3].vx_x = x1; quad[3].vx_y = y1; quad[3].vx_u = u1; quad[3].vx_v = v1;
   IDirect3DDevice9_DrawPrimitiveUP(rhi_d3d9.d3d9_device, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
}

/* With the device held: the marked blocks of the software rasterizer's
 * VRAM go into the VRAM texture, and with @into_picture from there into
 * the picture. A run of marked blocks in a row is one rectangle. */
static void rhi_d3d9_bring_vram_over(const uint16_t *vram, bool into_picture)
{
   const float scale = (float)rhi_d3d9.d3d9_scale;
   unsigned row;
   bool begun = false;

   for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row++)
   {
      uint32_t columns = rhi_d3d9.d3d9_marked[row];
      unsigned first = 0;
      while (columns)
      {
         D3DLOCKED_RECT lock;
         RECT     rect;
         unsigned last, y;
         while (!(columns & (1ul << first)))
            first++;
         last = first;
         while (last < 31 && (columns & (1ul << (last + 1))))
            last++;
         rect.left   = (LONG)(first * 32);
         rect.right  = (LONG)((last + 1) * 32);
         rect.top    = (LONG)(row * 16);
         rect.bottom = (LONG)(row * 16 + 16);
         /* (locking a part of a system memory texture marks that part to
          * be sent, which is all UpdateTexture then sends) */
         if (SUCCEEDED(IDirect3DTexture9_LockRect(rhi_d3d9.d3d9_vram_staged, 0, &lock, &rect, 0)))
         {
            for (y = 0; y < 16; y++)
               memcpy((uint8_t *)lock.pBits + (size_t)y * (size_t)lock.Pitch,
                     vram + (size_t)(rect.top + (LONG)y) * RHI_D3D9_VRAM_W + (size_t)rect.left,
                     (size_t)(rect.right - rect.left) * 2);
            IDirect3DTexture9_UnlockRect(rhi_d3d9.d3d9_vram_staged, 0);
         }
         columns &= ~(((last == 31 ? 0ul : (1ul << (last + 1))) - 1) & ~((1ul << first) - 1));
         first = last + 1;
         if (first > 31)
            break;
      }
   }
   IDirect3DDevice9_UpdateTexture(rhi_d3d9.d3d9_device,
         (IDirect3DBaseTexture9 *)rhi_d3d9.d3d9_vram_staged,
         (IDirect3DBaseTexture9 *)rhi_d3d9.d3d9_vram);

   for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row++)
   {
      uint32_t columns = into_picture ? rhi_d3d9.d3d9_marked[row] : 0;
      unsigned first = 0;
      rhi_d3d9.d3d9_marked[row] = 0;
      while (columns)
      {
         unsigned last;
         float x0, x1, y0, y1;
         while (!(columns & (1ul << first)))
            first++;
         last = first;
         while (last < 31 && (columns & (1ul << (last + 1))))
            last++;
         if (!begun)
         {
            rhi_d3d9_begin(rhi_d3d9.d3d9_picture, RHI_D3D9_VRAM_W * rhi_d3d9.d3d9_scale,
                  RHI_D3D9_VRAM_H * rhi_d3d9.d3d9_scale, rhi_d3d9.d3d9_ps_vram, rhi_d3d9.d3d9_vram,
                  1.0f / RHI_D3D9_VRAM_W, 1.0f / RHI_D3D9_VRAM_H);
            begun = true;
         }
         x0 = (float)(first * 32);
         x1 = (float)((last + 1) * 32);
         y0 = (float)(row * 16);
         y1 = y0 + 16.0f;
         rhi_d3d9_rect(x0 * scale, y0 * scale, x1 * scale, y1 * scale, x0, y0, x1, y1);
         columns &= ~(((last == 31 ? 0ul : (1ul << (last + 1))) - 1) & ~((1ul << first) - 1));
         first = last + 1;
         if (first > 31)
            break;
      }
   }
   rhi_d3d9.d3d9_any_marked = false;
}

/* What a later entry brings over whole is not worth making: such entries
 * are left with no kind. The rows brought over later are kept as one
 * range, the entries gone through from the last. */
static void rhi_d3d9_drop_covered(void)
{
   unsigned covered_y0 = 0, covered_y1 = 0;
   unsigned i = rhi_d3d9.d3d9_op_count;
   while (i--)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      if (op->op_y0 >= covered_y0 && op->op_y1 <= covered_y1)
         op->op_kind = RHI_D3D9_OP_NONE;
      else if (op->op_kind == RHI_D3D9_OP_ROWS)
      {
         if (op->op_y0 <= covered_y1 && op->op_y1 >= covered_y0 && covered_y1 > covered_y0)
         {
            if (op->op_y0 < covered_y0)
               covered_y0 = op->op_y0;
            if (op->op_y1 > covered_y1)
               covered_y1 = op->op_y1;
         }
         else if ((unsigned)(op->op_y1 - op->op_y0) > covered_y1 - covered_y0)
         {
            covered_y0 = op->op_y0;
            covered_y1 = op->op_y1;
         }
      }
   }
}

/* With the device held and the VRAM texture brought up to date: the list
 * is gone through, and emptied. */
static void rhi_d3d9_run_list(void)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale  = rhi_d3d9.d3d9_scale;
   const unsigned width  = RHI_D3D9_VRAM_W * scale;
   const unsigned height = RHI_D3D9_VRAM_H * scale;
   int      kind = -1;
   unsigned i;

   rhi_d3d9_drop_covered();
   for (i = 0; i < rhi_d3d9.d3d9_op_count; i++)
   {
      const struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      if (op->op_kind == RHI_D3D9_OP_NONE)
         continue;
      if (op->op_kind == RHI_D3D9_OP_ROWS)
      {
         if (kind != RHI_D3D9_OP_ROWS)
            rhi_d3d9_begin(rhi_d3d9.d3d9_picture, width, height, rhi_d3d9.d3d9_ps_vram, rhi_d3d9.d3d9_vram,
                  1.0f / RHI_D3D9_VRAM_W, 1.0f / RHI_D3D9_VRAM_H);
         rhi_d3d9_rect(0.0f, (float)(op->op_y0 * scale), (float)width, (float)(op->op_y1 * scale),
               0.0f, (float)op->op_y0, (float)RHI_D3D9_VRAM_W, (float)op->op_y1);
      }
      else
      {
         float to_clip[4], mask_bit[4];
         RECT  clip;
         if (kind != RHI_D3D9_OP_TRIANGLES)
         {
            rhi_d3d9_begin(rhi_d3d9.d3d9_picture, width, height, rhi_d3d9.d3d9_ps_draw, NULL, 0.0f, 0.0f);
            IDirect3DDevice9_SetVertexDeclaration(device, rhi_d3d9.d3d9_draw_decl);
            IDirect3DDevice9_SetVertexShader(device, rhi_d3d9.d3d9_vs_color);
            IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, TRUE);
            /* (color.vs.asm: VRAM's pixels to clip space. The GPU draws
             * the pixels whose own coordinates are inside a primitive,
             * the top and left edges counted in. At 1x a pixel is tested
             * at those coordinates, its top left corner, which is where
             * Direct3D 9 has a pixel's coordinates anyway; at more, in
             * its middle, as the OpenGL renderer tests it.) */
            to_clip[0] = 2.0f / RHI_D3D9_VRAM_W;
            to_clip[1] = -2.0f / RHI_D3D9_VRAM_H;
            to_clip[2] = -1.0f - (scale > 1 ? 1.0f / (float)width : 0.0f);
            to_clip[3] = 1.0f + (scale > 1 ? 1.0f / (float)height : 0.0f);
            IDirect3DDevice9_SetVertexShaderConstantF(device, 0, to_clip, 1);
         }
         clip.left   = (LONG)(op->op_x0 * scale);
         clip.top    = (LONG)(op->op_y0 * scale);
         clip.right  = (LONG)(op->op_x1 * scale);
         clip.bottom = (LONG)(op->op_y1 * scale);
         IDirect3DDevice9_SetScissorRect(device, &clip);
         mask_bit[0] = mask_bit[1] = mask_bit[2] = 0.0f;
         mask_bit[3] = op->op_mask_bit ? 1.0f : 0.0f;
         IDirect3DDevice9_SetPixelShaderConstantF(device, 0, mask_bit, 1);
         IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, op->op_vertices / 3,
               &rhi_d3d9_draw_vertices[op->op_first_vertex], sizeof(rhi_d3d9_draw_vertices[0]));
      }
      kind = op->op_kind;
   }
   rhi_d3d9.d3d9_op_count          = 0;
   rhi_d3d9.d3d9_draw_vertex_count = 0;
}

/* With the device held: the frame, into @frame. Its size comes back in
 * @width and @height. */
static void rhi_d3d9_draw_frame(IDirect3DTexture9 *frame, unsigned *width, unsigned *height)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale = rhi_d3d9.d3d9_scale;
   const struct rhi_display_rect rect = rhi_display_rect_compute(&rhi_d3d9.d3d9_layout);
   unsigned frame_width  = rect.rect_width * scale;
   unsigned frame_height = rect.rect_height * scale;
   uint16_t shown_width, shown_height;
   float x0, y0, x1, y1;

   rhi_display_resolution(&rhi_d3d9.d3d9_layout, &shown_width, &shown_height);
   if (frame_width > MEDNAFEN_CORE_GEOMETRY_MAX_W * scale)
      frame_width = MEDNAFEN_CORE_GEOMETRY_MAX_W * scale;
   if (frame_height > MEDNAFEN_CORE_GEOMETRY_MAX_H * scale)
      frame_height = MEDNAFEN_CORE_GEOMETRY_MAX_H * scale;
   *width  = frame_width;
   *height = frame_height;

   /* Where the display lies in the frame: its left edge rect_x from the
    * frame's left, its bottom edge rect_y from the frame's bottom. */
   x0 = (float)rect.rect_x * (float)scale;
   x1 = x0 + (float)shown_width * (float)scale;
   y1 = (float)frame_height - (float)rect.rect_y * (float)scale;
   y0 = y1 - (float)shown_height * (float)scale;

   if (rhi_d3d9.d3d9_display_24bpp)
   {
      float where[4];
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_scan24, rhi_d3d9.d3d9_vram,
            1.0f, 1.0f);
      where[0] = (float)rhi_d3d9.d3d9_display_x;
      where[1] = (float)rhi_d3d9.d3d9_display_y;
      where[2] = 1.0f / RHI_D3D9_VRAM_W;
      where[3] = 1.0f / RHI_D3D9_VRAM_H;
      IDirect3DDevice9_SetPixelShaderConstantF(device, 0, where, 1);
   }
   else
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_copy, rhi_d3d9.d3d9_picture,
            1.0f / (float)(RHI_D3D9_VRAM_W * scale), 1.0f / (float)(RHI_D3D9_VRAM_H * scale));
   /* (what the display does not cover is black) */
   IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xff000000ul, 1.0f, 0);
   if (rhi_d3d9.d3d9_display_off || !shown_width || !shown_height)
      return;
   if (rhi_d3d9.d3d9_display_24bpp)
      rhi_d3d9_rect(x0, y0, x1, y1, 0.0f, 0.0f, (float)shown_width, (float)shown_height);
   else
   {
      const float u0 = (float)rhi_d3d9.d3d9_display_x * (float)scale;
      const float v0 = (float)rhi_d3d9.d3d9_display_y * (float)scale;
      rhi_d3d9_rect(x0, y0, x1, y1, u0, v0,
            u0 + (float)shown_width * (float)scale, v0 + (float)shown_height * (float)scale);
   }
}

/* The frontend hears of a frame size it has not been told. */
static void rhi_d3d9_tell_size(unsigned width, unsigned height)
{
   const struct rhi_display_layout *l = &rhi_d3d9.d3d9_layout;
   struct retro_game_geometry geometry;
   if (width == rhi_d3d9.d3d9_told_width && height == rhi_d3d9.d3d9_told_height)
      return;
   geometry.base_width   = MEDNAFEN_CORE_GEOMETRY_BASE_W;
   geometry.base_height  = MEDNAFEN_CORE_GEOMETRY_BASE_H;
   geometry.max_width    = MEDNAFEN_CORE_GEOMETRY_MAX_W * rhi_d3d9.d3d9_scale;
   geometry.max_height   = MEDNAFEN_CORE_GEOMETRY_MAX_H * rhi_d3d9.d3d9_scale;
   geometry.aspect_ratio = rhi_common_get_aspect_ratio(content_is_pal, l->layout_crop_overscan,
         content_is_pal ? l->layout_initial_scanline_pal : l->layout_initial_scanline,
         content_is_pal ? l->layout_last_scanline_pal : l->layout_last_scanline,
         aspect_ratio_setting, false, widescreen_hack, widescreen_hack_aspect_ratio_setting);
   psx_send_geometry(&geometry);
   rhi_d3d9.d3d9_told_width  = width;
   rhi_d3d9.d3d9_told_height = height;
}

/* The frame. @fb is the software rasterizer's own frame, which is not
 * shown; NULL says the display has not changed and the frontend repeats
 * the frame it has. */
void rhi_d3d9_finalize_frame(const void *fb, unsigned width,
      unsigned height, unsigned pitch)
{
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   IDirect3DTexture9 *frame;
   const uint16_t    *vram;
   unsigned           index, frame_width = 0, frame_height = 0;
   unsigned           transfer_y, transfer_height;
   bool               shown = false;

   (void)width; (void)height; (void)pitch;
   if (!fb || !iface || !rhi_d3d9.d3d9_scale)
   {
      video_cb(NULL, rhi_d3d9.d3d9_shown_width, rhi_d3d9.d3d9_shown_height, 0);
      return;
   }

   /* Another internal resolution: the frontend is told the new largest
    * frame, which makes it reset the context; one that does not gets its
    * textures made again here. */
   if (rhi_d3d9.d3d9_scale_wanted != rhi_d3d9.d3d9_scale)
   {
      struct retro_system_av_info info;
      rhi_d3d9_get_system_av_info(&info);
      psx_send_av_info(&info);
      iface = rhi_d3d9.d3d9_iface;
      if (!iface)
         return;
      if (rhi_d3d9.d3d9_scale_wanted != rhi_d3d9.d3d9_scale)
      {
         const unsigned wanted = rhi_d3d9.d3d9_scale_wanted;
         iface->lock_context(iface->handle);
         rhi_d3d9_make_all();
         iface->unlock_context(iface->handle);
         /* (the device's textures allow no more: this is not asked again) */
         if (rhi_d3d9.d3d9_scale && rhi_d3d9.d3d9_scale != wanted)
            rhi_d3d9.d3d9_scale_wanted = rhi_d3d9.d3d9_scale;
      }
      rhi_d3d9.d3d9_told_width = 0;
      if (!rhi_d3d9.d3d9_scale)
         return;
   }

   /* (the software rasterizer's VRAM, whole: this waits for its thread) */
   rhi_d3d9_mark_written_rows();
   vram  = rhi_d3d9.d3d9_any_marked ? GPU_get_vram() : NULL;
   index = iface->get_sync_index(iface->handle);
   /* (before the device is taken: the frontend needs it to finish) */
   iface->wait_sync_index(iface->handle);
   iface->lock_context(iface->handle);
   frame = index < RHI_D3D9_SYNC_INDICES ? rhi_d3d9.d3d9_frame[index] : NULL;
   if (frame && SUCCEEDED(IDirect3DDevice9_BeginScene(rhi_d3d9.d3d9_device)))
   {
      if (vram)
         rhi_d3d9_bring_vram_over(vram, rhi_d3d9.d3d9_picture_whole);
      rhi_d3d9.d3d9_picture_whole = false;
      rhi_d3d9_run_list();
      /* A transfer that goes on writes its rows before anything the next
       * list will have. */
      if (GPU_TransferRows(&transfer_y, &transfer_height))
         rhi_d3d9_list_rows(transfer_y, transfer_height);
      rhi_d3d9_draw_frame(frame, &frame_width, &frame_height);
      IDirect3DDevice9_EndScene(rhi_d3d9.d3d9_device);
      IDirect3DDevice9_SetTexture(rhi_d3d9.d3d9_device, 0, NULL);
      if (frame_width && frame_height)
      {
         iface->set_texture(iface->handle, frame);
         shown = true;
      }
   }
   iface->unlock_context(iface->handle);

   if (shown)
   {
      rhi_d3d9_tell_size(frame_width, frame_height);
      rhi_d3d9.d3d9_shown_width  = frame_width;
      rhi_d3d9.d3d9_shown_height = frame_height;
      video_cb(RETRO_HW_FRAME_BUFFER_VALID, frame_width, frame_height, 0);
   }
   else
      video_cb(NULL, rhi_d3d9.d3d9_shown_width, rhi_d3d9.d3d9_shown_height, 0);
}

#endif /* HAVE_D3D9 */
