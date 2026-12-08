/* Wipeout (SCUS-94301): a cache of the disc's sectors in the 6 MiB of
 * main RAM past the console's 2 MiB, which the game never uses, on a
 * console with 8 MiB.
 *
 * The game reads the disc in one way only (its iso9660.c): a sector's
 * position, a seek and the wait for it, a read of so many sectors and the
 * wait for that. Each file it opens has its directory read again, and
 * every race loads the same shared files as the one before. Here the
 * position's call is where it is decided: when every sector the read
 * wants is in the cache they are copied to where the read would have put
 * them, and the game goes on after its wait for the read, as if the
 * drive had done it at once. Otherwise the drive reads as ever and, at
 * the wait for the read that sees it finished, the sectors read go into
 * the cache. Nothing is kept between two calls, so the game's own words
 * put back at any time leave it as it always was.
 *
 * The cache: an index from a sector (below 0x8000) to its slot, and the
 * slots, filled in turn, the oldest given up first.
 *
 * Built for the R3000; see build.sh. */

#ifndef XRAM_HOST
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
#endif

/* tools/patch_manager/wo_xram_test.c puts these in memory of its own */
#ifndef XRAM_HEAD
#define XRAM_HEAD     ((volatile u32 *)0x80200000)
#define XRAM_INDEX    ((u16 *)0x80201000)
#define XRAM_SLOT_LBA ((u16 *)0x80211000)
#define XRAM_DATA     0x80213000u
#define XRAM_SLOTS    ((0x80800000u - XRAM_DATA) / 2048u)
#endif
#ifndef XRAM_PTR
#define XRAM_PTR u32
#endif
#define XRAM_LBAS     0x8000u
#define XRAM_SECTOR   2048u

/* the next slot to fill, kept with the cache: it outlives the patch going
 * out and in, as the cache does */
#define XRAM_NEXT     (XRAM_HEAD[0])

static void xram_copy(u8 *dst, const u8 *src)
{
   u32 i;
   if (!(((XRAM_PTR)dst | (XRAM_PTR)src) & 3u))
   {
      u32 *d = (u32 *)dst;
      const u32 *s = (const u32 *)src;
      for (i = 0; i < XRAM_SECTOR / 4u; i += 4)
      {
         u32 a = s[i], b = s[i + 1], c = s[i + 2], e = s[i + 3];
         d[i] = a; d[i + 1] = b; d[i + 2] = c; d[i + 3] = e;
      }
   }
   else
      for (i = 0; i < XRAM_SECTOR; i++)
         dst[i] = src[i];
}

static u8 *xram_slot(u32 slot)
{
   return (u8 *)XRAM_DATA + slot * XRAM_SECTOR;
}

/* Every sector of the read in the cache: copied to buf, 1. Else 0 */
u32 wo_xram_get(u32 lba, u32 count, u8 *buf)
{
   u32 i;
   if (!count || count > XRAM_SLOTS || lba >= XRAM_LBAS
         || count > XRAM_LBAS - lba)
      return 0;
   for (i = 0; i < count; i++)
      if (!XRAM_INDEX[lba + i])
         return 0;
   for (i = 0; i < count; i++)
      xram_copy(buf + i * XRAM_SECTOR,
            xram_slot(XRAM_INDEX[lba + i] - 1u));
   return 1;
}

/* The sectors of a read the drive finished, into the cache */
void wo_xram_put(u32 lba, u32 count, const u8 *buf)
{
   u32 i;
   if (!count || count > XRAM_SLOTS || lba >= XRAM_LBAS
         || count > XRAM_LBAS - lba)
      return;
   for (i = 0; i < count; i++)
   {
      u32 sector = lba + i;
      u32 slot   = XRAM_INDEX[sector];
      if (slot)
         slot--;
      else
      {
         u32 old;
         slot = XRAM_NEXT;
         if (slot >= XRAM_SLOTS)
            slot = 0;
         XRAM_NEXT = slot + 1u < XRAM_SLOTS ? slot + 1u : 0;
         /* the oldest gives way: a slot holds no sector 0 */
         old = XRAM_SLOT_LBA[slot];
         if (old && XRAM_INDEX[old] == slot + 1u)
            XRAM_INDEX[old] = 0;
         XRAM_SLOT_LBA[slot] = (u16)sector;
         XRAM_INDEX[sector]  = (u16)(slot + 1u);
      }
      xram_copy(xram_slot(slot), buf + i * XRAM_SECTOR);
   }
}
