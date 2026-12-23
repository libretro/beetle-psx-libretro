/* Is a frame of gen_keep_exe.py's "magnified" filtered as it should be?
 *
 * Works out every pixel of the picture from the noise the content uploads:
 * the texels around the place a pixel takes its texture from, a native
 * pixel's top left corner having the coordinate the GPU gives it and a
 * texel's middle being at a whole number, weighted by how near they are; a
 * word of nought is not drawn and has no part in the colour, and where
 * less than half is drawn the grey behind is seen. SABR, xBR and JINC2 are
 * the OpenGL and Vulkan renderers' (rhi/shaders_vulkan/vram.h), worked out
 * anew here with the places as above; where one of the choices they make
 * is so close that a float may make the other, either will do. A channel
 * may be one of its 32 steps off. The sprite, one to one, is the texels
 * themselves.
 *
 *   filter_model frame.ppm scale bilinear|3-point|nearest|SABR|xBR|JINC2
 * C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* A texel's red, green and blue, nought to one, and how much of it is drawn */
struct color { double c[4]; };

static unsigned short page_words[256 * 256], clut4_words[16], clut8_words[256];
static const unsigned short few_words[16] = {
   0, 0, 0, 0x03ff, 0x03ff, 0x03ff, 0x03ff, 0x03ff, 0x03ff,
   0x7c1f, 0x7c1f, 0x7c1f, 0x7c1f, 0x7c1f, 0x9084, 0x9084
};

/* The square being looked at: its texture's depth (3: 4 bits, by the CLUT
 * of few colours) and the texels it may use */
static int tex_depth, limit_u0, limit_v0, limit_u1, limit_v1;

static void make_noise(unsigned short *to, int count, unsigned long state)
{
   int i;
   for (i = 0; i < count; i += 2)
   {
      state ^= (state << 13) & 0xfffffffful;
      state ^= state >> 17;
      state ^= (state << 5) & 0xfffffffful;
      to[i]     = (unsigned short)(state & 0xffff);
      to[i + 1] = (unsigned short)(state >> 16);
   }
}

static unsigned word_at(int u, int v)
{
   unsigned word;
   u = u < limit_u0 ? limit_u0 : u > limit_u1 ? limit_u1 : u;
   v = v < limit_v0 ? limit_v0 : v > limit_v1 ? limit_v1 : v;
   if (tex_depth == 2)
      return page_words[v * 256 + u];
   if (tex_depth == 1)
      return clut8_words[(page_words[v * 256 + (u >> 1)] >> (8 * (u & 1))) & 255];
   word = (page_words[v * 256 + (u >> 2)] >> (4 * (u & 3))) & 15;
   return tex_depth == 3 ? few_words[word] : clut4_words[word];
}

static struct color color_at(int u, int v)
{
   const unsigned word = word_at(u, v);
   struct color k;
   k.c[0] = (word & 31) / 31.0;
   k.c[1] = ((word >> 5) & 31) / 31.0;
   k.c[2] = ((word >> 10) & 31) / 31.0;
   k.c[3] = word ? 1.0 : 0.0;
   return k;
}

static int same(const struct color *a, const struct color *b)
{
   return a->c[0] == b->c[0] && a->c[1] == b->c[1] && a->c[2] == b->c[2] && a->c[3] == b->c[3];
}

static struct color blend(struct color a, const struct color *b, double m)
{
   int i;
   for (i = 0; i < 4; i++)
      a.c[i] += (b->c[i] - a.c[i]) * m;
   return a;
}

static double smooth(double from, double to, double x)
{
   x = (x - from) / (to - from);
   x = x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x;
   return x * x * (3.0 - 2.0 * x);
}

/* The choices too close to call, in the order they are come to, and what
 * each is taken for this time */
#define MAX_CHOICES 64
static int choices[MAX_CHOICES], n_choices, n_taken;

static int less(double a, double b)
{
   if (fabs(a - b) >= 2e-5)
      return a < b;
   if (n_taken == MAX_CHOICES)
      return a < b;
   if (n_taken == n_choices)
      choices[n_choices++] = 0;
   return choices[n_taken++];
}

/* The next way to make them; 0 when all were gone through */
static int next_way(void)
{
   n_choices = n_taken;
   while (n_choices && choices[n_choices - 1])
      n_choices--;
   if (!n_choices)
      return 0;
   choices[n_choices - 1] = 1;
   return 1;
}

/* ---- SABR ---- */

static double brightness(const struct color *k)
{
   return 0.21 * k->c[0] + 0.72 * k->c[1] + 0.07 * k->c[2];
}

