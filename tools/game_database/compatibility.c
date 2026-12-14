#include <stdio.h>
#include <string.h>

#include "../../input.h"
#include "../../input_compatibility.h"
#include "../../libretro_game_database.h"

#define PSX_GAME(redump_id, serial, source_serial, category, version, title)
#define PSX_GAME_COMPAT(redump_id, serial, source_serial, category, version, \
      title, settings) \
   { serial, title, settings },
static const struct beetle_game_database_entry
source_compatibility_entries[] = {
#include "../../database/psx_games.inc"
};
#undef PSX_GAME_COMPAT
#undef PSX_GAME

static int failures;

#define SPYRO_DEPTH_SETTINGS \
   (PSX_COMPAT_PGXP_NORMALIZE_DEPTH | PSX_COMPAT_PGXP_NORMALIZE_STORED_DEPTH)

static void check_database_structure(void)
{
   const uint32_t known_settings =
      PSX_COMPAT_PGXP_MEM_CPU |
      PSX_COMPAT_PGXP_PCT_ON |
      PSX_COMPAT_PGXP_PCT_OFF |
      PSX_COMPAT_PGXP_CULLING_ON |
      PSX_COMPAT_PGXP_CULLING_OFF |
      PSX_COMPAT_FBWRITE_FIFO_DELAY |
      PSX_COMPAT_PGXP_CACHE_ON |
      PSX_COMPAT_PGXP_CACHE_OFF |
      SPYRO_DEPTH_SETTINGS |
      PSX_COMPAT_CD_SPEED_MASK |
      BEETLE_DB_PORT1_SUPPORT_MASK;
   const size_t expected_count = sizeof(source_compatibility_entries) /
      sizeof(source_compatibility_entries[0]);
   size_t i;

   if (beetle_game_database_count() != expected_count)
   {
      fprintf(stderr,
            "FAIL runtime database has %u entries; source defines %u\n",
            (unsigned)beetle_game_database_count(),
            (unsigned)expected_count);
      failures++;
   }

   for (i = 0; i < expected_count; i++)
   {
      const struct beetle_game_database_entry *expected =
         &source_compatibility_entries[i];
      const struct beetle_game_database_entry *actual;
      char normalized[BEETLE_DISC_SERIAL_SIZE];
      size_t j;

      memset(normalized, 0, sizeof(normalized));
      if (!expected->settings || (expected->settings & ~known_settings) ||
          ((expected->settings & PSX_COMPAT_PGXP_PCT_ON) &&
           (expected->settings & PSX_COMPAT_PGXP_PCT_OFF)) ||
          ((expected->settings & PSX_COMPAT_PGXP_CULLING_ON) &&
           (expected->settings & PSX_COMPAT_PGXP_CULLING_OFF)) ||
          ((expected->settings & SPYRO_DEPTH_SETTINGS) == SPYRO_DEPTH_SETTINGS) ||
          ((expected->settings & SPYRO_DEPTH_SETTINGS) &&
           (expected->settings & PSX_COMPAT_PGXP_PCT_OFF)) ||
          ((expected->settings & PSX_COMPAT_PGXP_CACHE_ON) &&
           (expected->settings & PSX_COMPAT_PGXP_CACHE_OFF)))
      {
         fprintf(stderr, "FAIL %-12s invalid settings=%08x\n",
               expected->serial, expected->settings);
         failures++;
      }
      if (!expected->title || !expected->title[0])
      {
         fprintf(stderr, "FAIL %-12s has no title\n", expected->serial);
         failures++;
      }
      if (!beetle_game_database_normalize_serial(expected->serial,
            normalized) || strcmp(normalized, expected->serial))
      {
         fprintf(stderr, "FAIL %-12s is not a canonical serial\n",
               expected->serial);
         failures++;
      }

      actual = beetle_game_database_lookup(expected->serial);
      if (!actual || actual->settings != expected->settings ||
          strcmp(beetle_game_database_title(actual), expected->title))
      {
         fprintf(stderr, "FAIL %-12s runtime entry differs from source\n",
               expected->serial);
         failures++;
      }

      for (j = i + 1; j < expected_count; j++)
         if (!strcmp(expected->serial,
               source_compatibility_entries[j].serial))
         {
            fprintf(stderr, "FAIL %-12s duplicate runtime serial\n",
                  expected->serial);
            failures++;
         }
   }
}

