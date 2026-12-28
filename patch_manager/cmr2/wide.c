#include "stage.h"

/* Use the same sprite conversion and primitive scaling as the other
 * racers. The stage HUD is already in the first bucket when the view
 * begins. Its two packet buffers belong to the two ordering tables. */
#define RRA_WS_FRAME DISPLAY
#define RRA_WS_FRAME_INDEX(frame) BUFFER
#define RRA_WS_WIDTH 512
#define RRA_WS_HEIGHT HEIGHT
#define RRA_WS_LISTS {0, 0, 1, 1, {0}}
#define RRA_CLEAROTAG 0x8001007c
#include "../rr/rr_ws.c"

#define SCALE WORD(0x8081c004)
#define WIDE WORD(0x8081c000)
#define SLOPE WORD(DISPLAY_ADDR + 0x328)
#define HUD_BYTES 0x4000u

/* The lit bar, its glow and the unlit scale are pieces of one
 * 160 by 70 dial. Scaling each piece to a rounded width makes the
 * tick marks move as the split moves. Give all pieces the same
 * projection and clip each to the part the game actually drew. */
static u32 tachometer(u32 *out, u32 index)
{
   u32 start = out[3] & 255, end = out[5] & 255;
   u32 left = (u16)out[2], right = (u16)out[4];
   u32 top = index ? 0 : 256;
   u32 x0, x1, i;
   if ((out[1] >> 26) != 11 || ((out[5] >> 16) & 0x1dfu) != 9u)
      return 10;
   if ((out[3] & 0xff00) || (out[7] & 0xff00) != (70u << 8) ||
         (out[6] >> 16) != (out[2] >> 16) + 70 || end > 160 ||
         start >= end || left >= right ||
         left != (u32)rr_ws_scale_x(333 + start, 512) ||
         right != (u32)rr_ws_scale_x(333 + end, 512))
      return 10;

   x0 = rr_ws_scale_x(333, 512);
   /* An odd texture span avoids sampling exactly on texel edges in
    * alternating framebuffers. Clip the extra column off the end. */
   x1 = rr_ws_scale_x(493, 512) + 1;
   for (i = 9; i; i--)
      out[i + 2] = out[i];
   out[0] = 13u << 24;
   out[1] = 0xe3000000u | (top << 10) | left;
   out[2] = 0xe4000000u | ((top + HEIGHT - 1) << 10) | (right - 1);
   for (i = 4; i <= 8; i += 4)
   {
      out[i] = (out[i] & 0xffff0000u) | x0;
      out[i + 1] &= ~255u;
      out[i + 2] = (out[i + 2] & 0xffff0000u) | x1;
      out[i + 3] = (out[i + 3] & ~255u) | 161;
   }
   out[12] = 0xe3000000u | (top << 10);
   out[13] = 0xe4000000u | ((top + HEIGHT - 1) << 10) | 511;
   return 14;
}

/* Some nodes have a draw mode and a nop before the sprite. Pass the
 * sprite to the common copier with that page. Replace the first link
 * only once the complete list is in the new buffer. */
static void hud(u32 index)
{
   u32 *place = (u32 *)TABLE(index);
   u32 *start = (u32 *)(0x80850000 + HUD_BYTES * index);
   u32 *out = start, *last = 0, next = *place & RR_WS_ADDRESS;
   s32 page = -1;
   s32 left_end = 0;
   u32 top = 0, bottom = 0;
   u32 count, panel = 0;
   for (count = 0; count < 1024; count++)
   {
      const u32 *node, *w;
      u32 words, n, room, cmd, full;
      s32 anchor = 256;
      if (next == RR_WS_END)
      {
         if (last)
         {
            *last |= RR_WS_END;
            *place = (*place & 0xff000000u) | ((u32)start & RR_WS_ADDRESS);
         }
         return;
      }
      if (next >= 0x200000 || (next & 3))
         return;
      node = (const u32 *)(0x80000000u | next);
      next = *node & RR_WS_ADDRESS;
      words = *node >> 24;
      if (!words)
         continue;
      if (words == 6 && node[1] >> 24 == 0xe1 && !node[2] &&
            (node[3] >> 26) == 0x19)
      {
         page = node[1] & 0x1ff;
         node += 2;
         words -= 2;
      }
      w = node + 1;
      cmd = w[0] >> 24;
      /* The pause screen begins with a full-screen tint. Keep
       * the backdrop full width and the menu together in the middle. */
      full = words == 5 && (cmd & 0xfc) == 0x28 && !w[1] &&
            w[2] == 512 && w[3] == (HEIGHT << 16) &&
            w[4] == ((HEIGHT << 16) | 512);
      panel |= full;
      if (!panel && words > 1 && cmd >= 0x20 && cmd < 0x80)
      {
         s32 x = (s16)w[1];
         u32 y = w[1] >> 16;
         /* Each leaderboard row and the split time put their solid
          * rectangle first. Keep its letters and digits with it, even
          * when the time extends into the middle of the screen. */
         if (words == 5 && (cmd & 0xfc) == 0x28 && x < 96)
         {
            left_end = (s16)w[2];
            top = y;
            bottom = w[3] >> 16;
         }
         if (x >= 320)
            anchor = 512;
         else if (x < 96 || (x < left_end && y >= top && y < bottom))
            anchor = 0;
      }
      room = HUD_BYTES / 4 - (out - start);
      n = rr_ws_copy(out, room, node, words, &page, full, anchor);
      if (!n)
         return;
      /* Split dividers are one-pixel white quads. Their two X
       * coordinates can round to the same pixel at a wide aspect. */
      if (anchor == 512 && words == 5 && w[0] == 0x28ffffffu &&
            w[2] == w[1] + 1 && w[3] == w[1] + (11u << 16) &&
            w[4] == w[3] + 1)
      {
         out[3] = out[2] + 1;
         out[5] = out[4] + 1;
      }
      if (anchor == 512 && n == 10 && room >= 14)
         n = tachometer(out, index);
      if (last)
         *last |= (u32)out & RR_WS_ADDRESS;
      last = out;
      out += n;
   }
}

u32 wrap_wide(u32 root, u32 camera, u32 view, u32 player)
{
   u32 result, slope = SLOPE, scale = SCALE;
   unsigned scene = scene_address();
   if (player || !SINGLE_VIEW(scene) || BUFFER > 1 || !scale)
      return original(root, camera, view, player);

   rr_ws.scale = scale;
   hud(BUFFER);
   SLOPE = (slope << 16) / scale;
   WIDE = 1;
   result = original(root, camera, view, player);
   WIDE = 0;
   SLOPE = slope;
   return result;
}
