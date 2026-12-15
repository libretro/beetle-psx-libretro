/* Ridge Racer: the sectors of a file read from the disc image in one
 * call instead of through the emulated drive.
 *
 * The game loads a file with one routine (RRA_LOADFILE). It is given
 * the file, works out how many whole sectors its length needs, sets the
 * position, reads them, and waits for them, up to ten times over if the
 * drive fails. Between those steps it draws the game it plays while it
 * loads (RRA_LOAD_DRAW) and waits for the frame's end (RRA_LOAD_WAIT),
 * twice before the read, once for every pass of the wait, and once
 * after. That game is stepped by those frames and by nothing else.
 *
 * So the routine is left to run exactly as it is, and only the one call
 * that fetches the sectors is the core's: the game has already set the
 * position, the file is still pointed at by s1, and the core brings
 * those sectors in before the call returns. The routine's asking how
 * many are still to come is answered too, once: libcd was never told of
 * the read, and asked would find the read before it long past its time
 * and start that one again through the drive. Everything else the
 * routine does it still does.
 *
 * Where the core will not (no disc image of its own, a drive rather
 * than an image, the tray open, or the game's Fast I/O setting off),
 * the game's own read runs in its place and the load takes the drive's
 * time as it always has.
 *
 * Built for the R3000; see build.sh. */

#ifndef RR_FIO_HOST
typedef unsigned int u32;
typedef unsigned char u8;
#endif

/* The patch's own words in patch memory (rr_fio.ld): the first is its
 * setting, which the core writes, and the four from the fifth are a
 * request to the core for a stretch of the disc */
#ifndef RR_FIO_STATE
extern volatile u32 rr_fio[8];
#define RR_FIO_STATE rr_fio
/* PATCH_MANAGER_READ_PORT: a read gives 1 while the core would bring a
 * stretch of the disc, a write of a request's address does it */
#define RR_FIO_PORT_READ()   (*(volatile u32 *)0x1F802078)
#define RR_FIO_PORT_WRITE(v) (*(volatile u32 *)0x1F802078 = (v))
#endif
#ifndef RR_FIO_PTR
#define RR_FIO_PTR u32
#endif
#define RR_FIO_REQ    (RR_FIO_STATE + 4)
#define RR_FIO_SECTOR 2048u

static u32 rr_fio_bcd(u32 v)
{
   return ((v >> 4) & 15u) * 10u + (v & 15u);
}

/* The first sector from the four bytes of a position, which are the
 * minute, the second and the sector on the disc, each in binary coded
 * decimal, as the drive counts them from two seconds in */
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

/* The sectors the game asked its drive for, brought in by the core
 * instead: 1 where they are in, 0 where the game's own read must run.
 * loc is the file the game is loading, whose position it has just given
 * the drive. */
u32 rr_fio_read(u32 sectors, u32 dest, const u8 *loc)
{
   u32 lba;

   if (!RR_FIO_PORT_READ())
      return 0;
   if (!sectors || !rr_fio_lba(loc, &lba))
      return 0;
   RR_FIO_REQ[0] = lba;
   RR_FIO_REQ[1] = sectors * RR_FIO_SECTOR;
   RR_FIO_REQ[2] = dest;
   RR_FIO_REQ[3] = 0;
   RR_FIO_PORT_WRITE((u32)(RR_FIO_PTR)RR_FIO_REQ);
   if (!RR_FIO_REQ[3])
      return 0;
   /* the wait that follows is answered here, once */
   RR_FIO_STATE[1] = 1;
   return 1u;
}

/* The game asking how many sectors are still to come, after the call
 * above: 1 where that read was the core's, and the answer is none; 0
 * where the game's own CdReadSync must answer, as for every read the
 * drive did. libcd knows nothing of a read the core did: asked, it
 * would find the read before it long past its time and start that one
 * again through the drive. */
u32 rr_fio_sync(void)
{
   if (!RR_FIO_STATE[1])
      return 0;
   RR_FIO_STATE[1] = 0;
   return 1u;
}

/* The count of the ticks of the game played while the disc loads, as
 * the load's last loop asks for it: the loop goes on, the game played,
 * while that count is under 301 and START is not down, which on a
 * console is never the wait, the drive having taken some 850 ticks by
 * then. With the files in at once that would be the first 301 ticks and
 * no more, too few to clear the screen in. So while the core reads the
 * image the count is given as none until it is the drive's: the game is
 * there to be played for as long as a console gives it, and START ends
 * it, as the loop always let it. Where the core does not read, the
 * count is the game's own. */
#if !defined(RR_FIO_HOST) && !RRA_GAL
/* a disc without the game played while it loads (the bonus disc's RR30) */
#define RR_FIO_NO_GAL
#endif
#ifndef RR_FIO_NO_GAL
#ifndef RR_FIO_GAL_TICKS
#define RR_FIO_GAL_TICKS() (*(volatile u32 *)(*(volatile u32 *)RRA_GAL))
#define RR_FIO_GAL_DRIVE   RRA_GAL_DRIVE_TICKS
#endif
u32 rr_fio_gal(void)
{
   u32 ticks = RR_FIO_GAL_TICKS();

   if (RR_FIO_PORT_READ() && ticks < (u32)RR_FIO_GAL_DRIVE)
      return 0;
   return ticks;
}
#endif

/* The Japanese disc's load has no last loop: it returns as the last
 * file is in, and with the files in at once the game played while it
 * loads would be over in a few frames. So there the call that follows
 * the last file (RRA_GAL_WAIT_AFTER) is followed by such a loop, made
 * here, while the core reads the image: the game's frame and its end,
 * through the targets of the load's own last calls of them, until the
 * ticks are the drive's or START is down. Where those calls are not the
 * game's (Skip Galaxian Minigame at Start has them), the game is not
 * played, and there is nothing to wait for. */
#ifdef RRA_GAL_WAIT_AFTER
#ifndef RR_FIO_GAL_SITE
#define RR_FIO_GAL_SITE(n)  (*(volatile u32 *)(RRA_GAL_LAST_FRAME + 8u * (n)))
#define RR_FIO_GAL_PAD()    (*(volatile unsigned short *)RRA_GAL_PAD)
#define RR_FIO_GAL_CALL(a)  ((void (*)(void))(a))()
#endif
static u32 rr_fio_jal(u32 word, u32 target)
{
   return word == (0x0C000000u | ((target >> 2) & 0x03FFFFFFu));
}

void rr_fio_wait(void)
{
   if (!rr_fio_jal(RR_FIO_GAL_SITE(0), RRA_GAL_FRAME)
         || !rr_fio_jal(RR_FIO_GAL_SITE(1), RRA_GAL_FRAME_END))
      return;
   while (RR_FIO_PORT_READ()
         && RR_FIO_GAL_TICKS() < (u32)RR_FIO_GAL_DRIVE
         && !(RR_FIO_GAL_PAD() & 0x800u))
   {
      RR_FIO_GAL_CALL(RRA_GAL_FRAME);
      RR_FIO_GAL_CALL(RRA_GAL_FRAME_END);
   }
}
#endif
