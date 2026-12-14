/* Packs the core option translations (libretro_core_options_intl.h, the
 * text intl/core_option_translation.py writes) into
 * libretro_core_options_intl_z.h, which the core reads: per language one
 * zstd frame (libretro-common's rzstd) of its text, which the core
 * decodes for the frontend's language alone as it registers its options
 * (core_options_build_local() in libretro_core_options.h).
 *
 * A language's text: its categories, each key, desc and info ending in a
 * NUL, then an empty string; then its options as the header has them
 * (key, desc, desc_categorized, info, info_categorized, value/label
 * pairs, an empty string), then an empty string. A NULL field is "\1".
 *
 *   sh tools/core_options/pack.sh  (builds and runs this)
 *
 * usage: pack <libretro_core_options_intl_z.h> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <encodings/rzstd.h>

#include "../../libretro_options.h"
#include "../../libretro_core_options_intl.h"

/* The languages the core translates, by the frontend's language */
static const struct beetle_options_tr *pack_langs[RETRO_LANGUAGE_LAST] = {
   NULL,             /* RETRO_LANGUAGE_ENGLISH: the English options themselves */
   &options_ja,      /* RETRO_LANGUAGE_JAPANESE */
   &options_fr,      /* RETRO_LANGUAGE_FRENCH */
   &options_es,      /* RETRO_LANGUAGE_SPANISH */
   &options_de,      /* RETRO_LANGUAGE_GERMAN */
   &options_it,      /* RETRO_LANGUAGE_ITALIAN */
   &options_nl,      /* RETRO_LANGUAGE_DUTCH */
   &options_pt_br,   /* RETRO_LANGUAGE_PORTUGUESE_BRAZIL */
   &options_pt_pt,   /* RETRO_LANGUAGE_PORTUGUESE_PORTUGAL */
   &options_ru,      /* RETRO_LANGUAGE_RUSSIAN */
   &options_ko,      /* RETRO_LANGUAGE_KOREAN */
   &options_cht,     /* RETRO_LANGUAGE_CHINESE_TRADITIONAL */
   &options_chs,     /* RETRO_LANGUAGE_CHINESE_SIMPLIFIED */
   &options_eo,      /* RETRO_LANGUAGE_ESPERANTO */
   &options_pl,      /* RETRO_LANGUAGE_POLISH */
   &options_vn,      /* RETRO_LANGUAGE_VIETNAMESE */
   &options_ar,      /* RETRO_LANGUAGE_ARABIC */
   &options_el,      /* RETRO_LANGUAGE_GREEK */
   &options_tr,      /* RETRO_LANGUAGE_TURKISH */
   &options_sk,      /* RETRO_LANGUAGE_SLOVAK */
   &options_fa,      /* RETRO_LANGUAGE_PERSIAN */
   &options_he,      /* RETRO_LANGUAGE_HEBREW */
   &options_ast,     /* RETRO_LANGUAGE_ASTURIAN */
   &options_fi,      /* RETRO_LANGUAGE_FINNISH */
   &options_id,      /* RETRO_LANGUAGE_INDONESIAN */
   &options_sv,      /* RETRO_LANGUAGE_SWEDISH */
   &options_uk,      /* RETRO_LANGUAGE_UKRAINIAN */
   &options_cs,      /* RETRO_LANGUAGE_CZECH */
   &options_val,     /* RETRO_LANGUAGE_CATALAN_VALENCIA */
   &options_ca,      /* RETRO_LANGUAGE_CATALAN */
   &options_en,      /* RETRO_LANGUAGE_BRITISH_ENGLISH */
   &options_hu,      /* RETRO_LANGUAGE_HUNGARIAN */
};

#define PACK_TEXT_MAX (1 << 20)

static unsigned char pack_text[PACK_TEXT_MAX];
static size_t pack_len;

static void pack_bytes(const char *p, size_t len)
{
   if (pack_len + len > PACK_TEXT_MAX)
   {
      fprintf(stderr, "pack: a language's text is over %d bytes\n",
            PACK_TEXT_MAX);
      exit(1);
   }
   memcpy(pack_text + pack_len, p, len);
   pack_len += len;
}

