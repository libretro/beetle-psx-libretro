/* Final Fantasy VII: the game's modules kept unpacked in the 6 MiB of
 * main RAM past the console's 2 MiB, which the game never uses, on a
 * console with 8 MiB.
 *
 * The game runs one module at a time at 0x800A0000 and swaps them as it
 * goes: the field, the battle, the world map, the minigames. A swap
 * reads the module's file from the disc (0x80033E34, a0 its position on
 * the disc, a1 its length, a2 where it goes) and unpacks it (0x80015CA0,
 * a0 the file, a1 where it goes; deflate behind a header of the unpacked
 * length and the length to clear after it). Nothing in the game
 * remembers a module it has already had, so every random encounter reads
 * the battle's 130,322 bytes and unpacks them into 342,188, and reads
 * the field's 85,435 and unpacks them into 264,008 when it comes back.
 *
 * Here the unpacked module is kept, the first time, where the game
 * cannot see it. The next time the read is left undone and the unpack
 * copies what is kept: the bytes the unpack would have written, and the
 * same clearing after them. What is kept is known by the position and
 * length of the read that brought it and by where that read put it and
 * where it was unpacked, so only the same file unpacked the same way is
 * served from it.
 *
 * Nothing of the game's own is changed, so its words put back at any
 * time leave it as it always was; what is kept lives in the console's
 * memory, so a savestate holds it as it was taken.
 *
 * Built for the R3000; see build.sh. */

#ifndef XRAM_HOST
typedef unsigned int u32;
typedef unsigned char u8;
#endif

/* tools/patch_manager/ff_xram_test.c puts these in memory of its own */
#ifndef FF_XR_HEAD
#define FF_XR_HEAD  ((volatile u32 *)0x80200000)
#define FF_XR_DIR   ((volatile u32 *)0x80200040)
#define FF_XR_DATA  0x80210000u
#define FF_XR_END   0x80800000u
#endif
#ifndef FF_XR_PTR
#define FF_XR_PTR u32
#endif
/* a place in the console's memory, which the test bench puts in memory of
 * its own */
#ifndef FF_XR_AT
#define FF_XR_AT(a) ((u8 *)(a))
#endif

/* The game's loader (ff7/README.md 4.12): one command at a time, its
 * state at FF_LD_STATE, stepped by the game's own waits (0x80034B44 on
 * an NTSC disc), never by an interrupt. A read that unpacks as it comes
 * (command 0xB) reads nine sectors at a time into a ring and hands each
 * nine to the game's unpacker, which says whether it wants more. The
 * state after the last is FF_LD_DONE, from which the loader's own end
 * follows: what the game asked to be called, then idle. A PAL disc's
 * kernel has all of it elsewhere, and so do the Japanese releases'.
 * tools/patch_manager/ff_xram_test.c
 * puts these in memory of its own */
#ifndef FF_LD_STATE
#ifdef FF_XRAM_PAL
#define FF_LD_STATE   (*(volatile u32 *)0x80071944)
#define FF_LD_SECTORS (*(volatile u32 *)0x80071950)
#define FF_LD_LBA     (*(volatile u32 *)0x80062DA0)
#define FF_LD_RING    0x800697F4u
#define FF_LD_IN      (*(volatile u32 *)0x80034CCC)
#define FF_LD_OUT     (*(volatile u32 *)0x80034CD0)
#define FF_LD_TOPOS(lba) \
   ((*(void (*)(u32, u32))0x8003E1C4)((lba), 0x8007194Cu))
#elif defined(FF_XRAM_JP)
#define FF_LD_STATE   (*(volatile u32 *)0x80070A18)
#define FF_LD_SECTORS (*(volatile u32 *)0x80070A24)
#define FF_LD_LBA     (*(volatile u32 *)0x800688A0)
#define FF_LD_RING    0x800688A8u
#define FF_LD_IN      (*(volatile u32 *)0x80034AF8)
#define FF_LD_OUT     (*(volatile u32 *)0x80034AFC)
#define FF_LD_TOPOS(lba) \
   ((*(void (*)(u32, u32))0x8003E080)((lba), 0x80070A20u))
