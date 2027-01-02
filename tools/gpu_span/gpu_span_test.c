/* Software rasterizer span lane.
 *
 * The probe EXE sends one fixed GP0 command list through DMA channel 2 in
 * linked-list mode every frame. The list is generated here from a fixed
 * seed and covers what the textured span paths specialise on: 4, 8 and
 * 15 bit textures, raw and modulated texels, flat and Gouraud colour,
 * dithering on and off, colours that make a triangle a simpler one
 * (the same at each vertex, 80h), the four blend modes and opaque, mask set and
 * mask test, and drawing into the texture pages and CLUT rows that later
 * primitives sample, so the texture cache refills from VRAM the frame
 * just changed, with drawing areas that end near a texture page too, and
 * along single rows of a texture, whose cache lines the timing goes through.
 *
 * After FRAMES frames the host hashes native VRAM (the savestate's GPURAM
 * entry) and the last video frame, and compares them with values pinned
 * from the scalar renderer. A vector path that drifts from the scalar
 * one by a single pixel changes the hash. It also hashes main RAM, where
 * the probe counts how long it waited for the GPU each frame: that hash is
 * the same at every resolution, as emulated GPU timing must be.
 *
 * usage: gpu_span_test <core> <1x|2x|4x|8x|16x> [deinterlacer|moves|along]
 * With a deinterlacer's name the picture is an interlaced one of 480 lines
 * and one of 240 by turns, changing while the list is drawn,
 * and the list ends with polygons that skip the lines of the field shown.
 * With "moves" the list is another: copies in VRAM, uploads to it and lines,
 * over each other, past the ends of VRAM and under the mask test. After it
 * the probe has some of VRAM read into main RAM by DMA.
 * With "along" it is one of textured quads that step a texel a pixel.
 * Runs in the current directory: it writes the probe EXE and an all-zero
 * BIOS image there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "libretro.h"

#define PROBE_PATH  "gpu_span_probe.exe"
/* An all-zero kernel: the CPU runs straight to the EXE loader's patch */
#define BIOS_PATH   "scph5501.bin"
#define FRAMES      24
#define LIST_ADDR   0x80020000u
#define LIST_MAX    (64 * 1024)        /* words */
#define PRIMS       360
#define PLAIN_PRIMS 240
#define AREA_PRIMS  400
#define ROW_PRIMS   500
#define MOVE_PRIMS  500

#ifdef _WIN32
typedef HMODULE core_handle;
typedef FARPROC core_proc;
#define CORE_OPEN(p)    LoadLibraryA(p)
#define CORE_SYM(h, n)  GetProcAddress((h), (n))
#define CORE_CLOSE(h)   FreeLibrary(h)
#else
typedef void *core_handle;
typedef void *core_proc;
#define CORE_OPEN(p)    dlopen((p), RTLD_NOW | RTLD_LOCAL)
#define CORE_SYM(h, n)  dlsym((h), (n))
#define CORE_CLOSE(h)   dlclose(h)
#endif

/* Copied, not cast: ISO C has no conversion between object and
 * function pointers */
static int core_sym(core_handle core, const char *name, void *fn, size_t size)
{
   core_proc p = CORE_SYM(core, name);
   if (!p || size != sizeof(p))
   {
      fprintf(stderr, "missing %s\n", name);
      return 0;
   }
   memcpy(fn, &p, size);
   return 1;
}

struct pinned
{
   const char *res;
   const char *deinterlacer;
   uint32_t    vram;
   uint32_t    video;
   uint32_t    ram;
};

/* Main RAM after FRAMES frames, the same at every internal resolution and
 * with every deinterlacer: the probe counts its waits for the GPU's DMA into
 * RAM, and emulated GPU timing depends on neither (with the deinterlacer
 * off the lines the hardware skips are drawn, and take no time). */
#define PINNED_RAM       0x5c73d533u
#define PINNED_RAM_INTER 0x3000dfa8u
#define PINNED_RAM_MOVES 0x2801f519u
#define PINNED_RAM_ALONG 0xae901664u

/* From the scalar renderer (an ARMv7 build without NEON), FRAMES frames. */
static const struct pinned pins[] =
{
   { "1x", NULL, 0x017fd5fbu, 0xde0df6d5u, PINNED_RAM },
   { "2x", NULL, 0xa14e7bedu, 0xd3c25a6du, PINNED_RAM },
   { "4x", NULL, 0x01939ea6u, 0x370eef0du, PINNED_RAM },
   { "8x", NULL, 0xd82a8276u, 0xb96ee355u, PINNED_RAM },
   { "16x", NULL, 0xdd6a1a34u, 0xb51933fdu, PINNED_RAM },
   { "1x", "weave", 0x86860ddbu, 0x39607d35u, PINNED_RAM_INTER },
   { "2x", "weave", 0x8b7a7b10u, 0xeeababc5u, PINNED_RAM_INTER },
   { "1x", "off",   0xee1ee741u, 0x7c385525u, PINNED_RAM_INTER },
   { "2x", "off",   0x8d1ccc08u, 0xf72d2e75u, PINNED_RAM_INTER },
   /* (from a renderer that moved each pixel by itself) */
   { "1x", "moves", 0xc521cd5cu, 0x34f08e55u, PINNED_RAM_MOVES },
   { "2x", "moves", 0xc521cd5cu, 0x96988d45u, PINNED_RAM_MOVES },
   { "4x", "moves", 0xc521cd5cu, 0x18dc6bc5u, PINNED_RAM_MOVES },
   { "8x", "moves", 0xc521cd5cu, 0x55322dc5u, PINNED_RAM_MOVES },
   { "1x", "along", 0xd46a0119u, 0xde9217d5u, PINNED_RAM_ALONG },
   { "2x", "along", 0x7353fd39u, 0x5e74b9cdu, PINNED_RAM_ALONG },
   { "4x", "along", 0x99cf3351u, 0xa27ed96du, PINNED_RAM_ALONG },
   { "16x", "moves", 0xc521cd5cu, 0xd3cd7dc5u, PINNED_RAM_MOVES }
};


