/* ppm_near: two binary PPM pictures of one size, compared with a bound.
 *   ppm_near a.ppm b.ppm max_pixels max_delta
 * Prints how many pixels differ and by how much at most (of 255, in any
 * channel); exits 0 when no more than max_pixels differ and none by more
 * than max_delta. tools/d3dhost/core.sh uses it for the lanes whose
 * arithmetic a driver may round either way. C89. */
#include <stdio.h>
#include <stdlib.h>

static unsigned char *ppm_near_read(const char *path, unsigned *w, unsigned *h)
{
   FILE *f = fopen(path, "rb");
   unsigned maxv = 0;
   unsigned char *px;
   size_t bytes;
   if (!f || fscanf(f, "P6 %u %u %u", w, h, &maxv) != 3 || maxv != 255 || fgetc(f) == EOF)
   {
      fprintf(stderr, "ppm_near: cannot read %s\n", path);
      exit(2);
   }
   bytes = (size_t)*w * *h * 3;
   px = (unsigned char *)malloc(bytes ? bytes : 1);
   if (!px || fread(px, 1, bytes, f) != bytes)
   {
      fprintf(stderr, "ppm_near: %s is cut short\n", path);
      exit(2);
   }
   fclose(f);
   return px;
}

int main(int argc, char **argv)
{
   unsigned wa, ha, wb, hb, max_delta = 0;
   unsigned long pixels = 0, i, total;
   unsigned char *a, *b;
   if (argc != 5)
   {
      fprintf(stderr, "usage: ppm_near a.ppm b.ppm max_pixels max_delta\n");
      return 2;
   }
   a = ppm_near_read(argv[1], &wa, &ha);
   b = ppm_near_read(argv[2], &wb, &hb);
   if (wa != wb || ha != hb)
   {
      printf("sizes differ (%ux%u, %ux%u)\n", wa, ha, wb, hb);
      return 1;
   }
   total = (unsigned long)wa * ha;
   for (i = 0; i < total; i++)
   {
      unsigned k, differs = 0;
      for (k = 0; k < 3; k++)
      {
         int d = (int)a[i * 3 + k] - (int)b[i * 3 + k];
         if (d < 0)
            d = -d;
         if (d)
            differs = 1;
         if ((unsigned)d > max_delta)
            max_delta = (unsigned)d;
      }
      pixels += differs;
   }
   printf("%lu of %lu pixels differ, by at most %u of 255\n", pixels, total, max_delta);
   return (pixels <= strtoul(argv[3], NULL, 10) && max_delta <= strtoul(argv[4], NULL, 10)) ? 0 : 1;
}