#elif defined(FF_XRAM_INT)
/* the drive's place is in the kernel's small data ($gp 0x80062B94) */
#define FF_LD_STATE   (*(volatile u32 *)0x800718C8)
#define FF_LD_SECTORS (*(volatile u32 *)0x800718D4)
#define FF_LD_LBA     (*(volatile u32 *)0x80062D24)
#define FF_LD_RING    0x80069778u
#define FF_LD_IN      (*(volatile u32 *)0x80034C38)
#define FF_LD_OUT     (*(volatile u32 *)0x80034C3C)
#define FF_LD_TOPOS(lba) \
   ((*(void (*)(u32, u32))0x8003E108)((lba), 0x800718D0u))
#else
#define FF_LD_STATE   (*(volatile u32 *)0x80071A60)
#define FF_LD_SECTORS (*(volatile u32 *)0x80071A6C)
#define FF_LD_LBA     (*(volatile u32 *)0x800698E8)
#define FF_LD_RING    0x800698F0u
#define FF_LD_IN      (*(volatile u32 *)0x80034CF0)
#define FF_LD_OUT     (*(volatile u32 *)0x80034CF4)
#define FF_LD_TOPOS(lba) \
   ((*(void (*)(u32, u32))0x8003E2D0)((lba), 0x80071A68u))
#endif
#endif
#define FF_LD_READ    3u
#define FF_LD_STREAM  0xBu
#define FF_LD_DONE    0x11u
#define FF_LD_CHUNK   9u

/* The swirl into a battle: a picture of the field broken up over 79
 * steps, one every two vertical blanks, run by the vertical blank's own
 * callback while its mode word (FF_SW_MODE) is FF_SW_SWIRL, which it
 * clears after the last step. From FF_SW_BLACK on, the screen is black:
 * it is the time the drive takes to bring the battle in. The battle
 * waits for the mode word once all its files are in, and says so here
 * first (FF_SW_WAITING, set by ff_xram_stubs.S as it does). */
#ifndef FF_SW_MODE
#ifdef FF_XRAM_PAL
#define FF_SW_MODE (*(volatile unsigned short *)0x80095CA8)
#define FF_SW_STEP (*(volatile u32 *)0x8019DA9C)
#elif defined(FF_XRAM_JP)
#define FF_SW_MODE (*(volatile unsigned short *)0x8009456C)
#define FF_SW_STEP (*(volatile u32 *)0x8019DA9C)
#elif defined(FF_XRAM_INT)
#define FF_SW_MODE (*(volatile unsigned short *)0x8009542C)
#define FF_SW_STEP (*(volatile u32 *)0x8019DA9C)
#else
#define FF_SW_MODE (*(volatile unsigned short *)0x80095DD4)
#define FF_SW_STEP (*(volatile u32 *)0x8019DA9C)
#endif
#endif
#define FF_SW_SWIRL 3u
#define FF_SW_BLACK 29u

/* The kernel's count of vertical blanks (libetc's), and the fields a read
 * that unpacks as it comes is held from the core after the game posts it
 * (ff_xram_seek) */
#ifndef FF_LD_VCOUNT
#ifdef FF_XRAM_PAL
#define FF_LD_VCOUNT (*(volatile u32 *)0x80051434)
#elif defined(FF_XRAM_JP)
#define FF_LD_VCOUNT (*(volatile u32 *)0x80051330)
#elif defined(FF_XRAM_INT)
#define FF_LD_VCOUNT (*(volatile u32 *)0x800513B8)
#else
#define FF_LD_VCOUNT (*(volatile u32 *)0x80051568)
#endif
#endif
#define FF_LD_SEEK_FIELDS 4u