static double color_apart(const struct color *a, const struct color *b)
{
   return fabs(a->c[0] - b->c[0]) + fabs(a->c[1] - b->c[1]) + fabs(a->c[2] - b->c[2]);
}

static struct color sabr(double tu, double tv)
{
   const int    bu = (int)floor(tu + 0.5), bv = (int)floor(tv + 0.5);
   const double x = tu + 0.5 - bu, y = tv + 0.5 - bv;
   const struct color here = color_at(bu, bv);
   /* below, to the right, above, to the left, and below again: the corner
    * between each and the next */
   struct color beside[5], corner[4], one = here, two = here;
   double into[4], apart[5];
   int    i;
   beside[0] = color_at(bu, bv + 1);
   beside[1] = color_at(bu + 1, bv);
   beside[2] = color_at(bu, bv - 1);
   beside[3] = color_at(bu - 1, bv);
   beside[4] = beside[0];
   into[0]   = smooth(1.1, 1.9, y + x);
   into[1]   = smooth(0.1, 0.9, x - y);
   into[2]   = smooth(-0.9, -0.1, -y - x);
   into[3]   = smooth(0.1, 0.9, y - x);
   for (i = 0; i < 5; i++)
      apart[i] = fabs(brightness(&here) - brightness(&beside[i]));
   for (i = 0; i < 4; i++)
      corner[i] = beside[less(apart[i + 1], apart[i]) ? i + 1 : i];
   for (i = 0; i < 4; i++)
      one = blend(one, &corner[i], into[i]);
   for (i = 3; i >= 0; i--)
      two = blend(two, &corner[i], into[i]);
   return less(color_apart(&here, &two), color_apart(&here, &one)) ? one : two;
}

/* ---- xBR ---- */

static int xbr_u, xbr_v;

/* A texel of the block around, turned @turns quarters to the right. The
 * outer ones have the mask bit where the inner have whether they are drawn. */
static struct color turned(int turns, int x, int y)
{
   struct color k;
   while (turns--)
   {
      const int was = x;
      x = -y;
      y = was;
   }
   k = color_at(xbr_u + x, xbr_v + y);
   if (x < -1 || x > 1 || y < -1 || y > 1)
      k.c[3] = (double)(word_at(xbr_u + x, xbr_v + y) >> 15);
   return k;
}

static double seen_apart(struct color a, struct color b)
{
   const double r = a.c[0] - b.c[0], g = a.c[1] - b.c[1], bl = a.c[2] - b.c[2];
   const double luma = 0.2627 * r + 0.6780 * g + 0.0593 * bl + 0.5 * (a.c[3] - b.c[3]);
   const double cb = 0.5 / (1.0 - 0.0593) * (bl - luma), cr = 0.5 / (1.0 - 0.2627) * (r - luma);
   return sqrt(luma * luma + cb * cb + cr * cr);
}

static int alike(struct color a, struct color b)
{
   return less(seen_apart(a, b), 0.1176470588235294);
}