static const char *resolution = "1x";
/* A 480-line interlaced picture now and then: its deinterlacer, or NULL */
static const char *interlaced;
static int         moves;
static int         along;
static uint32_t    video_hash;

/* --- probe EXE ------------------------------------------------------ */

static uint32_t rng_state = 0x1031BEE7u;
static uint32_t rnd(uint32_t n)
{
   rng_state ^= rng_state << 13;
   rng_state ^= rng_state >> 17;
   rng_state ^= rng_state << 5;
   return n ? rng_state % n : rng_state;
}

static uint32_t list[LIST_MAX];
static size_t   list_len;
static size_t   last_node;

/* One linked-list node per command; the header is patched to point to
 * the next node when that one starts. */
static void node(const uint32_t *w, unsigned n)
{
   unsigned i;
   if (list_len + 1 + n > LIST_MAX)
      return;
   if (list_len)
      list[last_node] = (list[last_node] & 0xFF000000u)
         | ((LIST_ADDR + (uint32_t)list_len * 4) & 0xFFFFFFu);
   last_node = list_len;
   list[list_len++] = ((uint32_t)n << 24) | 0xFFFFFFu;
   for (i = 0; i < n; i++)
      list[list_len++] = w[i];
}

/* Every rnd() call is a statement of its own: C leaves the order of calls
 * within one expression unspecified, and compilers for different targets
 * pick different orders, which would change the command list. */
static uint32_t xy(int x, int y) { return ((uint32_t)(y & 0x7FF) << 16) | (uint32_t)(x & 0x7FF); }
static uint32_t rcol(void) { return rnd(0x1000000u); }
static uint32_t pt(int x, int y)
{
   int dx = (int)rnd(181) - 90;
   int dy = (int)rnd(181) - 90;
   return xy(x + dx, y + dy);
}
static uint32_t uv(uint32_t hi)
{
   uint32_t v = rnd(256);
   uint32_t u = rnd(256);
   return (hi << 16) | (v << 8) | u;
}

/* The texel of the page's halfword (x, y), or the page's nearest, du of
 * them and dv rows before it */
static uint32_t texel_at(int x, int y, int du, int dv, uint32_t mode, uint32_t hi)
{
   int u = (x - du) * (int)(4u >> mode);
   int v = y - dv;
   u = u < 0 ? 0 : u > 255 ? 255 : u;
   v = v < 0 ? 0 : v > 255 ? 255 : v;
   return (hi << 16) | ((uint32_t)v << 8) | (uint32_t)u;
}

