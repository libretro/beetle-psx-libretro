/* The sectors LibCrypt marks, as the drive gets to see them.
 *
 *    libcrypt_test
 *
 * cdromif.c and libcrypt.c on discs made up here, which are a volume, the
 * line that names its program, and Q for every sector:
 *
 *    - a disc whose key is known has the sectors of the key marked, and no
 *      others, in whole sectors and in subchannel reads, with the read
 *      thread and without;
 *    - marks the image has of its own are kept, are there in both kinds of
 *      read, and none are added to them;
 *    - a disc that ends early, a serial that has two keys, a program that is
 *      not named after the serial, and a disc without a key;
 *    - a disc that is changed for another takes its marks with it;
 *    - volumes that are damaged are read within their bounds.
 *
 * C89.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>

#include "../../mednafen/cdrom/CDAccess.h"
#include "../../mednafen/cdrom/CDUtility.h"
#include "../../mednafen/cdrom/cdromif.h"
#include "../../mednafen/cdrom/libcrypt.h"

#define DISC_SECTORS 45000

typedef struct disc
{
   const char     *boot;
   const char     *created;
   uint32_t        sectors;
   /* what the image marks itself, ending with 0 */
   const uint32_t *own;
   /* the image's subchannel read leaves its own marks out */
   bool            pw_without_own;
} disc_t;

typedef struct fake
{
   CDAccess base;
   disc_t   disc;
} fake_t;

static disc_t   the_disc;
static fake_t  *the_fake;
static unsigned failures;
static unsigned checks;

static void null_log(enum retro_log_level level, const char *fmt, ...)
{
   (void)level;
   (void)fmt;
}

retro_log_printf_t log_cb = null_log;

static void check(bool ok, const char *what, uint32_t at)
{
   checks++;
   if (ok)
      return;
   failures++;
   printf("FAIL: %s (%u)\n", what, (unsigned)at);
}

/* ------------------------------------------------------------------
 * The disc.
 * ------------------------------------------------------------------ */

static void put_le32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static unsigned put_record(uint8_t *p, const char *name, unsigned name_len,
      uint32_t location, uint32_t length)
{
   const unsigned size = 33 + name_len + (~name_len & 1);

   p[0]  = (uint8_t)size;
   put_le32(p + 2, location);
   put_le32(p + 10, length);
   p[32] = (uint8_t)name_len;
   memcpy(p + 33, name, name_len);
   return size;
}

static void disc_user_data(const disc_t *disc, uint32_t lba, uint8_t *data)
{
   memset(data, 0, 2048);
   if (lba == 16)
   {
      data[0] = 1;
      memcpy(data + 1, "CD001", 5);
      put_record(data + 156, "", 1, 18, 2048);
      memcpy(data + 813, disc->created, 16);
   }
   else if (lba == 18)
   {
      unsigned pos = put_record(data, "\0", 1, 18, 2048);
      pos += put_record(data + pos, "\1", 1, 18, 2048);
      put_record(data + pos, "SYSTEM.CNF;1", 12, 20,
            (uint32_t)strlen(disc->boot));
   }
   else if (lba == 20)
      memcpy(data, disc->boot, strlen(disc->boot));
}

static void disc_subchannel(const uint32_t *own, uint8_t *buf, int32_t lba)
{
   uint8_t  q[12];
   unsigned i;

   memset(q, 0, sizeof(q));
   q[0] = 0x41;
   q[1] = 0x01;
   q[2] = 0x01;
   q[7] = U8_to_BCD((uint8_t)((lba + 150) / 4500));
   q[8] = U8_to_BCD((uint8_t)((lba + 150) / 75 % 60));
   q[9] = U8_to_BCD((uint8_t)((lba + 150) % 75));
   subq_generate_checksum(q);
   for (i = 0; own && own[i]; i++)
      if (own[i] == (uint32_t)lba + 150)
         q[10] ^= 0x80;
   for (i = 0; i < 96; i++)
      buf[i] = ((q[i >> 3] >> (7 - (i & 7))) & 1) ? 0x40 : 0;
}

