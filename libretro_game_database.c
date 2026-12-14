#include "libretro_game_database.h"

#include <string.h>

#define PSX_GAME(redump_id, serial, source_serial, category, version, title)
#define PSX_GAME_COMPAT(redump_id, serial, source_serial, category, version, \
      title, settings) \
   { serial, title, settings },

static const struct beetle_game_database_entry game_database_entries[] = {
#include "database/psx_games.inc"
};

#undef PSX_GAME_COMPAT
#undef PSX_GAME

static int is_ascii_letter(char value)
{
   return (value >= 'A' && value <= 'Z') ||
      (value >= 'a' && value <= 'z');
}

static int is_ascii_digit(char value)
{
   return value >= '0' && value <= '9';
}

static char ascii_toupper(char value)
{
   return value >= 'a' && value <= 'z' ? value - ('a' - 'A') : value;
}

const char *beetle_game_database_boot_file(const char *boot)
{
   static const char device[] = "CDROM:";
   unsigned i;

   if (!boot)
      return NULL;
   for (i = 0; i < sizeof(device) - 1; i++)
      if (ascii_toupper(boot[i]) != device[i])
         return NULL;
   boot += sizeof(device) - 1;
   while (*boot == '\\')
      boot++;
   return boot;
}

int beetle_game_database_normalize_serial(const char *source,
      char serial[BEETLE_DISC_SERIAL_SIZE])
{
   unsigned i;
   unsigned suffix_offset;
   size_t source_length;

   if (!source || !serial)
      return 0;

   source_length = strlen(source);
   if (source_length < 10)
      return 0;

   for (i = 0; i < 4; i++)
      if (!is_ascii_letter(source[i]))
         return 0;

   if (source[4] != '_' && source[4] != '-')
      return 0;
   if ((!is_ascii_digit(source[5]) && !is_ascii_letter(source[5])) ||
       !is_ascii_digit(source[6]) ||
       !is_ascii_digit(source[7]))
      return 0;

   suffix_offset = source[8] == '.' ? 9 : 8;
   if (source_length < suffix_offset + 2)
      return 0;
   if (!is_ascii_digit(source[suffix_offset]) ||
       (!is_ascii_digit(source[suffix_offset + 1]) &&
        !is_ascii_letter(source[suffix_offset + 1])))
      return 0;

   for (i = 0; i < 4; i++)
      serial[i] = ascii_toupper(source[i]);
   serial[4] = '-';
   serial[5] = ascii_toupper(source[5]);
   serial[6] = source[6];
   serial[7] = source[7];
   serial[8] = source[suffix_offset];
   serial[9] = ascii_toupper(source[suffix_offset + 1]);
   serial[10] = '\0';
   return 1;
}

/* Discs whose executable no SYSTEM.CNF names (the BIOS starts PSX.EXE),
 * known by their volume's identifier and publisher instead */
static const struct
{
   const char *volume;
   const char *publisher;
   const char *serial;
} game_database_volumes[] = {
   {"RIDGERACER", "NAMCO LIMITED", "SLPS-00001"}
};

/* field is a padded ISO 9660 string: the same as text up to its
 * trailing spaces */
static int volume_field_is(const char *field, size_t size, const char *text)
{
   size_t len = strlen(text);
   size_t i;

   if (len > size || memcmp(field, text, len))
      return 0;
   for (i = len; i < size; i++)
      if (field[i] != ' ' && field[i] != '\0')
         return 0;
   return 1;
}

int beetle_game_database_volume_serial(const uint8_t *pvd,
      char serial[BEETLE_DISC_SERIAL_SIZE])
{
   size_t i;

   if (!pvd || !serial || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5))
      return 0;
   for (i = 0; i < sizeof(game_database_volumes) /
         sizeof(game_database_volumes[0]); i++)
      if (volume_field_is((const char *)pvd + 40, 32,
               game_database_volumes[i].volume)
            && volume_field_is((const char *)pvd + 318, 128,
               game_database_volumes[i].publisher))
      {
         strcpy(serial, game_database_volumes[i].serial);
         return 1;
      }
   return 0;
}

const struct beetle_game_database_entry *beetle_game_database_lookup(
      const char *serial)
{
   size_t i;

   if (!serial || !serial[0])
      return NULL;

   for (i = 0; i < sizeof(game_database_entries) /
         sizeof(game_database_entries[0]); i++)
      if (!strcmp(serial, game_database_entries[i].serial))
         return &game_database_entries[i];

   return NULL;
}

const char *beetle_game_database_title(
      const struct beetle_game_database_entry *entry)
{
   if (!entry)
      return "Unknown";
   return entry->title;
}

size_t beetle_game_database_count(void)
{
   return sizeof(game_database_entries) / sizeof(game_database_entries[0]);
}
