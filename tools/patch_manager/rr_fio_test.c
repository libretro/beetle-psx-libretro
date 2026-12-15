/* Ridge Racer's sectors read from the disc image
 * (patch_manager/rrr/rr_fio.c) on the host, in memory of its own: the
 * position the game gave its drive becomes the sector the core reads,
 * the request covers the sectors the game asked for, and a position or
 * a count the game could not have, or a core that will not read, leaves
 * the game's own read to run.
 *
 *   cc -std=c89 -pedantic -Wall -o rr_fio_test rr_fio_test.c
 *   ./rr_fio_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;

static u32 rr_test_state[12];
static u32 rr_test_port;
static u32 rr_test_reads, rr_test_asks;
static u32 rr_test_lba, rr_test_bytes, rr_test_dest;
static void rr_test_port_write(u32 address);

#define RR_FIO_HOST
#define RR_FIO_PTR   size_t
#define RR_FIO_STATE rr_test_state
#define RR_FIO_PORT_READ()   rr_test_port
#define RR_FIO_PORT_WRITE(v) rr_test_port_write(v)
static u32 rr_test_ticks;
#define RR_FIO_GAL_TICKS() rr_test_ticks
#define RR_FIO_GAL_DRIVE   850
/* the Japanese disc's wait (rr_fio_wait): the load's last calls of the
 * game's frame and its end, the pad, and the game's frame and end, which
 * here count themselves and the ticks, and press START when told */
#define RRA_GAL_WAIT_AFTER 0x80015cd4u
#define RRA_GAL_FRAME      0x8002e528u
#define RRA_GAL_FRAME_END  0x8002e490u
static u32 rr_test_site[2];
static unsigned short rr_test_pad;
static u32 rr_test_frames, rr_test_ends, rr_test_start_at;
static void rr_test_call(u32 address);
#define RR_FIO_GAL_SITE(n) rr_test_site[n]
#define RR_FIO_GAL_PAD()   rr_test_pad
#define RR_FIO_GAL_CALL(a) rr_test_call(a)
#include "../../patch_manager/rr/rr_fio.c"

static void rr_test_call(u32 address)
{
   if (address == RRA_GAL_FRAME)
   {
      rr_test_frames++;
      rr_test_ticks++;
      if (rr_test_start_at && rr_test_ticks == rr_test_start_at)
         rr_test_pad |= 0x800u;
   }
   else if (address == RRA_GAL_FRAME_END)
      rr_test_ends++;
}

static void rr_test_wait(u32 port, u32 ticks, u32 start_at, int skipped)
{
   rr_test_port     = port;
   rr_test_ticks    = ticks;
   rr_test_start_at = start_at;
   rr_test_pad      = 0;
   rr_test_frames   = rr_test_ends = 0;
   rr_test_site[0]  = 0x0C000000u | ((RRA_GAL_FRAME >> 2) & 0x03FFFFFFu);
   rr_test_site[1]  = 0x0C000000u | ((RRA_GAL_FRAME_END >> 2) & 0x03FFFFFFu);
   if (skipped)
      rr_test_site[0] = rr_test_site[1] = 0x0C214000u;
   rr_fio_wait();
}

static int rr_failures;

#define RR_CHECK(cond, what) \
   do { \
      if (!(cond)) \
      { \
         printf("FAIL: %s\n", what); \
         rr_failures++; \
      } \
   } while (0)

/* The core at PATCH_MANAGER_READ_PORT */
static void rr_test_port_write(u32 address)
{
   u32 *req = rr_test_state + 4;
   (void)address;
   rr_test_asks++;
   req[3] = 0;
   if (!rr_test_port)
      return;
   rr_test_lba   = req[0];
   rr_test_bytes = req[1];
   rr_test_dest  = req[2];
   rr_test_reads++;
   req[3] = 1;
}

/* The CdlFILE the game leaves on its stack: the position on the disc as
 * four bytes of binary coded decimal, then the length */
static u8 rr_test_file[8];

static void rr_loc(u32 m, u32 s, u32 f)
{
   rr_test_file[0] = (u8)(((m / 10u) << 4) | (m % 10u));
   rr_test_file[1] = (u8)(((s / 10u) << 4) | (s % 10u));
   rr_test_file[2] = (u8)(((f / 10u) << 4) | (f % 10u));
   rr_test_file[3] = 0;
}

static void rr_reset(void)
{
   memset(rr_test_state, 0, sizeof rr_test_state);
   memset(rr_test_file, 0, sizeof rr_test_file);
   rr_test_port  = 1;
   rr_test_reads = 0;
   rr_test_asks  = 0;
}

#define RR_DEST 0x80090000u

