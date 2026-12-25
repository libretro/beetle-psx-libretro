/* upscaler_test -- the Vulkan renderer's temporal upscaler geometry.
 *
 * Drives psx_upscaler (rhi/rhi_upscaler.c) the way the renderer does:
 * drawing areas, polygons and sprites, scanouts, and checks what it
 * makes of them:
 *
 * - primitives are jittered with the Halton (2, 3) sequence while it is
 *   on, each frame of a double buffer with its own jitter;
 * - a primitive that moved gets the motion back to where it was, each
 *   vertex its own, relative to the display however the buffers lie in
 *   VRAM; a sprite too;
 * - what stays standing still, as does a jump too far, a stranger, and
 *   a frame shown twice;
 * - a primitive whose signature changed (an animated texture) is
 *   matched by its family among what no signature matched;
 * - all that is drawn on the display has its motion, in the order drawn
 *   and clipped, however many drawing areas the game drew it through,
 *   and with one jitter;
 * - what stands still keeps its match when another like it appears, and
 *   among many alike each finds its own: tiles going faster than half
 *   the way between two, polygons past many culled before them;
 * - polygons that share corners go as those do: along a wall of a
 *   repeating texture, from the one that is certain on; one split anew,
 *   which was not there before, with those beside it; and none is matched
 *   with one of another shape;
 * - of those alike, one that alone has its colours is the one that had
 *   them, unless what it shares an edge with went another way: another
 *   thing of the same model has them too;
 * - a corner in the same place on the display as another, but nearer or
 *   further away, says nothing of it;
 * - what is textured has its texture with it, and the parts of VRAM that
 *   the pass samples are told;
 * - what is kept with a snapshot of VRAM and put back is drawn on, or
 *   drawn once more, as it was, with the jitter it had; a picture of a
 *   frame that is thrown away ends as one that is shown does;
 * - a picture shown again that the display moved over goes with it;
 * - the depth is the drawing order, or PGXP's where a primitive has it,
 *   and translucency splits the draws;
 * - the factor follows the request;
 * - turning it on or a reset start the history over.
 *
 * Built by tools/upscaler/run.sh. Exit status 0 on pass. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "rhi/rhi_upscaler.h"

static int s_failures;

#define CHECK(cond, what) \
   do { if (!(cond)) { printf("FAIL: %s\n", what); s_failures++; } } while (0)

#define SCALE 2u

static int near(double a, double b, double eps)
{
   return fabs(a - b) <= eps;
}

/* The colour of the vertices drawn next, and that of each further one more */
static uint32_t s_color, s_color_step;

static void shade(psx_upscaler_point_t *p, unsigned count)
{
   unsigned i;
   for (i = 0; i < count; i++)
      p[i].color = s_color + s_color_step * i;
}

static uint64_t sig(uint32_t a)
{
   return psx_upscaler_hash(psx_upscaler_hash_init(), a);
}

static void tri_wf(psx_upscaler_t *u, double x0, double y0, double x1, double y1,
      double x2, double y2, double w, unsigned flags, uint64_t s, uint64_t family)
{
   psx_upscaler_point_t p[3];
   p[0].x = (float)x0; p[0].y = (float)y0; p[0].w = (float)w;
   p[1].x = (float)x1; p[1].y = (float)y1; p[1].w = (float)w;
   p[2].x = (float)x2; p[2].y = (float)y2; p[2].w = (float)w;
   shade(p, 3);
   psx_upscaler_primitive(u, p, 3, flags, s, family, NULL);
}

static void tri_w(psx_upscaler_t *u, double x0, double y0, double x1, double y1,
      double x2, double y2, double w, unsigned flags, uint64_t s)
{
   tri_wf(u, x0, y0, x1, y1, x2, y2, w, flags, s, s);
}

static void tri(psx_upscaler_t *u, double x0, double y0, double x1, double y1,
      double x2, double y2, unsigned flags, uint64_t s)
{
   tri_w(u, x0, y0, x1, y1, x2, y2, 1.0, flags, s);
}

