/* Burning Road, every version. Built for the R3000 by generate.py, which
 * passes the version's addresses (BR_*), and kept in patch memory. */
#include <stdint.h>

#define OT_LAST (0x1770 - 1)
#define OT_FIRST (BR_OT_FIRST & DMA_ADDRESS)
#define OT_SECOND (OT_FIRST + 4u * (OT_LAST + 1))
#define PRIM_FIRST (BR_PRIM_FIRST & DMA_ADDRESS)
#define PRIM_END OT_FIRST
#define DMA_ADDRESS 0x00ffffffu
#define WIDE_STATE ((volatile uint32_t *)0x80820000u)
#define DRAW_WIDE WIDE_STATE[0]
#define PAUSE_WIDE WIDE_STATE[3]
/* The setting: the horizontal scale, 4:3 over the aspect (Q16) */
#define WIDE_SCALE WIDE_STATE[4]
#define QUALIFY_FIRST WIDE_STATE[5]
#define QUALIFY_END WIDE_STATE[6]
#define PRIM_CURSOR (*(volatile uint32_t *)BR_PRIM_CURSOR)
#define GAME_DRAW_OT ((void (*)(uint32_t *))BR_DRAW_OT)
#define GAME_DRAW_PRIM ((void (*)(const uint32_t *))BR_DRAW_PRIM)

/* Compress the screen-space geometry about the widget's own anchor.
 * Integer rounding is shared by both ends, including adjoining pieces. */
static int scale_x(int x, int anchor)
{
   return anchor + (int)(((int64_t)(x - anchor) * (int32_t)WIDE_SCALE
         + 0x8000) >> 16);
}

static uint32_t scale_xy(uint32_t xy, int anchor)
{
   return (xy & 0xffff0000u) | (uint16_t)scale_x((int16_t)xy, anchor);
}

static int sprite_to_quad(uint32_t *out, const uint32_t *in,
      unsigned page, int anchor)
{
   const uint32_t xy = in[2];
   const uint32_t uv = in[3];
   const unsigned w = in[4] & 0xffffu;
   const unsigned h = in[4] >> 16;
   const int x = (int16_t)xy;
   const uint32_t y = xy >> 16;
   const unsigned u = uv & 255;
   const unsigned v = (uv >> 8) & 255;
   unsigned right = u + w;
   unsigned bottom = v + h;
   uint32_t left_x, right_x, top_y, bottom_y;

   /* A rectangle can wrap its texture coordinates. A polygon cannot
    * express a wrapped region, so only translate single-page sprites. */
   if (!w || !h || right > 256 || bottom > 256)
      return 0;
   if (right == 256)
      right = 255;
   if (bottom == 256)
      bottom = 255;
   left_x = (uint16_t)scale_x(x, anchor);
   right_x = (uint16_t)scale_x(x + (int)w, anchor);
   top_y = y << 16;
   bottom_y = (y + h) << 16;
   out[0] = 0x09000000u | (in[0] & DMA_ADDRESS);
   out[1] = (in[1] & 0x03ffffffu) | 0x2c000000u;
   out[2] = top_y | left_x;
   out[3] = uv;
   out[4] = top_y | right_x;
   out[5] = (page << 16) | (v << 8) | right;
   out[6] = bottom_y | left_x;
   out[7] = (bottom << 8) | u;
   out[8] = bottom_y | right_x;
   out[9] = (bottom << 8) | right;
   return 1;
}

static void resize_overlay(uint32_t *head, int menu)
{
   const uint32_t base = (uintptr_t)head & DMA_ADDRESS;
   const uint32_t last = base + (menu ? 12 : 0);
   uint32_t next = last;
   const uint32_t qualify_first = QUALIFY_FIRST;
   const uint32_t qualify_end = QUALIFY_END;
   unsigned page = 0;
   unsigned has_page = 0;
   unsigned count;

   /* Race HUD uses bucket zero. Menus also use buckets 1 to 3 for
    * foreground sprites and panels. Their background and preview
    * geometry are submitted separately, in the higher buckets. */
   for (count = 0; count < (menu ? 1024u : 257u) && (next & 3) == 0; count++)
   {
      uint32_t *p = (uint32_t *)(uintptr_t)(0x80000000u | next);
      unsigned command;
      unsigned words;

      if (next >= base && next <= last)
      {
         next = p[0] & DMA_ADDRESS;
         continue;
      }
      if (next < PRIM_FIRST || next > PRIM_END - 40)
         break;
      command = p[1] >> 24;
      words = p[0] >> 24;
      next = p[0] & DMA_ADDRESS;

      if (command == 0xe1 && (words == 2 || (words == 6 && p[3] >> 24 == 0x65)))
      {
         page = p[1] & 0x1ffu;
         has_page = 1;
      }
      else if ((command & 0xfc) == 0x64 && words == 4 && has_page)
      {
         const uint32_t address = (uintptr_t)p & DMA_ADDRESS;
         const int x = (int16_t)p[2];
         const unsigned width = p[4] & 0xffffu;
         const int scrolling = address >= qualify_first && address < qualify_end;
         const int anchor = menu ? 160 : scrolling ? 0
            : width >= 144 ? 160 : x < 96 ? 0 : x >= 200 ? 320 : 160;
         if (width < 300)
            sprite_to_quad(p, p, page, anchor);
      }
      else if (menu && (command & 0xfc) == 0x60 && words == 3
            && (p[3] & 0xffffu) < 300)
      {
         const int x = (int16_t)p[2];
         const int left = scale_x(x, 160);
         const int right = scale_x(x + (int)(p[3] & 0xffffu), 160);
         p[2] = (p[2] & 0xffff0000u) | (uint16_t)left;
         p[3] = (p[3] & 0xffff0000u) | (uint16_t)(right - left);
      }
      else if (!menu && command == 0x28 && words == 5)
      {
         /* Traffic markers are drawn over the panel at the right. */
         p[2] = scale_xy(p[2], 320);
         p[3] = scale_xy(p[3], 320);
         p[4] = scale_xy(p[4], 320);
         p[5] = scale_xy(p[5], 320);
      }
      else if (!menu && command == 0x38 && words == 8)
      {
         /* The tachometer needle uses Gouraud shading. */
         p[2] = scale_xy(p[2], 320);
         p[4] = scale_xy(p[4], 320);
         p[6] = scale_xy(p[6], 320);
         p[8] = scale_xy(p[8], 320);
      }
   }
}

