/* How a battle model's bone goes from frame k-1 to frame k: its three
 * angles and its place, eased (FF_EASE) with frame k-2's. Of the five words
 * a RotMatrix call is kept as (bt_rot), 1 and 2 are the angles, 3 and 4 the
 * place, an s16 each and what is left of 2 and 4 frame k's. bt_way_make
 * finds a bone's way once a frame, bt_way_put is where it is in a picture.
 * tools/patch_manager/bt_way_test.c checks both. */
#ifndef BT_WAY_H
#define BT_WAY_H

#define BT_CUT_POSE  1400  /* near half a turn */
#define BT_CUT_TR    1024          /* a place moved further: the new one */
#define BT_CUT_CAM   4096          /* the camera moved further: a cut */

static s32 bt_abs(s32 v)
{
   return v < 0 ? -v : v;
}

/* An angle's step the short way round */
static s32 bt_wrap(s32 d)
{
   return ((d + 2048) & 4095) - 2048;
}

/* Whether a place is a new one: moved past BT_CUT_TR, and not going on as
 * it went to the frame before (one thrown back, a camera with him) */
static u32 bt_cut_tr(s32 z, s32 a, s32 b, u32 hz)
{
   s32 d = b - a;
   return bt_abs(d) > BT_CUT_TR
      && (!hz || bt_abs(d) > BT_CUT_CAM || bt_abs(d - (a - z)) > BT_CUT_TR);
}

/* A value part f of the way from frame k-1's (a) to frame k's (b), eased
 * (FF_EASE) with frame k-2's (z) where hz: angles the short way round,
 * places not eased from a step past BT_CUT_TR */
static s32 bt_s16one(s32 z, s32 a, s32 b, u32 f, u32 angles, u32 hz)
{
   s32 d1, d2;
   if (angles)
   {
      d2 = bt_wrap(b - a);
      d1 = hz ? bt_wrap(a - z) : 0;
      /* from b back, so that at the end it is b's own number: a turn more
       * or less is rounded otherwise */
      return b - d2 + FF_EASE(d1, d2, f);
   }
   else
   {
      d2 = b - a;
      d1 = hz && (bt_abs(a - z) <= BT_CUT_TR
            || bt_abs(d2 - (a - z)) <= BT_CUT_TR) ? a - z : 0;
   }
   return a + FF_EASE(d1, d2, f);
}

/* Two s16s of a word so: places that are new (bt_cut_tr) jump to b's */
static u32 bt_s16pair(u32 z, u32 a, u32 b, u32 f, u32 angles, u32 hz)
{
   s32 al = (s16)a, bl = (s16)b, ah = (s32)a >> 16, bh = (s32)b >> 16, l, h;
   if (!angles && (bt_cut_tr((s16)z, al, bl, hz)
            || bt_cut_tr((s32)z >> 16, ah, bh, hz)))
      return b;
   l = bt_s16one((s16)z, al, bl, f, angles, hz);
   h = bt_s16one((s32)z >> 16, ah, bh, f, angles, hz);
   return ((u32)h << 16) | ((u32)l & 0xffffu);
}

/* A pose's three angles have two ways to be written: RotMatrix turns by y,
 * x and z, so x, y, z is also half a turn less x, y and half a turn, z and
 * half a turn. An animation may go from one to the other between two
 * frames, and put between number by number that is a turn right round.
 * k's angles (words 1 and 2) into o the way that is nearer to near's */
static void bt_turn(const u32 *k, const u32 *near, u32 *o)
{
   s32 x = (s16)k[1], y = (s32)k[1] >> 16, z = (s16)k[2];
   s32 nx = (s16)near[1], ny = (s32)near[1] >> 16, nz = (s16)near[2];
   s32 d = bt_abs(bt_wrap(nx - x)) + bt_abs(bt_wrap(ny - y))
      + bt_abs(bt_wrap(nz - z));
   if (bt_abs(bt_wrap(nx - 2048 + x)) + bt_abs(bt_wrap(ny - y - 2048))
         + bt_abs(bt_wrap(nz - z - 2048)) < d)
   {
      x = (2048 - x) & 4095;
      y = (y + 2048) & 4095;
      z = (z + 2048) & 4095;
   }
   o[2] = (k[2] & 0xffff0000u) | ((u32)z & 0xffffu);
   o[1] = ((u32)y << 16) | ((u32)x & 0xffffu);
}

