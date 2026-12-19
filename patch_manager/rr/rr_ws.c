/* Ridge Racer and Ridge Racer Revolution: Widescreen, every version.
 *
 * The core's GTE scales the screen X of what it projects by the setting's
 * scale (4:3 over the aspect) while the word rr_ws.wide is set
 * (patch_manager_widescreen_word): the 3D is then the wider view at the
 * console's 320 pixels, which the frontend shows at the wider aspect.
 * That word is set for the pictures of a race (the race itself, the demo
 * the title screen gives way to and the replay), as the game's loop clears
 * a frame's ordering table: the mode the loop then runs says which.
 *
 * What the game draws in 2D is drawn at 4:3 and would be stretched, so
 * every list the game sends (DrawOTag's call of the GPU's driver, from
 * the game, from FPS Unlock and from the game played while it loads) is
 * looked at before it goes:
 *
 * - in a race picture, the HUD is in the places of the frame's ordering
 *   tables nearest the front (RRA_WS_LISTS: Ridge Racer's last place but
 *   one; Ridge Racer Revolution's first three, and its mirror's table's
 *   first and last, which set the mirror's drawing area and draw over
 *   it). Each such place's nodes are copied into a buffer of the patch's,
 *   narrowed about an anchor by where each sits (the left column 0, the
 *   tachometer and the right column 320, the rest 160), and the place is
 *   linked to the copy: the game's own nodes, a part of them its own data
 *   that it links in each picture, are never written. A drawing area is
 *   narrowed about the middle, unless it is the whole screen;
 * - in every other picture (the title screen, the menus, the game played
 *   while it loads, the screen a record's name goes in on, the credits)
 *   the whole list is copied, narrowed about the middle of the frame's
 *   drawing area (its drawing environment's, at the frame's start), and
 *   the copy is sent with two black tiles over the sides after it, over
 *   what the game drew past the screen's edges too: the screen at 4:3
 *   in the middle of the wider one.
 *
 * Sprites cannot be narrowed: each becomes a textured quad, of the page
 * the last draw-mode word before it set. A full screen's width in a race
 * (a fade) is left as it is, to cover the wider screen.
 *
 * One source for both games, and for Wipeout's and Burning Road's: each
 * version's header (rr_<serial>.h, rrr_<serial>.h, ../wipeout/wo_ws.h,
 * the one ../burning_road/generate.py writes) gives the addresses and
 * RRA_WS_*. Built for the R3000 and kept in patch memory; see build.sh. */

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;

#define RR_WS_ClearOTag ((u32 (*)(u32, u32))RRA_CLEAROTAG)

#ifdef RRA_GAME_MODE
#define RR_WS_GAME_MODE (*(volatile u16 *)RRA_GAME_MODE)
#endif

/* the frame being drawn: Ridge Racer's and Revolution's buffer (its
 * drawing environment first), or what a version's header gives
 * (RRA_WS_FRAME, Wipeout's ordering table); which of its two it is */
#ifndef RRA_WS_FRAME
#define RRA_WS_FRAME (*(volatile u32 *)RRA_FRAME_BUF)
#define RRA_WS_FRAME_INDEX(frame) \
   ((frame) == (RRA_FRAME0 & RR_WS_ADDRESS) ? 0u : 1u)
#define RRA_WS_FRAME_CLIP 1
#endif

#define RR_WS_ADDRESS   0x00ffffffu
#define RR_WS_END       0x00ffffffu
/* nodes walked at most in one list: Wipeout's table alone is 8,192 */
#define RR_WS_MAX_NODES 0x10000u

/* the buffers of copies: one for each of the game's two frames' HUD,
 * shared by its places, and two that the whole lists of the other
 * pictures take in turn (rr_ws.ld) */
#ifndef RR_WS_HUD_BYTES
#define RR_WS_HUD_BYTES  0x3000u
#endif
#ifndef RR_WS_LIST_BYTES
#define RR_WS_LIST_BYTES 0x9000u
#endif

