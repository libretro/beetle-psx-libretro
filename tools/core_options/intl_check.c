/* The core option translations (libretro_core_options_intl.h) against
 * the English definitions: every option a language lists is one the
 * English list has, so that a frontend, which matches them by key, finds
 * it; every label it translates is for a value the English option has, so
 * the option's text was read field for field; and every one carries some
 * text of its own, for a frontend shows
 * the English text of an option a language leaves out, so an entry with
 * none only takes space.
 *
 * It reads the packed text the core reads (libretro_core_options_intl_z.h).
 * A language's text serves every build, so an option the build lacks is
 * only an error in the build with every option (INTL_CHECK_ALL_OPTIONS).
 *
 * Built twice by intl.sh: as the software build and as the hardware build
 * defines its options. */

#include <stdio.h>
#include <string.h>

#include <libretro.h>

#include "../../libretro_core_options.h"

static int intl_check_failures;

static const struct retro_core_option_v2_definition *intl_check_us(
      const char *key)
{
   const struct retro_core_option_v2_definition *d = option_defs_us;
   for (; d->key; d++)
      if (!strcmp(d->key, key))
         return d;
   return NULL;
}

static int intl_check_differs(const char *text, const char *english)
{
   if (!text)
      return 0;
   return !english || strcmp(text, english) != 0;
}

static int intl_check_us_value(
      const struct retro_core_option_v2_definition *us, const char *value)
{
   unsigned v;
   for (v = 0; us->values[v].value; v++)
      if (!strcmp(us->values[v].value, value))
         return 1;
   return 0;
}

static const char *intl_check_us_label(
      const struct retro_core_option_v2_definition *us, const char *value)
{
   unsigned v;
   for (v = 0; us->values[v].value; v++)
      if (!strcmp(us->values[v].value, value))
         return us->values[v].label;
   return NULL;
}

/* The values a language's text for option us gives labels, at p: each
 * must be one of us's values. Returns the next option's text. */
static const char *intl_check_pairs(unsigned lang,
      const struct retro_core_option_v2_definition *us, const char *p)
{
   while (*p)
   {
      const char *value = p;
      p += strlen(p) + 1;
      if (!*p)
      {
         printf("FAIL: language %u, %s: value %s has no label\n",
               lang, us ? us->key : "?", value);
         intl_check_failures++;
         return p + 1;
      }
      p += strlen(p) + 1;
      if (us && !intl_check_us_value(us, value))
      {
         printf("FAIL: language %u, %s: a label for %s, which the English "
               "option does not have\n", lang, us->key, value);
         intl_check_failures++;
      }
   }
   return p + 1;
}

int main(void)
{
   unsigned lang, entries = 0;

   for (lang = 0; lang < RETRO_LANGUAGE_LAST; lang++)
   {
      const char *p;
      const struct retro_core_options_v2 *local;
      const struct retro_core_option_v2_definition *d;
      /* English is the list itself */
      if (lang == RETRO_LANGUAGE_ENGLISH
            || !(p = core_options_tr_decode(lang)))
         continue;
      /* the categories */
      while (*p)
      {
         unsigned f;
         for (f = 0; f < 3; f++)
            p += strlen(p) + 1;
      }
      p++;
      while (*p)
      {
         static char full[256];
         const struct retro_core_option_v2_definition *us;
         unsigned f;
         snprintf(full, sizeof(full), "%s%s", BEETLE_OPT_PREFIX, p);
         if (!(us = intl_check_us(full)))
         {
#ifdef INTL_CHECK_ALL_OPTIONS
            printf("FAIL: language %u lists %s, which the English list "
                  "does not have\n", lang, full);
            intl_check_failures++;
#endif
         }
         /* key, desc, desc_categorized, info, info_categorized */
         for (f = 0; f < 5; f++)
            p += strlen(p) + 1;
         p = intl_check_pairs(lang, us, p);
      }
      /* what the frontend is given for the language */
      if (!(local = core_options_build_local(lang)))
         continue;
      for (d = local->definitions; d->key; d++)
      {
         const struct retro_core_option_v2_definition *us =
               intl_check_us(d->key);
         unsigned v, own = 0;
         entries++;
         own = intl_check_differs(d->desc, us->desc)
               || intl_check_differs(d->desc_categorized,
                     us->desc_categorized)
               || intl_check_differs(d->info, us->info)
               || intl_check_differs(d->info_categorized,
                     us->info_categorized);
         for (v = 0; !own && d->values[v].value; v++)
            own = intl_check_differs(d->values[v].label,
                  intl_check_us_label(us, d->values[v].value));
         if (!own)
         {
            printf("FAIL: language %u lists %s with no text of its own\n",
                  lang, d->key);
            intl_check_failures++;
         }
      }
   }
   if (intl_check_failures)
   {
      printf("core option translations: %d failed of %u entries\n",
            intl_check_failures, entries);
      return 1;
   }
   printf("core option translations: ok, %u entries\n", entries);
   return 0;
}