/* A number is at + (f * one + f * f * two) / 2, f from 0 to 1 */
struct bt_way
{
   u32 move;            /* the words 1 to 4 that move, bits 0 to 3 */
   s16 at[6], one[6], two[6];
};
#define BT_WAY_TURNS 3u /* the angles' */

static void bt_way_one(struct bt_way *w, u32 i, u32 bit, s32 at, s32 d1,
      s32 d2)
{
   s32 in    = FF_EASE_IN(d1, d2);
   w->at[i]  = (s16)at;
   w->one[i] = (s16)(in + d2);
   w->two[i] = (s16)(d2 - in);
   if (d2)
      w->move |= bit;
}

static void bt_way_place(struct bt_way *w, u32 i, u32 bit, s32 z, s32 a,
      s32 b, u32 hz)
{
   s32 d1 = a - z, d2 = b - a;
   if (!hz || (bt_abs(d1) > BT_CUT_TR && bt_abs(d2 - d1) > BT_CUT_TR))
      d1 = 0;
   bt_way_one(w, i, bit, a, d1, d2);
}

/* z, a and b: the bone in frames k-2 (0: not there), k-1 and k. Whether it
 * turns further than BT_CUT_POSE */
static u32 bt_way_make(struct bt_way *w, const u32 *z, const u32 *a,
      const u32 *b)
{
   const u32 hz = z != 0;
   u32 at[3], zt[3], i;
   s32 d[3];
   w->move = 0;
   if (!hz)
      z = a;
   bt_turn(a, b, at);
   bt_turn(z, at, zt);
   for (i = 0; i < 3; i++)
   {
      const u32 k = i < 2 ? 1 : 2, up = i == 1 ? 0 : 16;
      s32 n = (s32)(b[k] << up) >> 16, m = (s32)(at[k] << up) >> 16;
      d[i]  = bt_wrap(n - m);
      /* from b back, so that at the end it is b's own number: a turn more
       * or less is rounded otherwise */
      bt_way_one(w, i, k, n - d[i],
            hz ? bt_wrap(m - ((s32)(zt[k] << up) >> 16)) : 0, d[i]);
   }
   for (i = 3; i < 5; i++)
   {
      s32 zl = (s16)z[i], al = (s16)a[i], bl = (s16)b[i];
      s32 zh = (s32)z[i] >> 16, ah = (s32)a[i] >> 16, bh = (s32)b[i] >> 16;
      if (bt_cut_tr(zl, al, bl, hz) || bt_cut_tr(zh, ah, bh, hz))
         continue;     /* a new place: b's */
      bt_way_place(w, i == 3 ? 3 : 5, i == 3 ? 4 : 8, zl, al, bl, hz);
      if (i == 3)
         bt_way_place(w, 4, 4, zh, ah, bh, hz);
   }
   return bt_abs(d[0]) > BT_CUT_POSE || bt_abs(d[1]) > BT_CUT_POSE
      || bt_abs(d[2]) > BT_CUT_POSE;
}

/* The bone (frame k's: b) part f of its way, into o: the words of move
 * only, the others are b's */
static void bt_way_put(volatile u32 *o, const struct bt_way *w, const u32 *b,
      u32 f, u32 move)
{
   const s32 t2 = FF_T2(f);
#define BT_AT(i) ((u32)(w->at[i] \
      + (((s32)f * w->one[i] + t2 * w->two[i]) >> 13)))
   o[0] = move & 1 ? BT_AT(1) << 16 | (BT_AT(0) & 0xffffu) : b[1];
   o[1] = move & 2 ? (b[2] & 0xffff0000u) | (BT_AT(2) & 0xffffu) : b[2];
   o[2] = move & 4 ? BT_AT(4) << 16 | (BT_AT(3) & 0xffffu) : b[3];
   o[3] = move & 8 ? (b[4] & 0xffff0000u) | (BT_AT(5) & 0xffffu) : b[4];
#undef BT_AT
}

#endif
