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
/* the patch's own words, the first its setting, and the core's answer at
 * the port: 1 while it would bring a stretch of the disc */
static u32 ff_test_state[16];
static u32 ff_test_port;
static u32 ff_test_image_reads;
static void ff_test_port_write(u32 address);

#define XRAM_HOST
#define FF_XR_PTR   size_t
#define FF_XR_HEAD  ((volatile u32 *)ff_test_head)
#define FF_XR_DIR   ((volatile u32 *)ff_test_dir)
#define FF_XR_DATA  FF_TEST_DATA
#define FF_XR_END   FF_TEST_MEM
#define FF_XR_AT(a) (ff_test_mem + (a))
#define FF_XR_SLOTS FF_TEST_SLOTS
#define FF_XR_MIN   0x100u
#define FF_XR_STATE ff_test_state
#define FF_XR_PORT_READ()   ff_test_port
#define FF_XR_PORT_WRITE(v) ff_test_port_write(v)
/* the game's loader: its state, the sectors still to come and the next
 * one of a read that unpacks as it comes, its ring and its unpacker's
 * input, and the position the drive is to go on from */
static u32 ff_test_ld_state, ff_test_ld_sectors, ff_test_ld_lba;
static u32 ff_test_ld_in, ff_test_topos;
#define FF_LD_STATE      ff_test_ld_state
#define FF_LD_SECTORS    ff_test_ld_sectors
#define FF_LD_LBA        ff_test_ld_lba
#define FF_LD_RING       0x3A000u
#define FF_LD_IN         ff_test_ld_in
#define FF_LD_TOPOS(l)   (ff_test_topos = (l))
/* the kernel's count of vertical blanks */
static u32 ff_test_vcount;
#define FF_LD_VCOUNT     ff_test_vcount
/* where the game's unpacker writes, and its GPU's queue still running */
static u32 ff_test_ld_out, ff_test_gpu_busy;
#define FF_LD_OUT        ff_test_ld_out
#define FF_LD_GPU_BUSY() ff_test_gpu_busy
/* the console's RAM is the test's memory */
#define FF_XR_RAM_BASE   0u
#define FF_XR_RAM_END    FF_TEST_MEM
/* the core at PATCH_MANAGER_UNPACK_PORT: the formats it has (0 for none)
 * and its unpack, by the core's own code (ff_test_unpack_write) */
static u32 ff_test_formats, ff_test_unpacks;
static void ff_test_unpack_write(u32 address);
#define FF_XR_UNPACK_READ()   ff_test_formats
#define FF_XR_UNPACK_WRITE(v) ff_test_unpack_write(v)
/* the swirl into a battle: its mode word and its step */
static unsigned short ff_test_sw_mode;
static u32 ff_test_sw_step;
#define FF_SW_MODE       ff_test_sw_mode
#define FF_SW_STEP       ff_test_sw_step
#include "../../patch_manager/ff7/ff_xram.c"
#include "../../patch_manager/patch_manager_unpack.h"

/* A gzip member, behind a module's header in the tests of the core's
 * unpack: 142 bytes, the first 102 "the unpack port: " over and over */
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

/* A stream of LZSS on the disc, at FF_LZ_LBA: "abc", a reference that
 * makes it "abcabcabc" */
#define FF_LZ_LBA 3000u
static const u8 ff_lz[] = { 6, 0, 0, 0, 0x07, 'a', 'b', 'c', 0xEE, 0xF3 };

