#ifndef __RHI_INTF_H__
#define __RHI_INTF_H__

#include "libretro.h"

#define SOUND_FREQUENCY 44100

/* NTSC content on NTSC clock, PAL content on PAL clock. */
#define FPS_NTSC_INTERLACED    59.940
#define FPS_NTSC_NONINTERLACED 59.826
#define FPS_PAL_INTERLACED     50.000
#define FPS_PAL_NONINTERLACED  49.761

enum rhi_renderer_type
{
   RHI_SOFTWARE = 0,
   RHI_OPENGL,
   RHI_VULKAN
};

enum force_renderer_type
{
   AUTO = 0,
   FORCE_OPENGL,
   FORCE_VULKAN,
   FORCE_D3D12,
   FORCE_D3D11,
   FORCE_D3D9,
   FORCE_SOFTWARE,
   FORCE_DEKO3D,
   FORCE_METAL
};

enum blending_modes
{
   BLEND_MODE_OPAQUE     = -1,
   BLEND_MODE_AVERAGE    =  0,
   BLEND_MODE_ADD        =  1,
   BLEND_MODE_SUBTRACT   =  2,
   BLEND_MODE_ADD_FOURTH =  3
};

enum width_modes
{
   WIDTH_MODE_256 = 0,
   WIDTH_MODE_320,
   WIDTH_MODE_512,
   WIDTH_MODE_640,
   WIDTH_MODE_368
};

enum height_modes
{
   HEIGHT_MODE_240 = 0,
   HEIGHT_MODE_480
};

#ifdef __cplusplus
extern "C" {
#endif

void rhi_intf_set_environment(retro_environment_t cb);
void rhi_intf_set_video_refresh(retro_video_refresh_t cb);
void rhi_intf_get_system_av_info(struct retro_system_av_info *info);

enum force_renderer_type rhi_intf_get_renderer_request(void);
bool rhi_intf_open(bool is_pal, enum force_renderer_type force_type);
void rhi_intf_close(void);

/* On while a loaded state's VRAM is handed to the renderer: those uploads
 * are not the game's. */
void rhi_intf_state_vram(bool loading);
void rhi_intf_refresh_variables(void);
void rhi_intf_prepare_frame(void);
void rhi_intf_apply_pending_geometry(void);
void rhi_intf_finalize_frame(const void *fb, unsigned width,
                             unsigned height, unsigned pitch);

void rhi_intf_set_tex_window(uint8_t tww, uint8_t twh,
                             uint8_t twx, uint8_t twy);

/* Whether a sprite shows a texel twice where the console does (gpu_sprite.c),
 * blended: or under the mask test. Not where a texture filter goes between
 * texels, or with textures in place of the game's own. */
bool rhi_intf_repeats_texels(bool blended);

/* GP0(01) clear cache and reset: the hardware renderers drop any retained
 * CLUT so the next 4/8bpp draw fetches its palette from VRAM again. */
void rhi_intf_invalidate_clut_cache(void);
bool rhi_intf_read_clut_cache(uint16_t x, uint16_t y, unsigned count,
      uint16_t *clut, bool *live);
void rhi_intf_select_clut_cache(uint16_t x, uint16_t y, unsigned count);
void rhi_intf_begin_pgxp_depth_group(void);
void rhi_intf_set_draw_area(uint16_t x0, uint16_t y0,
                            uint16_t x1, uint16_t y1);
void rhi_intf_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart);
void rhi_intf_set_horizontal_display_range(uint16_t x1, uint16_t x2);
void rhi_intf_set_vertical_display_range(uint16_t y1, uint16_t y2);
void rhi_intf_set_display_mode(bool depth_24bpp,
                               bool is_pal,
                               bool is_480i,
                               int width_mode); //enum