/* A race's list: where DrawOTag is given it from the frame, where its
 * table starts from the frame and its places, and the places of the
 * table that hold the HUD */
#define RR_WS_MAX_PLACES 3
struct rr_ws_list_shape
{
   u32 start;
   u32 table;
   u32 size;
   u32 places;
   u32 place[RR_WS_MAX_PLACES];
};

static const struct rr_ws_list_shape rr_ws_lists[] = { RRA_WS_LISTS };
#define RR_WS_LISTS (sizeof(rr_ws_lists) / sizeof(rr_ws_lists[0]))

#ifdef RR_WS_GAME_MODE
static const u16 rr_ws_race_modes[] = { RRA_WS_RACE_MODES };
#endif
#define RR_WS_RACE_MODE_COUNT \
   (sizeof(rr_ws_race_modes) / sizeof(rr_ws_race_modes[0]))

struct rr_ws
{
   u32 wide;    /* the word the GTE reads: a race's picture */
   u32 list;    /* the whole list's buffer last taken */
   u32 spare[2]; /* Burning Road: the page DrawPrim's draw modes set, +1 */
   u32 scale;   /* the setting: 4:3 over the aspect, Q16 */
   /* Wipeout: the section whose far list is the wider view's while its
    * track is drawn, which list, and what it was */
   u32 swap_section;
   u32 swap_list;
   u32 swap_runs;
   u32 swap_count;
   /* Wipeout: half the width the scenery is kept in, in the game's
    * units before the GTE narrows them (160 at 4:3) */
   u32 half;
};

extern struct rr_ws rr_ws;
/* rr_ws_stubs.S reads half at 36 */
typedef char rr_ws_half_at_36[(__builtin_offsetof(struct rr_ws, half)
      == 36) ? 1 : -1];

#define RR_WS_PRIM_PAGE rr_ws.spare[0]

static void rr_ws_unswap(void);
extern u32 rr_ws_hud_buf[];
extern u32 rr_ws_list_buf[];

/* the race's modes: the race, its demo and its replay. A game whose
 * race has a loop of its own (Wipeout) says so by the call: every
 * picture its race loop begins is a race's */
static u32 rr_ws_race_mode(void)
{
#ifdef RR_WS_GAME_MODE
   u32 mode = RR_WS_GAME_MODE;
   u32 i;
   for (i = 0; i < RR_WS_RACE_MODE_COUNT; i++)
      if (rr_ws_race_modes[i] == mode)
         return 1;
   return 0;
#else
   return 1;
#endif
}

/* The game's loop clears the frame's ordering table: a picture begins,
 * of the mode the loop is about to run */
u32 rr_ws_clear(u32 ot, u32 n)
{
   u32 ret = RR_WS_ClearOTag(ot, n);
   rr_ws_unswap();
   rr_ws.wide = rr_ws.scale && rr_ws_race_mode();
   rr_ws.half = rr_ws.wide ? (160u << 16) / rr_ws.scale : 160u;
   return ret;
}

#ifdef RRA_WS_FACING
/* Wipeout's track from inside the ship draws the sections its section
 * lists for the quarter the view faces (0x800202A0 says which: 1 ahead,
 * 2 behind, 4 and 8 the sides), each list in three bands. The near and
 * middle bands are the same for every quarter; the far band of the
 * quarter is too narrow for a wider view, whose sides reach into the
 * quarters beside it. The section's fifth list, the view from behind the
 * ship's, is all four quarters' far bands: while the track is drawn the
 * quarter's far list is the fifth's, and is put back after. Only the
 * game's two words are written, and put back before anything else */
#define RR_WS_SECTION_FAR_ALL 92u
static void rr_ws_unswap(void)
{
   if (rr_ws.swap_section)
   {
      u32 sec = rr_ws.swap_section;
      *(u32 *)(sec + rr_ws.swap_list) = rr_ws.swap_runs;
      *(s16 *)(sec + 100u + (rr_ws.swap_list - 44u) / 2u) =
         (s16)rr_ws.swap_count;
      rr_ws.swap_section = 0;
   }
}