static struct color xbr(double tu, double tv)
{
   static const int order[4] = { 0, 1, 3, 2 };
   int kind[4], n, i;
   struct color result;
   xbr_u = (int)floor(tu + 0.5);
   xbr_v = (int)floor(tv + 0.5);
   /* Each corner is worked out as the bottom right one of
    *    A B C
    *    D E F
    *    G H I  turned */
   for (n = 0; n < 4; n++)
   {
      const struct color B = turned(n, 0, -1), C = turned(n, 1, -1), D = turned(n, -1, 0), E = turned(n, 0, 0);
      const struct color F = turned(n, 1, 0), G = turned(n, -1, 1), H = turned(n, 0, 1), I = turned(n, 1, 1);
      const double across = seen_apart(G, E) + seen_apart(E, C) + seen_apart(turned(n, 0, 2), I)
            + seen_apart(I, turned(n, 2, 0)) + 4.0 * seen_apart(H, F);
      const double along = seen_apart(D, H) + seen_apart(H, turned(n, 1, 2)) + seen_apart(B, F)
            + seen_apart(F, turned(n, 2, 1)) + 4.0 * seen_apart(E, I);
      kind[n] = 0;
      if (!same(&E, &F) && !same(&E, &H) && less(across, along))
         kind[n] = less(3.6 * across, along) ? 2 : 1;
   }
   result = turned(0, 0, 0);
   for (i = 0; i < 4; i++)
   {
      n = order[i];
      if (kind[n])
      {
         const struct color B = turned(n, 0, -1), C = turned(n, 1, -1), D = turned(n, -1, 0), E = turned(n, 0, 0);
         const struct color F = turned(n, 1, 0), G = turned(n, -1, 1), H = turned(n, 0, 1), I = turned(n, 1, 1);
         const double fg = seen_apart(F, G), hc = seen_apart(H, C);
         /* (of two just as near, the one the renderers take in that corner) */
         const int    f_first = n == 0 || n == 3;
         const struct color first = f_first ? F : H, second = f_first ? H : F;
         const struct color *nearer;
         double down = 1.0 / sqrt(2.0), right = 1.0, up = 1.0, px = tu - xbr_u, py = tv - xbr_v, beyond;
         int    k;
         if (kind[n] == 2 || !(
                  (kind[(n + 3) % 4] && !alike(E, G)) || (kind[(n + 1) % 4] && !alike(E, C))
                  || (alike(G, H) && alike(H, I) && alike(I, F) && alike(F, C) && !alike(E, I))))
         {
            const int shallow = !less(hc, 2.2 * fg) && !same(&E, &G) && !same(&D, &G);
            const int steep   = !less(fg, 2.2 * hc) && !same(&E, &C) && !same(&B, &C);
            down  = shallow ? 0.25 : 0.5;
            right += shallow;
            up    += steep;
         }
         /* (the place, turned back) */
         for (k = 0; k < (4 - n) % 4; k++)
         {
            const double was = px;
            px = -py;
            py = was;
         }
         beyond = (px * up + (py - down) * right) / sqrt(right * right + up * up) * 8.0;
         nearer = less(seen_apart(E, second), seen_apart(E, first)) ? &second : &first;
         result = blend(result, nearer, smooth(-sqrt(2.0) / 2.0, sqrt(2.0) / 2.0, beyond));
      }
   }
   return result;
}

/* ---- JINC2 ---- */

static struct color jinc2(double tu, double tv)
{
   const int bu = (int)floor(tu), bv = (int)floor(tv);
   struct color sum, least, most;
   double total = 0.0;
   int    x, y, i;
   memset(&sum, 0, sizeof(sum));
   for (i = 0; i < 4; i++)
   {
      least.c[i] = 2.0;
      most.c[i]  = -1.0;
   }
   for (y = -1; y < 3; y++)
      for (x = -1; x < 3; x++)
      {
         const double wa = 1.382300768, wb = 2.576105976;
         const double du = tu - bu - x, dv = tv - bv - y, d = sqrt(du * du + dv * dv);
         const double w = d == 0.0 ? wa * wb : sin(d * wa) * sin(d * wb) / (d * d);
         const struct color k = color_at(bu + x, bv + y);
         total += w;
         for (i = 0; i < 4; i++)
         {
            sum.c[i] += w * k.c[i];
            if ((x == 0 || x == 1) && (y == 0 || y == 1))
            {
               if (k.c[i] < least.c[i]) least.c[i] = k.c[i];
               if (k.c[i] > most.c[i])  most.c[i]  = k.c[i];
            }
         }
      }
   for (i = 0; i < 4; i++)
   {
      const double k = sum.c[i] / total;
      const double held = k < least.c[i] ? least.c[i] : k > most.c[i] ? most.c[i] : k;
      sum.c[i] = k + 0.8 * (held - k);
   }
   return sum;
}

/* ---- the others ---- */

static struct color weighted(double tu, double tv, int three)
{
   const int    bu = (int)floor(tu), bv = (int)floor(tv);
   const double fu = tu - bu, fv = tv - bv;
   double w[4];          /* (0,0) (1,0) (0,1) (1,1) */
   struct color sum;
   int i, k;
   if (!three)
   {
      w[0] = (1.0 - fu) * (1.0 - fv);
      w[1] = fu * (1.0 - fv);
      w[2] = (1.0 - fu) * fv;
      w[3] = fu * fv;
   }
   else if (fu + fv <= 1.0)
   {
      /* (the three of the half of the square the place is in) */
      w[0] = 1.0 - fu - fv;
      w[1] = fu;
      w[2] = fv;
      w[3] = 0.0;
   }
   else
   {
      w[0] = 0.0;
      w[1] = 1.0 - fv;
      w[2] = 1.0 - fu;
      w[3] = fu + fv - 1.0;
   }
   memset(&sum, 0, sizeof(sum));
   for (i = 0; i < 4; i++)
   {
      const struct color k4 = color_at(bu + (i & 1), bv + (i >> 1));
      for (k = 0; k < 4; k++)
         sum.c[k] += w[i] * k4.c[k];
   }
   return sum;
}

