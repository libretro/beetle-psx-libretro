/* Wipeout's Expansion RAM Enhancements cache (patch_manager/wipeout/
 * wo_xram.c) on the host, in memory of its own: a read not all kept is a
 * miss and leaves the buffer alone; what was put is got back byte for
 * byte; a sector put again keeps its slot; with more sectors put than
 * there are slots the oldest give way, the index never names a slot that
 * holds another sector, and what is kept is what was put last; reads past
 * the index or longer than the slots are neither kept nor found.
 *
 * Its LZSS decoder (wo_xram_expand) against the game's routine
 * (0x80046b9c) written out bit by bit as the game reads: streams of
 * literals, copies overlapping what they write and copies from a whole
 * window back, made by an encoder here, decode to the same bytes and
 * leave the window the same.
 *
 *   cc -std=c89 -pedantic -Wall -o wo_xram_test wo_xram_test.c && ./wo_xram_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define XRAM_TEST_SLOTS 64u
static u32 xram_test_head[16];
static u16 xram_test_index[0x8000];
static u16 xram_test_slot_lba[XRAM_TEST_SLOTS];
static u8  xram_test_data[XRAM_TEST_SLOTS * 2048u];

/* the patch's own words, the first its setting, and the core's answer at
 * the port: 1 while it would bring a stretch of the disc */
static u32 xram_test_state[4];
static u32 xram_test_req[8];
static u32 xram_test_port;
static u32 xram_test_image_reads;
static void xram_test_port_write(u32 address);

/* the console's memory the test works in, so that a place in it is a
 * word as it is on the console */
static u8 xram_test_ram[0x40000];
#define XRAM_ADDR(p) ((u32)((const u8 *)(p) - xram_test_ram))
#define XRAM_AT(a)   (xram_test_ram + (a))

#define XRAM_HOST
#define XRAM_STATE    xram_test_state
#define XRAM_REQ      xram_test_req
#define XRAM_PORT_READ()   xram_test_port
#define XRAM_PORT_WRITE(v) xram_test_port_write(v)
#define XRAM_PTR      size_t
#define XRAM_HEAD     ((volatile u32 *)xram_test_head)
#define XRAM_INDEX    xram_test_index
#define XRAM_SLOT_LBA xram_test_slot_lba
#define XRAM_DATA     xram_test_data
#define XRAM_SLOTS    XRAM_TEST_SLOTS
#include "../../patch_manager/wipeout/wo_xram.c"

static int xram_test_failures;

#define XRAM_CHECK(cond, what) \
   do { if (!(cond)) { printf("FAIL: %s\n", what); xram_test_failures++; } } while (0)

/* A sector's contents, known from its number */
static void xram_test_sector(u32 lba, u8 *out)
{
   u32 i;
   for (i = 0; i < 2048u; i++)
      out[i] = (u8)(lba * 31u + i * 7u + (lba >> 8));
}

static void xram_test_fill(u32 lba, u32 count, u8 *buf)
{
   u32 i;
   for (i = 0; i < count; i++)
      xram_test_sector(lba + i, buf + i * 2048u);
}

/* The core at PATCH_MANAGER_READ_PORT: the sectors straight from the
 * disc image into the console's RAM, and the fourth word written back */
static void xram_test_port_write(u32 address)
{
   u32 lba = xram_test_req[0], bytes = xram_test_req[1];
   u8 *dst = XRAM_AT(xram_test_req[2]);
   (void)address;
   xram_test_req[3] = 0;
   if (!xram_test_port || (bytes % 2048u)
         || xram_test_req[2] + bytes > sizeof xram_test_ram)
      return;
   xram_test_fill(lba, bytes / 2048u, dst);
   xram_test_req[3] = 1;
   xram_test_image_reads++;
}

/* every index entry names a slot that says it holds that sector */
static int xram_test_consistent(void)
{
   u32 lba;
   for (lba = 0; lba < 0x8000u; lba++)
      if (xram_test_index[lba]
            && xram_test_slot_lba[xram_test_index[lba] - 1u] != lba)
         return 0;
   return 1;
}

/* The game's 0x80046b9c: a bit at a time, most significant first */
struct xram_test_bitin { const u8 *src; u32 cur, mask; };

static u32 xram_test_bit(struct xram_test_bitin *in)
{
   u32 b;
   if (in->mask == 0x80u)
      in->cur = *in->src++;
   b = in->cur & in->mask;
   in->mask >>= 1;
   if (!in->mask)
      in->mask = 0x80u;
   return b ? 1u : 0u;
}