static void ff_test_unpack_write(u32 address)
{
   u32 *req = ff_test_state + 4;
   u32 kind = req[0] & ~FF_XR_IMAGE, from = req[1], len = req[2];
   u32 dest = req[3], room = req[4];
   static u8 out[0x1000];
   const u8 *src;
   size_t used = 0, wrote = 0;
   (void)address;
   req[5] = req[6] = 0;
   if (room > sizeof out)
      room = sizeof out;
   if (!(ff_test_formats & (1u << kind)) || dest > FF_TEST_MEM - room)
      return;
   if (req[0] & FF_XR_IMAGE)
   {
      if (from != FF_LZ_LBA || !ff_test_port)
         return;
      src = ff_lz;
      len = sizeof ff_lz;
   }
   else
   {
      if (from > FF_TEST_MEM || len > FF_TEST_MEM - from)
         return;
      src = ff_test_mem + from;
   }
   wrote = kind == FF_XR_LZSS32
      ? pm_unpack_lzss32(src, len, out, room, &used)
      : pm_unpack_gzip(src, len, out, room, &used);
   if (!wrote)
      return;
   memcpy(ff_test_mem + dest, out, wrote);
   req[5] = (u32)wrote;
   req[6] = (u32)used;
   ff_test_unpacks++;
}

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

/* The files the test puts on the disc, so that the drive and the core
 * bring the same bytes for the same place on it */
#define FF_TEST_FILES 8u
static u32 ff_test_lba[FF_TEST_FILES];
static u32 ff_test_len[FF_TEST_FILES];
static u32 ff_test_usz[FF_TEST_FILES];
static u32 ff_test_bss[FF_TEST_FILES];
static unsigned ff_test_nfiles;

static void ff_file(u32 lba, u32 len, u32 usz, u32 bss, u8 *out);

static void ff_test_put_on_disc(u32 lba, u32 len, u32 usz, u32 bss)
{
   unsigned i;
   for (i = 0; i < ff_test_nfiles; i++)
      if (ff_test_lba[i] == lba)
         return;
   if (ff_test_nfiles >= FF_TEST_FILES)
      return;
   i = ff_test_nfiles++;
   ff_test_lba[i] = lba; ff_test_len[i] = len;
   ff_test_usz[i] = usz; ff_test_bss[i] = bss;
}

/* The core at PATCH_MANAGER_READ_PORT: the stretch of the disc straight
 * into the console's RAM, and the fourth word written back */
static void ff_test_port_write(u32 address)
{
   u32 *req = ff_test_state + 4;
   u32 lba = req[0], len = req[1], dest = req[2];
   unsigned i;
   (void)address;
   req[3] = 0;
   if (!ff_test_port)
      return;
   for (i = 0; i < ff_test_nfiles; i++)
      if (ff_test_lba[i] == lba && ff_test_len[i] == len
            && len <= FF_TEST_MEM && dest <= FF_TEST_MEM - len)
      {
         ff_file(lba, len, ff_test_usz[i], ff_test_bss[i],
               ff_test_mem + dest);
         req[3] = 1;
         ff_test_image_reads++;
         return;
      }
}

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
   ff_test_put_on_disc(lba, len, usz, bss);
   served_read = (int)ff_xram_read(lba, len, blob, 0);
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
   memset(ff_test_state, 0, sizeof ff_test_state);
   ff_test_nfiles      = 0;
   ff_test_port        = 0;
   ff_test_image_reads = 0;
   ff_test_formats     = 0;
   ff_test_unpacks     = 0;
   ff_test_gpu_busy    = 0;
}

/* The two settings the patch works under: what is loaded may be kept
 * past 2 MiB (the expansion RAM option), and the core will bring a
 * stretch of the disc (Fast I/O) */
static void ff_settings(int resident, int fast_io)
{
   ff_test_state[0] = resident ? FF_XR_RESIDENT : 0;
   ff_test_port     = fast_io ? 1u : 0u;
}

/* A console of 2 MiB has no memory past it: what this patch would keep
 * there is the game's own words. They are put here as the game's, and
 * nothing may change them */
static u32 ff_arena_head[16];
static u32 ff_arena_dir[FF_TEST_SLOTS * 8u];

