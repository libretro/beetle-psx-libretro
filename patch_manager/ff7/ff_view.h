/* A scene's view to parts of a pixel: what of it is only numbers, u32 and
 * s32 the caller's (tools/patch_manager/ff_view_test.c). Places are in
 * 4096ths of a pixel, the edges of a scene in pixels */
#ifndef FF_VIEW_H
#define FF_VIEW_H

/* h * a / d in 4096ths, a and d of the same scale, d above 0 */
static s32 ff_ratio(u32 h, s32 a, s32 d)
{
   u32 n = (u32)(a < 0 ? -a : a), v = (u32)d, q, i;
   while (n >= 0x80000000u / h || v >= 0x2000000u)
   {
      n >>= 1;
      v >>= 1;
   }
   if (!v)
      return 0;
   n *= h;
   q  = n / v;
   n -= q * v;
   for (i = 0; i < 2; i++)
   {
      n <<= 6;
      q  = q << 6 | n / v;
      n %= v;
   }
   return a < 0 ? -(s32)q : (s32)q;
}

/* Where v is seen, both in 4096ths, z (4096ths) away with the picture h away.
 * The GTE takes h / z for 2 at the most: nearer than half of h, and behind
 * the camera, it is that */
static s32 ff_view_at(s32 h, s32 v, s32 z)
{
   if ((z >> 12) * 2 > h)
      return ff_ratio((u32)h, v, z);
   if (v > 1 << 29)
      v = 1 << 29;
   if (v < -(1 << 29))
      v = -(1 << 29);
   return v * 2;
}

/* A scene can have its view go along a line: 1 from the low edges to the high
 * ones, 2 from the low x and the high y to the other corner. The place on it
 * nearest the view, as the game works it out: for 2 the length of the line
 * has its y times the whole height of the scene */
static void ff_view_line(u32 kind, const s32 *low, const s32 *high, s32 *view)
{
   const s32 dx  = high[0] - low[0] - 0x140;
   const s32 dy  = high[1] - low[1] - 0xf0;
   const s32 x   = low[0] + 0xa0;
   const s32 y   = kind == 1 ? low[1] + 0x78 : high[1] - 0x78;
   const s32 len = dx * dx + dy * (kind == 1 ? dy : dy + 0xf0);
   s32 on, up;
   if (dx < 0 || dy < 0 || len < 0x100 || len >= 1 << 20)
      return;
   up = view[1] - y * 4096;
   on = ((view[0] - x * 4096) >> 4) * dx
      + ((kind == 1 ? up : -up) >> 4) * dy;
   up = dy ? ff_ratio((u32)dy, on, len << 8) : 0;
   view[0] = x * 4096 + (dx ? ff_ratio((u32)dx, on, len << 8) : 0);
   view[1] = y * 4096 + (kind == 1 ? up : -up);
}

#endif