static bool fake_read_pw(CDAccess *base, uint8_t *buf, int32_t lba)
{
   const disc_t *disc = &((fake_t*)base)->disc;
   disc_subchannel(disc->pw_without_own ? NULL : disc->own, buf, lba);
   return true;
}

static bool fake_read_sector(CDAccess *base, uint8_t *buf, int32_t lba)
{
   const disc_t *disc = &((fake_t*)base)->disc;

   memset(buf, 0, 2352);
   buf[15] = 2;
   disc_user_data(disc, (uint32_t)lba, buf + 24);
   disc_subchannel(disc->own, buf + 2352, lba);
   return true;
}

static bool fake_read_toc(CDAccess *base, TOC *toc)
{
   TOC_Clear(toc);
   toc->first_track         = 1;
   toc->last_track          = 1;
   toc->tracks[1].control   = SUBQ_CTRLF_DATA;
   toc->tracks[100].lba     = ((fake_t*)base)->disc.sectors;
   toc->tracks[100].control = SUBQ_CTRLF_DATA;
   return true;
}

static void fake_eject(CDAccess *base, bool eject)
{
   (void)base;
   (void)eject;
}

static void fake_destroy(CDAccess *base)
{
   free(base);
}

CDAccess *cdaccess_open_image(bool *success, const char *path,
      bool image_memcache)
{
   fake_t *fake = (fake_t*)calloc(1, sizeof(*fake));

   (void)path;
   (void)image_memcache;
   fake->base.Read_Raw_Sector = fake_read_sector;
   fake->base.Read_Raw_PW     = fake_read_pw;
   fake->base.Read_TOC        = fake_read_toc;
   fake->base.Eject           = fake_eject;
   fake->base.destroy         = fake_destroy;
   fake->disc                 = the_disc;
   the_fake                   = fake;
   *success                   = true;
   return &fake->base;
}

/* ------------------------------------------------------------------
 * The checks.
 * ------------------------------------------------------------------ */

static bool q_is_good(const uint8_t *pw)
{
   uint8_t  q[12];
   unsigned i;

   memset(q, 0, sizeof(q));
   for (i = 0; i < 96; i++)
      if (pw[i] & 0x40)
         q[i >> 3] |= 0x80 >> (i & 7);
   return subq_check_checksum(q);
}

/* expected: the marked sectors as positions from 00:00:00, ending with 0 */
static void check_marks(CDIF *cdif, const char *what, uint32_t sectors,
      const uint32_t *expected)
{
   uint8_t  raw[2352 + 96];
   uint8_t  pw[96];
   uint32_t lba;
   /* from just before the first sector there could be a mark on */
   for (lba = 14105 - 150 - 8; lba < sectors; lba++)
   {
      const bool marked = *expected == lba + 150;

      /* whole sectors where the marks are, and around them */
      if (marked || expected[0] == lba + 151 || lba % 64 == 0)
         check(CDIF_ReadRawSector(cdif, raw, lba, -1)
               && q_is_good(raw + 2352) == !marked, what, lba + 150);
      check(CDIF_ReadRawSectorPWOnly(cdif, pw, lba, false)
            && q_is_good(pw) == !marked, what, lba + 150);
      if (marked)
         expected++;
   }
   check(*expected == 0, what, *expected);
}

static void set_disc(const char *boot, const char *created, uint32_t sectors,
      const uint32_t *own, bool pw_without_own)
{
   the_disc.boot           = boot;
   the_disc.created        = created;
   the_disc.sectors        = sectors;
   the_disc.own            = own;
   the_disc.pw_without_own = pw_without_own;
}

static void check_disc(const char *what, const uint32_t *expected)
{
   int memcache;

   for (memcache = 0; memcache < 2; memcache++)
   {
      bool  ok   = false;
      CDIF *cdif = CDIF_Open(&ok, "disc", false, memcache != 0);

      check(ok && cdif, what, 0);
      if (!cdif)
         continue;
      check_marks(cdif, what, the_disc.sectors, expected);
      CDIF_Close(cdif);
   }
}