void car_preview_draw(void *model)
{
   const uint32_t previous = DRAW_WIDE;
   /* The car and turntable use the same GTE projection as racing. */
   DRAW_WIDE = 1;
   ((void (*)(void *))BR_CAR_PREVIEW)(model);
   DRAW_WIDE = previous;
}

void race_begin(void)
{
   ((void (*)(void))BR_RACE_BEGIN)();
   QUALIFY_FIRST = QUALIFY_END = 0;
   DRAW_WIDE = 1;
}

void qualify_text(void)
{
   /* Keep the scrolling championship message and its time together as
    * the individual glyphs cross the anchors for the fixed HUD widgets. */
   QUALIFY_FIRST = PRIM_CURSOR & DMA_ADDRESS;
   ((void (*)(void))BR_QUALIFY_TEXT)();
   QUALIFY_END = PRIM_CURSOR & DMA_ADDRESS;
}

void race_leader_piece(int x, int y, unsigned depth, unsigned sprite)
{
   const uint32_t start = PRIM_CURSOR;
   uint32_t *packet = (uint32_t *)(uintptr_t)start;
   uint32_t *mode = packet + 10;
   uint32_t command, xy, uv, size;
   unsigned width;
   int left, right, margin;

   ((void (*)(int, int, unsigned, unsigned))BR_LEADER_PIECE)(x, y, depth, sprite);
   if (!DRAW_WIDE || PRIM_CURSOR != start + 80
         || (start & DMA_ADDRESS) < PRIM_FIRST
         || (start & DMA_ADDRESS) > PRIM_END - 80
         || packet[0] >> 24 != 4 || mode[0] >> 24 != 2
         || (mode[0] & DMA_ADDRESS) != (start & DMA_ADDRESS)
         || mode[1] >> 24 != 0xe1 || mode[2] != 0)
      return;

   command = packet[1];
   xy = packet[2];
   uv = packet[3];
   size = packet[4];
   width = size & 0xffffu;
   left = (int16_t)xy;
   right = left + (int)width;
   margin = sprite == 0x96 ? scale_x(left, 160) - left
      : right - scale_x(right, 160);
   if (margin <= 0 || (unsigned)margin > width
         || !sprite_to_quad(packet, packet, mode[1] & 0x1ffu, 160))
      return;

   /* The two sprites contain both lettering and the full-width strip.
    * Fill the outside edges with their unlettered texture margins. The
    * draw-mode record has room for the extra rectangle before the quad. */
   if (sprite == 0x97)
   {
      left = right - margin;
      uv += width - (unsigned)margin;
   }
   mode[3] = command;
   mode[4] = (xy & 0xffff0000u) | (uint16_t)left;
   mode[5] = uv;
   mode[6] = (size & 0xffff0000u) | (uint16_t)margin;
   mode[0] = 0x06000000u | (mode[0] & DMA_ADDRESS);
}

void race_submit(uint32_t *ot)
{
   uint32_t *head = ot - OT_LAST;
   const uint32_t address = (uintptr_t)head & DMA_ADDRESS;

   if (DRAW_WIDE && (address == OT_FIRST || address == OT_SECOND))
      resize_overlay(head, 0);
   DRAW_WIDE = 0;
   GAME_DRAW_OT(ot);
}

void menu_submit(uint32_t *ot)
{
   uint32_t *head = ot - OT_LAST;
   const uint32_t address = (uintptr_t)head & DMA_ADDRESS;
   if (address == OT_FIRST || address == OT_SECOND)
      resize_overlay(head, 1);
   GAME_DRAW_OT(ot);
}

void race_exit(void)
{
   ((void (*)(void))BR_RACE_EXIT)();
   DRAW_WIDE = 0;
}

void race_pause(unsigned player, unsigned controller)
{
   /* The pause dialog draws directly into the visible race buffer. */
   PAUSE_WIDE = 1;
   ((void (*)(unsigned, unsigned))BR_RACE_PAUSE)(player, controller);
   PAUSE_WIDE = 0;
}

void pause_panel(uint32_t *packet)
{
   if (PAUSE_WIDE)
   {
      packet[2] = scale_xy(packet[2], 160);
      packet[3] = scale_xy(packet[3], 160);
      packet[4] = scale_xy(packet[4], 160);
      packet[5] = scale_xy(packet[5], 160);
   }
   GAME_DRAW_PRIM(packet);
}

void pause_text(const uint32_t *packet)
{
   uint32_t quad[10];
   /* The text routine submits a separate draw-mode packet immediately
    * before the sprite. Its E1 word is three words before this tag. */
   if (PAUSE_WIDE && (packet[-3] >> 24) == 0xe1
         && sprite_to_quad(quad, packet, packet[-3] & 0x1ffu, 160))
      GAME_DRAW_PRIM(quad);
   else
      GAME_DRAW_PRIM(packet);
}