static void sprite(psx_upscaler_t *u, double x, double y, double w, double h,
      uint64_t s)
{
   psx_upscaler_point_t p[4];
   p[0].x = (float)x;       p[0].y = (float)y;
   p[1].x = (float)(x + w); p[1].y = (float)y;
   p[2].x = (float)x;       p[2].y = (float)(y + h);
   p[3].x = (float)(x + w); p[3].y = (float)(y + h);
   p[0].w = p[1].w = p[2].w = p[3].w = 1.0f;
   shade(p, 4);
   psx_upscaler_primitive(u, p, 4, PSX_UPSCALER_SPRITE, s, s, NULL);
}

/* The vertex of @g at render pixel (x, y) within a pixel, if any */
static const psx_upscaler_vertex_t *vertex_at(const psx_upscaler_geometry_t *g,
      double x, double y)
{
   unsigned i;
   for (i = 0; i < g->num_vertices; i++)
      if (near(g->vertices[i].x, x, 1.0) && near(g->vertices[i].y, y, 1.0))
         return &g->vertices[i];
   return NULL;
}

static void test_inactive_and_jitter(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   float jx, jy, jx2, jy2;

   psx_upscaler_jitter(u, &jx, &jy);
   CHECK(jx == 0.0f && jy == 0.0f, "no jitter while off");
   tri(u, 10, 10, 50, 10, 10, 50, 0, sig(1));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(g.num_vertices == 0, "nothing kept while off");

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_jitter(u, &jx, &jy);
   /* Halton (2, 3), the first point after the origin */
   CHECK(near(jx, 0.0, 1e-6) && near(jy, 1.0 / 3.0 - 0.5, 1e-6),
         "the jitter starts the Halton (2, 3) sequence");
   tri(u, 10, 10, 50, 10, 10, 50, 0, sig(1));
   psx_upscaler_jitter(u, &jx2, &jy2);
   CHECK(jx2 == jx && jy2 == jy, "the frame keeps its jitter while drawn");
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(g.reset, "the first frame resets the history");
   CHECK(g.jitter_x == jx && g.jitter_y == jy, "the frame reports the jitter it was drawn with");
   CHECK(g.num_vertices == 3 && g.num_draws == 1, "the triangle is kept");
   CHECK(near(g.vertices[0].x, 10 * SCALE + jx, 1e-5) && near(g.vertices[0].y, 10 * SCALE + jy, 1e-5),
         "the pass draws the triangle where it was drawn, jittered");

   psx_upscaler_jitter(u, &jx2, &jy2);
   CHECK(jx2 != jx || jy2 != jy, "the next frame has the next jitter");
   CHECK(jx2 >= -0.5f && jx2 <= 0.5f && jy2 >= -0.5f && jy2 <= 0.5f, "the jitter is within half a pixel");
   psx_upscaler_free(u);
}

static void test_motion(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   const psx_upscaler_vertex_t *v;

   psx_upscaler_configure(u, true, 8, false);
   /* a double buffer: the display shows the other half of VRAM */
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   tri(u, 100, 50, 60, 100, 150, 150, 0, sig(7));
   sprite(u, 200, 20, 16, 16, sig(8));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);

   psx_upscaler_set_draw_area(u, 0, 256, 319, 495);
   tri(u, 110, 256 + 55, 70, 256 + 105, 160, 256 + 150, 0, sig(7));
   sprite(u, 197, 256 + 20, 16, 16, sig(8));
   psx_upscaler_resolve(u, 0, 256, 320, 240, SCALE, &g);
   CHECK(!g.reset, "the next frame follows");
   CHECK(near(g.jitter_x, -0.25, 1e-6) && near(g.jitter_y, 2.0 / 3.0 - 0.5, 1e-6),
         "the other buffer's frame has the next jitter");
   CHECK(g.num_vertices == 9, "a triangle and a sprite's two triangles");
   v = vertex_at(&g, 110 * SCALE + g.jitter_x, 55 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, 10 * SCALE, 1e-4) && near(v->motion_y, 5 * SCALE, 1e-4),
         "the first vertex moved by its own motion");
   v = vertex_at(&g, 160 * SCALE + g.jitter_x, 150 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, 10 * SCALE, 1e-4) && near(v->motion_y, 0.0, 1e-4),
         "the third vertex moved by its own motion");
   v = vertex_at(&g, 197 * SCALE + g.jitter_x, 20 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, -3.0 * SCALE, 1e-4) && near(v->motion_y, 0.0, 1e-4),
         "the sprite moved left");

   /* shown again: nothing moves */
   psx_upscaler_resolve(u, 0, 256, 320, 240, SCALE, &g);
   v = vertex_at(&g, 110 * SCALE + g.jitter_x, 55 * SCALE + g.jitter_y);
   CHECK(v && v->motion_x == 0.0f && v->motion_y == 0.0f, "a frame shown twice stands still");

   /* a jump too far, and a stranger, stand still */
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   tri(u, 300, 55, 260, 105, 350, 150, 0, sig(7));
   tri(u, 10, 10, 20, 10, 10, 20, 0, sig(9));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   v = vertex_at(&g, 300 * SCALE + g.jitter_x, 55 * SCALE + g.jitter_y);
   CHECK(v && v->motion_x == 0.0f, "a jump too far stands still");
   v = vertex_at(&g, 10 * SCALE + g.jitter_x, 10 * SCALE + g.jitter_y);
   CHECK(v && v->motion_x == 0.0f && v->motion_y == 0.0f, "a stranger stands still");
   psx_upscaler_free(u);
}

