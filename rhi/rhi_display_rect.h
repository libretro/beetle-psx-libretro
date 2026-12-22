#ifndef RHI_DISPLAY_RECT_H
#define RHI_DISPLAY_RECT_H

/* Where the display lies in the frame a hardware renderer presents, from
 * the display registers and the crop options. The OpenGL and Direct3D 9
 * renderers both go by this, so they lay the picture out alike. (The
 * logic came from the Vulkan renderer by way of the OpenGL one.) */

#include <math.h>
#include <stdint.h>
#include <boolean.h>
#include <retro_inline.h>

#include "rhi_intf.h"

struct rhi_display_layout
{
   int      layout_crop_overscan;        /* 0 off, 1 static, 2 smart */
   int32_t  layout_image_offset_cycles;
   unsigned layout_image_crop;
   int32_t  layout_initial_scanline, layout_last_scanline;
   int32_t  layout_initial_scanline_pal, layout_last_scanline_pal;
   uint16_t layout_hrange[2], layout_vrange[2];
   int      layout_width_mode;           /* enum width_modes */
   bool     layout_is_pal, layout_is_480i;
};

struct rhi_display_rect
{
   int32_t  rect_x, rect_y;
   uint32_t rect_width, rect_height;
};

static INLINE int32_t rhi_display_clock_div(int width_mode)
{
   switch (width_mode)
   {
      case WIDTH_MODE_256:
         return 10;
      case WIDTH_MODE_512:
         return 5;
      case WIDTH_MODE_640:
         return 4;
      /* The unusual case: 368px mode. Width is 364 px for typical 368 mode
       * games but often times something different, which necessitates
       * checking width mode rather than calculated pixel width */
      case WIDTH_MODE_368:
         return 7;
      case WIDTH_MODE_320:
      default: /* (an out-of-range mode takes the 320 divider) */
         break;
   }
   return 8;
}

/* The frame's size in native pixels (width, height), and where in it the
 * display's own rectangle starts (x from the left, y from the bottom). */
static INLINE struct rhi_display_rect rhi_display_rect_compute(const struct rhi_display_layout *l)
{
   const int32_t clock_div     = rhi_display_clock_div(l->layout_width_mode);
   const int32_t offset_cycles = l->layout_image_offset_cycles;
   const int32_t h_start       = (int32_t)l->layout_hrange[0];
   struct rhi_display_rect r;
   uint32_t width, height = 0;
   int32_t  x, y = 0;

   if (l->layout_crop_overscan)
   {
      uint32_t win = rhi_common_crop_window(l->layout_crop_overscan, h_start,
            (int32_t)l->layout_hrange[1]);
      width = (uint32_t)((RHI_CROP_WIN_WIDTH(win) / clock_div) - l->layout_image_crop);
      /* Restore old center behaviour is render_state.horiz_start is intentionally very high.
       * 938 fixes Gunbird (1008) and Mobile Light Force (EU release of Gunbird),
       * but this value should be lowerer in the future if necessary. */
      if ((l->layout_hrange[0] < 938) && (l->layout_crop_overscan == 2))
         x = (int32_t)floor((offset_cycles / (double)clock_div) - (l->layout_image_crop / 2));
      else
         x = (int32_t)floor(((h_start - RHI_CROP_WIN_START(win) + offset_cycles) / (double)clock_div)
               - (l->layout_image_crop / 2));
   }
   else
   {
      width = (uint32_t)(2800 / clock_div);
      x     = (int32_t)floor((h_start - 488 + offset_cycles) / (double)clock_div);
   }

   if (l->layout_crop_overscan == 2)
   {
      if (l->layout_is_pal)
      {
         int h  = (l->layout_vrange[1] - l->layout_vrange[0]) - (287 - l->layout_last_scanline_pal)
            - l->layout_initial_scanline_pal;
         height = (h < 0 ? 0 : (uint32_t)h);
         y      = l->layout_last_scanline_pal - 287;
      }
      else
      {
         int h  = (l->layout_vrange[1] - l->layout_vrange[0]) - (239 - l->layout_last_scanline)
            - l->layout_initial_scanline;
         height = (h < 0 ? 0 : (uint32_t)h);
         y      = l->layout_last_scanline - 239;
      }
   }
   if (l->layout_crop_overscan != 2 || height > (l->layout_is_pal ? 288u : 240u))
   {
      if (l->layout_is_pal)
      {
         int h  = l->layout_last_scanline_pal - l->layout_initial_scanline_pal + 1;
         height = (h < 0 ? 0 : (uint32_t)h);
         y      = (308 - l->layout_vrange[1]) + (l->layout_last_scanline_pal - 287);
      }
      else
      {
         int h  = l->layout_last_scanline - l->layout_initial_scanline + 1;
         height = (h < 0 ? 0 : (uint32_t)h);
         y      = (256 - l->layout_vrange[1]) + (l->layout_last_scanline - 239);
      }
   }
   /* Startup-logo shift, keyed on the programmed window rather than the
    * cropped height (see the Vulkan renderer). y is from the bottom, so
    * the bottom edge moves down by the same six lines the height loses and
    * the top line stays where software and Vulkan put it. */
   if (l->layout_crop_overscan == 2 && l->layout_is_480i &&
       l->layout_vrange[1] - l->layout_vrange[0] == 239)
   {
      height = 236;
      y     -= 3;
   }
   height *= (l->layout_is_480i ? 2 : 1);
   y      *= (l->layout_is_480i ? 2 : 1);

   r.rect_x      = x;
   r.rect_y      = y;
   r.rect_width  = width;
   r.rect_height = height;
   return r;
}

/* The display's own size in native pixels: what of VRAM is shown. */
static INLINE void rhi_display_resolution(const struct rhi_display_layout *l,
      uint16_t *width, uint16_t *height)
{
   /* First we get the horizontal range in number of pixel clock period,
    * then we apply the divider, then the rounding formula straight outta
    * No$ */
   uint16_t fb_width  = (uint16_t)(l->layout_hrange[1] - l->layout_hrange[0]);
   uint16_t fb_height = (uint16_t)(l->layout_vrange[1] - l->layout_vrange[0]);
   fb_width   = (uint16_t)(fb_width / rhi_display_clock_div(l->layout_width_mode));
   fb_width   = (uint16_t)((fb_width + 2) & ~3);
   fb_height  = (uint16_t)(fb_height * (l->layout_is_480i ? 2 : 1));
   *width     = fb_width;
   *height    = fb_height;
}

#endif
