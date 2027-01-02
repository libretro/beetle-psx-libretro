#include "game.h"

typedef unsigned int u32;
typedef short s16;
#define WORD(a) (*(volatile u32 *)(a))
#define MASK 0xffffffu

extern u32 ripto_hud, ripto_hud_end, ripto_world_end, ripto_dialog_end;

static int scaled(int x, int scale, int anchor)
{
   return anchor + (((x - anchor) * scale) >> 16);
}

/* A sprite has no independent screen and texture widths. Replace it
 * with a textured quad at the same place in the completed list. Keep
 * the original tag as a link so neither its predecessor nor the head
 * has to change. Use the active draw mode for the texture page. */
static void sprite(u32 *p, u32 *out, u32 page, int scale, int anchor)
{
   int x = (s16)p[2], width = p[4] & 0xffff;
   int left = scaled(x, scale, anchor);
   int right = scaled(x + width, scale, anchor);
   u32 u = p[3] & 255, v = (p[3] >> 8) & 255;
   u32 r = u + width, b = v + (p[4] >> 16);
   u32 y = p[2] & 0xffff0000u, bottom = y + (p[4] & 0xffff0000u);
   if (r > 255)
      r = 255;
   if (b > 255)
      b = 255;
   out[0] = 0x09000000 | (*p & MASK);
   out[1] = 0x2c000000 | (p[1] & 0x03ffffff);
   out[2] = y | (left & 0xffff);
   out[3] = p[3];
   out[4] = y | (right & 0xffff);
   out[5] = ((page & 0x1ff) << 16) | (v << 8) | r;
   out[6] = bottom | (left & 0xffff);
   out[7] = (b << 8) | u;
   out[8] = bottom | (right & 0xffff);
   out[9] = (b << 8) | r;
   *p = (u32)out & MASK;
}

extern u32 spyro_ws_param;
extern void pause_tiles(int step);
extern void pause_mask(int left, int right, int top, int bottom);

/* The game shrinks its captured world to half size in sixteen
 * steps, then copies the last frame to a texture for the Guidebook.
 * Keep the same scale on both axes. Slide the centre of the image
 * with the page and crop the sides as the inset closes. The reverse
 * animation reuses the same steps in descending order. */
void ripto_pause(int step)
{
   u32 *tile;
   int width, left, shift, i;

   pause_tiles(step);
   tile = (u32 *)WORD(SPYRO_CURSOR) - 16 * 10;
   width = (s16)tile[3 * 10 + 4];
   left = scaled(width, spyro_ws_param, 512) - width;
   shift = left >> 1;
   for (i = 0; i < 16; i++, tile += 10)
   {
      tile[2] += shift;
      tile[4] += shift;
      tile[6] += shift;
      tile[8] += shift;
   }
   pause_mask(0, left, 12, 228);
   pause_mask(width, 512, 12, 228);
}

static void overlay(u32 start, u32 end, u32 limit, int scale, int hud)
{
   static const unsigned char words[] = {4,7,5,9,6,9,8,12,3,0,0,0,4,0,0,0};
   u32 page = 0, pos = start;
   u32 cursor = WORD(SPYRO_CURSOR);
   if (start < limit - 0x60000 || end > cursor || ((start | end) & 3))
      return;
   while (pos < end)
   {
      u32 *p = (u32 *)pos;
      u32 n = *p >> 24, op, stride, i;
      int anchor = 256;
      s16 *xy = (s16 *)(p + 2);
      pos += (n + 1) * 4;
      if (pos > end || !n)
         continue;
      op = p[1] >> 24;
      if (op == 0xe1)
         page = p[1];
      if (n < 3)
         continue;
      if (hud && xy[1] < 56)
         anchor = xy[0] < 160 ? 0 : xy[0] >= 352 ? 512 : 256;
      if ((op & 0xfc) == 0x64 && n == 4 && page && cursor + 40 <= limit - 0x3000)
      {
         /* The captured inset is already aligned with the page. */
         if (!hud && WORD(SPYRO_MODE) == 4 && (page & 0x1ff) == 0x108 &&
             p[4] == (108u << 16 | 256u))
            continue;
         sprite(p, (u32 *)cursor, page, scale, anchor);
         cursor += 40;
      }
      if (op < 0x20 || op >= 0x60 || n != words[(op - 0x20) >> 2])
         continue;
      stride = 2 + ((op & 4) >> 1) + ((op & 16) >> 3);
      if (xy[stride] - xy[0] >= 512 || xy[0] - xy[stride] >= 512)
         continue;
      for (i = 0; i < 2 * (n - 1); i += stride)
         xy[i] = scaled(xy[i], scale, anchor);
   }
   WORD(SPYRO_CURSOR) = cursor;
}

u32 ripto_overlay(u32 head, int scale)
{
   u32 limit = WORD(SPYRO_LIMIT), end = WORD(SPYRO_CURSOR);
   u32 mode = WORD(SPYRO_MODE);
   if ((limit != 0x80880000 && limit != 0x808f0000) || end > limit - 0x3000)
      return head;
   /* The first pause list still contains the world being captured. */
   if (mode == 4 && !ripto_world_end)
      overlay(limit - 0x60000, end, limit, scale, 0);
   else
   {
      if (ripto_hud)
         overlay(ripto_hud, ripto_hud_end, limit, scale, 1);
      if (ripto_dialog_end)
         overlay(limit - 0x60000, ripto_dialog_end, limit, scale, 0);
      if (ripto_world_end)
         overlay(ripto_world_end, end, limit, scale, 0);
   }
   return head;
}