static void test_ordinals_depth_and_draws(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   const psx_upscaler_vertex_t *v;
   unsigned i;

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   for (i = 0; i < 3; i++)
      tri(u, 20 + 60 * i, 20, 60 + 60 * i, 20, 20 + 60 * i, 60, 0, sig(3));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   /* the second of three alike is culled: the third keeps its match */
   tri(u, 21, 20, 61, 20, 21, 60, 0, sig(3));
   tri(u, 142, 22, 182, 22, 142, 62, PSX_UPSCALER_TRANSLUCENT, sig(3));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   v = vertex_at(&g, 142 * SCALE + g.jitter_x, 22 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, 2 * SCALE, 1e-4) && near(v->motion_y, 2 * SCALE, 1e-4),
         "a primitive finds its match past one culled before it");
   CHECK(g.num_draws == 2 && g.draws[0].flags == 0 && g.draws[1].flags == PSX_UPSCALER_TRANSLUCENT
         && g.draws[0].count == 3 && g.draws[1].count == 3,
         "translucency splits the draws");
   CHECK(g.vertices[0].z > g.vertices[3].z && g.vertices[3].z > 0.0f,
         "what is drawn later is nearer");
   CHECK(g.vertices[0].depth == g.vertices[0].z, "without PGXP the depth is the order");

   /* with PGXP, a primitive's depth is its own: the far one drawn last
    * is still tested as nearer, but handed over as farther */
   tri_w(u, 20, 20, 60, 20, 20, 60, 100.0, 0, sig(3));
   tri_w(u, 142, 22, 182, 22, 142, 62, 4000.0, 0, sig(3));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(g.vertices[0].z > g.vertices[3].z, "the order is tested with PGXP too");
   CHECK(g.vertices[0].depth < 0.5f && g.vertices[3].depth > 0.5f
         && g.vertices[0].depth < g.vertices[3].depth, "PGXP's depth is handed over");
   psx_upscaler_free(u);
}

/* A primitive whose signature changed (an animated texture: other
 * texture coordinates) is matched by its family, among what no
 * signature matched */
static void test_family(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   const psx_upscaler_vertex_t *v;
   const uint64_t family = sig(100);

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   tri_wf(u, 20, 20, 60, 20, 20, 60, 1.0, 0, sig(101), family);
   tri_wf(u, 120, 20, 160, 20, 120, 60, 1.0, 0, sig(102), family);
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);

   /* the first's texture animated and it moved next to the second,
    * which moved a little with its texture as it was: the second is
    * matched by signature, and the first by family with what is left,
    * not with the second's nearer old place */
   tri_wf(u, 110, 24, 150, 24, 110, 64, 1.0, 0, sig(103), family);
   tri_wf(u, 121, 21, 161, 21, 121, 61, 1.0, 0, sig(102), family);
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   v = vertex_at(&g, 121 * SCALE + g.jitter_x, 21 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, 1 * SCALE, 1e-4) && near(v->motion_y, 1 * SCALE, 1e-4),
         "the signature match comes first");
   v = vertex_at(&g, 110 * SCALE + g.jitter_x, 24 * SCALE + g.jitter_y);
   CHECK(v && near(v->motion_x, 90 * SCALE, 1e-4) && near(v->motion_y, 4 * SCALE, 1e-4),
         "an animated texture is matched by its family among what is left");

   /* another family stands still */
   tri_wf(u, 112, 26, 152, 26, 112, 66, 1.0, 0, sig(104), sig(105));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   v = vertex_at(&g, 112 * SCALE + g.jitter_x, 26 * SCALE + g.jitter_y);
   CHECK(v && v->motion_x == 0.0f && v->motion_y == 0.0f, "another family stands still");
   psx_upscaler_free(u);
}

