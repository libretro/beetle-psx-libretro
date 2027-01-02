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
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <libretro_d3d9.h>

#include "libretro_cbs.h"
#include "libretro_options.h"
#include "beetle_psx_globals.h"
#include "mednafen/mednafen.h"
#include "mednafen/state.h"
#include "mednafen/psx/gpu.h"
#include "rhi_intf.h"
#include "pgxp/pgxp_main.h"
#if defined(TEXTURE_DUMPING_ENABLED)
#include "rhi_tt.h"
#endif
#include "rhi_resolution.h"
#include "rhi_display_rect.h"
#include "rhi_interpolation.h"
#include "rhi_pgxp_depth.h"
#include "rhi_lib_d3d9.h"

#include "shaders_d3d9/prebuilt/d3d9_shaders.inc"

extern retro_log_printf_t log_cb;
extern enum dither_mode psx_gpu_dither_mode;
extern enum psx_internal_color_mode_e psx_internal_color_mode;
extern int  psx_hdr_sdr_eotf;
extern bool psx_pgxp_depth_buffer;
extern bool psx_pgxp_depth_test;

#define RHI_D3D9_SYNC_INDICES 32
#define RHI_D3D9_VRAM_W       1024
#define RHI_D3D9_VRAM_H       512
/* A marked block: 32 pixels wide, 16 high */
#define RHI_D3D9_BLOCK_ROWS   (RHI_D3D9_VRAM_H / 16)

struct rhi_d3d9_vertex { float vx_x, vx_y, vx_u, vx_v; };
/* A drawn primitive's vertex: a place in VRAM, in its own pixels, its
 * depth (PGXP's over 65536), or 0 when it is not tested by that, the
 * command's colour (D3DCOLOR's red is the PlayStation's; alpha says the
 * pixels are dithered), and for a texture (rhi/shaders_d3d9/draw.ps.asm)
 * its coordinates over the depth, one over the depth, the least and the
 * greatest coordinates, the page's and the CLUT's place in VRAM, and the texture window's size and place. */
struct rhi_d3d9_draw_vertex
{
   float    dv_x, dv_y, dv_z;
   D3DCOLOR dv_color;
   float    dv_u, dv_v, dv_q;
   int16_t  dv_limits[4];
   int16_t  dv_page[4];
   int16_t  dv_window[4];
};

/* A part of VRAM, the last column and row not included */
struct rhi_d3d9_area { int area_x0, area_y0, area_x1, area_y1; };

/* What the device is to do to the picture before the next frame, in the
 * order the GPU's commands came: an area to bring over from the software
 * rasterizer's VRAM, triangles to draw, an upload's words as they came,
 * a copy of a part of the picture, a part of it put aside to be a
 * texture of what follows, or blocks of the VRAM texture that had to stay
 * as they were for what came before (d3d9_late). */
enum { RHI_D3D9_OP_AREA, RHI_D3D9_OP_TRIANGLES, RHI_D3D9_OP_UPLOAD, RHI_D3D9_OP_COPY, RHI_D3D9_OP_SNAPSHOT, RHI_D3D9_OP_LATE, RHI_D3D9_OP_NONE };
/* The pixel shader triangles are drawn with: a texture's bits a texel, or
 * a 15 bit one taken from the picture as it is there (OP_SNAPSHOT) */
enum { RHI_D3D9_DRAW_PLAIN, RHI_D3D9_DRAW_4BPP, RHI_D3D9_DRAW_8BPP, RHI_D3D9_DRAW_15BPP, RHI_D3D9_DRAW_PICTURE, RHI_D3D9_DRAWS };
/* How its texels are filtered: the shaders of one texture depth */
enum { RHI_D3D9_NEAREST, RHI_D3D9_BILINEAR, RHI_D3D9_3POINT, RHI_D3D9_SABR, RHI_D3D9_XBR, RHI_D3D9_JINC2, RHI_D3D9_FILTERS };
/* How a triangle's pixels go on what is there: over it, or one of the
 * GPU's four ways of blending, its number and 1 */
enum { RHI_D3D9_OVER, RHI_D3D9_AVERAGE, RHI_D3D9_ADD, RHI_D3D9_SUBTRACT, RHI_D3D9_ADD_QUARTER };
struct rhi_d3d9_op
{
   uint8_t  op_kind;
   uint8_t  op_draw;
   uint8_t  op_filter;
   uint8_t  op_blend;
   uint8_t  op_tested;                /* pixels with the mask bit stay */
   uint8_t  op_mask_bit;              /* the mask bit all pixels get */
   /* The area brought over, or a part of VRAM the triangles are all in */
   uint16_t op_x0, op_y0, op_x1, op_y1;
   /* Where a copy is from, or the page a snapshot is of; which of
    * rhi_d3d9_late_blocks late ones are */
   uint16_t op_from_x, op_from_y;
   /* What triangles are clipped to */
   uint16_t op_clip_x0, op_clip_y0, op_clip_x1, op_clip_y1;
   /* Which of rhi_d3d9_depth_groups triangles are tested in, + 1; 0 none */
   uint16_t op_depth_group;
   /* Its vertices are in stretches of rhi_d3d9_draw_vertices, as it may
    * have been added to after others: the first and last, + 1. Where they
    * are in the vertex buffer, once they are. */
   uint32_t op_first_stretch, op_last_stretch;
   uint32_t op_vertices, op_buffered;
#if defined(TEXTURE_DUMPING_ENABLED)
   HdTextureHandle op_replaced;       /* what a pack has for the texture */
#endif
};
struct rhi_d3d9_stretch { uint32_t st_first, st_count, st_next; };
#define RHI_D3D9_MAX_OPS      16384
#define RHI_D3D9_MAX_VERTICES 98304
#define RHI_D3D9_MAX_STRETCHES 32768
/* The vertex buffer: some frames' of a game, and filled again when a list
 * has more. (tools/d3dhost/core.sh builds with a small one.) */
#ifndef RHI_D3D9_BUFFER_VERTICES
#define RHI_D3D9_BUFFER_VERTICES 32768
#endif
/* How many entries back one that a primitive can be added to is looked for */
#define RHI_D3D9_JOIN_BACK    32
#define RHI_D3D9_MAX_AREAS    512        /* brought over in one draw */
/* Triangles after each other that are tested against each other's depth,
 * and nothing else's: the area they are all in, where the depth buffer is
 * cleared before the first of them */
#define RHI_D3D9_MAX_DEPTH_GROUPS 1024
static struct rhi_d3d9_area        rhi_d3d9_depth_groups[RHI_D3D9_MAX_DEPTH_GROUPS];
static struct rhi_d3d9_op          rhi_d3d9_ops[RHI_D3D9_MAX_OPS];
static struct rhi_d3d9_draw_vertex rhi_d3d9_draw_vertices[RHI_D3D9_MAX_VERTICES];
static struct rhi_d3d9_stretch     rhi_d3d9_stretches[RHI_D3D9_MAX_STRETCHES];
static struct rhi_d3d9_vertex      rhi_d3d9_area_vertices[RHI_D3D9_MAX_AREAS * 6];
/* The words of uploads (GPU_KeepUploads), each where it goes in VRAM */
static uint16_t                    rhi_d3d9_upload_words[RHI_D3D9_VRAM_W * RHI_D3D9_VRAM_H];
/* A copy is made by way of a texture this many native pixels wide and
 * high, which is a page's size: it is also where a snapshot is */
#define RHI_D3D9_COPY_SIZE    256
/* A part of the picture with an upload in it, and what was made of it.
 * With more of them than this the last one takes in the rest. */
struct rhi_d3d9_reuse { struct rhi_d3d9_area reuse_of, reuse_made; };
#define RHI_D3D9_MAX_STRIPS   16         /* of a copy down over itself */
#define RHI_D3D9_MOVIE_W      (MEDNAFEN_CORE_GEOMETRY_MAX_W + 2)   /* what the filter reads past the last */
#define RHI_D3D9_MOVIE_H      (MEDNAFEN_CORE_GEOMETRY_MAX_H + 2)
#define RHI_D3D9_MAX_INTACT   128
#define RHI_D3D9_MARGIN       8          /* around what has samples */
#define RHI_D3D9_HALVES       4          /* Adaptive Smoothing at 16x */
#define RHI_D3D9_MAX_REUSES   64
/* Places in the picture made from what was drawn from a texture. With more
 * of them than this the last one takes in the rest. */
#define RHI_D3D9_MAX_DERIVED  64
/* The pictures put aside for states (rhi_d3d9_snapshot_save): at most
 * this many, and one more only while they take up no more than this. With
 * MSAA their samples are, as long as those do not either. */
#define RHI_D3D9_KEPT         8
/* Times in a frame that textures are written after they were drawn from,
 * with something drawn from one in between */
#define RHI_D3D9_MAX_LATE     64
static uint32_t rhi_d3d9_late_blocks[RHI_D3D9_MAX_LATE][RHI_D3D9_BLOCK_ROWS];
/* What a loaded state has in the blocks of d3d9_loaded, each in its place */
static uint16_t rhi_d3d9_loaded_words[RHI_D3D9_VRAM_W * RHI_D3D9_VRAM_H];
#define RHI_D3D9_KEPT_BYTES   (256ul << 20)
struct rhi_d3d9_kept
{
   /* One of the two: averages, where there are samples but no keeping them */
   IDirect3DTexture9 *kept_picture;
   IDirect3DSurface9 *kept_samples;
   uint32_t           kept_generation;    /* 0: of no state */
   /* The blocks that are not as in the picture */
   uint32_t           kept_changed[RHI_D3D9_BLOCK_ROWS];
   uint32_t           kept_drawn[RHI_D3D9_BLOCK_ROWS];
   /* A quad or a line the state is half way through (d3d9_quad_vertex) */
   struct rhi_d3d9_draw_vertex kept_quad_vertex[2];
   unsigned           kept_quad_draw, kept_quad_blend;
   bool               kept_quad_taken;
#if defined(TEXTURE_DUMPING_ENABLED)
   TextureTrackerVram *kept_tracked;      /* with what follows textures on */
   bool               kept_tracking;
#endif
};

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
   /* The same two of the uploads' words, for what is drawn on later in
    * the frame */
   IDirect3DTexture9 *d3d9_upload_staged;
   IDirect3DTexture9 *d3d9_upload;
   /* VRAM as colours, d3d9_scale times the size, and what a copy goes by */
   IDirect3DTexture9 *d3d9_picture;
   IDirect3DTexture9 *d3d9_copied;
   /* MSAA: what is drawn on in the picture's stead, as large, and how many
    * samples it has; none without. The parts of it that are read are put
    * together first, in the picture or wherever they are to go. */
   IDirect3DSurface9 *d3d9_samples;
   unsigned           d3d9_sample_count;
   unsigned           d3d9_samples_wanted, d3d9_samples_asked;
   /* They, and the depth buffer, start with this many pixels of nothing to
    * the left and on top. What starts at a target's very edge can lose half
    * a pixel there, where Direct3D 9 has the middle of the first one: no
    * pixel is lost by it, but the half of its samples. 0 without samples. */
   unsigned           d3d9_margin;
   /* As large as the picture; none without PGXP Depth Buffer */
   IDirect3DSurface9 *d3d9_depth;
   /* Supersampling: what is displayed, averaged across, and the shaders;
    * none until it is first shown with it, and none again if the device
    * does not make one (d3d9_average_refused). */
   IDirect3DTexture9     *d3d9_light;
   IDirect3DPixelShader9 *d3d9_ps_average_across, *d3d9_ps_average_down;
   bool d3d9_average_wanted, d3d9_average_refused;
   /* Adaptive Smoothing, in the same way: what is displayed halved once,
    * twice and so on down to native size, how flat it is there, and the
    * shaders. */
   IDirect3DTexture9     *d3d9_halves[RHI_D3D9_HALVES], *d3d9_flatness;
   IDirect3DPixelShader9 *d3d9_ps_smooth_first, *d3d9_ps_smooth_halve, *d3d9_ps_smooth_blur, *d3d9_ps_smooth;
   bool d3d9_smooth_wanted, d3d9_smooth_refused;
   /* MDEC YUV Chroma Filter, in the same way: the pixels of a display in 24
    * bits, and the shader that smooths their colour. */
   IDirect3DTexture9     *d3d9_movie;
   IDirect3DPixelShader9 *d3d9_ps_movie;
   bool d3d9_movie_wanted, d3d9_movie_refused;
#if defined(TEXTURE_DUMPING_ENABLED)
   /* Textures followed, dumped and replaced (rhi_tt.h). There is a tracker
    * while that is wanted and there is a device. */
   TextureTracker        *d3d9_tracker;
   IDirect3DPixelShader9 *d3d9_ps_replaced[RHI_D3D9_3POINT + 1][3], *d3d9_ps_level;
   bool d3d9_track_wanted, d3d9_replace_wanted, d3d9_replaced_refused, d3d9_no_abgr;
   TextureTrackerConfig   d3d9_track_config;
   size_t                 d3d9_track_ram, d3d9_track_vram;
   int                    d3d9_track_folder, d3d9_track_folder_used;
   /* The upload whose words are still to come, and the rows a state that
    * was loaded has changed, which the tracker is to hear of */
   TTRect                 d3d9_track_upload;
   bool                   d3d9_track_uploading, d3d9_track_partly;
   int                    d3d9_track_row0, d3d9_track_row1;
   bool                   d3d9_track_changed;     /* the options */
   /* of the primitive being listed */
   HdTextureHandle        d3d9_replaced;
#endif

   IDirect3DVertexDeclaration9 *d3d9_rect_decl, *d3d9_draw_decl;
   IDirect3DVertexShader9      *d3d9_vs_rect, *d3d9_vs_color, *d3d9_vs_texture;
   IDirect3DPixelShader9       *d3d9_ps_show, *d3d9_ps_move, *d3d9_ps_vram, *d3d9_ps_scan24;
   IDirect3DPixelShader9       *d3d9_ps_draw[RHI_D3D9_FILTERS][RHI_D3D9_DRAWS];

   /* The internal resolution the textures are made for, and the one the
    * option asks for */
   unsigned d3d9_scale, d3d9_scale_wanted;
   /* The texture filter, and what is not filtered of sprites and of
    * polygons that look like them: 1 the opaque ones, 2 all */
   unsigned d3d9_filter, d3d9_sprites_nearest, d3d9_flat_nearest;

   /* Where VRAM has been written since it was last brought over: a bit
    * for each 32 pixel column of each 16 pixel row of blocks */
   uint32_t d3d9_marked[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_any_marked;
   /* What the device has been given since the last rhi_d3d9_begin, so that
    * the entries drawn after it give it what is different: how they go on
    * what is there (rhi_d3d9_set_blend), and the pixel constants of
    * draw.ps.asm. */
   unsigned d3d9_blend_set;
   bool     d3d9_constants_set;
   float    d3d9_constants[4], d3d9_picture_constants[4];
   /* (which levels a colour is cut to there: rhi_d3d9_draw_pass) */
   unsigned d3d9_levels_set;
   /* Internal Color Depth, 32 bpp: the picture has 256 levels a channel,
    * not the PlayStation's 32 in the top of a byte */
   bool     d3d9_wide;

   /* The list of what to do to the picture (rhi_d3d9_ops), and the rows
    * something in it accounts for. d3d9_picture_whole: the list is not to
    * be gone by, and every marked block is brought over instead. */
   unsigned d3d9_op_count, d3d9_draw_vertex_count, d3d9_stretch_count;
   IDirect3DVertexBuffer9 *d3d9_vertex_buffer;
   uint8_t  d3d9_rows_listed[RHI_D3D9_VRAM_H];
   bool     d3d9_picture_whole;
   /* The rows of the drawing area d3d9_rows_listed has already, + 1 */
   int      d3d9_listed_clip_y0, d3d9_listed_clip_y1;
   /* A quad's second and third vertex, the first two of its second
    * triangle, with what the command said of its texture; a line's last */
   struct rhi_d3d9_draw_vertex d3d9_quad_vertex[2];
   unsigned d3d9_quad_draw, d3d9_quad_blend;
   bool     d3d9_quad_taken;
   /* The polygon command whose vertices are to come (rhi_d3d9_vertices) */
   uint32_t        d3d9_command;
   bool            d3d9_command_cont;
   const uint32_t *d3d9_command_words;
   /* What the textures drawn from since the list began, or since that was
    * last seen to, are made of, in the blocks d3d9_marked is of, and where
    * the primitives drawn from them are */
   uint32_t d3d9_sampled[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_any_sampled;
   struct rhi_d3d9_area d3d9_textured;
   /* The blocks written since the last frame: the VRAM texture has the
    * others as they still are. One of those that is written once it was
    * drawn from is sent to the device between what came before and what
    * comes after (OP_LATE): which are, how many entries they are in, and
    * whether nothing was drawn from a texture since the last. */
   uint32_t d3d9_written[RHI_D3D9_BLOCK_ROWS], d3d9_late[RHI_D3D9_BLOCK_ROWS];
   unsigned d3d9_late_count;
   bool     d3d9_late_open;
   /* The blocks a state was loaded into since the last frame, and whether
    * a texture was ever written once it was drawn from: from then on they
    * are kept (Run-Ahead loads a state each frame). */
   uint32_t d3d9_loaded[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_loaded_wanted;
   /* What was copied or drawn from those primitives since, in the picture:
    * it has their texels, and is brought over when they are */
   struct rhi_d3d9_area d3d9_derived[RHI_D3D9_MAX_DERIVED];
   unsigned d3d9_derived_count;
   /* The CLUTs the GPU has fetched, the one its first 16 entries are of and
    * the one the rest are of (CLUT_Cache_VB), and whether VRAM has been
    * written there since: it draws with what it fetched. */
   uint32_t d3d9_palette[2];
   bool     d3d9_palette_written[2];
   /* The same of uploads in the picture that were copied or drawn from:
    * another upload there has them made with its own words */
   struct rhi_d3d9_reuse d3d9_reuses[RHI_D3D9_MAX_REUSES];
   unsigned d3d9_reuse_count;
   /* The blocks something of is brought over in the list. What is brought
    * over is as it is at the frame's end, with all that is still to be
    * drawn on it: nothing that depends on what is there is drawn on it. */
   uint32_t d3d9_brought[RHI_D3D9_BLOCK_ROWS];
   /* The blocks the picture has something in that the device drew, which
    * is more than VRAM has above 1x. From frame to frame. */
   uint32_t d3d9_drawn[RHI_D3D9_BLOCK_ROWS];
   /* The last snapshot in the list, its number + 1, or 0 when what it is
    * of has been written since; whether the rest of its page has not */
   unsigned d3d9_snapshot;
   bool     d3d9_snapshot_grows;
   /* The blocks uploads in the list are in, and whether one is written
    * in after it: none is, and what they wrote is VRAM at the frame's
    * end */
   uint32_t d3d9_uploaded[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_any_uploaded, d3d9_upload_overdrawn;
   /* The depth group being listed, whether the next triangle is to begin
    * another, and how many there are in the list */
   rhi_pgxp_depth_state d3d9_depth_state;
   bool     d3d9_depth_boundary;
   unsigned d3d9_depth_group_count;
   /* The pictures of states, and how many entries the list had from the
    * end of a frame on: with more the picture is not VRAM as it is */
   struct rhi_d3d9_kept d3d9_kept[RHI_D3D9_KEPT];
   unsigned d3d9_ops_at_frame;
   /* Where the last upload was to go, past the last column and row on from
    * the first, and whether its words may have come since the last frame */
   int      d3d9_transfer_x, d3d9_transfer_y, d3d9_transfer_width, d3d9_transfer_height;
   bool     d3d9_transfer_coming;
   /* The last upload: whether all its words are kept from the first, and
    * whether they may still be coming */
   struct rhi_d3d9_area d3d9_upload_area;
   /* Uploads nothing has been written on since, so that the words kept of
    * them are what VRAM has: games send the same again, and that is no
    * write. Their blocks; and of the last upload whether it is to be one of
    * them, and whether it is on one and is to be compared with it. */
   struct rhi_d3d9_area d3d9_intact[RHI_D3D9_MAX_INTACT];
   unsigned d3d9_intact_count, d3d9_intact_next;
   uint32_t d3d9_intact_blocks[RHI_D3D9_BLOCK_ROWS];
   bool     d3d9_upload_remembered, d3d9_upload_compared;
   bool     d3d9_upload_tested, d3d9_upload_mask_bit, d3d9_upload_known, d3d9_upload_open;
   /* The device blends the mask bit apart from the colour */
   bool     d3d9_blends;

   /* The display */
   struct rhi_display_layout d3d9_layout;
   uint32_t d3d9_display_x, d3d9_display_y;
   bool     d3d9_display_24bpp, d3d9_display_off;
   /* What the frontend was last told the frame's size is */
   unsigned d3d9_told_width, d3d9_told_height;
} rhi_d3d9;

static struct retro_hw_render_callback rhi_d3d9_hw_render;

/* ---- options ---- */

/* The filter the option asks for, if the device took its shaders */
static unsigned rhi_d3d9_filter(void)
{
   return rhi_d3d9.d3d9_ps_draw[rhi_d3d9.d3d9_filter][RHI_D3D9_DRAW_15BPP] ? rhi_d3d9.d3d9_filter : RHI_D3D9_NEAREST;
}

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

/* Whether a pixel is tested at its top left corner, where the console has
 * it: at native resolution, but not with samples, which are all around the
 * place, so that a rectangle would end in the middle of them. */
static bool rhi_d3d9_on_grid(void)
{
   return rhi_d3d9.d3d9_scale == 1 && !rhi_d3d9.d3d9_samples;
}

static unsigned rhi_d3d9_option_nearest(const char *key)
{
   struct retro_variable var;
   var.key   = key;
   var.value = NULL;
   if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) || !var.value)
      return 0;
   return !strcmp(var.value, "all") ? 2 : !strcmp(var.value, "opaque") ? 1 : 0;
}

#if defined(TEXTURE_DUMPING_ENABLED)
static bool rhi_d3d9_option_is(const char *key, const char *value)
{
   struct retro_variable var;
   var.key   = key;
   var.value = NULL;
   return environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && !strcmp(var.value, value);
}

/* The options of Track Textures; they are given to the tracker at the end
 * of the frame (rhi_d3d9_track_frame). */
static void rhi_d3d9_refresh_tracking(void)
{
   TextureTrackerConfig *config = &rhi_d3d9.d3d9_track_config;
   struct retro_core_option_display option_display;
   const bool both = rhi_d3d9_option_is(BEETLE_OPT(hd_dump_mode), "both");
   rhi_d3d9.d3d9_track_wanted     = rhi_d3d9_option_is(BEETLE_OPT(track_textures), "enabled");
   rhi_d3d9.d3d9_replace_wanted   = rhi_d3d9_option_is(BEETLE_OPT(replace_textures), "enabled");
   config->dump_enabled           = rhi_d3d9_option_is(BEETLE_OPT(dump_textures), "enabled");
   config->hd_textures_enabled    = rhi_d3d9.d3d9_replace_wanted;
   config->lazy_sync              = rhi_d3d9_option_is(BEETLE_OPT(hd_caching_method), "lazy_sync");
   config->eager_textures         = !config->lazy_sync && !rhi_d3d9_option_is(BEETLE_OPT(hd_caching_method), "lazy");
   config->dump_mode_pages        = both || rhi_d3d9_option_is(BEETLE_OPT(hd_dump_mode), "page_aligned");
   config->dump_mode_rect         = both || !config->dump_mode_pages;
   config->replacement_mode_pages = rhi_d3d9_option_is(BEETLE_OPT(hd_replacement_mode), "page_aligned");
   config->replacement_fallback   = rhi_d3d9_option_is(BEETLE_OPT(hd_replacement_fallback), "enabled");
   rhi_d3d9.d3d9_track_changed    = true;
   config->reduce_palette_range   = rhi_d3d9_option_is(BEETLE_OPT(reduce_palette_range), "enabled");
   rhi_d3d9.d3d9_track_folder     = rhi_d3d9_option_is(BEETLE_OPT(texture_directory), "system") ? 1
         : rhi_d3d9_option_is(BEETLE_OPT(texture_directory), "save") ? 2 : 0;
   rhi_d3d9.d3d9_track_ram  = (size_t)rhi_d3d9_option_int(BEETLE_OPT(hd_cache_ram_budget), 2048) * 1024 * 1024;
   rhi_d3d9.d3d9_track_vram = (size_t)rhi_d3d9_option_int(BEETLE_OPT(hd_cache_vram_budget), 3072) * 1024 * 1024;
   option_display.visible   = rhi_d3d9.d3d9_track_wanted;
   option_display.key       = BEETLE_OPT(dump_textures);
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key       = BEETLE_OPT(replace_textures);
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
}
#endif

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

   rhi_d3d9.d3d9_filter = RHI_D3D9_NEAREST;
   var.key   = BEETLE_OPT(filter);
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "bilinear"))
         rhi_d3d9.d3d9_filter = RHI_D3D9_BILINEAR;
      else if (!strcmp(var.value, "3-point"))
         rhi_d3d9.d3d9_filter = RHI_D3D9_3POINT;
      else if (!strcmp(var.value, "SABR"))
         rhi_d3d9.d3d9_filter = RHI_D3D9_SABR;
      else if (!strcmp(var.value, "xBR"))
         rhi_d3d9.d3d9_filter = RHI_D3D9_XBR;
      else if (!strcmp(var.value, "JINC2"))
         rhi_d3d9.d3d9_filter = RHI_D3D9_JINC2;
   }
   var.key   = BEETLE_OPT(msaa);
   var.value = NULL;
   rhi_d3d9.d3d9_samples_wanted = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
      ? (unsigned)strtoul(var.value, NULL, 10) : 1;
   var.key   = BEETLE_OPT(super_sampling);
   var.value = NULL;
   rhi_d3d9.d3d9_average_wanted = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
         && var.value && !strcmp(var.value, "enabled");
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9_refresh_tracking();
#endif
   var.key   = BEETLE_OPT(mdec_yuv);
   var.value = NULL;
   rhi_d3d9.d3d9_movie_wanted = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
         && var.value && !strcmp(var.value, "enabled");
   var.key   = BEETLE_OPT(adaptive_smoothing);
   var.value = NULL;
   rhi_d3d9.d3d9_smooth_wanted = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
         && var.value && !strcmp(var.value, "enabled");
   rhi_d3d9.d3d9_sprites_nearest = rhi_d3d9_option_nearest(BEETLE_OPT(filter_exclude_sprite));
   rhi_d3d9.d3d9_flat_nearest    = rhi_d3d9_option_nearest(BEETLE_OPT(filter_exclude_2d_polygon));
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

static void rhi_d3d9_forget_sampled(void)
{
   memset(rhi_d3d9.d3d9_sampled, 0, sizeof(rhi_d3d9.d3d9_sampled));
   rhi_d3d9.d3d9_any_sampled   = false;
   rhi_d3d9.d3d9_derived_count = 0;
}

/* The VRAM texture is VRAM but for the blocks that are marked, and then
 * those of them in d3d9_loaded are in rhi_d3d9_loaded_words. */
static void rhi_d3d9_forget_written(void)
{
   memset(rhi_d3d9.d3d9_written, 0, sizeof(rhi_d3d9.d3d9_written));
   memset(rhi_d3d9.d3d9_late, 0, sizeof(rhi_d3d9.d3d9_late));
   memset(rhi_d3d9.d3d9_loaded, 0, sizeof(rhi_d3d9.d3d9_loaded));
   rhi_d3d9.d3d9_late_count = 0;
   rhi_d3d9.d3d9_late_open  = false;
}

static void rhi_d3d9_forget_uploads(void)
{
   memset(rhi_d3d9.d3d9_uploaded, 0, sizeof(rhi_d3d9.d3d9_uploaded));
   rhi_d3d9.d3d9_reuse_count      = 0;
   rhi_d3d9.d3d9_any_uploaded     = false;
   rhi_d3d9.d3d9_upload_overdrawn = false;
}

/* What comes next is drawn over what is there, or begins a depth group. */
static void rhi_d3d9_end_depth_group(void)
{
   rhi_d3d9.d3d9_depth_state.active  = false;
   rhi_d3d9.d3d9_depth_state.maximum = 0.0f;
   rhi_d3d9.d3d9_depth_boundary      = false;
}

