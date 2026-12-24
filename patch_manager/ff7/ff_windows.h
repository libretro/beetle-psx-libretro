/* The message windows between the ticks, of the field and of the world map:
 * the game's drawing of them again, with the records part of the way from
 * the tick before's. The one who includes this has ff_addr.h and says how a
 * routine of the game is called:
 *
 * FF_WIN_GAME(routine, a0, a1, a2, a3) */
#ifndef FF_WINDOWS_H
#define FF_WINDOWS_H

/* The message windows' records: words, of which 1 is the place, 2 the size,
 * 3 the size drawn, 4 (its low half) how far its text is scrolled and 11
 * the state, 0 for none. A window opens and closes a quarter of its size a
 * tick, about its middle */
#define FF_WINDOWS    4
#define FF_WINDOW(w)  ((volatile unsigned int *)(FA_WINDOW - 0x2cu \
      + (unsigned int)(w) * 0x30u))
#define FF_WIN_WORDS  5
#define FF_WIN_LEAST  0x80008u /* the least size it draws one, 8 by 8 */
#define FF_CUT_WINDOW 32      /* a step of its place, or of its text */

/* The words of a record that are kept: 1 to 4 and the state */
#define FF_WIN_WORD(j) ((j) < 4u ? (j) + 1u : 11u)

typedef unsigned int ff_windows[FF_WINDOWS][FF_WIN_WORDS];

static int ff_win_abs(int v)
{
   return v < 0 ? -v : v;
}

static int ff_win_part(int a, int b, unsigned int f)
{
   return a + (((b - a) * (int)f) >> 12);
}

static void ff_windows_keep(ff_windows to)
{
   unsigned int w, j;
   for (w = 0; w < FF_WINDOWS; w++)
      for (j = 0; j < FF_WIN_WORDS; j++)
         to[w][j] = FF_WINDOW(w)[FF_WIN_WORD(j)];
}

static unsigned int ff_win_pair_between(unsigned int a, unsigned int b,
      unsigned int frac)
{
   return ((unsigned int)ff_win_part((int)a >> 16, (int)b >> 16, frac) << 16)
      | ((unsigned int)ff_win_part((short)a, (short)b, frac) & 0xffffu);
}

static unsigned int ff_win_pair_far(unsigned int a, unsigned int b)
{
   return ff_win_abs(((int)a >> 16) - ((int)b >> 16)) > FF_CUT_WINDOW
      || ff_win_abs((short)a - (short)b) > FF_CUT_WINDOW;
}

/* The message windows as they are frac of the way from the tick before:
 * the game's drawing of the first n of them again, in place of the tick's,
 * which is in the list from head on; frame is the one the game drew the
 * tick's for */
static void ff_windows_put(const unsigned int (*sa)[FF_WIN_WORDS],
      const unsigned int (*sb)[FF_WIN_WORDS], unsigned int n,
      volatile unsigned int *head, unsigned int frame, unsigned int frac)
{
   const unsigned int room = (FA_MESSAGE_ROOM + frame * FA_MESSAGE_BYTES)
      & 0xffffffu;
   volatile unsigned int *at;
   unsigned int w, j, first, again = 0, left;
   for (w = 0; w < n; w++)
   {
      const unsigned int *a = sa[w], *b = sb[w];
      unsigned int from[FF_WIN_WORDS];
      const unsigned int open = b[4] & 0xffffu, was = a[4] & 0xffffu;
      if (!open && !was)
         continue;
      for (j = 0; j < FF_WIN_WORDS; j++)
         from[j] = was ? a[j] : b[j];
      if (!was)
      {
         /* it opens: from the least there is, unless it is there at once */
         if (b[2] == b[1])
            continue;
         from[2] = FF_WIN_LEAST;
      }
      else if (open && (a[1] != b[1] || ff_win_pair_far(a[0], b[0])))
         continue;   /* another one */
      if (!open)
      {
         /* it has closed: what was left of it goes, one there is no more
          * of from its whole size does at once */
         if (a[2] == a[1])
            continue;
         FF_WINDOW(w)[2]  = a[1];
         FF_WINDOW(w)[1]  = a[0];
         FF_WINDOW(w)[4]  = a[3];
         FF_WINDOW(w)[11] = a[4];
         FF_WINDOW(w)[3]  = ff_win_pair_between(a[2], FF_WIN_LEAST, frac);
         again = 1;
         continue;
      }
      /* its text goes up; back down is another text's start */
      if ((short)b[3] >= (short)from[3]
            || (short)from[3] - (short)b[3] > FF_CUT_WINDOW)
         from[3] = b[3];
      if (from[0] == b[0] && from[2] == b[2]
            && !((from[3] ^ b[3]) & 0xffffu))
         continue;
      FF_WINDOW(w)[1] = ff_win_pair_between(from[0], b[0], frac);
      FF_WINDOW(w)[3] = ff_win_pair_between(from[2], b[2], frac);
      FF_WINDOW(w)[4] = (b[3] & 0xffff0000u)
         | ((unsigned int)ff_win_part((short)from[3], (short)b[3], frac)
               & 0xffffu);
      again = 1;
   }
   if (!again)
      return;
   /* the tick's out of the list, the new ones where the first of them was
    * (or first of all) */
   at    = head;
   first = 0;
   for (left = 4096; left && (*at & 0xffffffu) != 0xffffffu; left--)
   {
      unsigned int next = *at & 0xffffffu;
      if (next - room < FA_MESSAGE_BYTES)
      {
         if (!first)
            first = (unsigned int)at;
         *at = (*at & 0xff000000u)
            | (*(volatile unsigned int *)(0x80000000u | next) & 0xffffffu);
      }
      else
         at = (volatile unsigned int *)(0x80000000u | next);
   }
   FF_WIN_GAME(FA_MESSAGES, FF_WINDOW(0), n,
         first ? first : (unsigned int)head, frame);
}

#endif
