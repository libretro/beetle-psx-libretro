/* ops_cmp: compares two 64x64 R32 images row by row (tools/d3dhost/ops.sh):
 * rows below 45 bit for bit, rows from 45 on as floats within a part in
 * 100000 (of the value, or of 0.01 for values smaller than that).
 *   ops_cmp <reference.raw> <test.raw>          C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
   static unsigned a[64 * 64], b[64 * 64];
   FILE *fa, *fb;
   unsigned x, y, bad = 0;
   if (argc != 3 || !(fa = fopen(argv[1], "rb")) || !(fb = fopen(argv[2], "rb")))
      return 2;
   if (fread(a, 4, 64 * 64, fa) != 64 * 64 || fread(b, 4, 64 * 64, fb) != 64 * 64)
      return 2;
   for (y = 0; y < 64; y++)
   {
      unsigned row_bad = 0, fx = 0;
      for (x = 0; x < 64; x++)
      {
         unsigned u = a[y * 64 + x], v = b[y * 64 + x];
         int differ = u != v;
         if (differ && y >= 45)
         {
            float fu, fv, d, m;
            memcpy(&fu, &u, 4);
            memcpy(&fv, &v, 4);
            d = fu > fv ? fu - fv : fv - fu;
            m = fu < 0.0f ? -fu : fu;
            if (m < 0.01f)
               m = 0.01f;
            differ = !(d <= m * 1e-5f);
         }
         if (differ)
         {
            if (!row_bad)
               fx = x;
            row_bad++;
         }
      }
      if (row_bad)
      {
         printf("row %u: %u of 64 differ (x=%u: %08x, got %08x)\n", y, row_bad, fx,
               a[y * 64 + fx], b[y * 64 + fx]);
         bad++;
      }
   }
   printf("%u rows differ\n", bad);
   return bad ? 1 : 0;
}