/* The game's GPU still has work that reads the console's RAM: libgpu's
 * queue of commands (LoadImage among them, which reads its pixels from
 * RAM when the GPU gets to it) not empty, or the GPU's DMA running */
#ifndef FF_LD_GPU_BUSY
#ifdef FF_XRAM_PAL
#define FF_LD_GPU_QIN  (*(volatile u32 *)0x80062BD0)
#define FF_LD_GPU_QOUT (*(volatile u32 *)0x80062BD4)
#elif defined(FF_XRAM_JP)
#define FF_LD_GPU_QIN  (*(volatile u32 *)0x80062ACC)
#define FF_LD_GPU_QOUT (*(volatile u32 *)0x80062AD0)
#elif defined(FF_XRAM_INT)
#define FF_LD_GPU_QIN  (*(volatile u32 *)0x80062B54)
#define FF_LD_GPU_QOUT (*(volatile u32 *)0x80062B58)
#else
#define FF_LD_GPU_QIN  (*(volatile u32 *)0x80062D04)
#define FF_LD_GPU_QOUT (*(volatile u32 *)0x80062D08)
#endif
#define FF_LD_GPU_BUSY() (FF_LD_GPU_QIN != FF_LD_GPU_QOUT \
      || (*(volatile u32 *)0x1F8010A8 & 0x01000000u))
#endif
#define FF_SW_LAST  0x4Eu

/* The patch's own sixteen words in patch memory (ff_xram.ld): the first
 * is its setting, which the core writes; from the fifth, a request to
 * the core: four words for a stretch of the disc, seven for an unpack
 * (never both at once). They are in patch
 * memory and not in the memory past 2 MiB, which a console of 2 MiB does
 * not have */
#ifndef FF_XR_STATE
extern volatile u32 ff_xram[16];
#define FF_XR_STATE  ff_xram
/* PATCH_MANAGER_READ_PORT: a read gives 1 while the core would bring a
 * stretch of the disc, a write of a request's address does it */
#define FF_XR_PORT_READ()   (*(volatile u32 *)0x1F802078)
#define FF_XR_PORT_WRITE(v) (*(volatile u32 *)0x1F802078 = (v))
#endif
/* PATCH_MANAGER_UNPACK_PORT: a read gives the formats the core unpacks,
 * a write of a request's address unpacks */
#ifndef FF_XR_UNPACK_READ
#define FF_XR_UNPACK_READ()   (*(volatile u32 *)0x1F802080)
#define FF_XR_UNPACK_WRITE(v) (*(volatile u32 *)0x1F802080 = (v))
#endif
#define FF_XR_LZSS32 1u
#define FF_XR_GZIP   2u
#define FF_XR_IMAGE  0x80000000u
/* the end of the console's own 2 MiB, past which nothing the game loads
 * goes */
#ifndef FF_XR_RAM_END
#define FF_XR_RAM_BASE 0x80000000u
#define FF_XR_RAM_END  0x80200000u
#endif
/* PATCH_MANAGER_PARAM_RESIDENT: the game's expansion RAM option is on
 * and the console has 8 MiB */
#define FF_XR_RESIDENT 0x20000000u
#define FF_XR_REQ      (FF_XR_STATE + 4)
/* a read of the disc's directory the core did, whose wait is answered */
#define FF_XR_DIRSYNC  (FF_XR_STATE[12])
/* the battle waits for the swirl into it to end, its files all in */
#define FF_SW_WAITING  (FF_XR_STATE[13])
/* a read that unpacks as it comes, held after it was posted: the field
 * it was first seen at and its place on the disc (0 for none) */
#define FF_LD_SEEN_AT  (FF_XR_STATE[14])
#define FF_LD_SEEN_LBA (FF_XR_STATE[15])

/* what is kept outlives the patch going out and in, as the memory does:
 * head[0] says the memory holds this layout, head[1] is the next free
 * byte of it */
