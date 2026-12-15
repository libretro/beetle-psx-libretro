/* Ridge Racer Revolution's files read from the disc image
 * (patch_manager/rrr/rrr_fio.c) on the host, in memory of its own: the
 * name is looked up as the game looks it up, the position that lookup
 * gives becomes the sector the drive would read, the request covers the
 * file in whole sectors, and the game's own loading is left to run where
 * the name is not found, where the position or the length is one the
 * game could not have, or while the core will not bring a file in.
 *
 *   cc -std=c89 -pedantic -Wall -o rrr_fio_test rrr_fio_test.c
 *   ./rrr_fio_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;

static u32 rrr_test_state[12];
static u32 rrr_test_port;
static u32 rrr_test_reads, rrr_test_searches;
static u32 rrr_test_lba, rrr_test_bytes, rrr_test_dest;
static u32 rrr_test_found;
static u32 rrr_test_frames;
static u32 rrr_test_name;
static void rrr_test_port_write(u32 address);
static u32  rrr_test_search(u32 file, u32 name);

#define RRR_FIO_HOST
#define RRR_FIO_PTR   size_t
#define RRR_FIO_STATE rrr_test_state
#define RRR_FIO_PORT_READ()   rrr_test_port
#define RRR_FIO_PORT_WRITE(v) rrr_test_port_write(v)
#define RRR_FIO_SEARCH(file, name) rrr_test_search((file), (name))
#define RRR_FIO_FRAMES 4u
#define RRR_FIO_FRAME() (rrr_test_frames++)
#include "../../patch_manager/rrr/rrr_fio.c"

static int rrr_failures;

#define RRR_CHECK(cond, what) \
   do { \
      if (!(cond)) \
      { \
         printf("FAIL: %s\n", what); \
         rrr_failures++; \
      } \
   } while (0)

/* The core at PATCH_MANAGER_READ_PORT */
static void rrr_test_port_write(u32 address)
{
   u32 *req = rrr_test_state + 4;
   (void)address;
   req[3] = 0;
   if (!rrr_test_port)
      return;
   rrr_test_lba   = req[0];
   rrr_test_bytes = req[1];
   rrr_test_dest  = req[2];
   rrr_test_reads++;
   req[3] = 1;
}

/* The game's own CdSearchFile: where the name is on the disc, as four
 * bytes of binary coded decimal, and how long it is */
static u32 rrr_test_m, rrr_test_s, rrr_test_f, rrr_test_size;

static u32 rrr_test_search(u32 file, u32 name)
{
   u8 *p = (u8 *)(void *)(rrr_test_state + 8);
   (void)file;
   rrr_test_name = name;
   rrr_test_searches++;
   if (!rrr_test_found)
      return 0;
   p[0] = (u8)(((rrr_test_m / 10u) << 4) | (rrr_test_m % 10u));
   p[1] = (u8)(((rrr_test_s / 10u) << 4) | (rrr_test_s % 10u));
   p[2] = (u8)(((rrr_test_f / 10u) << 4) | (rrr_test_f % 10u));
   p[3] = 0;
   rrr_test_state[9] = rrr_test_size;
   return 1;
}

static void rrr_file(u32 m, u32 s, u32 f, u32 size)
{
   rrr_test_m = m; rrr_test_s = s; rrr_test_f = f; rrr_test_size = size;
   rrr_test_found = 1;
}

static void rrr_reset(void)
{
   memset(rrr_test_state, 0, sizeof rrr_test_state);
   rrr_test_port     = 1;
   rrr_test_reads    = 0;
   rrr_test_searches = 0;
   rrr_test_frames   = 0;
}

#define RRR_NAME 0x80010000u
#define RRR_DEST 0x80090000u

int main(void)
{
   rrr_reset();

   /* the position the lookup gives is the drive's own count, two
    * seconds in */
   rrr_file(0, 8, 28, 32768u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 32768u,
         "the core brings the file in and its length goes back");
   RRR_CHECK(rrr_test_lba == 478u, "from the sector the drive would read");
   RRR_CHECK(rrr_test_bytes == 32768u, "for the bytes the file has");
   RRR_CHECK(rrr_test_dest == RRR_DEST, "to where the game wants it");
   RRR_CHECK(rrr_test_reads == 1, "in one call");
   RRR_CHECK(rrr_test_name == RRR_NAME, "the name the game gave is looked up");
   /* the game's own loading draws and waits for the frame's end four
    * times for every file, and what it loads behind only moves on
    * across those frames */
   RRR_CHECK(rrr_test_frames == RRR_FIO_FRAMES,
         "a file brought in costs the game the frames its own loading would");

   /* a length that is not whole sectors: the game reads as many whole
    * sectors as it needs, and so does this */
   rrr_file(0, 8, 28, 32769u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 32769u,
         "a part sector is brought in");
   RRR_CHECK(rrr_test_bytes == 32768u + 2048u,
         "as the whole sectors the length needs");
   rrr_file(0, 8, 28, 1u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 1u, "a file of one byte too");
   RRR_CHECK(rrr_test_bytes == 2048u, "as one whole sector");

   /* every minute and second counts as the drive counts them */
   rrr_file(1, 0, 0, 2048u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 2048u, "a file a minute in");
   RRR_CHECK(rrr_test_lba == 60u * 75u - 150u, "is that many sectors in");
   rrr_file(12, 34, 56, 2048u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 2048u, "a file further in");
   RRR_CHECK(rrr_test_lba == (12u * 60u + 34u) * 75u + 56u - 150u,
         "counts its minutes, seconds and sectors");

   /* a position or a length the game could not have, left to it */
   rrr_test_reads = 0;
   rrr_file(0, 60, 0, 2048u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "a second past sixty is not one");
   rrr_file(0, 0, 75, 2048u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "a sector past seventy-five is not one");
   rrr_file(0, 1, 0, 2048u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "a position before the first sector is not one");
   rrr_file(0, 8, 28, 0u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "a file of no length is not one");
   RRR_CHECK(rrr_test_reads == 0, "and the core is asked for none of them");
   rrr_test_frames = 0;
   rrr_file(0, 60, 0, 2048u);
   (void)rrr_fio_load(RRR_NAME, RRR_DEST);
   RRR_CHECK(rrr_test_frames == 0, "a file left to the game costs it no frame");

   /* a name the disc has not got: the game's own loading, which says so
    * as it always has */
   rrr_file(0, 8, 28, 32768u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 32768u,
         "a file the disc has got is brought in");
   rrr_test_reads  = 0;
   rrr_test_found  = 0;
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "a name the disc has not got is left to the game");
   RRR_CHECK(rrr_test_reads == 0, "and the core is not asked for it");

   /* the core refusing: the game's own loading, every time, and the
    * name is not even looked up */
   rrr_test_port     = 0;
   rrr_test_reads    = 0;
   rrr_test_searches = 0;
   rrr_test_frames   = 0;
   rrr_file(0, 8, 28, 32768u);
   RRR_CHECK(rrr_fio_load(RRR_NAME, RRR_DEST) == 0,
         "with the core refusing the game loads it as ever");
   RRR_CHECK(rrr_test_reads == 0, "and the core is not asked");
   RRR_CHECK(rrr_test_searches == 0, "and nothing is looked up for it");
   RRR_CHECK(rrr_test_frames == 0, "and it costs no frame either");

   if (rrr_failures)
      printf("rrr_fio: %d FAILED\n", rrr_failures);
   else
      printf("rrr_fio: ok\n");
   return rrr_failures ? 1 : 0;
}