static u32 xram_test_bits(struct xram_test_bitin *in, u32 n)
{
   u32 v = 0;
   while (n--)
      v = (v << 1) | xram_test_bit(in);
   return v;
}

static u32 xram_test_game_expand(const u8 *src, u8 *dst, u8 *win)
{
   struct xram_test_bitin in;
   u32 w = 1, n = 0, off, len, i;
   in.src = src; in.cur = 0; in.mask = 0x80u;
   for (;;)
   {
      if (xram_test_bit(&in))
      {
         u8 c = (u8)xram_test_bits(&in, 8);
         dst[n++] = c; win[w] = c; w = (w + 1u) & 0x1fffu;
         continue;
      }
      off = xram_test_bits(&in, 13);
      if (!off)
         return n;
      len = xram_test_bits(&in, 4) + 2u;
      for (i = 0; i <= len; i++)
      {
         u8 c = win[(off + i) & 0x1fffu];
         dst[n++] = c; win[w] = c; w = (w + 1u) & 0x1fffu;
      }
   }
}

/* A stream, most significant bit first */
struct xram_test_bitout { u8 *dst; u32 n, acc, nbits; };

static void xram_test_put(struct xram_test_bitout *o, u32 v, u32 n)
{
   while (n--)
   {
      o->acc = (o->acc << 1) | ((v >> n) & 1u);
      if (++o->nbits == 8u)
      {
         o->dst[o->n++] = (u8)o->acc;
         o->acc = 0; o->nbits = 0;
      }
   }
}

/* Items picked by seed: literals, copies of 3..18 from 1 to 8192 back
 * (window positions), the end; the bytes it stands for into plain */
static u32 xram_test_encode(u32 seed, u32 items, u8 *dst, u8 *plain,
      u32 *plain_n)
{
   struct xram_test_bitout o;
   u32 w = 1, n = 0, i;
   o.dst = dst; o.n = 0; o.acc = 0; o.nbits = 0;
   for (i = 0; i < items; i++)
   {
      seed = seed * 1103515245u + 12345u;
      if (n < 3u || ((seed >> 16) & 3u) == 0u)
      {
         u8 c = (u8)(seed >> 8);
         xram_test_put(&o, 1, 1);
         xram_test_put(&o, c, 8);
         plain[n++] = c; w = (w + 1u) & 0x1fffu;
      }
      else
      {
         u32 len  = 3u + ((seed >> 20) & 15u);
         u32 back = 1u + ((seed >> 4) % (n < 8192u ? n : 8192u));
         u32 off  = (w - back) & 0x1fffu, k;
         /* a whole window back now and then */
         if (n >= 8192u && ((seed >> 28) & 7u) == 0u)
            off = w, back = 8192u;
         if (!off)
         {
            i--;
            continue;
         }
         xram_test_put(&o, 0, 1);
         xram_test_put(&o, off, 13);
         xram_test_put(&o, len - 3u, 4);
         for (k = 0; k < len; k++, n++)
            plain[n] = plain[n - back];
         w = (w + len) & 0x1fffu;
      }
   }
   xram_test_put(&o, 0, 1);
   xram_test_put(&o, 0, 13);
   xram_test_put(&o, 0, 7);
   /* what the decoder may look at past the end */
   dst[o.n] = dst[o.n + 1] = dst[o.n + 2] = dst[o.n + 3] = 0x5A;
   *plain_n = n;
   return o.n;
}

static void xram_test_lzss(void)
{
   static u8 stream[200000], plain[400000];
   static u8 got[400000], want[400000];
   static u8 win_got[0x2000], win_want[0x2000];
   u32 seed, plain_n, n, i;

   for (seed = 1; seed <= 40u; seed++)
   {
      xram_test_encode(seed * 7919u, 2000u + seed * 900u, stream, plain,
            &plain_n);
      /* the same garbage in both windows to start, as on the stack */
      for (i = 0; i < 0x2000u; i++)
         win_got[i] = win_want[i] = (u8)(i * 13u + seed);
      memset(got, 0xEE, plain_n + 16u);
      memset(want, 0xEE, plain_n + 16u);
      n = xram_test_game_expand(stream, want, win_want);
      wo_xram_expand(stream, got, win_got);
      XRAM_CHECK(n == plain_n && !memcmp(want, plain, n),
            "the game's routine gives back what was encoded");
      XRAM_CHECK(!memcmp(got, want, plain_n + 16u),
            "the patch's LZSS writes what the game's does, and no more");
      XRAM_CHECK(!memcmp(win_got, win_want, sizeof(win_got)),
            "and leaves the window as the game's does");
   }
}