#define FF_XR_MAGIC  0x46463758u
#define FF_XR_NEXT   (FF_XR_HEAD[1])
#ifndef FF_XR_SLOTS
#define FF_XR_SLOTS  16u
#endif
#define FF_XR_WORDS  8u
/* the modules are hundreds of kilobytes; the small files the game
 * unpacks beside them are left to the disc */
#ifndef FF_XR_MIN
#define FF_XR_MIN    0x10000u
#endif

/* a slot: the file (its position on the disc and its length) and the
 * bytes of it as they are read, where it was unpacked and the unpacked
 * bytes, the unpacked length and the length cleared after it. The buffer
 * a read puts the file in is not the file's name here: the game stages
 * the same module in one of two buffers, by turns */
#define FF_XR_LBA    0u
#define FF_XR_LEN    1u
#define FF_XR_POFF   2u
#define FF_XR_DEST   3u
#define FF_XR_USZ    4u
#define FF_XR_BSS    5u
#define FF_XR_UOFF   6u
#define FF_XR_USED   7u

/* The slot a read was served from and the buffer it was served into, for
 * the unpack that follows it, and the read last let through, for the
 * module it brings to be kept. Kept with what is kept, which outlives
 * the patch going out and in, and not in patch memory: the patch's own
 * setting is written there every picture */
#define xr_pending (FF_XR_HEAD[2])
#define xr_pblob   (FF_XR_HEAD[3])
#define xr_lba     (FF_XR_HEAD[4])
#define xr_len     (FF_XR_HEAD[5])
#define xr_blob    (FF_XR_HEAD[6])

static void xr_copy(u8 *dst, const u8 *src, u32 len)
{
   u32 i = 0;
   if (!(((FF_XR_PTR)dst | (FF_XR_PTR)src) & 3u))
   {
      u32 *d = (u32 *)dst;
      const u32 *s = (const u32 *)src;
      u32 n = len >> 2;
      while (i + 4u <= n)
      {
         u32 a = s[i], b = s[i + 1], c = s[i + 2], e = s[i + 3];
         d[i] = a; d[i + 1] = b; d[i + 2] = c; d[i + 3] = e;
         i += 4u;
      }
      for (; i < n; i++)
         d[i] = s[i];
      i <<= 2;
   }
   for (; i < len; i++)
      dst[i] = src[i];
}

static void xr_clear(u32 *dst, u32 words)
{
   u32 i = 0;
   while (i + 4u <= words)
   {
      dst[i] = 0; dst[i + 1] = 0; dst[i + 2] = 0; dst[i + 3] = 0;
      i += 4u;
   }
   for (; i < words; i++)
      dst[i] = 0;
}

/* what is loaded may be kept past the console's own 2 MiB */
static int xr_resident(void)
{
   return (FF_XR_STATE[0] & FF_XR_RESIDENT) != 0;
}

/* A stretch of the disc into the console's RAM, done by the core before
 * the write ends: 1 where it was done, 0 where the drive must read it as
 * ever (no disc of its own to read, a drive rather than an image, or the
 * game's Fast I/O setting off) */
static u32 xr_image(u32 lba, u32 len, u32 dest)
{
   if (!FF_XR_PORT_READ())
      return 0;
   FF_XR_REQ[0] = lba;
   FF_XR_REQ[1] = len;
   FF_XR_REQ[2] = dest;
   FF_XR_REQ[3] = 0;
   FF_XR_PORT_WRITE((u32)(FF_XR_PTR)FF_XR_REQ);
   return FF_XR_REQ[3] ? 1u : 0u;
}

static volatile u32 *xr_slot(u32 i)
{
   return FF_XR_DIR + i * FF_XR_WORDS;
}