static void check_controller_resolution(const char *name,
      unsigned requested, uint32_t supported, unsigned expected)
{
   unsigned resolved = input_resolve_compatible_controller(
         requested, supported);

   if (resolved != expected)
   {
      fprintf(stderr, "FAIL %-28s resolved=%u expected=%u\n",
            name, resolved, expected);
      failures++;
   }
}

static void check_normalization(const char *source, const char *expected)
{
   char serial[BEETLE_DISC_SERIAL_SIZE];

   memset(serial, 0, sizeof(serial));
   if (!beetle_game_database_normalize_serial(source, serial) ||
       strcmp(serial, expected))
   {
      fprintf(stderr, "FAIL %-12s normalized=%s expected=%s\n",
            source, serial, expected);
      failures++;
   }
}

static void check_invalid_normalization(const char *source)
{
   char serial[BEETLE_DISC_SERIAL_SIZE];

   memset(serial, 0, sizeof(serial));
   if (beetle_game_database_normalize_serial(source, serial))
   {
      fprintf(stderr, "FAIL %-12s unexpectedly normalized=%s\n",
            source, serial);
      failures++;
   }
}

/* A SYSTEM.CNF BOOT value's serial: what follows "cdrom:", with or
 * without the backslash; NULL for a value that is not on the disc */
static void check_boot_serial(const char *boot, const char *expected)
{
   char serial[BEETLE_DISC_SERIAL_SIZE];
   const char *file = beetle_game_database_boot_file(boot);

   memset(serial, 0, sizeof(serial));
   if (!expected)
   {
      if (file)
      {
         fprintf(stderr, "FAIL %-24s is not a boot file on the disc\n", boot);
         failures++;
      }
      return;
   }
   if (!file || !beetle_game_database_normalize_serial(file, serial) ||
       strcmp(serial, expected))
   {
      fprintf(stderr, "FAIL %-24s boot serial=%s expected=%s\n",
            boot, serial, expected);
      failures++;
   }
}

/* A primary volume descriptor with these identifier and publisher */
static void check_volume_serial(const char *volume, const char *publisher,
      const char *expected)
{
   uint8_t pvd[2048];
   char serial[BEETLE_DISC_SERIAL_SIZE];
   int found;

   memset(pvd, ' ', sizeof(pvd));
   pvd[0] = 1;
   memcpy(pvd + 1, "CD001", 5);
   memcpy(pvd + 40, volume, strlen(volume));
   memcpy(pvd + 318, publisher, strlen(publisher));
   memset(serial, 0, sizeof(serial));
   found = beetle_game_database_volume_serial(pvd, serial);
   if (expected ? (!found || strcmp(serial, expected)) : found)
   {
      fprintf(stderr, "FAIL volume %s / %s serial=%s expected=%s\n",
            volume, publisher, found ? serial : "none",
            expected ? expected : "none");
      failures++;
   }
}

static void check_ctr_culling(void)
{
   static const char *const serials[] = {
      "PCPX-96183", "SCPS-10118", "SCPS-45470", "SCPS-91230",
      "SCPS-91328", "SCES-02105", "SCUS-94426", "SCUS-94459"
   };
   size_t i;

   for (i = 0; i < sizeof(serials) / sizeof(serials[0]); i++)
   {
      const struct beetle_game_database_entry *entry =
         beetle_game_database_lookup(serials[i]);

      if (!entry || entry->settings != PSX_COMPAT_PGXP_CULLING_ON)
      {
         fprintf(stderr, "FAIL %s CTR culling compatibility flags\n",
               serials[i]);
         failures++;
      }
   }
}

