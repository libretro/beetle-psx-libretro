#include "stage.h"

#define RRA_WS_FRAME DISPLAY
#define RRA_WS_FRAME_INDEX(frame) BUFFER
#define RRA_WS_WIDTH 512
#define RRA_WS_HEIGHT HEIGHT
#define RRA_WS_LISTS {0, 0, 1, 1, {0}}
#define RRA_CLEAROTAG 0x800b6408
#include "../rr/rr_ws.c"

#define WIDE  WORD(CMR1_WIDE_STATE)
#define SCALE WORD(CMR1_WIDE_STATE + 4)
#define DRAWN WORD(CMR1_WIDE_STATE + CMR1_DRAWN)
#define GAME_WIDE (*(volatile unsigned char *)0x800c67b7)
#define FLIP_X    (*(volatile unsigned char *)0x800c67b5)
#define SLOPE WORD(0x800c67bc)
#define HUD_BYTES 0x4000u

/* At the view call the first bucket contains the HUD. Leave the
 * game's sprites alone and give each table its own converted copy.
 * The stage clock and split panel are on the left, the rev counter
 * and progress bar on the right. Messages and pause stay centred. */
static void hud(u32 index)
{
   u32 *place = (u32 *)TABLE(index);
   u32 *start = (u32 *)(0x80850000 + HUD_BYTES * index);
   u32 *out = start, *last = 0, next = *place & RR_WS_ADDRESS;
   u32 *rail = 0, *before = 0;
   u32 *fills[16], fill_count = 0;
   u32 bottom = 141;
   u32 left = rr_ws_scale_x(480, 512), right = rr_ws_scale_x(492, 512);
   s32 page = -1;
   u32 count;
   for (count = 0; count < 1024; count++)
   {
      const u32 *node;
      u32 words, n, room, cmd;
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
      if ((u32)node > 0x801ffffcu - 4 * words)
         return;
      cmd = node[1] >> 24;
      if (words > 1 && cmd >= 0x20 && cmd < 0x80)
      {
         s32 x = (s16)node[2];
         /* A long pause heading crosses both edge columns. Centre
          * its yellow font and the black panel behind the menu. */
         if ((words == 4 && node[1] == 0x64007f7f && page == 0x6a &&
               (node[3] >> 16) == 0x33ac && (node[2] >> 16) == 83) ||
               (words == 5 && node[1] == 0x2a000000 &&
                (node[2] >> 16) == 71 && (u16)node[3] >= 256))
            anchor = 256;
         else if (x < 144)
            anchor = 0;
         else if (x >= 360)
            anchor = 512;
      }
      room = HUD_BYTES / 4 - (out - start);
      /* The opening fade covers the full stage, including the margins. */
      n = rr_ws_copy(out, room, node, words, &page,
            words == 5 && (cmd & 0xfc) == 0x28 && !node[2] &&
            node[3] == 512 && node[4] == (HEIGHT << 16) &&
            node[5] == ((HEIGHT << 16) | 512), anchor);
      if (!n)
         return;
      /* Sample the matching sides of the gear frame. Keep the clear
       * columns inside the gauge so the trim lines up with the cap
       * and the highlight continues into the rev counter's curve. */
      if (words == 9 && (cmd & 0xfc) == 0x2c &&
            (node[2] == 0x001401e0 || node[2] == 0x001401ea) &&
            node[4] == node[2] + 4 && node[6] == node[2] + (121u << 16) &&
            node[8] == node[6] + 4 && node[3] == 0x32ac94e0 &&
            node[5] == 0x000c94e4 && (u16)node[7] == 0x97e0 &&
            (u16)node[9] == 0x97e4)
      {
         u32 width = rr_ws_scale_x(5, 0);
         /* Keep at least one visible column at native resolution. */
         u32 texels = width == 2 ? 4 : 5;
         u32 uv = 0x74a9;
         u32 x = left;
         u32 top = 20;
         if ((u16)node[2] == 490)
         {
            /* The cap's last column has the highlight on the outside. */
            rail = out;
            before = last;
            top = 18;
            x = right - width;
            uv = 0x74cc - texels;
         }
         out[2] = (top << 16) | x;
         out[3] = (node[3] & 0xffff0000u) | uv;
         out[4] = out[2] + width;
         out[5] = (node[5] & 0xffff0000u) | (uv + texels);
         out[6] = (node[6] & 0xffff0000u) | x;
         out[7] = uv + (3u << 8);
         out[8] = out[6] + width;
         out[9] = out[7] + texels;
      }
      /* The game draws the white ticks and red or green splits before
       * the rails. Run both under the rails so they share an edge at
       * every scale. The game supplies each split's height. */
      else if (words == 5 && (u16)node[2] == 482 && (u16)node[4] == 482 &&
            (node[2] >> 16) >= 20 && (node[4] >> 16) <= 141 &&
            node[3] == node[2] + 8 && node[5] == node[4] + 8 &&
            ((node[1] == 0x28ffffff && node[4] == node[2] + (1u << 16)) ||
             ((node[1] == 0x2a0000ff || node[1] == 0x2a00ff00) &&
              node[4] > node[2])))
      {
         out[2] = (node[2] & 0xffff0000u) | left;
         out[3] = (node[3] & 0xffff0000u) | right;
         out[4] = (node[4] & 0xffff0000u) | left;
         out[5] = (node[5] & 0xffff0000u) | right;
      }
      /* The straight rev segments end two texels inside the frame.
       * If rounding leaves a gap, repeat the last column under the
       * rail. Stretching the whole sprite shifts the stepped dividers.
       * The game draws each of the eight lit segments twice. */
      else if (words == 4 && cmd == 0x66 && n == 10 && page == 10 &&
            rail && bottom == 213 && (node[3] >> 16) == 0x342c &&
            (u16)node[2] == 458 && (u16)node[4] == 32 &&
            (node[2] >> 16) >= 162 && (node[2] >> 16) <= 201 &&
            (u16)out[4] < right - 1 && room >= 14 && fill_count < 16)
      {
         out[10] = node[1];
         out[11] = out[4];
         out[12] = node[3] + 31;
         out[13] = (node[4] & 0xffff0000u) | 1;
         fills[fill_count++] = out;
         n += 4;
      }
      else if (words == 4 && cmd == 0x64 && n == 10)
      {
         /* Follow the straight edge through the gear and rev counter
          * sprites. Leave the last straight row for the filtered turn. */
         if (node[2] == 0x008d01c8 && node[3] == 0x32ac68a8 &&
               node[4] == 0x002d0024)
            bottom = 186;
         else if (bottom == 186 && node[2] == 0x00ba017c &&
               node[3] == 0x32ac4000 && node[4] == 0x00240070)
            bottom = 213;
         else if ((u16)node[2] == 478 && node[3] == 0x342e90d0 &&
               node[4] == 0x00100010 && page == 12)
         {
            /* Centre the moving marker on the rounded edges of the
             * cap. Its height and vertical position belong to the game. */
            u32 margin = rr_ws_scale_x(2, 0);
            out[2] = (out[2] & 0xffff0000u) | (left - margin);
            out[4] = (out[4] & 0xffff0000u) | (right + margin);
            out[6] = out[2] + (16u << 16);
            out[8] = out[4] + (16u << 16);

            /* Draw the same rail over both outlines, just
             * behind the marker. Only relink the converted packets. */
            if (rail && before && rail != last && bottom > 141)
            {
               *before = (*before & ~RR_WS_ADDRESS) | (*rail & RR_WS_ADDRESS);
               *last |= (u32)rail & RR_WS_ADDRESS;
               *rail &= ~RR_WS_ADDRESS;
               rail[6] = (bottom << 16) | (u16)rail[2];
               rail[8] = (bottom << 16) | (u16)rail[4];
               last = rail;
               rail = 0;
               /* Include the extra sprite in each packet only when
                * the rail will cover its outer edge. */
               while (fill_count)
                  *fills[--fill_count] += 4u << 24;
            }
         }
      }
      if (last)
         *last |= (u32)out & RR_WS_ADDRESS;
      last = out;
      out += n;
   }
}

