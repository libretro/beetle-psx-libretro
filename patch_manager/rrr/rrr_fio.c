/* Ridge Racer Revolution: the sectors of a file read from the disc image
 * in one call instead of through the emulated drive.
 *
 * The game loads a file with one of two routines of the same shape. Each
 * looks the name up on the disc (CdSearchFile, which fills in a CdlFILE
 * on its stack: the position as four bytes of binary coded decimal, then
 * the length), works out how many whole sectors the length needs, sets
 * the position, reads them, and waits for them. Between those steps it
 * draws (RRRA_LOAD_DRAW) and waits for the frame's end (RRRA_LOAD_WAIT),
 * twice before the read, once for every pass of the wait, and once
 * after. What the game puts up while it loads moves on across those
 * frames: the screen with the car on it takes its files one frame at a
 * time and leaves for the race once it has them.
 *
 * So the routines are left to run exactly as they are, and only the one
 * call that fetches the sectors is the core's: the game has already set
 * the position, the CdlFILE is still on its stack, and the core brings
 * those sectors in before the call returns. The wait that follows finds
 * nothing outstanding and ends, and everything else the routine does it
 * still does.
 *
 * Where the core will not (no disc image of its own, a drive rather than
 * an image, the tray open, or the game's Fast I/O setting off), the
 * game's own read runs in its place and the load takes the drive's time
 * as it always has.
 *
 * Built for the R3000; see build.sh. */

#ifndef RRR_FIO_HOST
typedef unsigned int u32;
typedef unsigned char u8;
#endif

/* The patch's own words in patch memory (rrr_fio.ld): the first is its
 * setting, which the core writes, and the four from the fifth are a
 * request to the core for a stretch of the disc */
#ifndef RRR_FIO_STATE
extern volatile u32 rrr_fio[12];
#define RRR_FIO_STATE rrr_fio
/* PATCH_MANAGER_READ_PORT */
#define RRR_FIO_PORT_READ()   (*(volatile u32 *)0x1F802078)
#define RRR_FIO_PORT_WRITE(v) (*(volatile u32 *)0x1F802078 = (v))
#endif
#ifndef RRR_FIO_PTR
#define RRR_FIO_PTR u32
#endif
#define RRR_FIO_REQ    (RRR_FIO_STATE + 4)
#define RRR_FIO_SECTOR 2048u

static u32 rrr_fio_bcd(u32 v)
{
   return ((v >> 4) & 15u) * 10u + (v & 15u);
}

/* The first sector from the four bytes of a position, which are the
 * minute, the second and the sector on the disc, each in binary coded
 * decimal, as the drive counts them from two seconds in */
static u32 rrr_fio_lba(const u8 *loc, u32 *out)
{
   u32 m = rrr_fio_bcd(loc[0]), s = rrr_fio_bcd(loc[1]), f = rrr_fio_bcd(loc[2]);
   u32 pos;
   if (s >= 60u || f >= 75u)
      return 0;
   pos = (m * 60u + s) * 75u + f;
   if (pos < 150u)
      return 0;
   *out = pos - 150u;
   return 1;
}

/* The sectors the game asked its drive for, brought in by the core
 * instead: 1 where they are in, 0 where the game's own read must run.
 * loc is the CdlFILE the game left on its stack, whose position it has
 * just given the drive. */
u32 rrr_fio_read(u32 sectors, u32 dest, const u8 *loc)
{
   u32 lba;

   if (!RRR_FIO_PORT_READ())
      return 0;
   if (!sectors || !rrr_fio_lba(loc, &lba))
      return 0;
   RRR_FIO_REQ[0] = lba;
   RRR_FIO_REQ[1] = sectors * RRR_FIO_SECTOR;
   RRR_FIO_REQ[2] = dest;
   RRR_FIO_REQ[3] = 0;
   RRR_FIO_PORT_WRITE((u32)(RRR_FIO_PTR)RRR_FIO_REQ);
   return RRR_FIO_REQ[3] ? 1u : 0u;
}