u32 rr_ws_facing(u32 view)
{
   u32 facing = ((u32 (*)(u32))RRA_WS_FACING)(view);
   u32 sec, list;
   rr_ws_unswap();
   if (!rr_ws.wide)
      return facing;
   /* the far list of the quarter (its count at +100 on, a half-word
    * each, as the lists from +44 are words) */
   switch (facing & 0xffu)
   {
      case 1: list = 44u; break;
      case 2: list = 56u; break;
      case 4: list = 80u; break;
      case 8: list = 68u; break;
      default: return facing;
   }
   sec = *(u32 *)(view + 4u);
   if ((sec >> 24) != 0x80u)
      return facing;
   rr_ws.swap_list = list;
   rr_ws.swap_runs = *(u32 *)(sec + list);
   rr_ws.swap_count = (u32)(u16)*(s16 *)(sec + 100u + (list - 44u) / 2u);
   rr_ws.swap_section = sec;
   *(u32 *)(sec + list) = *(u32 *)(sec + RR_WS_SECTION_FAR_ALL);
   *(s16 *)(sec + 100u + (list - 44u) / 2u) =
      *(s16 *)(sec + 100u + (RR_WS_SECTION_FAR_ALL - 44u) / 2u);
   return facing;
}
#else
static void rr_ws_unswap(void)
{
}

u32 rr_ws_facing(u32 view)
{
   (void)view;
   return 0;
}
#endif

#ifdef RRA_WS_PICTURE
/* Wipeout: a whole-screen picture (320 by 240, 16 bits) put straight
 * into VRAM with LoadImage, the venue's while a race loads: no table
 * draws it, so it would be shown stretched to the wider screen. Each row
 * is narrowed about the middle to 4:3 in place, each pixel the average
 * of the ones it covers, black at the sides, before its first load (the
 * game loads the same data again into its other buffer) */
#define RR_WS_PICTURE_W 320
#define RR_WS_PICTURE_H 240
static void rr_ws_narrow_picture(u16 *p)
{
   static const u16 recip[8] = {0, 65535u, 32768u, 21846u, 16384u,
      13108u, 10923u, 9363u};
   u16 row[RR_WS_PICTURE_W];
   u32 hw = (160u * rr_ws.scale) >> 16, x, y;
   u32 left = 160u - hw, n = hw * 2u, step;
   if (n < 2u || n > RR_WS_PICTURE_W)
      return;
   step = ((u32)RR_WS_PICTURE_W << 16) / n;
   for (y = 0; y < RR_WS_PICTURE_H; y++, p += RR_WS_PICTURE_W)
   {
      for (x = 0; x < RR_WS_PICTURE_W; x++)
         row[x] = p[x];
      for (x = 0; x < left; x++)
         p[x] = 0;
      for (x = 0; x < n; x++)
      {
         u32 a = (x * step) >> 16, b = ((x + 1u) * step) >> 16;
         u32 r = 0, g = 0, bl = 0, c, k;
         if (b > RR_WS_PICTURE_W)
            b = RR_WS_PICTURE_W;
         if (b <= a)
            b = a + 1u;
         if (b - a > 7u)
            b = a + 7u;
         c = b - a;
         for (k = a; k < b; k++)
         {
            u32 v = row[k];
            r  += v & 0x1fu;
            g  += (v >> 5) & 0x1fu;
            bl += (v >> 10) & 0x1fu;
         }
         p[left + x] = (u16)(((r * recip[c]) >> 16)
               | (((g * recip[c]) >> 16) << 5)
               | (((bl * recip[c]) >> 16) << 10)
               | (row[a] & 0x8000u));
      }
      for (x = left + n; x < RR_WS_PICTURE_W; x++)
         p[x] = 0;
   }
}