void rhi_intf_push_triangle(float p0x, float p0y, float p0w,
                            float p1x, float p1y, float p1w,
                            float p2x, float p2y, float p2w,
                            uint32_t c0, uint32_t c1, uint32_t c2,
                            /* Optional precise vertex colours: 3 floats per
                             * vertex in 0..~2 scale (1.0 = 0xFF), or NULL to
                             * derive from the packed bytes above. Carries the
                             * GTE's pre-saturation colour, which can exceed
                             * white; only meaningful on an fp16 target. */
                            const float *precise_rgb,
                            const uint32_t *uv_fraction,
                            uint16_t t0x, uint16_t t0y,
                            uint16_t t1x, uint16_t t1y,
                            uint16_t t2x, uint16_t t2y,
                            uint16_t min_u, uint16_t min_v,
                            uint16_t max_u, uint16_t max_v,
                            uint16_t texpage_x, uint16_t texpage_y,
                            uint16_t clut_x, uint16_t clut_y,
                            uint8_t texture_blend_mode,
                            uint8_t depth_shift,
                            bool dither,
                            /* This is really an `enum blending_modes`
                             * but I don't want to deal with enums in the
                             * FFI */
                            int blend_mode,
                            bool mask_test,
                            bool set_mask,
                            /* Sprite-like geometry: no enhanced UV offset. */
                            bool may_be_2d,
                            uint32_t uv_offset);

/* Triangle and quad UVs include the decoder's floating-interpolation bias. Pass that
 * bias separately, packed as u | v << 16, so native interpolation can
 * recover the command UVs. */
void rhi_intf_push_quad(float p0x, float p0y, float p0w,
                        float p1x, float p1y, float p1w,
                        float p2x, float p2y, float p2w,
                        float p3x, float p3y, float p3w,
                        uint32_t c0,
                        uint32_t c1,
                        uint32_t c2,
                        uint32_t c3,
                        /* As push_triangle: 4x3 floats or NULL. */
                        const float *precise_rgb,
                        uint16_t t0x, uint16_t t0y,
                        uint16_t t1x, uint16_t t1y,
                        uint16_t t2x, uint16_t t2y,
                        uint16_t t3x, uint16_t t3y,
                        uint16_t min_u, uint16_t min_v,
                        uint16_t max_u, uint16_t max_v,
                        uint16_t texpage_x, uint16_t texpage_y,
                        uint16_t clut_x, uint16_t clut_y,
                        uint8_t texture_blend_mode,
                        uint8_t depth_shift,
                        bool dither,
                        int blend_mode,
                        bool mask_test,
                        bool set_mask,
                        bool is_sprite,
                        bool may_be_2d,
                        uint32_t uv_offset);

void rhi_intf_push_line(int16_t p0x, int16_t p0y,
                        int16_t p1x, int16_t p1y, const float *precise,
                        uint32_t c0,
                        uint32_t c1,
                        bool dither,
                        /* This is really an `enum blending_modes`
                         * but I don't want to deal with enums in the FFI */
                        int blend_mode,
                        bool mask_test,
                        bool set_mask);

/* A CPU-to-VRAM upload of the rectangle (x, y, w, h).  Its pixels come
 * from src: with stride 0, src is VRAM and the rectangle is read at its
 * own coordinates, wrapping at 1024x512 as VRAM does; otherwise src holds
 * only the rectangle, row after row, stride pixels apart, and is valid for
 * the call alone, so a renderer that keeps it for later copies it. */
void rhi_intf_load_image(uint16_t x, uint16_t y,
                         uint16_t w, uint16_t h,
                         const uint16_t *src, uint32_t stride,
                         bool mask_test,
                         bool set_mask);

/* RHI_SRC_ROW and its neighbours (rhi_tt.h) read such a source. */

/* All of VRAM, for a state being saved. A frontend that saves one every so
 * many frames (rewind) does it after it has shown the picture: at the end of
 * the frame before, what is not in vram yet is asked for already, so that
 * the save need not wait for the GPU. */
bool rhi_intf_read_vram_state(uint16_t *vram);

bool rhi_intf_read_vram(uint16_t x, uint16_t y,
                        uint16_t w, uint16_t h,
                        uint16_t *vram);

void rhi_intf_fill_rect(uint32_t color,
                        uint16_t x, uint16_t y,
                        uint16_t w, uint16_t h);

void rhi_intf_copy_rect(uint16_t src_x, uint16_t src_y,
                        uint16_t dst_x, uint16_t dst_y,
                        uint16_t w, uint16_t h, 
                        bool mask_test, bool set_mask);

enum rhi_renderer_type rhi_intf_is_type(void);
/* Whether the hardware renderer's pixels are the console's own, each at a
 * texel. At others, between them, a sprite's texture coordinates need a bias
 * when they count down, and do not reach their last. */