static void rhi_d3d9_mark_all(void)
{
   rhi_d3d9_end_depth_group();
   rhi_d3d9.d3d9_depth_group_count = 0;
   memset(rhi_d3d9.d3d9_marked, 0xff, sizeof(rhi_d3d9.d3d9_marked));
   rhi_d3d9.d3d9_any_marked        = true;
   /* (and the picture is made of all of it, whatever was listed) */
   rhi_d3d9.d3d9_picture_whole     = true;
   rhi_d3d9.d3d9_op_count          = 0;
   rhi_d3d9.d3d9_draw_vertex_count = 0;
   rhi_d3d9.d3d9_stretch_count     = 0;
   memset(rhi_d3d9.d3d9_brought, 0, sizeof(rhi_d3d9.d3d9_brought));
   memset(rhi_d3d9.d3d9_drawn, 0, sizeof(rhi_d3d9.d3d9_drawn));
   rhi_d3d9.d3d9_snapshot          = 0;
   rhi_d3d9.d3d9_quad_taken        = false;
   rhi_d3d9_forget_uploads();
   rhi_d3d9_forget_sampled();
   rhi_d3d9_forget_written();
}

/* The list is as if nothing had been drawn since the last frame. */
static void rhi_d3d9_forget_list(void)
{
   rhi_d3d9_end_depth_group();
   rhi_d3d9.d3d9_depth_group_count = 0;
   rhi_d3d9.d3d9_op_count          = 0;
   rhi_d3d9.d3d9_draw_vertex_count = 0;
   rhi_d3d9.d3d9_stretch_count     = 0;
   rhi_d3d9.d3d9_snapshot          = 0;
   rhi_d3d9.d3d9_quad_taken        = false;
   memset(rhi_d3d9.d3d9_brought, 0, sizeof(rhi_d3d9.d3d9_brought));
   memset(rhi_d3d9.d3d9_rows_listed, 0, sizeof(rhi_d3d9.d3d9_rows_listed));
   rhi_d3d9.d3d9_listed_clip_y0 = rhi_d3d9.d3d9_listed_clip_y1 = 0;
   rhi_d3d9_forget_uploads();
   rhi_d3d9_forget_sampled();
   rhi_d3d9_forget_written();
}

/* A place in the list, or NULL when it is full: then the list is given
 * up and all of VRAM comes over, which is the same picture at 1x. */
static struct rhi_d3d9_op *rhi_d3d9_new_op(unsigned vertices)
{
   if (rhi_d3d9.d3d9_picture_whole)
      return NULL;
   if (     rhi_d3d9.d3d9_op_count >= RHI_D3D9_MAX_OPS
         || rhi_d3d9.d3d9_draw_vertex_count + vertices > RHI_D3D9_MAX_VERTICES
         || rhi_d3d9.d3d9_stretch_count >= RHI_D3D9_MAX_STRETCHES)
   {
      rhi_d3d9_mark_all();
      return NULL;
   }
   return &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count++];
}

/* The columns of blocks that @x0 to @x1 are in */
static uint32_t rhi_d3d9_block_columns(int x0, int x1)
{
   const unsigned first = (unsigned)x0 >> 5, last = (unsigned)(x1 - 1) >> 5;
   return (0xfffffffful >> (31 - last)) & (0xfffffffful << first);
}

/* The blocks that are wholly in the area, out of @blocks */
static void rhi_d3d9_clear_blocks(uint32_t *blocks, const struct rhi_d3d9_area *a)
{
   const int first = (a->area_x0 + 31) >> 5, last = a->area_x1 >> 5;
   uint32_t  columns;
   int row;
   if (last <= first)
      return;
   columns = rhi_d3d9_block_columns(first * 32, last * 32);
   for (row = (a->area_y0 + 15) >> 4; row < a->area_y1 >> 4; row++)
      blocks[row] &= ~columns;
}

/* Whether any of @blocks has something of the area in it */
static bool rhi_d3d9_in_blocks(const uint32_t *blocks, const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   int row;
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
      if (blocks[row] & columns)
         return true;
   return false;
}

static void rhi_d3d9_mark_drawn(const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   int row;
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
      rhi_d3d9.d3d9_drawn[row] |= columns;
}

static bool rhi_d3d9_overlap(const struct rhi_d3d9_area *a, const struct rhi_d3d9_area *b)
{
   return a->area_x0 < b->area_x1 && b->area_x0 < a->area_x1
       && a->area_y0 < b->area_y1 && b->area_y0 < a->area_y1;
}

static struct rhi_d3d9_area rhi_d3d9_op_area(const struct rhi_d3d9_op *op)
{
   struct rhi_d3d9_area a;
   a.area_x0 = op->op_x0;
   a.area_y0 = op->op_y0;
   a.area_x1 = op->op_x1;
   a.area_y1 = op->op_y1;
   return a;
}

/* The area is written: the last snapshot is not of what is there if it
 * is in it, nor can it take in more of its page. */
static void rhi_d3d9_snapshot_written(const struct rhi_d3d9_area *a)
{
   const struct rhi_d3d9_op *op;
   struct rhi_d3d9_area of;
   if (!rhi_d3d9.d3d9_snapshot)
      return;
   op = &rhi_d3d9_ops[rhi_d3d9.d3d9_snapshot - 1];
   of = rhi_d3d9_op_area(op);
   if (rhi_d3d9_overlap(a, &of))
      rhi_d3d9.d3d9_snapshot = 0;
   of.area_x0 = op->op_from_x;
   of.area_y0 = op->op_from_y;
   of.area_x1 = of.area_x0 + RHI_D3D9_COPY_SIZE;
   of.area_y1 = of.area_y0 + RHI_D3D9_COPY_SIZE;
   if (rhi_d3d9_overlap(a, &of))
      rhi_d3d9.d3d9_snapshot_grows = false;
}

/* An area inside VRAM the picture takes from the software rasterizer's */
static void rhi_d3d9_list_area(const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   struct rhi_d3d9_op *op;
   int row;
   rhi_d3d9_snapshot_written(a);
   rhi_d3d9_clear_blocks(rhi_d3d9.d3d9_drawn, a);
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
   {
      rhi_d3d9.d3d9_brought[row] |= columns;
      rhi_d3d9.d3d9_written[row] |= columns;
   }
   if (rhi_d3d9.d3d9_op_count)
   {
      op = &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count - 1];
      if (     op->op_kind == RHI_D3D9_OP_AREA
            && op->op_x0 <= a->area_x0 && op->op_x1 >= a->area_x1
            && op->op_y0 <= a->area_y0 && op->op_y1 >= a->area_y1)
         return;
   }
   if (!(op = rhi_d3d9_new_op(0)))
      return;
   op->op_kind = RHI_D3D9_OP_AREA;
   op->op_x0   = (uint16_t)a->area_x0;
   op->op_y0   = (uint16_t)a->area_y0;
   op->op_x1   = (uint16_t)a->area_x1;
   op->op_y1   = (uint16_t)a->area_y1;
}

static bool rhi_d3d9_is_brought(const struct rhi_d3d9_area *a)
{
   return rhi_d3d9_in_blocks(rhi_d3d9.d3d9_brought, a);
}

/* All of the area is filled: whole blocks of it are the device's again,
 * with nothing in them that VRAM has not. */
static void rhi_d3d9_filled(const struct rhi_d3d9_area *a)
{
   rhi_d3d9_clear_blocks(rhi_d3d9.d3d9_brought, a);
   rhi_d3d9_clear_blocks(rhi_d3d9.d3d9_drawn, a);
}

/* The area is written: whether what the GPU has fetched of a CLUT may not
 * be what is there any more. (It goes on past VRAM's last column.) */
static void rhi_d3d9_palette_written(const struct rhi_d3d9_area *a)
{
   unsigned i;
   for (i = 0; i < 2; i++)
   {
      const uint32_t clut = rhi_d3d9.d3d9_palette[i];
      const int x0 = (int)((clut & 0x3f) << 4) + (i ? 16 : 0), x1 = (int)((clut & 0x3f) << 4) + (i ? 256 : 16);
      const int y  = (int)((clut >> 6) & 0x1ff);
      if (     clut != 0xffff && y >= a->area_y0 && y < a->area_y1
            && ((a->area_x0 < x1 && a->area_x1 > x0) || a->area_x0 < x1 - RHI_D3D9_VRAM_W))
         rhi_d3d9.d3d9_palette_written[i] = true;
   }
}

/* A command that draws from a texture is to run: the GPU fetches the CLUT
 * if it is not the one it has (Update_CLUT_Cache, gpu_common.h). */
static void rhi_d3d9_palette_fetch(const PS_GPU *g, uint32_t clut, uint32_t mode)
{
   const uint32_t held = g->CLUT_Cache_VB;
   clut &= 0x7fff;
   if (mode > 1 || (mode ? held == clut * 0x10001u : (held & 0xffff) == clut))
      return;
   rhi_d3d9.d3d9_palette[0]         = clut;
   rhi_d3d9.d3d9_palette_written[0] = false;
   if (mode && (held >> 16) != clut)
   {
      rhi_d3d9.d3d9_palette[1]         = clut;
      rhi_d3d9.d3d9_palette_written[1] = false;
   }
}

/* The CLUTs are a loaded state's: whether VRAM still has them there */
static void rhi_d3d9_palette_loaded(const PS_GPU *g)
{
   unsigned i, k;
   for (i = 0; i < 2; i++)
   {
      const uint32_t clut = i ? g->CLUT_Cache_VB >> 16 : g->CLUT_Cache_VB & 0xffff;
      bool written = false;
      if (clut != 0xffff)
         for (k = i ? 16 : 0; k < (i ? 256u : 16u) && !written; k++)
            written = g->CLUT_Cache[k] != g->vram[((clut >> 6) & 0x1ff) * g->native_row_stride
                  + ((((clut & 0x3f) << 4) + k) & 0x3ff) * g->upscale_factor];
      rhi_d3d9.d3d9_palette[i]         = clut;
      rhi_d3d9.d3d9_palette_written[i] = written;
   }
}

static void rhi_d3d9_intact_add(const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   int row;
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
      rhi_d3d9.d3d9_intact_blocks[row] |= columns;
}

/* The whole of the last upload's words are in VRAM. */
static void rhi_d3d9_remember_upload(void)
{
   unsigned at = rhi_d3d9.d3d9_intact_count;
   if (at < RHI_D3D9_MAX_INTACT)
      rhi_d3d9.d3d9_intact_count++;
   else
   {
      at = rhi_d3d9.d3d9_intact_next;
      rhi_d3d9.d3d9_intact_next = (at + 1) % RHI_D3D9_MAX_INTACT;
   }
   rhi_d3d9.d3d9_intact[at] = rhi_d3d9.d3d9_upload_area;
   /* (the blocks of the one it replaces stay: they are only looked at first) */
   rhi_d3d9_intact_add(&rhi_d3d9.d3d9_upload_area);
}

/* Whether the last upload goes where all is another's */
static bool rhi_d3d9_upload_on_intact(void)
{
   const struct rhi_d3d9_area *a = &rhi_d3d9.d3d9_upload_area;
   unsigned i;
   for (i = 0; i < rhi_d3d9.d3d9_intact_count; i++)
      if (     a->area_x0 >= rhi_d3d9.d3d9_intact[i].area_x0 && a->area_x1 <= rhi_d3d9.d3d9_intact[i].area_x1
            && a->area_y0 >= rhi_d3d9.d3d9_intact[i].area_y0 && a->area_y1 <= rhi_d3d9.d3d9_intact[i].area_y1)
         return true;
   return false;
}

static void rhi_d3d9_intact_written(const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   uint32_t any = 0;
   unsigned i;
   int row;
   if (!rhi_d3d9.d3d9_intact_count)
      return;
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
      any |= rhi_d3d9.d3d9_intact_blocks[row];
   if (!(any & columns))
      return;
   for (i = 0; i < rhi_d3d9.d3d9_intact_count; i++)
      if (rhi_d3d9_overlap(&rhi_d3d9.d3d9_intact[i], a))
         rhi_d3d9.d3d9_intact[i--] = rhi_d3d9.d3d9_intact[--rhi_d3d9.d3d9_intact_count];
   memset(rhi_d3d9.d3d9_intact_blocks, 0, sizeof(rhi_d3d9.d3d9_intact_blocks));
   for (i = 0; i < rhi_d3d9.d3d9_intact_count; i++)
      rhi_d3d9_intact_add(&rhi_d3d9.d3d9_intact[i]);
}

/* The blocks of @columns in the area's rows that were drawn from are to be
 * as they are until here in the list. False: there is no room to say so. */
static bool rhi_d3d9_list_late(const struct rhi_d3d9_area *a, uint32_t columns)
{
   uint32_t *late;
   int row;
   if (!rhi_d3d9.d3d9_late_open)
   {
      struct rhi_d3d9_op *op;
      if (rhi_d3d9.d3d9_late_count >= RHI_D3D9_MAX_LATE || !(op = rhi_d3d9_new_op(0)))
         return false;
      op->op_kind   = RHI_D3D9_OP_LATE;
      op->op_x0     = op->op_y0 = op->op_x1 = op->op_y1 = 0;
      op->op_from_x = (uint16_t)rhi_d3d9.d3d9_late_count;
      memset(rhi_d3d9_late_blocks[rhi_d3d9.d3d9_late_count++], 0, sizeof(rhi_d3d9_late_blocks[0]));
      rhi_d3d9.d3d9_late_open = true;
   }
   late = rhi_d3d9_late_blocks[rhi_d3d9.d3d9_late_count - 1];
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
   {
      const uint32_t blocks = rhi_d3d9.d3d9_sampled[row] & columns;
      late[row]                  |= blocks;
      rhi_d3d9.d3d9_late[row]    |= blocks;
      rhi_d3d9.d3d9_sampled[row] &= ~blocks;
   }
   return true;
}

/* A command is to write in the area, inside VRAM. The device samples a
 * texture as it was at the last frame's end or as it is at this one's. If
 * one drawn from already is about to be written, the first is what it was
 * drawn from, when this is the first write there; otherwise what was drawn
 * with it is brought over instead, and what was made of that. */
static void rhi_d3d9_before_write(const struct rhi_d3d9_area *a)
{
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   uint32_t       sampled = 0, again = 0;
   int            row;
   rhi_d3d9_snapshot_written(a);
   rhi_d3d9_palette_written(a);
   rhi_d3d9_intact_written(a);
   if (rhi_d3d9.d3d9_any_uploaded && !rhi_d3d9.d3d9_upload_overdrawn)
      for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
         if (rhi_d3d9.d3d9_uploaded[row] & columns)
            rhi_d3d9.d3d9_upload_overdrawn = true;
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
   {
      const uint32_t blocks = rhi_d3d9.d3d9_sampled[row] & columns;
      sampled |= blocks;
      again   |= blocks & (rhi_d3d9.d3d9_written[row] | (rhi_d3d9.d3d9_marked[row] & ~rhi_d3d9.d3d9_loaded[row]));
      rhi_d3d9.d3d9_written[row] |= columns;
   }
   if (!sampled)
      return;
   rhi_d3d9.d3d9_loaded_wanted = true;
   if (again || !rhi_d3d9_list_late(a, columns))
   {
      const struct rhi_d3d9_area textured = rhi_d3d9.d3d9_textured;
      const unsigned derived = rhi_d3d9.d3d9_derived_count;
      unsigned i;
      rhi_d3d9_forget_sampled();
      rhi_d3d9_list_area(&textured);
      /* (which writes none of the entries) */
      for (i = 0; i < derived; i++)
         rhi_d3d9_list_area(&rhi_d3d9.d3d9_derived[i]);
   }
}

/* Marks the rows of the drawing area, all of which count as written once
 * anything is drawn, as accounted for. */
static void rhi_d3d9_clip_listed(const PS_GPU *g)
{
   int row;
   if (rhi_d3d9.d3d9_listed_clip_y0 == g->ClipY0 + 1 && rhi_d3d9.d3d9_listed_clip_y1 == g->ClipY1 + 1)
      return;
   for (row = g->ClipY0; row <= g->ClipY1; row++)
      rhi_d3d9.d3d9_rows_listed[row & (RHI_D3D9_VRAM_H - 1)] = 1;
   rhi_d3d9.d3d9_listed_clip_y0 = g->ClipY0 + 1;
   rhi_d3d9.d3d9_listed_clip_y1 = g->ClipY1 + 1;
}

/* The software rasterizer alone writes the area, which may go on past
 * VRAM's last column and row to the first ones: the picture takes it from
 * its VRAM. */
static void rhi_d3d9_left(int x, int y, int width, int height)
{
   struct rhi_d3d9_area a;
   int row;
   if (width <= 0 || height <= 0)
      return;
   x &= RHI_D3D9_VRAM_W - 1;
   y &= RHI_D3D9_VRAM_H - 1;
   if (width > RHI_D3D9_VRAM_W)
      width = RHI_D3D9_VRAM_W;
   if (x + width > RHI_D3D9_VRAM_W)
   {
      rhi_d3d9_left(0, y, x + width - RHI_D3D9_VRAM_W, height);
      width = RHI_D3D9_VRAM_W - x;
   }
   if (height > RHI_D3D9_VRAM_H)
      height = RHI_D3D9_VRAM_H;
   if (y + height > RHI_D3D9_VRAM_H)
   {
      rhi_d3d9_left(x, 0, width, y + height - RHI_D3D9_VRAM_H);
      height = RHI_D3D9_VRAM_H - y;
   }
   for (row = y; row < y + height; row++)
      rhi_d3d9.d3d9_rows_listed[row] = 1;
   a.area_x0 = x;
   a.area_y0 = y;
   a.area_x1 = x + width;
   a.area_y1 = y + height;
   rhi_d3d9_before_write(&a);
   rhi_d3d9_list_area(&a);
}

static void rhi_d3d9_list_rows(unsigned y, unsigned height)
{
   rhi_d3d9_left(0, (int)y, RHI_D3D9_VRAM_W, (int)height);
}

/* The part of @bounds in the drawing area; false when there is none. */
static bool rhi_d3d9_clip(const PS_GPU *g, struct rhi_d3d9_area *bounds)
{
   if (bounds->area_x0 < g->ClipX0)     bounds->area_x0 = g->ClipX0;
   if (bounds->area_y0 < g->ClipY0)     bounds->area_y0 = g->ClipY0;
   if (bounds->area_x1 > g->ClipX1 + 1) bounds->area_x1 = g->ClipX1 + 1;
   if (bounds->area_y1 > g->ClipY1 + 1) bounds->area_y1 = g->ClipY1 + 1;
   return bounds->area_x1 > bounds->area_x0 && bounds->area_y1 > bounds->area_y0;
}

static struct rhi_d3d9_area rhi_d3d9_bounds(const struct rhi_d3d9_draw_vertex *v, unsigned count)
{
   float x0 = v[0].dv_x, x1 = x0, y0 = v[0].dv_y, y1 = y0;
   struct rhi_d3d9_area a;
   while (--count)
   {
      const float x = v[count].dv_x, y = v[count].dv_y;
      if (x < x0) x0 = x;
      if (x > x1) x1 = x;
      if (y < y0) y0 = y;
      if (y > y1) y1 = y;
   }
   /* (a place PGXP gives may be anywhere, and the areas are whole pixels) */
   a.area_x0 = (int)floor(x0 < -4096.0f ? -4096.0f : x0 > 4096.0f ? 4096.0f : x0);
   a.area_y0 = (int)floor(y0 < -4096.0f ? -4096.0f : y0 > 4096.0f ? 4096.0f : y0);
   a.area_x1 = (int)ceil(x1 < -4096.0f ? -4096.0f : x1 > 4096.0f ? 4096.0f : x1);
   a.area_y1 = (int)ceil(y1 < -4096.0f ? -4096.0f : y1 > 4096.0f ? 4096.0f : y1);
   return a;
}

/* What is left to the software rasterizer of a primitive that lies within
 * @bounds. A pixel more each way is for lines, whose
 * last pixels are drawn, and what the line hack makes of thin triangles. */
static void rhi_d3d9_left_drawing(const PS_GPU *g, const struct rhi_d3d9_area *bounds)
{
   struct rhi_d3d9_area a = *bounds;
   rhi_d3d9_end_depth_group();
   a.area_x0 -= 1;
   a.area_y0 -= 1;
   a.area_x1 += 2;
   a.area_y1 += 2;
   if (g->ClipY1 >= RHI_D3D9_VRAM_H)
   {
      a.area_x0 = g->ClipX0;
      a.area_y0 = g->ClipY0;
      a.area_x1 = g->ClipX1 + 1;
      a.area_y1 = g->ClipY1 + 1;
   }
   if (rhi_d3d9_clip(g, &a))
      rhi_d3d9_left(a.area_x0, a.area_y0, a.area_x1 - a.area_x0, a.area_y1 - a.area_y0);
}

/* The blocks of VRAM @width words by @height from (@x, @y) are in, past
 * the last column and row on from the first: whether @a is among them,
 * and with @mark they are noted as sampled. */
static bool rhi_d3d9_sampling(int x, int y, int width, int height,
      const struct rhi_d3d9_area *a, bool mark)
{
   const uint32_t written = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   uint32_t columns;
   int      row;
   x &= RHI_D3D9_VRAM_W - 1;
   if (x + width > RHI_D3D9_VRAM_W)
      columns = rhi_d3d9_block_columns(x, RHI_D3D9_VRAM_W)
              | rhi_d3d9_block_columns(0, x + width - RHI_D3D9_VRAM_W);
   else
      columns = rhi_d3d9_block_columns(x, x + width);
   for (row = y >> 4; row <= (y + height - 1) >> 4; row++)
   {
      const int block = row & (RHI_D3D9_BLOCK_ROWS - 1);
      if (mark)
      {
         rhi_d3d9.d3d9_sampled[block] |= columns;
         rhi_d3d9.d3d9_late_open       = false;
      }
      else if ((columns & written) && block >= a->area_y0 >> 4 && block <= (a->area_y1 - 1) >> 4)
         return true;
   }
   return false;
}

/* The first and the last texels of the page the vertices' texture has:
 * false when they are the window's and not the vertices' own. */
static bool rhi_d3d9_texels(const struct rhi_d3d9_draw_vertex *v, int *least, int *greatest)
{
   bool     own = true;
   unsigned i;
   for (i = 0; i < 2; i++)
   {
      least[i]    = v->dv_limits[i];
      greatest[i] = v->dv_limits[i + 2];
      if (v->dv_window[i] != 256 || least[i] < 0 || greatest[i] > 255)
      {
         least[i]    = v->dv_window[i + 2];
         greatest[i] = least[i] + v->dv_window[i] - 1;
         own         = false;
      }
   }
   return own;
}

/* The same of what the vertices' texture and CLUT are made of. */
static bool rhi_d3d9_texture_in(const struct rhi_d3d9_draw_vertex *v, unsigned draw,
      const struct rhi_d3d9_area *a, bool mark)
{
   const int shift = draw == RHI_D3D9_DRAW_4BPP ? 2 : draw == RHI_D3D9_DRAW_8BPP ? 1 : 0;
   int least[2], greatest[2];
   rhi_d3d9_texels(v, least, greatest);
   if (rhi_d3d9_sampling(v->dv_page[0] + (least[0] >> shift), v->dv_page[1] + least[1],
            (greatest[0] >> shift) - (least[0] >> shift) + 1, greatest[1] - least[1] + 1, a, mark))
      return true;
   return shift && rhi_d3d9_sampling(v->dv_page[2], v->dv_page[3], shift == 2 ? 16 : 256, 1, a, mark);
}

/* @t is to have @a in it too, or with @first nothing else. */
static void rhi_d3d9_take_in(struct rhi_d3d9_area *t, const struct rhi_d3d9_area *a, bool first)
{
   if (first)
      *t = *a;
   if (a->area_x0 < t->area_x0) t->area_x0 = a->area_x0;
   if (a->area_y0 < t->area_y0) t->area_y0 = a->area_y0;
   if (a->area_x1 > t->area_x1) t->area_x1 = a->area_x1;
   if (a->area_y1 > t->area_y1) t->area_y1 = a->area_y1;
}

/* @a was made from what is noted as sampled. */
static void rhi_d3d9_made_from_sampled(const struct rhi_d3d9_area *a)
{
   rhi_d3d9_take_in(&rhi_d3d9.d3d9_textured, a, !rhi_d3d9.d3d9_any_sampled);
   rhi_d3d9.d3d9_any_sampled = true;
}

/* @to was made from @from, which has something of an upload in it. */
static void rhi_d3d9_list_reuse(const struct rhi_d3d9_area *from, const struct rhi_d3d9_area *to)
{
   struct rhi_d3d9_reuse *reuse;
   const bool first = rhi_d3d9.d3d9_reuse_count < RHI_D3D9_MAX_REUSES;
   if (first)
      rhi_d3d9.d3d9_reuse_count++;
   reuse = &rhi_d3d9.d3d9_reuses[rhi_d3d9.d3d9_reuse_count - 1];
   rhi_d3d9_take_in(&reuse->reuse_of, from, first);
   rhi_d3d9_take_in(&reuse->reuse_made, to, first);
}

/* @to was made from @from, which has something of what was drawn from the
 * textures noted as sampled, or was made of that. */
static void rhi_d3d9_list_derived(const struct rhi_d3d9_area *from, const struct rhi_d3d9_area *to)
{
   unsigned i;
   bool     of_it, first;
   if (!rhi_d3d9.d3d9_any_sampled)
      return;
   of_it = rhi_d3d9_overlap(&rhi_d3d9.d3d9_textured, from);
   for (i = 0; i < rhi_d3d9.d3d9_derived_count && !of_it; i++)
      of_it = rhi_d3d9_overlap(&rhi_d3d9.d3d9_derived[i], from);
   if (!of_it)
      return;
   for (i = 0; i < rhi_d3d9.d3d9_derived_count; i++)
   {
      const struct rhi_d3d9_area *d = &rhi_d3d9.d3d9_derived[i];
      if (     d->area_x0 <= to->area_x0 && d->area_x1 >= to->area_x1
            && d->area_y0 <= to->area_y0 && d->area_y1 >= to->area_y1)
         return;
   }
   first = rhi_d3d9.d3d9_derived_count < RHI_D3D9_MAX_DERIVED;
   if (first)
      rhi_d3d9.d3d9_derived_count++;
   rhi_d3d9_take_in(&rhi_d3d9.d3d9_derived[rhi_d3d9.d3d9_derived_count - 1], to, first);
}

/* @to was made from @from, in the picture: from an upload, maybe, or from
 * what was made from one. */
static void rhi_d3d9_made_from_picture(const struct rhi_d3d9_area *from, const struct rhi_d3d9_area *to)
{
   const unsigned count = rhi_d3d9.d3d9_reuse_count;
   unsigned i;
   rhi_d3d9_list_derived(from, to);
   if (!rhi_d3d9.d3d9_any_uploaded)
      return;
   for (i = 0; i < count; i++)
      if (rhi_d3d9_overlap(&rhi_d3d9.d3d9_reuses[i].reuse_made, from))
      {
         const struct rhi_d3d9_area of = rhi_d3d9.d3d9_reuses[i].reuse_of;
         rhi_d3d9_list_reuse(&of, to);
      }
   if (rhi_d3d9_in_blocks(rhi_d3d9.d3d9_uploaded, from))
      rhi_d3d9_list_reuse(from, to);
}

/* Whether a textured draw takes two passes: the texels with the mask bit
 * are blended and the others are not. Added ones are drawn in one, what is
 * there multiplied by the alpha written, unless that is the mask bit the
 * GPU sets on all of them. */
static bool rhi_d3d9_two_passes(unsigned draw, unsigned blend, bool tested, bool mask_bit)
{
   if (draw == RHI_D3D9_DRAW_PLAIN || blend == RHI_D3D9_OVER)
      return false;
   return tested || mask_bit || (blend != RHI_D3D9_ADD && blend != RHI_D3D9_ADD_QUARTER);
}

/* Whether what the vertices draw within @bounds is the same made from a
 * snapshot of @texels, their 15 bit texture's place in VRAM: they do not
 * draw on it, or read each texel before they write there. The rasterizer
 * goes through a sprite, texels and pixels one to one, row by row from the
 * top and in each from the left; of a triangle no more is gone by than
 * that a pixel made of itself is. */
static bool rhi_d3d9_reads_first(const struct rhi_d3d9_draw_vertex *v, unsigned count, bool own,
      const struct rhi_d3d9_area *texels, const struct rhi_d3d9_area *bounds)
{
   /* (rhi_d3d9_texture_place) */
   const float half = rhi_d3d9_on_grid() ? 0.0f : 0.5f;
   const float right = (float)v->dv_page[0] + v->dv_u + half - v->dv_x;
   const float down  = (float)v->dv_page[1] + v->dv_v + half - v->dv_y;
   unsigned i;
   if (!rhi_d3d9_overlap(texels, bounds))
      return true;
   if (!own)
      return false;
   for (i = 0; i < count; i++)
      if (     v[i].dv_q != 1.0f
            || fabs((float)v[i].dv_page[0] + v[i].dv_u + half - v[i].dv_x - right) > 0.015625
            || fabs((float)v[i].dv_page[1] + v[i].dv_v + half - v[i].dv_y - down) > 0.015625)
         return false;
   if (fabs(right) < 0.015625 && fabs(down) < 0.015625)
      return true;
   if (count != 6 || fabs(right - floor(right + 0.5f)) > 0.015625 || fabs(down - floor(down + 0.5f)) > 0.015625)
      return false;
   return down > 0.5f || (down > -0.5f && right > 0.5f);
}