int main(void)
{
   rr_reset();

   /* the position the game gave its drive is the drive's own count,
    * two seconds in: 0:08:28 is sector 478 */
   rr_loc(0, 8, 28);
   RR_CHECK(rr_fio_read(16u, RR_DEST, rr_test_file) == 1u,
         "the core brings the sectors in");
   RR_CHECK(rr_test_lba == 478u, "from the sector the drive would read");
   RR_CHECK(rr_test_bytes == 16u * 2048u, "every sector the game asked for");
   RR_CHECK(rr_test_dest == RR_DEST, "to where the game wants them");
   RR_CHECK(rr_test_reads == 1, "in one call");

   /* every minute and second counts as the drive counts them */
   rr_loc(1, 0, 0);
   RR_CHECK(rr_fio_read(1u, RR_DEST, rr_test_file) == 1u,
         "a file a minute in");
   RR_CHECK(rr_test_lba == 60u * 75u - 150u, "is that many sectors in");
   rr_loc(12, 34, 56);
   RR_CHECK(rr_fio_read(1u, RR_DEST, rr_test_file) == 1u,
         "a file further in");
   RR_CHECK(rr_test_lba == (12u * 60u + 34u) * 75u + 56u - 150u,
         "counts its minutes, seconds and sectors");

   /* a position or a count the game could not have, left to its own
    * read, which is the one that answers for them */
   rr_test_reads = 0;
   rr_loc(0, 60, 0);
   RR_CHECK(rr_fio_read(1u, RR_DEST, rr_test_file) == 0,
         "a second past sixty is not one");
   rr_loc(0, 0, 75);
   RR_CHECK(rr_fio_read(1u, RR_DEST, rr_test_file) == 0,
         "a sector past seventy-five is not one");
   rr_loc(0, 1, 0);
   RR_CHECK(rr_fio_read(1u, RR_DEST, rr_test_file) == 0,
         "a position before the first sector is not one");
   rr_loc(0, 8, 28);
   RR_CHECK(rr_fio_read(0u, RR_DEST, rr_test_file) == 0,
         "no sectors at all is not a read");
   RR_CHECK(rr_test_reads == 0, "and the core is asked for none of them");

   /* the core refusing: the game's own read, every time */
   rr_test_port  = 0;
   rr_test_reads = 0;
   rr_test_asks  = 0;
   rr_loc(0, 8, 28);
   RR_CHECK(rr_fio_read(16u, RR_DEST, rr_test_file) == 0,
         "with the core refusing the game reads as ever");
   RR_CHECK(rr_test_reads == 0, "and the core is not asked");
   RR_CHECK(rr_test_asks == 0, "and nothing is written to its port");

   /* the game asking how many sectors are still to come: none, once,
    * after a read the core did, and its own libcd's to answer after
    * that and after every read the drive did */
   rr_reset();
   rr_loc(0, 8, 28);
   RR_CHECK(rr_fio_sync() == 0, "with no read done the game's own wait answers");
   RR_CHECK(rr_fio_read(16u, RR_DEST, rr_test_file) == 1u,
         "a read the core does");
   RR_CHECK(rr_fio_sync() == 1u, "is answered for: none to come");
   RR_CHECK(rr_fio_sync() == 0, "once, and the game's own wait after it");
   rr_test_port = 0;
   RR_CHECK(rr_fio_read(16u, RR_DEST, rr_test_file) == 0,
         "a read left to the drive");
   RR_CHECK(rr_fio_sync() == 0, "is the drive's to wait for");

   /* the game played while the disc loads: its last loop goes on while
    * its count is under 301. With the core reading the count is given
    * as none until it is the drive's 850; with the core refusing it is
    * the game's own */
   rr_test_port  = 1;
   rr_test_ticks = 0;
   RR_CHECK(rr_fio_gal() == 0, "at its start the game goes on");
   rr_test_ticks = 301;
   RR_CHECK(rr_fio_gal() < 301u, "past the 301 ticks a console never ends it at");
   rr_test_ticks = 849;
   RR_CHECK(rr_fio_gal() < 301u, "to the tick before the drive's last");
   rr_test_ticks = 850;
   RR_CHECK(rr_fio_gal() >= 301u, "and ends with the drive's");
   rr_test_port  = 0;
   rr_test_ticks = 300;
   RR_CHECK(rr_fio_gal() == 300u, "with the core refusing the count is the game's");
   rr_test_ticks = 301;
   RR_CHECK(rr_fio_gal() == 301u, "and its own 301 ends it");

   /* the Japanese disc, whose load has no last loop: the game played on
    * to the drive's ticks while the core reads, a frame's end after each
    * frame; START ends it; nothing while the core does not read, the
    * ticks are already the drive's, or the skip has the load's calls */
   rr_test_wait(1u, 40u, 0, 0);
   RR_CHECK(rr_test_ticks == 850u, "the wait plays to the drive's ticks");
   RR_CHECK(rr_test_frames == 810u && rr_test_ends == 810u,
         "a frame and its end for each tick");
   rr_test_wait(1u, 40u, 100u, 0);
   RR_CHECK(rr_test_ticks == 100u, "START ends the wait");
   rr_test_wait(0, 40u, 0, 0);
   RR_CHECK(rr_test_frames == 0, "no wait where the core does not read");
   rr_test_wait(1u, 850u, 0, 0);
   RR_CHECK(rr_test_frames == 0, "no wait past the drive's ticks");
   rr_test_wait(1u, 40u, 0, 1);
   RR_CHECK(rr_test_frames == 0, "no wait while the skip has the load's calls");
   rr_test_wait(1u, 849u, 0, 0);
   RR_CHECK(rr_test_frames == 1u, "the tick before the drive's last is played");
   rr_test_ticks   = 40u;
   rr_test_frames  = 0;
   rr_test_site[1] = 0;
   rr_fio_wait();
   RR_CHECK(rr_test_frames == 0, "no wait unless both of the load's calls are the game's");

   if (rr_failures)
      printf("rr_fio: %d FAILED\n", rr_failures);
   else
      printf("rr_fio: ok\n");
   return rr_failures ? 1 : 0;
}