/* The same for subchannel reads alone. */
static void check_pw(const char *what, const uint32_t *expected)
{
   bool     ok   = false;
   CDIF    *cdif = CDIF_Open(&ok, "disc", false, true);
   uint8_t  pw[96];
   uint32_t lba;

   check(ok && cdif, what, 0);
   if (!cdif)
      return;
   for (lba = 14105 - 150; lba < the_disc.sectors; lba++)
   {
      const bool marked = *expected == lba + 150;

      check(CDIF_ReadRawSectorPWOnly(cdif, pw, lba, false)
            && q_is_good(pw) == !marked, what, lba + 150);
      if (marked)
         expected++;
   }
   CDIF_Close(cdif);
}

/* The volume with bytes of it changed, for libcrypt_identify() alone. */
static uint32_t rng = 1;

static uint32_t next_random(void)
{
   rng = rng * 1103515245u + 12345u;
   return rng >> 8;
}

static const uint8_t *damaged_lend(void *userdata, uint32_t sector)
{
   static uint8_t *data;
   unsigned        i;

   (void)userdata;
   /* What was lent is gone, so that holding on to it shows. */
   free(data);
   data = NULL;
   if (sector >= the_disc.sectors)
      return NULL;
   data = (uint8_t*)malloc(2048);
   disc_user_data(&the_disc, sector, data);
   if (sector != 16)
      for (i = next_random() % 6; i; i--)
         data[next_random() % 128] = (uint8_t)next_random();
   if (next_random() % 8 == 0)
      memset(data + 6, (int)(next_random() & 0xFF), 2048 - 6);
   return data;
}