u32 rr_ws_picture(u32 rect, u32 data)
{
   const s16 *r = (const s16 *)rect;
   if (rr_ws.scale && data && r[2] == RR_WS_PICTURE_W
         && r[3] == RR_WS_PICTURE_H)
      rr_ws_narrow_picture((u16 *)data);
   return ((u32 (*)(u32, u32))RRA_WS_PICTURE)(rect, data);
}
#else
u32 rr_ws_picture(u32 rect, u32 data)
{
   (void)rect;
   (void)data;
   return 0;
}
#endif

/* The game played while it loads clears its frame's table */
u32 rr_ws_galclear(u32 ot, u32 n)
{
   u32 ret = RR_WS_ClearOTag(ot, n);
   rr_ws_unswap();
   rr_ws.wide = 0;
   return ret;
}

static s32 rr_ws_scale_x(s32 x, s32 anchor)
{
   s32 d = x - anchor;
   u32 m = (u32)(d < 0 ? -d : d) * rr_ws.scale + 0x8000u;
   s32 s = (s32)(m >> 16);
   return anchor + (d < 0 ? -s : s);
}

static u32 rr_ws_scale_xy(u32 xy, s32 anchor)
{
   return (xy & 0xffff0000u) | (u16)rr_ws_scale_x((s16)xy, anchor);
}

/* the words of a node's command that are vertices, as bits (0 for one that
 * has none), and the anchor's bounds: the leftmost x, the rightmost, the
 * top y */
struct rr_ws_shape
{
   u32 vertices;
   s32 left;
   s32 right;
   s32 top;
};

static void rr_ws_vertex(struct rr_ws_shape *s, const u32 *w, u32 i)
{
   s32 x = (s16)w[i];
   s32 y = (s16)(w[i] >> 16);
   if (!s->vertices || x < s->left)
      s->left = x;
   if (!s->vertices || x > s->right)
      s->right = x;
   if (!s->vertices || y < s->top)
      s->top = y;
   s->vertices |= 1u << i;
}

/* A polygon's or a line's vertices among its words */
static void rr_ws_shape_of(struct rr_ws_shape *s, const u32 *w, u32 words)
{
   u32 c = w[0] >> 24;
   u32 i;
   s->vertices = 0;
   s->left = s->right = s->top = 0;
   if (c >= 0x20u && c < 0x40u)
   {
      u32 n = (c & 8u) ? 4u : 3u;
      u32 k;
      i = 1;
      for (k = 0; k < n && i < words; k++)
      {
         if ((c & 0x10u) && k)
            i++;
         if (i < words)
            rr_ws_vertex(s, w, i);
         i += (c & 4u) ? 2u : 1u;
      }
   }
   else if (c >= 0x40u && c < 0x60u)
   {
      /* a line, or a polyline to its end word */
      for (i = 1; i < words && i < 32u; i++)
      {
         if ((c & 0x10u) && !(i & 1u))
            continue;
         if (i > 2u && (c & 8u) && (w[i] & 0xf000f000u) == 0x50005000u)
            break;
         rr_ws_vertex(s, w, i);
      }
   }
}

#if defined(RRA_WS_HUD_BURNING)
/* Burning Road's HUD: the lap and the times at the left, the place, the
 * traffic's panel and the tachometer at the right, the count and the
 * rest about the middle, as is a piece as wide as half the screen (a
 * strip, its lettering in the middle) */
static s32 rr_ws_hud_anchor(s32 left, s32 right, s32 top)
{
   (void)top;
   if (right - left >= 144)
      return 160;
   if (left < 96)
      return 0;
   if (left >= 200)
      return 320;
   return 160;
}
#elif defined(RRA_WS_HUD_WIPEOUT)
/* Wipeout's HUD: the lap, the lap record and the time at the left, the
 * position and the speed's bar at the right, in rows along the top
 * (above y 75) and the bottom (from 185); what is between them (the
 * count before the start, a message, the weapon) about the middle, and
 * so is what the top line has between the lap (to x 60) and the position
 * (from 230): the weapon, and the demo's line, whose letters reach to
 * either side of the middle */