static void build_list(void)
{
   static const unsigned page_x[4] = { 640, 768, 512, 0 };
   uint32_t w[16];
   uint32_t row;
   unsigned i, n;

   list_len = 0;
   w[0] = 0xE3000000u;                    node(w, 1);   /* draw area 0,0 */
   w[0] = 0xE4000000u | (511u << 10) | 1023u; node(w, 1);
   w[0] = 0xE5000000u;                    node(w, 1);
   w[0] = 0xE2000000u;                    node(w, 1);
   w[0] = 0xE6000000u;                    node(w, 1);
   /* CLUT rows, drawn so they are dirty when first sampled */
   for (i = 0; i < 16; i++)
   {
      w[0] = 0x60000000u | rcol(); w[1] = xy((int)i * 16, 500); w[2] = (1u << 16) | 16u;
      node(w, 3);
   }
   w[0] = 0x02000000u | rcol(); w[1] = xy(0, 501); w[2] = (1u << 16) | 256u; node(w, 3);
   for (i = 0; i < 8; i++)
   {
      w[0] = 0x40000000u | rcol(); w[1] = xy((int)i * 32, 501); w[2] = xy((int)i * 32 + 31, 501);
      node(w, 3);
   }
   /* texture pages, drawn */
   for (i = 0; i < 24; i++)
   {
      int x0, y0, v;
      x0 = 640 + (int)rnd(380);
      y0 = (int)rnd(250);
      w[0] = 0x38000000u | rcol(); w[1] = xy(x0, y0);
      for (v = 0; v < 3; v++)
      {
         int dx, dy;
         w[2 + v * 2] = rcol();
         dx = (int)rnd(120) - 60;
         dy = (int)rnd(60);
         w[3 + v * 2] = xy(x0 + dx, y0 + dy);
      }
      node(w, 8);
   }

   for (i = 0; i < PRIMS; i++)
   {
      int      x, y;
      uint32_t semi, raw, mode, page, clut, k;
      x    = (int)rnd(1024);
      y    = (int)rnd(512);
      semi = rnd(2);
      raw  = rnd(2);
      mode = rnd(3);
      page = page_x[rnd(4)] >> 6;            /* texture page x */
      page |= rnd(2) << 4;                   /* texture page y: 0 or 256 */
      page |= rnd(4) << 5;                   /* semi-transparency mode */
      page |= mode << 7;
      page |= rnd(2) << 9;                   /* dither */
      clut = mode == 1 ? (501u << 6) : (500u << 6);
      k    = rnd(10);
      switch (k)
      {
         case 0: /* textured triangle */
            w[0] = 0x24000000u | (semi << 25) | (raw << 24) | rcol();
            w[1] = pt(x, y); w[2] = uv(clut); w[3] = pt(x, y); w[4] = uv(page);
            w[5] = pt(x, y); w[6] = uv(0);
            n = 7;
            break;
         case 1: /* textured quad */
            w[0] = 0x2C000000u | (semi << 25) | (raw << 24) | rcol();
            w[1] = pt(x, y); w[2] = uv(clut); w[3] = pt(x, y); w[4] = uv(page);
            w[5] = pt(x, y); w[6] = uv(0); w[7] = pt(x, y); w[8] = uv(0);
            n = 9;
            break;
         case 2: /* Gouraud textured triangle */
            w[0] = 0x34000000u | (semi << 25) | rcol();
            w[1] = pt(x, y); w[2] = uv(clut); w[3] = rcol(); w[4] = pt(x, y); w[5] = uv(page);
            w[6] = rcol(); w[7] = pt(x, y); w[8] = uv(0);
            n = 9;
            break;
         case 3: /* Gouraud textured quad */
            w[0] = 0x3C000000u | (semi << 25) | rcol();
            w[1] = pt(x, y); w[2] = uv(clut); w[3] = rcol(); w[4] = pt(x, y); w[5] = uv(page);
            w[6] = rcol(); w[7] = pt(x, y); w[8] = uv(0);
            w[9] = rcol(); w[10] = pt(x, y); w[11] = uv(0);
            n = 12;
            break;
         case 4: /* Gouraud quad: backgrounds, with mask bits from E6 */
            w[0] = 0x38000000u | (semi << 25) | rcol();
            w[1] = pt(x, y); w[2] = rcol(); w[3] = pt(x, y); w[4] = rcol();
            w[5] = pt(x, y); w[6] = rcol(); w[7] = pt(x, y);
            n = 8;
            break;
         case 5: /* flat rectangle */
         {
            uint32_t rh, rw;
            rh = 1 + rnd(120);
            rw = 1 + rnd(200);
            w[0] = 0x60000000u | (semi << 25) | rcol(); w[1] = xy(x, y);
            w[2] = (rh << 16) | rw;
            n = 3;
         }
            break;
         case 6: /* mask set / test */
            w[0] = 0xE6000000u | rnd(4);
            n = 1;
            break;
         case 7: /* a polygon drawn into its own texture page */
         {
            int px;
            uint32_t own;
            px  = (int)page_x[rnd(2)];
            px += (int)rnd(200);
            own = (uint32_t)(px >> 6) | (mode << 7);
            own |= rnd(4) << 5;
            w[0] = 0x2C000000u | (semi << 25) | (raw << 24) | rcol();
            w[1] = pt(px, y & 255); w[2] = uv(clut); w[3] = pt(px, y & 255);
            w[4] = uv(own);
            w[5] = pt(px, y & 255); w[6] = uv(0); w[7] = pt(px, y & 255); w[8] = uv(0);
            n = 9;
            break;
         }
         case 8: /* copy */
         {
            int sx, sy;
            uint32_t cw, ch;
            sx = (int)rnd(1024);
            sy = (int)rnd(512);
            ch = 1 + rnd(64);
            cw = 1 + rnd(64);
            w[0] = 0x80000000u; w[1] = xy(sx, sy); w[2] = xy(x, y);
            w[3] = (ch << 16) | cw;
            n = 4;
            break;
         }
         default: /* long horizontal span */
            w[0] = 0x2C000000u | (semi << 25) | (raw << 24) | rcol();
            w[1] = xy(x, y); w[2] = uv(clut); w[3] = xy(x + 400, y); w[4] = uv(page);
            w[5] = xy(x, y + 6); w[6] = uv(0); w[7] = xy(x + 400, y + 6); w[8] = uv(0);
            n = 9;
            break;
      }
      node(w, n);
   }

   /* One colour at every vertex, or at all but one, and the colour that
    * leaves the texels as they are: Gouraud ones of these are drawn as flat
    * ones, and flat ones as raw ones but for the dither */
   for (i = 0; i < PLAIN_PRIMS; i++)
   {
      int      x, y;
      uint32_t semi, mode, page, clut, k, col, other;
      x     = (int)rnd(1024);
      y     = (int)rnd(512);
      semi  = rnd(2);
      mode  = rnd(3);
      page  = page_x[rnd(4)] >> 6;
      page |= rnd(2) << 4;
      page |= rnd(4) << 5;
      page |= mode << 7;
      /* (a polygon's own page leaves the dither as it is) */
      w[0]  = 0xE1000400u | (rnd(3) ? 0x200u : 0u);
      node(w, 1);
      clut  = mode == 1 ? (501u << 6) : (500u << 6);
      k     = rnd(4);
      col   = rcol();
      if (rnd(3))
         col = 0x808080u;
      other = col;
      if (!rnd(4))
         other ^= 1u << rnd(24);
      if (!rnd(8))
      {
         w[0] = 0xE6000000u | rnd(4);
         node(w, 1);
      }
      if (k < 2)
      {
         w[0] = 0x2C000000u | (semi << 25) | other;
         w[1] = pt(x, y); w[2] = uv(clut); w[3] = pt(x, y); w[4] = uv(page);
         w[5] = pt(x, y); w[6] = uv(0); w[7] = pt(x, y); w[8] = uv(0);
         n = 9;
      }
      else
      {
         w[0] = 0x3C000000u | (semi << 25) | (k == 3 ? other : col);
         w[1] = pt(x, y); w[2] = uv(clut); w[3] = col; w[4] = pt(x, y); w[5] = uv(page);
         w[6] = k == 2 ? other : col; w[7] = pt(x, y); w[8] = uv(0);
         w[9] = col; w[10] = pt(x, y); w[11] = uv(0);
         n = 12;
      }
      node(w, n);
   }

   /* Drawing areas that have some of the texture page in them, by a few
    * pixels or more, or none, and polygons across both: those that read what
    * they draw and those that do not are drawn in different ways */
   for (i = 0; i < AREA_PRIMS; i++)
   {
      int      px, py, x0, y0, x1, y1;
      uint32_t page, mode, clut, semi;
      px   = (int)rnd(15) * 64;
      py   = (int)rnd(2) * 256;
      mode = rnd(3);
      semi = rnd(2);
      /* an edge of it near one of the page's */
      x0   = px + (rnd(2) ? (int)(256u >> (2 - mode)) : 0) + (int)rnd(25) - 12;
      y0   = py + (rnd(2) ? 256 : 0) + (int)rnd(9) - 4;
      x1   = x0 + (int)rnd(120);
      y1   = y0 + (int)rnd(60);
      if (rnd(2))
      {
         const int dx = x1 - x0, dy = y1 - y0;
         x1  = x0;
         y1  = y0;
         x0 -= dx;
         y0 -= dy;
      }
      if (x0 < 0)    x0 = 0;
      if (y0 < 0)    y0 = 0;
      if (x1 < 0)    x1 = 0;
      if (y1 < 0)    y1 = 0;
      if (x1 > 1023) x1 = 1023;
      if (y1 > 511)  y1 = 511;
      w[0] = 0xE3000000u | ((uint32_t)y0 << 10) | (uint32_t)x0; node(w, 1);
      w[0] = 0xE4000000u | ((uint32_t)y1 << 10) | (uint32_t)x1; node(w, 1);
      page  = (uint32_t)(px >> 6) | (uint32_t)(py >> 4) | (mode << 7);
      page |= rnd(4) << 5;
      clut  = mode == 1 ? (501u << 6) : (500u << 6);
      w[0]  = 0x2C000000u | (semi << 25) | rcol();
      if (rnd(3))
      {
         /* each pixel's texel is in one a little before it in the row,
          * which may not be there yet */
         const int du = (int)rnd(48), dv = rnd(4) ? 0 : 1;
         const int l  = x0 - 8, r = x1 + 9, t = y0 - 8, b = y1 + 9;
         w[1] = xy(l, t); w[2] = texel_at(l - px, t - py, du, dv, mode, clut);
         w[3] = xy(r, t); w[4] = texel_at(r - px, t - py, du, dv, mode, page);
         w[5] = xy(l, b); w[6] = texel_at(l - px, b - py, du, dv, mode, 0);
         w[7] = xy(r, b); w[8] = texel_at(r - px, b - py, du, dv, mode, 0);
      }
      else
      {
         w[1] = pt(x0, y0); w[2] = uv(clut); w[3] = pt(x1, y0); w[4] = uv(page);
         w[5] = pt(x0, y1); w[6] = uv(0); w[7] = pt(x1, y1); w[8] = uv(0);
      }
      node(w, 9);
   }
   w[0] = 0xE3000000u; node(w, 1);
   w[0] = 0xE4000000u | (511u << 10) | 1023u; node(w, 1);

   /* Triangles along a row or a few of the texture, thin ones too, whose
    * rows start or end past the vertices' coordinates: from one end of the
    * page to the other or between, either way, with a texture window or
    * none, the same halfwords read at one depth after another, and on a
    * page that goes round the right end of VRAM. Flat ones with no texture,
    * blended or not, are between them. */
   row = 0;
   if (interlaced)
   {
      /* not the lines of the field on show */
      w[0] = 0xE1000000u;
      node(w, 1);
   }
   for (i = 0; i < ROW_PRIMS; i++)
   {
      static const uint32_t ends[4] = { 0, 255, 0, 0 };
      int      x, y, dx, dy;
      uint32_t page, mode, clut, u0, u1, v0, v1, k;
      if (!rnd(6))
      {
         w[0] = 0xE2000000u;
         if (rnd(2))
            w[0] |= rnd(1u << 20);
         node(w, 1);
      }
      x     = (int)rnd(960);
      y     = (int)rnd(440);
      dx    = 1 + (int)rnd(rnd(2) ? 6 : 60);
      dy    = 1 + (int)rnd(40);
      mode  = rnd(3);
      page  = ((rnd(2) ? 640u : 960u) >> 6) | (mode << 7);
      clut  = mode == 1 ? (501u << 6) : (500u << 6);
      k     = rnd(4);
      u0    = k < 2 ? ends[k] : rnd(256);
      k     = rnd(4);
      u1    = k < 2 ? ends[k] : rnd(256);
      if (rnd(2))
      {
         /* a cache line or two, the same ones at every depth */
         u0  = 8u >> mode;
         u1  = u0 + (rnd(24) >> mode);
      }
      if (!rnd(3))
         row = rnd(250);
      v0    = row;
      v1    = rnd(3) ? v0 : v0 + rnd(3);
      w[0]  = 0x24000000u | rcol();
      w[1]  = xy(x, y);                     w[2] = (clut << 16) | (v0 << 8) | u0;
      w[3]  = xy(x + dx, y + (int)rnd(8));  w[4] = (page << 16) | (v1 << 8) | u1;
      w[5]  = xy(x + (int)rnd(12), y + dy); w[6] = (v0 << 8) | (rnd(2) ? u0 : u1);
      node(w, 7);
      if (!rnd(4))
      {
         w[0] = 0x20000000u | (rnd(2) << 25) | rcol();
         w[1] = pt(x, y); w[2] = pt(x, y); w[3] = pt(x, y);
         node(w, 4);
      }
   }
   w[0] = 0xE2000000u; node(w, 1);
   w[0] = 0xE1000400u; node(w, 1);
   w[0] = 0xE6000000u; node(w, 1);
}