bool rhi_intf_on_console_grid(void);
/* The Direct3D 9 renderer: rhi_intf_is_type() is RHI_SOFTWARE with it,
 * the software rasterizer being beneath it. */
bool rhi_intf_on_d3d9(void);

void rhi_intf_toggle_display(bool status);

bool rhi_intf_has_software_renderer(void);
bool rhi_intf_context_ready(void);
uint32_t rhi_intf_vram_dirty_groups(unsigned br);
bool rhi_intf_snapshot_save(uint32_t *slot, uint32_t *gen);
bool rhi_intf_snapshot_valid(uint32_t slot, uint32_t gen);
bool rhi_intf_snapshot_restore(uint32_t slot, uint32_t gen);
void rhi_intf_snapshot_release(uint32_t slot, uint32_t gen);
/* A savestate was saved or loaded between frames: the renderer leaves the
 * frontend's context as a frame does */
void rhi_intf_return_to_frontend(void);

/* Pictures a patch has the core present, with a hardware renderer (gpu.c,
 * "Pictures a patch has the core present"; rectangles are VRAM's, in the
 * console's pixels). Between slot_begin, false where the renderer cannot
 * keep a picture, and slot_end the core has a picture drawn where the
 * game draws: slot_stash keeps a rectangle aside before it is written
 * and, with back, puts it back, so that after slot_end the renderer's
 * VRAM is what it was at slot_begin; slot_capture keeps the rectangle as
 * picture slot (below RHI_SLOT_PICTURES) at the internal resolution.
 * slot_show names the picture the frames from the next finalize on show
 * at the display's place instead of VRAM, -1 for none; rows of the display
 * the picture does not have are VRAM's as they are at that frame. */
#define RHI_SLOT_PICTURES 32
bool rhi_intf_slot_begin(void);
void rhi_intf_slot_stash(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                         bool back);
bool rhi_intf_slot_capture(unsigned slot, uint16_t x, uint16_t y,
                           uint16_t w, uint16_t h);
void rhi_intf_slot_end(void);
/* What is drawn from here to slot_end lies so much of a pixel further */
void rhi_intf_slot_part(float x, float y);
/* The same for what is drawn after a drawing offset (GP0 E5h) with n, 1 to 3,
 * in its bits 22 and 23; after one with 0 there is none. rhi_slot_layers:
 * any set since slot_begin */
#define RHI_SLOT_LAYERS 3
extern int rhi_slot_layers;
void rhi_intf_slot_layer_part(unsigned n, float x, float y);
void rhi_intf_slot_layer(unsigned n);
void rhi_intf_slot_show(int slot);

/* The picture goes on from somewhere else (the user loaded a state): what
 * is made of the frames before it, a temporal upscaler's history, starts
 * over. Not for the loads of run-ahead and netplay, which go on from the
 * picture there is. */
void rhi_intf_history_restart(void);

double rhi_common_get_timing_fps(void);
/* The console's own vertical blank rate, as the core reports it */
double rhi_console_timing_fps(void);
/* The rate the core's sound is to be played at */
double rhi_common_get_sample_rate(void);

/* Horizontal window the overscan crop keeps, in GPU clocks on the
 * scanline: start in the low 16 bits, width in the high 16 bits.  It is
 * the standard 2560-clock window from clock 608, or, for a game whose
 * GP1(06h) range is wider, that range clamped to the 2800-clock line. */
#define RHI_CROP_WIN_START(w) ((int32_t)((w) & 0xFFFFu))
#define RHI_CROP_WIN_WIDTH(w) ((int32_t)((w) >> 16))
uint32_t rhi_common_crop_window(int crop_overscan, int32_t x1, int32_t x2);
void rhi_common_patch_crop(int *overscan, int *offset, unsigned *crop,
      int *first, int *last, int *first_pal, int *last_pal);

float rhi_common_get_aspect_ratio(bool pal_content, int crop_overscan,
                                  int first_visible_scanline, int last_visible_scanline,
                                  int aspect_ratio_setting, bool vram_override, bool widescreen_override,
                                  int widescreen_hack_aspect_ratio_setting);

#ifdef __cplusplus
}
#endif

#endif /*__RHI_H__*/