static s32 rr_ws_hud_anchor(s32 left, s32 right, s32 top)
{
   if (top >= 75 && top < 185)
      return 160;
   if (top < 45 && left >= 70 && left < 225)
      return 160;
   if (left >= 175)
      return 320;
   if (right <= 140)
      return 0;
   return 160;
}
#else
/* The anchor a race's HUD piece is narrowed about, by where it sits: the
 * tachometer, the speed, the gear and the lap time at the right; the
 * course's map, the times, the ranks and the car's name at the left;
 * the rest (the time, the position, a message) about the middle */
static s32 rr_ws_hud_anchor(s32 left, s32 right, s32 top)
{
   /* the tachometer and its needle, the speed, the gear, the lap time
    * and Revolution's position */
   if (left >= 232 || (top >= 140 && (left >= 200 || right >= 250)))
      return 320;
   /* the course's map and its arrows, the time and the times below it,
    * the ranks, the line along the bottom */
   if ((top >= 200 && left < 200)
         || (right <= 136 && (top >= 48 || left < 40))
         || (left < 88 && right <= 96))
      return 0;
   return 160;
}
#endif

/* A letter of a line that comes in letter by letter, a whole line about
 * the left: Ridge Racer's along the bottom (the car's name, the music's,
 * from the right), 8 by 8, and Burning Road's championship message and
 * the time to qualify, 9 by 17, along the bottom */
#ifndef RRA_WS_HUD_LETTER
#define RRA_WS_HUD_LETTER(width, height, y) \
   ((width) == 8u && (height) == 8u && (s16)(y) >= 200)
#endif

/* The anchor a piece is narrowed about: by the HUD's rule, or, for a
 * primitive the game draws by itself (RRA_WS_PRIM, hud 2), about the
 * middle */
#ifdef RRA_WS_PRIM
#define RR_WS_ANCHOR(rule) (hud == 2u ? 160 : (rule))
#else
#define RR_WS_ANCHOR(rule) (rule)
#endif

/* A drawing area's corner (E3, E4): narrowed about the middle; one at the
 * screen's edge is left for the whole screen */
static u32 rr_ws_area(u32 word)
{
   s32 x = (s32)(word & 0x3ffu);
   if (x == 0 || x >= 319)
      return word;
   return (word & 0xfffffc00u) | ((u32)rr_ws_scale_x(x, 160) & 0x3ffu);
}

/* A node copied to out, narrowed (about the anchors of a race's HUD, or
 * about middle); the words written, 0 where there is no room. page is
 * the draw mode's page as the list has set it, or -1 */
