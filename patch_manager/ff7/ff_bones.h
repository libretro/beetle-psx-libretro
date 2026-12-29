/* A model's bones between two ticks': eight words each, a 3x3 of s16 in the
 * first 18 bytes, the rest of the fifth word, and where it is in three. How
 * each is put between is the same for every picture between the same two
 * ticks: ff_bones_how finds it once, ff_bones_put makes a picture's from it.
 * tools/patch_manager/ff_bones_test.c checks both. */
#ifndef FF_BONES_H
#define FF_BONES_H

#define FF_CUT_BONE   256          /* a bone's, seen from the view */
#define FF_ON_BONE    96
#define FF_CUT_POSE   48           /* and where one is turned right round */

#define FF_BONE_BETWEEN 0
#define FF_BONE_RIGHT   1          /* and then put right (ff_bone_right) */
#define FF_BONE_ITS     2          /* the later tick's */

static s32 fb_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 fb_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

static const s32 fb_none[3] = {0, 0, 0};

static int fb_far(const s32 *a, const s32 *b, s32 limit)
{
   return fb_abs(a[0] - b[0]) > limit || fb_abs(a[1] - b[1]) > limit
      || fb_abs(a[2] - b[2]) > limit;
}

/* The bone m, put between two turned far from each other, back to the size
 * each way it has at both (their squares, those of b): what is put between
 * is too small across the axis it turns about. M (3 - S^-1 M'M) / 2, which
 * comes to the matrix of that size nearest to M */
static void ff_bone_right(s32 *m, const s32 *b)
{
   s32 n[9], q[9], size[3];
   u32 i, j, k;
   for (j = 0; j < 3; j++)
      size[j] = b[j] * b[j] + b[j + 3] * b[j + 3] + b[j + 6] * b[j + 6];
   for (k = 0; k < 4; k++)
   {
      for (i = 0; i < 3; i++)
      {
         /* (12 bits of fraction, of any size) */
         u32 up = size[i] < 1 << 18 ? 12 : size[i] < 1 << 24 ? 6 : 0;
         s32 d  = size[i] >> (12 - up);
         if (!d)
            return;
         for (j = 0; j < 3; j++)
            q[i * 3 + j] = (m[i] * m[j] + m[i + 3] * m[j + 3]
                  + m[i + 6] * m[j + 6]) * (1 << up) / d;
      }
      for (i = 0; i < 9; i += 3)
         for (j = 0; j < 3; j++)
            n[i + j] = (3 * m[i + j] - ((m[i] * q[j] + m[i + 1] * q[j + 3]
                        + m[i + 2] * q[j + 6]) >> 12)) >> 1;
      for (i = 0; i < 9; i++)
         m[i] = n[i];
   }
}

/* How far a bone is turned from a to b: three times trace(A'B), which with
 * no turn is the squares of all the elements of both, kept in size, and with
 * one of n degrees (1 + 2 cos n) / 3 of that, whatever the size the model is
 * drawn at. (A quarter of it each way in the sums, for the largest to fit) */
static s32 ff_bone_turn(const s32 *a, const s32 *b, s32 *size)
{
   u32 j;
   s32 dot = 0, sum = 0;
   for (j = 0; j < 5; j++)
   {
      s32 v = a[j], w = b[j];
      s32 x = (short)v >> 2, y = (short)w >> 2;
      dot += x * y;
      sum += x * x + y * y;
      if (j == 4)
         break;
      x    = v >> 18;
      y    = w >> 18;
      dot += x * y;
      sum += x * x + y * y;
   }
   *size = sum;
   return dot * 3;
}

/* went: how far the first bone went in the tick before */
static void ff_bones_how(unsigned char *how, const s32 *a, const s32 *b,
      u32 words, const s32 *went)
{
   u32 i, j, far = 0, away = 0, cut = 0;
   for (i = 0; i < words && !cut; i += 8)
   {
      s32 d[3], turn, size;
      for (j = 0; j < 3; j++)
         d[j] = b[i + 5 + j] - a[i + 5 + j];
      cut   = fb_far(d, fb_none, FF_CUT_BONE) && fb_far(d, went, FF_ON_BONE);
      away |= fb_far(d, fb_none, FF_CUT_POSE);
      turn  = ff_bone_turn(a + i, b + i, &size);
      far  |= turn < 0;
      /* Halfway between two rotations far apart is a matrix near nothing,
       * which the model's drawing blows up. From 45 degrees on what is
       * between them is put right. Where a bone is turned more than 120,
       * all that are more than 60 are this tick's: with some of a body
       * turned round between and some not it comes apart */
      how[i / 8] = (turn < size + (size >> 4) * 3 ? FF_BONE_RIGHT : 0)
         | (turn < size ? FF_BONE_ITS : 0);
   }
   /* (far and away: another pose, not a move) */
   cut |= far && away;
   for (i = 0; i < words / 8; i++)
      how[i] = cut || (far && (how[i] & FF_BONE_ITS)) ? FF_BONE_ITS
         : how[i] & FF_BONE_RIGHT;
}

static void ff_bones_put(u32 *bones, const s32 *a, const s32 *b, u32 words,
      u32 frac, const unsigned char *how)
{
   u32 i, j;
   for (i = 0; i < words; i += 8, bones += 8, a += 8, b += 8)
   {
      u32 way = *how++;
      if (way == FF_BONE_ITS || frac == 4096)
      {
         for (j = 0; j < 8; j++)
            bones[j] = (u32)b[j];
         continue;
      }
      for (j = 0; j < 5; j++)
      {
         s32 v = a[j], w = b[j];
         if (v != w)
         {
            u32 lo = (u32)fb_lerp((short)v, (short)w, frac) & 0xffff;
            w = (s32)(lo | (j == 4 ? (u32)w & 0xffff0000u
                     : (u32)fb_lerp(v >> 16, w >> 16, frac) << 16));
         }
         bones[j] = (u32)w;
      }
      for (; j < 8; j++)
         bones[j] = (u32)fb_lerp(a[j], b[j], frac);
      if (way == FF_BONE_RIGHT)
      {
         s32 m[9], n[9];
         for (j = 0; j < 9; j++)
         {
            m[j] = (short)(j & 1 ? bones[j / 2] >> 16 : bones[j / 2]);
            n[j] = (short)(j & 1 ? b[j / 2] >> 16 : b[j / 2]);
         }
         ff_bone_right(m, n);
         for (j = 0; j < 4; j++)
            bones[j] = ((u32)m[j * 2 + 1] << 16) | ((u32)m[j * 2] & 0xffff);
         bones[4] = (bones[4] & 0xffff0000u) | ((u32)m[8] & 0xffff);
      }
   }
}

#endif