static int xr_ready(void)
{
   if (FF_XR_HEAD[0] == FF_XR_MAGIC)
      return 1;
   /* nothing of this layout is there: start it empty */
   {
      u32 i;
      for (i = 0; i < FF_XR_SLOTS; i++)
         xr_slot(i)[FF_XR_USED] = 0;
   }
   FF_XR_NEXT    = FF_XR_DATA;
   xr_pending    = 0;
   xr_pblob      = 0;
   xr_lba        = 0;
   xr_len        = 0;
   xr_blob       = 0;
   FF_XR_HEAD[0] = FF_XR_MAGIC;
   return 1;
}

/* a slot holding the file this read wants */
static u32 xr_find(u32 lba, u32 len)
{
   u32 i;
   for (i = 0; i < FF_XR_SLOTS; i++)
   {
      volatile u32 *s = xr_slot(i);
      if (s[FF_XR_USED] && s[FF_XR_LBA] == lba && s[FF_XR_LEN] == len)
         return i + 1u;
   }
   return 0;
}

/* bytes of the arena for a slot, 0 where there are none left */
static u32 xr_take(u32 len)
{
   u32 next = (FF_XR_NEXT + 3u) & ~3u;
   if (next < FF_XR_DATA || next > FF_XR_END || len > FF_XR_END - next)
      return 0;
   FF_XR_NEXT = next + ((len + 3u) & ~3u);
   return next;
}

/* The read (a0 its position, a1 its length, a2 where it goes, a3 what to
 * call when it is there): 1 where it was done here and the read can be
 * left undone, else 0 and the read as ever.
 *
 * A read with something to call when it is there is left to the drive:
 * the game goes on while it runs and the call is what tells it the bytes
 * have come, and nothing here calls it. The loads this is for name
 * nothing: the game waits for them. */
u32 ff_xram_read(u32 lba, u32 len, u32 dest, u32 done_fn)
{
   u32 slot = 0;
   /* the memory past 2 MiB is only there to be touched while the game's
    * expansion RAM option is on and the console has it */
   int keep;

   /* the game goes on while such a read runs, and is told by the call
    * it named when the bytes are there: the read is posted as ever, so
    * that the call is the loader's own to make, and done at once after
    * (ff_xram_done) */
   if (done_fn)
      return FF_XR_PORT_READ() ? 2u : 0u;
   keep = xr_resident();
   if (keep && xr_ready())
   {
      xr_pending = 0;
      xr_lba     = 0;
      slot       = xr_find(lba, len);
   }
   if (slot)
   {
      /* the bytes the read would have brought, so the buffer holds what
       * it always does whatever the game does with it next */
      xr_copy(FF_XR_AT(dest), FF_XR_AT(xr_slot(slot - 1u)[FF_XR_POFF]), len);
      xr_pending = slot;
      xr_pblob   = dest;
      return 1;
   }
   if (keep)
   {
      xr_lba  = lba;
      xr_len  = len;
      xr_blob = dest;
   }
   /* not kept: the core brings it from the disc image at once where it
    * can, else the drive reads it as ever */
   return xr_image(lba, len, dest);
}

void ff_xram_keep(u32 blob, u32 dest);

/* A packed file unpacked by the core on the host: the bytes written, 0
 * where it did not (no Fast I/O, a format it does not have, a stream not
 * whole), and then nothing was written; in *used the packed bytes taken */
static u32 xr_native(u32 format, u32 from, u32 len, u32 dest, u32 room,
      u32 *used)
{
   *used = 0;
   if (!FF_XR_PORT_READ()
         || !(FF_XR_UNPACK_READ() & (1u << (format & ~FF_XR_IMAGE))))
      return 0;
   FF_XR_REQ[0] = format;
   FF_XR_REQ[1] = from;
   FF_XR_REQ[2] = len;
   FF_XR_REQ[3] = dest;
   FF_XR_REQ[4] = room;
   FF_XR_REQ[5] = 0;
   FF_XR_REQ[6] = 0;
   FF_XR_UNPACK_WRITE((u32)(FF_XR_PTR)FF_XR_REQ);
   *used = FF_XR_REQ[6];
   return FF_XR_REQ[5];
}