/* Whether the vertices' 15 bit texture, whose place in VRAM goes into
 * @texels, is to be taken from the picture: something in it was drawn by
 * the device, or it is so near to where they draw that the VRAM texture
 * will not do; and the picture has it as it is now. */
static bool rhi_d3d9_from_picture(const struct rhi_d3d9_draw_vertex *v, unsigned count,
      const struct rhi_d3d9_area *bounds, struct rhi_d3d9_area *texels)
{
   int  least[2], greatest[2];
   const bool own = rhi_d3d9_texels(v, least, greatest);
   texels->area_x0 = v->dv_page[0] + least[0];
   texels->area_y0 = v->dv_page[1] + least[1];
   texels->area_x1 = v->dv_page[0] + greatest[0] + 1;
   texels->area_y1 = v->dv_page[1] + greatest[1] + 1;
   return texels->area_x1 <= RHI_D3D9_VRAM_W && texels->area_y1 <= RHI_D3D9_VRAM_H
         && !rhi_d3d9_is_brought(texels)
         && (rhi_d3d9_in_blocks(rhi_d3d9.d3d9_drawn, texels)
            || rhi_d3d9_texture_in(v, RHI_D3D9_DRAW_15BPP, bounds, false))
         && rhi_d3d9_reads_first(v, count, own, texels, bounds);
}

/* A snapshot with @texels, which are in the page at (@page_x, @page_y):
 * the last one, if they are still what it is of, or a new entry; false
 * when the list is full. */
static bool rhi_d3d9_list_snapshot(int page_x, int page_y, const struct rhi_d3d9_area *texels)
{
   struct rhi_d3d9_op *op;
   if (rhi_d3d9.d3d9_snapshot)
   {
      op = &rhi_d3d9_ops[rhi_d3d9.d3d9_snapshot - 1];
      if (op->op_from_x == page_x && op->op_from_y == page_y)
      {
         if (     texels->area_x0 >= op->op_x0 && texels->area_x1 <= op->op_x1
               && texels->area_y0 >= op->op_y0 && texels->area_y1 <= op->op_y1)
            return true;
         if (rhi_d3d9.d3d9_snapshot_grows)
         {
            if (texels->area_x0 < op->op_x0) op->op_x0 = (uint16_t)texels->area_x0;
            if (texels->area_y0 < op->op_y0) op->op_y0 = (uint16_t)texels->area_y0;
            if (texels->area_x1 > op->op_x1) op->op_x1 = (uint16_t)texels->area_x1;
            if (texels->area_y1 > op->op_y1) op->op_y1 = (uint16_t)texels->area_y1;
            return true;
         }
      }
   }
   if (!(op = rhi_d3d9_new_op(0)))
      return false;
   op->op_kind   = RHI_D3D9_OP_SNAPSHOT;
   op->op_from_x = (uint16_t)page_x;
   op->op_from_y = (uint16_t)page_y;
   op->op_x0     = (uint16_t)texels->area_x0;
   op->op_y0     = (uint16_t)texels->area_y0;
   op->op_x1     = (uint16_t)texels->area_x1;
   op->op_y1     = (uint16_t)texels->area_y1;
   rhi_d3d9.d3d9_snapshot       = rhi_d3d9.d3d9_op_count;
   rhi_d3d9.d3d9_snapshot_grows = true;
   return true;
}

/* What the vertices say of a 15 bit texture, in the picture's pixels:
 * the native place half a pixel up and to the left of the middle of one
 * (rhi_d3d9_texture_place) is that pixel. */
static void rhi_d3d9_texture_onto_picture(struct rhi_d3d9_draw_vertex *v, unsigned count)
{
   const int   scale = (int)rhi_d3d9.d3d9_scale;
   const float half  = 0.5f * (float)(scale - 1);
   unsigned k;
   for (; count--; v++)
   {
      v->dv_u = v->dv_u * (float)scale + half * v->dv_q;
      v->dv_v = v->dv_v * (float)scale + half * v->dv_q;
      for (k = 0; k < 4; k++)
      {
         v->dv_limits[k] = (int16_t)(v->dv_limits[k] * scale + (k > 1 ? scale - 1 : 0));
         v->dv_window[k] = (int16_t)(v->dv_window[k] * scale);
      }
   }
}

/* The depth group the vertices' triangle is in, + 1, or 0. A triangle that
 * is not tested ends the group, as one much farther away does (the rules
 * are the other renderers', rhi_pgxp_depth.h). */
static unsigned rhi_d3d9_depth_group(const struct rhi_d3d9_draw_vertex *v, unsigned count,
      const struct rhi_d3d9_area *bounds)
{
   float    farthest = 0.0f;
   unsigned i;
   if (v->dv_z == 0.0f)
   {
      rhi_d3d9_end_depth_group();
      return 0;
   }
   for (i = 0; i < count; i++)
      if (v[i].dv_z > farthest)
         farthest = v[i].dv_z;
   farthest *= 65536.0f;
   if (rhi_d3d9.d3d9_depth_boundary || rhi_pgxp_depth_flush(&rhi_d3d9.d3d9_depth_state, true, farthest))
   {
      rhi_d3d9_end_depth_group();
      if (rhi_d3d9.d3d9_depth_group_count == RHI_D3D9_MAX_DEPTH_GROUPS)
         return 0;
      rhi_d3d9_depth_groups[rhi_d3d9.d3d9_depth_group_count++] = *bounds;
   }
   else
      rhi_d3d9_take_in(&rhi_d3d9_depth_groups[rhi_d3d9.d3d9_depth_group_count - 1], bounds, false);
   rhi_d3d9.d3d9_depth_state.active = true;
   if (farthest > rhi_d3d9.d3d9_depth_state.maximum)
      rhi_d3d9.d3d9_depth_state.maximum = farthest;
   return rhi_d3d9.d3d9_depth_group_count;
}

void rhi_d3d9_begin_pgxp_depth_group(void)
{
   rhi_d3d9.d3d9_depth_boundary = rhi_d3d9.d3d9_depth_state.active;
}

#if defined(TEXTURE_DUMPING_ENABLED)
/* What a pack has for the texture of @v, or none. This is also what has it
 * dumped. */
static HdTextureHandle rhi_d3d9_find_replaced(const struct rhi_d3d9_draw_vertex *v, unsigned draw)
{
   const unsigned shift  = draw == RHI_D3D9_DRAW_4BPP ? 2 : draw == RHI_D3D9_DRAW_8BPP ? 1 : 0;
   const unsigned mask_x = (unsigned)v->dv_window[0] - 1, mask_y = (unsigned)v->dv_window[1] - 1;
   const unsigned least  = (unsigned)v->dv_limits[0] & 0xff, most = (unsigned)v->dv_limits[2];
   bool     fast = false, hit = false;
   UsedMode mode;
   TTRect   rect;
   if (     !rhi_d3d9.d3d9_tracker
         || (draw != RHI_D3D9_DRAW_4BPP && draw != RHI_D3D9_DRAW_8BPP && draw != RHI_D3D9_DRAW_15BPP))
      return hd_handle_make_none();
   mode.mode = shift == 2 ? TextureMode_Palette4bpp : shift == 1 ? TextureMode_Palette8bpp : TextureMode_ABGR1555;
   mode.palette_offset_x = shift ? (unsigned)v->dv_page[2] : 0;
   mode.palette_offset_y = shift ? (unsigned)v->dv_page[3] : 0;
   rect = rhi_sampled_vram_rect((unsigned)v->dv_page[0], (unsigned)v->dv_page[1], least, (unsigned)v->dv_limits[1] & 0xff,
         most, (unsigned)v->dv_limits[3], mask_x, mask_y, (unsigned)v->dv_window[2], (unsigned)v->dv_window[3], shift);
   /* (the last column is not counted, as the other renderers do it: packs
    * go by these) */
   if (mask_x == 0xff && mask_y == 0xff && most <= 255 && (unsigned)v->dv_limits[3] <= 255)
      rect.width = ((most + (1u << shift) - 1) >> shift) - (least >> shift);
   if (!rect.height)
      return hd_handle_make_none();
   return texture_tracker_get_hd_texture_index(rhi_d3d9.d3d9_tracker, rect, &mode, (unsigned)v->dv_page[0],
         (unsigned)v->dv_page[1], &fast, &hit);
}

/* The tracker hears of the last upload once all its words are there, and
 * of what a loaded state has changed in VRAM. */
static void rhi_d3d9_track_written(void)
{
   if (rhi_d3d9.d3d9_track_row1 > rhi_d3d9.d3d9_track_row0)
   {
      TTRect rows;
      rows.x      = 0;
      rows.y      = (unsigned)rhi_d3d9.d3d9_track_row0;
      rows.width  = RHI_D3D9_VRAM_W;
      rows.height = (unsigned)(rhi_d3d9.d3d9_track_row1 - rhi_d3d9.d3d9_track_row0);
      if (rhi_d3d9.d3d9_tracker)
      {
         texture_tracker_vram_loading(true);
         texture_tracker_upload(rhi_d3d9.d3d9_tracker, rows, GPU_get_vram(), 0);
         texture_tracker_vram_loading(false);
      }
   }
   rhi_d3d9.d3d9_track_row0 = RHI_D3D9_VRAM_H;
   rhi_d3d9.d3d9_track_row1 = 0;
   if (!rhi_d3d9.d3d9_track_uploading || GPU_vram_upload_pending())
      return;
   rhi_d3d9.d3d9_track_uploading = false;
   if (rhi_d3d9.d3d9_tracker)
   {
      /* (the words as they came, without a wait for the rasterizer; VRAM
       * when they are not all kept) */
      const uint16_t *words = rhi_d3d9.d3d9_track_partly || GPU_UploadMissing() ? GPU_get_vram() : rhi_d3d9_upload_words;
      const TTRect    all   = rhi_d3d9.d3d9_track_upload;
      TTRect          part;
      for (part.y = all.y; part.y < all.y + all.height; part.y += part.height)
      {
         part.height = all.y + all.height - part.y;
         if (part.y < RHI_D3D9_VRAM_H && part.y + part.height > RHI_D3D9_VRAM_H)
            part.height = RHI_D3D9_VRAM_H - part.y;
         for (part.x = all.x; part.x < all.x + all.width; part.x += part.width)
         {
            TTRect inside;
            part.width = all.x + all.width - part.x;
            if (part.x < RHI_D3D9_VRAM_W && part.x + part.width > RHI_D3D9_VRAM_W)
               part.width = RHI_D3D9_VRAM_W - part.x;
            inside    = part;
            inside.x &= RHI_D3D9_VRAM_W - 1;
            inside.y &= RHI_D3D9_VRAM_H - 1;
            texture_tracker_upload(rhi_d3d9.d3d9_tracker, inside, words, 0);
         }
      }
   }
}
#endif

/* The entry triangles within @bounds can be added to, drawn the same way:
 * the last one, or one before it when nothing listed since lies on them,
 * so that it is the same whether they come before it or after. */
static struct rhi_d3d9_op *rhi_d3d9_join(const struct rhi_d3d9_area *bounds,
      const struct rhi_d3d9_area *clip, unsigned draw, unsigned filter, unsigned blend,
      bool tested, bool mask_bit, unsigned group, unsigned count)
{
   const unsigned last = rhi_d3d9.d3d9_op_count;
   unsigned back;
   if (     rhi_d3d9.d3d9_draw_vertex_count + count > RHI_D3D9_MAX_VERTICES
         || rhi_d3d9.d3d9_stretch_count >= RHI_D3D9_MAX_STRETCHES)
      return NULL;
   for (back = 1; back <= last && back <= RHI_D3D9_JOIN_BACK; back++)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[last - back];
      const bool overlaps = bounds->area_x0 < op->op_x1 && bounds->area_x1 > op->op_x0
         && bounds->area_y0 < op->op_y1 && bounds->area_y1 > op->op_y0;
      if (op->op_kind != RHI_D3D9_OP_TRIANGLES)
         return NULL;
      if (     op->op_depth_group == group
            && op->op_draw == draw && op->op_filter == filter
            && op->op_mask_bit == (uint8_t)mask_bit
#if defined(TEXTURE_DUMPING_ENABLED)
            && hd_handle_eq(&op->op_replaced, &rhi_d3d9.d3d9_replaced)
#endif
            && op->op_blend == blend && op->op_tested == (uint8_t)tested
            /* (two passes over primitives that lie on each other would
             * not be one primitive after the other) */
            && !(overlaps && rhi_d3d9_two_passes(draw, blend, tested, mask_bit))
            && op->op_clip_x0 == clip->area_x0 && op->op_clip_y0 == clip->area_y0
            && op->op_clip_x1 == clip->area_x1 && op->op_clip_y1 == clip->area_y1
            && op->op_vertices + count <= RHI_D3D9_BUFFER_VERTICES)
         return op;
      /* (a depth group is one after the other, from its clear on) */
      if (overlaps || group || op->op_depth_group)
         return NULL;
   }
   return NULL;
}

/* Triangles the device draws, all within @bounds, which is inside the
 * drawing area @clip: @count vertices, or false when they are to be left. */
static bool rhi_d3d9_list_triangles(const struct rhi_d3d9_draw_vertex *vertices, unsigned count,
      unsigned draw, unsigned filter, unsigned blend, bool tested, const struct rhi_d3d9_area *bounds,
      const struct rhi_d3d9_area *clip, bool mask_bit)
{
   struct rhi_d3d9_op  *op = NULL;
   struct rhi_d3d9_area texels;
   unsigned group;
   if (draw == RHI_D3D9_DRAW_15BPP && rhi_d3d9_from_picture(vertices, count, bounds, &texels))
      draw = RHI_D3D9_DRAW_PICTURE;
#if defined(TEXTURE_DUMPING_ENABLED)
   /* (rhi_d3d9_find_replaced, if it is from VRAM) */
   if (draw == RHI_D3D9_DRAW_PLAIN || draw == RHI_D3D9_DRAW_PICTURE)
      rhi_d3d9.d3d9_replaced = hd_handle_make_none();
#endif
   if (draw == RHI_D3D9_DRAW_PICTURE)
      ;
   /* (the CLUT is not in VRAM as the GPU has it) */
   else if ((draw == RHI_D3D9_DRAW_4BPP && rhi_d3d9.d3d9_palette_written[0])
         || (draw == RHI_D3D9_DRAW_8BPP && (rhi_d3d9.d3d9_palette_written[0] || rhi_d3d9.d3d9_palette_written[1])))
      return false;
   /* (it draws on its own texture) */
   else if (draw != RHI_D3D9_DRAW_PLAIN && rhi_d3d9_texture_in(vertices, draw, bounds, false))
      return false;
   rhi_d3d9_before_write(bounds);
   /* (it was as it is now when this was asked, and may not be any more) */
   if (draw == RHI_D3D9_DRAW_PICTURE && rhi_d3d9_is_brought(&texels))
      return false;
   /* (which may have brought something over just now) */
   if ((blend != RHI_D3D9_OVER || tested) && rhi_d3d9_is_brought(bounds))
      return false;
   if (draw == RHI_D3D9_DRAW_PICTURE && !rhi_d3d9_list_snapshot(vertices->dv_page[0], vertices->dv_page[1], &texels))
      return true;
   group = rhi_d3d9_depth_group(vertices, count, bounds);
   op    = rhi_d3d9_join(bounds, clip, draw, filter, blend, tested, mask_bit, group, count);
   if (op)
   {
      if (bounds->area_x0 < op->op_x0) op->op_x0 = (uint16_t)bounds->area_x0;
      if (bounds->area_y0 < op->op_y0) op->op_y0 = (uint16_t)bounds->area_y0;
      if (bounds->area_x1 > op->op_x1) op->op_x1 = (uint16_t)bounds->area_x1;
      if (bounds->area_y1 > op->op_y1) op->op_y1 = (uint16_t)bounds->area_y1;
   }
   else
   {
      /* (none: all of VRAM is to be brought over) */
      if (!(op = rhi_d3d9_new_op(count)))
         return true;
      op->op_kind         = RHI_D3D9_OP_TRIANGLES;
      op->op_draw         = (uint8_t)draw;
      op->op_filter       = (uint8_t)filter;
      op->op_mask_bit     = (uint8_t)mask_bit;
      op->op_blend        = (uint8_t)blend;
      op->op_tested       = (uint8_t)tested;
      op->op_x0           = (uint16_t)bounds->area_x0;
      op->op_y0           = (uint16_t)bounds->area_y0;
      op->op_x1           = (uint16_t)bounds->area_x1;
      op->op_y1           = (uint16_t)bounds->area_y1;
      op->op_clip_x0      = (uint16_t)clip->area_x0;
      op->op_clip_y0      = (uint16_t)clip->area_y0;
      op->op_clip_x1      = (uint16_t)clip->area_x1;
      op->op_clip_y1      = (uint16_t)clip->area_y1;
      op->op_depth_group  = (uint16_t)group;
      op->op_first_stretch = 0;
      op->op_last_stretch  = 0;
      op->op_vertices      = 0;
#if defined(TEXTURE_DUMPING_ENABLED)
      op->op_replaced      = rhi_d3d9.d3d9_replaced;
#endif
   }
   memcpy(&rhi_d3d9_draw_vertices[rhi_d3d9.d3d9_draw_vertex_count], vertices, count * sizeof(*vertices));
   if (draw == RHI_D3D9_DRAW_PICTURE)
      rhi_d3d9_texture_onto_picture(&rhi_d3d9_draw_vertices[rhi_d3d9.d3d9_draw_vertex_count], count);
   if (     op->op_last_stretch
         && rhi_d3d9_stretches[op->op_last_stretch - 1].st_first
            + rhi_d3d9_stretches[op->op_last_stretch - 1].st_count == rhi_d3d9.d3d9_draw_vertex_count)
      rhi_d3d9_stretches[op->op_last_stretch - 1].st_count += count;
   else
   {
      struct rhi_d3d9_stretch *stretch = &rhi_d3d9_stretches[rhi_d3d9.d3d9_stretch_count++];
      stretch->st_first = rhi_d3d9.d3d9_draw_vertex_count;
      stretch->st_count = count;
      stretch->st_next  = 0;
      if (op->op_last_stretch)
         rhi_d3d9_stretches[op->op_last_stretch - 1].st_next = rhi_d3d9.d3d9_stretch_count;
      else
         op->op_first_stretch = rhi_d3d9.d3d9_stretch_count;
      op->op_last_stretch = rhi_d3d9.d3d9_stretch_count;
   }
   op->op_vertices                 += count;
   rhi_d3d9.d3d9_draw_vertex_count += count;
   /* (what it is made of may be under it) */
   rhi_d3d9_snapshot_written(bounds);
   rhi_d3d9_mark_drawn(bounds);
   if (draw == RHI_D3D9_DRAW_PICTURE)
      rhi_d3d9_made_from_picture(&texels, bounds);
   else if (draw != RHI_D3D9_DRAW_PLAIN)
   {
      rhi_d3d9_texture_in(vertices, draw, bounds, true);
      rhi_d3d9_made_from_sampled(bounds);
   }
   return true;
}

static int rhi_d3d9_signed11(uint32_t value)
{
   return (int)((value & 0x7ff) ^ 0x400) - 0x400;
}

/* A command's colour word as a D3DCOLOR, not dithered */
static D3DCOLOR rhi_d3d9_color(uint32_t word)
{
   return ((word & 0xff) << 16) | (word & 0xff00) | ((word >> 16) & 0xff);
}

/* A vertex word: 11 bits and their sign for each of x and y. */
static void rhi_d3d9_vertex_place(const PS_GPU *g, uint32_t word, struct rhi_d3d9_draw_vertex *vertex)
{
   vertex->dv_x = (float)(rhi_d3d9_signed11(word) + g->OffsX);
   vertex->dv_y = (float)(rhi_d3d9_signed11(word >> 16) + g->OffsY);
}

/* Any axis of the texture window: a mask that keeps the low bits of a
 * coordinate and puts others above them, as the size of the part of the
 * page that is repeated and where it is. No size of its own: 0. */
static int rhi_d3d9_window_size(unsigned mask)
{
   const unsigned kept = ~(mask << 3) & 0xff;
   return (kept & (kept + 1)) ? 0 : (int)kept + 1;
}

/* What a command says of its texture, into @v; which draw it takes, or
 * RHI_D3D9_DRAWS when the device does not draw it. */
static unsigned rhi_d3d9_texture(const PS_GPU *g, uint32_t clut, uint32_t page_x, uint32_t page_y,
      uint32_t mode, struct rhi_d3d9_draw_vertex *v)
{
   v->dv_page[0]   = (int16_t)page_x;
   v->dv_page[1]   = (int16_t)page_y;
   v->dv_page[2]   = (int16_t)((clut & 0x3f) << 4);
   v->dv_page[3]   = (int16_t)((clut >> 6) & 0x1ff);
   v->dv_window[0] = (int16_t)rhi_d3d9_window_size(g->tww);
   v->dv_window[1] = (int16_t)rhi_d3d9_window_size(g->twh);
   v->dv_window[2] = (int16_t)((g->twx & g->tww) << 3);
   v->dv_window[3] = (int16_t)((g->twy & g->twh) << 3);
   if (!v->dv_window[0] || !v->dv_window[1] || g->TexDisableAllowChange || g->TexDisable)
      return RHI_D3D9_DRAWS;
   return mode == 0 ? RHI_D3D9_DRAW_4BPP : mode == 1 ? RHI_D3D9_DRAW_8BPP : RHI_D3D9_DRAW_15BPP;
}

/* Three or six vertices of one texture with their own coordinates: the
 * limits, and above 1x where the coordinates are taken. The GPU takes a
 * pixel's at its top left corner and rounds them; the picture's pixels
 * have theirs in the middle, and a native pixel's worth of them are to
 * share the texel at its centre when texels and pixels are one to one. So
 * they are taken half a native pixel up and to the left. At 1x a vertex
 * PGXP has between pixels is still to be cut to a whole one, as the
 * rasterizer cuts it, and keeps the perspective it has where it is. */
static void rhi_d3d9_texture_place(struct rhi_d3d9_draw_vertex *v, unsigned count)
{
   const float x1 = v[1].dv_x - v[0].dv_x, y1 = v[1].dv_y - v[0].dv_y;
   const float x2 = v[2].dv_x - v[0].dv_x, y2 = v[2].dv_y - v[0].dv_y;
   const float across = x1 * y2 - x2 * y1;
   const bool  above  = !rhi_d3d9_on_grid();
   unsigned i, k;
   if (across == 0.0f)
      return;
   for (k = 0; k < 3; k++)
   {
      /* (the coordinates and what divides them, each even across the
       * triangle: how fast it goes to the right and down) */
      float *of[6];
      float a1, a2, right, down;
      for (i = 0; i < count; i++)
         of[i] = k == 0 ? &v[i].dv_u : k == 1 ? &v[i].dv_v : &v[i].dv_q;
      a1    = *of[1] - *of[0];
      a2    = *of[2] - *of[0];
      right = (a1 * y2 - a2 * y1) / across;
      down  = (x1 * a2 - x2 * a1) / across;
      for (i = 0; i < count; i++)
         if (above)
            *of[i] -= 0.5f * (right + down);
         else
            /* (what it is where the vertex goes when it is cut) */
            *of[i] += right * ((float)(int)v[i].dv_x - v[i].dv_x) + down * ((float)(int)v[i].dv_y - v[i].dv_y);
   }
}

static void rhi_d3d9_limits(struct rhi_d3d9_draw_vertex *v, unsigned count, int u0, int v0, int u1, int v1)
{
   unsigned i;
   for (i = 0; i < count; i++)
   {
      v[i].dv_limits[0] = (int16_t)u0;
      v[i].dv_limits[1] = (int16_t)v0;
      v[i].dv_limits[2] = (int16_t)u1;
      v[i].dv_limits[3] = (int16_t)v1;
   }
}

/* The GPU draws on the lines of one field alone, maybe. The device draws on
 * all, as the other renderers do: a picture at 480 lines that is of one
 * moment. VRAM has the other lines as they were a field ago. */
static bool rhi_d3d9_field_drawn(const PS_GPU *g)
{
   return (g->DisplayMode & 0x24) == 0x24;
}

/* What the device draws nothing of: a drawing area past the last row, which
 * is the first one again to the GPU, and what is averaged with what is there
 * and tested against the mask bit, for which no blending does. @blend is how the command's pixels go on what is there. */
static bool rhi_d3d9_drawing_taken(const PS_GPU *g, unsigned blend)
{
   if (blend != RHI_D3D9_OVER || g->MaskEvalAND)
      if (!rhi_d3d9.d3d9_blends || (blend == RHI_D3D9_AVERAGE && g->MaskEvalAND))
         return false;
   return g->ClipY1 < RHI_D3D9_VRAM_H;
}

static struct rhi_d3d9_area rhi_d3d9_drawing_area(const PS_GPU *g)
{
   struct rhi_d3d9_area a;
   a.area_x0 = g->ClipX0;
   a.area_y0 = g->ClipY0;
   a.area_x1 = g->ClipX1 + 1;
   a.area_y1 = g->ClipY1 + 1;
   return a;
}

/* Whether the line hack (gpu_polygon_sub.c) makes a second triangle of
 * this one, to draw the line it stands for: it is half of a rectangle one
 * pixel wide or high, and has the same texel at two corners unless every
 * such triangle is to be taken for a line. */
static bool rhi_d3d9_may_be_line(const struct rhi_d3d9_draw_vertex *v, const struct rhi_d3d9_area *bounds)
{
   unsigned i;
   if (bounds->area_x1 - bounds->area_x0 != 1 && bounds->area_y1 - bounds->area_y0 != 1)
      return false;
   for (i = 0; i < 3; i++)
   {
      const int x = (int)v[i].dv_x, y = (int)v[i].dv_y;
      if ((x != bounds->area_x0 && x != bounds->area_x1) || (y != bounds->area_y0 && y != bounds->area_y1))
         return false;
   }
   if (line_render_mode == 2)
      return true;
   for (i = 0; i < 3; i++)
      if (v[i].dv_u == v[(i + 1) % 3].dv_u && v[i].dv_v == v[(i + 1) % 3].dv_v)
         return true;
   return false;
}

/* Whether a triangle, its coordinates not yet divided by the depth, looks
 * like half of a sprite: at one depth, and one of the coordinates stays
 * the same to the right or down (Calc_UVOffsets_Adjust_Verts's guess). */
static bool rhi_d3d9_like_sprite(const struct rhi_d3d9_draw_vertex *v)
{
   const float x1 = v[1].dv_x - v[0].dv_x, y1 = v[1].dv_y - v[0].dv_y;
   const float x2 = v[2].dv_x - v[0].dv_x, y2 = v[2].dv_y - v[0].dv_y;
   const float u1 = v[1].dv_u - v[0].dv_u, v1 = v[1].dv_v - v[0].dv_v;
   const float u2 = v[2].dv_u - v[0].dv_u, v2 = v[2].dv_v - v[0].dv_v;
   if (v[0].dv_q != v[1].dv_q || v[1].dv_q != v[2].dv_q)
      return false;
   if (x1 * y2 == x2 * y1 || u1 * v2 == u2 * v1)
      return false;
   return u1 * y2 == u2 * y1 || v1 * y2 == v2 * y1 || x1 * u2 == x2 * u1 || x1 * v2 == x2 * v1;
}

/* A vertex in whole pixels, as the software rasterizer has it */
static void rhi_d3d9_cut(struct rhi_d3d9_draw_vertex *vertex)
{
   vertex->dv_x = (float)(int)vertex->dv_x;
   vertex->dv_y = (float)(int)vertex->dv_y;
}

/* A triangle's texture coordinates as the GPU has them at 1x: it steps from
 * one vertex on in 4096ths of a texel, and what is below them of a step is
 * lost, so that a texel's edge in a slanted triangle is a pixel off here and
 * there from where a division puts it. The steps are even across the
 * triangle, which the three vertices are given what they come to at. A
 * triangle whose steps are whole is left as it is. */
