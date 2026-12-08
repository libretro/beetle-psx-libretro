/* Wipeout's Expansion RAM Enhancements cache (patch_manager/scus94301/
 * wo_xram.c) on the host, in memory of its own: a read not all kept is a
 * miss and leaves the buffer alone; what was put is got back byte for
 * byte; a sector put again keeps its slot; with more sectors put than
 * there are slots the oldest give way, the index never names a slot that
 * holds another sector, and what is kept is what was put last; reads past
 * the index or longer than the slots are neither kept nor found.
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

#define XRAM_HOST
#define XRAM_PTR      size_t
#define XRAM_HEAD     ((volatile u32 *)xram_test_head)
#define XRAM_INDEX    xram_test_index
#define XRAM_SLOT_LBA xram_test_slot_lba
#define XRAM_DATA     xram_test_data
#define XRAM_SLOTS    XRAM_TEST_SLOTS
#include "../../patch_manager/scus94301/wo_xram.c"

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

int main(void)
{
   static u8 buf[(XRAM_TEST_SLOTS + 1u) * 2048u];
   static u8 want[(XRAM_TEST_SLOTS + 1u) * 2048u];
   u32 i, kept;

   /* nothing kept: a miss, the buffer as it was */
   memset(buf, 0xAA, 4 * 2048u);
   XRAM_CHECK(!wo_xram_get(1000, 4, buf), "an empty cache misses");
   XRAM_CHECK(buf[0] == 0xAA && buf[4 * 2048u - 1] == 0xAA,
         "a miss leaves the buffer alone");

   /* put and got back, also into a buffer not on a word */
   xram_test_fill(1000, 4, want);
   wo_xram_put(1000, 4, want);
   memset(buf, 0, sizeof(buf));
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

   if (xram_test_failures)
   {
      printf("wo_xram: %d failed\n", xram_test_failures);
      return 1;
   }
   printf("wo_xram: ok\n");
   return 0;
}
