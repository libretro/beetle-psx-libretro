/* Geometry Correction (Internal)'s picture tables (pgxp/pgxp_picture.h)
 * on the host.
 *
 * - A vertex put into the picture being made is found by its screen word
 *   once the picture is sent, with its precise x, y and depth, and not
 *   before.
 * - The same vertex put again is kept; two different vertices with one
 *   screen word make it ambiguous, and it is refused.
 * - The next picture's vertices do not change the one being drawn, and
 *   sending it retires the old one's.
 * - Sending with no vertex since the last keeps the picture being drawn.
 * - A full table takes no more and still finds what it holds.
 * - Points of one depth apart across a pixel are two; a face's corners
 *   are chosen together, a word on two corners being two vertices.
 * - Many pictures in a row: entries of earlier ones never come back.
 *
 *   cc -std=c89 -pedantic -Wall -o pgxp_picture_test pgxp_picture_test.c */
#include <stdio.h>
#include <string.h>
#include "../../pgxp/pgxp_picture.h"

static int pgxp_picture_test_failures;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      pgxp_picture_test_failures++;
   }
}

/* the word has this one vertex */
static int has(const pgxp_picture_state *s, uint32_t key, float x, float y,
      float z)
{
   pgxp_picture_cand c[PGXP_PICTURE_CANDS];
   return pgxp_picture_get(s, key, c) == 1
      && c[0].x == x && c[0].y == y && c[0].z == z;
}

static int none(const pgxp_picture_state *s, uint32_t key)
{
   pgxp_picture_cand c[PGXP_PICTURE_CANDS];
   return !pgxp_picture_get(s, key, c);
}

static unsigned cands(const pgxp_picture_state *s, uint32_t key,
      pgxp_picture_cand *c)
{
   return pgxp_picture_get(s, key, c);
}