/* Whether every vertex of @g from @first on went by (@x, @y) native pixels */
static int all_went(const psx_upscaler_geometry_t *g, unsigned first,
      unsigned count, double x, double y)
{
   unsigned i;
   if (g->num_vertices < first + count)
      return 0;
   for (i = first; i < first + count; i++)
      if (     !near(g->vertices[i].motion_x, x * SCALE, 1e-3)
            || !near(g->vertices[i].motion_y, y * SCALE, 1e-3))
         return 0;
   return 1;
}

/* A game that clips what it draws to windows of its buffer: the scene, a
 * map in a window over it, then more of the scene */
static void test_windows(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   unsigned n;

   psx_upscaler_configure(u, true, 8, false);
   for (n = 0; n < 3; n++)
   {
      unsigned y = (n & 1) * 256;
      psx_upscaler_set_draw_area(u, 0, y, 319, y + 239);
      tri(u, 100 + 3 * n, y + 50, 160 + 3 * n, y + 50, 100 + 3 * n, y + 90, 0, sig(1));
      psx_upscaler_set_draw_area(u, 200, y + 160, 299, y + 219);
      tri(u, 180, y + 150 + 2 * n, 340, y + 150 + 2 * n, 180, y + 250 + 2 * n, 0, sig(2));
      psx_upscaler_set_draw_area(u, 0, y, 319, y + 239);
      tri(u, 10 + n, y + 10, 50 + n, y + 10, 10 + n, y + 50, 0, sig(3));
      psx_upscaler_resolve(u, 0, y, 320, 240, SCALE, &g);
      CHECK(g.num_vertices == 9 && g.num_draws == 3, "every drawing area on the display is in its frame");
      if (g.num_vertices != 9 || g.num_draws != 3)
         break;
      CHECK(near(g.vertices[0].x, (100 + 3 * n) * SCALE + g.jitter_x, 1e-3)
            && near(g.vertices[3].x, 180 * SCALE + g.jitter_x, 1e-3)
            && g.vertices[0].z > g.vertices[3].z && g.vertices[3].z > g.vertices[6].z,
            "in the order drawn");
      CHECK(g.draws[1].x == 200 * SCALE && g.draws[1].y == 160 * SCALE
            && g.draws[1].width == 100 * SCALE && g.draws[1].height == 60 * SCALE
            && g.draws[0].x == 0 && g.draws[0].width == 320 * SCALE,
            "clipped to its drawing area");
      CHECK(!n || (all_went(&g, 0, 3, 3, 0) && all_went(&g, 3, 3, 0, 2) && all_went(&g, 6, 3, 1, 0)),
            "what each area has moved by its own motion");
   }
   psx_upscaler_free(u);
}

/* Two halves of a split screen, the second begun once the frame before
 * has been shown: one frame, one jitter */
static void test_split_jitter(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   float ax, ay, bx, by;

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   tri(u, 10, 10, 50, 10, 10, 50, 0, sig(1));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   tri(u, 10, 10, 50, 10, 10, 50, 0, sig(1));
   psx_upscaler_set_draw_area(u, 0, 256, 319, 375);
   tri(u, 10, 266, 50, 266, 10, 300, 0, sig(1));
   psx_upscaler_jitter(u, &ax, &ay);
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   psx_upscaler_set_draw_area(u, 0, 376, 319, 495);
   psx_upscaler_jitter(u, &bx, &by);
   tri(u, 10, 386, 50, 386, 10, 420, 0, sig(2));
   CHECK(ax == bx && ay == by, "both halves are drawn with one jitter");
   psx_upscaler_resolve(u, 0, 256, 320, 240, SCALE, &g);
   CHECK(g.num_vertices == 6 && g.jitter_x == ax && g.jitter_y == ay, "and handed over with it");
   psx_upscaler_free(u);
}