static void rhi_d3d9_step_texels(struct rhi_d3d9_draw_vertex *v)
{
   int32_t x[3], y[3];
   int64_t across;
   unsigned i, k, from;
   for (i = 0; i < 3; i++)
   {
      if (v[i].dv_q != 1.0f)
         return;
      x[i] = (int32_t)v[i].dv_x;
      y[i] = (int32_t)v[i].dv_y;
   }
   across = (int64_t)(x[1] - x[0]) * (y[2] - y[1]) - (int64_t)(x[2] - x[1]) * (y[1] - y[0]);
   if (!across)
      return;
   from = rhi_triangle_anchor(x);
   for (k = 0; k < 2; k++)
   {
      float  *of[3];
      int32_t at[3], stepped[3], right, down;
      for (i = 0; i < 3; i++)
      {
         of[i] = k ? &v[i].dv_v : &v[i].dv_u;
         at[i] = (int32_t)*of[i];
      }
      right = (int32_t)(((int64_t)(at[1] - at[0]) * (y[2] - y[1])
               - (int64_t)(at[2] - at[1]) * (y[1] - y[0])) * 4096 / across);
      down  = (int32_t)(((int64_t)(x[1] - x[0]) * (at[2] - at[1])
               - (int64_t)(x[2] - x[1]) * (at[1] - at[0])) * 4096 / across);
      for (i = 0; i < 3; i++)
         stepped[i] = at[from] * 4096 + right * (x[i] - x[from]) + down * (y[i] - y[from]);
      if (stepped[0] == at[0] * 4096 && stepped[1] == at[1] * 4096 && stepped[2] == at[2] * 4096)
         continue;
      /* (half a step more, for what the device's interpolation is off by) */
      for (i = 0; i < 3; i++)
         *of[i] = ((float)stepped[i] + 0.5f) / 4096.0f;
   }
}

/* A polygon's triangle: the command's own, or with @cont a quad's second.
 * With PGXP @precise is its vertices, at the depth in them unless @flat. */
static void rhi_d3d9_polygon(const PS_GPU *g, uint32_t cc, bool cont, const uint32_t *cb,
      const tri_vertex *precise, bool flat)
{
   struct rhi_d3d9_draw_vertex v[3];
   struct rhi_d3d9_area bounds, clip;
   const bool shaded = (cc & 0x10) != 0, textured = (cc & 0x04) != 0, raw = textured && (cc & 0x01);
   const bool dithered = g->dtd && psx_gpu_dither_mode != DITHER_OFF && (textured ? !raw : shaded);
   unsigned draw = RHI_D3D9_DRAW_PLAIN, blend = RHI_D3D9_OVER, filter = RHI_D3D9_NEAREST, i = 0, a, b;
   uint32_t clut = 0;
   bool     taken;

   memset(v, 0, sizeof(v));
   if (cc & 0x02)
      blend = RHI_D3D9_AVERAGE + (g->abr & 3);
   if (cont)
   {
      blend = rhi_d3d9.d3d9_quad_blend;
      v[0] = rhi_d3d9.d3d9_quad_vertex[0];
      v[1] = rhi_d3d9.d3d9_quad_vertex[1];
      v[2] = v[1];
      draw = rhi_d3d9.d3d9_quad_draw;
      i    = 2;
   }
   for (; i < 3; i++)
   {
      if (!i || shaded)
         v[i].dv_color = (raw ? 0x808080ul : rhi_d3d9_color(*cb)) | (dithered ? 0xff000000ul : 0);
      else if (!cont)
         v[i].dv_color = v[0].dv_color;
      if (!i || shaded)
         cb++;
      rhi_d3d9_vertex_place(g, *cb++, &v[i]);
      if (textured)
      {
         v[i].dv_u = (float)(*cb & 0xff);
         v[i].dv_v = (float)((*cb >> 8) & 0xff);
         if (i == 0)
            clut = *cb >> 16;
         else if (i == 1)
         {
            /* (the second vertex brings the page) */
            const uint32_t page = *cb >> 16;
            if (cc & 0x02)
               blend = RHI_D3D9_AVERAGE + ((page >> 5) & 3);
            draw = rhi_d3d9_texture(g, clut, (page & 0xf) * 64, (page & 0x10) * 16, (page >> 7) & 3, &v[1]);
         }
         cb++;
      }
   }
   if (!cont)
   {
      for (i = 0; i < 3; i += 2)
      {
         memcpy(v[i].dv_page, v[1].dv_page, sizeof(v[i].dv_page));
         memcpy(v[i].dv_window, v[1].dv_window, sizeof(v[i].dv_window));
      }
      rhi_d3d9.d3d9_quad_taken = rhi_d3d9_drawing_taken(g, blend) && draw != RHI_D3D9_DRAWS;
   }
   taken = rhi_d3d9.d3d9_quad_taken;
   /* (a quad is two triangles, each drawn or not by itself) */
   rhi_d3d9.d3d9_quad_vertex[0] = v[1];
   rhi_d3d9.d3d9_quad_vertex[1] = v[2];
   rhi_d3d9.d3d9_quad_draw      = draw;
   rhi_d3d9.d3d9_quad_blend     = blend;

   /* The GPU draws no triangle 1024 or more wide or 512 or more high. */
   for (a = 0; a < 3; a++)
      for (b = a + 1; b < 3; b++)
      {
         const float dx = v[a].dv_x - v[b].dv_x, dy = v[a].dv_y - v[b].dv_y;
         if (dx >= 1024.0f || dx <= -1024.0f || dy >= 512.0f || dy <= -512.0f)
            return;
      }
   bounds = rhi_d3d9_bounds(v, 3);
   for (i = 0; i < 3; i++)
      v[i].dv_q = 1.0f;
   if (textured && line_render_mode && !(cc & 0x08) && rhi_d3d9_may_be_line(v, &bounds))
      taken = false;
   if (precise)
   {
      const bool deep = textured && !flat && PGXP_texture_correction_enabled();
      float nearest = precise[0].precise[2];
      for (i = 1; i < 3; i++)
         if (precise[i].precise[2] < nearest)
            nearest = precise[i].precise[2];
      for (i = 0; i < 3; i++)
      {
         v[i].dv_x = precise[i].precise[0];
         v[i].dv_y = precise[i].precise[1];
         if (deep)
            v[i].dv_q = nearest / precise[i].precise[2];
         else if (rhi_d3d9_on_grid())
            rhi_d3d9_cut(&v[i]);
      }
      bounds = rhi_d3d9_bounds(v, 3);
      if (rhi_d3d9.d3d9_depth && psx_pgxp_depth_test)
      {
         float farthest;
         if (rhi_pgxp_depth_valid(&precise[0].precise[2], sizeof(precise[0]), 3,
                  deep && blend == RHI_D3D9_OVER && !g->MaskEvalAND, &farthest))
            for (i = 0; i < 3; i++)
               v[i].dv_z = precise[i].precise[2] / 65536.0f;
      }
   }
   if (textured)
   {
      float least_u = v[0].dv_u, least_v = v[0].dv_v, greatest_u = least_u, greatest_v = least_v;
      for (i = 1; i < 3; i++)
      {
         if (v[i].dv_u < least_u)    least_u    = v[i].dv_u;
         if (v[i].dv_v < least_v)    least_v    = v[i].dv_v;
         if (v[i].dv_u > greatest_u) greatest_u = v[i].dv_u;
         if (v[i].dv_v > greatest_v) greatest_v = v[i].dv_v;
      }
      rhi_d3d9_limits(v, 3, (int)least_u, (int)least_v, (int)greatest_u, (int)greatest_v);
#if defined(TEXTURE_DUMPING_ENABLED)
      /* (what is left to the rasterizer is dumped as well) */
      rhi_d3d9.d3d9_replaced = rhi_d3d9_find_replaced(v, draw);
#endif
   }
   if (taken)
   {
      struct rhi_d3d9_area drawn = bounds;
      clip = rhi_d3d9_drawing_area(g);
      if (!rhi_d3d9_clip(g, &drawn))
         return;
      if (textured)
      {
         filter = rhi_d3d9_filter();
         if (rhi_d3d9.d3d9_flat_nearest > (blend != RHI_D3D9_OVER ? 1u : 0u) && rhi_d3d9_like_sprite(v))
            filter = RHI_D3D9_NEAREST;
         for (i = 0; i < 3; i++)
         {
            v[i].dv_u *= v[i].dv_q;
            v[i].dv_v *= v[i].dv_q;
         }
         rhi_d3d9_texture_place(v, 3);
         if (rhi_d3d9_on_grid())
         {
            for (i = 0; i < 3; i++)
               rhi_d3d9_cut(&v[i]);
            if (filter == RHI_D3D9_NEAREST)
               rhi_d3d9_step_texels(v);
         }
      }
      if (rhi_d3d9_list_triangles(v, 3, draw, filter, blend, g->MaskEvalAND != 0, &drawn, &clip, g->MaskSetOR != 0))
         return;
   }
   rhi_d3d9_left_drawing(g, &bounds);
}

/* Two triangles for the rectangle (@x, @y), @width by @height */
static void rhi_d3d9_rectangle(struct rhi_d3d9_draw_vertex *v, int x, int y, int width, int height)
{
   static const uint8_t corner[6] = { 0, 1, 2, 1, 3, 2 };
   unsigned i;
   for (i = 0; i < 6; i++)
   {
      v[i].dv_x = (float)(corner[i] & 1 ? x + width : x);
      v[i].dv_y = (float)(corner[i] & 2 ? y + height : y);
   }
}

/* The texels from (@u, @v) on for the sprite, or the piece of one, that is in the vertices */
static void rhi_d3d9_sprite_texels(const PS_GPU *g, struct rhi_d3d9_draw_vertex *vertices, int x, int y, int width,
      int height, unsigned u, unsigned v)
{
   const int left = (g->SpriteFlip & 0x1000) ? -1 : 1, up = (g->SpriteFlip & 0x2000) ? -1 : 1;
   const int u0 = (int)u | (left < 0 ? 1 : 0), v0 = (int)v;
   const int u1 = u0 + left * (width - 1), v1 = v0 + up * (height - 1);
   unsigned i;
   for (i = 0; i < 6; i++)
   {
      vertices[i].dv_u = (float)(u0 + left * ((int)vertices[i].dv_x - x));
      vertices[i].dv_v = (float)(v0 + up * ((int)vertices[i].dv_y - y));
      vertices[i].dv_q = 1.0f;
   }
   rhi_d3d9_limits(vertices, 6, left < 0 ? u1 : u0, up < 0 ? v1 : v0, left < 0 ? u0 : u1, up < 0 ? v0 : v1);
   rhi_d3d9_texture_place(vertices, 6);
}

static void rhi_d3d9_sprite(const PS_GPU *g, uint32_t cc, const uint32_t *cb)
{
   struct rhi_d3d9_draw_vertex v[6];
   struct rhi_d3d9_area bounds, clip;
   const bool textured = (cc & 0x04) != 0;
   const uint32_t *words = cb + 2;
   const D3DCOLOR color  = textured && (cc & 0x01) ? 0x808080ul : rhi_d3d9_color(cb[0]);
   const int x = rhi_d3d9_signed11((uint32_t)(rhi_d3d9_signed11(cb[1]) + g->OffsX));
   const int y = rhi_d3d9_signed11((uint32_t)(rhi_d3d9_signed11(cb[1] >> 16) + g->OffsY));
   int      width, height;
   uint32_t texel = 0;
   const unsigned blend = (cc & 0x02) ? RHI_D3D9_AVERAGE + (g->abr & 3) : RHI_D3D9_OVER;
   unsigned draw  = RHI_D3D9_DRAW_PLAIN, filter = RHI_D3D9_NEAREST, i;

   if (textured)
      texel = *words++;
   switch ((cc >> 3) & 3)
   {
      case 0:
         width  = *words & 0x3ff;
         height = (*words >> 16) & 0x1ff;
         break;
      case 1:  width = height = 1;  break;
      case 2:  width = height = 8;  break;
      default: width = height = 16; break;
   }
   bounds.area_x0 = x;
   bounds.area_y0 = y;
   bounds.area_x1 = x + width;
   bounds.area_y1 = y + height;
   if (!width || !height)
      return;
   memset(v, 0, sizeof(v));
   if (textured)
   {
      draw = rhi_d3d9_texture(g, texel >> 16, g->TexPageX, g->TexPageY, g->TexMode, &v[0]);
#if defined(TEXTURE_DUMPING_ENABLED)
      rhi_d3d9_sprite_texels(g, v, x, y, width, height, texel & 0xff, (texel >> 8) & 0xff);
      rhi_d3d9.d3d9_replaced = rhi_d3d9_find_replaced(v, draw);
#endif
   }
   if (rhi_d3d9_drawing_taken(g, blend) && draw != RHI_D3D9_DRAWS)
   {
      struct rhi_d3d9_area drawn = bounds;
      clip = rhi_d3d9_drawing_area(g);
      if (!rhi_d3d9_clip(g, &drawn))
         return;
      for (i = 0; i < 6; i++)
      {
         v[i]          = v[0];
         v[i].dv_color = color;
      }
      if (textured && rhi_d3d9.d3d9_sprites_nearest <= (blend != RHI_D3D9_OVER ? 1u : 0u))
         filter = rhi_d3d9_filter();
      if (textured && (texel & 1) && !(g->SpriteFlip & 0x1000)
#if defined(TEXTURE_DUMPING_ENABLED)
            /* (as rhi_intf_repeats_texels) */
            && !rhi_d3d9.d3d9_replace_wanted
#endif
            && (filter == RHI_D3D9_NEAREST || rhi_d3d9.d3d9_scale == 1))
      {
         /* It starts at an odd texel: runs of columns whose texels are one after the other, in what the texture
          * window leaves of them. */
         const unsigned line = 16u >> (draw == RHI_D3D9_DRAW_4BPP ? 0 : draw == RHI_D3D9_DRAW_8BPP ? 1 : 2);
         unsigned first = gpu_sprite_odd_column(g, (uint8_t)texel, 0, line), last = first;
         int from = 0, column;
         for (i = 0; i < 6; i++)
         {
            v[i].dv_window[0] = 256;
            v[i].dv_window[2] = 0;
         }
         for (column = 1; column <= width; column++)
         {
            const unsigned next = column < width ? gpu_sprite_odd_column(g, (uint8_t)texel, column, line) : 0;
            struct rhi_d3d9_area piece = bounds;
            if (column < width && next == last + 1)
            {
               last = next;
               continue;
            }
            piece.area_x0 = x + from;
            piece.area_x1 = x + column;
            if (rhi_d3d9_clip(g, &piece))
            {
               rhi_d3d9_rectangle(v, x + from, y, column - from, height);
               rhi_d3d9_sprite_texels(g, v, x + from, y, column - from, height, first, (texel >> 8) & 0xff);
               if (!rhi_d3d9_list_triangles(v, 6, draw, filter, blend, g->MaskEvalAND != 0, &piece, &clip,
                        g->MaskSetOR != 0))
                  break;
            }
            from  = column;
            first = last = next;
         }
         if (column > width)
            return;
      }
      else
      {
         rhi_d3d9_rectangle(v, x, y, width, height);
         if (textured)
            rhi_d3d9_sprite_texels(g, v, x, y, width, height, texel & 0xff, (texel >> 8) & 0xff);
         if (rhi_d3d9_list_triangles(v, 6, draw, filter, blend, g->MaskEvalAND != 0, &drawn, &clip, g->MaskSetOR != 0))
            return;
      }
   }
   rhi_d3d9_left_drawing(g, &bounds);
}

/* A line, or with @cont a further vertex of one. The GPU draws a pixel in
 * every column of a line that is wider than it is high, or in every row of
 * one that is not. Above 1x that is a slanting strip one native pixel
 * thick, through the middles of the pixels at its ends and to their far
 * sides. At 1x lines are left to the rasterizer, but for 32 bpp, where what
 * it draws, and what is blended on that, has the console's colours only. */
static void rhi_d3d9_line(const PS_GPU *g, uint32_t cc, bool cont, const uint32_t *cb)
{
   static const uint8_t corner[6] = { 0, 1, 2, 1, 3, 2 };
   struct rhi_d3d9_draw_vertex v[6], end[2];
   struct rhi_d3d9_area bounds, drawn, clip;
   const bool dithered  = g->dtd && psx_gpu_dither_mode != DITHER_OFF;
   const unsigned blend = (cc & 0x02) ? RHI_D3D9_AVERAGE + (g->abr & 3) : RHI_D3D9_OVER;
   unsigned i;

   memset(end, 0, sizeof(end));
   if (cont)
      end[0] = rhi_d3d9.d3d9_quad_vertex[0];
   else
   {
      end[0].dv_color = rhi_d3d9_color(cb[0]);
      rhi_d3d9_vertex_place(g, cb[1], &end[0]);
      cb += 2;
   }
   end[1].dv_color = (cc & 0x10) ? rhi_d3d9_color(*cb++) : end[0].dv_color;
   rhi_d3d9_vertex_place(g, *cb, &end[1]);
   for (i = 0; i < 2; i++)
      end[i].dv_color = (end[i].dv_color & 0xfffffful) | (dithered ? 0xff000000ul : 0);
   rhi_d3d9.d3d9_quad_vertex[0] = end[1];
   bounds = rhi_d3d9_bounds(end, 2);
   if (bounds.area_x1 - bounds.area_x0 >= 1024 || bounds.area_y1 - bounds.area_y0 >= 512)
      return;
   if ((!rhi_d3d9_on_grid() || rhi_d3d9.d3d9_wide || rhi_d3d9_field_drawn(g)) && rhi_d3d9_drawing_taken(g, blend))
   {
      const bool wide = bounds.area_x1 - bounds.area_x0 > bounds.area_y1 - bounds.area_y0;
      float length, slant, from = 0.0f;
      if (wide ? end[0].dv_x > end[1].dv_x : end[0].dv_y > end[1].dv_y)
      {
         const struct rhi_d3d9_draw_vertex first = end[0];
         end[0] = end[1];
         end[1] = first;
      }
      length = wide ? end[1].dv_x - end[0].dv_x : end[1].dv_y - end[0].dv_y;
      /* (how far it goes aside in half a pixel of its length) */
      slant  = length > 0.0f ? 0.5f * (wide ? end[1].dv_y - end[0].dv_y : end[1].dv_x - end[0].dv_x) / length : 0.0f;
      /* At 1x a pixel is where its number is and has the line if that is
       * less than half a pixel aside; just between two the GPU takes the
       * lower one of a line that goes down to the right, and else the one
       * above or to the left. */
      if (rhi_d3d9_on_grid())
         from  = -0.5f + slant + (wide && slant >= 0.0f ? 1.0f / 256.0f : -1.0f / 256.0f);
      for (i = 0; i < 6; i++)
      {
         const unsigned last = corner[i] & 1;
         const float on    = last ? 1.0f : 0.0f;
         const float aside = (corner[i] & 2 ? 1.0f : 0.0f) + (last ? slant : -slant) + from;
         v[i] = end[last];
         v[i].dv_x += wide ? on : aside;
         v[i].dv_y += wide ? aside : on;
      }
      drawn = bounds;
      drawn.area_x0 -= 1;
      drawn.area_y0 -= 1;
      drawn.area_x1 += 2;
      drawn.area_y1 += 2;
      clip = rhi_d3d9_drawing_area(g);
      if (!rhi_d3d9_clip(g, &drawn))
         return;
      if (rhi_d3d9_list_triangles(v, 6, RHI_D3D9_DRAW_PLAIN, RHI_D3D9_NEAREST, blend, g->MaskEvalAND != 0,
               &drawn, &clip, g->MaskSetOR != 0))
         return;
   }
   rhi_d3d9_left_drawing(g, &bounds);
}

/* A fill: 16 pixel columns, no clipping, no mask bit. */
static void rhi_d3d9_fill(const PS_GPU *g, const uint32_t *cb)
{
   struct rhi_d3d9_draw_vertex v[6];
   const int x      = (int)(cb[1] & 0x3f0);
   const int y      = (int)((cb[1] >> 16) & 0x1ff);
   const int width  = (int)(((cb[2] & 0x3ff) + 0xf) & ~0xfu);
   const int height = (int)((cb[2] >> 16) & 0x1ff);
   if (!width || !height)
      return;
#if defined(TEXTURE_DUMPING_ENABLED)
   if (rhi_d3d9.d3d9_tracker)
   {
      TTRect filled;
      filled.x      = (unsigned)x;
      filled.y      = (unsigned)y;
      filled.width  = (unsigned)width;
      filled.height = (unsigned)height;
      texture_tracker_clearRegion(rhi_d3d9.d3d9_tracker, filled, (uint16_t)(((cb[0] >> 3) & 0x1f)
               | (((cb[0] >> 11) & 0x1f) << 5) | (((cb[0] >> 19) & 0x1f) << 10)));
   }
#endif
   if (x + width <= RHI_D3D9_VRAM_W && y + height <= RHI_D3D9_VRAM_H)
   {
      static const struct rhi_d3d9_area all = { 0, 0, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H };
      struct rhi_d3d9_area bounds;
      int i;
      bounds.area_x0 = x;
      bounds.area_y0 = y;
      bounds.area_x1 = x + width;
      bounds.area_y1 = y + height;
      memset(v, 0, sizeof(v));
      rhi_d3d9_rectangle(v, x, y, width, height);
      /* (it writes words: of its colour's bytes five bits, which are as
       * much of 255 where the picture has all of a byte) */
      v[0].dv_color = rhi_d3d9_color(cb[0]) & 0xf8f8f8ul;
      if (rhi_d3d9.d3d9_wide)
         v[0].dv_color |= (v[0].dv_color >> 5) & 0x070707ul;
      for (i = 1; i < 6; i++)
         v[i].dv_color = v[0].dv_color;
      for (i = y; i < y + height; i++)
         rhi_d3d9.d3d9_rows_listed[i] = 1;
      rhi_d3d9_list_triangles(v, 6, RHI_D3D9_DRAW_PLAIN, RHI_D3D9_NEAREST, RHI_D3D9_OVER, false, &bounds, &all, false);
      rhi_d3d9_filled(&bounds);
      return;
   }
   rhi_d3d9_left(x, y, width, height);
}

/* A copy's or an upload's rectangle: no size is the largest. */
static void rhi_d3d9_left_transfer(uint32_t place, uint32_t size)
{
   const int width = (int)(size & 0x3ff), height = (int)((size >> 16) & 0x1ff);
   rhi_d3d9_left((int)(place & 0x3ff), (int)((place >> 16) & 0x1ff),
         width ? width : RHI_D3D9_VRAM_W, height ? height : RHI_D3D9_VRAM_H);
}

/* An upload's or a copy's place in VRAM: false when it goes on past the
 * last column or row to the first. */
static bool rhi_d3d9_transfer_area(uint32_t place, uint32_t size, struct rhi_d3d9_area *a)
{
   const int width = (int)(size & 0x3ff), height = (int)((size >> 16) & 0x1ff);
   a->area_x0 = (int)(place & 0x3ff);
   a->area_y0 = (int)((place >> 16) & 0x1ff);
   a->area_x1 = a->area_x0 + (width ? width : RHI_D3D9_VRAM_W);
   a->area_y1 = a->area_y0 + (height ? height : RHI_D3D9_VRAM_H);
   return a->area_x1 <= RHI_D3D9_VRAM_W && a->area_y1 <= RHI_D3D9_VRAM_H;
}

/* The entry for an upload or a copy the device makes, or NULL: it is to
 * be left, or with @listed set all of VRAM is brought over. */
static struct rhi_d3d9_op *rhi_d3d9_list_transfer(unsigned kind, const struct rhi_d3d9_area *a,
      bool tested, bool mask_bit, bool *listed)
{
   struct rhi_d3d9_op *op;
   int row;
   *listed = false;
   rhi_d3d9_end_depth_group();
   if (tested && !rhi_d3d9.d3d9_blends)
      return NULL;
   rhi_d3d9_before_write(a);
   if (tested && rhi_d3d9_is_brought(a))
      return NULL;
   *listed = true;
   for (row = a->area_y0; row < a->area_y1; row++)
      rhi_d3d9.d3d9_rows_listed[row] = 1;
   if (!(op = rhi_d3d9_new_op(0)))
      return NULL;
   op->op_kind     = (uint8_t)kind;
   op->op_blend    = RHI_D3D9_OVER;
   op->op_tested   = (uint8_t)tested;
   op->op_mask_bit = (uint8_t)mask_bit;
   op->op_x0       = (uint16_t)a->area_x0;
   op->op_y0       = (uint16_t)a->area_y0;
   op->op_x1       = (uint16_t)a->area_x1;
   op->op_y1       = (uint16_t)a->area_y1;
   if (!tested)
      rhi_d3d9_filled(a);
   return op;
}

/* The last upload, all of whose words are kept or will be when anything
 * is drawn on it. */
static void rhi_d3d9_list_upload(void)
{
   const struct rhi_d3d9_area *a = &rhi_d3d9.d3d9_upload_area;
   const uint32_t columns = rhi_d3d9_block_columns(a->area_x0, a->area_x1);
   bool listed = false, over_upload = false;
   unsigned i;
   int  row;
   /* (Of two uploads to one place only the last one's words are kept. That
    * does when it covers the other, and not when it leaves pixels of it.) */
   for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
      over_upload = over_upload || (rhi_d3d9.d3d9_uploaded[row] & columns);
   for (i = 0; i < rhi_d3d9.d3d9_reuse_count; i++)
      if (rhi_d3d9_overlap(&rhi_d3d9.d3d9_reuses[i].reuse_of, a))
      {
         const struct rhi_d3d9_area made = rhi_d3d9.d3d9_reuses[i].reuse_made;
         rhi_d3d9.d3d9_reuses[i--] = rhi_d3d9.d3d9_reuses[--rhi_d3d9.d3d9_reuse_count];
         rhi_d3d9_before_write(&made);
         rhi_d3d9_list_area(&made);
      }
   if (!(over_upload && rhi_d3d9.d3d9_upload_tested)
         && rhi_d3d9_list_transfer(RHI_D3D9_OP_UPLOAD, a, rhi_d3d9.d3d9_upload_tested,
            rhi_d3d9.d3d9_upload_mask_bit, &listed))
   {
      for (row = a->area_y0 >> 4; row <= (a->area_y1 - 1) >> 4; row++)
         rhi_d3d9.d3d9_uploaded[row] |= columns;
      rhi_d3d9.d3d9_any_uploaded = true;
      rhi_d3d9.d3d9_upload_open  = true;
   }
   else if (!listed)
      rhi_d3d9_left(a->area_x0, a->area_y0, a->area_x1 - a->area_x0, a->area_y1 - a->area_y0);
}

/* The next command, or the end of the list, has come: an upload that
 * does not have all its words is what it has written so far, and one that
 * is what was there has written nothing. */
static void rhi_d3d9_end_upload(void)
{
   if (rhi_d3d9.d3d9_upload_compared)
   {
      rhi_d3d9.d3d9_upload_compared = false;
      if (!GPU_UploadMissing() && !GPU_UploadChanged())
      {
         int row;
         for (row = rhi_d3d9.d3d9_upload_area.area_y0; row < rhi_d3d9.d3d9_upload_area.area_y1; row++)
            rhi_d3d9.d3d9_rows_listed[row] = 1;
         rhi_d3d9.d3d9_upload_remembered = false;
         return;
      }
      rhi_d3d9_list_upload();
   }
   if (rhi_d3d9.d3d9_upload_remembered && !GPU_UploadMissing())
   {
      rhi_d3d9.d3d9_upload_remembered = false;
      rhi_d3d9_remember_upload();
   }
   if (!rhi_d3d9.d3d9_upload_open)
      return;
   rhi_d3d9.d3d9_upload_open = false;
   if (GPU_UploadMissing() && rhi_d3d9.d3d9_op_count)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[rhi_d3d9.d3d9_op_count - 1];
      if (op->op_kind == RHI_D3D9_OP_UPLOAD)
      {
         rhi_d3d9.d3d9_op_count--;
         rhi_d3d9_list_area(&rhi_d3d9.d3d9_upload_area);
      }
   }
}

/* Where an upload goes: no size is the largest. */
static void rhi_d3d9_transfer_to(uint32_t place, uint32_t size)
{
   const int width = (int)(size & 0x3ff), height = (int)((size >> 16) & 0x1ff);
   rhi_d3d9.d3d9_transfer_x      = (int)(place & 0x3ff);
   rhi_d3d9.d3d9_transfer_y      = (int)((place >> 16) & 0x1ff);
   rhi_d3d9.d3d9_transfer_width  = width ? width : RHI_D3D9_VRAM_W;
   rhi_d3d9.d3d9_transfer_height = height ? height : RHI_D3D9_VRAM_H;
   rhi_d3d9.d3d9_transfer_coming = true;
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9.d3d9_track_upload.x      = (unsigned)rhi_d3d9.d3d9_transfer_x;
   rhi_d3d9.d3d9_track_upload.y      = (unsigned)rhi_d3d9.d3d9_transfer_y;
   rhi_d3d9.d3d9_track_upload.width  = (unsigned)rhi_d3d9.d3d9_transfer_width;
   rhi_d3d9.d3d9_track_upload.height = (unsigned)rhi_d3d9.d3d9_transfer_height;
   rhi_d3d9.d3d9_track_uploading     = rhi_d3d9.d3d9_tracker != NULL;
   rhi_d3d9.d3d9_track_partly        = false;
#endif
}

