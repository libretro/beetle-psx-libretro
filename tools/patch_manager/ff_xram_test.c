/* The modules kept unpacked in the memory past the console's own
 * (patch_manager/ff7/ff_xram.c) on the host, in memory of its own: the
 * first read of a file is let through and the module it brings is kept;
 * a later read of the same file is served, into whichever buffer it
 * asks for, with the bytes the read would have brought; the unpack after
 * it writes the same bytes the unpack itself writes and clears the same
 * span after them; an unpack to another place, or one with no read
 * served before it, is not served; a file too small to be a module is
 * not kept; with the slots or the memory full nothing more is kept and
 * what is kept still serves; and memory not holding this layout is
 * started empty.
 *
 *   cc -std=c89 -pedantic -Wall -o ff_xram_test ff_xram_test.c
 *   ./ff_xram_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;

#define FF_TEST_SLOTS 4u
#define FF_TEST_MEM   0x40000u
#define FF_TEST_DATA  0x10000u

static u8  ff_test_mem[FF_TEST_MEM];
static u32 ff_test_head[16];
static u32 ff_test_dir[FF_TEST_SLOTS * 8u];

#define XRAM_HOST
#define FF_XR_PTR   size_t
#define FF_XR_HEAD  ((volatile u32 *)ff_test_head)
#define FF_XR_DIR   ((volatile u32 *)ff_test_dir)
#define FF_XR_DATA  FF_TEST_DATA
#define FF_XR_END   FF_TEST_MEM
#define FF_XR_AT(a) (ff_test_mem + (a))
#define FF_XR_SLOTS FF_TEST_SLOTS
#define FF_XR_MIN   0x100u
#include "../../patch_manager/ff7/ff_xram.c"

static int ff_failures;

#define FF_CHECK(cond, what) \
   do { \
      if (!(cond)) \
      { \
         printf("FAIL: %s\n", what); \
         ff_failures++; \
      } \
   } while (0)

/* Where a read puts a file and where a module is unpacked, as the game
 * has them: two staging buffers and the one place a module runs from */
#define FF_BLOB_A 0x00100u
#define FF_BLOB_B 0x04100u
#define FF_DEST   0x08100u

/* A file on the disc, known from its position: an eight byte header of
 * the unpacked length and the length cleared after it, then the packed
 * bytes */
static void ff_file(u32 lba, u32 len, u32 usz, u32 bss, u8 *out)
{
   u32 i;
   out[0] = (u8)usz; out[1] = (u8)(usz >> 8);
   out[2] = (u8)(usz >> 16); out[3] = (u8)(usz >> 24);
   out[4] = (u8)bss; out[5] = (u8)(bss >> 8);
   out[6] = (u8)(bss >> 16); out[7] = (u8)(bss >> 24);
   for (i = 8; i < len; i++)
      out[i] = (u8)(lba * 29u + i * 11u + (i >> 7));
}

/* What the game's own unpack writes from that file: the unpacked bytes,
 * then the span after them cleared from the word the length rounds down
 * to, as the game's routine does */
static void ff_unpack(u32 lba, u32 usz, u32 bss, u8 *out)
{
   u32 i;
   for (i = 0; i < usz; i++)
      out[i] = (u8)(lba * 7u + i * 13u + (i >> 5));
   for (i = 0; i < (bss >> 2) * 4u; i++)
      out[(usz & ~3u) + i] = 0;
}

/* A whole load as the game does it: the read, then the unpack, with this
 * patch between. Gives back 1 where the read was served */
static int ff_load(u32 lba, u32 len, u32 usz, u32 bss, u32 blob, u32 dest)
{
   int served_read, served_unpack;
   served_read = (int)ff_xram_read(lba, len, blob);
   if (!served_read)
      /* the drive brings the file in, as it always would */
      ff_file(lba, len, usz, bss, ff_test_mem + blob);
   served_unpack = (int)ff_xram_serve(blob, dest);
   if (!served_unpack)
   {
      ff_unpack(lba, usz, bss, ff_test_mem + dest);
      ff_xram_keep(blob, dest);
   }
   return served_read | (served_unpack << 1);
}

/* The read puts the file where the game asks for it, so a read that is
 * served must leave the buffer holding the file */
static int ff_blob_is(u32 lba, u32 len, u32 usz, u32 bss, u32 blob)
{
   static u8 want[0x4000];
   if (len > sizeof want)
      return 0;
   ff_file(lba, len, usz, bss, want);
   return !memcmp(ff_test_mem + blob, want, len);
}

static int ff_dest_is(u32 lba, u32 usz, u32 bss, u32 dest)
{
   static u8 want[0x8000];
   u32 n = (usz & ~3u) + (bss >> 2) * 4u;
   if (n > sizeof want)
      return 0;
   memset(want, 0x5A, n);
   ff_unpack(lba, usz, bss, want);
   return !memcmp(ff_test_mem + dest, want, n);
}

static void ff_reset(void)
{
   memset(ff_test_head, 0, sizeof ff_test_head);
   memset(ff_test_dir, 0, sizeof ff_test_dir);
   memset(ff_test_mem, 0, sizeof ff_test_mem);
}