int main(void)
{
   /* two buffers in it, each big enough for every sector a case uses */
   static const u32 bufsize = (XRAM_TEST_SLOTS + 1u) * 2048u;
   u8 *buf  = xram_test_ram;
   u8 *want = xram_test_ram + (XRAM_TEST_SLOTS + 1u) * 2048u;
   u32 i, kept;

   /* what is read may be kept; the core brings nothing of its own yet */
   xram_test_state[0] = XRAM_RESIDENT;
   xram_test_port     = 0;

   /* nothing kept: a miss, the buffer as it was */
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(!wo_xram_get(1000, 4, buf), "an empty cache misses");
   XRAM_CHECK(buf[0] == 0xAA && buf[4 * 2048u - 1] == 0xAA,
         "a miss leaves the buffer alone");

   /* put and got back, also into a buffer not on a word */
   xram_test_fill(1000, 4, want);
   wo_xram_put(1000, 4, want);
   memset(buf, 0, bufsize);
   XRAM_CHECK(wo_xram_get(1000, 4, buf), "what was put is found");
   XRAM_CHECK(!memcmp(buf, want, 4 * 2048u), "and is the same bytes");
   XRAM_CHECK(wo_xram_get(1001, 2, buf + 1), "a part of it, unaligned");
   XRAM_CHECK(!memcmp(buf + 1, want + 2048u, 2 * 2048u),
         "the same bytes, unaligned");

   /* one sector more than kept: a miss */
   XRAM_CHECK(!wo_xram_get(1000, 5, buf), "a read past what is kept misses");
   XRAM_CHECK(!wo_xram_get(999, 2, buf), "a read before it misses");

   /* put again: the same slots */
   wo_xram_put(1000, 4, want);
   XRAM_CHECK(xram_test_head[0] == 4, "a sector put again keeps its slot");

   /* outside what the index covers, or longer than the slots */
   wo_xram_put(0x7FFF, 2, want);
   XRAM_CHECK(!xram_test_index[0x7FFF], "a read past the index is not kept");
   wo_xram_put(2000, XRAM_TEST_SLOTS + 1u, want);
   XRAM_CHECK(!xram_test_index[2000], "a read longer than the slots is not kept");
   XRAM_CHECK(!wo_xram_get(0x8000, 1, buf), "past the index misses");
   XRAM_CHECK(!wo_xram_get(1000, 0, buf), "nothing to read misses");

   /* more than there are slots, in reads of three: the oldest give way */
   for (i = 0; i < 3u * XRAM_TEST_SLOTS; i += 3)
   {
      xram_test_fill(5000 + i, 3, want);
      wo_xram_put(5000 + i, 3, want);
      XRAM_CHECK(xram_test_consistent(), "the index names only what a slot holds");
   }
   XRAM_CHECK(!wo_xram_get(1000, 1, buf), "the first sectors gave way");
   kept = 0;
   for (i = 0; i < 3u * XRAM_TEST_SLOTS; i++)
      if (xram_test_index[5000 + i])
      {
         kept++;
         XRAM_CHECK(wo_xram_get(5000 + i, 1, buf), "a kept sector is found");
         xram_test_sector(5000 + i, want);
         XRAM_CHECK(!memcmp(buf, want, 2048u), "a kept sector is its bytes");
      }
   XRAM_CHECK(kept == XRAM_TEST_SLOTS, "every slot holds a sector");
   XRAM_CHECK(xram_test_index[5000 + 3u * XRAM_TEST_SLOTS - 1u],
         "the last sector put is kept");
   XRAM_CHECK(!xram_test_index[5000 + 3u * XRAM_TEST_SLOTS
         - XRAM_TEST_SLOTS - 1u], "the one before the last slots gave way");

   /* the next slot past the end comes round to the first */
   xram_test_head[0] = XRAM_TEST_SLOTS + 5u;
   xram_test_fill(20000, 1, want);
   wo_xram_put(20000, 1, want);
   XRAM_CHECK(xram_test_index[20000] == 1, "a next slot past the end is the first");
   XRAM_CHECK(xram_test_consistent(), "the index names only what a slot holds");

   /* a sector a save state lists past the cache's end (a build whose
    * cache reached further): not in it, and put back in a slot of its own */
   xram_test_index[21000] = (u16)(XRAM_TEST_SLOTS + 3u);
   XRAM_CHECK(!wo_xram_get(21000, 1, buf), "a slot past the end is not one");
   xram_test_fill(21000, 1, want);
   wo_xram_put(21000, 1, want);
   XRAM_CHECK(xram_test_index[21000] >= 1
         && xram_test_index[21000] <= XRAM_TEST_SLOTS,
         "a sector listed past the end goes into a slot of the cache");
   XRAM_CHECK(wo_xram_get(21000, 1, buf) && !memcmp(buf, want, 2048),
         "and reads back as written");

   xram_test_lzss();

   /* Fast I/O with nothing kept: the core brings the sectors, and the
    * memory past 2 MiB, which a console of 2 MiB does not have, is not
    * touched at all */
   /* A console of 2 MiB has no memory past it: what the cache would be
    * there is the game's own words, which must not be read as a cache
    * nor written. They are put here as words that would pass for one */
   for (i = 0; i < 0x8000u; i++)
      xram_test_index[i] = 1;
   for (i = 0; i < XRAM_TEST_SLOTS; i++)
      xram_test_slot_lba[i] = (u16)(i + 1u);
   for (i = 0; i < sizeof xram_test_head / sizeof *xram_test_head; i++)
      xram_test_head[i] = 0x900D0000u + i;
   xram_test_state[0]    = 0;
   xram_test_port        = 1;
   xram_test_image_reads = 0;
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(wo_xram_get(2000, 4, buf) == 1,
         "with the core able to read, the read is done here");
   XRAM_CHECK(xram_test_image_reads == 1, "by the core, once");
   xram_test_fill(2000, 4, want);
   XRAM_CHECK(!memcmp(buf, want, 4 * 2048u),
         "with the bytes the drive would have brought");
   for (i = 0, kept = 0; i < 0x8000u; i++)
      if (xram_test_index[i] != 1)
         kept++;
   for (i = 0; i < sizeof xram_test_head / sizeof *xram_test_head; i++)
      if (xram_test_head[i] != 0x900D0000u + i)
         kept++;
   XRAM_CHECK(kept == 0, "and nothing past the console's 2 MB is touched");
   wo_xram_put(2000, 4, want);
   for (i = 0, kept = 0; i < 0x8000u; i++)
      if (xram_test_index[i] != 1)
         kept++;
   XRAM_CHECK(kept == 0, "nor by a put without the setting");

   /* both on: the core reads it once and what it brought is kept */
   memset(xram_test_head, 0, sizeof xram_test_head);
   memset(xram_test_index, 0, sizeof xram_test_index);
   memset(xram_test_slot_lba, 0, sizeof xram_test_slot_lba);
   xram_test_state[0]    = XRAM_RESIDENT;
   xram_test_image_reads = 0;
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(wo_xram_get(2100, 4, buf) == 1, "the core reads it");
   XRAM_CHECK(xram_test_image_reads == 1, "once");
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(wo_xram_get(2100, 4, buf) == 1, "and the next read is served");
   XRAM_CHECK(xram_test_image_reads == 1, "from what was kept, not the core");
   xram_test_fill(2100, 4, want);
   XRAM_CHECK(!memcmp(buf, want, 4 * 2048u), "with the same bytes");

   /* the core refusing: the drive reads as ever */
   xram_test_port = 0;
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(!wo_xram_get(2200, 4, buf),
         "with the core refusing the read is the drive's");
   XRAM_CHECK(buf[0] == 0xAA, "and the buffer is left alone");

   /* what the game puts up for something to look at while the drive
    * works ("LOADING", the screen before a race) is left out while the
    * core reads the image, and is the game's own while it does not */
   xram_test_port = 1;
   XRAM_CHECK(wo_xram_quiet() == 1u,
         "with the core reading there is nothing to put up");
   xram_test_port = 0;
   XRAM_CHECK(wo_xram_quiet() == 0,
         "with the core refusing the game puts up its own");

   if (xram_test_failures)
   {
      printf("wo_xram: %d failed\n", xram_test_failures);
      return 1;
   }
   printf("wo_xram: ok\n");
   return 0;
}