u32 wrap_wide(u32 camera, u32 view, u32 root, u32 player)
{
   u32 result, slope = SLOPE, scale = SCALE;
   u32 game_wide, matrix_x = 0, cached_x = 0;
   if (player || view != CMR1_STAGE_VIEW || !SINGLE_VIEW || BUFFER > 1 || !scale)
      return original(camera, view, root, player);

   rr_ws.scale = scale;
   hud(BUFFER);
   /* The initial slope can be 1.0 in Q16. Keep its integer part
    * out of the shift so it cannot wrap to zero. */
   SLOPE = ((slope / scale) << 16) + ((slope % scale) << 16) / scale;
   /* The game multiplies the display's X scale by 3/4 when it
    * builds the view. Use the unscaled entry for this draw only.
    * Leave the option and the game's master matrix alone. */
   game_wide = GAME_WIDE;
   if (game_wide)
   {
      u32 x = WORD(0x800c2f74 + 12 * HALF(DISPLAY));
      matrix_x = WORD(view);
      cached_x = WORD(view + 0x8c);
      WORD(view) = WORD(view + 0x8c) = FLIP_X ? -x : x;
   }
   WIDE = 1;
   result = original(camera, view, root, player);
   WIDE = 0;
   if (game_wide)
   {
      WORD(view) = matrix_x;
      WORD(view + 0x8c) = cached_x;
   }
   SLOPE = slope;
   DRAWN = 1;
   return result;
}
