#ifndef PATCH_MANAGER_TOCA_PROJECTION_H
#define PATCH_MANAGER_TOCA_PROJECTION_H

/* One camera and one current object per scene walk. Store the matrices
 * with the interrupted draw in patch RAM. Each row has three signed Q24
 * coefficients and a signed 64-bit Q24 translation, low word first.
 * A valid word precedes each matrix. Offsets are relative to race_view. */
#define TOCA_WORLD 31u
#define TOCA_OBJECT (TOCA_WORLD + 16)
#define TOCA_SHADOW (TOCA_OBJECT + 16)
#define TOCA_SPRITE (TOCA_SHADOW + 21)
#define TOCA_CONTACT (TOCA_SPRITE + 1)
#define TOCA_VIEW_WORDS (TOCA_CONTACT + 2)
#define TOCA_SCALE 16777216.0

static INLINE double toca_dot(const uint32_t *row, double x, double y, double z)
{
   return ((int32_t)row[0] * x + (int32_t)row[1] * y +
         (int32_t)row[2] * z) / TOCA_SCALE;
}

static INLINE double toca_translation(const uint32_t *row)
{
   return (int32_t)row[4] * 256.0 + row[3] / TOCA_SCALE;
}

/* Both the GTE shadow and the near clipper must use the same transform
 * and the same final float division on a shared corner. */
static INLINE void toca_transform(const uint32_t *matrix, double x,
      double y, double z, int sky, double pos[3])
{
   unsigned i;
   for (i = 0; i < 3; i++)
   {
      const uint32_t *row = matrix + 1 + 5 * i;
      pos[i] = toca_dot(row, x, y, z) + (sky ? 0.0 : toca_translation(row));
   }
}

#endif