int main(void)
{
   static const char no_date[] = "0000000000000000";
   static const char boot[]    = "BOOT = cdrom:\\SLES_012.26;1\r\nTCB = 4\r\n";
   static const uint32_t none[] = {0};
   static const uint32_t marks[] = {
      15056, 15061, 15130, 15135, 15242, 15247, 15312, 15317, 15378, 15383,
      16031, 16036, 16101, 16106, 16167, 16172,
      43012, 43017, 43177, 43182, 43289, 43294, 43354, 43359, 43408, 43413,
      44054, 44059, 44159, 44164, 44312, 44317, 0};
   static const uint32_t single_marks[] = {
      14105, 14899, 15056, 15130, 15242, 15378, 15919, 16101,
      42045, 42813, 43012, 43177, 43289, 43408, 43963, 44159, 0};
   static const uint32_t dated_marks[] = {
      14105, 14110, 14231, 14236, 14579, 14584, 14649, 14654, 14899, 14904,
      15130, 15135, 15628, 15633, 16167, 16172,
      42045, 42050, 42166, 42171, 42580, 42585, 42671, 42676, 42813, 42818,
      43177, 43182, 43634, 43639, 44312, 44317, 0};
   static const uint32_t undated_marks[] = {
      14485, 14490, 14579, 14584, 14899, 14904, 15056, 15061, 15242, 15247,
      15628, 15633, 15919, 15924, 16101, 16106, 0};
   static const uint32_t named_marks[] = {
      14231, 14236, 14899, 14904, 15056, 15061, 15130, 15135, 15628, 15633,
      16031, 16036, 16101, 16106, 16167, 16172, 0};
   static const uint32_t own_marks[] = {
      14105, 14110, 14231, 14236, 14485, 14490, 14579, 14584, 0};
   static const uint32_t all_places[] = {
      14105, 14110, 14231, 14236, 14485, 14490, 14579, 14584, 14649, 14654,
      14899, 14904, 15056, 15061, 15130, 15135, 15242, 15247, 15312, 15317,
      15378, 15383, 15628, 15633, 15919, 15924, 16031, 16036, 16101, 16106,
      16167, 16172,
      42045, 42050, 42166, 42171, 42432, 42437, 42580, 42585, 42671, 42676,
      42813, 42818, 43012, 43017, 43177, 43182, 43289, 43294, 43354, 43359,
      43408, 43413, 43634, 43639, 43963, 43968, 44054, 44059, 44159, 44164,
      44312, 44317, 0};
   uint32_t short_marks[17];
   unsigned i;

   CDUtility_Init();

   set_disc(boot, no_date, DISC_SECTORS, NULL, false);
   check_disc("known key", marks);
   set_disc("BOOT=cdrom:sles_012.26", no_date, DISC_SECTORS, NULL, false);
   check_disc("known key, other spelling", marks);
   set_disc("BOOT = cdrom:\\DIR\\SCES_003.11;1\r\n", no_date, DISC_SECTORS,
         NULL, false);
   check_disc("one mark of each pair", single_marks);

   set_disc(boot, no_date, DISC_SECTORS, own_marks, false);
   check_disc("marks of the image", own_marks);
   set_disc(boot, no_date, DISC_SECTORS, own_marks, true);
   check_disc("marks of the image, not in its subchannel reads", own_marks);

   /* a subchannel with nothing in it is wrong everywhere: no marks */
   set_disc(boot, no_date, DISC_SECTORS, all_places, true);
   check_pw("blank subchannel", marks);

   memcpy(short_marks, marks, 16 * sizeof(marks[0]));
   short_marks[16] = 0;
   set_disc(boot, no_date, 40000, NULL, false);
   check_disc("no ninth minute", short_marks);
   set_disc(boot, no_date, 14000, NULL, false);
   check_disc("no third minute", none);

   set_disc("BOOT = cdrom:\\SCES_028.35;1\r\n", "0000102410135900",
         DISC_SECTORS, NULL, false);
   check_disc("serial with two keys, dated", dated_marks);
   set_disc("BOOT = cdrom:\\SCES_028.35;1\r\n", no_date, 40000, NULL, false);
   check_disc("serial with two keys, not dated", undated_marks);
   set_disc("BOOT = cdrom:\\FOOTBALL;1\r\n", "1999100709000000", 40000, NULL,
         false);
   check_disc("program without a serial", named_marks);
   set_disc("BOOT = cdrom:\\FOOTBALL;1\r\n", no_date, 40000, NULL, false);
   check_disc("program without a serial, not dated", none);
   set_disc("BOOT = cdrom:\\SLES_000.00;1\r\n", no_date, DISC_SECTORS, NULL,
         false);
   check_disc("no key", none);
   set_disc("BOOT = cdrom:\\SLES_029.92;1\r\n", no_date, DISC_SECTORS, NULL,
         false);
   check_disc("no key, a digit off one that has", none);
   set_disc("TCB = 4\r\n", no_date, DISC_SECTORS, NULL, false);
   check_disc("no program", none);

   /* one image with several discs: the tray opens and closes on another */
   for (i = 0; i < 2; i++)
   {
      bool  ok = false;
      CDIF *cdif;

      set_disc(boot, no_date, DISC_SECTORS, NULL, false);
      cdif = CDIF_Open(&ok, "disc", false, i != 0);
      check(ok && cdif, "disc change", 0);
      if (!cdif)
         continue;
      CDIF_Eject(cdif, true);
      set_disc("BOOT = cdrom:\\SCES_003.11;1\r\n", no_date, DISC_SECTORS,
            NULL, false);
      the_fake->disc = the_disc;
      CDIF_Eject(cdif, false);
      check_marks(cdif, "disc change", DISC_SECTORS, single_marks);
      CDIF_Close(cdif);
   }

   set_disc(boot, no_date, DISC_SECTORS, NULL, false);
   for (i = 0; i < 200000; i++)
   {
      libcrypt_disc_t disc;
      uint32_t        sectors[LIBCRYPT_MAX_SECTORS];

      if (libcrypt_identify(damaged_lend, NULL, &disc)
            && libcrypt_sectors(&disc, 0xFFFFFFFFu, sectors)
            > LIBCRYPT_MAX_SECTORS)
         check(false, "damaged volume", i);
   }
   damaged_lend(NULL, the_disc.sectors);

   printf("libcrypt: %u of %u checks failed\n", failures, checks);
   return failures ? 1 : 0;
}
