/* Ridge Racer Revolution's sectors read from the disc image
 * (patch_manager/rrr/rrr_fio.c) on the host, in memory of its own: the
 * position the game gave its drive becomes the sector the core reads,
 * the request covers the sectors the game asked for, and a position or
 * a count the game could not have, or a core that will not read, leaves
 * the game's own read to run.
 *
 *   cc -std=c89 -pedantic -Wall -o rrr_fio_test rrr_fio_test.c
 *   ./rrr_fio_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;

static u32 rrr_test_state[12];
static u32 rrr_test_port;
static u32 rrr_test_reads, rrr_test_asks, rrr_test_races;
static u32 rrr_test_lba, rrr_test_bytes, rrr_test_dest;
static void rrr_test_port_write(u32 address);

#define RRR_FIO_HOST
#define RRR_FIO_PTR   size_t
#define RRR_FIO_STATE rrr_test_state
#define RRR_FIO_PORT_READ()   rrr_test_port
#define RRR_FIO_PORT_WRITE(v) rrr_test_port_write(v)
#define RRR_FIO_RACE_LOAD() (rrr_test_races++)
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
   rrr_test_asks++;
   req[3] = 0;
   if (!rrr_test_port)
      return;
   rrr_test_lba   = req[0];
   rrr_test_bytes = req[1];
   rrr_test_dest  = req[2];
   rrr_test_reads++;
   req[3] = 1;
}

/* The CdlFILE the game leaves on its stack: the position on the disc as
 * four bytes of binary coded decimal, then the length */
static u8 rrr_test_file[8];

static void rrr_loc(u32 m, u32 s, u32 f)
{
   rrr_test_file[0] = (u8)(((m / 10u) << 4) | (m % 10u));
   rrr_test_file[1] = (u8)(((s / 10u) << 4) | (s % 10u));
   rrr_test_file[2] = (u8)(((f / 10u) << 4) | (f % 10u));
   rrr_test_file[3] = 0;
}

static void rrr_reset(void)
{
   memset(rrr_test_state, 0, sizeof rrr_test_state);
   memset(rrr_test_file, 0, sizeof rrr_test_file);
   rrr_test_port  = 1;
   rrr_test_reads = 0;
   rrr_test_asks  = 0;
}

#define RRR_DEST 0x80090000u

int main(void)
{
   rrr_reset();

   /* the position the game gave its drive is the drive's own count,
    * two seconds in: 0:08:28 is sector 478 */
   rrr_loc(0, 8, 28);
   RRR_CHECK(rrr_fio_read(16u, RRR_DEST, rrr_test_file) == 1u,
         "the core brings the sectors in");
   RRR_CHECK(rrr_test_lba == 478u, "from the sector the drive would read");
   RRR_CHECK(rrr_test_bytes == 16u * 2048u, "every sector the game asked for");
   RRR_CHECK(rrr_test_dest == RRR_DEST, "to where the game wants them");
   RRR_CHECK(rrr_test_reads == 1, "in one call");

   /* every minute and second counts as the drive counts them */
   rrr_loc(1, 0, 0);
   RRR_CHECK(rrr_fio_read(1u, RRR_DEST, rrr_test_file) == 1u,
         "a file a minute in");
   RRR_CHECK(rrr_test_lba == 60u * 75u - 150u, "is that many sectors in");
   rrr_loc(12, 34, 56);
   RRR_CHECK(rrr_fio_read(1u, RRR_DEST, rrr_test_file) == 1u,
         "a file further in");
   RRR_CHECK(rrr_test_lba == (12u * 60u + 34u) * 75u + 56u - 150u,
         "counts its minutes, seconds and sectors");

   /* a position or a count the game could not have, left to its own
    * read, which is the one that answers for them */
   rrr_test_reads = 0;
   rrr_loc(0, 60, 0);
   RRR_CHECK(rrr_fio_read(1u, RRR_DEST, rrr_test_file) == 0,
         "a second past sixty is not one");
   rrr_loc(0, 0, 75);
   RRR_CHECK(rrr_fio_read(1u, RRR_DEST, rrr_test_file) == 0,
         "a sector past seventy-five is not one");
   rrr_loc(0, 1, 0);
   RRR_CHECK(rrr_fio_read(1u, RRR_DEST, rrr_test_file) == 0,
         "a position before the first sector is not one");
   rrr_loc(0, 8, 28);
   RRR_CHECK(rrr_fio_read(0u, RRR_DEST, rrr_test_file) == 0,
         "no sectors at all is not a read");
   RRR_CHECK(rrr_test_reads == 0, "and the core is asked for none of them");

   /* the core refusing: the game's own read, every time */
   rrr_test_port  = 0;
   rrr_test_reads = 0;
   rrr_test_asks  = 0;
   rrr_loc(0, 8, 28);
   RRR_CHECK(rrr_fio_read(16u, RRR_DEST, rrr_test_file) == 0,
         "with the core refusing the game reads as ever");
   RRR_CHECK(rrr_test_reads == 0, "and the core is not asked");
   RRR_CHECK(rrr_test_asks == 0, "and nothing is written to its port");

   /* the game asking how many sectors are still to come: none, once,
    * after a read the core did, and its own libcd's to answer after
    * that and after every read the drive did */
   rrr_reset();
   rrr_loc(0, 8, 28);
   RRR_CHECK(rrr_fio_sync() == 0, "with no read done the game's own wait answers");
   RRR_CHECK(rrr_fio_read(16u, RRR_DEST, rrr_test_file) == 1u,
         "a read the core does");
   RRR_CHECK(rrr_fio_sync() == 1u, "is answered for: none to come");
   RRR_CHECK(rrr_fio_sync() == 0, "once, and the game's own wait after it");
   rrr_test_port = 0;
   RRR_CHECK(rrr_fio_read(16u, RRR_DEST, rrr_test_file) == 0,
         "a read left to the drive");
   RRR_CHECK(rrr_fio_sync() == 0, "is the drive's to wait for");

   /* the screen before a race: the race loaded in place of its drawing
    * where the core reads, the game's own drawing where it does not */
   rrr_reset();
   rrr_test_races = 0;
   RRR_CHECK(rrr_fio_screen() == 1u, "the race is loaded where the screen would be drawn");
   RRR_CHECK(rrr_test_races == 1, "once");
   rrr_test_port = 0;
   RRR_CHECK(rrr_fio_screen() == 0, "with the core refusing the screen is drawn as ever");
   RRR_CHECK(rrr_test_races == 1, "and nothing is loaded behind it");

   /* the memory cards' directories: the start-up's read of them is
    * kept where the core reads, and made once, at the first thing the
    * game does with a card; with the core refusing it is the start-up's */
   rrr_test_port = 1;
   memset(rrr_test_state, 0, sizeof rrr_test_state);
   RRR_CHECK(rrr_fio_card_use() == 0, "nothing kept, nothing to make up");
   RRR_CHECK(rrr_fio_card_start() == 1u, "the start-up's read is kept");
   RRR_CHECK(rrr_fio_card_use() == 1u, "and made at the first use of a card");
   RRR_CHECK(rrr_fio_card_use() == 0, "once");
   rrr_test_port = 0;
   RRR_CHECK(rrr_fio_card_start() == 0, "with the core refusing the start-up reads them");
   RRR_CHECK(rrr_fio_card_use() == 0, "and there is nothing to make up");

   if (rrr_failures)
      printf("rrr_fio: %d FAILED\n", rrr_failures);
   else
      printf("rrr_fio: ok\n");
   return rrr_failures ? 1 : 0;
}