int main(void)
{
   /* a module: 0x800 bytes on the disc, 0x2000 unpacked, 0x800 cleared
    * after it; and another, from another place on the disc */
   const u32 lba1 = 0x4523u, len1 = 0x800u, usz1 = 0x2000u, bss1 = 0x800u;
   const u32 lba2 = 0xD6D8u, len2 = 0x600u, usz2 = 0x1800u, bss2 = 0x400u;
   u32 r;

   ff_reset();

   /* nothing is kept: the read is let through, and the module the
    * unpack writes is kept */
   r = ff_load(lba1, len1, usz1, bss1, FF_BLOB_A, FF_DEST);
   FF_CHECK(r == 0, "the first read of a file is let through");
   FF_CHECK(FF_XR_HEAD[0] == FF_XR_MAGIC, "the memory says it holds this layout");
   FF_CHECK(xr_find(lba1, len1) != 0, "the module is kept");

   /* the same file again, into the other buffer: served, with the bytes
    * the read would have brought, and the unpack served from what is
    * kept */
   memset(ff_test_mem + FF_BLOB_B, 0x5A, len1);
   memset(ff_test_mem + FF_DEST, 0x5A, (usz1 & ~3u) + (bss1 >> 2) * 4u);
   r = (u32)ff_xram_read(lba1, len1, FF_BLOB_B);
   FF_CHECK(r == 1, "a read of a file that is kept is served");
   FF_CHECK(ff_blob_is(lba1, len1, usz1, bss1, FF_BLOB_B),
         "a served read leaves the buffer holding the file");
   FF_CHECK(ff_xram_serve(FF_BLOB_B, FF_DEST) == 1,
         "the unpack after it is served");
   FF_CHECK(ff_dest_is(lba1, usz1, bss1, FF_DEST),
         "a served unpack writes what the unpack writes and clears after it");

   /* a second module beside the first */
   r = ff_load(lba2, len2, usz2, bss2, FF_BLOB_A, FF_DEST);
   FF_CHECK(r == 0, "the first read of another file is let through");
   r = ff_load(lba2, len2, usz2, bss2, FF_BLOB_B, FF_DEST);
   FF_CHECK(r == 3, "its next read and unpack are both served");
   FF_CHECK(ff_dest_is(lba2, usz2, bss2, FF_DEST),
         "and write what the unpack writes");
   FF_CHECK(ff_load(lba1, len1, usz1, bss1, FF_BLOB_A, FF_DEST) == 3,
         "the first module is still served after the second went in");

   /* an unpack of a served read to another place is not served: the
    * module kept is the one unpacked where it was unpacked before */
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A) == 1, "the read is served");
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST + 0x10000u) == 0,
         "an unpack to another place is not served");
   /* and one with no read served before it */
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) == 0,
         "an unpack with no read served before it is not served");
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A) == 1, "the read is served again");
   FF_CHECK(ff_xram_serve(FF_BLOB_B, FF_DEST) == 0,
         "an unpack of another buffer is not served");

   /* a file too small to be a module is not kept */
   FF_CHECK(ff_load(0x1111u, 0x80u, 0x40u, 0x10u, FF_BLOB_A, FF_DEST) == 0,
         "a small file's read is let through");
   FF_CHECK(xr_find(0x1111u, 0x80u) == 0, "a small file is not kept");
   FF_CHECK(ff_load(0x1111u, 0x80u, 0x40u, 0x10u, FF_BLOB_A, FF_DEST) == 0,
         "and its next read is let through too");

   /* the slots fill up: nothing more is kept, and what is kept serves */
   {
      u32 i, kept = 0;
      for (i = 0; i < FF_TEST_SLOTS + 4u; i++)
         if (ff_load(0x2000u + i * 0x40u, 0x400u, 0x1000u, 0x100u,
                  FF_BLOB_A, FF_DEST) == 0
               && xr_find(0x2000u + i * 0x40u, 0x400u))
            kept++;
      FF_CHECK(xr_find(lba1, len1) != 0,
            "a module kept before the slots filled is kept");
      FF_CHECK(ff_load(lba1, len1, usz1, bss1, FF_BLOB_B, FF_DEST) == 3,
            "and is still served with the slots full");
      FF_CHECK(kept <= FF_TEST_SLOTS, "no more slots are filled than there are");
   }

   /* memory holding something else is started empty */
   FF_XR_HEAD[0] = 0x12345678u;
   xr_pending    = 7u;
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A) == 0,
         "with the memory holding something else the read is let through");
   FF_CHECK(FF_XR_HEAD[0] == FF_XR_MAGIC, "and it is started empty");
   FF_CHECK(xr_pending == 0, "with nothing left over from before");
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) == 0,
         "and no unpack is served from it");

   /* an unpacked length that is not whole words: the bytes are all
    * there and the clearing starts at the word the length rounds down
    * to, over the last of them, as the game's own unpack does */
   ff_reset();
   FF_CHECK(ff_load(0x3333u, 0x400u, 0x1002u, 0x100u, FF_BLOB_A, FF_DEST) == 0,
         "the first read of a file of part words is let through");
   FF_CHECK(ff_load(0x3333u, 0x400u, 0x1002u, 0x100u, FF_BLOB_B, FF_DEST) == 3,
         "its next read and unpack are served");
   FF_CHECK(ff_dest_is(0x3333u, 0x1002u, 0x100u, FF_DEST),
         "and write the same bytes as the unpack");

   if (ff_failures)
      printf("ff_xram: %d FAILED\n", ff_failures);
   else
      printf("ff_xram: ok\n");
   return ff_failures ? 1 : 0;
}
