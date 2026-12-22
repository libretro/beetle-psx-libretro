/* ppm_scaled: is one picture another shown larger?
 *
 *   ppm_scaled ref.ppm test.ppm scale [expand|exact [bound [pixels]]]
 *
 * test must be ref with every pixel repeated scale times each way. With
 * "expand", ref's channels are five bits in the top of a byte (c << 3, as
 * the software renderer writes a 15 bit pixel) and test's are the same
 * five bits spread over the byte (c << 3 | c >> 2, as a GPU reads them).
 * With a bound, a channel may be that far off (of 255): a pixel further
 * off than that differs.
 * With a number of pixels, that many may differ.
 * Prints how many pixels differ and exits 1 if any does. C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *read_ppm(const char *path, unsigned *w, unsigned *h)
{
   FILE *f = fopen(path, "rb");
   unsigned char *p;
   unsigned max;
   if (!f || fscanf(f, "P6 %u %u %u", w, h, &max) != 3 || max != 255 || fgetc(f) == EOF)
   {
      fprintf(stderr, "ppm_scaled: %s is not a PPM\n", path);
      exit(2);
   }
   p = (unsigned char *)malloc((size_t)*w * *h * 3);
   if (!p || fread(p, 3, (size_t)*w * *h, f) != (size_t)*w * *h)
   {
      fprintf(stderr, "ppm_scaled: %s is cut short\n", path);
      exit(2);
   }
   fclose(f);
   return p;
}

int main(int argc, char **argv)
{
   unsigned rw, rh, tw, th, scale, x, y, c, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
   unsigned long differ = 0;
   unsigned char *ref, *test;
   unsigned long inexact = 0;
   unsigned long allowed;
   int expand, bound, furthest = 0;
   if (argc < 4)
   {
      fprintf(stderr, "usage: %s ref.ppm test.ppm scale [expand|exact [bound [pixels]]]\n", argv[0]);
      return 2;
   }
   ref    = read_ppm(argv[1], &rw, &rh);
   test   = read_ppm(argv[2], &tw, &th);
   scale  = (unsigned)atoi(argv[3]);
   expand = argc > 4 && !strcmp(argv[4], "expand");
   bound  = argc > 5 ? atoi(argv[5]) : 0;
   allowed = argc > 6 ? strtoul(argv[6], NULL, 10) : 0;
   if (!scale || tw != rw * scale || th != rh * scale)
   {
      printf("%ux%u is not %ux%u at %ux\n", tw, th, rw, rh, scale);
      return 1;
   }
   for (y = 0; y < th; y++)
      for (x = 0; x < tw; x++)
      {
         const unsigned char *r = ref + ((size_t)(y / scale) * rw + x / scale) * 3;
         const unsigned char *t = test + ((size_t)y * tw + x) * 3;
         int same = 1, off = 0;
         for (c = 0; c < 3; c++)
         {
            const int d = (int)t[c] - (int)(expand ? (unsigned char)(r[c] | (r[c] >> 5)) : r[c]);
            if ((d < 0 ? -d : d) > off)
               off = d < 0 ? -d : d;
         }
         if (off > bound)
            same = 0;
         else if (off)
         {
            inexact++;
            if (off > furthest)
               furthest = off;
         }
         if (same)
            continue;
         if (!differ)
         {
            x0 = x1 = x;
            y0 = y1 = y;
            printf("first at (%u,%u): %u,%u,%u for %u,%u,%u\n", x, y, t[0], t[1], t[2], r[0], r[1], r[2]);
         }
         if (x < x0) x0 = x;
         if (x > x1) x1 = x;
         if (y < y0) y0 = y;
         if (y > y1) y1 = y;
         differ++;
      }
   if (differ)
      printf("%lu pixels differ, within (%u,%u)-(%u,%u)\n", differ, x0, y0, x1, y1);
   else if (bound)
      printf("%lu pixels off by at most %d of 255\n", inexact, furthest);
   return differ > allowed ? 1 : 0;
}
