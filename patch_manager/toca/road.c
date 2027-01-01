#include "race.h"

/* The track loader divides the rotation by eight towards zero, but
 * the translation was computed before that division. Use the rotation
 * the GTE will actually load. The camera position is in 1/2048 of a
 * track vertex unit and the GTE rotation has twelve fractional bits. */
static void project_origin(int *matrix, unsigned camera, unsigned view,
      volatile int *fraction, int marks)
{
   const int *position = (const int *)(camera + 0x98);
   int offset[3];
   unsigned row;

   fraction[3] = 0;
   if (!camera || (camera & 3) || (camera & 0x1fffffff) > 0x200000 - 0xa4 ||
         view != 0x800dd128 || !SINGLE)
      return;

   for (row = 0; row < 3; row++)
   {
      const int *axis = matrix + row * 3;
      long long dot = (long long)(short)(axis[0] / 8) * position[0]
                    + (long long)(short)(axis[1] / 8) * position[1]
                    + (long long)(short)(axis[2] / 8) * position[2];
      int origin = (int)((0x400000 - dot) >> 23);

      /* The loader divides the translation by 256. Use the original
       * matrix if any axis would exceed its input range. */
      if (origin < -0x800000 || origin > 0x7fffff)
         return;
      offset[row] = origin * 256;

      /* Skid marks are drawn before the road. Keep their original
       * translation for sorting and include its rounding error in
       * the correction applied to the projected corners. */
      if (marks)
      {
         int loaded = matrix[9 + row] / 256;
         if (loaded - origin < -32 || loaded - origin > 32)
            return;
         origin = loaded;
      }
      fraction[row] = (int)((-dot - (long long)origin * 0x800000 + 1024) >> 11);
   }

   if (!marks)
      for (row = 0; row < 3; row++)
         matrix[9 + row] = offset[row];
   fraction[3] = 1;
}

void track_origin(int *matrix, unsigned camera, unsigned view)
{
   project_origin(matrix, camera, view, (volatile int *)0x8080c030, 0);
}

void mark_origin(int *matrix, unsigned camera, unsigned view)
{
   project_origin(matrix, camera, view, (volatile int *)0x8080c04c, 1);
}