/* A module the core unpacks, as the game's unpack would: its header's
 * length written from the gzip member after it and the length after
 * that cleared; 1 where it was */
static u32 xr_native_module(u32 blob, u32 dest)
{
   const volatile u32 *h = (const volatile u32 *)FF_XR_AT(blob);
   u32 usz = h[0], bss = h[1], len, used;
   if (blob < FF_XR_RAM_BASE || blob + 8u >= FF_XR_RAM_END || !usz)
      return 0;
   len = FF_XR_RAM_END - (blob + 8u);
   if (len > 0x80000u)
      len = 0x80000u;
   if (xr_native(FF_XR_GZIP, blob + 8u, len, dest, usz, &used) != usz)
      return 0;
   xr_clear((u32 *)FF_XR_AT(dest + (usz & ~3u)), bss >> 2);
   return 1u;
}

/* The unpack from what is kept: 1 where it was */
static u32 xr_serve_kept(u32 blob, u32 dest)
{
   volatile u32 *s;
   u32 usz, bss, slot;
   if (!xr_resident())
      return 0;
   slot       = xr_pending;
   xr_pending = 0;
   if (!slot)
      return 0;
   s = xr_slot(slot - 1u);
   if (xr_pblob != blob || s[FF_XR_DEST] != dest || !s[FF_XR_USED])
      return 0;
   usz = s[FF_XR_USZ];
   bss = s[FF_XR_BSS];
   xr_copy(FF_XR_AT(dest), FF_XR_AT(s[FF_XR_UOFF]), usz);
   xr_clear((u32 *)FF_XR_AT(dest + (usz & ~3u)), bss >> 2);
   return 1;
}

/* The unpack (a0 the file, a1 where it goes): 1 where what it would
 * write is kept and was written from it, or the core unpacked it (and
 * then it is kept as the game's own unpack would have it kept), else 0
 * and the unpack as ever */
u32 ff_xram_serve(u32 blob, u32 dest)
{
   if (xr_serve_kept(blob, dest))
      return 1u;
   if (!xr_native_module(blob, dest))
      return 0;
   ff_xram_keep(blob, dest);
   return 1u;
}

/* After an unpack of its own: the module kept, where there is room for
 * it and it is one of the large ones. The read it came from is the one
 * last let through into the same place */
void ff_xram_keep(u32 blob, u32 dest)
{
   const u32 *hdr = (const u32 *)FF_XR_AT(blob);
   u32 usz, bss, i, free_slot = FF_XR_SLOTS, poff, uoff;
   if (!xr_resident() || !xr_lba || xr_blob != blob)
      return;
   usz = hdr[0];
   bss = hdr[1];
   if (usz < FF_XR_MIN)
      return;
   if (!xr_ready())
      return;
   if (xr_find(xr_lba, xr_len))
      return;
   for (i = 0; i < FF_XR_SLOTS; i++)
      if (!xr_slot(i)[FF_XR_USED])
      {
         free_slot = i;
         break;
      }
   if (free_slot >= FF_XR_SLOTS)
      return;
   /* both stretches or neither: the bytes of the file and the unpacked
    * bytes are of no use apart */
   {
      u32 next = (FF_XR_NEXT + 3u) & ~3u;
      u32 need = ((xr_len + 3u) & ~3u) + ((usz + 3u) & ~3u);
      if (next < FF_XR_DATA || next > FF_XR_END || need > FF_XR_END - next)
         return;
   }
   poff = xr_take(xr_len);
   uoff = xr_take(usz);
   if (!poff || !uoff)
      return;
   xr_copy(FF_XR_AT(poff), FF_XR_AT(blob), xr_len);
   xr_copy(FF_XR_AT(uoff), FF_XR_AT(dest), usz);
   {
      volatile u32 *s = xr_slot(free_slot);
      s[FF_XR_LBA]  = xr_lba;
      s[FF_XR_LEN]  = xr_len;
      s[FF_XR_POFF] = poff;
      s[FF_XR_DEST] = dest;
      s[FF_XR_USZ]  = usz;
      s[FF_XR_BSS]  = bss;
      s[FF_XR_UOFF] = uoff;
      s[FF_XR_USED] = 1;
   }
   xr_lba = 0;
}

