#ifndef __RHI_LIB_METAL_H__
#define __RHI_LIB_METAL_H__

/* The Metal renderer's entry points: those of rhi_lib_vulkan.h, which
 * it shares the libretro glue with (rhi_lib_metal.c). Apple's systems. */

#include <stdint.h>
#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

//void rhi_metal_set_blend_mode(enum blending_modes mode);
void rhi_metal_set_environment(retro_environment_t cb);
void rhi_metal_set_video_refresh(retro_video_refresh_t cb);
void rhi_metal_get_system_av_info(struct retro_system_av_info *info);

bool rhi_metal_open(bool is_pal);
void rhi_metal_refresh_variables(void);
void rhi_metal_prepare_frame(void);
void rhi_metal_apply_pending_geometry(void);
void rhi_metal_finalize_frame(const void *fb, unsigned width,
                               unsigned height, unsigned pitch);

void rhi_metal_set_tex_window(uint8_t tww, uint8_t twh,
                               uint8_t twx, uint8_t twy);

void rhi_metal_invalidate_clut_cache(void);
bool rhi_metal_read_clut_cache(uint16_t x, uint16_t y, unsigned count,
      uint16_t *clut, bool *live);
void rhi_metal_select_clut_cache(uint16_t x, uint16_t y, unsigned count);
void rhi_metal_begin_pgxp_depth_group(void);


void rhi_metal_set_draw_area(uint16_t x0, uint16_t y0,
                              uint16_t x1, uint16_t y1);

void rhi_metal_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart);

void rhi_metal_set_horizontal_display_range(uint16_t x1, uint16_t x2);

void rhi_metal_set_vertical_display_range(uint16_t y1, uint16_t y2);

void rhi_metal_set_display_mode(bool depth_24bpp,
                                 bool is_pal,
                                 bool is_480i,
                                 int width_mode); //enum width_modes

void rhi_metal_push_triangle(float p0x, float p0y, float p0w,
                              float p1x, float p1y, float p1w,
                              float p2x, float p2y, float p2w,
                              uint32_t c0,
                              uint32_t c1,
                              uint32_t c2,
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
                              int blend_mode, //enum blending_modes
                              bool mask_test, bool set_mask,
                              bool may_be_2d);

void rhi_metal_push_quad(float p0x, float p0y, float p0w,
                          float p1x, float p1y, float p1w,
                          float p2x, float p2y, float p2w,
                          float p3x, float p3y, float p3w,
                          uint32_t c0,
                          uint32_t c1,
                          uint32_t c2,
                          uint32_t c3,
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
                          int blend_mode, //enum blending_modes
                          bool mask_test, bool set_mask,
                          bool is_sprite, bool may_be_2d);

void rhi_metal_push_line(float p0x, float p0y,
                          float p1x, float p1y,
                          uint32_t c0,
                          uint32_t c1,
                          bool dither,
                          int blend_mode, //enum blending_modes
                          bool mask_test, bool set_mask);

void rhi_metal_load_image(uint16_t x, uint16_t y,
                           uint16_t w, uint16_t h,
                           const uint16_t *src, uint32_t stride,
                           bool mask_test, bool set_mask);

/* Several non-overlapping rects (x, y, w, h), at most 8, in one GPU
 * round trip. */
bool rhi_metal_read_vram_rects(const uint16_t (*rects)[4], unsigned count,
                                uint16_t *vram);

/* The same begun at a frame's end and ended when a state is saved, with
 * nothing written to VRAM in between. False if there is none. */
bool rhi_metal_read_ahead(const uint16_t (*rects)[4], unsigned count);
bool rhi_metal_read_ahead_end(uint16_t *vram);

void rhi_metal_fill_rect(uint32_t color,
                          uint16_t x, uint16_t y,
                          uint16_t w, uint16_t h);

void rhi_metal_copy_rect(uint16_t src_x, uint16_t src_y,
                          uint16_t dst_x, uint16_t dst_y,
                          uint16_t w, uint16_t h, 
                          bool mask_test, bool set_mask);

void rhi_metal_toggle_display(bool status);

bool rhi_metal_has_software_renderer(void);
bool rhi_metal_context_ready(void);
bool rhi_metal_snapshot_save(uint32_t *slot, uint32_t *gen);
bool rhi_metal_snapshot_valid(uint32_t slot, uint32_t gen);
bool rhi_metal_snapshot_restore(uint32_t slot, uint32_t gen);
void rhi_metal_snapshot_release(uint32_t slot, uint32_t gen);

unsigned rhi_metal_slot_begin(void);
void rhi_metal_slot_stash(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           bool back);
bool rhi_metal_slot_capture(unsigned slot, uint16_t x, uint16_t y,
                             uint16_t w, uint16_t h);
void rhi_metal_slot_end(void);
void rhi_metal_slot_show(int slot);
void rhi_metal_history_restart(void);

#ifdef __cplusplus
}
#endif

#endif /*__RHI_LIB_METAL_H__*/