/* Textured quads that step a texel a pixel, or a scaled one: as wide as they
 * are in the texture or half that, level or a little aslant */
static void build_along(void)
{
   uint32_t w[256];
   unsigned i, j, n;

   list_len = 0;
   w[0] = 0xE1000600u;                        node(w, 1);
   w[0] = 0xE3000000u;                        node(w, 1);
   w[0] = 0xE4000000u | (511u << 10) | 1023u; node(w, 1);
   w[0] = 0xE5000000u;                        node(w, 1);
   w[0] = 0xE6000000u;                        node(w, 1);
   for (i = 0; i < 16; i++)
   {
      /* noise for texels and colours, some of them 0 */
      w[0] = 0xA0000000u;
      w[1] = ((256u + 16u * i) << 16) | 512u;
      w[2] = (16u << 16) | 256u;
      node(w, 3);
      for (j = 0; j < 2048; j += n)
      {
         for (n = 0; n < 128; n++)
            w[n] = rnd(0) & (rnd(3) ? 0xFFFFFFFFu : 0xFFFF0000u);
         node(w, n);
      }
   }
   for (i = 0; i < 500; i++)
   {
      const int      tw    = 1 + (int)rnd(rnd(2) ? 255 : 40);
      const int      dw    = rnd(3) ? tw : (tw + 1) / 2;
      const int      h     = 1 + (int)rnd(24);
      const int      u     = (int)rnd((uint32_t)(256 - tw));
      const int      v     = (int)rnd(200);
      const int      slope = rnd(3) ? 0 : (int)rnd(5);
      const int      x     = (int)rnd(330) - 30, y = (int)rnd(240) - 10;
      const uint32_t depth = rnd(3);
      const uint32_t page  = 8u | 16u | (rnd(4) << 5) | (depth << 7);
      const uint32_t clut  = (256u + rnd(250)) << 6 | 32u;
      const int      shade = (int)rnd(2);

      if (!rnd(3))
      {
         w[0] = 0xE2000000u | (rnd(4) ? 0 : rnd(0) & 0xFFFFFu);
         node(w, 1);
      }
      if (!rnd(6))
      {
         w[0] = 0xE6000000u | rnd(4);
         node(w, 1);
      }
      n      = 0;
      w[n++] = 0x2C000000u | ((uint32_t)shade << 28) | (rnd(2) << 25)
         | (rnd(2) << 24) | (rnd(3) ? rcol() : 0x808080u);
      for (j = 0; j < 4; j++)
      {
         const int right = (int)(j & 1), down = (int)(j >> 1);
         if (j && shade)
            w[n++] = rcol();
         w[n++] = xy(x + right * dw, y + down * h);
         w[n++] = (uint32_t)(((v + down * h + right * slope) & 255) << 8)
            | (uint32_t)((u + right * tw) & 255)
            | (j == 0 ? clut << 16 : j == 1 ? page << 16 : 0);
      }
      node(w, n);
   }
   w[0] = 0xE2000000u; node(w, 1);
   w[0] = 0xE6000000u; node(w, 1);
}