/* After a read with something to call was posted as ever: its bytes
 * from the disc image, and the loader on to its own end, which makes
 * the call at the game's next wait. Left to the drive where the core
 * will not bring them. */
void ff_xram_done(u32 lba, u32 len, u32 dest)
{
   if (FF_LD_STATE != FF_LD_READ)
      return;
   if (xr_image(lba, len, dest))
      FF_LD_STATE = FF_LD_DONE;
}

/* A read that unpacks as it comes, just posted and its unpacker set
 * going: each nine sectors of it from the disc image into the ring, as
 * the loader puts each nine the drive brings, for the stub to hand to
 * the game's own unpacker (ff_xram_stubs.S, which makes that call so
 * that where it comes back to stays where it is). 1 where a nine is in
 * the ring; 0 where there is nothing to do: not such a read, or the core
 * will not bring the nine, and the drive goes on from it (first: the
 * read has had none from here yet, and the drive's position is the one
 * the game set) */
u32 ff_xram_chunk(u32 first)
{
   u32 rem, lba, n;

   if (FF_LD_STATE != FF_LD_STREAM)
      return 0;
   rem = FF_LD_SECTORS;
   lba = FF_LD_LBA;
   n   = rem < FF_LD_CHUNK ? rem : FF_LD_CHUNK;
   if (!xr_image(lba, n * 2048u, FF_LD_RING))
   {
      if (!first)
         FF_LD_TOPOS(lba);
      FF_LD_SEEN_LBA = 0;
      return 0;
   }
   FF_LD_IN      = FF_LD_RING;
   FF_LD_SECTORS = rem - FF_LD_CHUNK;
   FF_LD_LBA     = lba + FF_LD_CHUNK;
   return 1u;
}

/* What the unpacker said of a nine: wanting no more, the loader goes on
 * to its own end; 1 where it wants more */
u32 ff_xram_stepped(u32 more)
{
   if (more)
      return 1u;
   FF_LD_STATE = FF_LD_DONE;
   FF_LD_SEEN_LBA = 0;
   return 0;
}

/* A read that unpacks as it comes, unpacked by the core from the disc
 * image at once into where the game's unpacker writes, and the loader
 * left as its own nines would leave it: the last of them in the ring and
 * the unpacker's input there, the count and the place gone on by nine a
 * nine, and on to its own end. 1 where it was; 0 and nothing changed
 * where the core would not, and the nines are handed over as ever */
static u32 xr_native_stream(void)
{
   u32 rem = FF_LD_SECTORS, lba = FF_LD_LBA, dest = FF_LD_OUT, used, n,
       last, k;
   if (!rem || rem > 0x400u || dest < FF_XR_RAM_BASE
         || dest >= FF_XR_RAM_END)
      return 0;
   if (!xr_native(FF_XR_LZSS32 | FF_XR_IMAGE, lba, rem * 2048u, dest,
            FF_XR_RAM_END - dest, &used) || !used)
      return 0;
   n    = (used + FF_LD_CHUNK * 2048u - 1u) / (FF_LD_CHUNK * 2048u);
   last = (n - 1u) * FF_LD_CHUNK;
   k    = rem - last < FF_LD_CHUNK ? rem - last : FF_LD_CHUNK;
   /* (it was read whole a moment ago: it reads now) */
   if (!xr_image(lba + last, k * 2048u, FF_LD_RING))
      return 0;
   FF_LD_IN       = FF_LD_RING;
   FF_LD_SECTORS  = rem - n * FF_LD_CHUNK;
   FF_LD_LBA      = lba + n * FF_LD_CHUNK;
   FF_LD_STATE    = FF_LD_DONE;
   FF_LD_SEEN_LBA = 0;
   return 1u;
}