static void ff_arena_is_the_game_s(void)
{
   unsigned i;
   for (i = 0; i < sizeof ff_test_head / sizeof *ff_test_head; i++)
      ff_test_head[i] = 0x900D0000u + i;
   for (i = 0; i < sizeof ff_test_dir / sizeof *ff_test_dir; i++)
      ff_test_dir[i] = 0x5EED0000u + i;
   /* the worst of it: the game's words there read as a read of this
    * patch's own waiting for its unpack */
   xr_lba  = 0x1234u;
   xr_len  = 0x800u;
   xr_blob = FF_BLOB_A;
   memcpy(ff_arena_head, ff_test_head, sizeof ff_arena_head);
   memcpy(ff_arena_dir, ff_test_dir, sizeof ff_arena_dir);
}

static int ff_arena_untouched(void)
{
   return !memcmp(ff_test_head, ff_arena_head, sizeof ff_arena_head)
      && !memcmp(ff_test_dir, ff_arena_dir, sizeof ff_arena_dir);
}

int main(void)
{
   /* a module: 0x800 bytes on the disc, 0x2000 unpacked, 0x800 cleared
    * after it; and another, from another place on the disc */
   const u32 lba1 = 0x4523u, len1 = 0x800u, usz1 = 0x2000u, bss1 = 0x800u;
   const u32 lba2 = 0xD6D8u, len2 = 0x600u, usz2 = 0x1800u, bss2 = 0x400u;
   u32 r;

   ff_reset();
   /* what is kept is kept; the core brings nothing of its own yet */
   ff_settings(1, 0);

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
   r = (u32)ff_xram_read(lba1, len1, FF_BLOB_B, 0);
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
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 1, "the read is served");
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST + 0x10000u) == 0,
         "an unpack to another place is not served");
   /* and one with no read served before it */
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) == 0,
         "an unpack with no read served before it is not served");
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 1, "the read is served again");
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
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 0,
         "with the memory holding something else the read is let through");
   FF_CHECK(FF_XR_HEAD[0] == FF_XR_MAGIC, "and it is started empty");
   FF_CHECK(xr_pending == 0, "with nothing left over from before");
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) == 0,
         "and no unpack is served from it");

   /* an unpacked length that is not whole words: the bytes are all
    * there and the clearing starts at the word the length rounds down
    * to, over the last of them, as the game's own unpack does */
   ff_reset();
   ff_settings(1, 0);
   FF_CHECK(ff_load(0x3333u, 0x400u, 0x1002u, 0x100u, FF_BLOB_A, FF_DEST) == 0,
         "the first read of a file of part words is let through");
   FF_CHECK(ff_load(0x3333u, 0x400u, 0x1002u, 0x100u, FF_BLOB_B, FF_DEST) == 3,
         "its next read and unpack are served");
   FF_CHECK(ff_dest_is(0x3333u, 0x1002u, 0x100u, FF_DEST),
         "and write the same bytes as the unpack");

   /* Fast I/O with nothing kept: the core brings the file and the
    * memory past 2 MiB, which a console of 2 MiB does not have, is not
    * touched at all */
   ff_reset();
   ff_settings(0, 1);
   ff_arena_is_the_game_s();
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 0,
         "a read of a file the core does not have is let through");
   ff_test_put_on_disc(lba1, len1, usz1, bss1);
   memset(ff_test_mem + FF_BLOB_A, 0x5A, len1);
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 1,
         "a read the core can do is served");
   FF_CHECK(ff_test_image_reads == 1, "and the core did it once");
   FF_CHECK(ff_blob_is(lba1, len1, usz1, bss1, FF_BLOB_A),
         "with the bytes the drive would have brought");
   FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) == 0,
         "the unpack after it is the game's own");
   ff_unpack(lba1, usz1, bss1, ff_test_mem + FF_DEST);
   ff_xram_keep(FF_BLOB_A, FF_DEST);
   FF_CHECK(ff_arena_untouched(),
         "and nothing past the console's 2 MB is touched");

   /* a read with something to call when it is there: the game goes on
    * while it runs and is told by that call, which is the loader's to
    * make, so it is posted as ever and done after (ff_xram_done) */
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0xDEADu) == 2u,
         "a read with a call to make when it is there is posted as ever");
   FF_CHECK(ff_test_image_reads == 1, "and the core is not asked for it yet");

   /* neither: every read is the drive's as ever */
   ff_reset();
   ff_settings(0, 0);
   ff_arena_is_the_game_s();
   ff_test_put_on_disc(lba1, len1, usz1, bss1);
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0) == 0,
         "with neither setting on the read is let through");
   FF_CHECK(ff_test_image_reads == 0, "and the core is not asked");
   FF_CHECK(ff_arena_untouched(), "and nothing past 2 MB is touched");

   /* both: the first load comes from the core and is kept, the next
    * from what is kept, without the core */
   ff_reset();
   ff_settings(1, 1);
   FF_CHECK(ff_load(lba1, len1, usz1, bss1, FF_BLOB_A, FF_DEST) == 1,
         "with both on the first read is the core's and the unpack the game's");
   FF_CHECK(ff_test_image_reads == 1, "the core brought it");
   FF_CHECK(xr_find(lba1, len1) != 0, "and it was kept");
   FF_CHECK(ff_load(lba1, len1, usz1, bss1, FF_BLOB_B, FF_DEST) == 3,
         "the next read and unpack are both served from what is kept");
   FF_CHECK(ff_test_image_reads == 1, "without asking the core again");
   FF_CHECK(ff_dest_is(lba1, usz1, bss1, FF_DEST),
         "and write what the unpack writes");

   /* the core refusing part way: the drive reads as ever */
   ff_reset();
   ff_settings(1, 1);
   ff_test_put_on_disc(lba2, len2, usz2, bss2);
   ff_test_port = 0;
   FF_CHECK(ff_load(lba2, len2, usz2, bss2, FF_BLOB_A, FF_DEST) == 0,
         "with the core refusing the read is let through");
   FF_CHECK(xr_find(lba2, len2) != 0,
         "and what the drive brought is still kept");
   ff_test_port = 1;
   FF_CHECK(ff_load(lba2, len2, usz2, bss2, FF_BLOB_B, FF_DEST) == 3,
         "and serves the next load without the core");
   FF_CHECK(ff_test_image_reads == 0, "which never asked it");

   /* A read that unpacks as it comes: each nine sectors from the disc
    * image into the ring, as the stub hands them to the unpacker, until
    * it wants no more; the loader then on to its own end */
   {
      u32 got, more, n = 0;
      ff_reset();
      ff_settings(0, 1);
      ff_test_put_on_disc(1000u, 9u * 2048u, 0, 0);
      ff_test_put_on_disc(1009u, 9u * 2048u, 0, 0);
      ff_test_put_on_disc(1018u, 2u * 2048u, 0, 0);
      ff_test_ld_state = FF_LD_STREAM; ff_test_ld_sectors = 20u;
      ff_test_ld_lba = 1000u; ff_test_topos = 0xFFFFFFFFu;
      ff_test_image_reads = 0;
      got = ff_xram_chunk(1u);
      while (got)
      {
         n++;
         FF_CHECK(ff_test_ld_in == FF_LD_RING,
               "each nine is handed to the unpacker from the ring");
         more = n < 3u;
         if (!ff_xram_stepped(more))
            break;
         got = ff_xram_chunk(0);
      }
      FF_CHECK(n == 3u && ff_test_image_reads == 3u,
            "twenty sectors are nine, nine and two from the core");
      FF_CHECK(ff_test_ld_lba == 1027u && ff_test_ld_sectors == 20u - 27u,
            "the loader's count and place as its own nines leave them");
      FF_CHECK(ff_test_ld_state == FF_LD_DONE,
            "and the loader on to its own end");
      FF_CHECK(ff_test_topos == 0xFFFFFFFFu, "the drive told nothing");

      ff_test_ld_state = FF_LD_READ;
      FF_CHECK(!ff_xram_chunk(1u), "only a read that unpacks as it comes");

      /* the core refusing the second nine: the drive goes on from it */
      ff_reset();
      ff_settings(0, 1);
      ff_test_put_on_disc(1000u, 9u * 2048u, 0, 0);
      ff_test_ld_state = FF_LD_STREAM; ff_test_ld_sectors = 20u;
      ff_test_ld_lba = 1000u; ff_test_topos = 0xFFFFFFFFu;
      FF_CHECK(ff_xram_chunk(1u) && ff_xram_stepped(1u),
            "the first nine from the core");
      FF_CHECK(!ff_xram_chunk(0), "the second refused");
      FF_CHECK(ff_test_topos == 1009u && ff_test_ld_state == FF_LD_STREAM,
            "the drive goes on from the second nine");

      /* the core refusing the first: the read the game set is the drive's */
      ff_test_ld_sectors = 20u; ff_test_ld_lba = 1000u;
      ff_test_topos = 0xFFFFFFFFu; ff_test_port = 0;
      FF_CHECK(!ff_xram_chunk(1u) && ff_test_topos == 0xFFFFFFFFu,
            "with the core refusing the drive reads it from its start");
   }

   /* A read that unpacks as it comes is held from the core for as long as
    * the drive would take to seek: the game goes on using the buffer it
    * unpacks into for a while after posting it */
   {
      u32 i, early = 0;
      ff_reset();
      ff_settings(0, 1);
      ff_test_ld_state = FF_LD_STREAM; ff_test_ld_sectors = 20u;
      ff_test_ld_lba = 1000u; ff_test_vcount = 0xFFFFFFFEu;
      for (i = 0; i < FF_LD_SEEK_FIELDS; i++, ff_test_vcount++)
         if (ff_xram_seek())
            early++;
      FF_CHECK(!early, "a read just posted is held a few fields");
      FF_CHECK(ff_xram_seek(), "then its sectors may come");
      FF_CHECK(ff_xram_seek(), "and go on coming");

      /* done, then the same file again: held again */
      ff_xram_stepped(0);
      ff_test_ld_state = FF_LD_STREAM;
      FF_CHECK(!ff_xram_seek(), "the same file read again is held again");

      /* another file posted while one was held: its own hold */
      ff_test_vcount += 10u;
      ff_test_ld_lba = 2000u;
      FF_CHECK(!ff_xram_seek(), "another file has a hold of its own");

      /* the core refusing: the drive goes on, and a read after is held */
      ff_test_vcount += FF_LD_SEEK_FIELDS;
      ff_test_port = 0;
      FF_CHECK(ff_xram_seek() && !ff_xram_chunk(1u),
            "the core refusing leaves the read to the drive");
      ff_test_port = 1;
      FF_CHECK(!ff_xram_seek(), "and the next read of it is held again");

      ff_test_ld_state = FF_LD_READ;
      FF_CHECK(ff_xram_seek(), "only a read that unpacks as it comes");
   }

   /* The core unpacking: a module's gzip member written where the game's
    * unpack writes it and the span after it cleared; a stream of LZSS
    * unpacked whole, the loader left as its nines would leave it. Without
    * the format, or without Fast I/O, the game's own */
   {
      u8 *blob = ff_test_mem + FF_BLOB_A, *dest = ff_test_mem + FF_DEST;
      u32 i, ok;
      ff_reset();
      ff_settings(0, 1);
      blob[0] = 142; blob[1] = blob[2] = blob[3] = 0;
      blob[4] = 16;  blob[5] = blob[6] = blob[7] = 0;
      memcpy(blob + 8, gz_member, sizeof gz_member);
      memset(dest, 0x5A, 0x200);
      FF_CHECK(!ff_xram_serve(FF_BLOB_A, FF_DEST) && dest[0] == 0x5A,
            "without the format the game unpacks a module");
      ff_test_formats = (1u << FF_XR_GZIP) | (1u << FF_XR_LZSS32);
      FF_CHECK(ff_xram_serve(FF_BLOB_A, FF_DEST) && ff_test_unpacks == 1u,
            "the core unpacks a module");
      for (ok = 1, i = 0; i < 102; i++)
         if (dest[i] != (u8)"the unpack port: "[i % 17])
            ok = 0;
      FF_CHECK(ok && dest[102] == 0 && dest[139] == 37,
            "its bytes where the game's go");
      for (ok = 1, i = 140; i < 156; i++)
         if (dest[i])
            ok = 0;
      FF_CHECK(ok && dest[156] == 0x5A,
            "the span after it cleared from the word it rounds down to");
      ff_settings(0, 0);
      FF_CHECK(!ff_xram_serve(FF_BLOB_A, FF_DEST),
            "without Fast I/O the game unpacks it");

      /* a stream: held, then unpacked whole once the GPU is done */
      ff_reset();
      ff_settings(0, 1);
      ff_test_formats = 1u << FF_XR_LZSS32;
      ff_test_put_on_disc(FF_LZ_LBA, 1u * 2048u, 0, 0);
      ff_test_ld_state = FF_LD_STREAM; ff_test_ld_sectors = 1u;
      ff_test_ld_lba = FF_LZ_LBA; ff_test_ld_out = FF_DEST;
      ff_test_ld_in = 0; ff_test_vcount = 100u;
      memset(dest, 0x5A, 0x20);
      FF_CHECK(!ff_xram_seek() && ff_test_ld_state == FF_LD_STREAM,
            "a stream just posted is held");
      ff_test_vcount += FF_LD_SEEK_FIELDS;
      ff_test_gpu_busy = 1;
      FF_CHECK(!ff_xram_seek() && ff_test_ld_state == FF_LD_STREAM
            && dest[0] == 0x5A, "and held while the GPU has work queued");
      ff_test_gpu_busy = 0;
      FF_CHECK(!ff_xram_seek() && ff_test_ld_state == FF_LD_DONE,
            "then unpacked whole, the loader on to its end");
      FF_CHECK(!memcmp(dest, "abcabcabc", 9) && dest[9] == 0x5A,
            "its bytes where the game's unpacker writes");
      FF_CHECK(ff_test_ld_sectors == 1u - 9u
            && ff_test_ld_lba == FF_LZ_LBA + 9u
            && ff_test_ld_in == FF_LD_RING,
            "the loader's count, place and input as its one nine leaves them");
      FF_CHECK(ff_blob_is(FF_LZ_LBA, 2048u, 0, 0, FF_LD_RING),
            "and that nine in the ring");

      /* the core without the format: the nines as ever */
      ff_reset();
      ff_settings(0, 1);
      ff_test_ld_state = FF_LD_STREAM; ff_test_ld_sectors = 1u;
      ff_test_ld_lba = FF_LZ_LBA; ff_test_ld_out = FF_DEST;
      ff_test_vcount = 100u;
      ff_xram_seek();
      ff_test_vcount += FF_LD_SEEK_FIELDS;
      FF_CHECK(ff_xram_seek() && ff_test_ld_state == FF_LD_STREAM,
            "without the format the nines come as ever");
   }

   /* A read with something to call: posted as ever, then done at once,
    * the call left to the loader's own end */
   ff_reset();
   ff_settings(0, 1);
   ff_test_put_on_disc(lba1, len1, usz1, bss1);
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0x80012345u) == 2u,
         "a read with something to call is posted, then done");
   ff_test_ld_state = FF_LD_READ;
   ff_test_image_reads = 0;
   ff_xram_done(lba1, len1, FF_BLOB_A);
   FF_CHECK(ff_test_image_reads == 1u && ff_test_ld_state == FF_LD_DONE,
         "its bytes from the core and the loader on to its end");
   ff_test_ld_state = 0;
   ff_xram_done(lba1, len1, FF_BLOB_A);
   FF_CHECK(ff_test_ld_state == 0 && ff_test_image_reads == 1u,
         "nothing where the loader is not on that read");
   ff_test_port = 0;
   FF_CHECK(ff_xram_read(lba1, len1, FF_BLOB_A, 0x80012345u) == 0,
         "with the core refusing the read is the drive's");
   ff_test_ld_state = FF_LD_READ;
   ff_xram_done(lba1, len1, FF_BLOB_A);
   FF_CHECK(ff_test_ld_state == FF_LD_READ, "and the loader's to finish");

   /* libcd's read of a directory sector, and the wait after it */
   {
      u8 loc[4];
      u32 pos = 126958u + 150u;
      ff_reset();
      ff_settings(0, 1);
      ff_test_put_on_disc(126958u, 2048u, 0, 0);
      loc[0] = (u8)(((pos / 4500u) / 10u) << 4 | (pos / 4500u) % 10u);
      loc[1] = (u8)((((pos / 75u) % 60u) / 10u) << 4 | ((pos / 75u) % 60u) % 10u);
      loc[2] = (u8)(((pos % 75u) / 10u) << 4 | (pos % 75u) % 10u);
      loc[3] = 0;
      FF_CHECK(ff_xram_dirsync() == 0, "no read done, libcd's wait answers");
      FF_CHECK(ff_xram_dirread(1u, FF_BLOB_A, loc) == 1u,
            "a directory sector from the core");
      FF_CHECK(ff_xram_dirsync() == 1u, "its wait answered");
      FF_CHECK(ff_xram_dirsync() == 0, "once");
      FF_CHECK(ff_xram_dirread(0, FF_BLOB_A, loc) == 0, "no sectors is no read");
      loc[1] = 0x60;
      FF_CHECK(ff_xram_dirread(1u, FF_BLOB_A, loc) == 0,
            "a second past sixty is not a place");
      loc[1] = (u8)((((pos / 75u) % 60u) / 10u) << 4 | ((pos / 75u) % 60u) % 10u);
      ff_test_port = 0;
      FF_CHECK(ff_xram_dirread(1u, FF_BLOB_A, loc) == 0
            && ff_xram_dirsync() == 0,
            "with the core refusing libcd reads and waits as ever");
   }

   /* The swirl into a battle: its black steps left out only where the
    * battle waits with its files in and the core reads the image */
   ff_reset();
   ff_settings(0, 1);
   ff_test_sw_mode = FF_SW_SWIRL; ff_test_sw_step = 40u;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == 40u, "not before the battle waits");
   FF_SW_WAITING = 1;
   ff_test_sw_step = FF_SW_BLACK - 1u;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == FF_SW_BLACK - 1u,
         "not while the swirl's picture is still there");
   ff_test_sw_step = FF_SW_BLACK;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == FF_SW_LAST,
         "from the first black step the next is the last");
   ff_test_sw_step = 0x4Fu;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == 0x4Fu, "the step past the last is left alone");
   ff_test_sw_step = 40u; ff_test_port = 0;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == 40u,
         "with the core refusing the swirl is the game's");
   ff_test_port = 1; ff_test_sw_mode = 2;
   ff_xram_swirl();
   FF_CHECK(FF_SW_WAITING == 0 && ff_test_sw_step == 40u,
         "the swirl over, the battle's word is cleared");
   ff_test_sw_mode = FF_SW_SWIRL;
   ff_xram_swirl();
   FF_CHECK(ff_test_sw_step == 40u, "and the next swirl waits for it again");

   if (ff_failures)
      printf("ff_xram: %d FAILED\n", ff_failures);
   else
      printf("ff_xram: ok\n");
   return ff_failures ? 1 : 0;
}
