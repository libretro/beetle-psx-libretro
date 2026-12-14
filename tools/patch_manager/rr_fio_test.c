/* Ridge Racer's files read from the disc image (patch_manager/rr/
 * rr_fio.c) on the host, in memory of its own: a file's position in
 * binary coded decimal becomes the sector the drive would read, the
 * request covers it in whole sectors, a position or a length the game
 * could not have is left to the game's own loading, and so is every
 * file while the core will not bring one.
 *
 *   cc -std=c89 -pedantic -Wall -o rr_fio_test rr_fio_test.c
 *   ./rr_fio_test */
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;

#define RR_TEST_MEM 0x20000u
static u8  rr_test_mem[RR_TEST_MEM];
static u32 rr_test_state[8];
static u32 rr_test_port;
static u32 rr_test_reads;
static u32 rr_test_lba, rr_test_bytes, rr_test_dest;
static void rr_test_port_write(u32 address);

#define RR_FIO_HOST
#define RR_FIO_PTR   size_t
#define RR_FIO_STATE rr_test_state
#define RR_FIO_AT(a) (rr_test_mem + (a))
#define RR_FIO_PORT_READ()   rr_test_port
#define RR_FIO_PORT_WRITE(v) rr_test_port_write(v)
#include "../../patch_manager/rr/rr_fio.c"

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
   req[3] = 0;
   if (!rr_test_port)
      return;
   rr_test_lba   = req[0];
   rr_test_bytes = req[1];
   rr_test_dest  = req[2];
   rr_test_reads++;
   req[3] = 1;
}

/* A file the game would load: its position on the disc as the drive
 * counts it, written where the game keeps it, then its length */
#define RR_FILE 0x100u

static void rr_put_file(u32 m, u32 s, u32 f, u32 size)
{
   u8 *p = rr_test_mem + RR_FILE;
   p[0] = (u8)(((m / 10u) << 4) | (m % 10u));
   p[1] = (u8)(((s / 10u) << 4) | (s % 10u));
   p[2] = (u8)(((f / 10u) << 4) | (f % 10u));
   p[3] = 0;
   p[4] = (u8)size;        p[5] = (u8)(size >> 8);
   p[6] = (u8)(size >> 16); p[7] = (u8)(size >> 24);
}

static void rr_reset(void)
{
   memset(rr_test_mem, 0, sizeof rr_test_mem);
   memset(rr_test_state, 0, sizeof rr_test_state);
   rr_test_port  = 1;
   rr_test_reads = 0;
}

int main(void)
{
   rr_reset();

   /* the position the game keeps is the drive's own count, two seconds
    * in: 0:08:28 is sector 478, the first file this game loads */
   rr_put_file(0, 8, 28, 32768u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 1, "the core brings the file in");
   RR_CHECK(rr_test_lba == 478u, "from the sector the drive would read");
   RR_CHECK(rr_test_bytes == 32768u, "for the bytes the file has");
   RR_CHECK(rr_test_dest == 0x8000u, "to where the game wants it");
   RR_CHECK(rr_test_reads == 1, "in one call");

   /* a length that is not whole sectors: the game reads as many whole
    * sectors as it needs, and so does this */
   rr_put_file(0, 8, 28, 32769u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 1, "a part sector is brought in");
   RR_CHECK(rr_test_bytes == 32768u + 2048u,
         "as the whole sectors the length needs");
   rr_put_file(0, 8, 28, 1u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 1, "a file of one byte too");
   RR_CHECK(rr_test_bytes == 2048u, "as one whole sector");

   /* every minute and second counts as the drive counts them */
   rr_put_file(1, 0, 0, 2048u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 1, "a file a minute in");
   RR_CHECK(rr_test_lba == 60u * 75u - 150u, "is that many sectors in");
   rr_put_file(12, 34, 56, 2048u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 1, "a file further in");
   RR_CHECK(rr_test_lba == (12u * 60u + 34u) * 75u + 56u - 150u,
         "counts its minutes, seconds and sectors");

   /* a position or a length the game could not have, left to it */
   rr_test_reads = 0;
   rr_put_file(0, 60, 0, 2048u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 0, "a second past sixty is not one");
   rr_put_file(0, 0, 75, 2048u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 0, "a sector past seventy-five is not one");
   rr_put_file(0, 1, 0, 2048u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 0, "a position before the first sector is not one");
   rr_put_file(0, 8, 28, 0u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 0, "a file of no length is not one");
   RR_CHECK(rr_test_reads == 0, "and the core is asked for none of them");

   /* the core refusing: the game's own loading, every time */
   rr_test_port  = 0;
   rr_test_reads = 0;
   rr_put_file(0, 8, 28, 32768u);
   RR_CHECK(rr_fio_load(RR_FILE, 0x8000u) == 0,
         "with the core refusing the game loads it as ever");
   RR_CHECK(rr_test_reads == 0, "and the core is not asked");

   if (rr_failures)
      printf("rr_fio: %d FAILED\n", rr_failures);
   else
      printf("rr_fio: ok\n");
   return rr_failures ? 1 : 0;
}