/* The loader's step of a read that unpacks as it comes, before its first
 * sectors: 1 where they may come from the core now, nine at a time, 0
 * where the step is to be left for the game's next wait, or where the
 * core unpacked the whole file (xr_native_stream) and the loader is on
 * to its end. The game goes on using a buffer the read unpacks into for
 * as long as the drive takes to bring the first sectors: the battle
 * queues the effects' textures (LoadImage, which reads them from RAM
 * when the GPU gets to it) from the buffer its next file unpacks into,
 * after posting that file's read, and the queue can run several frames
 * later; the drive's first sectors come about ten frames after. So the
 * read is held FF_LD_SEEK_FIELDS fields from the step that first sees
 * it, and then for as long as the game's GPU has work queued */
u32 ff_xram_seek(void)
{
   u32 v = FF_LD_VCOUNT;
   if (FF_LD_STATE != FF_LD_STREAM)
      return 1u;
   if (FF_LD_SEEN_LBA != FF_LD_LBA)
   {
      FF_LD_SEEN_LBA = FF_LD_LBA;
      FF_LD_SEEN_AT  = v;
      return 0;
   }
   if (v - FF_LD_SEEN_AT < FF_LD_SEEK_FIELDS)
      return 0;
   /* nor while what the game queued for the GPU may still read a buffer
    * this read writes over (the battle queues the effects' textures from
    * the buffer the next file unpacks into, and the queue runs as the GPU
    * gets to it: as late as the frame the drive's seek leaves it) */
   if (FF_LD_GPU_BUSY())
      return 0;
   /* unpacked by the core, the step has nothing left to do */
   if (xr_native_stream())
      return 0;
   return 1u;
}

static u32 xr_bcd(u32 v)
{
   return ((v >> 4) & 15u) * 10u + (v & 15u);
}

/* libcd's read of a sector of the disc's directory, its position at loc
 * (minute, second and sector in binary coded decimal, from two seconds
 * in): 1 where the core brought the sectors, and the wait after it is
 * answered once (ff_xram_dirsync); 0 where libcd's own read must run */
u32 ff_xram_dirread(u32 sectors, u32 dest, const u8 *loc)
{
   u32 m, sec, f, pos;

   if (!sectors || !FF_XR_PORT_READ())
      return 0;
   m   = xr_bcd(loc[0]);
   sec = xr_bcd(loc[1]);
   f   = xr_bcd(loc[2]);
   if (sec >= 60u || f >= 75u)
      return 0;
   pos = (m * 60u + sec) * 75u + f;
   if (pos < 150u)
      return 0;
   if (!xr_image(pos - 150u, sectors * 2048u, dest))
      return 0;
   FF_XR_DIRSYNC = 1;
   return 1u;
}

/* The wait after such a read: 1, once, where the core did it. libcd
 * knows nothing of a read the core did: asked, it would find the read
 * before it past its time and start that one again through the drive */
u32 ff_xram_dirsync(void)
{
   if (!FF_XR_DIRSYNC)
      return 0;
   FF_XR_DIRSYNC = 0;
   return 1u;
}

/* In place of the vertical blank's call of a step of the swirl, before
 * it: where the battle has said it waits for the swirl to end (all its
 * files in, ff_xram_stubs.S), the core reads the image and the swirl's
 * picture is black, its steps left are left out, and the one about to
 * be taken is its last. Nothing once the swirl is over. */
void ff_xram_swirl(void)
{
   if (FF_SW_MODE != FF_SW_SWIRL)
   {
      FF_SW_WAITING = 0;
      return;
   }
   if (FF_SW_WAITING && FF_XR_PORT_READ()
         && FF_SW_STEP >= FF_SW_BLACK && FF_SW_STEP < FF_SW_LAST)
      FF_SW_STEP = FF_SW_LAST;
}