static u32 rr_ws_copy(u32 *out, u32 room, const u32 *node, u32 words,
      s32 *page, u32 hud, s32 middle)
{
   const u32 *w = node + 1;
   u32 c = words ? w[0] >> 24 : 0;
   u32 i;

   if (words + 1u > room)
      return 0;
   if (c == 0xe1u)
      *page = (s32)(w[0] & 0x1ffu);

   if (c >= 0x60u && c < 0x80u && words >= 2u)
   {
      /* a rectangle: its size by the command or in its last word */
      u32 size = (c >> 3) & 3u;
      u32 textured = (c & 4u) != 0;
      u32 need = 2u + textured + (size == 0);
      s32 x = (s16)w[1];
      u32 y = w[1] >> 16;
      u32 width, height;
      s32 anchor, l, r;
      if (words >= need)
      {
         if (size == 0)
         {
            width  = w[need - 1u] & 0xffffu;
            height = w[need - 1u] >> 16;
         }
         else
            width = height = size == 1 ? 1u : size == 2 ? 8u : 16u;
         anchor = !hud ? middle
#ifndef RRA_WS_HUD_WIPEOUT
            /* a letter of the line along the bottom (the car's name, the
             * music's, which comes in letter by letter from the right):
             * the whole line about the left */
            : size == 0 && RRA_WS_HUD_LETTER(width, height, y)
               ? RR_WS_ANCHOR(0)
#endif
            : RR_WS_ANCHOR(rr_ws_hud_anchor(x, x + (s32)width, (s16)y));
         if (hud && width >= 300u)
            goto plain;
         l = rr_ws_scale_x(x, anchor);
         r = rr_ws_scale_x(x + (s32)width, anchor);
         if (!textured)
         {
            /* a tile: narrowed as it is */
            out[0] = 3u << 24;
            out[1] = (w[0] & 0x00ffffffu) | 0x60000000u
               | (w[0] & 0x02000000u);
            out[2] = (w[1] & 0xffff0000u) | (u16)l;
            out[3] = (height << 16) | (u16)(r - l);
            return 4;
         }
         if (*page >= 0 && room >= 10u)
         {
            u32 u = w[2] & 0xffu;
            u32 v = (w[2] >> 8) & 0xffu;
            u32 clut = w[2] & 0xffff0000u;
            u32 ur = u + width;
            u32 vb = v + height;
            u32 top = y << 16;
            u32 bottom = ((y + height) & 0xffffu) << 16;
            if (ur > 256u || vb > 256u)
               goto plain;
            if (ur == 256u)
               ur = 255u;
            if (vb == 256u)
               vb = 255u;
#ifdef RRA_WS_HUD_EDGES
            /* a piece of a strip as wide as half the screen or more: its
             * lettering narrowed with it, and what it leaves of the
             * strip's own reach filled with a column of texels near its
             * outer edge stretched (the left of a piece left of the
             * middle, the right of one right of it: the very edge can be
             * clear), a quad of the same page */
            if (hud == 1u && width >= 144u && size == 0 && room >= 19u)
            {
               s32 fl, fr;
               u32 fu;
               if (x + (s32)(width >> 1) < 160)
               {
                  fl = x;
                  fr = l;
                  fu = (u + 2u) & 0xffu;
               }
               else
               {
                  fl = r;
                  fr = x + (s32)width;
                  fu = (u + width - 3u) & 0xffu;
               }
               if (fr > fl)
               {
                  out[0] = 18u << 24;
                  out[1] = (w[0] & 0x03ffffffu) | 0x2c000000u;
                  out[2] = top | (u16)fl;
                  out[3] = clut | (v << 8) | fu;
                  out[4] = top | (u16)fr;
                  out[5] = ((u32)*page << 16) | (v << 8) | fu;
                  out[6] = bottom | (u16)fl;
                  out[7] = (vb << 8) | fu;
                  out[8] = bottom | (u16)fr;
                  out[9] = (vb << 8) | fu;
                  /* the narrowed piece after it: out[0] is now the
                   * fill's last word */
                  out += 9;
                  out[1] = (w[0] & 0x03ffffffu) | 0x2c000000u;
                  out[2] = top | (u16)l;
                  out[3] = clut | (v << 8) | u;
                  out[4] = top | (u16)r;
                  out[5] = ((u32)*page << 16) | (v << 8) | ur;
                  out[6] = bottom | (u16)l;
                  out[7] = (vb << 8) | u;
                  out[8] = bottom | (u16)r;
                  out[9] = (vb << 8) | ur;
                  return 19;
               }
            }
#endif
            /* the textured quad, with the sprite's colour, raw and
             * semi-transparency bits */
            out[0] = 9u << 24;
            out[1] = (w[0] & 0x03ffffffu) | 0x2c000000u;
            out[2] = top | (u16)l;
            out[3] = clut | (v << 8) | u;
            out[4] = top | (u16)r;
            out[5] = ((u32)*page << 16) | (v << 8) | ur;
            out[6] = bottom | (u16)l;
            out[7] = (vb << 8) | u;
            out[8] = bottom | (u16)r;
            out[9] = (vb << 8) | ur;
            return 10;
         }
      }
   }
plain:
   out[0] = words << 24;
   for (i = 0; i < words; i++)
   {
      u32 cmd = w[i] >> 24;
      out[1 + i] = hud && (cmd == 0xe3u || cmd == 0xe4u)
         && (i == 0 || c >= 0xe0u) ? rr_ws_area(w[i]) : w[i];
   }
   if (c >= 0x20u && c < 0x60u)
   {
      struct rr_ws_shape s;
      s32 anchor;
      rr_ws_shape_of(&s, w, words);
      if (s.vertices && !(hud && s.right - s.left >= 300))
      {
         anchor = hud ? RR_WS_ANCHOR(rr_ws_hud_anchor(s.left, s.right,
                  s.top)) : middle;
         for (i = 0; i < words; i++)
            if ((s.vertices >> i) & 1u)
               out[1 + i] = rr_ws_scale_xy(w[i], anchor);
      }
   }
   return 1u + words;
}

