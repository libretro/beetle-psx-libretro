/* raw10_near: two frames of 10-bit texels (R10G10B10A2, red in the low
 * bits, four bytes a texel, rows without padding), compared with a bound.
 *   raw10_near vulkan.raw d3d.raw max_texels max_delta
 * The second file is the frame; the first may run on past it (vkhost
 * writes its whole readback buffer). Prints how many texels differ and by
 * how much at most (of 1023, in a colour channel; the two alpha bits must
 * be the same); exits 0 when no more than max_texels differ and none by
 * more than max_delta. tools/d3dhost/core.sh uses it for the HDR lanes.
 * C89. */
#include <stdio.h>
#include <stdlib.h>

static unsigned char *raw10_near_read(const char *path, size_t *bytes)
{
   FILE *f = fopen(path, "rb");
   unsigned char *data;
   long size;
   if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
   {
      fprintf(stderr, "raw10_near: cannot read %s\n", path);
      exit(2);
   }
   data = (unsigned char *)malloc(size ? (size_t)size : 1);
   if (!data || fread(data, 1, (size_t)size, f) != (size_t)size)
   {
      fprintf(stderr, "raw10_near: %s is cut short\n", path);
      exit(2);
   }
   fclose(f);
   *bytes = (size_t)size;
   return data;
}

int main(int argc, char **argv)
{
   size_t bytes_a = 0, bytes_b = 0, i, texels;
   unsigned long differ = 0, max_texels, max_delta, worst = 0;
   int alpha = 0;
   unsigned char *a, *b;
   if (argc != 5)
   {
      fprintf(stderr, "usage: raw10_near vulkan.raw d3d.raw max_texels max_delta\n");
      return 2;
   }
   a = raw10_near_read(argv[1], &bytes_a);
   b = raw10_near_read(argv[2], &bytes_b);
   max_texels = strtoul(argv[3], NULL, 10);
   max_delta  = strtoul(argv[4], NULL, 10);
   if (!bytes_b || (bytes_b & 3) || bytes_a < bytes_b)
   {
      fprintf(stderr, "raw10_near: %lu and %lu bytes are not two frames of one size\n",
            (unsigned long)bytes_a, (unsigned long)bytes_b);
      return 2;
   }
   texels = bytes_b / 4;
   for (i = 0; i < texels; i++)
   {
      const unsigned long ta = (unsigned long)a[4 * i] | ((unsigned long)a[4 * i + 1] << 8) |
         ((unsigned long)a[4 * i + 2] << 16) | ((unsigned long)a[4 * i + 3] << 24);
      const unsigned long tb = (unsigned long)b[4 * i] | ((unsigned long)b[4 * i + 1] << 8) |
         ((unsigned long)b[4 * i + 2] << 16) | ((unsigned long)b[4 * i + 3] << 24);
      unsigned shift;
      if (ta == tb)
         continue;
      differ++;
      if ((ta >> 30) != (tb >> 30))
         alpha = 1;
      for (shift = 0; shift < 30; shift += 10)
      {
         const long ca = (long)((ta >> shift) & 1023), cb = (long)((tb >> shift) & 1023);
         const unsigned long d = (unsigned long)(ca > cb ? ca - cb : cb - ca);
         if (d > worst)
            worst = d;
      }
   }
   printf("%lu of %lu texels differ, by at most %lu of 1023%s\n", differ, (unsigned long)texels,
         worst, alpha ? ", and in alpha" : "");
   free(a);
   free(b);
   return (differ <= max_texels && worst <= max_delta && !alpha) ? 0 : 1;
}