static void rhi_d3d9_left_upload(void)
{
   rhi_d3d9_left(rhi_d3d9.d3d9_transfer_x, rhi_d3d9.d3d9_transfer_y,
         rhi_d3d9.d3d9_transfer_width, rhi_d3d9.d3d9_transfer_height);
}

static void rhi_d3d9_upload(const PS_GPU *g, const uint32_t *cb)
{
   rhi_d3d9_transfer_to(cb[1], cb[2]);
   rhi_d3d9.d3d9_upload_known    = rhi_d3d9_transfer_area(cb[1], cb[2], &rhi_d3d9.d3d9_upload_area);
   rhi_d3d9.d3d9_upload_tested   = g->MaskEvalAND != 0;
   rhi_d3d9.d3d9_upload_mask_bit = g->MaskSetOR != 0;
   /* (the words kept are what is written without a mask alone) */
   rhi_d3d9.d3d9_upload_remembered = rhi_d3d9.d3d9_upload_known && !g->MaskEvalAND && !g->MaskSetOR;
   if (rhi_d3d9.d3d9_upload_remembered && rhi_d3d9_upload_on_intact())
   {
      /* (listed once its words are there, if they are not the same) */
      rhi_d3d9_end_depth_group();
      rhi_d3d9.d3d9_upload_compared = true;
   }
   else if (rhi_d3d9.d3d9_upload_known)
      rhi_d3d9_list_upload();
   else
      rhi_d3d9_left_transfer(cb[1], cb[2]);
}

/* Whether a copy a part at a time (rhi_d3d9_draw_copy) is the GPU's, which
 * goes row by row from the top and in each from the left: the two places
 * do not lie on each other, or all is read before it is written on. */
static bool rhi_d3d9_copy_in_parts(const struct rhi_d3d9_area *from, const struct rhi_d3d9_area *to)
{
   if (     from->area_x0 >= to->area_x1 || to->area_x0 >= from->area_x1
         || from->area_y0 >= to->area_y1 || to->area_y0 >= from->area_y1)
      return true;
   if (to->area_y0 == from->area_y0)
      return to->area_x0 < from->area_x0;
   /* (down: a row copied from is one copied to before, so no more of them at
    * a time than it is moved by, and not in too many goes) */
   if (to->area_y0 > from->area_y0)
      return to->area_y1 - to->area_y0 <= (to->area_y0 - from->area_y0) * RHI_D3D9_MAX_STRIPS;
   return (to->area_x0 <= from->area_x0 || to->area_x1 - to->area_x0 <= RHI_D3D9_COPY_SIZE);
}

/* A copy: of the picture, if what is copied is not brought over from the
 * end of the frame. */
static void rhi_d3d9_copy(const PS_GPU *g, const uint32_t *cb)
{
   struct rhi_d3d9_area from, to;
   struct rhi_d3d9_op *op;
   bool listed = false, of_drawn;
#if defined(TEXTURE_DUMPING_ENABLED)
   if (rhi_d3d9.d3d9_tracker && ((cb[1] ^ cb[2]) & 0x1ff03ff))
   {
      TTRect source, target;
      source.x      = cb[1] & 0x3ff;
      source.y      = (cb[1] >> 16) & 0x1ff;
      source.width  = (cb[3] & 0x3ff) ? cb[3] & 0x3ff : RHI_D3D9_VRAM_W;
      source.height = ((cb[3] >> 16) & 0x1ff) ? (cb[3] >> 16) & 0x1ff : RHI_D3D9_VRAM_H;
      target        = source;
      target.x      = cb[2] & 0x3ff;
      target.y      = (cb[2] >> 16) & 0x1ff;
      texture_tracker_blit(rhi_d3d9.d3d9_tracker, target, source);
   }
#endif
   if (     rhi_d3d9_transfer_area(cb[1], cb[3], &from) && rhi_d3d9_transfer_area(cb[2], cb[3], &to)
         && rhi_d3d9_copy_in_parts(&from, &to)
         && !rhi_d3d9_is_brought(&from))
   {
      of_drawn = rhi_d3d9_in_blocks(rhi_d3d9.d3d9_drawn, &from);
      op = rhi_d3d9_list_transfer(RHI_D3D9_OP_COPY, &to, g->MaskEvalAND != 0, g->MaskSetOR != 0, &listed);
      /* (listing it may have brought over what it is of) */
      if (op && rhi_d3d9_is_brought(&from))
      {
         rhi_d3d9.d3d9_op_count--;
         listed = false;
      }
      else if (op)
      {
         /* (it goes by way of the texture a snapshot is in) */
         rhi_d3d9.d3d9_snapshot = 0;
         if (of_drawn)
            rhi_d3d9_mark_drawn(&to);
         op->op_from_x = (uint16_t)from.area_x0;
         op->op_from_y = (uint16_t)from.area_y0;
         rhi_d3d9_made_from_picture(&from, &to);
      }
   }
   if (!listed)
      rhi_d3d9_left_transfer(cb[2], cb[3]);
}

/* Rows @y0 to @y1 of VRAM, between the blocks' columns @first and @last,
 * are not as they were when the picture was made. */
static void rhi_d3d9_rows_changed(int y0, int y1, int first, int last)
{
   struct rhi_d3d9_area a;
   int row;
   a.area_x0 = first * 32;
   a.area_y0 = y0;
   a.area_x1 = last * 32 + 32;
   a.area_y1 = y1;
   for (row = y0 >> 4; row <= (y1 - 1) >> 4; row++)
      rhi_d3d9.d3d9_marked[row] |= rhi_d3d9_block_columns(a.area_x0, a.area_x1);
   rhi_d3d9.d3d9_any_marked = true;
   rhi_d3d9_intact_written(&a);
   rhi_d3d9_list_area(&a);
}

/* The marked blocks as the state that was just loaded has them */
static void rhi_d3d9_keep_loaded(const PS_GPU *g)
{
   int row, y, column;
   if (!rhi_d3d9.d3d9_loaded_wanted || rhi_d3d9.d3d9_picture_whole || g->upscale_factor != 1)
      return;
   for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row++)
   {
      const uint32_t columns = rhi_d3d9.d3d9_marked[row];
      /* (it was the load that wrote them) */
      rhi_d3d9.d3d9_written[row] &= ~columns;
      rhi_d3d9.d3d9_loaded[row]   = columns;
      for (y = columns ? row * 16 : row * 16 + 16; y < row * 16 + 16; y++)
         for (column = 0; column < 32; column++)
            if (columns & (1ul << column))
               memcpy(&rhi_d3d9_loaded_words[y * RHI_D3D9_VRAM_W + column * 32],
                     &g->vram[(size_t)y * g->native_row_stride + column * 32], 32 * sizeof(uint16_t));
   }
}

/* A state was loaded. The picture stays where VRAM is what it was at the
 * last frame, at the internal resolution; what is not comes from VRAM. */
static void rhi_d3d9_loaded(const PS_GPU *g)
{
   const uint16_t *changed = GPU_LoadedVRAM();
   uint8_t  rows[RHI_D3D9_VRAM_H];
   int      y, y0 = 0, first = 32, last = -1;
   bool     coming = rhi_d3d9.d3d9_transfer_coming;

   rhi_d3d9_palette_loaded(g);
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9.d3d9_track_uploading = false;
#endif
   /* (of an upload it is half way through the first words are not kept) */
   rhi_d3d9.d3d9_upload_known      = false;
   rhi_d3d9.d3d9_upload_open       = false;
   rhi_d3d9.d3d9_upload_remembered = false;
   rhi_d3d9.d3d9_upload_compared   = false;
   if (!changed || rhi_d3d9.d3d9_picture_whole || !rhi_d3d9.d3d9_scale)
   {
      rhi_d3d9_mark_all();
      rhi_d3d9.d3d9_intact_count = 0;
#if defined(TEXTURE_DUMPING_ENABLED)
      rhi_d3d9.d3d9_track_row0 = 0;
      rhi_d3d9.d3d9_track_row1 = RHI_D3D9_VRAM_H;
#endif
      coming = false;
   }
   else
   {
      rhi_d3d9_forget_list();
      if (!GPU_TakeWrittenRows(rows))
         memset(rows, 0, sizeof(rows));
      /* The columns of the changed rows of 16 at a time, and one area as
       * long as they stay the same */
      for (y = 0; y < RHI_D3D9_VRAM_H; y += 16)
      {
         int in_first = 32, in_last = -1, i;
         for (i = y; i < y + 16; i++)
         {
            const int from = rows[i] ? 0 : MDFNSS_DIFF_FIRST(changed[i]), to = rows[i] ? 31 : MDFNSS_DIFF_LAST(changed[i]);
            if (!rows[i] && !(changed[i] & MDFNSS_DIFF_CHANGED))
               continue;
            if (from < in_first) in_first = from;
#if defined(TEXTURE_DUMPING_ENABLED)
            if (i < rhi_d3d9.d3d9_track_row0)  rhi_d3d9.d3d9_track_row0 = i;
            if (i >= rhi_d3d9.d3d9_track_row1) rhi_d3d9.d3d9_track_row1 = i + 1;
#endif
            if (to > in_last)    in_last  = to;
         }
         if (in_first == first && in_last == last)
            continue;
         if (last >= 0)
            rhi_d3d9_rows_changed(y0, y, first, last);
         y0    = y;
         first = in_first;
         last  = in_last;
      }
      if (last >= 0)
         rhi_d3d9_rows_changed(y0, RHI_D3D9_VRAM_H, first, last);
   }
   if (coming)
   {
      /* (what has come of the upload before the load, if it stays) */
      int block;
      for (block = 0; block < RHI_D3D9_BLOCK_ROWS; block++)
         if (((block * 16 - rhi_d3d9.d3d9_transfer_y) & (RHI_D3D9_VRAM_H - 1)) < rhi_d3d9.d3d9_transfer_height
               || ((rhi_d3d9.d3d9_transfer_y - block * 16) & (RHI_D3D9_VRAM_H - 1)) < 16)
            rhi_d3d9.d3d9_marked[block] = 0xfffffffful;
      rhi_d3d9.d3d9_any_marked = true;
      rhi_d3d9_left_upload();
   }
   rhi_d3d9.d3d9_transfer_coming = false;
   rhi_d3d9_keep_loaded(g);
   if (g->InCmd == INCMD_FBWRITE)
   {
      rhi_d3d9_transfer_to((g->FBRW_X & 0x3ff) | ((uint32_t)(g->FBRW_Y & 0x1ff) << 16),
            (g->FBRW_W & 0x3ff) | ((uint32_t)(g->FBRW_H & 0x1ff) << 16));
#if defined(TEXTURE_DUMPING_ENABLED)
      rhi_d3d9.d3d9_track_partly = true;
#endif
      rhi_d3d9_left_upload();
   }
   rhi_d3d9.d3d9_ops_at_frame = rhi_d3d9.d3d9_op_count;
}

/* Every command that writes VRAM, before the software rasterizer runs it
 * (GPU_WatchCommands). The rasterizer runs them all; here goes into the
 * list what the picture is to have of each. */
static void rhi_d3d9_command(const PS_GPU *g, uint32_t cc, bool cont, const uint32_t *cb)
{
   rhi_d3d9_end_upload();
#if defined(TEXTURE_DUMPING_ENABLED)
   if (cb)
      rhi_d3d9_track_written();
#endif
   if (!cb)
      rhi_d3d9_loaded(g);
   else if (cont || (cc >= 0x20 && cc <= 0x7f))
   {
      rhi_d3d9_clip_listed(g);
      switch (cc & 0xe0)
      {
         case 0x20:
            if ((cc & 0x04) && !cont)
               rhi_d3d9_palette_fetch(g, cb[2] >> 16, (cb[(cc & 0x10) ? 5 : 4] >> 23) & 3);
            /* (with PGXP its vertices are still to come) */
            if (!PGXP_enabled())
               rhi_d3d9_polygon(g, cc, cont, cb, NULL, true);
            rhi_d3d9.d3d9_command      = cc;
            rhi_d3d9.d3d9_command_cont = cont;
            rhi_d3d9.d3d9_command_words = cb;
            break;
         case 0x60:
            if (cc & 0x04)
               rhi_d3d9_palette_fetch(g, cb[2] >> 16, g->TexMode);
            rhi_d3d9_sprite(g, cc, cb);
            break;
         default:   rhi_d3d9_line(g, cc, cont, cb);    break;
      }
   }
   else if (cc == 0x02)
      rhi_d3d9_fill(g, cb);
   else if (cc >= 0x80 && cc <= 0x9f)
      rhi_d3d9_copy(g, cb);
   else if (cc >= 0xa0 && cc <= 0xbf)
      rhi_d3d9_upload(g, cb);
}

/* The vertices of the polygon command that was just shown, with PGXP on
 * (gpu_polygon_watch) */
static void rhi_d3d9_vertices(const PS_GPU *g, const tri_vertex *vertices, bool flat)
{
   rhi_d3d9_polygon(g, rhi_d3d9.d3d9_command, rhi_d3d9.d3d9_command_cont,
         rhi_d3d9.d3d9_command_words, vertices, flat);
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
         {
            /* (before what is drawn or after it is not known) */
            memset(&rhi_d3d9.d3d9_written[y >> 4], 0xff, (((first - 1) >> 4) - (y >> 4) + 1) * sizeof(uint32_t));
            rhi_d3d9_list_rows(y, first - y);
         }
      }
   }
   memset(rhi_d3d9.d3d9_rows_listed, 0, sizeof(rhi_d3d9.d3d9_rows_listed));
   rhi_d3d9.d3d9_listed_clip_y0 = rhi_d3d9.d3d9_listed_clip_y1 = 0;
}

/* ---- the device ---- */

#define RHI_D3D9_RELEASE(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

/* With the device held: nothing of Adaptive Smoothing's is there */
static void rhi_d3d9_release_smoothing(void)
{
   unsigned i;
   for (i = 0; i < RHI_D3D9_HALVES; i++)
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_halves[i]);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_flatness);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_smooth_first);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_smooth_halve);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_smooth_blur);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_smooth);
}

/* With the device held. */
static void rhi_d3d9_release_all(void)
{
   unsigned i;
   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_frame[i]);
   for (i = 0; i < RHI_D3D9_KEPT; i++)
   {
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_kept[i].kept_picture);
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_kept[i].kept_samples);
      rhi_d3d9.d3d9_kept[i].kept_generation = 0;
   }
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vram_staged);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vram);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_picture);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_copied);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_samples);
   rhi_d3d9.d3d9_sample_count = 0;
   rhi_d3d9.d3d9_margin       = 0;
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_depth);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_light);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_average_across);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_average_down);
   rhi_d3d9.d3d9_average_refused = false;
   rhi_d3d9_release_smoothing();
   rhi_d3d9.d3d9_smooth_refused = false;
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_movie);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_movie);
   rhi_d3d9.d3d9_movie_refused = false;
#if defined(TEXTURE_DUMPING_ENABLED)
   for (i = 0; i < (RHI_D3D9_3POINT + 1) * 3; i++)
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_replaced[i / 3][i % 3]);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_level);
   rhi_d3d9.d3d9_replaced_refused = false;
#endif
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_upload_staged);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_upload);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_move);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_rect_decl);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vs_rect);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_show);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_vram);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_scan24);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_draw_decl);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vertex_buffer);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vs_color);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_vs_texture);
   for (i = 0; i < RHI_D3D9_FILTERS * RHI_D3D9_DRAWS; i++)
      RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_draw[i / RHI_D3D9_DRAWS][i % RHI_D3D9_DRAWS]);
   rhi_d3d9.d3d9_scale = 0;
}

/* Whether the device made @what; the log has it when not */
static bool rhi_d3d9_made(HRESULT result, const char *what, unsigned scale)
{
   if (SUCCEEDED(result))
      return true;
   if (log_cb)
      log_cb(RETRO_LOG_ERROR, "[D3D9] the device did not make the %s at %ux (%08lx)\n",
            what, scale, (unsigned long)result);
   return false;
}

/* With the device held: everything the renderer has on it, at the
 * internal resolution asked for or the largest the device takes. */
static bool rhi_d3d9_make_all(void)
{
   static const D3DVERTEXELEMENT9 rect_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      D3DDECL_END()
   };
   static const D3DVERTEXELEMENT9 draw_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT3,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,   0 },
      { 0, 16, D3DDECLTYPE_FLOAT3,  D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      { 0, 28, D3DDECLTYPE_SHORT4,  D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
      { 0, 36, D3DDECLTYPE_SHORT4,  D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 },
      { 0, 44, D3DDECLTYPE_SHORT4,  D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 3 },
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
   rhi_d3d9.d3d9_blends = (caps.PrimitiveMiscCaps & D3DPMISCCAPS_SEPARATEALPHABLEND)
         && (caps.PrimitiveMiscCaps & D3DPMISCCAPS_BLENDOP)
         && (caps.SrcBlendCaps & D3DPBLENDCAPS_INVDESTALPHA)
         && (caps.DestBlendCaps & D3DPBLENDCAPS_BLENDFACTOR);
   while (scale > 1 && (RHI_D3D9_VRAM_W * scale > caps.MaxTextureWidth
            || RHI_D3D9_VRAM_H * scale > caps.MaxTextureHeight))
      scale /= 2;

again:
   for (i = 0; i < RHI_D3D9_SYNC_INDICES; i++)
      if ((mask & (1ul << i)) && !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device,
                  MEDNAFEN_CORE_GEOMETRY_MAX_W * scale, MEDNAFEN_CORE_GEOMETRY_MAX_H * scale, 1,
                  D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_frame[i], NULL), "frame", scale))
         goto failed;
   if (     !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_SYSTEMMEM, &rhi_d3d9.d3d9_vram_staged, NULL), "VRAM to upload", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_vram, NULL), "VRAM", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W * scale, RHI_D3D9_VRAM_H * scale, 1,
               D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_picture, NULL), "picture", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_COPY_SIZE * scale, RHI_D3D9_COPY_SIZE * scale, 1,
               D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_copied, NULL), "copied area", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_SYSTEMMEM, &rhi_d3d9.d3d9_upload_staged, NULL), "uploads to send", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H, 1, 0,
               D3DFMT_A1R5G5B5, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_upload, NULL), "uploads", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_move, &rhi_d3d9.d3d9_ps_move), "move shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexDeclaration(device, rect_elements, &rhi_d3d9.d3d9_rect_decl), "rectangle declaration", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_code_vs_rect, &rhi_d3d9.d3d9_vs_rect), "rectangle vertex shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_show, &rhi_d3d9.d3d9_ps_show), "show shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_vram, &rhi_d3d9.d3d9_ps_vram), "VRAM shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_scan24, &rhi_d3d9.d3d9_ps_scan24), "24 bit shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexDeclaration(device, draw_elements, &rhi_d3d9.d3d9_draw_decl), "drawing declaration", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexBuffer(device,
               RHI_D3D9_BUFFER_VERTICES * sizeof(rhi_d3d9_draw_vertices[0]), D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
               0, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_vertex_buffer, NULL), "vertex buffer", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_code_vs_color, &rhi_d3d9.d3d9_vs_color), "colour vertex shader", scale)
         || !rhi_d3d9_made(IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_code_vs_texture, &rhi_d3d9.d3d9_vs_texture), "texture vertex shader", scale))
      goto failed;
   for (i = 0; i < RHI_D3D9_FILTERS * RHI_D3D9_DRAWS; i++)
   {
      static const DWORD *const code[RHI_D3D9_FILTERS][RHI_D3D9_DRAWS] = {
         { rhi_d3d9_code_ps_draw, rhi_d3d9_code_ps_draw4, rhi_d3d9_code_ps_draw8, rhi_d3d9_code_ps_draw15,
           rhi_d3d9_code_ps_drawn },
         { NULL, rhi_d3d9_code_ps_draw4_linear, rhi_d3d9_code_ps_draw8_linear, rhi_d3d9_code_ps_draw15_linear,
           rhi_d3d9_code_ps_drawn_linear },
         { NULL, rhi_d3d9_code_ps_draw4_3point, rhi_d3d9_code_ps_draw8_3point, rhi_d3d9_code_ps_draw15_3point,
           rhi_d3d9_code_ps_drawn_3point },
         { NULL, rhi_d3d9_code_ps_draw4_sabr, rhi_d3d9_code_ps_draw8_sabr, rhi_d3d9_code_ps_draw15_sabr,
           rhi_d3d9_code_ps_drawn_sabr },
         { NULL, rhi_d3d9_code_ps_draw4_xbr, rhi_d3d9_code_ps_draw8_xbr, rhi_d3d9_code_ps_draw15_xbr,
           rhi_d3d9_code_ps_drawn_xbr },
         { NULL, rhi_d3d9_code_ps_draw4_jinc2, rhi_d3d9_code_ps_draw8_jinc2, rhi_d3d9_code_ps_draw15_jinc2,
           rhi_d3d9_code_ps_drawn_jinc2 }
      };
      const unsigned filter = i / RHI_D3D9_DRAWS, draw = i % RHI_D3D9_DRAWS;
      if (code[filter][draw] && FAILED(IDirect3DDevice9_CreatePixelShader(device, code[filter][draw],
                  &rhi_d3d9.d3d9_ps_draw[filter][draw])))
      {
         unsigned k;
         rhi_d3d9.d3d9_ps_draw[filter][draw] = NULL;
         if (filter <= RHI_D3D9_3POINT)
         {
            rhi_d3d9_made(E_FAIL, "drawing shaders", scale);
            goto failed;
         }
         /* xBR and JINC2 are longer than the 512 instructions shader model
          * 3 is sure to take: without one of its shaders a filter is not had */
         if (log_cb)
            log_cb(RETRO_LOG_WARN, "[D3D9] the device does not take the %s filter's shaders: textures are not filtered with it\n",
                  filter == RHI_D3D9_SABR ? "SABR" : filter == RHI_D3D9_XBR ? "xBR" : "JINC2");
         for (k = 0; k < RHI_D3D9_DRAWS; k++)
            RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_draw[filter][k]);
         /* (the rest of its shaders are not tried) */
         i = filter * RHI_D3D9_DRAWS + RHI_D3D9_DRAWS - 1;
      }
   }

   /* (as many samples as the device has of those asked for; the number is
    * what Direct3D 9 calls it by) */
   rhi_d3d9.d3d9_samples_asked = rhi_d3d9.d3d9_samples_wanted;
   for (i = rhi_d3d9.d3d9_samples_wanted; i > 1 && !rhi_d3d9.d3d9_samples; i /= 2)
      if (SUCCEEDED(IDirect3DDevice9_CreateRenderTarget(device, RHI_D3D9_VRAM_W * scale + RHI_D3D9_MARGIN,
                  RHI_D3D9_VRAM_H * scale + RHI_D3D9_MARGIN, D3DFMT_A8R8G8B8, (D3DMULTISAMPLE_TYPE)i, 0, FALSE,
                  &rhi_d3d9.d3d9_samples, NULL)))
      {
         rhi_d3d9.d3d9_sample_count = i;
         rhi_d3d9.d3d9_margin       = RHI_D3D9_MARGIN;
      }
      else
         rhi_d3d9.d3d9_samples = NULL;
   if (rhi_d3d9.d3d9_samples_wanted > 1 && rhi_d3d9.d3d9_sample_count != rhi_d3d9.d3d9_samples_wanted && log_cb)
      log_cb(RETRO_LOG_WARN, "[D3D9] the device has no %ux MSAA at this resolution: %s\n", rhi_d3d9.d3d9_samples_wanted,
            rhi_d3d9.d3d9_sample_count == 8 ? "8x" : rhi_d3d9.d3d9_sample_count == 4 ? "4x"
            : rhi_d3d9.d3d9_sample_count == 2 ? "2x" : "none");

   if (psx_pgxp_depth_buffer)
   {
      static const D3DFORMAT formats[] = { D3DFMT_D24X8, D3DFMT_D24S8, D3DFMT_D32 };
      for (i = 0; i < 3 && !rhi_d3d9.d3d9_depth; i++)
         if (FAILED(IDirect3DDevice9_CreateDepthStencilSurface(device, RHI_D3D9_VRAM_W * scale + rhi_d3d9.d3d9_margin,
                     RHI_D3D9_VRAM_H * scale + rhi_d3d9.d3d9_margin, formats[i], (D3DMULTISAMPLE_TYPE)rhi_d3d9.d3d9_sample_count, 0, TRUE, &rhi_d3d9.d3d9_depth, NULL)))
            rhi_d3d9.d3d9_depth = NULL;
      if (!rhi_d3d9.d3d9_depth && log_cb)
         log_cb(RETRO_LOG_WARN, "[D3D9] there is no depth buffer: PGXP Depth Buffer does nothing\n");
   }

   rhi_d3d9.d3d9_scale = scale;
   rhi_d3d9.d3d9_wide  = psx_internal_color_mode == PSX_INTERNAL_COLOR_32BPP;
   /* All of VRAM is to come over. */
   rhi_d3d9_mark_all();
   return true;

failed:
   rhi_d3d9_release_all();
   if (scale > 1)
   {
      scale /= 2;
      goto again;
   }
   if (log_cb)
      log_cb(RETRO_LOG_ERROR, "[D3D9] the software rasterizer's frames are shown\n");
   return false;
}

#if defined(TEXTURE_DUMPING_ENABLED)
static void rhi_d3d9_stop_tracking(void);
static void rhi_d3d9_start_tracking(void);
static void rhi_d3d9_apply_tracking(void);
#endif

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
#if defined(TEXTURE_DUMPING_ENABLED)
   /* (before the game sends its first texture) */
   rhi_d3d9_start_tracking();
   rhi_d3d9_apply_tracking();
#endif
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
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9_forget_list();
   rhi_d3d9_stop_tracking();
#endif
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
   gpu_polygon_watch = rhi_d3d9_vertices;
   GPU_KeepUploads(rhi_d3d9_upload_words);
   return true;
}

/* ---- drawing ---- */

/* @rect of the picture, where what it is drawn on has it */
static void rhi_d3d9_past_margin(RECT *rect)
{
   rect->left   += (LONG)rhi_d3d9.d3d9_margin;
   rect->top    += (LONG)rhi_d3d9.d3d9_margin;
   rect->right  += (LONG)rhi_d3d9.d3d9_margin;
   rect->bottom += (LONG)rhi_d3d9.d3d9_margin;
}

/* With the device held: what @texture is drawn on by, which of the picture
 * is its samples when it has them. To be released. */
static IDirect3DSurface9 *rhi_d3d9_drawn_on(IDirect3DTexture9 *texture)
{
   IDirect3DSurface9 *surface = NULL;
   if (texture == rhi_d3d9.d3d9_picture && rhi_d3d9.d3d9_samples)
   {
      surface = rhi_d3d9.d3d9_samples;
      IDirect3DSurface9_AddRef(surface);
   }
   else if (FAILED(IDirect3DTexture9_GetSurfaceLevel(texture, 0, &surface)))
      surface = NULL;
   return surface;
}

/* The state every draw here has: one rectangle, a texture sampled point
 * by point, nothing blended, tested or culled. All of it is set, since
 * the device may come back from the frontend in any state. */
static void rhi_d3d9_begin(IDirect3DTexture9 *target, unsigned width, unsigned height,
      IDirect3DPixelShader9 *shader, IDirect3DTexture9 *texture, float texel_x, float texel_y)
{
   IDirect3DDevice9  *device = rhi_d3d9.d3d9_device;
   IDirect3DSurface9 *surface = rhi_d3d9_drawn_on(target);
   const unsigned margin = target == rhi_d3d9.d3d9_picture ? rhi_d3d9.d3d9_margin : 0;
   D3DVIEWPORT9 viewport;
   float to_clip[4], texel[4];

   width  += margin;
   height += margin;

   /* (the depth buffer there was can be of other samples than the target) */
   IDirect3DDevice9_SetDepthStencilSurface(device, NULL);
   if (surface)
   {
      IDirect3DDevice9_SetRenderTarget(device, 0, surface);
      IDirect3DSurface9_Release(surface);
   }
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
   rhi_d3d9.d3d9_blend_set     = 0;
   rhi_d3d9.d3d9_constants_set = false;
   rhi_d3d9.d3d9_levels_set    = 0;
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHATESTENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_FILLMODE, D3DFILL_SOLID);
   IDirect3DDevice9_SetRenderState(device, D3DRS_COLORWRITEENABLE, 0xf);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SRGBWRITEENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CLIPPLANEENABLE, 0);
   IDirect3DDevice9_SetRenderState(device, D3DRS_MULTISAMPLEANTIALIAS, TRUE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_MULTISAMPLEMASK, 0xfffffffful);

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
   to_clip[2] = -1.0f - 1.0f / (float)width + (float)margin * to_clip[0];
   to_clip[3] = 1.0f + 1.0f / (float)height + (float)margin * to_clip[1];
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

