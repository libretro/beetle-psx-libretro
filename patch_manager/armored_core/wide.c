/* SCUS-94182 / SCUS-A4182 widescreen guest code. These calls receive
 * complete ordering tables before the game's GPU starts reading them. */
#include "addresses.h"

typedef unsigned int u32;
typedef short s16;

#define RAM_MASK 0x1fffffu
#define RAM_SIZE 0x200000u
#define OT_BYTES 0x8000u
#define WORD(address) (*(volatile u32 *)(address))

/* The game presents the other buffer before drawing the next picture. */
#define DRAW_WIDE WORD(AC_WIDE_STATE)
#define SCALE     WORD(AC_WIDE_STATE + 4)
#define PENDING   WORD(AC_WIDE_STATE + 8)
#define BUFFER0   WORD(AC_WIDE_STATE + 12)
#define BUFFER1   WORD(AC_WIDE_STATE + 16)
#define PRESENT   WORD(AC_WIDE_PRESENT)

enum draw_area
{
   FULL_FRAME,
   SPLIT_PANEL,
   SPLIT_VIEW
};

void record_display_origin(u32 command, u32 caller)
{
   if ((caller != 0x8005723cu && caller != 0x80056c38u
         && caller != 0x800562a8u)
         || (command != 0x05000000u && command != 0x0503c000u))
      BUFFER0 = BUFFER1 = PRESENT = 0;
   else if (command == 0x05000000u)
   {
      PRESENT = BUFFER0;
      BUFFER1 = PENDING;
   }
   else
   {
      PRESENT = BUFFER1;
      BUFFER0 = PENDING;
   }
   PENDING = 0;
}

/* Round around the same edge for all members of a gauge. */
static int narrow_x(int x, int anchor)
{
   int d = x - anchor;
   unsigned m = (unsigned)(d < 0 ? -d : d) * SCALE + 0x8000u;
   int offset = (int)(m >> 16);
   return anchor + (d < 0 ? -offset : offset);
}

static u32 set_x(u32 point, int x)
{
   return (point & 0xffff0000u) | (unsigned short)x;
}

static int hud_anchor(enum draw_area area, unsigned depth,
      int left, int right, int y)
{
   if (area == SPLIT_VIEW)
   {
      /* Each view has its own draw origin and energy gauge. */
      if (depth == 15 || (depth == 16 && right <= 32 && y < 20))
         return 0;
      return 79;
   }
   if (area == SPLIT_PANEL)
   {
      /* Both players armor, radar and ammo are in the shared draw area.
       * The timer is centered on the seam between the two viewports. */
      if (depth == 4 && y >= 216)
         return left < 160 ? 0 : 160;
      if (depth == 3)
      {
         if (y < 40)
            return left >= 224 ? 320 : 0;
         if (right <= 76)
            return 0;
         if (right <= 160 || (left >= 160 && right <= 220))
            return 160;
         return 320;
      }
      return 160;
   }

   /* Solo and link use the same radar, instrument and lock-box layout. */
   if (depth == 3 || depth == 15)
      return 320;
   if (depth == 10)
   {
      if (right < 96)
         return 0;
      if (left >= 224)
         return 320;
   }
   return 160;
}

static void scale_packet(u32 *p, unsigned count, unsigned depth,
      enum draw_area area)
{
   unsigned command = p[0] >> 24;
   unsigned first = 1;
   unsigned step = 1;
   unsigned vertices, i;
   int anchor, left, right, x, y;

   /* The four corners of the lock window already passed through RTPS. */
   if (depth == 16 && command == 0x48u)
      return;

   /* A fade or the shared split-screen panel backdrop covers the output. */
   if (depth == 1 && count == 5 && (command & 0xfdu) == 0x28u
         && p[1] == 0 && p[2] == 320
         && p[3] == (240u << 16) && p[4] == ((240u << 16) | 320u))
      return;
   if ((command & 0xe0u) == 0x20u)
   {
      step = 1 + ((command >> 2) & 1) + ((command >> 4) & 1);
      vertices = 3 + ((command >> 3) & 1);
   }
   else if ((command & 0xe0u) == 0x40u)
   {
      unsigned shaded = (command >> 4) & 1;
      step += shaded;
      vertices = (command & 8) ? (count - 2 + shaded) / step : 2;
   }
   else
      return;

   if (vertices < 2 || count <= first + (vertices - 1) * step)
      return;

   left = right = (s16)p[first];
   y = (s16)(p[first] >> 16);
   for (i = 1; i < vertices; ++i)
   {
      x = (s16)p[first + i * step];
      if (x < left)
         left = x;
      if (x > right)
         right = x;
   }

   anchor = hud_anchor(area, depth, left, right, y);
   for (i = 0; i < vertices; ++i)
   {
      unsigned n = first + i * step;
      p[n] = set_x(p[n], narrow_x((s16)p[n], anchor));
   }
}