int main(void)
{
   pgxp_picture_state s;
   uint32_t i, ok;

   memset(&s, 0, sizeof(s));
   check(pgxp_picture_alloc(&s), "the tables are allocated");

   pgxp_picture_put(&s, 0x00100020u, 32.25f, 16.5f, 1000.0f);
   check(none(&s, 0x00100020u), "a picture being made is not drawn from");
   pgxp_picture_end(&s);
   check(has(&s, 0x00100020u, 32.25f, 16.5f, 1000.0f),
         "a sent picture's vertex is found, precise");
   check(none(&s, 0x00100021u), "a word it has not is not found");

   /* the next picture: shared corners, a clash, and the old one still
    * drawn meanwhile */
   pgxp_picture_put(&s, 0x00200040u, 64.0f, 32.0f, 500.0f);
   pgxp_picture_put(&s, 0x00200040u, 64.0f, 32.0f, 500.0f);
   pgxp_picture_put(&s, 0x00300050u, 80.1f, 48.0f, 700.0f);
   pgxp_picture_put(&s, 0x00300050u, 80.4f, 48.2f, 900.0f);
   /* one point projected twice, its depth a little apart */
   pgxp_picture_put(&s, 0x00310051u, 81.2f, 49.1f, 1000.0f);
   pgxp_picture_put(&s, 0x00310051u, 81.21f, 49.09f, 1005.0f);
   /* two points of one depth on one pixel, apart across it */
   pgxp_picture_put(&s, 0x00330053u, 83.1f, 51.2f, 1000.0f);
   pgxp_picture_put(&s, 0x00330053u, 83.1f, 51.8f, 1000.0f);
   /* two points, their depths further apart than 1/128 */
   pgxp_picture_put(&s, 0x00320052u, 82.2f, 50.1f, 1000.0f);
   pgxp_picture_put(&s, 0x00320052u, 82.3f, 50.0f, 1010.0f);
   check(has(&s, 0x00100020u, 32.25f, 16.5f, 1000.0f),
         "the next picture's vertices leave the drawn one alone");
   pgxp_picture_end(&s);
   check(has(&s, 0x00200040u, 64.0f, 32.0f, 500.0f),
         "the same vertex put twice is kept");
   {
      pgxp_picture_cand c[PGXP_PICTURE_CANDS];
      check(cands(&s, 0x00300050u, c) == 2 && c[0].z == 700.0f
            && c[1].z == 900.0f && c[1].seq > c[0].seq,
            "two vertices with one screen word are both kept, in order");
   }
   check(has(&s, 0x00310051u, 81.2f, 49.1f, 1000.0f),
         "one point projected twice keeps its first");
   {
      pgxp_picture_cand c[PGXP_PICTURE_CANDS];
      check(cands(&s, 0x00320052u, c) == 2,
            "depths more than 1/128 apart are two points");
   }
   {
      pgxp_picture_cand c[PGXP_PICTURE_CANDS];
      check(cands(&s, 0x00330053u, c) == 2,
            "one depth but a pixel's part apart are two points");
   }
   check(has(&s, 0x00100020u, 32.25f, 16.5f, 1000.0f),
         "the picture before is held while nothing new is projected");

   pgxp_picture_end(&s);
   check(has(&s, 0x00200040u, 64.0f, 32.0f, 500.0f),
         "sending with no vertex since keeps the picture drawn");

   /* a picture drawn again (FPS Unlock): what was projected before it
    * began, from another view, neither clashes with it nor is drawn */
   pgxp_picture_put(&s, 0x00400060u, 96.0f, 64.0f, 300.0f);
   pgxp_picture_put(&s, 0x00500070u, 112.0f, 80.0f, 400.0f);
   pgxp_picture_begin(&s);
   check(has(&s, 0x00200040u, 64.0f, 32.0f, 500.0f),
         "a picture begun leaves the drawn one alone");
   pgxp_picture_put(&s, 0x00400060u, 96.3f, 64.2f, 310.0f);
   pgxp_picture_end(&s);
   check(has(&s, 0x00400060u, 96.3f, 64.2f, 310.0f),
         "a picture begun anew has its own vertex, not a clash");
   check(none(&s, 0x00500070u),
         "a vertex from before the picture began is not drawn");
   pgxp_picture_begin(&s);
   pgxp_picture_end(&s);
   check(has(&s, 0x00400060u, 96.3f, 64.2f, 310.0f),
         "a picture begun with no vertex keeps the one drawn");

   /* more candidates than kept: refused; the nearest in order */
   for (i = 0; i <= PGXP_PICTURE_CANDS; i++)
      pgxp_picture_put(&s, 0x00600080u, 1.0f, 1.0f, 100.0f * (float)(i + 1));
   for (i = 0; i < 3; i++)
      pgxp_picture_put(&s, 0x00610081u, 2.0f, 2.0f, 100.0f * (float)(i + 1));
   pgxp_picture_end(&s);
   check(none(&s, 0x00600080u), "more vertices on a word than kept are refused");
   {
      pgxp_picture_cand c[PGXP_PICTURE_CANDS];
      uint32_t ref[2];
      static const pgxp_picture_cand apart[3] = {
         {1.0f, 1.0f, 300.0f, 0u}, {1.0f, 1.0f, 200.0f, 500u},
         {1.0f, 1.0f, 100.0f, 1000u}
      };
      static const pgxp_picture_cand twins[3] = {
         {1.0f, 1.0f, 300.0f, 10u}, {1.0f, 1.0f, 200.0f, 11u},
         {1.0f, 1.0f, 900.0f, 12u}
      };
      unsigned n = cands(&s, 0x00610081u, c);
      check(n == 3, "three vertices on a word are kept");
      ref[0] = 490u;
      check(pgxp_picture_nearest(apart, 3, ref, 1) == 1,
            "the candidate projected nearest the corner is picked");
      ref[0] = 1000000u; ref[1] = 3u;
      check(pgxp_picture_nearest(apart, 3, ref, 2) == 0,
            "the nearest to any corner is picked");
      ref[0] = 12u;
      check(pgxp_picture_nearest(twins, 3, ref, 1) == 1,
            "of a mesh's twins the nearest in depth is picked");
   }

   {
      /* a column's rows projected one after the other, two to a pixel:
       * a face's corners on rows 630 and 631 of it, its third on another
       * column */
      static const uint32_t words[3] = { 0x005d0099u, 0x005e0099u, 0x005d00b5u };
      static const uint32_t twice[3] = { 0x00640096u, 0x006500a4u, 0x00640096u };
      pgxp_picture_cand cc[3][PGXP_PICTURE_CANDS];
      unsigned cn[3], idx[3];
      memset(cc, 0, sizeof(cc));
      cc[0][0].seq = 629u; cc[0][1].seq = 630u; cn[0] = 2;
      cc[1][0].seq = 631u; cc[1][1].seq = 632u; cn[1] = 2;
      cc[2][0].seq = 951u; cn[2] = 1;
      check(pgxp_picture_corners(words, cc, cn, 3, idx)
            && idx[0] == 1 && idx[1] == 0,
            "a face's corners are the candidates projected together");
      /* the same word on two corners: two rows, in projection order */
      cc[0][0].seq = 840u; cc[0][1].seq = 856u; cn[0] = 2;
      cc[1][0].seq = 841u; cn[1] = 1;
      cc[2][0].seq = 840u; cc[2][1].seq = 856u; cn[2] = 2;
      check(pgxp_picture_corners(twice, cc, cn, 3, idx)
            && idx[0] == 0 && idx[2] == 1,
            "one word on two corners is two vertices, in order");
      /* a face between two meshes: its first corner's two candidates
       * were both projected long before the other corners, and the one
       * at their depth is it (Wipeout, a trackside light's face) */
      cc[0][0].seq = 42u; cc[0][0].z = 17831.6f;
      cc[0][1].seq = 73u; cc[0][1].z = 25050.8f; cn[0] = 2;
      cc[1][0].seq = 556u; cc[1][0].z = 17494.7f; cn[1] = 1;
      cc[2][0].seq = 557u; cc[2][0].z = 18165.5f; cn[2] = 1;
      check(pgxp_picture_corners(words, cc, cn, 3, idx) && idx[0] == 0,
            "a corner projected apart from the rest is the one at their depth");
      /* within a mesh's reach the order still decides, whatever the depth */
      cc[0][0].seq = 500u; cc[0][1].seq = 553u;
      check(pgxp_picture_corners(words, cc, cn, 3, idx) && idx[0] == 1,
            "a corner projected with the rest is the one nearest in order");
      cn[1] = 0; cn[2] = 0;
      check(!pgxp_picture_corners(words, cc, cn, 3, idx),
            "one corner alone is no choice together");
   }

   /* full */
   for (i = 0; i < PGXP_PICTURE_SLOTS; i++)
      pgxp_picture_put(&s, 0x01000000u + i, (float)i, 1.0f, 2.0f);
   pgxp_picture_end(&s);
   for (i = ok = 0; i < PGXP_PICTURE_FULL; i++)
      ok += has(&s, 0x01000000u + i, (float)i, 1.0f, 2.0f);
   check(ok == PGXP_PICTURE_FULL, "a full table finds all it holds");
   check(none(&s, 0x01000000u + PGXP_PICTURE_FULL),
         "a full table takes no more");

   /* many pictures: nothing of an earlier one comes back */
   for (i = 0; i < 1000; i++)
   {
      pgxp_picture_put(&s, 0x02000000u + i, 1.0f, 1.0f, (float)i);
      pgxp_picture_end(&s);
   }
   for (i = ok = 0; i < 998; i++)
      ok += none(&s, 0x02000000u + i);
   check(ok == 998 && has(&s, 0x02000000u + 999, 1.0f, 1.0f, 999.0f)
         && has(&s, 0x02000000u + 998, 1.0f, 1.0f, 998.0f),
         "only the last picture's vertices and the one before are found");
   /* the same pictures sent again, nothing projected (paused): both kept */
   pgxp_picture_end(&s);
   pgxp_picture_end(&s);
   check(has(&s, 0x02000000u + 999, 1.0f, 1.0f, 999.0f)
         && has(&s, 0x02000000u + 998, 1.0f, 1.0f, 998.0f),
         "pictures sent again without a vertex keep both");
   {
      pgxp_picture_cand c;
      check(!pgxp_picture_latest(&s, 0x02000000u + 998, &c),
            "the held picture is not the one being made");
      pgxp_picture_put(&s, 0x03000000u, 5.0f, 6.0f, 7.0f);
      pgxp_picture_put(&s, 0x03000000u, 5.5f, 6.5f, 70.0f);
      check(none(&s, 0x02000000u + 998),
            "a vertex made retires the picture held");
      check(pgxp_picture_latest(&s, 0x03000000u, &c) && c.z == 70.0f,
            "the vertex last projected with a word is the latest");
   }

   /* A vertex that comes again bit for bit is kept once in its picture,
    * and is the next picture's own all the same */
   {
      pgxp_picture_cand c[PGXP_PICTURE_CANDS];
      pgxp_picture_end(&s);
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_put(&s, 0x04000011u, 9.5f, 8.0f, 7.0f);
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 70.0f);
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_end(&s);
      check(pgxp_picture_find(&s.table[s.build ^ 1u], 0x04000010u, c) == 2
            && c[0].z == 7.0f && c[1].z == 70.0f,
            "a vertex put again is kept once, another on its word beside it");
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_end(&s);
      check(pgxp_picture_find(&s.table[s.build ^ 1u], 0x04000010u, c) == 1
            && c[0].z == 7.0f,
            "the next picture has the vertex the last one ended with");
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_begin(&s);
      pgxp_picture_put(&s, 0x04000010u, 9.0f, 8.0f, 7.0f);
      pgxp_picture_end(&s);
      check(pgxp_picture_find(&s.table[s.build ^ 1u], 0x04000010u, c) == 1,
            "and a picture begun anew the vertex put before it began");
   }
   /* the many pictures of a long play: none of an earlier one's words
    * comes back */
   for (i = 0; i < 70000u; i++)
   {
      pgxp_picture_put(&s, 0x05000000u + (i & 1u), 1.0f, 2.0f, 3.0f);
      pgxp_picture_end(&s);
   }
   check(none(&s, 0x04000010u) && has(&s, 0x05000001u, 1.0f, 2.0f, 3.0f),
         "after 70000 pictures only the last ones' vertices are found");

   {
      /* a letter's half (its corners on one row and one column) and a
       * projected face */
      static const int16_t tx[3] = { 28, 34, 28 }, ty[3] = { 62, 62, 70 };
      static const int16_t ux[3] = { 34, 28, 34 }, uy[3] = { 62, 70, 70 };
      static const int16_t fx[3] = { 36, 24, 19 }, fy[3] = { 63, 62, 58 };
      static const int16_t gx[3] = { 10, 20, 30 }, gy[3] = { 50, 50, 60 };
      check(pgxp_picture_upright(tx, ty) && pgxp_picture_upright(ux, uy),
            "half an upright rectangle is one, either half");
      check(!pgxp_picture_upright(fx, fy) && !pgxp_picture_upright(gx, gy),
            "a face askew is not, nor one with a level edge alone");
   }

   pgxp_picture_free(&s);
   check(none(&s, 0x02000000u + 999), "freed tables find nothing");

   if (pgxp_picture_test_failures)
   {
      printf("pgxp_picture: %d failed\n", pgxp_picture_test_failures);
      return 1;
   }
   printf("pgxp_picture: ok\n");
   return 0;
}