/* The mask bit all that is written gets, for vram.ps.asm and move.ps.asm,
 * and what the first has five bits be in the picture */
static void rhi_d3d9_set_mask_bit(bool mask_bit)
{
   float constants[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   constants[0] = rhi_d3d9.d3d9_wide ? 1.0f / 31.0f : 8.0f / 255.0f;
   constants[3] = mask_bit ? 1.0f : 0.0f;
   IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 0, constants, 1);
}

/* With the device held: the blocks of @blocks that are not in @but, if
 * there is one, go from the software rasterizer's VRAM into the VRAM
 * texture. */
static void rhi_d3d9_send_blocks(const uint16_t *vram, const uint32_t *blocks, const uint32_t *but)
{
   unsigned row;
   for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row++)
   {
      uint32_t columns = blocks[row] & ~(but ? but[row] : 0);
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
}

/* With the device held: the marked blocks of the software rasterizer's
 * VRAM go into the VRAM texture, and with @into_picture from there into
 * the picture. A run of marked blocks in a row is one rectangle. */
static void rhi_d3d9_bring_vram_over(const uint16_t *vram, bool into_picture)
{
   const float scale = (float)rhi_d3d9.d3d9_scale;
   uint32_t loaded[RHI_D3D9_BLOCK_ROWS];
   unsigned row, i;
   bool begun = false;

   if (into_picture)
      for (i = 0; i < RHI_D3D9_KEPT * RHI_D3D9_BLOCK_ROWS; i++)
         rhi_d3d9.d3d9_kept[i / RHI_D3D9_BLOCK_ROWS].kept_changed[i % RHI_D3D9_BLOCK_ROWS]
            |= rhi_d3d9.d3d9_marked[i % RHI_D3D9_BLOCK_ROWS];

   /* (of late blocks what a state had there, for what was drawn before) */
   for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row++)
      if ((loaded[row] = rhi_d3d9.d3d9_loaded[row] & rhi_d3d9.d3d9_late[row]))
         begun = true;
   if (begun)
      rhi_d3d9_send_blocks(rhi_d3d9_loaded_words, loaded, NULL);
   begun = false;
   rhi_d3d9_send_blocks(vram, rhi_d3d9.d3d9_marked, rhi_d3d9.d3d9_late);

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
            rhi_d3d9_set_mask_bit(false);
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
 * are left with no kind. One area of those brought over later is kept,
 * the entries gone through from the last: the larger one, or two that
 * make one rectangle. */
static void rhi_d3d9_drop_covered(void)
{
   unsigned x0 = 0, y0 = 0, x1 = 0, y1 = 0;
   unsigned i = rhi_d3d9.d3d9_op_count;
   while (i--)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      if (op->op_kind == RHI_D3D9_OP_LATE)
         continue;
      /* (what a snapshot is of is wanted before it is covered) */
      if (op->op_kind == RHI_D3D9_OP_SNAPSHOT)
         x0 = y0 = x1 = y1 = 0;
      else if (op->op_x0 >= x0 && op->op_x1 <= x1 && op->op_y0 >= y0 && op->op_y1 <= y1)
         op->op_kind = RHI_D3D9_OP_NONE;
      /* (what a copy is of is wanted before it is covered) */
      else if (op->op_kind == RHI_D3D9_OP_COPY)
         x0 = y0 = x1 = y1 = 0;
      else if (op->op_kind == RHI_D3D9_OP_AREA || (op->op_kind == RHI_D3D9_OP_UPLOAD && !op->op_tested))
      {
         if (op->op_x0 == x0 && op->op_x1 == x1 && op->op_y0 <= y1 && op->op_y1 >= y0)
         {
            if (op->op_y0 < y0) y0 = op->op_y0;
            if (op->op_y1 > y1) y1 = op->op_y1;
         }
         else if ((unsigned)(op->op_x1 - op->op_x0) * (unsigned)(op->op_y1 - op->op_y0) > (x1 - x0) * (y1 - y0))
         {
            x0 = op->op_x0; y0 = op->op_y0;
            x1 = op->op_x1; y1 = op->op_y1;
         }
      }
   }
}

/* With the device held: @areas areas brought over in one draw. */
static void rhi_d3d9_draw_areas(unsigned areas)
{
   if (!areas)
      return;
   rhi_d3d9_begin(rhi_d3d9.d3d9_picture, RHI_D3D9_VRAM_W * rhi_d3d9.d3d9_scale,
         RHI_D3D9_VRAM_H * rhi_d3d9.d3d9_scale, rhi_d3d9.d3d9_ps_vram, rhi_d3d9.d3d9_vram,
         1.0f / RHI_D3D9_VRAM_W, 1.0f / RHI_D3D9_VRAM_H);
   rhi_d3d9_set_mask_bit(false);
   IDirect3DDevice9_DrawPrimitiveUP(rhi_d3d9.d3d9_device, D3DPT_TRIANGLELIST, areas * 2,
         rhi_d3d9_area_vertices, sizeof(rhi_d3d9_area_vertices[0]));
}

/* With the device held: the triangles, once. */
static void rhi_d3d9_draw_pass(const struct rhi_d3d9_op *op, const float *constants, bool half)
{
   /* What was drawn is cut to the PlayStation's levels when it is drawn
    * from, whatever the picture has: it is the words the GPU would read. */
   const bool  eight = rhi_d3d9.d3d9_wide && op->op_draw != RHI_D3D9_DRAW_PICTURE;
   const float times = rhi_d3d9.d3d9_wide && !eight ? 255.0f / 31.0f : 1.0f;
   const unsigned set = eight ? 1 : rhi_d3d9.d3d9_wide ? 2 : 3;
   float picture[4];
   if (rhi_d3d9.d3d9_levels_set != set)
   {
      float levels[4], texels[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      levels[0] = eight ? 1.0f : 0.125f;
      levels[1] = 0.015625f;
      levels[2] = eight ? 255.0f : 31.0f;
      levels[3] = rhi_d3d9.d3d9_wide ? 0.5f : 0.015625f;
      texels[0] = eight ? 255.0f / (31.0f * 128.0f) : 0.0625f;
      texels[1] = eight ? 0.5f : 0.015625f;
      IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 9, levels, 1);
      IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 14, texels, 1);
      rhi_d3d9.d3d9_levels_set = set;
   }
   picture[0] = (rhi_d3d9.d3d9_wide ? 1.0f : 8.0f) / (half ? 510.0f : 255.0f);
   picture[1] = 1.0f / (float)(RHI_D3D9_COPY_SIZE * rhi_d3d9.d3d9_scale);
   /* (beside each other: an instruction reads one constant register) */
   picture[2] = constants[1] * times;
   picture[3] = times;
   if (!rhi_d3d9.d3d9_constants_set || memcmp(rhi_d3d9.d3d9_constants, constants, sizeof(picture)))
      IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 0, constants, 1);
   if (!rhi_d3d9.d3d9_constants_set || memcmp(rhi_d3d9.d3d9_picture_constants, picture, sizeof(picture)))
      IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 7, picture, 1);
   memcpy(rhi_d3d9.d3d9_constants, constants, sizeof(picture));
   memcpy(rhi_d3d9.d3d9_picture_constants, picture, sizeof(picture));
   rhi_d3d9.d3d9_constants_set = true;
   IDirect3DDevice9_DrawPrimitive(rhi_d3d9.d3d9_device, D3DPT_TRIANGLELIST, op->op_buffered, op->op_vertices / 3);
}

/* With the device held: the vertices of the entries from @first on, each
 * one's together, into the vertex buffer, as many as it has room for.
 * What is drawn from it already keeps what it had. Comes back with the
 * entry after the last of them: @first when there are none, on a device
 * that is gone (no entry is larger than the buffer: rhi_d3d9_join). */
static unsigned rhi_d3d9_buffer_vertices(unsigned first)
{
   struct rhi_d3d9_draw_vertex *to = NULL;
   unsigned i, used = 0;
   if (FAILED(IDirect3DVertexBuffer9_Lock(rhi_d3d9.d3d9_vertex_buffer, 0, 0, (void **)&to, D3DLOCK_DISCARD)) || !to)
      return first;
   for (i = first; i < rhi_d3d9.d3d9_op_count; i++)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      uint32_t at;
      if (op->op_kind != RHI_D3D9_OP_TRIANGLES)
         continue;
      if (used + op->op_vertices > RHI_D3D9_BUFFER_VERTICES)
         break;
      op->op_buffered = used;
      for (at = op->op_first_stretch; at; at = rhi_d3d9_stretches[at - 1].st_next)
      {
         const struct rhi_d3d9_stretch *stretch = &rhi_d3d9_stretches[at - 1];
         memcpy(to + used, &rhi_d3d9_draw_vertices[stretch->st_first], stretch->st_count * sizeof(*to));
         used += stretch->st_count;
      }
   }
   IDirect3DVertexBuffer9_Unlock(rhi_d3d9.d3d9_vertex_buffer);
   return i;
}

/* With the device held: how what is drawn goes on what is there. With
 * @texels_choose the texels without the mask bit, whose alpha is nought,
 * go over it. The mask bit is what is written, or on a pixel that has it
 * and is tested, which stays, what is there. */
static void rhi_d3d9_set_blend(const struct rhi_d3d9_op *op, unsigned blend, bool texels_choose)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const DWORD source = op->op_tested ? D3DBLEND_INVDESTALPHA : D3DBLEND_ONE;
   DWORD there = D3DBLEND_ONE;
   /* (0: none, as rhi_d3d9_begin leaves it) */
   const unsigned set = blend == RHI_D3D9_OVER && !op->op_tested ? 0
      : 1 + (blend << 2) + (op->op_tested ? 2 : 0) + (texels_choose ? 1 : 0);
   if (rhi_d3d9.d3d9_blend_set == set)
      return;
   rhi_d3d9.d3d9_blend_set = set;
   if (!set)
   {
      IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, FALSE);
      return;
   }
   if (blend == RHI_D3D9_OVER)
      there = D3DBLEND_DESTALPHA;
   else if (blend == RHI_D3D9_AVERAGE)
      there = D3DBLEND_BLENDFACTOR;
   else if (texels_choose)
      there = D3DBLEND_SRCALPHA;
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, TRUE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_BLENDOP,
         blend == RHI_D3D9_SUBTRACT ? D3DBLENDOP_REVSUBTRACT : D3DBLENDOP_ADD);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SRCBLEND, source);
   IDirect3DDevice9_SetRenderState(device, D3DRS_DESTBLEND, there);
   IDirect3DDevice9_SetRenderState(device, D3DRS_BLENDFACTOR, rhi_d3d9.d3d9_wide ? 0x80808080ul : 0x7f7f7f7ful);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
   IDirect3DDevice9_SetRenderState(device, D3DRS_SRCBLENDALPHA, source);
   IDirect3DDevice9_SetRenderState(device, D3DRS_DESTBLENDALPHA, op->op_tested ? D3DBLEND_ONE : D3DBLEND_ZERO);
}

/* With the device held: the words of the uploads something is drawn on
 * later in the list, into their texture. Where no upload is drawn on, what
 * they wrote is brought over from the VRAM texture with other areas. */
static void rhi_d3d9_bring_uploads_over(void)
{
   unsigned i, y;
   bool any = false;
   for (i = 0; i < rhi_d3d9.d3d9_op_count; i++)
   {
      struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      D3DLOCKED_RECT lock;
      RECT rect;
      if (op->op_kind != RHI_D3D9_OP_UPLOAD)
         continue;
      if (!rhi_d3d9.d3d9_upload_overdrawn)
      {
         op->op_kind = RHI_D3D9_OP_AREA;
         continue;
      }
      rect.left   = op->op_x0;
      rect.top    = op->op_y0;
      rect.right  = op->op_x1;
      rect.bottom = op->op_y1;
      if (FAILED(IDirect3DTexture9_LockRect(rhi_d3d9.d3d9_upload_staged, 0, &lock, &rect, 0)))
         continue;
      for (y = op->op_y0; y < op->op_y1; y++)
         memcpy((uint8_t *)lock.pBits + (size_t)(y - op->op_y0) * (size_t)lock.Pitch,
               &rhi_d3d9_upload_words[(size_t)y * RHI_D3D9_VRAM_W + op->op_x0],
               (size_t)(op->op_x1 - op->op_x0) * 2);
      IDirect3DTexture9_UnlockRect(rhi_d3d9.d3d9_upload_staged, 0);
      any = true;
   }
   if (any)
      IDirect3DDevice9_UpdateTexture(rhi_d3d9.d3d9_device,
            (IDirect3DBaseTexture9 *)rhi_d3d9.d3d9_upload_staged,
            (IDirect3DBaseTexture9 *)rhi_d3d9.d3d9_upload);
}

/* With the device held: a rectangle of the picture from another texture,
 * of @width by @height, (@u, @v) of it in native pixels, @texels of its
 * own to one, with the mask test and bit of the entry. */
static void rhi_d3d9_transfer_rect(const struct rhi_d3d9_op *op, IDirect3DPixelShader9 *shader,
      IDirect3DTexture9 *texture, unsigned width, unsigned height, unsigned texels,
      unsigned x0, unsigned y0, unsigned x1, unsigned y1, unsigned u, unsigned v)
{
   const unsigned scale = rhi_d3d9.d3d9_scale;
   rhi_d3d9_begin(rhi_d3d9.d3d9_picture, RHI_D3D9_VRAM_W * scale, RHI_D3D9_VRAM_H * scale, shader, texture,
         1.0f / (float)width, 1.0f / (float)height);
   rhi_d3d9_set_blend(op, RHI_D3D9_OVER, false);
   rhi_d3d9_set_mask_bit(op->op_mask_bit != 0);
   rhi_d3d9_rect((float)(x0 * scale), (float)(y0 * scale), (float)(x1 * scale), (float)(y1 * scale),
         (float)(u * texels), (float)(v * texels),
         (float)((u + x1 - x0) * texels), (float)((v + y1 - y0) * texels));
}

/* With the device held: a copy, by way of a texture, a part at a time */
static void rhi_d3d9_draw_copy(const struct rhi_d3d9_op *op)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale = rhi_d3d9.d3d9_scale, size = RHI_D3D9_COPY_SIZE;
   IDirect3DSurface9 *picture = rhi_d3d9_drawn_on(rhi_d3d9.d3d9_picture);
   IDirect3DSurface9 *copied  = rhi_d3d9_drawn_on(rhi_d3d9.d3d9_copied);
   /* (rhi_d3d9_copy_in_parts) */
   const unsigned down = op->op_y0 > op->op_from_y ? op->op_y0 - op->op_from_y : size;
   const unsigned rows = down < size && op->op_y1 - op->op_y0 > down
      && op->op_x0 < op->op_from_x + (op->op_x1 - op->op_x0) && op->op_from_x < op->op_x1 ? down : size;
   unsigned x, y;
   if (picture && copied)
      for (y = op->op_y0; y < op->op_y1; y += rows)
         for (x = op->op_x0; x < op->op_x1; x += size)
         {
            const unsigned x1 = x + size < op->op_x1 ? x + size : op->op_x1;
            const unsigned y1 = y + rows < op->op_y1 ? y + rows : op->op_y1;
            RECT from, to;
            from.left   = (LONG)((op->op_from_x + x - op->op_x0) * scale + rhi_d3d9.d3d9_margin);
            from.top    = (LONG)((op->op_from_y + y - op->op_y0) * scale + rhi_d3d9.d3d9_margin);
            from.right  = from.left + (LONG)((x1 - x) * scale);
            from.bottom = from.top + (LONG)((y1 - y) * scale);
            to.left     = 0;
            to.top      = 0;
            to.right    = (LONG)((x1 - x) * scale);
            to.bottom   = (LONG)((y1 - y) * scale);
            IDirect3DDevice9_StretchRect(device, picture, &from, copied, &to, D3DTEXF_POINT);
            rhi_d3d9_transfer_rect(op, rhi_d3d9.d3d9_ps_move, rhi_d3d9.d3d9_copied, size * scale, size * scale,
                  scale, x, y, x1, y1, 0, 0);
         }
   if (picture)
      IDirect3DSurface9_Release(picture);
   if (copied)
      IDirect3DSurface9_Release(copied);
}

/* With the device held: a part of a page put aside, where it is in the
 * page, to be the texture of what is drawn next */
static void rhi_d3d9_take_snapshot(const struct rhi_d3d9_op *op)
{
   const unsigned scale = rhi_d3d9.d3d9_scale;
   IDirect3DSurface9 *picture = rhi_d3d9_drawn_on(rhi_d3d9.d3d9_picture);
   IDirect3DSurface9 *copied  = rhi_d3d9_drawn_on(rhi_d3d9.d3d9_copied);
   if (picture && copied)
   {
      RECT from, to;
      from.left   = (LONG)(op->op_x0 * scale);
      from.top    = (LONG)(op->op_y0 * scale);
      from.right  = (LONG)(op->op_x1 * scale);
      from.bottom = (LONG)(op->op_y1 * scale);
      to.left     = from.left   - (LONG)(op->op_from_x * scale);
      to.top      = from.top    - (LONG)(op->op_from_y * scale);
      to.right    = from.right  - (LONG)(op->op_from_x * scale);
      to.bottom   = from.bottom - (LONG)(op->op_from_y * scale);
      rhi_d3d9_past_margin(&from);
      IDirect3DDevice9_StretchRect(rhi_d3d9.d3d9_device, picture, &from, copied, &to, D3DTEXF_POINT);
   }
   if (picture)
      IDirect3DSurface9_Release(picture);
   if (copied)
      IDirect3DSurface9_Release(copied);
}

/* After a begin: sampler @sampler reads @texture between its texels, and
 * past its edges the texels there. */
static void rhi_d3d9_sample_between(DWORD sampler, IDirect3DTexture9 *texture)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   IDirect3DDevice9_SetTexture(device, sampler, (IDirect3DBaseTexture9 *)texture);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
   IDirect3DDevice9_SetSamplerState(device, sampler, D3DSAMP_SRGBTEXTURE, FALSE);
}

#if defined(TEXTURE_DUMPING_ENABLED)
/* ---- the tracker's images (TTGpuBackend) ----
 * All of these may come while a command is listed, when the frontend has
 * the device: each takes it, which one that has it already may do again. */

struct rhi_d3d9_image
{
   IDirect3DTexture9 *img_texture;
   unsigned           img_width, img_height;
   int                img_levels, img_references;
};
/* Upload memory: a texture of the system's, locked while a worker decodes
 * into it */
struct TTStaging
{
   IDirect3DTexture9 *stg_texture;
   int                stg_levels;
   bool               stg_locked;
};

static void rhi_d3d9_image_lock(void)
{
   rhi_d3d9.d3d9_iface->lock_context(rhi_d3d9.d3d9_iface->handle);
}

static void rhi_d3d9_image_unlock(void)
{
   rhi_d3d9.d3d9_iface->unlock_context(rhi_d3d9.d3d9_iface->handle);
}

static D3DFORMAT rhi_d3d9_image_format(void)
{
   return rhi_d3d9.d3d9_no_abgr ? D3DFMT_A8R8G8B8 : D3DFMT_A8B8G8R8;
}

static struct rhi_d3d9_image *rhi_d3d9_image_new(unsigned width, unsigned height, int levels, bool drawn_on)
{
   struct rhi_d3d9_image *image = (struct rhi_d3d9_image *)calloc(1, sizeof(*image));
   if (!image)
      return NULL;
   if (FAILED(IDirect3DDevice9_CreateTexture(rhi_d3d9.d3d9_device, width, height, (UINT)levels,
               drawn_on ? D3DUSAGE_RENDERTARGET : 0, drawn_on ? D3DFMT_A8R8G8B8 : rhi_d3d9_image_format(),
               D3DPOOL_DEFAULT, &image->img_texture, NULL)))
   {
      free(image);
      return NULL;
   }
   image->img_width      = width;
   image->img_height     = height;
   image->img_levels     = levels;
   image->img_references = 1;
   return image;
}

static void rhi_d3d9_staging_unlock(TTStaging *staging)
{
   int i;
   for (i = 0; staging->stg_locked && i < staging->stg_levels; i++)
      IDirect3DTexture9_UnlockRect(staging->stg_texture, (UINT)i);
   staging->stg_locked = false;
}

static TTStaging *rhi_d3d9_staging_alloc(void *ctx, int width, int height, int levels, uint8_t **level_data)
{
   TTStaging *staging;
   int i;
   (void)ctx;
   if (rhi_d3d9.d3d9_no_abgr || !(staging = (TTStaging *)calloc(1, sizeof(*staging))))
      return NULL;
   rhi_d3d9_image_lock();
   if (FAILED(IDirect3DDevice9_CreateTexture(rhi_d3d9.d3d9_device, (UINT)width, (UINT)height, (UINT)levels, 0,
               D3DFMT_A8B8G8R8, D3DPOOL_SYSTEMMEM, &staging->stg_texture, NULL)))
   {
      free(staging);
      staging = NULL;
   }
   for (i = 0; staging && i < levels; i++)
   {
      D3DLOCKED_RECT locked;
      const int row = (width >> i) > 1 ? width >> i : 1;
      const bool done = SUCCEEDED(IDirect3DTexture9_LockRect(staging->stg_texture, (UINT)i, &locked, NULL, 0));
      if (done)
      {
         staging->stg_locked = true;
         staging->stg_levels = i + 1;
         level_data[i]       = (uint8_t *)locked.pBits;
      }
      /* (the rows are to be one after the other) */
      if (!done || (locked.Pitch != row * 4 && (height >> i) > 1))
      {
         rhi_d3d9_staging_unlock(staging);
         IDirect3DTexture9_Release(staging->stg_texture);
         free(staging);
         staging = NULL;
      }
   }
   rhi_d3d9_image_unlock();
   return staging;
}

/* (the runtime keeps what the device has still to copy) */
static void rhi_d3d9_staging_release(void *ctx, TTStaging *staging)
{
   (void)ctx;
   if (!staging)
      return;
   rhi_d3d9_image_lock();
   rhi_d3d9_staging_unlock(staging);
   IDirect3DTexture9_Release(staging->stg_texture);
   rhi_d3d9_image_unlock();
   free(staging);
}

static TTGpuImage *rhi_d3d9_image_upload(void *ctx, const LoadedLevels *levels)
{
   struct rhi_d3d9_image *image;
   IDirect3DTexture9     *from = NULL;
   int i;
   (void)ctx;
   if (!levels || levels->count <= 0 || !levels->levels[0].owned_data)
      return NULL;
   rhi_d3d9_image_lock();
   image = rhi_d3d9_image_new((unsigned)levels->levels[0].width, (unsigned)levels->levels[0].height, levels->count, false);
   if (image && levels->staging)
   {
      rhi_d3d9_staging_unlock(levels->staging);
      from = levels->staging->stg_texture;
      IDirect3DTexture9_AddRef(from);
      /* (it may be sent a second time) */
      IDirect3DTexture9_AddDirtyRect(from, NULL);
   }
   else if (image && SUCCEEDED(IDirect3DDevice9_CreateTexture(rhi_d3d9.d3d9_device, image->img_width, image->img_height,
               (UINT)levels->count, 0, rhi_d3d9_image_format(), D3DPOOL_SYSTEMMEM, &from, NULL)))
      for (i = 0; i < levels->count; i++)
      {
         const LoadedImage *level = &levels->levels[i];
         D3DLOCKED_RECT locked;
         int x, y;
         if (FAILED(IDirect3DTexture9_LockRect(from, (UINT)i, &locked, NULL, 0)))
            continue;
         for (y = 0; y < level->height; y++)
         {
            const uint8_t *source = level->owned_data + (size_t)y * (size_t)level->width * 4;
            uint8_t       *target = (uint8_t *)locked.pBits + (ptrdiff_t)y * locked.Pitch;
            if (!rhi_d3d9.d3d9_no_abgr)
               memcpy(target, source, (size_t)level->width * 4);
            else
               for (x = 0; x < level->width; x++, source += 4, target += 4)
               {
                  target[0] = source[2];
                  target[1] = source[1];
                  target[2] = source[0];
                  target[3] = source[3];
               }
         }
         IDirect3DTexture9_UnlockRect(from, (UINT)i);
      }
   if (image && (!from || FAILED(IDirect3DDevice9_UpdateTexture(rhi_d3d9.d3d9_device,
                  (IDirect3DBaseTexture9 *)from, (IDirect3DBaseTexture9 *)image->img_texture))))
   {
      IDirect3DTexture9_Release(image->img_texture);
      free(image);
      image = NULL;
   }
   if (from)
      IDirect3DTexture9_Release(from);
   rhi_d3d9_image_unlock();
   return (TTGpuImage *)image;
}

static void rhi_d3d9_image_addref(void *ctx, TTGpuImage *of)
{
   (void)ctx;
   if (of)
      ((struct rhi_d3d9_image *)of)->img_references++;
}

static void rhi_d3d9_image_release(void *ctx, TTGpuImage *of)
{
   struct rhi_d3d9_image *image = (struct rhi_d3d9_image *)of;
   (void)ctx;
   if (!image || --image->img_references)
      return;
   rhi_d3d9_image_lock();
   IDirect3DTexture9_Release(image->img_texture);
   rhi_d3d9_image_unlock();
   free(image);
}

static unsigned rhi_d3d9_image_width(void *ctx, TTGpuImage *of)
{
   (void)ctx;
   return of ? ((struct rhi_d3d9_image *)of)->img_width : 0;
}

static unsigned rhi_d3d9_image_height(void *ctx, TTGpuImage *of)
{
   (void)ctx;
   return of ? ((struct rhi_d3d9_image *)of)->img_height : 0;
}

static size_t rhi_d3d9_image_bytes(void *ctx, TTGpuImage *of)
{
   const size_t bytes = (size_t)rhi_d3d9_image_width(ctx, of) * rhi_d3d9_image_height(ctx, of) * 4;
   return bytes + bytes / 3;
}

/* A page of several replacements: cleared to what says that there is none */
static TTGpuImage *rhi_d3d9_page_begin(void *ctx, TTGpuImage *reuse, int width, int height, int levels)
{
   struct rhi_d3d9_image *page = (struct rhi_d3d9_image *)reuse;
   int i;
   (void)ctx;
   rhi_d3d9_image_lock();
   if (!page || page->img_width != (unsigned)width || page->img_height != (unsigned)height)
      page = rhi_d3d9_image_new((unsigned)width, (unsigned)height, levels, true);
   for (i = 0; page && i < page->img_levels; i++)
   {
      IDirect3DSurface9 *surface = NULL;
      if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(page->img_texture, (UINT)i, &surface)) && surface)
      {
         IDirect3DDevice9_ColorFill(rhi_d3d9.d3d9_device, surface, NULL, 0xff000000ul);
         IDirect3DSurface9_Release(surface);
      }
   }
   rhi_d3d9_image_unlock();
   return (TTGpuImage *)page;
}

/* (Only from texture_tracker_on_queues_reset, which is in a scene.) Drawn,
 * as Direct3D 9 stretches nothing from a texture that is not drawn on. */
static void rhi_d3d9_page_blit(void *ctx, TTGpuImage *to, TTGpuImage *of, const TTPageBlit *blit)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const struct rhi_d3d9_image *page = (const struct rhi_d3d9_image *)to, *source = (const struct rhi_d3d9_image *)of;
   float which[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   int x = blit->dst_x, y = blit->dst_y, width = blit->dst_w, height = blit->dst_h, i;
   (void)ctx;
   if (!page || !source || !rhi_d3d9.d3d9_ps_level)
      return;
   rhi_d3d9_image_lock();
   for (i = 0; i < page->img_levels; i++)
   {
      const unsigned across = page->img_width >> i ? page->img_width >> i : 1;
      const unsigned down   = page->img_height >> i ? page->img_height >> i : 1;
      IDirect3DSurface9 *surface = NULL;
      int level = i - blit->full_res_levels;
      if (level < 0)
         level = 0;
      if (level >= source->img_levels)
         level = source->img_levels - 1;
      if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(page->img_texture, (UINT)i, &surface)) && surface)
      {
         const unsigned wide = source->img_width >> level ? source->img_width >> level : 1;
         const unsigned high = source->img_height >> level ? source->img_height >> level : 1;
         const int u = blit->src_x >> level, v = blit->src_y >> level;
         rhi_d3d9_begin(page->img_texture, across, down, rhi_d3d9.d3d9_ps_level, source->img_texture,
               1.0f / (float)wide, 1.0f / (float)high);
         which[0] = (float)level;
         IDirect3DDevice9_SetPixelShaderConstantF(device, 1, which, 1);
         rhi_d3d9_sample_between(0, source->img_texture);
         IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
         IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MAXMIPLEVEL, 0);
         IDirect3DDevice9_SetRenderTarget(device, 0, surface);
         rhi_d3d9_rect((float)x, (float)y, (float)(x + width), (float)(y + height), (float)u, (float)v,
               (float)(u + (blit->src_w >> level)), (float)(v + (blit->src_h >> level)));
         IDirect3DSurface9_Release(surface);
      }
      x    >>= 1;
      y    >>= 1;
      width  = width  >> 1 > 1 ? width  >> 1 : 1;
      height = height >> 1 > 1 ? height >> 1 : 1;
   }
   IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
   IDirect3DDevice9_SetTexture(device, 0, NULL);
   rhi_d3d9_image_unlock();
}

