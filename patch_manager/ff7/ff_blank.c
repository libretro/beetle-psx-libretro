/* Final Fantasy VII: the pictures between what the vertical blank's callback
 * draws by itself, with no loop of the game's behind it: the way out of a
 * scene and off the world map, and the swirl into a fight; and the menus,
 * which draw a picture a field.
 *
 * In a field's callback, before its own work, the pictures of the fields
 * after it are made here from what there is in VRAM (a menu's from its
 * lists), each into one of the core's picture slots. Called by ff_fps.S as free work, on a stack in patch
 * memory; the callback then goes on as ever. */
#include "ff_addr.h"

typedef unsigned int u32;
typedef int s32;

#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define GPU_DMA      (*(volatile u32 *)0x1f8010a8)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PICTURE_PHASE (*(volatile u32 *)0x1f802074)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define PIC_PART  5u
#define PIC_W     368u   /* as the field's (ff_build.c) */
#define PIC_H     240u
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)

/* ff_fps.ld */
extern u32 ff[];
extern u32 ff_blank_req[4];

static u32 blank_req(u32 op, u32 slot, u32 xy, u32 w, u32 present)
{
   volatile u32 *q = ff_blank_req;
   q[0] = op | slot << 8;
   q[1] = xy;
   q[2] = w | PIC_H << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

/* Every routine here is called as a field begins, in its vertical blank. The
 * present being run is by then as far in as PICTURE_PHASE says: at its very
 * beginning, somewhere inside, or, a few lines short, at its end. When the
 * presents after it are, in 4096ths of a field from this one's beginning,
 * follows from that alone */
struct presents
{
   u32 at;     /* the first one asked for */
   u32 n;      /* how many */
   s32 when;   /* where the first is */
   s32 apart;
};
#define FIELD      4096
#define PHASE_NEAR 192    /* a present this near a field begins with it */

/* The presents of so many fields, the first of them so many after this one.
 * 0 where there are to be no pictures: the setting has none, or the GPU
 * still draws, or takes what is being loaded */
static u32 blank_presents(struct presents *p, s32 after, s32 fields)
{
   u32 r, np, nf, lines;
   s32 end;
   if (ff[0] < 2 || GPU_QUEUE_IN != GPU_QUEUE_OUT
         || (GPU_DMA & 0x01000000u)
         || (GPUSTAT & 0x14000000u) != 0x14000000u)
      return 0;
   r     = PICTURE_PORT;
   np    = (r >> 24) & 15u;
   nf    = r >> 28;
   lines = PICTURE_PHASE;
   if (!np || !nf || !(lines >> 16))
      return 0;
   p->at    = r & 0xffffffu;
   p->apart = (s32)(FIELD * nf / np);
   p->when  = -(s32)((lines & 0xffffu) * (u32)p->apart / (lines >> 16));
   /* (the lines it took to come here are no part of it) */
   if (p->when > -PHASE_NEAR)
      p->when = 0;
   else if (p->when < PHASE_NEAR - p->apart)
      p->when = -p->apart;
   while (p->when < after * FIELD - PHASE_NEAR)
   {
      p->when += p->apart;
      p->at++;
   }
   end = (after + fields) * FIELD - PHASE_NEAR - p->when;
   for (p->n = 0; end > 0; end -= p->apart)
      p->n++;
   return p->n;
}

/* The picture for a present is drawn from here on, over what is shown at
 * xy: from one corner to another, dy where its drawing's row 0 is. 0: not to
 * be had */
#define AT(x, y) ((u32)(x) | (u32)(y) << 10)
static u32 blank_begin(u32 at, u32 xy, u32 mode, u32 from, u32 to, u32 dy)
{
   /* (a display of 640 has to be covered too) */
   const u32 w = (to & 1023u) - (from & 1023u) + 1u;
   if (!blank_req(PIC_SAVE, at & 7u, xy, w > PIC_W ? w : PIC_W, 0))
      return 0;
   GP0 = 0x01000000u;
   GP0 = 0xe1000400u | mode;   /* the area shown may be drawn */
   GP0 = 0xe2000000u;
   GP0 = 0xe3000000u | from;
   GP0 = 0xe4000000u | to;
   GP0 = 0xe5000000u | dy << 11;
   GP0 = 0xe6000000u;
   return 1;
}

#define blank_end(at, xy) blank_req(PIC_SHOW, (at) & 7u, xy, 0, (at) & 0xffffffu)

/* ---- the way out ----------------------------------------------------
 * The loop has been left and the next module loads; the callback shows the
 * two frames in turn, a field each, and has the other darkened once more
 * (level + 1, by 0x10, or by 0x20 for the shorter one), for the next field:
 * the light goes down every second field, and what the two frames have, a
 * tick apart, comes in turn. The pictures are all from one of the frames, the
 * one darkened at the even levels, darkened by as much as it is short of the
 * light the present is to have, which goes down by half as much every field,
 * evenly over its presents. */

/* 3: the longer fade, 34 levels; another, not 0, the shorter, 18 */
#define FADE_ON      (*(volatile unsigned char *)FA_FADE_ON)
#define FADE_LEVEL   (((volatile short *)FA_FADE)[1])
#define BUF_INDEX    (*(volatile unsigned short *)FA_BUF_INDEX)
/* a display environment: where its area is */
#define DISP(i)      ((const volatile short *)(FA_DISPENV + (u32)(i) * 0x14u))

void ff_fade(void)
{
   const u32 longer = FADE_ON == 3;
   const u32 unit   = longer ? 8u : 16u, last = longer ? 0x22u : 0x12u;
   /* the level of the field whose callback this is */
   const u32 level  = (u32)FADE_LEVEL + 1u;
   struct presents p;
   u32 xy, area, frame;
   if (!level || level >= last || !blank_presents(&p, 1, 1))
      return;
   /* (the callback has turned to the frame this field shows; the other is
    * darkened at this level) */
   frame = (BUF_INDEX ^ level ^ 1u) & 1u;
   xy    = (u32)DISP(frame)[0] | (u32)DISP(frame)[1] << 16;
   area  = AT(DISP(frame)[0], DISP(frame)[1]);
   for (; p.n; p.n--, p.at++, p.when += p.apart)
   {
      const s32 in   = p.when > FIELD ? p.when - FIELD : 0;
      const u32 more = ((level & 1u) ? 1u : 2u) * unit
         + (unit * (u32)in >> 12);
      /* (takes away) */
      if (!blank_begin(p.at, xy, 0x40u, area,
               area + AT(PIC_W - 1u, PIC_H - 1u), 0))
         return;
      GP0 = 0x62000000u | more | more << 8 | more << 16;
      GP0 = xy;
      GP0 = PIC_W | PIC_H << 16;
      blank_end(p.at, xy);
   }
}

/* ---- the swirl ------------------------------------------------------
 * The callback counts the fields and takes a step at the even ones. A step
 * draws the picture shown over itself, from the copy of it made at the step
 * before, as ten by seven squares turned and drawn larger, half of each; at
 * every fifth step a quarter is added instead; and in the end it goes dark.
 * It is one buffer, and is shown while it is drawn.
 *
 * At the odd fields the step before is all there, with its copy, and the next
 * one's squares are made. The pictures of the two fields after it are that
 * step in part: each corner as far on its way from where its texel is, and
 * the light as far on its way from what leaves the picture as it is. The last
 * of them is the step the game takes meanwhile. The same words of memory on
 * every release. */
#define SW_FIELDS    (*(volatile u32 *)FA_SWIRL_FIELDS)
#define SW_STEP      (*(volatile u32 *)FA_SWIRL_STEP)
#define SW_SQUARES   (*(volatile u32 *)FA_SWIRL_SQUARES)
#define SW_STEPS     0x4fu
#define SW_COLUMNS   10u
#define SW_ROWS      7u
#define SW_SHOWN     (232u << 16)
#define SW_TOP       240u

static u32 swirl_corner(u32 to, u32 x, u32 y, u32 part)
{
   const s32 tx = (short)to, ty = (s32)to >> 16;
   const s32 px = (s32)x + (((tx - (s32)x) * (s32)part) >> 12);
   const s32 py = (s32)y + (((ty - (s32)y) * (s32)part) >> 12);
   return ((u32)px & 0xffffu) | (u32)py << 16;
}

void ff_swirl(void)
{
   const u32 squares = SW_SQUARES;
   struct presents p;
   u32 row, column;
   if ((SW_FIELDS & 1u) || SW_STEP > SW_STEPS
         || squares - FA_SWIRL_LISTS >= 0x20000u
         || !blank_presents(&p, 1, 2))
      return;
   for (; p.n; p.n--, p.at++, p.when += p.apart)
   {
      /* (the last one is the step whole) */
      const u32 part = p.n == 1u ? 4096u
         : (u32)(p.when - FIELD + p.apart) >> 1;
      if (!blank_begin(p.at, SW_SHOWN, 0, AT(0, SW_TOP),
               AT(SW_COLUMNS * 32u - 1u, SW_TOP + SW_ROWS * 32u - 1u),
               SW_TOP))
         return;
      /* (in the order the game's list has them) */
      for (row = SW_ROWS; row--; )
         for (column = SW_COLUMNS; column--; )
         {
            const volatile u32 *q = (const volatile u32 *)(squares + 4u
                  + column * 0x118u + row * 0x28u);
            const u32 x = column * 32u, y = row * 32u;
            const u32 is = q[1] & 0xffu;
            /* what is added begins at none, what is halved at all */
            const u32 from = (q[5] >> 21 & 3u) == 3u ? 0u : 128u;
            const u32 c = from + (u32)((((s32)is - (s32)from) * (s32)part)
                  >> 12);
            GP0 = (q[1] & 0xff000000u) | c | c << 8 | c << 16;
            GP0 = swirl_corner(q[2], x, y, part);
            GP0 = q[3];
            GP0 = swirl_corner(q[4], x + 32u, y, part);
            GP0 = q[5];
            GP0 = swirl_corner(q[6], x, y + 32u, part);
            GP0 = q[7];
            GP0 = swirl_corner(q[8], x + 32u, y + 32u, part);
            GP0 = q[9];
         }
      blank_end(p.at, SW_SHOWN);
   }
}

/* ---- the menus ------------------------------------------------------
 * The main menu with all its screens, the shop, the names, the save screen
 * and the results after a fight draw a picture a field, each in a loop of its
 * own (the results in the callback) of the same make: they show the one drawn last, have the GPU draw the next
 * list in the other buffer, and make the list after it. As they turn to the
 * picture they show, its list (the buffer's before) and the next one's are
 * both whole in memory. What is in both is one thing, part of the way
 * between its two places at the presents in between; a list has some
 * hundreds of packets, nearly always the same ones in the same order.
 * Where nothing has moved there is no picture. */
struct menu
{
   u32 call, disp, lists, apart;
};
static const struct menu menus[] = { FA_MENUS };
#define MENUS         (sizeof(menus) / sizeof(menus[0]))
#define DISP_BYTES    0x14u
#define ENV_BYTES     0x5cu   /* the two drawing environments come first */
#define MENU_MOST    1024u   /* packets */
#define MENU_AHEAD   48u     /* how far one is looked for */
#define MENU_FAR     96      /* further in a field is another place */

/* ff_fps.ld: a packet and what it was, 0 for none, 1 added where it stays;
 * and the field it was last here in, and from where */
extern u32 ff_menu_pair[MENU_MOST][2];
extern u32 ff_menu_last[2];

#define LIST(a) ((const volatile u32 *)(0x80000000u | ((a) & 0x1ffffcu)))

/* the next packet with words of a list, 0 at its end; left counts down the
 * links, as a list that is not one may have no end */
static u32 menu_next(u32 at, u32 *left)
{
   while (*left)
   {
      const u32 h = LIST(at)[0];
      if ((h & 0xffffffu) == 0xffffffu)
         return 0;
      at = h & 0x1ffffcu;
      --*left;
      if (LIST(at)[0] >> 24)
         return at;
   }
   return 0;
}

#define DRAWN(c) ((c) >= 0x20u && (c) < 0x80u)

/* What the words of a drawing are: bits of the words that are places, and of
 * those that are colours */
static u32 menu_words(u32 c, u32 *colours)
{
   const u32 tex = c >> 2 & 1u, shaded = c >> 4 & 1u;
   u32 places = 0, i, k = 0, n;
   *colours = (tex && (c & 1u)) ? 0u : 1u;
   if (c >= 0x60u)
      return 2u;
   n = c < 0x40u ? 3u + (c >> 3 & 1u) : 2u;
   if (c >= 0x40u && (c & 8u))
      return 0;              /* a line of many points: as it is */
   for (i = 0; i < n; i++)
   {
      if (!i || shaded)
      {
         if (i && *colours)
            *colours |= 1u << k;
         k++;
      }
      places |= 1u << k++;
      if (c < 0x40u)
         k += tex;
   }
   return places;
}

/* the next drawing of a list */
static u32 menu_drawing(u32 at, u32 *left)
{
   do
      at = menu_next(at, left);
   while (at && !DRAWN(LIST(at)[1] >> 24));
   return at;
}

/* whether two packets are the same thing: the same drawing of the same
 * texels, wherever it is */
static u32 menu_same(u32 a, u32 b)
{
   const volatile u32 *p = LIST(a), *q = LIST(b);
   const u32 c = q[1] >> 24;
   if ((p[0] ^ q[0]) >> 24 || p[1] >> 24 != c)
      return 0;
   if (c >= 0x60u && c < 0x80u)
      return !(c & 4u) || p[3] == q[3];
   if ((c & 0xe4u) == 0x24u)
      return p[3] == q[3] && ((p[(c & 0x10u) ? 6 : 5]
               ^ q[(c & 0x10u) ? 6 : 5]) & 0xffffu) == 0;
   return 1;
}

static s32 menu_step(u32 a, u32 b)
{
   const volatile u32 *p = LIST(a), *q = LIST(b);
   return (s32)((u32)((s32)(short)q[2] - (s32)(short)p[2]) << 16)
      | ((((s32)q[2] >> 16) - ((s32)p[2] >> 16)) & 0xffff);
}

/* part of the way from one place to another, or all or none of it where they
 * are too far apart for one step */
static u32 menu_place(u32 from, u32 to, u32 part)
{
   const s32 x = (short)from, y = (s32)from >> 16;
   const s32 dx = (s32)(short)to - x, dy = ((s32)to >> 16) - y;
   if (dx > MENU_FAR || dx < -MENU_FAR || dy > MENU_FAR || dy < -MENU_FAR)
      return from;
   return ((u32)(x + ((dx * (s32)part) >> 12)) & 0xffffu)
      | (u32)(y + ((dy * (s32)part) >> 12)) << 16;
}

static u32 menu_colour(u32 from, u32 to, u32 part)
{
   u32 i, out = to & 0xff000000u;
   for (i = 0; i < 24u; i += 8u)
   {
      const s32 a = (s32)(from >> i & 255u), b = (s32)(to >> i & 255u);
      out |= (u32)(a + (((b - a) * (s32)part) >> 12)) << i;
   }
   return out;
}

/* The two lists, packet by packet. The packets of the next picture's, 0
 * where nothing is on its way, or the two are not of one screen. alone: a
 * sprite can be on its way with none beside it */
static u32 menu_pairs(u32 was, u32 is, u32 alone)
{
   u32 left = MENU_MOST * 2u, before = MENU_MOST * 2u;
   u32 n = 0, i, drawn = 0, lone = 0, moved = 0;
   u32 a = menu_drawing(was, &before), b, last = MENU_MOST;
   s32 step = 0;
   for (b = menu_next(is, &left); b; b = menu_next(b, &left))
   {
      const u32 c = LIST(b)[1] >> 24;
      u32 at = a, to = before, k;
      if (n == MENU_MOST)
         return 0;
      ff_menu_pair[n][0] = b;
      ff_menu_pair[n][1] = 0;
      if (DRAWN(c))
      {
         drawn++;
         for (k = 0; at && k < MENU_AHEAD && !menu_same(at, b); k++)
            at = menu_drawing(at, &to);
         if (at && k < MENU_AHEAD)
         {
            ff_menu_pair[n][1] = at;
            before = to;
            a      = menu_drawing(at, &before);
         }
         else
            lone++;
      }
      n++;
   }
   if (!left || !before || lone * (alone ? 2u : 4u) > drawn)
      return 0;
   /* A sprite goes with others: one that moves alone (the hand that points)
    * is somewhere else, and not on its way there */
   for (i = 0; i < n; i++)
   {
      const u32 p = ff_menu_pair[i][1], q = ff_menu_pair[i][0];
      const volatile u32 *v = LIST(p), *w = LIST(q);
      const u32 c = w[1] >> 24;
      u32 places, colours, k;
      if (!p)
         continue;
      if (c >= 0x60u && !alone)
      {
         const s32 d = menu_step(p, q);
         if (d && last < MENU_MOST && step == d)
         {
            ff_menu_pair[last][1] &= ~1u;
            moved = 1;
         }
         else if (d)
            ff_menu_pair[i][1] |= 1u;
         step = d;
         last = i;
      }
      else
      {
         places = menu_words(c, &colours);
         for (k = 0; k < 12u; k++)
            if (places >> k & 1u && v[1 + k] != w[1 + k])
               moved = 1;
      }
      if (!moved)
      {
         menu_words(c, &colours);
         for (k = 0; k < 12u; k++)
            if (colours >> k & 1u && (v[1 + k] ^ w[1 + k]) & 0xffffffu)
               moved = 1;
      }
   }
   return moved ? n : 0;
}

/* What is left of a packet's way when its places are whole pixels, x and y
 * in 4096ths: 0 but where it moves as one thing */
static u32 menu_rest(const volatile u32 *v, const volatile u32 *w,
      u32 places, u32 part)
{
   u32 k, first = 0, some = 0;
   for (k = 0; k < 12u; k++)
      if (places >> k & 1u)
      {
         const s32 dx = (s32)(short)w[1 + k] - (s32)(short)v[1 + k];
         const s32 dy = ((s32)w[1 + k] >> 16) - ((s32)v[1 + k] >> 16);
         const u32 d  = ((u32)dx & 0xffffu) | (u32)dy << 16;
         if (dx > MENU_FAR || dx < -MENU_FAR || dy > MENU_FAR
               || dy < -MENU_FAR || (some && d != first))
            return 0;
         first = d;
         some  = 1;
      }
   return (((u32)(s32)(short)first * part) & 4095u)
      | (((u32)((s32)first >> 16) * part) & 4095u) << 16;
}

static void menu_draw(u32 n, u32 part)
{
   u32 i, k, rest = 0;
   for (i = 0; i < n; i++)
   {
      const volatile u32 *q = LIST(ff_menu_pair[i][0]);
      const u32 p     = ff_menu_pair[i][1];
      const volatile u32 *v = LIST(p);
      const u32 words = q[0] >> 24, c = q[1] >> 24;
      u32 places = 0, colours = 0;
      if (p)
      {
         places = menu_words(c, &colours);
         if (p & 1u)
            places = 0;
      }
      k = places ? menu_rest(v, q, places, part) : 0;
      if (k != rest && DRAWN(c))
      {
         blank_req(PIC_PART, 0, k, 0, 0);
         rest = k;
      }
      for (k = 0; k < words; k++)
      {
         const u32 w = q[1 + k];
         if (k < 12u && places >> k & 1u)
            GP0 = menu_place(v[1 + k], w, part);
         else if (k < 12u && colours >> k & 1u)
            GP0 = menu_colour(v[1 + k], w, part);
         else if ((p & 1u) && k == 1u)
            GP0 = v[2];
         else
            GP0 = w;
      }
   }
}

/* A picture for the present is begun, as buffer b's environment has one
 * begin. What is shown meanwhile, 0 where it is not to be had */
static u32 menu_begin(const struct menu *m, u32 b, u32 at)
{
   const volatile short *shown = (const volatile short *)(m->disp
         + (b ^ 1u) * DISP_BYTES);
   const volatile short *env = (const volatile short *)(m->disp
         - 2u * ENV_BYTES + b * ENV_BYTES);
   const volatile unsigned char *how = (const volatile unsigned char *)env;
   const u32 from = AT(env[0], env[1]);
   if (!blank_begin(at, (u32)shown[0] | (u32)shown[1] << 16,
            (*(const volatile unsigned short *)(how + 0x14) & 0x1ffu)
            | (u32)how[0x16] << 9, from,
            from + AT(env[2] - 1, env[3] - 1), 0))
      return 0;
   GP0 = 0xe5000000u | ((u32)env[4] & 0x7ffu) | ((u32)env[5] & 0x7ffu) << 11;
   if (how[0x18])
   {
      GP0 = 0x02000000u | how[0x19] | (u32)how[0x1a] << 8
         | (u32)how[0x1b] << 16;
      GP0 = (u32)env[0] | (u32)env[1] << 16;
      GP0 = (u32)env[2] | (u32)env[3] << 16;
   }
   return 1;
}

static void menu_end(const struct menu *m, u32 b, u32 at)
{
   const volatile short *shown = (const volatile short *)(m->disp
         + (b ^ 1u) * DISP_BYTES);
   blank_end(at, (u32)shown[0] | (u32)shown[1] << 16);
}

/* The pictures between the one in the buffer that is on show, or turned to,
 * and the one that buffer b's list is for, so many fields later */
static void menu_pictures(const struct menu *m, u32 b, struct presents *p,
      u32 fields, u32 alone)
{
   u32 n = 0;
   for (; p->n; p->n--, p->at++, p->when += p->apart)
   {
      if (p->when <= PHASE_NEAR)
         continue;
      if (!n && !(n = menu_pairs(m->lists + (b ^ 1u) * m->apart,
                  m->lists + b * m->apart, alone)))
         return;
      if (!menu_begin(m, b, p->at))
         return;
      menu_draw(n, (u32)p->when / fields);
      menu_end(m, b, p->at);
   }
}

/* ---- the opening and the ending --------------------------------------
 * The credits that fly in over the title, and the roll at the end of the game,
 * are drawn by one loop with two lists
 * and environments as the menus' are, a picture in two fields. It turns the display first and has the next list
 * made after that, so the pictures between are made as that list goes to the
 * GPU, still early in the tick. The turn notes where its presents are. The
 * ticks are taken to be as long as the last one was. */
static const struct menu credits = FA_CREDITS;
extern struct
{
   struct presents p;
   u32 v, ticks;
   u32 late;   /* presents the pictures come after their own */
} ff_credits;

static void credits_turn(void)
{
   const u32 v = (u32)VCOUNT;
   ff_credits.ticks = v - ff_credits.v;
   ff_credits.v     = v;
   if (ff_credits.ticks > 4u)
      ff_credits.late = 0;
   if (!blank_presents(&ff_credits.p, 0, 4))
      ff_credits.p.n = 0;
}

/* The stars after the roll go to the GPU by themselves, before the loop's list,
 * which has nothing then: two arrays of lines, a star the same one in both.
 * One that has come round to the back again is not on its way there */
static const struct
{
   u32 lists, lines, apart, n;
} stars = FA_STARS;
#define STAR_LIST  0x400u
#define STAR_WORDS 5u

static void stars_pictures(u32 b, struct presents *p, u32 fields)
{
   const volatile u32 *to   = LIST(stars.lines + b * stars.apart);
   const volatile u32 *from = LIST(stars.lines + (b ^ 1u) * stars.apart);
   const u32 buffer = *(const volatile u32 *)(credits.disp + 0x70u) & 1u;
   for (; p->n; p->n--, p->at++, p->when += p->apart)
   {
      const u32 part = (u32)p->when / fields;
      u32 i;
      if (p->when <= PHASE_NEAR)
         continue;
      if (!menu_begin(&credits, buffer, p->at))
         return;
      for (i = 0; i < stars.n * STAR_WORDS; i += STAR_WORDS)
      {
         const volatile u32 *v = from + i, *w = to + i;
         const u32 a = menu_place(v[2], w[2], part);
         const u32 z = menu_place(v[4], w[4], part);
         const u32 on = (v[2] == w[2] || a != v[2])
            && (v[4] == w[4] || z != v[4]);
         GP0 = on ? menu_colour(v[1], w[1], part) : v[1];
         GP0 = on ? a : v[2];
         GP0 = on ? menu_colour(v[3], w[3], part) : v[3];
         GP0 = on ? z : v[4];
      }
      menu_end(&credits, buffer, p->at);
   }
}

/* list: the one that goes to the GPU next */
void ff_list(u32 list)
{
   struct presents p = ff_credits.p;
   const u32 star = stars.n && list - stars.lists <= STAR_LIST;
   const u32 b = star ? list != stars.lists : list != credits.lists;
   s32 behind;
   if (list != (star ? stars.lists + b * STAR_LIST
               : credits.lists + b * credits.apart) || !p.n
         || !ff_credits.ticks || ff_credits.ticks > 4u
         || (u32)VCOUNT - ff_credits.v >= ff_credits.ticks)
      return;
   ff_credits.p.n = 0;
   while (p.n && p.when + (s32)(p.n - 1u) * p.apart
         >= (s32)ff_credits.ticks * FIELD - PHASE_NEAR)
      p.n--;
   if (p.n && p.when <= PHASE_NEAR)
   {
      p.n--;
      p.at++;
      p.when += p.apart;
   }
   if (!p.n)
      return;
   /* Where the first one's present has begun to be scanned by now they all
    * come that much later, in this tick and those after it: evenly, the last
    * in the place of the loop's own picture, which then comes after it */
   behind = ((s32)((PICTURE_PORT - p.at) << 8) >> 8) + 1;
   if (behind > (s32)ff_credits.late)
      ff_credits.late = (u32)behind;
   if (ff_credits.late > 2u)
   {
      ff_credits.late = 0;
      return;
   }
   p.at += ff_credits.late;
   if (star)
      stars_pictures(b, &p, ff_credits.ticks);
   else
      menu_pictures(&credits, b, &p, ff_credits.ticks, 1);
}

/* disp: the display environment being turned to, call: from where */
void ff_menu(u32 disp, u32 call)
{
   const struct menu *m = menus;
   struct presents p;
   u32 b, gone, known;
   const u32 v = (u32)VCOUNT;
   if (call == credits.call)
   {
      credits_turn();
      return;
   }
   while (m->call != call)
      if (++m == menus + MENUS)
         return;
   b = disp != m->disp;
   if (disp != m->disp + b * DISP_BYTES)
      return;
   gone  = v - ff_menu_last[0];
   known = ff_menu_last[1] == call && gone && gone <= 4u;
   ff_menu_last[0] = v;
   ff_menu_last[1] = call;
   if (known && blank_presents(&p, 0, 1))
      menu_pictures(m, b, &p, 1, 0);
}
