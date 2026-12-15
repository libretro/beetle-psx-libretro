/* The packed formats PATCH_MANAGER_UNPACK_PORT unpacks
 * (patch_manager/patch_manager_unpack.c), on the host:
 *  - LZSS with its count: literals, a reference into what was written, a
 *    reference to before the first byte (a zero for each byte before it,
 *    more than its length if it is that far back, then the rest of its
 *    length copied), the count ending after a flag byte, after a literal
 *    and after a reference; a count past the bytes there, a reference cut
 *    short and no room for what it writes give nothing;
 *  - a gzip member with a file name in its header, the bytes it takes
 *    reported to the member's end; one cut short, one that is not gzip
 *    and no room give nothing.
 *
 *   cc -std=c89 -Wall -DHAVE_CHD -I../../libretro-common/include \
 *      -o pm_unpack_test pm_unpack_test.c \
 *      ../../patch_manager/patch_manager_unpack.c \
 *      ../../libretro-common/encodings/encoding_deflate.c
 *   ./pm_unpack_test */
#include <stdio.h>
#include <string.h>
#include "../../patch_manager/patch_manager_unpack.h"

static int failures;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      failures++;
   }
}

/* a stream: its count before it */
static size_t stream(uint8_t *s, const uint8_t *body, size_t n)
{
   s[0] = (uint8_t)n;
   s[1] = (uint8_t)(n >> 8);
   s[2] = (uint8_t)(n >> 16);
   s[3] = (uint8_t)(n >> 24);
   memcpy(s + 4, body, n);
   return n + 4;
}

/* the two bytes of a reference: the window position of the byte o bytes
 * back from the place p it is written at, and its length */
static void ref(uint8_t *b, size_t p, size_t back, size_t len)
{
   size_t pos = (p - back + 0xFEEu) & 0xFFFu;
   b[0] = (uint8_t)pos;
   b[1] = (uint8_t)(((pos >> 4) & 0xF0u) | (len - 3u));
}

static const uint8_t gz_member[] = {
   0x1f, 0x8b, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x76, 0x2e,
   0x62, 0x69, 0x6e, 0x00, 0x2b, 0xc9, 0x48, 0x55, 0x28, 0xcd, 0x2b, 0x48,
   0x4c, 0xce, 0x56, 0x28, 0xc8, 0x2f, 0x2a, 0xb1, 0x52, 0x28, 0xa1, 0x85,
   0x00, 0x03, 0x23, 0x13, 0x33, 0x0b, 0x2b, 0x1b, 0x3b, 0x07, 0x27, 0x17,
   0x37, 0x0f, 0x2f, 0x1f, 0xbf, 0x80, 0xa0, 0x90, 0xb0, 0x88, 0xa8, 0x98,
   0xb8, 0x84, 0xa4, 0x94, 0xb4, 0x8c, 0xac, 0x9c, 0xbc, 0x82, 0xa2, 0x92,
   0xb2, 0x8a, 0xaa, 0x9a, 0x3a, 0x00, 0x37, 0x9a, 0x67, 0xba, 0x8e, 0x00,
   0x00, 0x00
};

static void lzss(void)
{
   uint8_t s[64], out[64], b[32];
   size_t used, n, w;

   /* "abc" then a reference three back, six long: abcabcabc */
   b[0] = 0x07;                     /* literal, literal, literal, ref */
   b[1] = 'a'; b[2] = 'b'; b[3] = 'c';
   ref(b + 4, 3, 3, 6);
   n = stream(s, b, 6);
   w = pm_unpack_lzss32(s, n, out, sizeof(out), &used);
   check(w == 9 && !memcmp(out, "abcabcabc", 9),
         "literals and a reference into what was written");
   check(used == n, "the stream taken to its count");

   /* a reference two before the first byte, three long, after one
    * literal: a zero for each of the two (the 'x' is one back of three),
    * then one copied from the start */
   b[0] = 0x01;
   b[1] = 'x';
   ref(b + 2, 1, 3, 3);
   n = stream(s, b, 4);
   w = pm_unpack_lzss32(s, n, out, sizeof(out), &used);
   check(w == 4 && out[0] == 'x' && out[1] == 0 && out[2] == 0
         && out[3] == 'x', "a reference before the start writes zeros");

   /* one five before the start, three long: five zeros, nothing copied */
   b[0] = 0x00;
   ref(b + 1, 0, 5, 3);
   n = stream(s, b, 3);
   memset(out, 0x55, sizeof(out));
   w = pm_unpack_lzss32(s, n, out, sizeof(out), &used);
   check(w == 5 && !out[0] && !out[4] && out[5] == 0x55,
         "a zero for each byte before the start, past its length");

   /* the count ends after a flag byte */
   b[0] = 0x01;
   n = stream(s, b, 1);
   w = pm_unpack_lzss32(s, n, out, sizeof(out), &used);
   check(w == 0 && used == 5, "a count ending after a flag byte");

   /* a count past the bytes there */
   b[0] = 0xFF; b[1] = 'a';
   n = stream(s, b, 2);
   s[0] = 9;
   check(!pm_unpack_lzss32(s, n, out, sizeof(out), &used),
         "a count past the bytes there gives nothing");

   /* a reference cut short by the count */
   b[0] = 0x00; b[1] = 0x12;
   n = stream(s, b, 2);
   check(!pm_unpack_lzss32(s, n, out, sizeof(out), &used),
         "a reference cut short gives nothing");

   /* no room */
   b[0] = 0x07;
   b[1] = 'a'; b[2] = 'b'; b[3] = 'c';
   ref(b + 4, 3, 3, 6);
   n = stream(s, b, 6);
   check(!pm_unpack_lzss32(s, n, out, 8, &used),
         "no room for what it writes gives nothing");
}

static void gzip(void)
{
   uint8_t out[256], bad[sizeof(gz_member)];
   size_t used, w, i;
   const char *text = "the unpack port: ";

   w = pm_unpack_gzip(gz_member, sizeof(gz_member), out, sizeof(out),
         &used);
   check(w == 142, "a gzip member with a file name");
   for (i = 0; i < 102 && w == 142; i++)
      if (out[i] != (uint8_t)text[i % 17])
         break;
   check(i == 102 && out[102] == 0 && out[141] == 39,
         "its bytes as they were packed");
   check(used == sizeof(gz_member) - 8,
         "taken to the member's end, its trailer left");

   check(!pm_unpack_gzip(gz_member, sizeof(gz_member) - 20, out,
            sizeof(out), &used), "a member cut short gives nothing");
   memcpy(bad, gz_member, sizeof(bad));
   bad[1] = 0;
   check(!pm_unpack_gzip(bad, sizeof(bad), out, sizeof(out), &used),
         "bytes that are not gzip give nothing");
   check(!pm_unpack_gzip(gz_member, sizeof(gz_member), out, 100, &used),
         "no room gives nothing");
}

int main(void)
{
   lzss();
   gzip();
   if (failures)
   {
      printf("pm_unpack: %d failed\n", failures);
      return 1;
   }
   printf("pm_unpack: ok\n");
   return 0;
}