static void check_tr2_culling(void)
{
   static const struct {
      const char *boot;
      const char *serial;
   } discs[] = {
      { "cdrom:SLUS_004.37;1", "SLUS-00437" },
      { "cdrom:\\SLUS_004.37A;1", "SLUS-00437" },
      { "cdrom:\\SLES_007.18;1", "SLES-00718" },
      { "cdrom:\\SLES_007.19;1", "SLES-00719" },
      { "cdrom:\\SLES_007.20;1", "SLES-00720" },
      { "cdrom:\\SLES_001.07;1", "SLES-00107" },
      { "cdrom:\\SLPS_012.00;1", "SLPS-01200" }
   };
   static const char *const controls[] = {
      "SCUS-94194", "SCES-00107", "SLED-01036", "SLPM-80168"
   };
   const uint32_t expected_settings =
      BEETLE_DB_PORT1_SUPPORT(BEETLE_DB_CTRL_DIGITAL) |
      PSX_COMPAT_PGXP_CULLING_ON;
   size_t i;

   for (i = 0; i < sizeof(discs) / sizeof(discs[0]); i++)
   {
      const struct beetle_game_database_entry *entry = NULL;
      const char *boot_file = beetle_game_database_boot_file(discs[i].boot);
      char serial[BEETLE_DISC_SERIAL_SIZE];

      if (boot_file && beetle_game_database_normalize_serial(boot_file, serial) &&
          !strcmp(serial, discs[i].serial))
         entry = beetle_game_database_lookup(serial);
      if (!entry || entry->settings != expected_settings)
      {
         fprintf(stderr, "FAIL %s Tomb Raider II boot serial or compatibility flags\n",
               discs[i].serial);
         failures++;
      }
   }

   for (i = 0; i < sizeof(controls) / sizeof(controls[0]); i++)
   {
      const struct beetle_game_database_entry *entry =
         beetle_game_database_lookup(controls[i]);

      if (entry && (entry->settings & PSX_COMPAT_PGXP_CULLING_ON))
      {
         fprintf(stderr, "FAIL %s unexpectedly enables PGXP culling\n", controls[i]);
         failures++;
      }
   }
}