int main(int argc, char **argv)
{
   static const char *const names[6] = { "nearest", "bilinear", "3-point", "SABR", "xBR", "JINC2" };
   /* where it is, how large, how many texels to a pixel, and its texture */
   static const struct { int x, y; double step; int depth; } squares[5] = {
      { 16, 16, 0.25, 0 }, { 96, 16, 0.25, 1 }, { 176, 16, 0.25, 2 }, { 256, 16, 0.25, 3 }, { 16, 96, 1.0, 2 }
   };
   FILE *f;
   unsigned char *data;
   int  width, height, scale, mode, s, x, y;
   long wrong = 0, checked = 0;

   if (argc != 4)
   {
      fprintf(stderr, "usage: %s frame.ppm scale bilinear|3-point|nearest|SABR|xBR|JINC2\n", argv[0]);
      return 2;
   }
   scale = atoi(argv[2]);
   for (mode = 0; mode < 6 && strcmp(argv[3], names[mode]); mode++)
      ;
   if (mode == 6 || scale < 1)
   {
      fprintf(stderr, "filter_model: no filter %s, or no scale %s\n", argv[3], argv[2]);
      return 2;
   }
   if (!(f = fopen(argv[1], "rb")) || fscanf(f, "P6 %d %d 255", &width, &height) != 2 || fgetc(f) == EOF)
   {
      printf("filter_model: cannot read %s\n", argv[1]);
      return 1;
   }
   if (width != 320 * scale || height != 240 * scale)
   {
      printf("filter_model: %s is %dx%d\n", argv[1], width, height);
      return 1;
   }
   data = (unsigned char *)malloc((size_t)width * (size_t)height * 3);
   if (!data || fread(data, 3, (size_t)width * (size_t)height, f) != (size_t)width * (size_t)height)
   {
      printf("filter_model: %s is cut short\n", argv[1]);
      return 1;
   }
   fclose(f);

   make_noise(page_words, 256 * 256, 0x12345678ul);
   make_noise(clut4_words, 16, 0x3456789Aul);
   clut4_words[0] = 0;
   clut4_words[1] = 0x7fff;
   make_noise(clut8_words, 256, 0x56789ABCul);
   memset(clut8_words, 0, 16 * sizeof(clut8_words[0]));

   for (s = 0; s < 5; s++)
   {
      tex_depth = squares[s].depth;
      limit_u0  = 20;
      limit_v0  = 40;
      limit_u1  = squares[s].step == 1.0 ? 83 : 36;
      limit_v1  = squares[s].step == 1.0 ? 103 : 56;
      for (y = squares[s].y * scale; y < (squares[s].y + 64) * scale; y++)
         for (x = squares[s].x * scale; x < (squares[s].x + 64) * scale; x++)
         {
            const double tu = 20.0 + ((x + 0.5) / scale - 0.5 - squares[s].x) * squares[s].step;
            const double tv = 40.0 + ((y + 0.5) / scale - 0.5 - squares[s].y) * squares[s].step;
            const unsigned char *at = data + ((size_t)y * (size_t)width + (size_t)x) * 3;
            int want[3], fits = 0, either = 0, i;
            n_choices = 0;
            do
            {
               struct color k;
               int off = 0;
               n_taken = 0;
               k = mode == 0 ? color_at((int)floor(tu + 0.5), (int)floor(tv + 0.5))
                 : mode == 3 ? sabr(tu, tv) : mode == 4 ? xbr(tu, tv) : mode == 5 ? jinc2(tu, tv)
                 : weighted(tu, tv, mode == 2);
               if (fabs(k.c[3] - 0.5) < 1e-3)
                  either = 1;               /* (drawn or not) */
               for (i = 0; i < 3; i++)
               {
                  want[i] = 6;
                  if (k.c[3] >= 0.5)
                  {
                     want[i] = (int)floor(k.c[i] / k.c[3] * 31.0 + 1e-3);
                     want[i] = want[i] < 0 ? 0 : want[i] > 31 ? 31 : want[i];
                  }
                  if (abs((at[i] >> 3) - want[i]) > 1)
                     off = 1;
               }
               if (!off)
                  fits = 1;
            } while (!fits && !either && next_way());
            if (either)
               continue;
            checked++;
            if (!fits && !wrong++)
               printf("first at (%d,%d): %d,%d,%d for %d,%d,%d\n", x, y, at[0] >> 3, at[1] >> 3, at[2] >> 3,
                     want[0], want[1], want[2]);
         }
   }
   free(data);
   if (wrong)
   {
      printf("%ld of %ld pixels are not what %s filtering makes\n", wrong, checked, names[mode]);
      return 1;
   }
   printf("%ld pixels as %s filtering makes them\n", checked, names[mode]);
   return 0;
}