/* Copies, uploads and lines */
static void build_moves(void)
{
   uint32_t w[256];
   unsigned i, j, n;

   list_len = 0;
   w[0] = 0xE1000600u;                    node(w, 1);   /* dithered */
   w[0] = 0xE3000000u;                    node(w, 1);
   w[0] = 0xE4000000u | (511u << 10) | 1023u; node(w, 1);
   w[0] = 0xE5000000u;                    node(w, 1);
   w[0] = 0xE2000000u;                    node(w, 1);
   for (i = 0; i < MOVE_PRIMS; i++)
   {
      /* most of them on the screen or near it, or near the ends of VRAM */
      int      x = (int)rnd(340), y = (int)rnd(250);
      uint32_t kind = rnd(8);
      if (!rnd(4))
      {
         x = 1024 - (int)rnd(150);
         y = 512 - (int)rnd(40);
      }
      if (!rnd(4))
      {
         w[0] = 0xE6000000u | rnd(4);
         node(w, 1);
      }
      if (!rnd(40))
      {
         /* some of what is there is without the mask bit again */
         w[0] = 0x02000000u | rcol(); w[1] = xy(0, (int)rnd(200));
         w[2] = (60u << 16) | 0x3F0u;
         node(w, 3);
      }
      if (kind < 3)
      {
         const uint32_t cw = 1 + rnd(rnd(4) ? 90 : 700);
         const uint32_t ch = 1 + rnd(30);
         int sx = (int)rnd(1024), sy = (int)rnd(512);
         if (rnd(2))
         {
            /* over itself, a little to any side */
            sx = x + (int)rnd(41) - 20;
            sy = y + (int)rnd(3) - 1;
         }
         w[0] = 0x80000000u;
         w[1] = ((uint32_t)(sy & 511) << 16) | (uint32_t)(sx & 1023);
         w[2] = ((uint32_t)(y & 511) << 16) | (uint32_t)(x & 1023);
         w[3] = (ch << 16) | cw;
         node(w, 4);
      }
      else if (kind < 6)
      {
         /* in nodes that end anywhere in a row */
         const uint32_t tw    = 1 + rnd(rnd(3) ? 20 : 300);
         const uint32_t th    = 1 + rnd(tw > 40 ? 3 : 12);
         uint32_t       words = (tw * th + 1) / 2;
         w[0] = 0xA0000000u;
         w[1] = ((uint32_t)(y & 511) << 16) | (uint32_t)(x & 1023);
         w[2] = (th << 16) | tw;
         node(w, 3);
         while (words)
         {
            n = 1 + rnd(200);
            if (n > words)
               n = words;
            for (j = 0; j < n; j++)
               w[j] = rnd(0);
            node(w, n);
            words -= n;
         }
      }
      else
      {
         /* lines, flat and shaded, blended or not */
         w[0] = 0xE1000000u | (rnd(4) << 5) | (rnd(2) << 9) | 0x400u;
         node(w, 1);
         w[0] = 0x40000000u | (rnd(2) << 25) | rcol();
         w[1] = pt(x, y); w[2] = pt(x, y);
         n = 3;
         if (rnd(2))
         {
            w[0] |= 0x10000000u;
            w[3] = w[2]; w[2] = rcol();
            n = 4;
         }
         node(w, n);
      }
   }
   w[0] = 0xE6000000u; node(w, 1);
}

