#ifndef __RHI_LIB_D3D9_H__
#define __RHI_LIB_D3D9_H__

#include <boolean.h>

/* The core on a Direct3D 9 device (rhi/rhi_lib_d3d9.c, rhi/D3D_BACKENDS.md).
 * So far the device shows the frame and the software rasterizer draws it. */
bool rhi_d3d9_open(bool is_pal);
void rhi_d3d9_finalize_frame(const void *fb, unsigned width,
      unsigned height, unsigned pitch);

#endif