static void rhi_d3d9_page_end(void *ctx, TTGpuImage *page)
{
   (void)ctx;
   (void)page;
}

/* With the device held and nothing listed: no textures are followed */
static void rhi_d3d9_stop_tracking(void)
{
   unsigned i;
   if (!rhi_d3d9.d3d9_tracker)
      return;
   for (i = 0; i < RHI_D3D9_KEPT; i++)
   {
      if (rhi_d3d9.d3d9_kept[i].kept_tracked)
         texture_tracker_vram_free(rhi_d3d9.d3d9_kept[i].kept_tracked);
      rhi_d3d9.d3d9_kept[i].kept_tracked  = NULL;
      rhi_d3d9.d3d9_kept[i].kept_tracking = false;
   }
   texture_tracker_free(rhi_d3d9.d3d9_tracker);
   rhi_d3d9.d3d9_tracker          = NULL;
   rhi_d3d9.d3d9_track_uploading  = false;
   rhi_d3d9.d3d9_replaced         = hd_handle_make_none();
}

/* With the device held and nothing listed: textures are followed from here
 * on, if they are to be */
static void rhi_d3d9_start_tracking(void)
{
   static const DWORD *const code[RHI_D3D9_3POINT + 1][3] = {
      { rhi_d3d9_code_ps_hd4, rhi_d3d9_code_ps_hd8, rhi_d3d9_code_ps_hd15 },
      { rhi_d3d9_code_ps_hd4_linear, rhi_d3d9_code_ps_hd8_linear, rhi_d3d9_code_ps_hd15_linear },
      { rhi_d3d9_code_ps_hd4_3point, rhi_d3d9_code_ps_hd8_3point, rhi_d3d9_code_ps_hd15_3point }
   };
   static const TTRect all = { 0, 0, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H };
   TTGpuBackend backend;
   IDirect3DTexture9 *test = NULL;
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   unsigned i;
   if (!rhi_d3d9.d3d9_track_wanted || !rhi_d3d9.d3d9_scale)
      return;
   if (!rhi_d3d9.d3d9_ps_level && FAILED(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_level,
               &rhi_d3d9.d3d9_ps_level)))
      rhi_d3d9.d3d9_ps_level = NULL;
   if (!rhi_d3d9.d3d9_ps_replaced[0][0] && !rhi_d3d9.d3d9_replaced_refused)
      for (i = 0; i < (RHI_D3D9_3POINT + 1) * 3; i++)
         if (FAILED(IDirect3DDevice9_CreatePixelShader(device, code[i / 3][i % 3], &rhi_d3d9.d3d9_ps_replaced[i / 3][i % 3])))
         {
            /* (they are about as long as shader model 3 is sure to take) */
            rhi_d3d9.d3d9_ps_replaced[i / 3][i % 3] = NULL;
            if (!rhi_d3d9.d3d9_replaced_refused && log_cb)
               log_cb(RETRO_LOG_WARN, "[D3D9] the device does not take all of the shaders for replaced textures\n");
            rhi_d3d9.d3d9_replaced_refused = true;
         }
   if (rhi_d3d9.d3d9_tracker)
      return;
   rhi_d3d9.d3d9_no_abgr = FAILED(IDirect3DDevice9_CreateTexture(device, 4, 4, 1, 0, D3DFMT_A8B8G8R8,
            D3DPOOL_DEFAULT, &test, NULL));
   if (test)
      IDirect3DTexture9_Release(test);
   backend.ctx              = &rhi_d3d9;
   backend.upload_levels    = rhi_d3d9_image_upload;
   backend.image_addref     = rhi_d3d9_image_addref;
   backend.image_release    = rhi_d3d9_image_release;
   backend.image_width      = rhi_d3d9_image_width;
   backend.image_height     = rhi_d3d9_image_height;
   backend.image_vram_bytes = rhi_d3d9_image_bytes;
   backend.page_begin       = rhi_d3d9_page_begin;
   backend.page_blit        = rhi_d3d9_page_blit;
   backend.page_end         = rhi_d3d9_page_end;
   backend.staging_alloc    = rhi_d3d9_staging_alloc;
   backend.staging_release  = rhi_d3d9_staging_release;
   texture_tracker_set_texture_dir_mode(rhi_d3d9.d3d9_track_folder);
   rhi_d3d9.d3d9_track_folder_used = rhi_d3d9.d3d9_track_folder;
   if (!(rhi_d3d9.d3d9_tracker = texture_tracker_new(&backend, NULL)))
      return;
   /* It starts from VRAM as it is: palettes sent once would be blank. */
   texture_tracker_upload(rhi_d3d9.d3d9_tracker, all, GPU_get_vram(), 0);
   rhi_d3d9.d3d9_track_row0    = RHI_D3D9_VRAM_H;
   rhi_d3d9.d3d9_track_row1    = 0;
   rhi_d3d9.d3d9_track_changed = true;
}

/* With the device held: the options, where they changed */
static void rhi_d3d9_apply_tracking(void)
{
   if (rhi_d3d9.d3d9_tracker && rhi_d3d9.d3d9_track_changed)
   {
      rhi_d3d9.d3d9_track_changed = false;
      if (rhi_d3d9.d3d9_track_folder != rhi_d3d9.d3d9_track_folder_used)
      {
         texture_tracker_set_texture_dir_mode(rhi_d3d9.d3d9_track_folder);
         texture_tracker_reload_textures_from_disk(rhi_d3d9.d3d9_tracker);
         rhi_d3d9.d3d9_track_folder_used = rhi_d3d9.d3d9_track_folder;
      }
      texture_tracker_set_config(rhi_d3d9.d3d9_tracker, &rhi_d3d9.d3d9_track_config);
      texture_tracker_set_cache_budgets(rhi_d3d9.d3d9_tracker, rhi_d3d9.d3d9_track_ram, rhi_d3d9.d3d9_track_vram);
      texture_tracker_ensure_directories(rhi_d3d9.d3d9_tracker, rhi_d3d9.d3d9_track_config.dump_enabled,
            rhi_d3d9.d3d9_replace_wanted);
   }
}

/* With the device held, in a scene and nothing listed: a frame has gone
 * by for the tracker, and Track Textures may have been switched. */
static void rhi_d3d9_track_frame(void)
{
   if (!rhi_d3d9.d3d9_track_wanted)
   {
      rhi_d3d9_stop_tracking();
      return;
   }
   rhi_d3d9_start_tracking();
   if (!rhi_d3d9.d3d9_tracker)
      return;
   rhi_d3d9_apply_tracking();
   texture_tracker_on_queues_reset(rhi_d3d9.d3d9_tracker);
   texture_tracker_endFrame(rhi_d3d9.d3d9_tracker);
}

/* With the device held: the replacement @handle is for, as s1, and what
 * draw.ps.asm goes by, for a texture of @shift texels' bits to a word. Its
 * image comes back with a reference that is the caller's. */
static TTGpuImage *rhi_d3d9_bind_replaced(HdTextureHandle handle, unsigned shift)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const HdTexture replaced = texture_tracker_get_hd_texture(rhi_d3d9.d3d9_tracker, handle);
   const struct rhi_d3d9_image *image = (const struct rhi_d3d9_image *)replaced.texture;
   const int across = replaced.texel_rect.width / replaced.vram_rect.width;
   const int down   = replaced.texel_rect.height / replaced.vram_rect.height;
   float constants[3][4];
   int   repeat[4] = { 1, 0, 0, 0 };
   int   last = 0, most = across >> shift < down ? across >> shift : down;
   if (!image)
      return NULL;
   while ((2 << last) <= most)
      last++;
   if (last)
      repeat[0] = 2;
   constants[0][0] = (float)across;
   constants[0][1] = (float)down;
   constants[0][2] = 1.0f / (float)(1u << shift);
   constants[0][3] = (float)last;
   constants[1][0] = (float)replaced.texel_rect.x;
   constants[1][1] = (float)replaced.texel_rect.y;
   constants[1][2] = (float)replaced.texel_rect.width;
   constants[1][3] = (float)replaced.texel_rect.height;
   constants[2][0] = (float)replaced.vram_rect.x;
   constants[2][1] = (float)replaced.vram_rect.y;
   constants[2][2] = (float)image->img_width;
   constants[2][3] = (float)image->img_height;
   IDirect3DDevice9_SetPixelShaderConstantF(device, 15, constants[0], 3);
   IDirect3DDevice9_SetPixelShaderConstantI(device, 0, repeat, 1);
   rhi_d3d9_sample_between(1, image->img_texture);
   IDirect3DDevice9_SetSamplerState(device, 1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
   IDirect3DDevice9_SetSamplerState(device, 1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
   IDirect3DDevice9_SetSamplerState(device, 1, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
   IDirect3DDevice9_SetSamplerState(device, 1, D3DSAMP_MAXMIPLEVEL, 0);
   return replaced.texture;
}
#endif

/* With the device held and the VRAM texture brought up to date: the list
 * is gone through, and emptied. */
static void rhi_d3d9_run_list(const uint16_t *vram)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale  = rhi_d3d9.d3d9_scale;
   const unsigned width  = RHI_D3D9_VRAM_W * scale;
   const unsigned height = RHI_D3D9_VRAM_H * scale;
   const unsigned margin = rhi_d3d9.d3d9_margin;
   IDirect3DTexture9 *texture = NULL;
   /* (what an entry's are the same as the last one's is not set again) */
   IDirect3DVertexShader9 *vertex_shader = NULL;
   IDirect3DPixelShader9  *pixel_shader  = NULL;
   RECT     clipped;
   uint32_t written[RHI_D3D9_BLOCK_ROWS];
   unsigned i, areas = 0, group = 0, buffered = 0;
   bool     drawing = false, testing = false;
#if defined(TEXTURE_DUMPING_ENABLED)
   TTGpuImage     *replaced = NULL;
   HdTextureHandle replaced_by = hd_handle_make_none();
   unsigned        replaced_draw = RHI_D3D9_DRAWS;
#endif

   memset(&clipped, 0, sizeof(clipped));
   memset(written, 0, sizeof(written));
   rhi_d3d9_drop_covered();
   rhi_d3d9_bring_uploads_over();
   for (i = 0; i < rhi_d3d9.d3d9_op_count; i++)
   {
      const struct rhi_d3d9_op *op = &rhi_d3d9_ops[i];
      if (op->op_kind == RHI_D3D9_OP_NONE)
         continue;
      if (op->op_kind == RHI_D3D9_OP_LATE)
      {
         rhi_d3d9_draw_areas(areas);
         areas   = 0;
         drawing = false;
         if (vram)
            rhi_d3d9_send_blocks(vram, rhi_d3d9_late_blocks[op->op_from_x], NULL);
         continue;
      }
      if (op->op_kind != RHI_D3D9_OP_SNAPSHOT)
      {
         const uint32_t columns = rhi_d3d9_block_columns(op->op_x0, op->op_x1);
         unsigned row;
         for (row = op->op_y0 >> 4; row <= (unsigned)(op->op_y1 - 1) >> 4; row++)
            written[row] |= columns;
      }
      if (op->op_kind == RHI_D3D9_OP_AREA)
      {
         static const uint8_t corner[6] = { 0, 1, 2, 1, 3, 2 };
         struct rhi_d3d9_vertex *v;
         unsigned c;
         if (areas == RHI_D3D9_MAX_AREAS)
         {
            rhi_d3d9_draw_areas(areas);
            areas = 0;
         }
         v = &rhi_d3d9_area_vertices[areas++ * 6];
         for (c = 0; c < 6; c++)
         {
            const unsigned x = corner[c] & 1 ? op->op_x1 : op->op_x0;
            const unsigned y = corner[c] & 2 ? op->op_y1 : op->op_y0;
            v[c].vx_x = (float)(x * scale);
            v[c].vx_y = (float)(y * scale);
            v[c].vx_u = (float)x;
            v[c].vx_v = (float)y;
         }
         drawing = false;
      }
      else if (op->op_kind != RHI_D3D9_OP_TRIANGLES)
      {
         rhi_d3d9_draw_areas(areas);
         areas   = 0;
         drawing = false;
         if (op->op_kind == RHI_D3D9_OP_COPY)
            rhi_d3d9_draw_copy(op);
         else if (op->op_kind == RHI_D3D9_OP_SNAPSHOT)
         {
            /* (it is not a texture while it is copied to) */
            IDirect3DDevice9_SetTexture(device, 0, NULL);
            rhi_d3d9_take_snapshot(op);
         }
         else
            rhi_d3d9_transfer_rect(op, rhi_d3d9.d3d9_ps_vram, rhi_d3d9.d3d9_upload, RHI_D3D9_VRAM_W, RHI_D3D9_VRAM_H,
                  1, op->op_x0, op->op_y0, op->op_x1, op->op_y1, op->op_x0, op->op_y0);
      }
      else
      {
         IDirect3DVertexShader9 *const shades_vertex = op->op_draw == RHI_D3D9_DRAW_PLAIN
            ? rhi_d3d9.d3d9_vs_color : rhi_d3d9.d3d9_vs_texture;
         IDirect3DPixelShader9 *shades_pixel = rhi_d3d9.d3d9_ps_draw[op->op_filter][op->op_draw];
         float constants[4];
         RECT  clip;
         rhi_d3d9_draw_areas(areas);
         areas = 0;
#if defined(TEXTURE_DUMPING_ENABLED)
         if (!hd_handle_is_none(&op->op_replaced))
         {
            const unsigned kind = op->op_draw - RHI_D3D9_DRAW_4BPP;
            IDirect3DPixelShader9 *shades = op->op_filter <= RHI_D3D9_3POINT
               ? rhi_d3d9.d3d9_ps_replaced[op->op_filter][kind] : NULL;
            if (!shades)
               shades = rhi_d3d9.d3d9_ps_replaced[RHI_D3D9_NEAREST][kind];
            if (shades && (!replaced || replaced_draw != op->op_draw || hd_handle_ne(&replaced_by, &op->op_replaced)))
            {
               rhi_d3d9_image_release(NULL, replaced);
               replaced      = rhi_d3d9_bind_replaced(op->op_replaced, 2 - kind);
               replaced_by   = op->op_replaced;
               replaced_draw = op->op_draw;
            }
            if (shades && replaced)
               shades_pixel = shades;
         }
#endif
         if (i >= buffered && (buffered = rhi_d3d9_buffer_vertices(i)) <= i)
            continue;
         if (!drawing)
         {
            rhi_d3d9_begin(rhi_d3d9.d3d9_picture, width, height, shades_pixel,
                  rhi_d3d9.d3d9_vram, 0.0f, 0.0f);
            IDirect3DDevice9_SetVertexDeclaration(device, rhi_d3d9.d3d9_draw_decl);
            /* (DrawPrimitiveUP leaves none) */
            IDirect3DDevice9_SetStreamSource(device, 0, rhi_d3d9.d3d9_vertex_buffer, 0,
                  sizeof(rhi_d3d9_draw_vertices[0]));
            IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, TRUE);
            /* (color.vs.asm: VRAM's pixels to clip space. The GPU draws
             * the pixels whose own coordinates are inside a primitive,
             * the top and left edges counted in. At 1x a pixel is tested
             * at those coordinates, its top left corner, which is where
             * Direct3D 9 has a pixel's coordinates anyway; at more, in
             * its middle, as the OpenGL renderer tests it.) */
            constants[0] = 2.0f * (float)scale / (float)(width + margin);
            constants[1] = -2.0f * (float)scale / (float)(height + margin);
            constants[2] = -1.0f + ((float)(margin * 2) - (rhi_d3d9_on_grid() ? 0.0f : 1.0f)) / (float)(width + margin);
            constants[3] = 1.0f - ((float)(margin * 2) - (rhi_d3d9_on_grid() ? 0.0f : 1.0f)) / (float)(height + margin);
            IDirect3DDevice9_SetVertexShaderConstantF(device, 0, constants, 1);
            if (rhi_d3d9.d3d9_depth)
            {
               IDirect3DDevice9_SetDepthStencilSurface(device, rhi_d3d9.d3d9_depth);
               IDirect3DDevice9_SetRenderState(device, D3DRS_ZWRITEENABLE, TRUE);
               IDirect3DDevice9_SetRenderState(device, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            }
            drawing = true;
            testing = false;
            texture = rhi_d3d9.d3d9_vram;
            vertex_shader = NULL;
            pixel_shader  = shades_pixel;
            clipped.right = clipped.left - 1;   /* (none) */
         }
         if (op->op_draw != RHI_D3D9_DRAW_PLAIN
               && texture != (op->op_draw == RHI_D3D9_DRAW_PICTURE ? rhi_d3d9.d3d9_copied : rhi_d3d9.d3d9_vram))
         {
            texture = op->op_draw == RHI_D3D9_DRAW_PICTURE ? rhi_d3d9.d3d9_copied : rhi_d3d9.d3d9_vram;
            IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)texture);
         }
         if (vertex_shader != shades_vertex)
            IDirect3DDevice9_SetVertexShader(device, shades_vertex);
         vertex_shader = shades_vertex;
         if (pixel_shader != shades_pixel)
            IDirect3DDevice9_SetPixelShader(device, shades_pixel);
         pixel_shader = shades_pixel;
         if (op->op_depth_group && op->op_depth_group != group)
         {
            const struct rhi_d3d9_area *of = &rhi_d3d9_depth_groups[op->op_depth_group - 1];
            D3DRECT rect;
            rect.x1 = (LONG)(of->area_x0 * (int)scale + (int)margin);
            rect.y1 = (LONG)(of->area_y0 * (int)scale + (int)margin);
            rect.x2 = (LONG)(of->area_x1 * (int)scale + (int)margin);
            rect.y2 = (LONG)(of->area_y1 * (int)scale + (int)margin);
            /* (which goes by the scissor rectangle, this draw's) */
            IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, FALSE);
            IDirect3DDevice9_Clear(device, 1, &rect, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
            IDirect3DDevice9_SetRenderState(device, D3DRS_SCISSORTESTENABLE, TRUE);
            group = op->op_depth_group;
         }
         if (testing != (op->op_depth_group != 0))
         {
            testing = op->op_depth_group != 0;
            IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, testing ? D3DZB_TRUE : D3DZB_FALSE);
         }
         clip.left   = (LONG)(op->op_clip_x0 * scale + margin);
         clip.top    = (LONG)(op->op_clip_y0 * scale + margin);
         clip.right  = (LONG)(op->op_clip_x1 * scale + margin);
         clip.bottom = (LONG)(op->op_clip_y1 * scale + margin);
         if (memcmp(&clip, &clipped, sizeof(clip)))
            IDirect3DDevice9_SetScissorRect(device, &clip);
         clipped = clip;
         /* (draw.ps.asm) */
         constants[0] = psx_gpu_dither_mode == DITHER_UPSCALED ? 1.0f : 1.0f / (float)scale;
         constants[1] = 0.0f;
         constants[2] = 0.0f;
         constants[3] = op->op_mask_bit ? 1.0f : 0.0f;
         if (rhi_d3d9_two_passes(op->op_draw, op->op_blend, op->op_tested != 0, op->op_mask_bit != 0))
         {
            constants[2] = -1.0f;
            rhi_d3d9_set_blend(op, RHI_D3D9_OVER, false);
            rhi_d3d9_draw_pass(op, constants, false);
            constants[2] = 1.0f;
         }
         if (op->op_blend == RHI_D3D9_ADD_QUARTER)
            constants[1] = -0.75f;
         rhi_d3d9_set_blend(op, op->op_blend, op->op_draw != RHI_D3D9_DRAW_PLAIN && constants[2] == 0.0f);
         /* The half of what is there is made with 127 of 255, a little less
          * than a half, so that with whatever blending has left below the
          * five bits of a channel they come out as the GPU's, rounded down.
          * The half of what is drawn is a whole number of 255ths. (With 256
          * levels it is made with 128, which keeps white.) */
         rhi_d3d9_draw_pass(op, constants, op->op_blend == RHI_D3D9_AVERAGE);
      }
   }
   rhi_d3d9_draw_areas(areas);
   IDirect3DDevice9_SetStreamSource(device, 0, NULL, 0, 0);
#if defined(TEXTURE_DUMPING_ENABLED)
   if (replaced)
   {
      IDirect3DDevice9_SetTexture(device, 1, NULL);
      rhi_d3d9_image_release(NULL, replaced);
   }
#endif
   for (i = 0; i < RHI_D3D9_KEPT * RHI_D3D9_BLOCK_ROWS; i++)
      rhi_d3d9.d3d9_kept[i / RHI_D3D9_BLOCK_ROWS].kept_changed[i % RHI_D3D9_BLOCK_ROWS]
         |= written[i % RHI_D3D9_BLOCK_ROWS];
   rhi_d3d9.d3d9_op_count          = 0;
   rhi_d3d9.d3d9_draw_vertex_count = 0;
   rhi_d3d9.d3d9_stretch_count     = 0;
   rhi_d3d9.d3d9_snapshot          = 0;
   rhi_d3d9_end_depth_group();
   rhi_d3d9.d3d9_depth_group_count = 0;
   memset(rhi_d3d9.d3d9_brought, 0, sizeof(rhi_d3d9.d3d9_brought));
   rhi_d3d9_forget_uploads();
   rhi_d3d9_forget_sampled();
   rhi_d3d9_forget_written();
}

/* How the picture's colours are shown, for show.ps.asm and the like */
static void rhi_d3d9_set_shown_levels(void)
{
   float levels[4];
   levels[0] = rhi_d3d9.d3d9_wide ? 255.0f : 31.875f;
   levels[1] = rhi_d3d9.d3d9_wide ? 0.25f : 0.015625f;
   levels[2] = psx_internal_color_mode == PSX_INTERNAL_COLOR_16BPP ? 0.25f : 0.0f;
   levels[3] = rhi_d3d9.d3d9_wide ? 1.0f : 8.0f;
   IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 0, levels, 1);
}

/* With the device held: whether the frame is averaged to native pixels
 * (Supersampling), and what that takes is there */
static bool rhi_d3d9_averages(void)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale = rhi_d3d9.d3d9_scale;
   if (!rhi_d3d9.d3d9_average_wanted || scale == 1 || rhi_d3d9.d3d9_average_refused)
      return false;
   if (rhi_d3d9.d3d9_light)
      return true;
   if (     rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_average_across,
                  &rhi_d3d9.d3d9_ps_average_across), "averaging shader", scale)
         && rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_average_down,
                  &rhi_d3d9.d3d9_ps_average_down), "averaging shader", scale)
         && rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, MEDNAFEN_CORE_GEOMETRY_MAX_W,
                  MEDNAFEN_CORE_GEOMETRY_MAX_H * scale, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F,
                  D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_light, NULL), "averaged picture", scale))
      return true;
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_light);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_average_across);
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_ps_average_down);
   rhi_d3d9.d3d9_average_refused = true;
   return false;
}

/* What average.ps.asm goes by, after the begin of its pass: @texel is one
 * texel of what it reads, in the direction it averages in. */
static void rhi_d3d9_set_average(bool across, float texel)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const int   scale[4] = { (int)rhi_d3d9.d3d9_scale, 0, 0, 0 };
   const float first = -0.5f * (float)(rhi_d3d9.d3d9_scale - 1) * texel;
   const bool  srgb  = psx_hdr_sdr_eotf == 2;
   const float power = psx_hdr_sdr_eotf == 1 ? 2.2f : 2.4f;
   float constants[3][4];
   constants[0][0] = across ? first : 0.0f;
   constants[0][1] = across ? 0.0f : first;
   constants[0][2] = across ? texel : 0.0f;
   constants[0][3] = across ? 0.0f : texel;
   constants[1][0] = 1.0f / (float)rhi_d3d9.d3d9_scale;
   constants[1][1] = 1.0f / 255.0f;
   constants[1][2] = across ? 1.0f / 12.92f : 12.92f;
   constants[1][3] = 0.0f;
   constants[2][0] = !srgb ? 0.0f : across ? 0.055f / 1.055f : -0.055f;
   constants[2][1] = !srgb ? 1.0f : across ? 1.0f / 1.055f : 1.055f;
   constants[2][2] = across ? power : 1.0f / power;
   constants[2][3] = !srgb ? -1.0f : across ? 0.04045f : 0.0031308f;
   IDirect3DDevice9_SetPixelShaderConstantI(device, 0, scale, 1);
   IDirect3DDevice9_SetPixelShaderConstantF(device, 1, constants[0], 3);
   if (across)
      rhi_d3d9_set_shown_levels();
}

/* With the device held: how many times the frame is halved for Adaptive
 * Smoothing, 0 without it, and what that takes is there. (Halving comes out
 * at native size from a power of two alone, which every scale there is is.) */
static unsigned rhi_d3d9_smooths(void)
{
   static const DWORD *const code[RHI_D3D9_HALVES] = {
      rhi_d3d9_code_ps_smooth, rhi_d3d9_code_ps_smooth2, rhi_d3d9_code_ps_smooth3, rhi_d3d9_code_ps_smooth4
   };
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale = rhi_d3d9.d3d9_scale;
   unsigned i, levels = 0;
   while (levels < RHI_D3D9_HALVES && (2u << levels) <= scale)
      levels++;
   if (!rhi_d3d9.d3d9_smooth_wanted && rhi_d3d9.d3d9_ps_smooth)
      rhi_d3d9_release_smoothing();   /* (a hundred megabytes at 16x) */
   if (!rhi_d3d9.d3d9_smooth_wanted || !levels || (1u << levels) != scale || rhi_d3d9.d3d9_smooth_refused)
      return 0;
   if (rhi_d3d9.d3d9_ps_smooth)
      return levels;
   for (i = 0; i < levels; i++)
      if (!rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, MEDNAFEN_CORE_GEOMETRY_MAX_W * (scale >> (i + 1)),
                  MEDNAFEN_CORE_GEOMETRY_MAX_H * (scale >> (i + 1)), 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                  D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_halves[i], NULL), "halved picture", scale))
         break;
   /* (the last one made is what says that all of it is there) */
   if (     i == levels
         && rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, MEDNAFEN_CORE_GEOMETRY_MAX_W,
                  MEDNAFEN_CORE_GEOMETRY_MAX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                  D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_flatness, NULL), "picture's flatness", scale)
         && rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_smooth_first,
                  &rhi_d3d9.d3d9_ps_smooth_first), "smoothing shader", scale)
         && (levels == 1 || rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_smooth_halve,
                  &rhi_d3d9.d3d9_ps_smooth_halve), "smoothing shader", scale))
         && rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_smooth_blur,
                  &rhi_d3d9.d3d9_ps_smooth_blur), "smoothing shader", scale)
         && rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, code[levels - 1],
                  &rhi_d3d9.d3d9_ps_smooth), "smoothing shader", scale))
      return levels;
   rhi_d3d9_release_smoothing();
   rhi_d3d9.d3d9_smooth_refused = true;
   return 0;
}

/* The last place to read at in @width by @height native pixels from the
 * corner of a texture of the largest frame, @times as large as native */
static void rhi_d3d9_last_texel(float *constant, unsigned width, unsigned height, unsigned times)
{
   constant[0] = ((float)width - 0.5f / (float)times) / (float)MEDNAFEN_CORE_GEOMETRY_MAX_W;
   constant[1] = ((float)height - 0.5f / (float)times) / (float)MEDNAFEN_CORE_GEOMETRY_MAX_H;
   constant[2] = 0.0f;
   constant[3] = 0.0f;
}

/* With the device held: what is displayed, @width by @height native pixels,
 * halved @levels times, and the flatness of the last (smooth.ps.asm) */