static size_t emit(uint32_t *code, size_t n, uint32_t word)
{
   code[n] = word;
   return n + 1;
}

/* lui t1,hi; ori t1,t1,lo */
static size_t emit_li(uint32_t *code, size_t n, uint32_t value)
{
   n = emit(code, n, 0x3C090000u | (value >> 16));
   return emit(code, n, 0x35290000u | (value & 0xFFFFu));
}

/* What the DMA reads out of VRAM: a place and a size in VRAM, and the words
 * of a block and the blocks, for all of it or less */
static const uint32_t reads[][4] =
{
   { (10u << 16) | 3u,     (40u << 16) | 64u,  16u, 80u },
   { (100u << 16) | 41u,   (21u << 16) | 33u,  7u,  49u },  /* odd rows */
   { (60u << 16) | 1001u,  (16u << 16) | 64u,  16u, 32u },  /* past the right */
   { (60u << 16) | 1000u,  (9u << 16) | 51u,   23u, 9u  },  /* and odd */
   { (500u << 16) | 200u,  (30u << 16) | 128u, 32u, 60u },  /* past the last row */
   { (30u << 16) | 77u,    (64u << 16) | 1u,   1u,  32u },  /* one wide */
   { (200u << 16) | 0u,    (4u << 16) | 0u,    64u, 32u },  /* 1024 wide */
   { (5u << 16) | 5u,      (64u << 16) | 64u,  16u, 30u }   /* cut short */
};

static int write_probe(void)
{
   uint32_t gp1[] =
   {
      0x00000000u, 0x08000001u, 0x05000000u, 0x06C60260u,
      0x07040010u, 0x03000000u, 0x04000002u
   };
   uint32_t      code[512];
   unsigned char hdr[0x800];
   size_t        n = 0, i, frame, wait, vb, image;
   FILE         *f;

   if (moves)
      build_moves();
   else if (along)
      build_along();
   else
      build_list();
   if (interlaced)
      gp1[1] = 0x08000025u;               /* 480 lines, interlaced */

   n = emit(code, n, 0x3C081F80u);                        /* lui t0,0x1F80 */
   n = emit(code, n, 0xAD001074u);                        /* I_MASK = 0 */
   for (i = 0; i < sizeof(gp1) / sizeof(gp1[0]); i++)
   {
      n = emit_li(code, n, gp1[i]);
      n = emit(code, n, 0xAD091814u);                     /* GP1 */
   }
   n = emit_li(code, n, 0x07654B21u);
   n = emit(code, n, 0xAD0910F0u);                        /* DPCR: DMA2 on */
   n = emit(code, n, 0x3C11800Fu);                        /* lui s1,0x800F */
   n = emit(code, n, 0x24100000u);                        /* li s0,0 */
   frame = n;
   n = emit_li(code, n, LIST_ADDR & 0xFFFFFFu);
   n = emit(code, n, 0xAD0910A0u);                        /* D2_MADR */
   n = emit(code, n, 0xAD0010A4u);                        /* D2_BCR = 0 */
   n = emit_li(code, n, 0x01000401u);
   n = emit(code, n, 0xAD0910A8u);                        /* D2_CHCR: list */
   wait = n;
   n = emit(code, n, 0x26100001u);                        /* addiu s0,s0,1 */
   if (interlaced)
   {
      /* interlaced or not by turns, for 32 looks at a time */
      n = emit(code, n, 0x00104942u);                     /* srl t1,s0,5 */
      n = emit(code, n, 0x31290001u);                     /* andi t1,t1,1 */
      n = emit(code, n, 0x00095140u);                     /* sll t2,t1,5 */
      n = emit(code, n, 0x00094880u);                     /* sll t1,t1,2 */
      n = emit(code, n, 0x012A4821u);                     /* addu t1,t1,t2 */
      n = emit(code, n, 0x3C0A0800u);                     /* lui t2,0x0800 */
      n = emit(code, n, 0x012A4825u);                     /* or t1,t1,t2 */
      n = emit(code, n, 0x35290001u);                     /* ori t1,t1,1 */
      n = emit(code, n, 0xAD091814u);                     /* GP1(08h) */
   }
   n = emit(code, n, 0x8D0910A8u);                        /* lw t1,CHCR */
   n = emit(code, n, 0x00000000u);
   n = emit(code, n, 0x3C0A0100u);                        /* lui t2,0x0100 */
   n = emit(code, n, 0x012A4824u);                        /* and t1,t1,t2 */
   n = emit(code, n, 0x15200000u | ((uint32_t)(wait - n - 1) & 0xFFFFu)); /* bnez t1 */
   n = emit(code, n, 0x00000000u);
   if (moves)
   {
      uint32_t to = 0x100000u;
      size_t   k, at;
      n = emit_li(code, n, 0x04000003u);
      n = emit(code, n, 0xAD091814u);                     /* GP1: GPU to CPU */
      for (k = 0; k < sizeof(reads) / sizeof(reads[0]); k++)
      {
         n = emit_li(code, n, 0xC0000000u);
         n = emit(code, n, 0xAD091810u);                  /* GP0 */
         n = emit_li(code, n, reads[k][0]);
         n = emit(code, n, 0xAD091810u);
         n = emit_li(code, n, reads[k][1]);
         n = emit(code, n, 0xAD091810u);
         at = n;
         n = emit(code, n, 0x8D091814u);                  /* lw t1,GPUSTAT */
         n = emit(code, n, 0x3C0A0800u);                  /* lui t2,0x0800 */
         n = emit(code, n, 0x012A4824u);                  /* and t1,t1,t2 */
         n = emit(code, n, 0x11200000u | ((uint32_t)(at - n - 1) & 0xFFFFu)); /* beqz t1 */
         n = emit(code, n, 0x00000000u);
         n = emit_li(code, n, to);
         n = emit(code, n, 0xAD0910A0u);                  /* D2_MADR */
         n = emit_li(code, n, (reads[k][3] << 16) | reads[k][2]);
         n = emit(code, n, 0xAD0910A4u);                  /* D2_BCR */
         n = emit_li(code, n, 0x01000200u);
         n = emit(code, n, 0xAD0910A8u);                  /* D2_CHCR: blocks */
         at = n;
         n = emit(code, n, 0x8D0910A8u);                  /* lw t1,CHCR */
         n = emit(code, n, 0x3C0A0100u);                  /* lui t2,0x0100 */
         n = emit(code, n, 0x012A4824u);                  /* and t1,t1,t2 */
         n = emit(code, n, 0x15200000u | ((uint32_t)(at - n - 1) & 0xFFFFu)); /* bnez t1 */
         n = emit(code, n, 0x00000000u);
         to += reads[k][2] * reads[k][3] * 4 + 64;
      }
      n = emit_li(code, n, 0x01000000u);
      n = emit(code, n, 0xAD091814u);                     /* GP1: drop the rest */
      n = emit_li(code, n, 0x04000002u);
      n = emit(code, n, 0xAD091814u);                     /* GP1: CPU to GPU */
   }
   /* the DMA wait count, which follows the GPU's emulated busy time */
   n = emit(code, n, 0xAE300000u);                        /* sw s0,0(s1) */
   n = emit_li(code, n, 0xFFFFFFFEu);
   n = emit(code, n, 0xAD091070u);                        /* ack VBLANK */
   vb = n;
   n = emit(code, n, 0x8D091070u);                        /* lw t1,I_STAT */
   n = emit(code, n, 0x00000000u);
   n = emit(code, n, 0x31290001u);                        /* andi t1,t1,1 */
   n = emit(code, n, 0x11200000u | ((uint32_t)(vb - n - 1) & 0xFFFFu));   /* beqz t1 */
   n = emit(code, n, 0x00000000u);
   n = emit(code, n, 0x10000000u | ((uint32_t)(frame - n - 1) & 0xFFFFu)); /* b frame */
   n = emit(code, n, 0x00000000u);

   image = (LIST_ADDR - 0x80010000u) + list_len * 4;
   image = (image + 0x7FF) & ~(size_t)0x7FF;
   memset(hdr, 0, sizeof(hdr));
   memcpy(hdr, "PS-X EXE", 8);
#define PUT32(o, v) do { hdr[(o)] = (unsigned char)(v); hdr[(o) + 1] = (unsigned char)((v) >> 8); \
      hdr[(o) + 2] = (unsigned char)((v) >> 16); hdr[(o) + 3] = (unsigned char)((v) >> 24); } while (0)
   PUT32(0x10, 0x80010000u);
   PUT32(0x18, 0x80010000u);
   PUT32(0x1C, (uint32_t)image);
   PUT32(0x30, 0x801FFFF0u);
