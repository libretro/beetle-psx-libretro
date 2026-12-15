/* Ridge Racer Revolution: its files read from the disc image in one call
 * instead of through the emulated drive.
 *
 * The game loads a file with one of two routines of the same shape
 * (RRRA_LOADFILE and RRRA_LOADFILE2). Each is given the file's name and
 * where the file goes: it looks the name up on the disc (CdSearchFile,
 * RRRA_SEARCHFILE, which fills in the position on the disc as four bytes
 * of binary coded decimal and the length in bytes), works out how many
 * whole sectors the length needs, sets the position, reads them, waits
 * in a loop for them, and gives the length back. Nothing is called back
 * and nothing else runs meanwhile.
 *
 * Here the name is looked up the same way and the core brings those
 * sectors from the disc image before the write ends; the routine is not
 * run at all. Where the core will not (no disc of its own to read, a
 * drive rather than an image, or the game's Fast I/O setting off), or
 * where the name is not found, the routine runs as ever.
 *
 * The two routines are in code the game reads in once and keeps, and the
 * word each of them is entered by names it: the core writes nothing
 * while those words are not the ones it knows.
 *
 * Built for the R3000; see build.sh. */

#ifndef RRR_FIO_HOST
typedef unsigned int u32;
typedef unsigned char u8;
#endif

/* The patch's own twelve words in patch memory (rrr_fio.ld): the first is
 * its setting, which the core writes, the four from the fifth are a
 * request to the core for a stretch of the disc, and the three from the
 * ninth are where the name is looked up into */
#ifndef RRR_FIO_STATE
extern volatile u32 rrr_fio[12];
#define RRR_FIO_STATE rrr_fio
/* PATCH_MANAGER_READ_PORT */
#define RRR_FIO_PORT_READ()   (*(volatile u32 *)0x1F802078)
#define RRR_FIO_PORT_WRITE(v) (*(volatile u32 *)0x1F802078 = (v))
/* CdSearchFile(file, name): the game's own, in code it keeps */
#define RRR_FIO_SEARCH(file, name) \
   ((*(u32 (*)(u32, u32))RRRA_SEARCHFILE)((file), (name)))
/* The game's own drawing, and its wait for the frame's end */
#define RRR_FIO_FRAME() \
   do { \
      (*(void (*)(void))RRRA_LOAD_DRAW)(); \
      (*(void (*)(void))RRRA_LOAD_WAIT)(); \
   } while (0)
#endif
#ifndef RRR_FIO_AT
#define RRR_FIO_AT(a) ((u8 *)(a))
#endif
#ifndef RRR_FIO_PTR
#define RRR_FIO_PTR u32
#endif
#define RRR_FIO_REQ    (RRR_FIO_STATE + 4)
#define RRR_FIO_FILE   (RRR_FIO_STATE + 8)
#define RRR_FIO_SECTOR 2048u

static u32 rrr_fio_bcd(u32 v)
{
   return ((v >> 4) & 15u) * 10u + (v & 15u);
}

/* The file's first sector from the four bytes of its position, which are
 * the minute, the second and the sector on the disc, each in binary
 * coded decimal, as the drive counts them from two seconds in */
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

/* The file brought in by the core: its length, and the game's own
 * loading is not run; 0 where that must run as ever */
u32 rrr_fio_load(u32 name, u32 dest)
{
   const u8 *loc = (const u8 *)(const void *)RRR_FIO_FILE;
   u32 size, lba, bytes, n;

   if (!RRR_FIO_PORT_READ())
      return 0;
   if (!RRR_FIO_SEARCH((u32)(RRR_FIO_PTR)RRR_FIO_FILE, name))
      return 0;
   if (!rrr_fio_lba(loc, &lba))
      return 0;
   size = RRR_FIO_FILE[1];
   if (!size)
      return 0;
   /* the routines read whole sectors, as many as the length needs */
   bytes = ((size + (RRR_FIO_SECTOR - 1u)) / RRR_FIO_SECTOR) * RRR_FIO_SECTOR;
   RRR_FIO_REQ[0] = lba;
   RRR_FIO_REQ[1] = bytes;
   RRR_FIO_REQ[2] = dest;
   RRR_FIO_REQ[3] = 0;
   RRR_FIO_PORT_WRITE((u32)(RRR_FIO_PTR)RRR_FIO_REQ);
   if (!RRR_FIO_REQ[3])
      return 0;
   /* The file is in, and now the frames the game's own loading would
    * have spent on it. What it loads behind moves on across them: the
    * screen with the car on it takes its files one frame at a time and
    * never leaves without them, and the game played while it loads is
    * drawn and stepped by these two. */
   for (n = 0; n < RRR_FIO_FRAMES; n++)
      RRR_FIO_FRAME();
   return size;
}