static void pack_field(const char *text)
{
   if (!text)
      pack_bytes("\1", 2);
   else if (text[0] == '\1' && !text[1])
   {
      fprintf(stderr, "pack: a text that reads as NULL\n");
      exit(1);
   }
   else
      pack_bytes(text, strlen(text) + 1);
}

/* An option's text, through the empty string after its pairs */
static size_t pack_option_len(const char *p)
{
   const char *q = p;
   unsigned f;
   for (f = 0; f < 5; f++)
      q += strlen(q) + 1;
   while (*q)
   {
      q += strlen(q) + 1;
      q += strlen(q) + 1;
   }
   return (size_t)(q - p) + 1;
}

int main(int argc, char **argv)
{
   static unsigned char frames[1 << 22];
   unsigned long offset[RETRO_LANGUAGE_LAST], size[RETRO_LANGUAGE_LAST],
                 raw[RETRO_LANGUAGE_LAST];
   size_t frames_len = 0, raw_max = 0, cats_max = 0, i;
   unsigned lang;
   FILE *out;

   if (argc != 2)
   {
      fprintf(stderr, "usage: %s <libretro_core_options_intl_z.h>\n", argv[0]);
      return 2;
   }
   for (lang = 0; lang < RETRO_LANGUAGE_LAST; lang++)
   {
      const struct beetle_options_tr *tr = pack_langs[lang];
      const struct retro_core_option_v2_category *c;
      const char *const *t;
      size_t cats = 0, wrote = 0;

      offset[lang] = (unsigned long)frames_len;
      size[lang]   = raw[lang] = 0;
      if (!tr)
         continue;
      pack_len = 0;
      for (c = tr->categories; c->key; c++, cats++)
      {
         pack_field(c->key);
         pack_field(c->desc);
         pack_field(c->info);
      }
      pack_bytes("", 1);
      for (t = tr->definitions; *t; t++)
         pack_bytes(*t, pack_option_len(*t));
      pack_bytes("", 1);
      if (rzstd_encode(frames + frames_len, sizeof(frames) - frames_len,
               pack_text, pack_len, 19, &wrote) != RZSTD_PROCESS_END)
      {
         fprintf(stderr, "pack: compression failed\n");
         return 1;
      }
      frames_len  += wrote;
      size[lang]   = (unsigned long)wrote;
      raw[lang]    = (unsigned long)pack_len;
      if (pack_len > raw_max)
         raw_max = pack_len;
      if (cats > cats_max)
         cats_max = cats;
   }

   if (!(out = fopen(argv[1], "w")))
   {
      fprintf(stderr, "pack: cannot write %s\n", argv[1]);
      return 1;
   }
   fprintf(out, "/* The core option translations, packed by tools/core_options/pack.c\n"
         " * from libretro_core_options_intl.h: do not edit, run\n"
         " * tools/core_options/pack.sh. */\n\n"
         "#ifndef LIBRETRO_CORE_OPTIONS_INTL_Z_H__\n"
         "#define LIBRETRO_CORE_OPTIONS_INTL_Z_H__\n\n"
         "/* The longest language's text, the most categories one has */\n"
         "#define BEETLE_OPTIONS_TR_RAW_MAX %lu\n"
         "#define BEETLE_OPTIONS_TR_CATS_MAX %lu\n\n"
         "/* Per frontend language: where its frame is in beetle_options_tr_z,\n"
         " * its size, and the size of its text (0: none) */\n"
         "static const struct { unsigned long offset, size, raw; }\n"
         "      beetle_options_tr_lang[%u] = {\n",
         (unsigned long)raw_max, (unsigned long)cats_max, (unsigned)RETRO_LANGUAGE_LAST);
   for (lang = 0; lang < RETRO_LANGUAGE_LAST; lang++)
      fprintf(out, "   { %lu, %lu, %lu },\n", offset[lang], size[lang], raw[lang]);
   fprintf(out, "};\n\nstatic const unsigned char beetle_options_tr_z[%lu] = {",
         (unsigned long)frames_len);
   for (i = 0; i < frames_len; i++)
      fprintf(out, "%s%u,", (i % 24) ? "" : "\n", (unsigned)frames[i]);
   fprintf(out, "\n};\n\n#endif\n");
   return fclose(out) != 0;
}
