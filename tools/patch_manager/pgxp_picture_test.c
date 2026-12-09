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

static int has(const pgxp_picture_state *s, uint32_t key, float x, float y,
      float z)
{
   float a = 0, b = 0, c = 0;
   return pgxp_picture_get(s, key, &a, &b, &c) && a == x && b == y && c == z;
}

static int none(const pgxp_picture_state *s, uint32_t key)
{
   float a, b, c;
   return !pgxp_picture_get(s, key, &a, &b, &c);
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
   check(has(&s, 0x00100020u, 32.25f, 16.5f, 1000.0f),
         "the next picture's vertices leave the drawn one alone");
   pgxp_picture_end(&s);
   check(has(&s, 0x00200040u, 64.0f, 32.0f, 500.0f),
         "the same vertex put twice is kept");
   check(none(&s, 0x00300050u),
         "two vertices with one screen word are refused");
   check(none(&s, 0x00100020u), "a sent picture retires the one before");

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
   for (i = ok = 0; i < 999; i++)
      ok += none(&s, 0x02000000u + i);
   check(ok == 999 && has(&s, 0x02000000u + 999, 1.0f, 1.0f, 999.0f),
         "only the last picture's vertices are found");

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
