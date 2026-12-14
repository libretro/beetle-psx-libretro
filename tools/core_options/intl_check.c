/* The core option translations (libretro_core_options_intl.h) against
 * the English definitions: every option a language lists is one the
 * English list has, so that a frontend, which matches them by key, finds
 * it; every label it translates is for a value the English option has, so
 * the option's text was read field for field; and every one carries some
 * text of its own, for a frontend shows
 * the English text of an option a language leaves out, so an entry with
 * none only takes space.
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

/* The values a language's text for option us gives labels: each must be
 * one of us's values */
static void intl_check_pairs(unsigned lang,
      const struct retro_core_option_v2_definition *us, const char *p)
{
   unsigned f;
   /* key, desc, desc_categorized, info, info_categorized */
   for (f = 0; f < 5; f++)
      p += strlen(p) + 1;
   while (*p)
   {
      const char *value = p;
      p += strlen(p) + 1;
      if (!*p)
      {
         printf("FAIL: language %u, %s: value %s has no label\n",
               lang, us->key, value);
         intl_check_failures++;
         return;
      }
      p += strlen(p) + 1;
      if (!intl_check_us_value(us, value))
      {
         printf("FAIL: language %u, %s: a label for %s, which the English "
               "option does not have\n", lang, us->key, value);
         intl_check_failures++;
      }
   }
}

int main(void)
{
   unsigned lang, entries = 0;

   for (lang = 0; lang < RETRO_LANGUAGE_LAST; lang++)
   {
      const char *const *t;
      const struct retro_core_options_v2 *local;
      const struct retro_core_option_v2_definition *d;
      /* English is the list itself */
      if (lang == RETRO_LANGUAGE_ENGLISH || !options_intl[lang])
         continue;
      for (t = options_intl[lang]->definitions; *t; t++)
      {
         const struct retro_core_option_v2_definition *us = intl_check_us(*t);
         if (!us)
         {
            printf("FAIL: language %u lists %s, which the English list "
                  "does not have\n", lang, *t);
            intl_check_failures++;
         }
         else
            intl_check_pairs(lang, us, *t);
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