/* The pause legend is submitted directly, outside the ordering table. */
void draw_pause(u32 *packet)
{
   void (*draw_prim)(u32 *) = (void (*)(u32 *))0x8002c588u;
   if (PRESENT)
      scale_packet(packet + 1, packet[0] >> 24, 0, FULL_FRAME);
   draw_prim(packet);
}

/* Keep both ends of each split-screen frame panel at their original
 * proportions and fill the extra width with a strip of its flat texture.
 * Two new DMA packets per panel live in the two guest framebuffer banks. */
static void widen_panel(u32 *tag, u32 *strip)
{
   u32 *right = strip + 10;
   int left_x = (s16)tag[2];
   int right_x = (s16)tag[4];
   int edge = left_x < 160 ? 0 : 160;
   int seam_offset = edge && (s16)(tag[2] >> 16) == 5 ? 96 : 64;
   int seam = left_x + seam_offset;
   int gap = 160 - narrow_x(160, 0);
   int middle = narrow_x(seam, edge);
   u32 strip_left = (u32)strip & 0xffffffu;
   unsigned row, word;

   for (word = 0; word < 10; ++word)
      strip[word] = right[word] = tag[word];
   tag[0] = 0x09000000u | strip_left;
   strip[0] = 0x09000000u | (strip_left + 40);
   for (row = 0; row < 2; ++row)
   {
      unsigned xy = 2 + row * 4;
      unsigned u = ((tag[xy + 1] & 0xffu) + seam_offset) & 0xffu;
      tag[xy] = set_x(tag[xy], narrow_x(left_x, edge));
      tag[xy + 2] = set_x(tag[xy + 2], middle);
      tag[xy + 3] = (tag[xy + 3] & ~0xffu) | u;
      strip[xy] = set_x(strip[xy], middle);
      strip[xy + 1] = (strip[xy + 1] & ~0xffu) | u;
      strip[xy + 2] = set_x(strip[xy + 2], middle + gap);
      strip[xy + 3] = (strip[xy + 3] & ~0xffu) | u;
      right[xy] = set_x(right[xy], middle + gap);
      right[xy + 1] = (right[xy + 1] & ~0xffu) | u;
      right[xy + 2] = set_x(right[xy + 2], narrow_x(right_x, edge) + gap);
   }
}

/* The GTE already projected the scene. Start at the HUD buckets and
 * stop at the next view's table. Only the shared panels follow the
 * second view. Each buffer owns the extra strips until its next draw. */
static void hud(u32 base, enum draw_area area)
{
   unsigned remaining = 1024, depth = 16, panel_count = 0;
   u32 address = base + 4 * depth;
   if (base > RAM_SIZE - OT_BYTES || (base & 3))
      return;
   while (address < RAM_SIZE && !(address & 3) && remaining--)
   {
      u32 *tag = (u32 *)(0x80000000u | address);
      u32 header = *tag;
      unsigned count = header >> 24;
      if (address - base < OT_BYTES)
      {
         depth = (address - base) >> 2;
         if (!depth || depth > 16)
            return;
      }
      else if (count && address + count * 4 < RAM_SIZE)
      {
         if (area == SPLIT_VIEW && count >= 3 && (tag[1] >> 24) == 0xe3u
               && (tag[3] >> 24) == 0xe5u && !(tag[3] & 0x7ffu))
            area = SPLIT_PANEL;
         else if (area == SPLIT_PANEL && depth == 4 && count == 9
               && tag[1] == 0x2c808080u && panel_count < 4)
         {
            unsigned bank = WORD(0x801adcc4u) == 0x801adb88u;
            u32 *panels = (u32 *)(0x80840000u + 320 * bank);
            widen_panel(tag, panels + 20 * panel_count++);
         }
         else
            scale_packet(tag + 1, count, depth, area);
      }
      address = header & 0xffffffu;
   }
}

static u32 finish_view(void)
{
   PENDING = DRAW_WIDE;
   DRAW_WIDE = 0;
   return PENDING;
}

void submit_scenario(void)
{
   if (finish_view())
      hud(WORD(0x801a5f28u) & RAM_MASK, FULL_FRAME);
   ((void (*)(void))0x800571f0u)();
}

void submit_link(void)
{
   if (finish_view())
      hud(WORD(0x8019d960u) & RAM_MASK, FULL_FRAME);
   ((void (*)(void))0x80056becu)();
}

void submit_split(void)
{
   const u32 *tables = (const u32 *)WORD(0x801adcc4u);
   if (finish_view())
   {
      hud(tables[0] & RAM_MASK, SPLIT_VIEW);
      hud(tables[1] & RAM_MASK, SPLIT_VIEW);
   }
   ((void (*)(void))0x8005625cu)();
}
