/* Ridge Racer: its files read from the disc image in one call instead of
 * through the emulated drive.
 *
 * The game loads a file with one routine (RRA_LOADFILE): it is given a
 * CdlFILE — the position on the disc as four BCD bytes, then the length
 * in bytes — and where the file goes. It sets the position, reads as
 * many whole sectors as the length needs, waits for them, and gives the
 * length back, trying ten times over before it gives up. Here the core
 * brings those sectors from the disc image before the write ends and the
 * routine is not run at all; where it will not (no disc of its own to
 * read, a drive rather than an image, or the game's Fast I/O setting
 * off) the routine runs as ever.
 *
 * Nothing of the game's own is changed beyond the one word that leads
 * here, so its words put back at any time leave it as it always was.
 *
 * Built for the R3000; see build.sh. */

#ifndef RR_FIO_HOST
typedef unsigned int u32;
typedef unsigned char u8;
#endif

/* The patch's own eight words in patch memory (rr_fio.ld): the first is
 * its setting, which the core writes, and the four from the fifth are a
 * request to the core for a stretch of the disc */
#ifndef RR_FIO_STATE
extern volatile u32 rr_fio[8];
#define RR_FIO_STATE rr_fio
/* PATCH_MANAGER_READ_PORT: a read gives 1 while the core would bring a
 * stretch of the disc, a write of a request's address does it */
#define RR_FIO_PORT_READ()   (*(volatile u32 *)0x1F802078)
#define RR_FIO_PORT_WRITE(v) (*(volatile u32 *)0x1F802078 = (v))
#endif
/* a place in the console's memory, which the test bench puts in memory
 * of its own */
#ifndef RR_FIO_AT
#define RR_FIO_AT(a) ((u8 *)(a))
#endif
#ifndef RR_FIO_PTR
#define RR_FIO_PTR u32
#endif
#define RR_FIO_REQ   (RR_FIO_STATE + 4)
#define RR_FIO_SECTOR 2048u

static u32 rr_fio_bcd(u32 v)
{
   return ((v >> 4) & 15u) * 10u + (v & 15u);
}

/* The file's first sector from the four bytes of its position, which are
 * the minute, the second and the sector on the disc, each in binary
 * coded decimal, as the drive counts them from two seconds in */
static u32 rr_fio_lba(const u8 *loc, u32 *out)
{
   u32 m = rr_fio_bcd(loc[0]), s = rr_fio_bcd(loc[1]), f = rr_fio_bcd(loc[2]);
   u32 pos;
   if (s >= 60u || f >= 75u)
      return 0;
   pos = (m * 60u + s) * 75u + f;
   if (pos < 150u)
      return 0;
   *out = pos - 150u;
   return 1;
}

/* The file brought in by the core: 1 where it was, and the game's own
 * loading is not run; 0 where it must run as ever */
u32 rr_fio_load(u32 file, u32 dest)
{
   const u8 *loc = RR_FIO_AT(file);
   u32 size, lba, bytes;

   if (!RR_FIO_PORT_READ())
      return 0;
   if (!rr_fio_lba(loc, &lba))
      return 0;
   size = *(const u32 *)(const void *)(loc + 4);
   if (!size)
      return 0;
   /* the game reads whole sectors, as many as the length needs */
   bytes = ((size + (RR_FIO_SECTOR - 1u)) / RR_FIO_SECTOR) * RR_FIO_SECTOR;
   RR_FIO_REQ[0] = lba;
   RR_FIO_REQ[1] = bytes;
   RR_FIO_REQ[2] = dest;
   RR_FIO_REQ[3] = 0;
   RR_FIO_PORT_WRITE((u32)(RR_FIO_PTR)RR_FIO_REQ);
   return RR_FIO_REQ[3] ? 1u : 0u;
}