/* Whether a node's address is one a list can hold: the console's RAM or
 * patch memory */
static u32 rr_ws_reachable(u32 a)
{
   return !(a & 3u) && (a < 0x00200000u
         || (a >= 0x00800000u && a < 0x00900000u));
}

/* The nodes from first on, up to a node in lo .. hi or the list's end,
 * copied into buf, narrowed, each linked to the next. The copy's first
 * node, its last linked to where the walk stopped, or to end where that
 * was the list's end; first where nothing was copied (end where the walk
 * found the list's end at once). The words of buf taken go in taken */
static u32 rr_ws_copy_list(u32 *buf, u32 room, u32 first, u32 lo, u32 hi,
      u32 hud, s32 middle, u32 *taken, u32 end)
{
   u32 next = first & RR_WS_ADDRESS;
   u32 *last = 0;
   u32 head = 0;
   u32 used = 0;
   u32 count;
   s32 page = -1;

   for (count = 0; count < RR_WS_MAX_NODES; count++)
   {
      const u32 *node;
      u32 words, n;
      if (next == RR_WS_END || (next >= lo && next < hi)
            || !rr_ws_reachable(next))
         break;
      node  = (const u32 *)(0x80000000u | next);
      words = node[0] >> 24;
      if (words)
      {
         n = rr_ws_copy(buf + used, room - used, node, words, &page, hud,
               middle);
         if (!n)
            break;
         if (last)
            *last = (*last & 0xff000000u)
               | ((u32)(buf + used) & RR_WS_ADDRESS);
         else
            head = (u32)(buf + used) & RR_WS_ADDRESS;
         last = buf + used;
         used += n;
      }
      next = node[0] & RR_WS_ADDRESS;
   }
   *taken = used;
   if (next == RR_WS_END)
      next = end;
   if (!last)
      return next == end ? end : first & RR_WS_ADDRESS;
   *last = (*last & 0xff000000u) | next;
   return head;
}

/* A race's picture: the HUD's places of the frame's tables, the list
 * DrawOTag sends being one of them */
static void rr_ws_race(u32 table, u32 frame, u32 index)
{
   u32 *buf = rr_ws_hud_buf + index * (RR_WS_HUD_BYTES / 4u);
   u32 l, k;
   for (l = 0; l < RR_WS_LISTS; l++)
   {
      const struct rr_ws_list_shape *ls = &rr_ws_lists[l];
      u32 lo = frame + ls->table;
      u32 hi = lo + 4u * ls->size;
      /* each list its share of the frame's buffer, its places one
       * after the other in it */
      u32 room = RR_WS_HUD_BYTES / 4u / RR_WS_LISTS;
      u32 *to = buf + l * room;
      if (table != frame + ls->start)
         continue;
      for (k = 0; k < ls->places; k++)
      {
         u32 *place = (u32 *)(0x80000000u | (lo + 4u * ls->place[k]));
         u32 link = *place & RR_WS_ADDRESS;
         u32 taken = 0;
         /* a place linked into patch memory is the copy already: a
          * list sent again as it was */
         if (link >= 0x00800000u && link != RR_WS_END)
            continue;
         *place = (*place & 0xff000000u)
            | rr_ws_copy_list(to, room, link, lo, hi, 1, 160, &taken,
                  RR_WS_END);
         to += taken;
         room -= taken;
      }
   }
}