#undef PUT32
   if (!(f = fopen(PROBE_PATH, "wb")))
      return 0;
   fwrite(hdr, 1, sizeof(hdr), f);
   for (i = 0; i < image / 4; i++)
   {
      uint32_t v = 0;
      unsigned char b[4];
      if (i < n)
         v = code[i];
      else if (i >= (LIST_ADDR - 0x80010000u) / 4
            && i - (LIST_ADDR - 0x80010000u) / 4 < list_len)
         v = list[i - (LIST_ADDR - 0x80010000u) / 4];
      b[0] = (unsigned char)v;
      b[1] = (unsigned char)(v >> 8);
      b[2] = (unsigned char)(v >> 16);
      b[3] = (unsigned char)(v >> 24);
      fwrite(b, 1, 4, f);
   }
   fclose(f);

   if (!(f = fopen(BIOS_PATH, "wb")))
      return 0;
   memset(hdr, 0, sizeof(hdr));
   for (i = 0; i < 512 * 1024 / sizeof(hdr); i++)
      fwrite(hdr, 1, sizeof(hdr), f);
   fclose(f);
   return 1;
}

/* --- frontend ------------------------------------------------------- */

static uint32_t fnv(const unsigned char *p, size_t n, uint32_t h)
{
   size_t i;
   for (i = 0; i < n; i++)
   {
      h ^= p[i];
      h *= 16777619u;
   }
   return h;
}

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_ERROR && !getenv("GPU_SPAN_DEBUG"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static const char *get_var(const char *key)
{
   /* (a core with the hardware renderers has hw_ before each) */
   if (strncmp(key, "beetle_psx_", 11))
      return NULL;
   key += strncmp(key + 11, "hw_", 3) ? 11 : 14;
   if (!strcmp(key, "skip_bios"))
      return "enabled";
   if (!strcmp(key, "renderer"))
      return "software";
   if (!strcmp(key, "cpu_dynarec"))
      return "disabled";
   if (!strcmp(key, "internal_resolution"))
      return resolution;
   /* the drawing takes its own time at 1x, as with one processor */
   if (!strcmp(key, "gpu_thread"))
      return "disabled";
   if (!strcmp(key, "deinterlacer") && interlaced)
      return interlaced;
   return NULL;
}

static bool env_cb(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = ".";
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = false;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = get_var(var->key);
         return var->value != NULL;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = false;
         return true;
      default:
         return false;
   }
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned y;
   uint32_t hh = 2166136261u;
   if (!data)
      return;
   for (y = 0; y < h; y++)
      hh = fnv((const unsigned char *)data + y * pitch, (size_t)w * 4, hh);
   video_hash = hh;
}
static void input_poll_cb(void) { }
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{
   (void)p; (void)d; (void)i; (void)id;
   return 0;
}
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *data, size_t frames)
{
   (void)data;
   return frames;
}