static void rhi_d3d9_halve(unsigned levels, unsigned width, unsigned height)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   IDirect3DTexture9 *from = rhi_d3d9.d3d9_picture;
   unsigned across = RHI_D3D9_VRAM_W * rhi_d3d9.d3d9_scale;
   unsigned down   = RHI_D3D9_VRAM_H * rhi_d3d9.d3d9_scale;
   unsigned i, times = rhi_d3d9.d3d9_scale;
   float u = (float)(rhi_d3d9.d3d9_display_x * times);
   float v = (float)(rhi_d3d9.d3d9_display_y * times);
   float constants[2][4];
   for (i = 0; i < levels; i++)
   {
      times /= 2;
      rhi_d3d9_begin(rhi_d3d9.d3d9_halves[i], MEDNAFEN_CORE_GEOMETRY_MAX_W * times,
            MEDNAFEN_CORE_GEOMETRY_MAX_H * times, i ? rhi_d3d9.d3d9_ps_smooth_halve : rhi_d3d9.d3d9_ps_smooth_first,
            from, 1.0f / (float)across, 1.0f / (float)down);
      if (!i)
         rhi_d3d9_set_shown_levels();
      constants[0][0] = -0.5f / (float)across;
      constants[0][1] = -0.5f / (float)down;
      constants[0][2] = 0.5f / (float)across;
      constants[0][3] = 0.5f / (float)down;
      IDirect3DDevice9_SetPixelShaderConstantF(device, 1, constants[0], 1);
      rhi_d3d9_rect(0.0f, 0.0f, (float)(width * times), (float)(height * times), u, v,
            u + (float)(width * times * 2), v + (float)(height * times * 2));
      from   = rhi_d3d9.d3d9_halves[i];
      across = MEDNAFEN_CORE_GEOMETRY_MAX_W * times;
      down   = MEDNAFEN_CORE_GEOMETRY_MAX_H * times;
      u      = 0.0f;
      v      = 0.0f;
   }
   rhi_d3d9_begin(rhi_d3d9.d3d9_flatness, across, down, rhi_d3d9.d3d9_ps_smooth_blur, from,
         1.0f / (float)across, 1.0f / (float)down);
   rhi_d3d9_sample_between(0, from);
   constants[0][0] = -0.5f / (float)across;
   constants[0][1] = -0.5f / (float)down;
   constants[0][2] = 0.5f / (float)across;
   constants[0][3] = 0.5f / (float)down;
   rhi_d3d9_last_texel(constants[1], width, height, 1);
   IDirect3DDevice9_SetPixelShaderConstantF(device, 1, constants[0], 2);
   rhi_d3d9_rect(0.0f, 0.0f, (float)width, (float)height, 0.0f, 0.0f, (float)width, (float)height);
}

/* What the frame is made of with Adaptive Smoothing, after its begin. Its
 * textures are unbound again by rhi_d3d9_draw_frame. */
static void rhi_d3d9_set_smoothing(unsigned levels, unsigned width, unsigned height)
{
   float constants[7][4];
   unsigned i;
   memset(constants, 0, sizeof(constants));
   constants[0][0] = (float)levels;
   constants[0][1] = (float)MEDNAFEN_CORE_GEOMETRY_MAX_W / (float)RHI_D3D9_VRAM_W;
   constants[0][2] = (float)rhi_d3d9.d3d9_display_x / (float)RHI_D3D9_VRAM_W;
   constants[0][3] = (float)rhi_d3d9.d3d9_display_y / (float)RHI_D3D9_VRAM_H;
   constants[1][0] = (float)MEDNAFEN_CORE_GEOMETRY_MAX_H / (float)RHI_D3D9_VRAM_H;
   rhi_d3d9_sample_between(1, rhi_d3d9.d3d9_flatness);
   for (i = 0; i < levels; i++)
   {
      rhi_d3d9_sample_between(2 + i, rhi_d3d9.d3d9_halves[i]);
      rhi_d3d9_last_texel(constants[2 + i], width, height, rhi_d3d9.d3d9_scale >> (i + 1));
   }
   rhi_d3d9_last_texel(constants[6], width, height, 1);
   IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 1, constants[0], 7);
   rhi_d3d9_set_shown_levels();
}

/* With the device held: the samples of what is displayed, averaged, into
 * the picture */
static void rhi_d3d9_resolve_shown(unsigned width, unsigned height)
{
   IDirect3DSurface9 *picture = NULL;
   const unsigned scale = rhi_d3d9.d3d9_scale;
   unsigned x0 = rhi_d3d9.d3d9_display_x, x1 = x0 + width;
   unsigned y0 = rhi_d3d9.d3d9_display_y, y1 = y0 + height;
   RECT rect, samples;
   if (!width || !height || FAILED(IDirect3DTexture9_GetSurfaceLevel(rhi_d3d9.d3d9_picture, 0, &picture)))
      return;
   /* (it goes on at VRAM's other edge) */
   if (x1 > RHI_D3D9_VRAM_W)
   {
      x0 = 0;
      x1 = RHI_D3D9_VRAM_W;
   }
   if (y1 > RHI_D3D9_VRAM_H)
   {
      y0 = 0;
      y1 = RHI_D3D9_VRAM_H;
   }
   rect.left   = (LONG)(x0 * scale);
   rect.top    = (LONG)(y0 * scale);
   rect.right  = (LONG)(x1 * scale);
   rect.bottom = (LONG)(y1 * scale);
   samples = rect;
   rhi_d3d9_past_margin(&samples);
   IDirect3DDevice9_StretchRect(rhi_d3d9.d3d9_device, rhi_d3d9.d3d9_samples, &samples, picture, &rect, D3DTEXF_NONE);
   IDirect3DSurface9_Release(picture);
}

/* With the device held: whether a display in 24 bits has its colour
 * smoothed, and what that takes is there. (Asked for each frame, so that
 * nothing is made when a movie starts.) */
static bool rhi_d3d9_smooths_movies(void)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   if (!rhi_d3d9.d3d9_movie_wanted || rhi_d3d9.d3d9_movie_refused)
      return false;
   if (rhi_d3d9.d3d9_ps_movie)
      return true;
   if (     rhi_d3d9_made(IDirect3DDevice9_CreateTexture(device, RHI_D3D9_MOVIE_W, RHI_D3D9_MOVIE_H, 1,
                  D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rhi_d3d9.d3d9_movie, NULL),
                  "movie texture", 1)
         && rhi_d3d9_made(IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_code_ps_movie, &rhi_d3d9.d3d9_ps_movie),
                  "movie shader", 1))
      return true;
   RHI_D3D9_RELEASE(rhi_d3d9.d3d9_movie);
   rhi_d3d9.d3d9_movie_refused = true;
   return false;
}

/* After a begin with the 24 bit shader: where in VRAM the display is */
static void rhi_d3d9_set_scan24(void)
{
   float where[4];
   where[0] = (float)rhi_d3d9.d3d9_display_x;
   where[1] = (float)rhi_d3d9.d3d9_display_y;
   where[2] = 1.0f / RHI_D3D9_VRAM_W;
   where[3] = 1.0f / RHI_D3D9_VRAM_H;
   IDirect3DDevice9_SetPixelShaderConstantF(rhi_d3d9.d3d9_device, 0, where, 1);
}

/* With the device held: the frame, into @frame. Its size comes back in
 * @width and @height. */
static void rhi_d3d9_draw_frame(IDirect3DTexture9 *frame, unsigned *width, unsigned *height)
{
   IDirect3DDevice9 *device = rhi_d3d9.d3d9_device;
   const unsigned scale = rhi_d3d9.d3d9_scale;
   /* (a frame's pixels to a native one) */
   const bool     averaged = rhi_d3d9_averages();
   const unsigned shown = averaged ? 1 : scale;
   const bool     movie = rhi_d3d9_smooths_movies();
   const unsigned smoothed = averaged || rhi_d3d9.d3d9_display_24bpp || rhi_d3d9.d3d9_display_off
      ? 0 : rhi_d3d9_smooths();
   const struct rhi_display_rect rect = rhi_display_rect_compute(&rhi_d3d9.d3d9_layout);
   unsigned frame_width  = rect.rect_width * shown;
   unsigned frame_height = rect.rect_height * shown;
   uint16_t shown_width, shown_height;
   float x0, y0, x1, y1;
   unsigned i;

   rhi_display_resolution(&rhi_d3d9.d3d9_layout, &shown_width, &shown_height);
   if (frame_width > MEDNAFEN_CORE_GEOMETRY_MAX_W * shown)
      frame_width = MEDNAFEN_CORE_GEOMETRY_MAX_W * shown;
   if (frame_height > MEDNAFEN_CORE_GEOMETRY_MAX_H * shown)
      frame_height = MEDNAFEN_CORE_GEOMETRY_MAX_H * shown;
   *width  = frame_width;
   *height = frame_height;
   if (rhi_d3d9.d3d9_samples && !rhi_d3d9.d3d9_display_24bpp && !rhi_d3d9.d3d9_display_off)
      rhi_d3d9_resolve_shown(shown_width, shown_height);

   /* Where the display lies in the frame: its left edge rect_x from the
    * frame's left, its bottom edge rect_y from the frame's bottom. */
   x0 = (float)rect.rect_x * (float)shown;
   x1 = x0 + (float)shown_width * (float)shown;
   y1 = (float)frame_height - (float)rect.rect_y * (float)shown;
   y0 = y1 - (float)shown_height * (float)shown;

   if (rhi_d3d9.d3d9_display_24bpp && movie)
   {
      float size[4];
      if (shown_width > MEDNAFEN_CORE_GEOMETRY_MAX_W)
         shown_width = MEDNAFEN_CORE_GEOMETRY_MAX_W;
      if (shown_height > MEDNAFEN_CORE_GEOMETRY_MAX_H)
         shown_height = MEDNAFEN_CORE_GEOMETRY_MAX_H;
      if (!rhi_d3d9.d3d9_display_off && shown_width && shown_height)
      {
         const float across = (float)shown_width + 2.0f, down = (float)shown_height + 2.0f;
         rhi_d3d9_begin(rhi_d3d9.d3d9_movie, RHI_D3D9_MOVIE_W, RHI_D3D9_MOVIE_H, rhi_d3d9.d3d9_ps_scan24,
               rhi_d3d9.d3d9_vram, 1.0f, 1.0f);
         rhi_d3d9_set_scan24();
         rhi_d3d9_rect(0.0f, 0.0f, across, down, 0.0f, 0.0f, across, down);
      }
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_movie, rhi_d3d9.d3d9_movie, 1.0f, 1.0f);
      rhi_d3d9_sample_between(0, rhi_d3d9.d3d9_movie);
      size[0] = 1.0f / (float)RHI_D3D9_MOVIE_W;
      size[1] = 1.0f / (float)RHI_D3D9_MOVIE_H;
      size[2] = 0.0f;
      size[3] = 0.0f;
      IDirect3DDevice9_SetPixelShaderConstantF(device, 0, size, 1);
      x1 = x0 + (float)shown_width * (float)shown;
      y1 = y0 + (float)shown_height * (float)shown;
   }
   else if (rhi_d3d9.d3d9_display_24bpp)
   {
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_scan24, rhi_d3d9.d3d9_vram,
            1.0f, 1.0f);
      rhi_d3d9_set_scan24();
   }
   else if (averaged)
   {
      const float u = (float)rhi_d3d9.d3d9_display_x * (float)scale;
      const float v = (float)rhi_d3d9.d3d9_display_y * (float)scale;
      rhi_d3d9_begin(rhi_d3d9.d3d9_light, MEDNAFEN_CORE_GEOMETRY_MAX_W, MEDNAFEN_CORE_GEOMETRY_MAX_H * scale,
            rhi_d3d9.d3d9_ps_average_across, rhi_d3d9.d3d9_picture,
            1.0f / (float)(RHI_D3D9_VRAM_W * scale), 1.0f / (float)(RHI_D3D9_VRAM_H * scale));
      if (shown_width > MEDNAFEN_CORE_GEOMETRY_MAX_W)
         shown_width = MEDNAFEN_CORE_GEOMETRY_MAX_W;
      if (shown_height > MEDNAFEN_CORE_GEOMETRY_MAX_H)
         shown_height = MEDNAFEN_CORE_GEOMETRY_MAX_H;
      if (!rhi_d3d9.d3d9_display_off && shown_width && shown_height)
      {
         rhi_d3d9_set_average(true, 1.0f / (float)(RHI_D3D9_VRAM_W * scale));
         rhi_d3d9_rect(0.0f, 0.0f, (float)shown_width, (float)shown_height * (float)scale, u, v,
               u + (float)shown_width * (float)scale, v + (float)shown_height * (float)scale);
      }
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_average_down, rhi_d3d9.d3d9_light,
            1.0f / (float)MEDNAFEN_CORE_GEOMETRY_MAX_W, 1.0f / (float)(MEDNAFEN_CORE_GEOMETRY_MAX_H * scale));
      rhi_d3d9_set_average(false, 1.0f / (float)(MEDNAFEN_CORE_GEOMETRY_MAX_H * scale));
      x1 = x0 + (float)shown_width;
      y1 = y0 + (float)shown_height;
   }
   else if (smoothed)
   {
      if (shown_width > MEDNAFEN_CORE_GEOMETRY_MAX_W)
         shown_width = MEDNAFEN_CORE_GEOMETRY_MAX_W;
      if (shown_height > MEDNAFEN_CORE_GEOMETRY_MAX_H)
         shown_height = MEDNAFEN_CORE_GEOMETRY_MAX_H;
      if (shown_width && shown_height)
         rhi_d3d9_halve(smoothed, shown_width, shown_height);
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_smooth, rhi_d3d9.d3d9_picture,
            1.0f / (float)MEDNAFEN_CORE_GEOMETRY_MAX_W, 1.0f / (float)MEDNAFEN_CORE_GEOMETRY_MAX_H);
      rhi_d3d9_set_smoothing(smoothed, shown_width, shown_height);
      x1 = x0 + (float)shown_width * (float)scale;
      y1 = y0 + (float)shown_height * (float)scale;
   }
   else
      rhi_d3d9_begin(frame, frame_width, frame_height, rhi_d3d9.d3d9_ps_show, rhi_d3d9.d3d9_picture,
            1.0f / (float)(RHI_D3D9_VRAM_W * scale), 1.0f / (float)(RHI_D3D9_VRAM_H * scale));
   if (!rhi_d3d9.d3d9_display_24bpp && !averaged && !smoothed)
      rhi_d3d9_set_shown_levels();
   /* (what the display does not cover is black) */
   IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xff000000ul, 1.0f, 0);
   if (rhi_d3d9.d3d9_display_off || !shown_width || !shown_height)
      return;
   if (rhi_d3d9.d3d9_display_24bpp || smoothed)
      rhi_d3d9_rect(x0, y0, x1, y1, 0.0f, 0.0f, (float)shown_width, (float)shown_height);
   else if (averaged)
      rhi_d3d9_rect(x0, y0, x1, y1, 0.0f, 0.0f, (float)shown_width, (float)shown_height * (float)scale);
   else
   {
      const float u0 = (float)rhi_d3d9.d3d9_display_x * (float)scale;
      const float v0 = (float)rhi_d3d9.d3d9_display_y * (float)scale;
      rhi_d3d9_rect(x0, y0, x1, y1, u0, v0,
            u0 + (float)shown_width * (float)scale, v0 + (float)shown_height * (float)scale);
   }
   /* (the next frame draws into these) */
   for (i = 0; smoothed && i <= smoothed; i++)
      IDirect3DDevice9_SetTexture(device, 1 + i, NULL);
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
   const bool         hidden = psx_frame_hidden;
   bool               shown = false;

   /* (nothing could be made on the device: a picture all the same) */
   if (fb && iface && !rhi_d3d9.d3d9_scale)
   {
      rhi_d3d9.d3d9_ops_at_frame = 0;
      rhi_d3d9_forget_list();
      video_cb(psx_frame_hidden ? NULL : fb, width, height, pitch);
      return;
   }
   if (!fb || !iface)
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

   /* Other samples: the textures are made again. */
   if (rhi_d3d9.d3d9_samples_wanted != rhi_d3d9.d3d9_samples_asked)
   {
      iface->lock_context(iface->handle);
      rhi_d3d9_make_all();
      iface->unlock_context(iface->handle);
      if (!rhi_d3d9.d3d9_scale)
         return;
   }

   /* Another colour depth: the picture's 32 levels are not 256 of the same
    * colours. (The other way round they are.) */
   if (rhi_d3d9.d3d9_wide != (psx_internal_color_mode == PSX_INTERNAL_COLOR_32BPP))
   {
      rhi_d3d9.d3d9_wide = !rhi_d3d9.d3d9_wide;
      if (rhi_d3d9.d3d9_wide)
         rhi_d3d9_mark_all();
   }

   /* (the software rasterizer's VRAM, whole: this waits for its thread) */
   rhi_d3d9_end_upload();
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9_track_written();
#endif
   rhi_d3d9_mark_written_rows();
   vram  = rhi_d3d9.d3d9_any_marked ? GPU_get_vram() : NULL;
   index = iface->get_sync_index(iface->handle);
   /* (before the device is taken: the frontend needs it to finish) */
   if (!hidden)
      iface->wait_sync_index(iface->handle);
   iface->lock_context(iface->handle);
   frame = index < RHI_D3D9_SYNC_INDICES ? rhi_d3d9.d3d9_frame[index] : NULL;
   if (frame && SUCCEEDED(IDirect3DDevice9_BeginScene(rhi_d3d9.d3d9_device)))
   {
      if (vram)
         rhi_d3d9_bring_vram_over(vram, rhi_d3d9.d3d9_picture_whole);
      rhi_d3d9.d3d9_picture_whole = false;
      rhi_d3d9_run_list(vram);
#if defined(TEXTURE_DUMPING_ENABLED)
      rhi_d3d9_track_frame();
#endif
      /* A transfer that goes on writes its rows before anything the next
       * list will have. */
      rhi_d3d9.d3d9_transfer_coming = GPU_TransferRows(&transfer_y, &transfer_height);
      if (rhi_d3d9.d3d9_transfer_coming)
      {
         if (rhi_d3d9.d3d9_upload_known)
            rhi_d3d9_list_upload();
         else
            rhi_d3d9_left_upload();
      }
      rhi_d3d9.d3d9_ops_at_frame = rhi_d3d9.d3d9_op_count;
      /* (Run-Ahead does not show it) */
      if (!hidden)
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

/* ---- states kept by the frontend ---- */

/* With the device held: the blocks of @blocks from the picture to one put
 * aside, or back, in as few rectangles as their rows make. Samples are put
 * aside as they are. Where only their averages are, those are drawn: nothing
 * else is copied into what has samples. */
static bool rhi_d3d9_copy_blocks(const struct rhi_d3d9_kept *kept, bool back, const uint32_t *blocks)
{
   const LONG width = (LONG)(32 * rhi_d3d9.d3d9_scale), height = (LONG)(16 * rhi_d3d9.d3d9_scale);
   const bool drawn = back && rhi_d3d9.d3d9_samples && !kept->kept_samples
      && SUCCEEDED(IDirect3DDevice9_BeginScene(rhi_d3d9.d3d9_device));
   IDirect3DSurface9 *picture = rhi_d3d9_drawn_on(rhi_d3d9.d3d9_picture), *aside = kept->kept_samples;
   IDirect3DSurface9 *source, *target;
   bool copied = true;
   unsigned row, last;
   if (drawn)
   {
      const unsigned across = RHI_D3D9_VRAM_W * rhi_d3d9.d3d9_scale, down = RHI_D3D9_VRAM_H * rhi_d3d9.d3d9_scale;
      rhi_d3d9_begin(rhi_d3d9.d3d9_picture, across, down, rhi_d3d9.d3d9_ps_move, kept->kept_picture,
            1.0f / (float)across, 1.0f / (float)down);
      rhi_d3d9_set_mask_bit(false);
   }
   if (aside)
      IDirect3DSurface9_AddRef(aside);
   else
      aside = rhi_d3d9_drawn_on(kept->kept_picture);
   source = back ? aside : picture;
   target = back ? picture : aside;
   if (source && target)
      for (row = 0; row < RHI_D3D9_BLOCK_ROWS; row = last)
      {
         uint32_t columns = blocks[row];
         LONG x = 0;
         for (last = row + 1; last < RHI_D3D9_BLOCK_ROWS && blocks[last] == columns; last++)
            ;
         while (columns)
         {
            RECT rect;
            for (; !(columns & 1); columns >>= 1)
               x++;
            rect.left   = x * width;
            rect.top    = (LONG)row * height;
            rect.bottom = (LONG)last * height;
            for (; columns & 1; columns >>= 1)
               x++;
            rect.right  = x * width;
            if (drawn)
               rhi_d3d9_rect((float)rect.left, (float)rect.top, (float)rect.right, (float)rect.bottom,
                     (float)rect.left, (float)rect.top, (float)rect.right, (float)rect.bottom);
            else
            {
               RECT at = rect;
               if (!back || kept->kept_samples)
                  rhi_d3d9_past_margin(&at);
               if (kept->kept_samples)
                  rect = at;
               if (FAILED(IDirect3DDevice9_StretchRect(rhi_d3d9.d3d9_device, source, &at, target, &rect, D3DTEXF_NONE)))
                  copied = false;
            }
         }
      }
   if (drawn)
   {
      IDirect3DDevice9_EndScene(rhi_d3d9.d3d9_device);
      IDirect3DDevice9_SetTexture(rhi_d3d9.d3d9_device, 0, NULL);
   }
   if (source)
      IDirect3DSurface9_Release(source);
   if (target)
      IDirect3DSurface9_Release(target);
   return copied;
}

/* With the device held: somewhere to put the picture of a state aside */
static void rhi_d3d9_make_kept(struct rhi_d3d9_kept *kept, bool samples)
{
   const unsigned scale = rhi_d3d9.d3d9_scale;
   unsigned i, size = scale * scale * (samples ? rhi_d3d9.d3d9_sample_count : 1);
   /* (in pictures of native size, all of them) */
   for (i = 0; i < RHI_D3D9_KEPT; i++)
      if (rhi_d3d9.d3d9_kept[i].kept_samples)
         size += scale * scale * rhi_d3d9.d3d9_sample_count;
      else if (rhi_d3d9.d3d9_kept[i].kept_picture)
         size += scale * scale;
   memset(kept->kept_changed, 0xff, sizeof(kept->kept_changed));
   if ((samples || kept != rhi_d3d9.d3d9_kept)
         && size > RHI_D3D9_KEPT_BYTES / (RHI_D3D9_VRAM_W * RHI_D3D9_VRAM_H * 4))
      return;
   if (samples)
   {
      if (FAILED(IDirect3DDevice9_CreateRenderTarget(rhi_d3d9.d3d9_device, RHI_D3D9_VRAM_W * scale + rhi_d3d9.d3d9_margin,
                  RHI_D3D9_VRAM_H * scale + rhi_d3d9.d3d9_margin, D3DFMT_A8R8G8B8,
                  (D3DMULTISAMPLE_TYPE)rhi_d3d9.d3d9_sample_count, 0, FALSE, &kept->kept_samples, NULL)))
         kept->kept_samples = NULL;
   }
   else if (FAILED(IDirect3DDevice9_CreateTexture(rhi_d3d9.d3d9_device, RHI_D3D9_VRAM_W * scale, RHI_D3D9_VRAM_H * scale, 1,
               D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &kept->kept_picture, NULL)))
      kept->kept_picture = NULL;
}

/* The picture as it is after a frame, for a state. A texture is made for
 * it the first time; after that only the blocks drawn on since are copied. */
bool rhi_d3d9_snapshot_save(uint32_t *slot, uint32_t *gen)
{
   static uint32_t generation;
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   struct rhi_d3d9_kept *kept = rhi_d3d9.d3d9_kept;
   unsigned i;

   if (!iface || !rhi_d3d9.d3d9_scale || rhi_d3d9.d3d9_picture_whole || rhi_d3d9.d3d9_op_count != rhi_d3d9.d3d9_ops_at_frame)
      return false;
   for (i = 0; i < RHI_D3D9_KEPT && kept->kept_generation; i++)
      kept++;
   if (i == RHI_D3D9_KEPT)
      return false;
   iface->lock_context(iface->handle);
   if (!kept->kept_picture && !kept->kept_samples && rhi_d3d9.d3d9_samples)
      rhi_d3d9_make_kept(kept, true);
   /* (a device that does not copy samples to samples says so here) */
   if (kept->kept_samples && !rhi_d3d9_copy_blocks(kept, false, kept->kept_changed))
      RHI_D3D9_RELEASE(kept->kept_samples);
   if (!kept->kept_samples)
   {
      if (!kept->kept_picture)
         rhi_d3d9_make_kept(kept, false);
      if (kept->kept_picture)
         rhi_d3d9_copy_blocks(kept, false, kept->kept_changed);
   }
   iface->unlock_context(iface->handle);
   if (!kept->kept_picture && !kept->kept_samples)
      return false;
   memset(kept->kept_changed, 0, sizeof(kept->kept_changed));
   memcpy(kept->kept_drawn, rhi_d3d9.d3d9_drawn, sizeof(kept->kept_drawn));
   memcpy(kept->kept_quad_vertex, rhi_d3d9.d3d9_quad_vertex, sizeof(kept->kept_quad_vertex));
   kept->kept_quad_draw  = rhi_d3d9.d3d9_quad_draw;
   kept->kept_quad_blend = rhi_d3d9.d3d9_quad_blend;
   kept->kept_quad_taken = rhi_d3d9.d3d9_quad_taken;
#if defined(TEXTURE_DUMPING_ENABLED)
   rhi_d3d9_track_written();
   kept->kept_tracking = rhi_d3d9.d3d9_tracker && texture_tracker_vram_keep(rhi_d3d9.d3d9_tracker, &kept->kept_tracked);
#endif
   if (!++generation)
      generation++;
   kept->kept_generation = generation;
   *slot = i;
   *gen  = generation;
   return true;
}

bool rhi_d3d9_snapshot_valid(uint32_t slot, uint32_t gen)
{
   return slot < RHI_D3D9_KEPT && gen && rhi_d3d9.d3d9_kept[slot].kept_generation == gen
         && rhi_d3d9.d3d9_iface && rhi_d3d9.d3d9_scale && !rhi_d3d9.d3d9_picture_whole;
}

/* The picture as it was when the state was saved. The load has just been
 * told of (rhi_d3d9_loaded), so what the VRAM texture is to have is noted,
 * and what it listed for the picture is not needed. */
bool rhi_d3d9_snapshot_restore(uint32_t slot, uint32_t gen)
{
   const struct retro_hw_render_interface_d3d9 *iface = rhi_d3d9.d3d9_iface;
   struct rhi_d3d9_kept *kept = &rhi_d3d9.d3d9_kept[slot];
   uint32_t loaded[RHI_D3D9_BLOCK_ROWS];
   unsigned i;
   if (!rhi_d3d9_snapshot_valid(slot, gen))
      return false;
   iface->lock_context(iface->handle);
   rhi_d3d9_copy_blocks(kept, true, kept->kept_changed);
   iface->unlock_context(iface->handle);
   for (i = 0; i < RHI_D3D9_KEPT * RHI_D3D9_BLOCK_ROWS; i++)
      if (i / RHI_D3D9_BLOCK_ROWS != slot)
         rhi_d3d9.d3d9_kept[i / RHI_D3D9_BLOCK_ROWS].kept_changed[i % RHI_D3D9_BLOCK_ROWS]
            |= kept->kept_changed[i % RHI_D3D9_BLOCK_ROWS];
   memset(kept->kept_changed, 0, sizeof(kept->kept_changed));
   memcpy(loaded, rhi_d3d9.d3d9_loaded, sizeof(loaded));
   rhi_d3d9_forget_list();
   memcpy(rhi_d3d9.d3d9_loaded, loaded, sizeof(loaded));
   memcpy(rhi_d3d9.d3d9_drawn, kept->kept_drawn, sizeof(kept->kept_drawn));
   memcpy(rhi_d3d9.d3d9_quad_vertex, kept->kept_quad_vertex, sizeof(kept->kept_quad_vertex));
   rhi_d3d9.d3d9_quad_draw  = kept->kept_quad_draw;
   rhi_d3d9.d3d9_quad_blend = kept->kept_quad_blend;
   rhi_d3d9.d3d9_quad_taken = kept->kept_quad_taken;
#if defined(TEXTURE_DUMPING_ENABLED)
   /* (without that it starts over from the rows the load has changed) */
   if (rhi_d3d9.d3d9_tracker && kept->kept_tracking)
   {
      texture_tracker_vram_restore(rhi_d3d9.d3d9_tracker, kept->kept_tracked);
      rhi_d3d9.d3d9_track_row0 = RHI_D3D9_VRAM_H;
      rhi_d3d9.d3d9_track_row1 = 0;
   }
#endif
   if (rhi_d3d9.d3d9_transfer_coming)
      rhi_d3d9_left_upload();
   rhi_d3d9.d3d9_ops_at_frame = rhi_d3d9.d3d9_op_count;
   return true;
}

void rhi_d3d9_snapshot_release(uint32_t slot, uint32_t gen)
{
   if (slot < RHI_D3D9_KEPT && rhi_d3d9.d3d9_kept[slot].kept_generation == gen)
      rhi_d3d9.d3d9_kept[slot].kept_generation = 0;
}

#endif /* HAVE_D3D9 */