#ifdef RRA_WS_PRIM
/* A primitive the game draws by itself (DrawPrim: Burning Road's pause
 * over the race's picture, its panel and its text), narrowed about the
 * middle into a buffer of the patch's and drawn from there; a whole
 * screen's width (a fade) is left as it is. A sprite becomes a quad of
 * the page the last draw mode drawn this way set, since the last list */
#define RR_WS_PRIM_WORDS 32u
extern u32 rr_ws_prim_buf[];
void rr_ws_prim(u32 packet)
{
   const u32 *node = (const u32 *)packet;
   u32 words = node[0] >> 24;
   s32 page = (s32)RR_WS_PRIM_PAGE - 1;
   if (rr_ws.scale && words && words < RR_WS_PRIM_WORDS
         && rr_ws_copy(rr_ws_prim_buf, RR_WS_PRIM_WORDS, node, words,
            &page, 2u, 160))
   {
      RR_WS_PRIM_PAGE = (u32)(page + 1);
      ((void (*)(u32))RRA_WS_PRIM)((u32)rr_ws_prim_buf);
      return;
   }
   ((void (*)(u32))RRA_WS_PRIM)(packet);
}
#endif

/* The list DrawOTag is sending (ot, its first node): what goes in its
 * place */
u32 rr_ws_list(u32 ot)
{
   u32 table = ot & RR_WS_ADDRESS;
#ifdef RRA_WS_PRIM
   /* a list sets the draw mode's page as it goes: the primitives drawn
    * by themselves after it know none */
   RR_WS_PRIM_PAGE = 0;
#endif
   if (!rr_ws.scale)
      return ot;
   if (rr_ws.wide)
   {
#ifdef RRA_WS_FRAME_AT
      /* either of the game's two frames: the one drawn is not always the
       * one the game's index says */
      rr_ws_race(table, RRA_WS_FRAME_AT(0) & RR_WS_ADDRESS, 0);
      rr_ws_race(table, RRA_WS_FRAME_AT(1) & RR_WS_ADDRESS, 1);
#else
      u32 frame = RRA_WS_FRAME & RR_WS_ADDRESS;
      rr_ws_race(table, frame, RRA_WS_FRAME_INDEX(frame));
#endif
      return ot;
   }
   /* any other: the whole list, about the middle, then two black tiles
    * over the sides the 4:3 picture leaves, over what the game drew past
    * the screen's edges too (the frame's own clearing colour stays behind
    * the picture) */
   {
      u32 *buf = rr_ws_list_buf + (rr_ws.list ^= 1u) * (RR_WS_LIST_BYTES / 4u);
      u32 *tiles = buf + RR_WS_LIST_BYTES / 4u - 8u;
#ifdef RRA_WS_FRAME_CLIP
      /* the frame's drawing environment, PutDrawEnv's: its area first */
      const s16 *clip = (const s16 *)(0x80000000u
            | (RRA_WS_FRAME & RR_WS_ADDRESS));
      s32 width = clip[2];
      s32 height = clip[3];
#else
      s32 width = RRA_WS_WIDTH;
      s32 height = RRA_WS_HEIGHT;
#endif
      s32 left, right;
      u32 taken;
      if (width < 256 || width > 640 || height <= 0 || height > 512)
      {
         width = 320;
         height = 256;
      }
      left = rr_ws_scale_x(0, width / 2);
      right = rr_ws_scale_x(width, width / 2);
      tiles[0] = (3u << 24) | ((u32)(tiles + 4) & RR_WS_ADDRESS);
      tiles[1] = 0x60000000u;
      tiles[2] = 0;
      tiles[3] = ((u32)height << 16) | (u32)left;
      tiles[4] = (3u << 24) | RR_WS_END;
      tiles[5] = 0x60000000u;
      tiles[6] = (u32)right;
      tiles[7] = ((u32)height << 16) | (u32)(width - right);
      return 0x80000000u | rr_ws_copy_list(buf, RR_WS_LIST_BYTES / 4u - 8u,
            table, RR_WS_END, RR_WS_END, 0, width / 2, &taken,
            (u32)tiles & RR_WS_ADDRESS);
   }
}
