#ifndef __RHI_LIB_D3D9_H__
#define __RHI_LIB_D3D9_H__

#include <stdint.h>
#include <boolean.h>
#include <libretro.h>

/* The core on a Direct3D 9 device (rhi/rhi_lib_d3d9.c, rhi/D3D_BACKENDS.md).
 * So far VRAM is on the device and the device makes the frame; the
 * software rasterizer draws. */
bool rhi_d3d9_open(bool is_pal);
void rhi_d3d9_refresh_variables(void);
void rhi_d3d9_get_system_av_info(struct retro_system_av_info *info);
void rhi_d3d9_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart);
void rhi_d3d9_set_horizontal_display_range(uint16_t x1, uint16_t x2);
void rhi_d3d9_set_vertical_display_range(uint16_t y1, uint16_t y2);
void rhi_d3d9_set_display_mode(bool depth_24bpp, bool is_pal, bool is_480i, int width_mode);
void rhi_d3d9_toggle_display(bool status);
/* What is drawn next is not to be tested against the depth of what was
 * drawn before (PGXP Depth Buffer) */
void rhi_d3d9_begin_pgxp_depth_group(void);
/* The picture put aside on the device for a state the frontend keeps for
 * Run-Ahead (rhi_intf_snapshot_save) */
bool rhi_d3d9_snapshot_save(uint32_t *slot, uint32_t *gen);
bool rhi_d3d9_snapshot_valid(uint32_t slot, uint32_t gen);
bool rhi_d3d9_snapshot_restore(uint32_t slot, uint32_t gen);
void rhi_d3d9_snapshot_release(uint32_t slot, uint32_t gen);
void rhi_d3d9_finalize_frame(const void *fb, unsigned width,
      unsigned height, unsigned pitch);

#endif