int main(int argc, char **argv)
{
   core_handle core;
   void   (*set_env)(retro_environment_t);
   void   (*set_video)(retro_video_refresh_t);
   void   (*set_poll)(retro_input_poll_t);
   void   (*set_state)(retro_input_state_t);
   void   (*set_audio)(retro_audio_sample_t);
   void   (*set_batch)(retro_audio_sample_batch_t);
   void   (*init)(void);
   void   (*deinit)(void);
   bool   (*load_game)(const struct retro_game_info *);
   void   (*unload_game)(void);
   void   (*run)(void);
   size_t (*serialize_size)(void);
   bool   (*serialize)(void *, size_t);
   void  *(*memory_data)(unsigned);
   static const char key[] = "\015&GPURAM[0][0]";
   struct retro_game_info info;
   const struct pinned *pin = NULL;
   unsigned char *state;
   size_t size, i, klen = sizeof(key) - 1;
   uint32_t vram_hash = 0, ram_hash = 0, waits = 0;
   unsigned f;
   int found = 0, fail = 0;

   if (argc < 3)
   {
      fprintf(stderr, "usage: %s <core> <1x|2x|4x|8x|16x> [deinterlacer|moves|along]\n", argv[0]);
      return 2;
   }
   resolution = argv[2];
   if (argc > 3 && !strcmp(argv[3], "moves"))
      moves = 1;
   else if (argc > 3 && !strcmp(argv[3], "along"))
      along = 1;
   else if (argc > 3)
      interlaced = argv[3];
   for (i = 0; i < sizeof(pins) / sizeof(pins[0]); i++)
      if (!strcmp(pins[i].res, resolution)
            && !strcmp(pins[i].deinterlacer ? pins[i].deinterlacer : "",
               argc > 3 ? argv[3] : ""))
         pin = &pins[i];
   if (!pin || !write_probe())
   {
      fprintf(stderr, "bad resolution or cannot write the probe\n");
      return 2;
   }
   if (!(core = CORE_OPEN(argv[1])))
   {
      fprintf(stderr, "cannot open %s\n", argv[1]);
      return 2;
   }
   if (  !core_sym(core, "retro_set_environment",        &set_env,        sizeof(set_env))
      || !core_sym(core, "retro_set_video_refresh",      &set_video,      sizeof(set_video))
      || !core_sym(core, "retro_set_input_poll",         &set_poll,       sizeof(set_poll))
      || !core_sym(core, "retro_set_input_state",        &set_state,      sizeof(set_state))
      || !core_sym(core, "retro_set_audio_sample",       &set_audio,      sizeof(set_audio))
      || !core_sym(core, "retro_set_audio_sample_batch", &set_batch,      sizeof(set_batch))
      || !core_sym(core, "retro_init",                   &init,           sizeof(init))
      || !core_sym(core, "retro_deinit",                 &deinit,         sizeof(deinit))
      || !core_sym(core, "retro_load_game",              &load_game,      sizeof(load_game))
      || !core_sym(core, "retro_unload_game",            &unload_game,    sizeof(unload_game))
      || !core_sym(core, "retro_run",                    &run,            sizeof(run))
      || !core_sym(core, "retro_serialize_size",         &serialize_size, sizeof(serialize_size))
      || !core_sym(core, "retro_serialize",              &serialize,      sizeof(serialize))
      || !core_sym(core, "retro_get_memory_data",        &memory_data,    sizeof(memory_data)))
      return 2;

   set_env(env_cb);
   init();
   set_video(video_cb);
   set_poll(input_poll_cb);
   set_state(input_state_cb);
   set_audio(audio_cb);
   set_batch(audio_batch_cb);
   memset(&info, 0, sizeof(info));
   info.path = PROBE_PATH;
   if (!load_game(&info))
   {
      fprintf(stderr, "[gpu_span] retro_load_game failed\n");
      return 2;
   }
   for (f = 0; f < FRAMES; f++)
      run();
   {
      const unsigned char *ram = (const unsigned char *)memory_data(RETRO_MEMORY_SYSTEM_RAM);
      if (!ram)
      {
         fprintf(stderr, "[gpu_span] no system RAM\n");
         return 2;
      }
      ram_hash = fnv(ram, 2048 * 1024, 2166136261u);
      memcpy(&waits, ram + 0xF0000, 4);
   }

   size = serialize_size();
   if (!(state = (unsigned char *)malloc(size)) || !serialize(state, size))
   {
      fprintf(stderr, "[gpu_span] retro_serialize failed\n");
      return 2;
   }
   for (i = 0; i + klen + 4 + 1024 * 512 * 2 <= size; i++)
      if (!memcmp(state + i, key, klen))
      {
         vram_hash = fnv(state + i + klen + 4, 1024 * 512 * 2, 2166136261u);
         found = 1;
         break;
      }
   free(state);
   unload_game();
   deinit();
   CORE_CLOSE(core);
   remove(PROBE_PATH);
   remove(BIOS_PATH);

   if (!found)
   {
      fprintf(stderr, "[gpu_span] no GPURAM entry in the state\n");
      return 2;
   }
   if (vram_hash != pin->vram || video_hash != pin->video || ram_hash != pin->ram)
      fail = 1;
   fprintf(stderr, "[gpu_span] %s%s%s vram %08lx (want %08lx) video %08lx (want %08lx) ram %08lx waits %lu %s\n",
         resolution, argc > 3 ? " " : "", argc > 3 ? argv[3] : "",
         (unsigned long)vram_hash, (unsigned long)pin->vram,
         (unsigned long)video_hash, (unsigned long)pin->video,
         (unsigned long)ram_hash, (unsigned long)waits, fail ? "FAIL" : "OK");
   if (ram_hash != pin->ram)
      fprintf(stderr, "[gpu_span] %s: RAM %08lx, want %08lx: GPU timing differs from 1x\n",
            resolution, (unsigned long)ram_hash, (unsigned long)pin->ram);
   return fail;
}