static void check_spyro_culling(void)
{
   static const struct
   {
      const char *serial;
      uint32_t expected;
   } cases[] = {
      { "SCUS-94228", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCES-01438", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCPS-10085", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCPS-10083", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCPS-45395", PSX_COMPAT_PGXP_CULLING_OFF },
      { "PAPX-90077", PSX_COMPAT_PGXP_CULLING_OFF },
      { "PAPX-90078", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCUS-94290", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCUS-94439", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCED-01637", PSX_COMPAT_PGXP_CULLING_OFF },
      { "SCUS-94425", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCES-02104", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCPS-10128", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCUS-94460", PSX_COMPAT_PGXP_CULLING_ON },
      { "PCPX-96191", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCUS-94467", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCES-02835", PSX_COMPAT_PGXP_CULLING_ON },
      { "SCUS-94615", PSX_COMPAT_PGXP_CULLING_ON },
   };
   const uint32_t culling_flags = PSX_COMPAT_PGXP_CULLING_ON |
      PSX_COMPAT_PGXP_CULLING_OFF;
   size_t i;

   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      const struct beetle_game_database_entry *game =
         beetle_game_database_lookup(cases[i].serial);
      if (!game || (game->settings & culling_flags) != cases[i].expected)
      {
         fprintf(stderr, "FAIL %s Spyro culling compatibility flags\n",
               cases[i].serial);
         failures++;
      }
   }
}

int main(void)
{
   const uint32_t vertex_cache_settings =
      PSX_COMPAT_PGXP_CACHE_ON |
      PSX_COMPAT_PGXP_CACHE_OFF;
   const struct {
      const char *serial;
      uint32_t normalization;
   } normalized_spyro[] = {
      { "SCUS-94228", PSX_COMPAT_PGXP_NORMALIZE_DEPTH },
      { "SCUS-94425", PSX_COMPAT_PGXP_NORMALIZE_STORED_DEPTH },
      { "SCUS-94467", PSX_COMPAT_PGXP_NORMALIZE_STORED_DEPTH }
   };
   const char *restricted_spyro[] = {
      "SCES-01438", "SCES-02104", "SCES-02835"
   };
   size_t i;

   if (SPYRO_DEPTH_SETTINGS &
        (vertex_cache_settings | PSX_COMPAT_CD_SPEED_MASK |
         BEETLE_DB_PORT1_SUPPORT_MASK))
   {
      fprintf(stderr, "FAIL Spyro depth-normalization compatibility\n");
      failures++;
   }

   for (i = 0; i < sizeof(normalized_spyro) / sizeof(normalized_spyro[0]); i++)
   {
      const struct beetle_game_database_entry *game =
         beetle_game_database_lookup(normalized_spyro[i].serial);
      if (!game || (game->settings & SPYRO_DEPTH_SETTINGS) != normalized_spyro[i].normalization ||
          !(game->settings & PSX_COMPAT_PGXP_MEM_CPU) ||
          (game->settings & PSX_COMPAT_PGXP_PCT_OFF))
      {
         fprintf(stderr, "FAIL Spyro normalization: %s\n", normalized_spyro[i].serial);
         failures++;
      }
   }

   for (i = 0; i < sizeof(restricted_spyro) / sizeof(restricted_spyro[0]); i++)
   {
      const struct beetle_game_database_entry *game =
         beetle_game_database_lookup(restricted_spyro[i]);
      if (!game || !(game->settings & PSX_COMPAT_PGXP_PCT_OFF) ||
          (game->settings & SPYRO_DEPTH_SETTINGS))
      {
         fprintf(stderr, "FAIL retained Spyro restriction: %s\n", restricted_spyro[i]);
         failures++;
      }
   }

   check_boot_serial("cdrom:\\SLUS_012.34;1", "SLUS-01234");
   check_boot_serial("cdrom:SLUS_012.34;1", "SLUS-01234");
   check_boot_serial("cdrom:SCUS-943.00;1", "SCUS-94300");
   check_boot_serial("CDROM:\\\\SCES_000.01;1", "SCES-00001");
   check_boot_serial("cdrom0:\\SLUS_012.34;1", NULL);
   check_boot_serial("bu00:SLUS_012.34", NULL);
   check_boot_serial("", NULL);
   /* Ridge Racer (Japan) has no SYSTEM.CNF */
   check_volume_serial("RIDGERACER", "NAMCO LIMITED", "SLPS-00001");
   check_volume_serial("RIDGERACER2", "NAMCO LIMITED", NULL);
   check_volume_serial("RIDGERACER", "SOMEONE ELSE", NULL);

   if ((PSX_COMPAT_PGXP_CACHE_ON &
        PSX_COMPAT_PGXP_CACHE_OFF) ||
       (vertex_cache_settings & (PSX_COMPAT_CD_SPEED_MASK |
        BEETLE_DB_PORT1_SUPPORT_MASK)))
   {
      fprintf(stderr, "FAIL PGXP vertex-cache compatibility flags overlap\n");
      failures++;
   }

   if (BEETLE_DB_GET_PORT1_SUPPORT(BEETLE_DB_PORT1_SUPPORT(
         BEETLE_DB_CTRL_DIGITAL | BEETLE_DB_CTRL_DUALSHOCK)) !=
       (BEETLE_DB_CTRL_DIGITAL | BEETLE_DB_CTRL_DUALSHOCK))
   {
      fprintf(stderr, "FAIL controller support set did not round-trip\n");
      failures++;
   }

   check_controller_resolution("supported request",
         RETRO_DEVICE_PS_DUALSHOCK,
         BEETLE_DB_CTRL_DIGITAL | BEETLE_DB_CTRL_DUALSHOCK,
         RETRO_DEVICE_PS_DUALSHOCK);
   check_controller_resolution("first supported fallback",
         RETRO_DEVICE_PS_ANALOG,
         BEETLE_DB_CTRL_DIGITAL | BEETLE_DB_CTRL_DUALSHOCK,
         RETRO_DEVICE_JOYPAD);
   check_controller_resolution("compatibility cleared",
         RETRO_DEVICE_PS_ANALOG, BEETLE_DB_CTRL_NONE,
         RETRO_DEVICE_PS_ANALOG);
   check_controller_resolution("digital controller alias",
         RETRO_DEVICE_PS_CONTROLLER, BEETLE_DB_CTRL_DIGITAL,
         RETRO_DEVICE_PS_CONTROLLER);
   check_controller_resolution("disconnected port",
         RETRO_DEVICE_NONE, BEETLE_DB_CTRL_DUALSHOCK,
         RETRO_DEVICE_NONE);

   check_normalization("ABCD_123.45;1", "ABCD-12345");
   check_normalization("abcd-12345", "ABCD-12345");
   check_normalization("TEST_A12.34;1", "TEST-A1234");
   check_invalid_normalization("TEST");
   check_invalid_normalization("TEST_12X.34");
   check_invalid_normalization("TEST_1A2.34");

   check_database_structure();
   check_tr2_culling();
   check_ctr_culling();
   check_spyro_culling();

   if (beetle_game_database_lookup(NULL) ||
       beetle_game_database_lookup(""))
   {
      fprintf(stderr, "FAIL empty serial unexpectedly found\n");
      failures++;
   }

   if (failures)
   {
      printf("FAIL count %d\n", failures);
      return 1;
   }

   printf("database serials %u\n", (unsigned)beetle_game_database_count());
   printf("FAIL count 0\nPASS\n");
   return 0;
}
