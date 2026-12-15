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
 * those sectors in before the call returns. The routine's asking how
 * many are still to come is answered too, once: libcd was never told of
 * the read, and asked would find the read before it long past its time
 * and start that one again through the drive, a sector to wait a second
 * and more for. Everything else the routine does it still does.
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
/* What the handler of the screen before a race does once it has shown
 * that screen for two frames: the race's files, the mode that follows,
 * and its count of frames left as that leaves it (one short here, the
 * handler adding its one on the way out) */
#define RRR_FIO_RACE_LOAD() \
   do { \
      (*(void (*)(void))RRRA_LOADING_LOAD)(); \
      *(volatile unsigned short *)RRRA_LOADING_MODE  = 0x10; \
      *(volatile unsigned short *)RRRA_LOADING_COUNT = 1; \
   } while (0)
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
   if (!RRR_FIO_REQ[3])
      return 0;
   /* the wait that follows is answered here, once */
   RRR_FIO_STATE[1] = 1;
   return 1u;
}

/* The game asking how many sectors are still to come, after the call
 * above: 1 where that read was the core's, and the answer is none; 0
 * where the game's own CdReadSync must answer, as for every read the
 * drive did. libcd knows nothing of a read the core did: asked, it
 * would find the read before it long past its time and start that one
 * again through the drive. */
u32 rrr_fio_sync(void)
{
   if (!RRR_FIO_STATE[1])
      return 0;
   RRR_FIO_STATE[1] = 0;
   return 1u;
}

#ifndef RRR_FIO_BOOT
/* The screen put up before a race, called where its handler would draw
 * it. The game shows it for two frames before it loads so that there is
 * something to look at while the drive works. Where the core brings the
 * files in there is nothing to wait for: the race is loaded here, in
 * the frame the screen would first have been drawn, and the screen
 * never is. 1 where that was done; 0 where the game's own drawing must
 * run, as on a real disc or with the tray open. */
u32 rrr_fio_screen(void)
{
   if (!RRR_FIO_PORT_READ())
      return 0;
   RRR_FIO_RACE_LOAD();
   return 1u;
}

/* The memory cards' directories, which the game has the BIOS read as it
 * starts (_bu_init) and which the BIOS takes some 75 frames over, the
 * screen black: nothing of the game's asks for a card before its
 * records are loaded or saved, and each of those begins in one routine
 * (RRRA_CARD_BEGIN). So where the core reads the image the start-up's
 * call is kept for later, 1 here and nothing done; 0 where the game's
 * own call must run. */
u32 rrr_fio_card_start(void)
{
   if (!RRR_FIO_PORT_READ())
      return 0;
   RRR_FIO_STATE[2] = 1;
   return 1u;
}

/* The first thing the game does with a card: 1, once, where the call
 * above was kept, and the BIOS reads the directories now */
u32 rrr_fio_card_use(void)
{
   if (!RRR_FIO_STATE[2])
      return 0;
   RRR_FIO_STATE[2] = 0;
   return 1u;
}
#endif