static void test_alike(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   unsigned i, n;

   /* one more like what stands still, drawn before it */
   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   sprite(u, 100, 100, 16, 16, sig(1));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   sprite(u, 90, 100, 16, 16, sig(1));
   sprite(u, 100, 100, 16, 16, sig(1));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(all_went(&g, 0, 12, 0, 0), "a new one does not take the match of one standing still");

   /* a row of tiles 16 apart that goes left by 10 with what is beside it,
    * a tile leaving on the left and one entering on the right */
   psx_upscaler_configure(u, true, 8, true);
   for (n = 0; n < 4; n++)
   {
      int at = 160 - 10 * (int)n;
      sprite(u, at, 40, 24, 24, sig(5));
      for (i = 0; i < 8; i++)
         sprite(u, ((at + 160) % 16) + 16.0 * i, 200, 16, 16, sig(6));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
      /* (the last one may be new) */
      CHECK(!n || all_went(&g, 0, 6 + 6 * 7, -10, 0), "tiles in a row each find their own");
   }

   /* the same row on its own, once it got up to speed */
   psx_upscaler_configure(u, true, 8, true);
   for (n = 0; n < 12; n++)
   {
      int gone = n < 8 ? (int)(n * (n + 1) / 2) : 36 + 8 * ((int)n - 8) + 2 * ((int)n - 8);
      int step = n < 8 ? (int)n : n == 8 ? 8 : 10;
      for (i = 0; i < 8; i++)
         sprite(u, 15 - ((gone + 15) % 16) + 16.0 * i, 200, 16, 16, sig(6));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
      CHECK(!n || all_went(&g, 0, 6 * 7, -step, 0), "tiles are followed as they speed up");
   }

   /* forty polygons drawn alike, a third of them culled the frame after */
   psx_upscaler_configure(u, true, 8, true);
   for (n = 0; n < 2; n++)
   {
      for (i = 0; i < 40; i++)
         if (!n || i % 3)
            tri(u, 6.0 * i + n, 20, 6.0 * i + 12 + n, 20, 6.0 * i + n, 30, 0, sig(7));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(all_went(&g, 0, g.num_vertices, 1, 0), "polygons are found past many culled before them");
   psx_upscaler_free(u);
}

static void quad_w(psx_upscaler_t *u, double x0, double y0, double x1,
      double y1, double x2, double y2, double x3, double y3, double w, uint64_t s)
{
   psx_upscaler_point_t p[4];
   p[0].x = (float)x0; p[0].y = (float)y0;
   p[1].x = (float)x1; p[1].y = (float)y1;
   p[2].x = (float)x2; p[2].y = (float)y2;
   p[3].x = (float)x3; p[3].y = (float)y3;
   p[0].w = p[1].w = p[2].w = p[3].w = (float)w;
   shade(p, 4);
   psx_upscaler_primitive(u, p, 4, 0, s, s, NULL);
}

static void quad(psx_upscaler_t *u, double x0, double y0, double x1,
      double y1, double x2, double y2, double x3, double y3, uint64_t s)
{
   quad_w(u, x0, y0, x1, y1, x2, y2, x3, y3, 1.0, s);
}

/* A wall of a model @x along, its colours those of @side */
static void wall(psx_upscaler_t *u, double x, unsigned side)
{
   s_color      = 0x100000u * (side + 1);
   s_color_step = 0x10u;
   quad(u, x, 100, x + 12, 100, x, 130, x + 12, 130, sig(2));
   s_color = s_color_step = 0;
}

static void test_looks(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   unsigned i, n;

   /* ten walls alike 12 wide, each with its own light, that go by 11 and
    * have nothing certain beside them */
   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   for (n = 0; n < 2; n++)
   {
      for (i = 0; i < 10; i++)
         wall(u, 20 + 11 * n + 12 * i, i);
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(all_went(&g, 0, 60, 11, 0), "one that alone has its colours is found by them");

   /* two houses of one model: the third wall of the left one comes into
    * view as that of the right one goes */
   psx_upscaler_configure(u, true, 8, true);
   for (n = 0; n < 2; n++)
   {
      for (i = 0; i < 2; i++)
         wall(u, 40 + 2 * n + 12 * i, i);
      wall(u, n ? 40 + 2 + 24 : 100, 2);
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(all_went(&g, 0, 18, 2, 0), "but not where what is beside it went another way");
   psx_upscaler_free(u);
}

static void test_corner_depth(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   unsigned i, n;

   /* far away a wall, and one beside it that was not there before; in
    * front, a thing with a corner where that has one, which came nearer */
   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   for (n = 0; n < 2; n++)
   {
      double x = 100 - 2 * n;
      quad_w(u, 138 - 10 * (1 - (int)n), 100, 200, 100, 138 - 10 * (1 - (int)n), 60, 200, 60,
            n ? 1000 : 1200, sig(3));
      quad_w(u, x, 100, x + 20, 100, x, 130, x + 20, 130, n ? 5000 : 5010, sig(1));
      if (n)
         quad_w(u, x + 20, 100, x + 40, 100, x + 20, 130, x + 40, 130, 5000, sig(4));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(g.num_vertices == 18 && all_went(&g, 12, 6, -2, 0),
         "what is in front of a corner does not move it");
   for (i = 12; i < 18; i++)
      if (!near(g.vertices[i].before_w, 5000.0, 50.0))
         break;
   CHECK(i == 18, "nor is its depth the corner's");
   psx_upscaler_free(u);
}

static void test_corners(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   unsigned i, n;

   /* ten quads alike 12 wide, that go by 11, the last of them beside one
    * of its own; a thing that goes the other way was drawn before them */
   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   for (n = 0; n < 2; n++)
   {
      double x = 20 + 11 * n;
      quad(u, 90 - 4 * n, 140, 110 - 4 * n, 140, 90 - 4 * n, 160, 110 - 4 * n, 160, sig(1));
      for (i = 0; i < 10; i++)
         quad(u, x + 12 * i, 100, x + 12 * i + 12, 100, x + 12 * i, 130, x + 12 * i + 12, 130, sig(2));
      quad(u, x + 120, 100, x + 140, 100, x + 120, 130, x + 140, 130, sig(3));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(all_went(&g, 0, 6, -4, 0) && all_went(&g, 6, 6 * 11, 11, 0),
         "what shares corners goes as they do");

   /* a floor that grows by a tenth from the top middle; beside it one that
    * was not there before, and one that is there before with another shape */
   psx_upscaler_configure(u, true, 8, true);
   for (n = 0; n < 2; n++)
   {
      double k = n ? 1.1 : 1.0;
      quad(u, 160 - 50 * k, 40 * k, 160, 40 * k, 160 - 50 * k, 80 * k, 160, 80 * k, sig(1));
      if (n)
         quad(u, 160, 40 * k, 160 + 60 * k, 40 * k, 160, 80 * k, 160 + 60 * k, 80 * k, sig(4));
      quad(u, 20, 200, n ? 80 : 40, 200, 20, 220, n ? 80 : 40, 220, sig(5));
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(g.num_vertices == 18, "all are there");
   for (i = 0; i < 12; i++)
   {
      /* (rounded corners are a pixel off at the most) */
      double x = (g.vertices[i].x - g.jitter_x) / SCALE - 160.0;
      double y = (g.vertices[i].y - g.jitter_y) / SCALE;
      if (     !near(g.vertices[i].motion_x, x * SCALE / 11.0, 0.7)
            || !near(g.vertices[i].motion_y, y * SCALE / 11.0, 0.7))
         break;
   }
   CHECK(i == 12, "what was not there before goes, turns and grows with what is beside it");
   CHECK(all_went(&g, 12, 6, 0, 0), "one of another shape is another one");
   psx_upscaler_free(u);
}

static void test_texture(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   psx_upscaler_point_t p[3];
   psx_upscaler_texture_t t;
   unsigned i, n;

   memset(&t, 0, sizeof(t));
   /* 8 bits a texel at (960, 0), u 16 to 47, v 40 to 70: 8 to 23 words on */
   t.page   = 960 | PSX_UPSCALER_PAGE_DEPTH(2) | PSX_UPSCALER_PAGE_LIMITS;
   t.limits = 16 | (40 << 8) | (47 << 16) | ((uint32_t)70 << 24);
   t.clut   = 832 | ((uint32_t)490 << 16);
   t.window = 0xffff;
   psx_upscaler_configure(u, true, 8, false);
   for (n = 0; n < 2; n++)
   {
      shade(p, 3);
      for (i = 0; i < 3; i++)
      {
         p[i].x  = (float)(20 + 40 * (i == 1) + n);
         p[i].y  = (float)(20 + 40 * (i == 2));
         p[i].w  = n ? 500.0f : 600.0f;
         t.uv[i] = 16 + i;
      }
      psx_upscaler_primitive(u, p, 3, 0, sig(1), sig(1), &t);
      psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   }
   CHECK(g.num_vertices == 3 && g.vertices[2].uv == 18 && g.vertices[0].page == t.page
         && g.vertices[1].clut == t.clut && g.vertices[1].limits == t.limits,
         "a primitive has its texture with it");
   CHECK(g.vertices[0].w == 500.0f && g.vertices[0].before_w == 600.0f, "and PGXP's w, here and there");
   for (n = 0, i = 0; i < PSX_UPSCALER_CELL_ROWS; i++)
      n += g.sampled[i] != 0;
   CHECK(n == 3 && g.sampled[1] == 0x8000 && g.sampled[2] == 0x8000 && g.sampled[15] == 0xe001,
         "what is sampled of VRAM is told, round its edge");
   psx_upscaler_free(u);
}

/* Run-ahead: each picture takes two frames to draw, a half each. The
 * snapshot is taken after the first, and the second is drawn ahead, shown,
 * taken back and drawn again in a frame that is thrown away */
static void test_run_ahead(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_drawn_t drawn;
   psx_upscaler_geometry_t g;
   unsigned n;
   float jx = 9.0f, jy = 9.0f;

   memset(&drawn, 0, sizeof(drawn));
   psx_upscaler_configure(u, true, 8, false);
   for (n = 0; n < 6; n++)
   {
      unsigned y  = (n & 1) * 256;
      unsigned y1 = 256 - y;
      psx_upscaler_set_draw_area(u, 0, y, 319, y + 239);
      tri(u, 20 + 3 * n, y + 20, 60 + 3 * n, y + 20, 20 + 3 * n, y + 60, 0, sig(1));
      if (n)
         psx_upscaler_pass_by(u, 0, (int)y1, 320, 240);
      CHECK(psx_upscaler_drawn_keep(u, &drawn), "what is drawn is kept");
      tri(u, 120, y + 20 + n, 160, y + 20 + n, 120, y + 60 + n, 0, sig(2));
      psx_upscaler_resolve(u, 0, (int)y, 320, 240, SCALE, &g);
      CHECK(g.num_vertices == 6 && (!n || (all_went(&g, 0, 3, 3, 0) && all_went(&g, 3, 3, 0, 1))),
            "a picture run ahead has its motion");
      CHECK(g.jitter_x != jx || g.jitter_y != jy, "and the next jitter");
      jx = g.jitter_x;
      jy = g.jitter_y;
      psx_upscaler_drawn_restore(u, &drawn);
      psx_upscaler_set_draw_area(u, 0, y, 319, y + 239);
      tri(u, 120, y + 20 + n, 160, y + 20 + n, 120, y + 60 + n, 0, sig(2));
      psx_upscaler_resolve(u, 0, (int)y, 320, 240, SCALE, &g);
      CHECK(g.num_vertices == 6 && all_went(&g, 0, 6, 0, 0) && g.jitter_x == jx && g.jitter_y == jy,
            "drawn once more it is the same picture");
   }
   psx_upscaler_drawn_free(&drawn);
   psx_upscaler_free(u);
}

/* The display moves over what was drawn once */
static void test_pan(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 639, 239);
   tri(u, 100, 50, 160, 50, 100, 90, 0, sig(1));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   psx_upscaler_resolve(u, 4, 0, 320, 240, SCALE, &g);
   CHECK(all_went(&g, 0, 3, -4, 0) && near(g.vertices[0].x, 96 * SCALE + g.jitter_x, 1e-3),
         "what the display moves over goes the other way");
   psx_upscaler_resolve(u, 4, 0, 320, 240, SCALE, &g);
   CHECK(all_went(&g, 0, 3, 0, 0), "and stands still when that does");
   tri(u, 101, 50, 161, 50, 101, 90, 0, sig(1));
   psx_upscaler_resolve(u, 4, 0, 320, 240, SCALE, &g);
   CHECK(all_went(&g, 0, 3, 1, 0), "and is found by the next frame");
   psx_upscaler_free(u);
}

static void test_reset(void)
{
   psx_upscaler_t *u = psx_upscaler_new();
   psx_upscaler_geometry_t g;
   const psx_upscaler_vertex_t *v;

   psx_upscaler_configure(u, true, 8, false);
   psx_upscaler_set_draw_area(u, 0, 0, 319, 239);
   tri(u, 100, 50, 60, 100, 150, 150, 0, sig(7));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   psx_upscaler_configure(u, true, 8, true);
   tri(u, 110, 50, 70, 100, 160, 150, 0, sig(7));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(g.reset, "a reset starts the history over");
   v = vertex_at(&g, 110 * SCALE + g.jitter_x, 50 * SCALE + g.jitter_y);
   CHECK(v && v->motion_x == 0.0f, "nothing moved after a reset");
   CHECK(near(g.jitter_x, 0.0, 1e-6), "the jitter starts over");

   psx_upscaler_configure(u, false, 8, false);
   tri(u, 110, 50, 70, 100, 160, 150, 0, sig(7));
   psx_upscaler_resolve(u, 0, 0, 320, 240, SCALE, &g);
   CHECK(g.num_vertices == 0 && g.jitter_x == 0.0f, "nothing while off");
   psx_upscaler_free(u);
}

static void test_factor(void)
{
   psx_upscaler_range_t r;
   r.want_width = 1280;
   r.min_width  = 320;  r.min_height = 240;
   r.max_width  = 2560; r.max_height = 1920;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 4, "the factor nearest the wanted width");
   CHECK(psx_upscaler_factor(&r, 320, 240, 2, 0, 0, 0) == 2, "capped by the renderer's most");
   CHECK(psx_upscaler_factor(&r, 640, 480, 16, 0, 0, 0) == 2, "a wide frame takes a smaller factor");
   r.max_width = 2000;
   CHECK(psx_upscaler_factor(&r, 640, 480, 16, 4, 320, 240) == 2, "that does not fit, the factor changes");
   r.max_width = 2560;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 2, 320, 240) == 2, "a factor that fits stands");
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 2, 640, 480) == 4, "a frame of another size takes a larger factor nearer the width");
   r.want_width = 768;
   CHECK(psx_upscaler_factor(&r, 256, 224, 16, 4, 320, 240) == 4, "and never a smaller one");
   r.want_width = 960;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 3, "a threefold request fits exactly");
   r.want_width = 1120;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 4, "ties choose the larger scale");
   r.want_width = 2240;
   CHECK(psx_upscaler_factor(&r, 320, 240, 6, 7, 320, 240) == 6, "a device limit supersedes stability");
   r.min_width = r.max_width = 2240;
   r.min_height = r.max_height = 1680;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 7, "a range that fits only sevenfold");
   r.min_width = 320;  r.min_height = 240;
   r.max_width = 2560; r.max_height = 1920;
   r.want_width = 3000;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 8, "the largest that fits");
   r.min_width = 4000;
   CHECK(psx_upscaler_factor(&r, 320, 240, 16, 0, 0, 0) == 0, "none when none fits");
}

int main(void)
{
   test_inactive_and_jitter();
   test_motion();
   test_ordinals_depth_and_draws();
   test_family();
   test_windows();
   test_split_jitter();
   test_alike();
   test_corners();
   test_looks();
   test_corner_depth();
   test_texture();
   test_run_ahead();
   test_pan();
   test_reset();
   test_factor();
   if (s_failures)
   {
      printf("%d failure(s)\n", s_failures);
      return 1;
   }
   printf("upscaler: ok\n");
   return 0;
}
