/* Patch Manager lane.
 *
 *   patch_manager_test unit <serial>
 *      patch_manager.c against a console's memory made here: a patch goes
 *      in only where every word it replaces is the game's own, as single
 *      words with its code and setting in place first; another setting
 *      changes the setting's word alone; code
 *      in place is left alone; an earlier version of the patch, its code
 *      at another address, is led into this one without its code being
 *      touched, also where it led a site to another of its entry points;
 *      off puts the game's words back and leaves the code; code
 *      the program cleared is written again; and the vertical blank rate
 *      and the clocks the core is asked for are the console's own until
 *      the patch is in, and the setting's from then.
 *
 *   patch_manager_test core <core> <serial>
 *      The core with a disc of that serial, whose SYSTEM.CNF names its
 *      boot file as the earliest discs do, with no backslash after
 *      "cdrom:": the Patch Manager category and the patches' options are
 *      among the core's options, and are not for a disc of another
 *      serial; with a patch on, the core runs at the console's own rate
 *      until the game's words planted in the console's memory are
 *      replaced, within a frame, and at the setting's from then, its
 *      sound a frame's at that rate; the words are back within a frame
 *      of the option going off, the rate with them. The BIOS
 *      image is a loop made here that writes the port a patch's code
 *      waits at and counts its turns: with a patched disc in, a turn
 *      takes the time to the console's next event, and with another disc
 *      it takes its own few instructions. Where a patch leaves a call
 *      of the game's loop to the first loop of a tick (tick_calls), the
 *      patch's own code is run on the console with a routine planted
 *      where the game's is: it is called on a tick's first loop and on
 *      no other.
 *
 *   patch_manager_test pmem <core> <serial> <dynarec>
 *   patch_manager_test pmem-pgxp <core> <serial> <dynarec>
 *      Patch memory, with the core's dynarec option at dynarec
 *      ("disabled" for the interpreter, "execute" for lightrec); the
 *      second mode with PGXP on. The BIOS
 *      image is pmem_test.S: without patches nothing answers at 0x00800000
 *      and DMA from there is a bus error, as before; with a disc of that
 *      serial in, code in RAM calls code in patch memory with one jal and
 *      comes back, that code keeps a count there, the program changing it
 *      is seen, a GPU linked list there is drawn and the ordering-table
 *      DMA writes there; a savestate keeps it, also loaded into the core
 *      started again; and the next disc without patches has none.
 *
 *   patch_manager_test wait <core> <serial> <dynarec>
 *      Polling loops. The BIOS image is wait_test.S with the game's
 *      listed wait for a count of vertical blanks (a loop that counts its
 *      turns down to a give-up) copied to its place: waits that end by
 *      the count and waits that end by the give-up, some within a few
 *      turns, with a timer's interrupt coming in between. The same run is
 *      made with the patch that lists the loop off, where every turn is
 *      run, and on, where the CPU passes turns: what the program
 *      leaves as each wait ends (the three root counters, the turns left,
 *      the count, the interrupts taken), the console's memory and the
 *      savestate at the end are the same byte for byte, and turns were
 *      passed on the interpreter and with compiled Lightrec blocks.
 *
 * Runs in the current directory: it writes the disc images and that BIOS
 * image there. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libretro.h>

#include "../../patch_manager/patch_manager.h"
#include "../../patch_manager/ff7/ff_magic.h"
#include "../../patch_manager/cmr2/addresses.h"

#ifdef _WIN32
#include <windows.h>
typedef HMODULE core_handle_t;
typedef FARPROC core_proc_t;
#define CORE_OPEN(p)    LoadLibraryA(p)
#define CORE_SYM(h, n)  GetProcAddress((h), (n))
#else
#include <dlfcn.h>
typedef void *core_handle_t;
typedef void *core_proc_t;
#define CORE_OPEN(p)    dlopen((p), RTLD_NOW | RTLD_LOCAL)
#define CORE_SYM(h, n)  dlsym((h), (n))
#endif

#define RAM_SIZE 0x200000u

static int failures;

static void check(int ok, const char *what)
{
   if (ok)
      return;
   failures++;
   printf("FAIL: %s\n", what);
}

/* Patch memory as the unit test has it, beside the console's 2 MiB */
static uint8_t *unit_pmem;

static uint8_t *word_at(const uint8_t *ram, uint32_t address)
{
   uint32_t offset = (address & 0x1FFFFFFCu) - PATCH_MANAGER_MEM_BASE;
   if (unit_pmem && offset < PATCH_MANAGER_MEM_SIZE)
      return unit_pmem + offset;
   return (uint8_t *)ram + (address & (RAM_SIZE - 4));
}

static uint32_t rd32(const uint8_t *ram, uint32_t address)
{
   const uint8_t *p = word_at(ram, address);
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *ram, uint32_t address, uint32_t value)
{
   uint8_t *p = word_at(ram, address);
   p[0]       = (uint8_t)value;
   p[1]       = (uint8_t)(value >> 8);
   p[2]       = (uint8_t)(value >> 16);
   p[3]       = (uint8_t)(value >> 24);
}

/* ---- unit ------------------------------------------------------------- */

static uint32_t rd32le(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static int in_pmem(uint32_t address, uint32_t bytes)
{
   uint32_t a = (address & 0x1FFFFFFFu) - PATCH_MANAGER_MEM_BASE;
   return a < PATCH_MANAGER_MEM_SIZE && bytes <= PATCH_MANAGER_MEM_SIZE - a;
}

/* In the console's 2 MiB or in patch memory */
static int in_memory(uint32_t address, uint32_t bytes)
{
   return (address & 0x1FFFFFFFu) + bytes <= RAM_SIZE
      || in_pmem(address, bytes);
}

/* the console's memory before a frame */
static uint8_t before[RAM_SIZE];

/* What patch_manager_frame() said was written, a bit a word: the
 * console's memory, then patch memory */
#define NOTE_WORDS ((RAM_SIZE + PATCH_MANAGER_MEM_SIZE) / 4)
static uint8_t written[NOTE_WORDS / 8];
static unsigned written_calls;

static uint32_t note_word(uint32_t address)
{
   uint32_t offset = (address & 0x1FFFFFFCu) - PATCH_MANAGER_MEM_BASE;
   if (offset < PATCH_MANAGER_MEM_SIZE)
      return (RAM_SIZE + offset) >> 2;
   return (address & (RAM_SIZE - 4)) >> 2;
}

static void note_written(uint32_t address, uint32_t words)
{
   written_calls++;
   while (words--)
   {
      uint32_t w = note_word(address);
      written[w >> 3] |= (uint8_t)(1u << (w & 7));
      address += 4;
   }
}

static int was_written(uint32_t address)
{
   uint32_t w = note_word(address);
   return (written[w >> 3] >> (w & 7)) & 1;
}

/* Geometry and widescreen share a call outside their private sites. */
struct spyro_disc
{
   const char *serial;
   uint32_t call, original, mode, movie, env, small, model, camera;
   int pal;
};

static const struct spyro_disc *spyro_frame_user(const patch_manager_patch_t *p)
{
   static const struct spyro_disc discs[] = {
      {"SCUS-94228", 0x8001edd8u, 0x0c00cf14u, 0x757d8, 0x7566c, 0x76ee0, 0x13000, 0x8001f41cu, 0x76df8, 0},
      {"SCES-01438", 0x80023e10u, 0x0c00e3a7u, 0x7c0a4, 0x7bf34, 0x7d870, 0x14000, 0x80024454u, 0x7d788, 1},
      {"SCPS-10083", 0x8001db4cu, 0x0c00d10fu, 0x7f35c, 0x7f1c4, 0x80aa0, 0x12000, 0x8001e1a8u, 0x809a8, 0},
      {"SCPS-10085", 0x8001db4cu, 0x0c00d10fu, 0x7f35c, 0x7f1c4, 0x80aa0, 0x12000, 0x8001e1a8u, 0x809a8, 0}
   };
   unsigned i;
   for (i = 0; i < sizeof(discs) / sizeof(discs[0]); i++)
   {
      const patch_manager_game_t *game = patch_manager_find(discs[i].serial);
      if (game && (p == &game->patches[0] || p == &game->patches[1]))
         return &discs[i];
   }
   return NULL;
}

static void plant(uint8_t *ram, const patch_manager_patch_t *p)
{
   unsigned i;
   const struct spyro_disc *disc = spyro_frame_user(p);
   if (disc)
      wr32(ram, disc->call, disc->original);
   for (i = 0; i < p->num_writes; i++)
      wr32(ram, p->writes[i].address, p->writes[i].original);
}

static int sites_are(const uint8_t *ram, const patch_manager_patch_t *p, int on)
{
   unsigned i;
   for (i = 0; i < p->num_writes; i++)
      if (rd32(ram, p->writes[i].address)
            != (on ? p->writes[i].value : p->writes[i].original))
         return 0;
   return 1;
}

/* A group's words: each the game's own, the patch's, or another part's */
#define GROUP_OWN     0
#define GROUP_PATCHED 1
#define GROUP_OTHER   2

static void group_put(uint8_t *ram, const patch_manager_group_t *g, int which)
{
   unsigned i;
   for (i = 0; i < g->num_writes; i++)
      wr32(ram, g->writes[i].address, which == GROUP_OWN
            ? g->writes[i].original : which == GROUP_PATCHED
            ? g->writes[i].value : 0x12345678u + i);
}

static int group_is(const uint8_t *ram, const patch_manager_group_t *g,
      int which)
{
   unsigned i;
   for (i = 0; i < g->num_writes; i++)
      if (rd32(ram, g->writes[i].address) != (which == GROUP_OWN
               ? g->writes[i].original : which == GROUP_PATCHED
               ? g->writes[i].value : 0x12345678u + i))
         return 0;
   return 1;
}

static int code_is(const uint8_t *ram, const patch_manager_patch_t *p)
{
   unsigned i;
   for (i = 0; i < p->code_words; i++)
      if (rd32(ram, p->code_address + 4 * i) != p->code[i])
         return 0;
   /* a second stretch in patch memory is the unit test's to see: a
    * core's is not among what it gives a frontend (the pmem test runs
    * code there) */
   if (!unit_pmem && (p->code2_address & 0x1FFFFFFFu) >= RAM_SIZE)
      return 1;
   for (i = 0; i < p->code2_words; i++)
      if (rd32(ram, p->code2_address + 4 * i) != p->code2[i])
         return 0;
   return 1;
}

/* The console's vertical blank rate a setting asks for, where its own is
 * console */
static double value_rate(const patch_manager_value_t *v, double console)
{
   if (v->millihertz)
      return v->millihertz / 1000.0;
   return v->fields ? console * v->fields / 60.0 : console;
}

/* The game tables' tests run with every patch's and group's condition
 * holding; the condition itself has a test of its own (ready_test) */
static int hold_ready;

static void set_ready(uint8_t *ram, const patch_manager_ready_t *r, int on)
{
   uint32_t value = r->value ? r->value : r->mask;
   if (r->mask)
      wr32(ram, r->address, (rd32(ram, r->address) & ~r->mask)
            | (on ? value : 0));
}

/* One frame: nonzero where a patch went in or out */
static int frame(uint8_t *ram)
{
   const patch_manager_game_t *game = patch_manager_game();
   if (game && !hold_ready)
   {
      unsigned i, j;
      for (i = 0; i < game->num_patches; i++)
      {
         set_ready(ram, &game->patches[i].ready, 1);
         /* a condition on the patch's setting holds as the setting says */
         for (j = 0; j < game->patches[i].num_groups; j++)
            if (game->patches[i].groups[j].ready.address
                  != game->patches[i].param_address)
               set_ready(ram, &game->patches[i].groups[j].ready, 1);
      }
   }
   memset(written, 0, sizeof(written));
   written_calls = 0;
   return patch_manager_frame(ram, note_written);
}

/* What patches share: there once while any patch listing it is on, with
 * the patches set in every combination */
static void shared_sets(const patch_manager_game_t *game)
{
   unsigned mask, n, j, k;

   if (game->num_patches > 8)
      return;
   for (mask = 0; mask < (1u << game->num_patches); mask++)
   {
      const patch_manager_loop_t *loops = NULL;
      unsigned num, want = 0;

      patch_manager_set_game(game);
      for (n = 0; n < game->num_patches; n++)
         patch_manager_select(n, (mask & (1u << n))
               ? game->patches[n].values[0].value : NULL);
      num = patch_manager_loops(&loops);
      /* each set a patch that is on lists, counted once */
      for (n = 0; n < game->num_patches; n++)
         for (j = 0; (mask & (1u << n)) && j < game->patches[n].num_shared;
               j++)
         {
            const patch_manager_shared_t *s = game->patches[n].shared[j];
            unsigned n2, j2, seen = 0, at = 0, found = 0;

            for (n2 = 0; n2 <= n; n2++)
               for (j2 = 0; (mask & (1u << n2))
                     && j2 < game->patches[n2].num_shared; j2++)
                  if (game->patches[n2].shared[j2] == s
                        && (n2 < n || j2 < j))
                     seen = 1;
            if (seen)
               continue;
            want += s->num_loops;
            for (k = 0; k < s->num_loops; k++)
            {
               found = 0;
               for (at = 0; at < num; at++)
                  if (loops[at].head == s->loops[k].head
                        && loops[at].words == s->loops[k].words
                        && loops[at].num_words == s->loops[k].num_words)
                     found++;
               check(found == 1,
                     "a shared loop is there once while a patch listing"
                     " it is on, however many do");
            }
         }
      check(num == want && (num != 0) == (loops != NULL),
            "the loops are those of the patches that are on, no more");
   }
}

/* The condition for a patch and for a group, and a group's own code, on
 * a table of their own: nothing goes in or is written again while the
 * condition is not met, what is in stays in when it stops holding, a
 * group's code goes in before its words and again when it is found
 * changed */
#define RT_SITE   0x80010000u
#define RT_CODE   0x80020000u
#define RT_STATE  0x80020100u
#define RT_GSITE  0x80030000u
#define RT_GCODE  0x80040000u
#define RT_READY  0x80050002u
#define RT_GREADY 0x80050010u

static const uint32_t rt_code[] = { 0x03E00008u, 0x00000000u };
static const uint32_t rt_gcode[] = { 0x24020001u, 0x03E00008u,
   0x00000000u };
static const patch_manager_write_t rt_writes[] = {
   {RT_SITE, 0x0C008000u, 0x0C00F3B7u}
};
static const patch_manager_write_t rt_gwrites[] = {
   {RT_GSITE, 0x0C010000u, 0x0C00F3B7u},
   {RT_GSITE + 8, 0x0C010000u, 0x0C00F3B7u}
};
static const patch_manager_value_t rt_values[] = {
   {"on", "On", 1, 0, 0, 0, 0}
};
static const patch_manager_group_t rt_groups[] = {
   {rt_gwrites, 2, {RT_GREADY, 0xFFFFFFFFu}, rt_gcode, RT_GCODE, 3}
};
static const patch_manager_patch_t rt_patches[] = {
   {"rt", "Ready test", "", rt_values, rt_writes, rt_code, RT_CODE,
      RT_STATE, RT_STATE, NULL, 0, 2, 1, 1, 1, NULL, 0, 0, 0, NULL, 0,
      NULL, NULL, 0, rt_groups, 1,
      /* a halfword at an address not a word's own */
      {RT_READY & ~3u, 0xFFFF0000u}}
};
static const patch_manager_game_t rt_game = { "RT-READY", rt_patches, 1 };

static int rt_gcode_is(const uint8_t *ram)
{
   unsigned i;
   for (i = 0; i < 3; i++)
      if (rd32(ram, RT_GCODE + 4 * i) != rt_gcode[i])
         return 0;
   return 1;
}

static void ready_test(uint8_t *ram)
{
   const patch_manager_patch_t *p = &rt_patches[0];
   const patch_manager_group_t *g = &rt_groups[0];

   hold_ready = 1;
   memset(ram, 0, RAM_SIZE);
   memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
   patch_manager_set_game(&rt_game);
   patch_manager_select(0, "on");
   plant(ram, p);
   group_put(ram, g, GROUP_OWN);
   /* the low halfword is not the condition's */
   wr32(ram, RT_READY & ~3u, 0x0000FFFFu);
   frame(ram);
   check(sites_are(ram, p, 0) && !code_is(ram, p) && !written_calls,
         "a patch does not go in before its condition holds");
   check(group_is(ram, g, GROUP_OWN) && !rt_gcode_is(ram),
         "nor its group");
   set_ready(ram, &p->ready, 1);
   frame(ram);
   check(sites_are(ram, p, 1) && code_is(ram, p),
         "a patch goes in when its condition holds");
   check(group_is(ram, g, GROUP_OWN) && !rt_gcode_is(ram),
         "a group does not go in before its own condition holds");
   set_ready(ram, &g->ready, 1);
   frame(ram);
   check(group_is(ram, g, GROUP_OWN),
         "a group waits a sync for the part it is written over");
   frame(ram);
   check(group_is(ram, g, GROUP_PATCHED) && rt_gcode_is(ram),
         "a group goes in with its code when its condition holds");
   check(was_written(RT_GCODE) && was_written(RT_GCODE + 8),
         "a group's code is reported");
   /* and a part still being written gets nothing: its words can be the
    * ones looked for while a loader of the game's own is still writing
    * the rest of it (a word put in then is copied on with it) */
   group_put(ram, g, GROUP_OWN);
   wr32(ram, RT_GSITE + 4, 0x11111111u);
   frame(ram);
   wr32(ram, RT_GSITE + 4, 0x22222222u);
   frame(ram);
   check(group_is(ram, g, GROUP_OWN),
         "a group stays out while the part it goes in is still written");
   wr32(ram, RT_GSITE + 4, 0x33333333u);
   frame(ram);
   frame(ram);
   check(group_is(ram, g, GROUP_PATCHED),
         "and goes in once that part has stopped changing");
   frame(ram);
   check(!written_calls, "a group in with its code is not written again");

   /* the part writes over the group's code: written again */
   wr32(ram, RT_GCODE + 4, 0);
   frame(ram);
   check(rt_gcode_is(ram) && was_written(RT_GCODE + 4),
         "a group's code changed while it is in is written again");
   /* not while the condition does not hold: then everything stays */
   set_ready(ram, &g->ready, 0);
   wr32(ram, RT_GCODE + 4, 0);
   frame(ram);
   check(rd32(ram, RT_GCODE + 4) == 0 && group_is(ram, g, GROUP_PATCHED)
         && !written_calls,
         "nothing is written while a group's condition does not hold");
   set_ready(ram, &g->ready, 1);
   frame(ram);
   check(rt_gcode_is(ram), "its code again once the condition holds");

   /* the part goes and comes back: in again only once it has started */
   group_put(ram, g, GROUP_OTHER);
   set_ready(ram, &g->ready, 0);
   frame(ram);
   check(group_is(ram, g, GROUP_OTHER), "another part is left alone");
   group_put(ram, g, GROUP_OWN);
   memset(ram + (RT_GCODE & 0x1FFFFCu), 0, 12);
   frame(ram);
   check(group_is(ram, g, GROUP_OWN) && !rt_gcode_is(ram),
         "a part that has not started gets nothing");
   set_ready(ram, &g->ready, 1);
   frame(ram);
   frame(ram);
   check(group_is(ram, g, GROUP_PATCHED) && rt_gcode_is(ram),
         "it gets its group once it has started");

   /* the program clears the patch's code and its condition as it
    * starts: neither written again until the condition holds, and no
    * group then either */
   set_ready(ram, &p->ready, 0);
   memset(ram + (RT_CODE & 0x1FFFFCu), 0, 8);
   group_put(ram, g, GROUP_OWN);
   frame(ram);
   check(!code_is(ram, p) && sites_are(ram, p, 1)
         && group_is(ram, g, GROUP_OWN) && !written_calls,
         "a patch's code is not written again before its condition holds");
   set_ready(ram, &p->ready, 1);
   frame(ram);
   frame(ram);
   check(code_is(ram, p) && group_is(ram, g, GROUP_PATCHED),
         "its code and its group once it holds");

   /* off takes a group out whatever its condition */
   set_ready(ram, &p->ready, 0);
   set_ready(ram, &g->ready, 0);
   patch_manager_select(0, NULL);
   frame(ram);
   check(sites_are(ram, p, 0) && group_is(ram, g, GROUP_OWN),
         "off takes the patch and its group out whatever the condition");
   patch_manager_set_game(NULL);
   hold_ready = 0;
}

/* What a patch's param word holds at a value: with PATCH_MANAGER_RAM_PARAM
 * on a console of 8 MiB, the bit that says so too */
static uint32_t unit_ram_size = 0x200000u;
static uint32_t unit_param(const patch_manager_patch_t *p,
      const patch_manager_value_t *v)
{
   if ((p->flags & PATCH_MANAGER_RAM_PARAM) && unit_ram_size >= 0x800000u)
      return v->param | PATCH_MANAGER_PARAM_8MB;
   /* a widescreen patch's Auto: the hint's aspect (main's 16:9) */
   if ((p->flags & PATCH_MANAGER_WIDESCREEN) && !v->param)
      return 49152u;
   return v->param;
}

/* Burning Road has direct road writes and two patches with guest code.
 * Losing the mapping must remove the latter without losing the settings. */
static const patch_manager_patch_t *patch_named(
      const patch_manager_game_t *game, const char *suffix)
{
   unsigned i;
   size_t n = strlen(suffix);
   for (i = 0; i < game->num_patches; i++)
   {
      size_t k = strlen(game->patches[i].key);
      if (k >= n && !strcmp(game->patches[i].key + k - n, suffix))
         return &game->patches[i];
   }
   return NULL;
}

/* A free range (patch_manager_free_ranges: the code in patch memory is one
 * range) that holds a patch's code */
static int covers(uint32_t lo, uint32_t len, const patch_manager_patch_t *p)
{
   return lo <= p->code_address
         && p->code_address + 4 * p->code_words <= lo + len;
}

static void toca_display(uint8_t *ram)
{
   wr32(ram, 0x80011B50u, 0x80010080u);
   wr32(ram, 0x800100E0u, 1);
   wr32(ram, 0x800A62D0u, 0x800CD648u);
   wr32(ram, 0x800CD64Cu, 0x00F00140u);
   wr32(ram, 0x800A626Cu, 1);
}

/* The road hook has two users. A setting change while one is
 * still active must not invalidate the current matrix. */
static void toca_road_test(uint8_t *ram, const patch_manager_game_t *game)
{
   static const uint32_t sites[] = {0x8009BC50u, 0x8009AAC0u, 0x8009B024u};
   const patch_manager_patch_t *fps = patch_named(game, "_fps");
   const patch_manager_patch_t *geometry = patch_named(game, "_geometry");
   unsigned f = (unsigned)(fps - game->patches);
   unsigned g = (unsigned)(geometry - game->patches), i;
   uint32_t load = 0x80078374u, original = 0x0C0285AFu;
   uint32_t entry, target, first;
   uint32_t road = 0x8009AD30u, ground = 0x8009BED4u;
   uint32_t split = 0x0C026DEFu, clip;
   uint32_t projector = 0x0C022922u, grid;
   static const uint32_t left[] = {0x8009AB18u, 0x8009AD8Cu, 0x8009BCBCu};
   static const uint32_t regs[][3] = {
      {0x2210u, 0x2231u, 0x2252u},
      {0x22D6u, 0x22F7u, 0x21ADu},
      {0x2210u, 0x2231u, 0x2252u}
   };
   unsigned j;

   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   wr32(ram, 0x800539C8u, 0x3C081F80u);
   wr32(ram, left[0], 0x221000A2u);
   frame(ram);
   check(rd32(ram, 0x800539C8u) == 0x3C081F80u &&
         rd32(ram, left[0]) == 0x221000A2u,
         "a single matching instruction does not identify the race executable");
   wr32(ram, 0x800539C8u, 0);
   plant(ram, fps);
   wr32(ram, 0x80078784u, 0x00809021u);
   wr32(ram, 0x800787F8u, 0x0C014F91u);
   wr32(ram, 0x80053E50u, 0xAFB20060u);
   wr32(ram, 0x800540ACu, original);
   wr32(ram, 0x800540B0u, 0x02002021u);
   wr32(ram, 0x8009C560u, 0x4A180001u);
   wr32(ram, 0x8009C5ACu, 0x4A280030u);
   wr32(ram, 0x800540D0u, 0x0C01E45Bu);
   wr32(ram, 0x800787E4u, 0x0C026871u);
   wr32(ram, 0x80077CFCu, original);
   wr32(ram, 0x80077FACu, original);
   wr32(ram, 0x80077EACu, original);
   wr32(ram, 0x80077D00u, 0x27A40010u);
   wr32(ram, 0x80077FB0u, 0x27A40040u);
   wr32(ram, 0x80077EB0u, 0x27A40010u);
   wr32(ram, 0x8009A448u, 0x4A280030u);
   wr32(ram, 0x8009A774u, 0x4A280030u);
   wr32(ram, 0x8009C754u, 0x4A280030u);
   wr32(ram, 0x800539D0u, 0x4A280030u);
   wr32(ram, 0x80053AD0u, 0x4A180001u);
   wr32(ram, 0x80053C48u, 0x4A280030u);
   wr32(ram, 0x80053E00u, 0x0C026899u);
   wr32(ram, 0x80053E04u, 0xA4820022u);
   wr32(ram, 0x80079384u, 0x4A280030u);
   wr32(ram, 0x800794ECu, 0xAC820008u);
   wr32(ram, 0x800794F8u, 0xAC82000Cu);
   wr32(ram, 0x80079508u, 0xAC820010u);
   wr32(ram, 0x8009C3D8u, 0x48089800u);
   wr32(ram, 0x8009C3DCu, 0xAEAA0020u);
   wr32(ram, 0x80079274u, projector);
   wr32(ram, 0x80079278u, 0x02C03821u);
   wr32(ram, 0x8007928Cu, projector);
   wr32(ram, 0x80079290u, 0x02C03821u);
   wr32(ram, 0x8008A488u, 0xC8800000u);
   wr32(ram, 0x8008A48Cu, 0xC8810004u);
   wr32(ram, 0x8008A494u, 0x4A180001u);
   wr32(ram, 0x8008A498u, 0xE8AE0000u);
   wr32(ram, road, split);
   wr32(ram, ground, split);
   wr32(ram, 0x8009AB60u, 0x02158822u);
   wr32(ram, 0x8009AB64u, 0x06200074u);
   wr32(ram, 0x8009AB68u, 0x02168822u);
   wr32(ram, 0x8009BD04u, 0x02158822u);
   wr32(ram, 0x8009BD08u, 0x06200074u);
   for (i = 0; i < 3; i++)
      for (j = 0; j < 3; j++)
      {
         wr32(ram, left[i] + j * 4, (regs[i][j] << 16) | 0x00A0u);
         wr32(ram, left[i] + j * 4 + 32, (regs[i][j] << 16) | 0xFEC0u);
      }
   wr32(ram, 0x8009BD0Cu, 0x02168822u);
   wr32(ram, load, original);
   for (i = 0; i < 3; i++)
      wr32(ram, sites[i], 0x4A280030u);
   patch_manager_select(g, "internal");
   frame(ram);
   check(rd32(ram, load) == original, "no track call with unknown delay slot");
   wr32(ram, load + 4, 0x02002021u);
   wr32(ram, sites[1], 0x4A280031u);
   frame(ram);
   check(rd32(ram, load) == original, "unknown projection blocks the group");
   wr32(ram, sites[1], 0x4A280030u);
   wr32(ram, 0x8080C03Cu, 1);
   frame(ram);
   entry = rd32(ram, load);
   target = 0x80000000u | ((entry & 0x03FFFFFFu) << 2);
   first = rd32(ram, target);
   check(entry != original && (entry >> 26) == 3 && first &&
         was_written(target) && !rd32(ram, 0x8080C03Cu),
         "Internal installs a fresh track origin");
   for (i = 0; i < 3; i++)
      check(rd32(ram, sites[i]) == PATCH_MANAGER_RTPT_ROAD,
            "all track passes use the same projection");
   check(rd32(ram, 0x800540ACu) == entry + 40 &&
         rd32(ram, 0x8009C560u) == PATCH_MANAGER_RTPS_MARK &&
         rd32(ram, 0x8009C5ACu) == PATCH_MANAGER_RTPT_MARK, "all four skid corners tagged");
   grid = rd32(ram, 0x80079274u);
   {
      uint32_t code = 0x80000000u | ((grid & 0x03FFFFFFu) << 2);
      check((grid >> 26) == 3 && grid != projector && rd32(ram, 0x8007928Cu) == grid &&
            was_written(code) && rd32(ram, code) == rd32(ram, 0x8008A488u) &&
            rd32(ram, code + 4) == rd32(ram, 0x8008A48Cu) &&
            rd32(ram, code + 8) == 0x08022926u &&
            rd32(ram, code + 12) == PATCH_MANAGER_RTPS_GRID &&
            rd32(ram, 0x8008A494u) == 0x4A180001u, "grid alone uses the tagged projector");
      {
         uint32_t lo, len;
         uint32_t scene = 0x80000000u | ((rd32(ram, 0x800787E4u) & 0x03FFFFFFu) << 2);
         check(patch_manager_free_ranges(&lo, &len, 1) == 1 &&
               lo <= target && code + 16 <= lo + len && scene + 80 <= lo + len,
               "Internal alone covers the road, grid and scene programs");
      }
      wr32(ram, code + 12, 0);
      frame(ram);
      check(was_written(code) && rd32(ram, code + 12) == PATCH_MANAGER_RTPS_GRID,
            "restore a missing grid projector before reuse");
   }
   wr32(ram, 0x8080C058u, 1);
   check(rd32(ram, 0x8009A448u) == PATCH_MANAGER_RTPT_OBJECT &&
         rd32(ram, 0x8009C754u) == PATCH_MANAGER_RTPT_SKY &&
         rd32(ram, 0x800539D0u) == PATCH_MANAGER_RTPT_SHADOW_A &&
         rd32(ram, 0x80079508u) == 0xE88E0010u, "tag the scene as a group");
   wr32(ram, 0x8080C080u, 1);
   wr32(ram, 0x8080C0C0u, 1);
   frame(ram);
   check(rd32(ram, 0x8080C080u) && rd32(ram, 0x8080C0C0u),
         "keep in-flight source matrices");
   wr32(ram, 0x8009C3D8u, 1);
   frame(ram);
   check(!rd32(ram, 0x8080C080u) && !rd32(ram, 0x8080C0C0u) &&
         rd32(ram, 0x8009C3D8u) == 1 && rd32(ram, 0x80077CFCu) == original &&
         rd32(ram, 0x8009A448u) == 0x4A280030u && rd32(ram, 0x80079274u) == grid,
         "withdraw scene hooks on a partial overlay without losing the grid");
   wr32(ram, 0x8009C3D8u, 0x48089800u);
   frame(ram);
   check(rd32(ram, 0x8009A448u) == PATCH_MANAGER_RTPT_OBJECT &&
         !rd32(ram, 0x8080C0C0u), "reinstall with no stale node");
   wr32(ram, 0x8007928Cu, 1);
   frame(ram);
   check(rd32(ram, 0x80079274u) == projector && rd32(ram, 0x8007928Cu) == 1 &&
         rd32(ram, 0x8080C058u) == 1, "withdraw only the surviving grid call");
   wr32(ram, 0x8007928Cu, projector);
   wr32(ram, 0x8008A498u, 1);
   frame(ram);
   check(rd32(ram, 0x80079274u) == projector, "reject a changed shared store");
   wr32(ram, 0x8008A498u, 0xE8AE0000u);
   frame(ram);
   check(rd32(ram, 0x80079274u) == grid && rd32(ram, 0x8007928Cu) == grid,
         "install both calls on an existing skid matrix");
   frame(ram);
   check(rd32(ram, 0x8080C058u) == 1, "keep an in-flight skid origin");
   wr32(ram, 0x8009C560u, 1);
   frame(ram);
   check(rd32(ram, 0x800540ACu) == original && rd32(ram, 0x8009C560u) == 1 &&
         rd32(ram, 0x8009C5ACu) == 0x4A280030u && !rd32(ram, 0x8080C058u),
         "withdraw surviving skid hooks and invalidate the origin");
   check(rd32(ram, 0x80079274u) == projector && rd32(ram, 0x8007928Cu) == projector,
         "grid calls must not outlive the skid matrix");
   wr32(ram, 0x8009C560u, 0x4A180001u);
   wr32(ram, 0x80053E50u, 0);
   frame(ram);
   check(rd32(ram, 0x800540ACu) == original, "reject unknown camera save");
   wr32(ram, 0x80053E50u, 0xAFB20060u);
   frame(ram);
   check(rd32(ram, 0x800540ACu) == entry + 40, "retry the skid pass");
   clip = rd32(ram, road);
   check(clip == entry + 12 && rd32(ram, ground) == clip && rd32(ram, target + 48),
         "both writers use the near face entry");
   check(rd32(ram, 0x8009AB64u) == entry + 26 &&
         rd32(ram, 0x8009BD08u) == entry + 26 && rd32(ram, target + 104),
         "both near tests keep crossing triangles");
   for (i = 0; i < 3; i++)
      for (j = 0; j < 3; j++)
         check(rd32(ram, left[i] + j * 4) == ((regs[i][j] << 16) | 0x00A2u) &&
               rd32(ram, left[i] + j * 4 + 32) == ((regs[i][j] << 16) | 0xFEBCu),
               "keep fractional edges on both sides of every track pass");
   wr32(ram, left[1], 0x12345678u);
   frame(ram);
   check(rd32(ram, left[1]) == 0x12345678u && rd32(ram, left[0]) == 0x221000A0u &&
         rd32(ram, left[2] + 40) == 0x2252FEC0u && rd32(ram, ground) == clip,
         "withdraw only owned bounds on a changed executable");
   wr32(ram, left[1], 0x22D600A0u);
   frame(ram);
   check(rd32(ram, left[1]) == 0x22D600A2u, "retry the guard after restoration");
   wr32(ram, 0x8009BD0Cu, 0);
   frame(ram);
   check(rd32(ram, road) == split && rd32(ram, ground) == split &&
         rd32(ram, 0x8009AB64u) == 0x06200074u && rd32(ram, 0x8009BD08u) == 0x06200074u,
         "a changed near test withdraws all four calls");
   wr32(ram, 0x8009BD0Cu, 0x02168822u);
   frame(ram);
   wr32(ram, ground, 0x12345678u);
   frame(ram);
   check(rd32(ram, road) == split && rd32(ram, ground) == 0x12345678u,
         "withdraw the other call on executable replacement");
   wr32(ram, ground, split);
   wr32(ram, ground + 4, 1);
   frame(ram);
   check(rd32(ram, road) == split && rd32(ram, ground) == split,
         "unknown delay slot prevents both calls");
   wr32(ram, ground + 4, 0);
   frame(ram);
   check(rd32(ram, road) == clip && rd32(ram, ground) == clip,
         "the original calls can be installed on a restored matrix");
   wr32(ram, 0x8080C03Cu, 1);
   patch_manager_select(f, "59.83");
   frame(ram);
   wr32(ram, 0x8082C004u, 0x11u);
   wr32(ram, 0x8082C028u, 0x1234u);
   wr32(ram, fps->code_address, 0);
   frame(ram);
   check(sites_are(ram, fps, 1) && rd32(ram, fps->code_address) == fps->code[0] &&
         rd32(ram, 0x8082C004u) == 0x11u && rd32(ram, 0x8082C028u) == 0x1234u,
         "restore the current draw program without clearing its pose history");
   {
      uint32_t regs[34] = {0};
      const patch_manager_loop_t *loop = fps->shared[0]->loops;
      uint32_t wait = 0x8008D328u;
      regs[28] = 0x800A5D10u;
      regs[29] = 0x1F800308u;
      regs[31] = 0x8008D264u;
      toca_display(ram);
      wr32(ram, 0x8083FFFCu, 0x1F800338u);
      wr32(ram, 0x8082C004u, 0x11);
      check(patch_manager_resume(ram, wait, regs) == wait,
            "an unrecognized wait must not start a redraw");
      for (i = 0; i < loop->num_words; i++)
         wr32(ram, loop->head + 4 * i, loop->words[i]);
      check(patch_manager_resume(ram, wait, regs) == fps->code_address + 0x120 &&
            rd32(ram, 0x8083FF00u) == wait && rd32(ram, 0x8083FF7Cu) == regs[31],
            "a current race wait saves the return state for redraw");
      regs[29] += 4;
      check(patch_manager_resume(ram, wait, regs) == wait,
            "an unrelated stack at the same wait must not redraw");
   }
   patch_manager_select(g, NULL);
   frame(ram);
   check(rd32(ram, 0x800540ACu) == original && rd32(ram, 0x8009C560u) == 0x4A180001u &&
         rd32(ram, 0x8009C5ACu) == 0x4A280030u && rd32(ram, 0x80079274u) == projector &&
         rd32(ram, 0x8007928Cu) == projector, "FPS alone leaves skids and grid alone");
   check(rd32(ram, load) == entry && !was_written(load) &&
         rd32(ram, 0x8080C03Cu) == 1 && !patch_manager_geometry(),
         "FPS alone retains the draw without forcing Internal");
   check(rd32(ram, road) == split && rd32(ram, ground) == split,
         "FPS alone keeps the original splitter");
   check(rd32(ram, left[0]) == 0x221000A0u &&
         rd32(ram, left[2] + 40) == 0x2252FEC0u, "FPS alone keeps the original bounds");
   wr32(ram, target, 0);
   frame(ram);
   check(rd32(ram, target) == first && was_written(target),
         "restore clears code but keeps the call");
   patch_manager_select(g, "pgxp");
   patch_manager_select(f, NULL);
   frame(ram);
   check(rd32(ram, load) == original, "PGXP alone uses the game's track");
   wr32(ram, 0x8082C028u, 0x5678u);
   patch_manager_select(f, "59.83");
   frame(ram);
   check(sites_are(ram, fps, 1) && !rd32(ram, 0x8082C028u),
         "a fresh installation starts without saved poses");
   patch_manager_select(f, NULL);
   frame(ram);
   for (i = 0; i < 3; i++)
      check(rd32(ram, sites[i]) == 0x4A280030u, "original track RTPT restored");
   patch_manager_select(g, "internal");
   frame(ram);
   wr32(ram, sites[2], 0x12345678u);
   frame(ram);
   check(rd32(ram, sites[2]) == 0x12345678u && rd32(ram, load) == original &&
         rd32(ram, sites[0]) == 0x4A280030u, "partial replacement leaves foreign words alone");
   wr32(ram, sites[2], 0x4A280030u);
   frame(ram);
   check(rd32(ram, load) == entry, "track hook recovers");
   wr32(ram, load, 1);
   frame(ram);
   check(rd32(ram, load) == 1 && rd32(ram, sites[1]) == 0x4A280030u,
         "withdraw the track tags even when the call was replaced");
   wr32(ram, load, original);
   frame(ram);
   check(rd32(ram, load) == entry, "track call returns with the executable");
   patch_manager_set_memory(NULL, 0);
   frame(ram);
   check(rd32(ram, load) == original && rd32(ram, ground) == split &&
         rd32(ram, road) == split, "no track call without patch memory");
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   frame(ram);
   check(rd32(ram, load) == entry && rd32(ram, road) == clip &&
         rd32(ram, ground) == clip, "track calls return with patch memory");
   patch_manager_set_game(NULL);
}

static void toca_view_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *wide = patch_named(game, "_widescreen");
   const patch_manager_patch_t *far = patch_named(game, "_distance");
   const patch_manager_patch_t *fps = patch_named(game, "_fps");
   unsigned f = (unsigned)(fps - game->patches);
   unsigned w = (unsigned)(wide - game->patches);
   unsigned d = (unsigned)(far - game->patches), i;
   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   plant(ram, wide);
   patch_manager_select(f, "60");
   patch_manager_select(d, "far");
   frame(ram);
   check(!patch_manager_cpu_percent() && !patch_manager_gpu_shift(),
         "no clock floor while the race executable is absent");
   plant(ram, fps);
   frame(ram);
   check(sites_are(ram, fps, 1) && patch_manager_cpu_percent() == 180 &&
         patch_manager_gpu_shift() == 1, "only FPS Unlock is installed");
   plant(ram, far);
   frame(ram);
   check(sites_are(ram, far, 1) && patch_manager_cpu_percent() == 250 &&
         patch_manager_gpu_shift() == 1, "Far raises the shared floor");
   patch_manager_select(d, NULL);
   frame(ram);
   check(patch_manager_cpu_percent() == 180, "releasing Far retains the FPS floor");
   patch_manager_select(f, NULL);
   frame(ram);
   check(!patch_manager_cpu_percent() && !patch_manager_gpu_shift(),
         "the last release returns both clocks to the user");
   toca_display(ram);
   wr32(ram, 0x800A626Cu, 0);
   patch_manager_select(w, "16:9");
   patch_manager_select(d, "far");
   frame(ram);
   check(sites_are(ram, wide, 1) && !patch_manager_widescreen_scale,
         "the race executable loads behind native artwork");
   wr32(ram, 0x800A626Cu, 1);
   frame(ram);
   check(patch_manager_widescreen_scale == 49152 &&
         !patch_manager_widescreen_project(), "race aspect between draws");
   wr32(ram, 0x800100E0u, 2);
   frame(ram);
   check(!patch_manager_widescreen_scale, "split screen stays native");
   wr32(ram, 0x800100E0u, 1);
   wr32(ram, 0x800CD6C0u, 0x20402001u);
   frame(ram);
   wr32(ram, 0x800A626Cu, 0);
   wr32(ram, 0x800CD6C0u, 0x20402000u);
   frame(ram);
   check(patch_manager_widescreen_scale == 49152, "the closing wipe stays wide");
   wr32(ram, 0x800CD6C0u, 0);
   frame(ram);
   check(!patch_manager_widescreen_scale, "the blackout releases the aspect");
   wr32(ram, 0x800A626Cu, 1);
   frame(ram);
   check(patch_manager_widescreen_scale == 49152, "repeat entry goes wide");

   wr32(ram, wide->state_address, 49152);
   wr32(ram, far->state_address + 4, 1);
   patch_manager_select(w, NULL);
   patch_manager_select(d, NULL);
   frame(ram);
   check(patch_manager_race_view && patch_manager_race_view[0] == 1 &&
         patch_manager_race_view[1] == 49152, "a restored draw retains its projection");
   for (i = 0; i < far->num_writes; i++)
   {
      const patch_manager_write_t *site = &far->writes[i];
      check(rd32(ram, site->address) == (i ? site->value : site->original),
            "only the entry is released while the private list is in use");
   }
   patch_manager_select(d, "far");
   frame(ram);
   check(sites_are(ram, far, 1) && patch_manager_race_view[0] == 1,
         "reselecting Far does not clear the active draw");
   patch_manager_select(d, NULL);
   frame(ram);
   wr32(ram, wide->state_address, 0);
   wr32(ram, far->state_address + 4, 0);
   frame(ram);
   check(sites_are(ram, far, 0), "all stock readers return after the draw");
   patch_manager_select(d, "far");
   wr32(ram, far->writes[1].address, far->writes[1].original ^ 1u);
   frame(ram);
   frame(ram);
   check(rd32(ram, far->writes->address) == far->writes->original,
         "an unknown companion instruction blocks the whole group");
   wr32(ram, far->writes[1].address, far->writes[1].original);
   frame(ram);
   check(sites_are(ram, far, 1), "the known executable recovers");
   patch_manager_set_memory(NULL, 0);
   frame(ram);
   check(!patch_manager_race_view && sites_are(ram, far, 0),
         "losing patch memory releases the view and its calls");
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   frame(ram);
   check(patch_manager_race_view && sites_are(ram, far, 1),
         "mapping recovery restores the selected option");
   patch_manager_set_game(NULL);
   check(!patch_manager_race_view, "unload releases the race projection");
}

static void patch_memory_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *road = patch_named(game, "_road");
   const patch_manager_patch_t *wide = patch_named(game, "_widescreen");
   const patch_manager_patch_t *save = patch_named(game, "_save_overwrite");
   const unsigned save_index = (unsigned)(save - game->patches);
   uint32_t lo[2], len[2];
   unsigned i;

   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   patch_manager_set_memory(NULL, 0);
   for (i = 0; i < game->num_patches; i++)
   {
      const patch_manager_patch_t *p = &game->patches[i];
      plant(ram, p);
      if (p == road || p == wide || p == save)
         patch_manager_select(i, p->values[0].value);
   }
   set_ready(ram, &wide->ready, 1);
   memcpy(before, ram, RAM_SIZE);
   for (i = 0; i < road->num_writes; i++)
      wr32(before, road->writes[i].address, road->writes[i].value);
   check(frame(ram) && !memcmp(before, ram, RAM_SIZE)
         && !patch_manager_widescreen_scale,
         "without patch memory only the road words change");
   check(!frame(ram) && !written_calls, "no retries into unmapped memory");

   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   check(patch_manager_widescreen_scale && frame(ram)
         && sites_are(ram, wide, 1) && sites_are(ram, save, 1)
         && code_is(ram, wide) && code_is(ram, save)
         && patch_manager_free_ranges(lo, len, 2) == 1
         && covers(lo[0], len[0], wide) && covers(lo[0], len[0], save),
         "mapping memory installs both patches at their requested settings");
   wr32(ram, wide->state_address, 1);
   check(patch_manager_widescreen_project(), "the race is drawing wide");
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE - 1);
   check(frame(ram) && !memcmp(before, ram, RAM_SIZE)
         && !patch_manager_widescreen_scale && !patch_manager_widescreen_project()
         && !patch_manager_free_ranges(lo, len, 2),
         "a short mapping restores the hooks and clears the active projection");
   patch_manager_select(save_index, NULL);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   check(frame(ram) && sites_are(ram, wide, 1) && sites_are(ram, save, 0)
         && sites_are(ram, road, 1) && !patch_manager_widescreen_project(),
         "recovery respects changes made while memory was unavailable");
   patch_manager_set_game(NULL);
}

/* Burning Road's Geometry Correction makes the copies of a split face's
 * corners through SXY0..2 in place (generate.py's geometry_rows): of
 * its 69 words, 59 are each a lwc2 or swc2 of one of the three, or a
 * store moved up to make room; and what a swc2 stores was loaded by a
 * lwc2 two words before it at least, the load's delay being one. The
 * other ten lead the five box tests to geometry.S */
static void geometry_copies_test(const patch_manager_game_t *game)
{
   const patch_manager_patch_t *geometry = patch_named(game, "_geometry");
   unsigned i, j, ok = geometry && geometry->num_writes == 69;
   for (i = 0; ok && i < geometry->num_writes; i++)
   {
      const patch_manager_write_t *w = &geometry->writes[i];
      uint32_t op  = w->value >> 26;
      uint32_t reg = (w->value >> 16) & 31;
      /* a box test led to geometry.S: jal, and a nop for its beqz */
      if (op == 3 || (!w->value && w->original >> 16 == 0x1040))
         continue;
      if (op != 0x32 && op != 0x3A)
      {
         /* the store that moved: one of the words taken out */
         for (j = 0; j < geometry->num_writes; j++)
            if (geometry->writes[j].original == w->value)
               break;
         ok = j < geometry->num_writes && op == 0x2B;
         continue;
      }
      if (reg < 12 || reg > 14)
         ok = 0;
      if (op == 0x3A)
      {
         const patch_manager_write_t *load = NULL;
         for (j = 0; j < geometry->num_writes; j++)
         {
            const patch_manager_write_t *q = &geometry->writes[j];
            if (q->value >> 26 == 0x32 && ((q->value >> 16) & 31) == reg
                  && q->address < w->address
                  && (!load || q->address > load->address))
               load = q;
         }
         if (!load || w->address - load->address < 8
               || w->address - load->address > 0x60)
            ok = 0;
      }
   }
   check(ok, "Burning Road's corner copies go through SXY0..2");
}

/* ... and its param word says whether the core draws textures in
 * perspective, from the frame after the core says so: the code draws a
 * face whole only then */
static void geometry_perspective_test(uint8_t *ram,
      const patch_manager_game_t *game)
{
   const patch_manager_patch_t *geometry = patch_named(game, "_geometry");
   const unsigned geometry_index = (unsigned)(geometry - game->patches);
   int off, on, off_again;

   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   plant(ram, geometry);
   set_ready(ram, &geometry->ready, 1);
   patch_manager_select(geometry_index, geometry->values[0].value);
   patch_manager_set_perspective(0);
   frame(ram);
   off = sites_are(ram, geometry, 1) && code_is(ram, geometry)
      && !rd32(ram, geometry->param_address);
   patch_manager_set_perspective(1);
   frame(ram);
   on = rd32(ram, geometry->param_address)
      == PATCH_MANAGER_PARAM_PERSPECTIVE;
   patch_manager_set_perspective(0);
   frame(ram);
   off_again = !rd32(ram, geometry->param_address);
   check(off && on && off_again,
         "whole faces follow the core's perspective");
   patch_manager_set_game(NULL);
}

static void spyro_projection_test(uint8_t *ram, const struct spyro_disc *d)
{
   static const uint32_t identity[5] = {4096, 0, 4096, 0, 4096};
   static const uint32_t rotation[5] = {
      0xfffd0005u, 0x0007000bu, 0xfff30011u, 0x0013ffe9u, 0xffe3u
   };
   int64_t acc[3] = {0, 0, 0};

   wr32(ram, d->camera, 13);
   wr32(ram, d->camera + 4, 6);
   wr32(ram, d->camera + 8, 11);
   patch_manager_project_terrain(ram, 0x4a180001u, -1, identity, acc);
   check(!acc[0] && !acc[1] && !acc[2], "ordinary projection stays unmarked");
   patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_TERRAIN, -1, identity, acc);
   check(acc[0] == 2048 && acc[1] == 7168 && acc[2] == -1024,
         "detail projection recovers quarter units and the packing borrow");
   memset(acc, 0, sizeof(acc));
   patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_FAR, 0, identity, acc);
   check(acc[0] == 1536 && acc[1] == 2816 && acc[2] == -3328,
         "distant projection recovers sixteenths without a borrow");
   memset(acc, 0, sizeof(acc));
   patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_CLOSE_X16, -1, identity, acc);
   check(acc[0] == 32768 && acc[1] == 114688 && acc[2] == -16384,
         "close projection scales the entire correction");
   memset(acc, 0, sizeof(acc));
   patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_X16, 0, identity, acc);
   check(acc[0] == 32768 && acc[1] == 49152 && acc[2] == -16384,
         "repeated projection uses the scaled input");
   memset(acc, 0, sizeof(acc));
   patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_TERRAIN, 0, rotation, acc);
   check(acc[0] == -2 && acc[1] == 19 && acc[2] == 10,
         "rotate signed camera fractions before truncating toward zero");
}

static void cmr2_widescreen_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = patch_named(game, "_widescreen");
   uint32_t mode = !strcmp(game->serial, "SLES-02605") ? 0x80050888u : 0x80050898u;

   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   patch_manager_select((unsigned)(p - game->patches), "16:9");
   plant(ram, p);
   wr32(ram, mode, 2);
   patch_manager_frame(ram, note_written);
   check(!patch_manager_widescreen_aspect && sites_are(ram, p, 0),
         "loading the stage overlay leaves the rally menu alone");
   wr32(ram, mode, 7);
   patch_manager_frame(ram, note_written);
   check(!patch_manager_widescreen_aspect,
         "another video mode with the stage bits set stays at the original aspect");
   wr32(ram, mode, 0x10005);
   patch_manager_frame(ram, note_written);
   check(patch_manager_widescreen_aspect == 16.0f / 9.0f && sites_are(ram, p, 1),
         "the stage display switches to widescreen");
   wr32(ram, mode, 0x10002);
   patch_manager_frame(ram, note_written);
   check(!patch_manager_widescreen_aspect && sites_are(ram, p, 1),
         "a menu restored with the hook still installed keeps its own aspect");
   wr32(ram, mode, 5);
   patch_manager_frame(ram, note_written);
   check(patch_manager_widescreen_aspect == 16.0f / 9.0f,
         "the other stage buffer also gets widescreen");
   patch_manager_set_game(NULL);
}

static void cmr2_distance_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = patch_named(game, "_distance");
   unsigned index = (unsigned)(p - game->patches);
   unsigned i;

   memset(ram, 0, RAM_SIZE);
   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   plant(ram, p);
   patch_manager_select(index, "enabled");
   frame(ram);
   check(sites_are(ram, p, 1), "enabling extended draw distance installs the draw and sector hooks");

   for (i = 0; i < p->num_writes; i++)
   {
      uint32_t op = p->writes[i].value >> 26;
      if (op == 2 || op == 3)
         check(p->writes[i].original >> 26 == op,
               "the distance hooks keep the game's jump or call");
   }
   check(!patch_manager_project_far(), "normal projection outside an extended draw");
   wr32(ram, CMR2_PROJECT_FAR, 1);
   check(patch_manager_project_far(), "extended projection during the draw");
   patch_manager_select(index, "disabled");
   frame(ram);
   frame(ram);
   check(rd32(ram, p->writes[0].address) == p->writes[0].original,
         "no new extended draw after switching off");
   for (i = 1; i < p->num_writes; i++)
      check(rd32(ram, p->writes[i].address) == p->writes[i].value,
            "the active extended draw keeps its limits");
   wr32(ram, CMR2_PROJECT_FAR, 0);
   frame(ram);
   check(sites_are(ram, p, 0) && !patch_manager_project_far(),
         "the last extended draw has returned");
   patch_manager_set_game(NULL);
}

static void spyro_region_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const struct spyro_disc *d = spyro_frame_user(game->patches);
   const patch_manager_patch_t *geo = &game->patches[0];
   const patch_manager_patch_t *wide = &game->patches[1];
   const patch_manager_patch_t *fps = &game->patches[2];
   const patch_manager_crop_t *crop;

   patch_manager_set_game(game);
   patch_manager_set_pal(d->pal);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   memset(ram, 0, RAM_SIZE);
   plant(ram, geo);
   plant(ram, wide);
   plant(ram, fps);
   patch_manager_select(0, "enabled");
   wr32(ram, d->model + 0x17ac, 0);
   frame(ram);
   check(rd32(ram, d->model + 0x17ac) == 0 && rd32(ram, d->model) == 0x10a0001cu,
         "an unknown second model list leaves the first alone");
   wr32(ram, d->model + 0x17ac, 0x10a0001cu);
   frame(ram);
   check(patch_manager_geometry() && sites_are(ram, geo, 1)
         && (rd32(ram, d->model) >> 26) == 2
         && (rd32(ram, d->model + 0x17ac) >> 26) == 2,
         "both model lists use the pedestal ordering hook");
   spyro_projection_test(ram, d);
   patch_manager_select(0, NULL);
   frame(ram);
   check(sites_are(ram, geo, 0) && rd32(ram, d->model) == 0x10a0001cu
         && rd32(ram, d->model + 0x17ac) == 0x10a0001cu,
         "disabling geometry restores both model branches");
   {
      int64_t acc[3] = {0, 0, 0};
      static const uint32_t identity[5] = {4096, 0, 4096, 0, 4096};
      patch_manager_project_terrain(ram, PATCH_MANAGER_RTPS_TERRAIN, -1, identity, acc);
      check(!acc[0] && !acc[1] && !acc[2], "disabling geometry ignores a stale tag");
   }

   patch_manager_select(1, "16:9");
   wr32(ram, d->call, 0);
   frame(ram);
   check(!patch_manager_widescreen_crop() && sites_are(ram, wide, 0),
         "the crop waits for this disc's frame call");
   wr32(ram, d->call, d->original);
   frame(ram);
   crop = patch_manager_widescreen_crop();
   check(sites_are(ram, wide, 1) && crop && crop->pal == d->pal
         && crop->overscan == (d->pal ? 2 : 1)
         && crop->first == (d->pal ? 0 : 8) && crop->last == (d->pal ? 287 : 231),
         "use the PAL display window or the NTSC active lines");

   wr32(ram, d->mode, 14);
   wr32(ram, d->movie, 3);
   wr32(ram, d->env + 0x70, 0x801d0000u);
   wr32(ram, d->env + 0xf4, 0x801d0000u + d->small);
   frame(ram);
   check(sites_are(ram, wide, 0) && patch_manager_widescreen_scale == 65536u,
         "the ending's small buffers require the original camera");
   wr32(ram, d->env + 0xf4, 0x801ec000u);
   frame(ram);
   check(sites_are(ram, wide, 1) && patch_manager_widescreen_scale == 49152u,
         "the wide camera resumes with full buffers");
   patch_manager_select(1, NULL);
   patch_manager_select(2, "60");
   frame(ram);
   check(!patch_manager_widescreen_crop() && rd32(ram, d->call) == d->original
         && sites_are(ram, fps, 1) && patch_manager_rate(d->pal ? 49.76 : 59.94) == (d->pal ? 50 : 60),
         "FPS Unlock alone keeps the stock framing at the regional rate");
   patch_manager_select(2, "120");
   frame(ram);
   check(rd32(ram, fps->param_address) == 4
         && patch_manager_rate(d->pal ? 49.76 : 59.94) == (d->pal ? 100 : 120),
         "four draws per update at the regional rate");
   patch_manager_set_game(NULL);
   patch_manager_set_pal(0);
}

static void spyro_widescreen_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *geo = &game->patches[0];
   const patch_manager_patch_t *wide = &game->patches[1];

   static const struct
   {
      const char *value;
      uint32_t scale;
      float aspect;
   } cases[] = {
      {"16:10", 54613u, 16.0f / 10.0f},
      {"16:9",  49152u, 16.0f / 9.0f},
      {"21:9",  36864u, 64.0f / 27.0f},
      {"32:9",  24576u, 32.0f / 9.0f}
   };
   unsigned i;

   check(wide->default_value && !strcmp(wide->default_value, "auto")
         && !strcmp(wide->label, "Widescreen (Restart)")
         && wide->num_values == 5,
         "Spyro follows the widescreen hint by default");
   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   memset(ram, 0, RAM_SIZE);
   plant(ram, geo);
   plant(ram, wide);
   wr32(ram, 0x8001edd8u, 0x0c00cf14u);
   patch_manager_select(1, "16:9");
   check(!patch_manager_widescreen_scale && !patch_manager_widescreen_crop(),
         "framing waits for the camera");
   wr32(ram, 0x80033274u, 0x24040002u);
   frame(ram);
   check(!written_calls && !patch_manager_widescreen_scale
         && !patch_manager_widescreen_aspect && !patch_manager_widescreen_crop(),
         "an unknown allocation leaves the camera and framing alone");
   plant(ram, wide);
   frame(ram);
   check(patch_manager_widescreen_scale == 49152u
         && patch_manager_widescreen_aspect == 16.0f / 9.0f
         && patch_manager_widescreen_crop()
         && patch_manager_widescreen_crop()->first == 8,
         "the installed camera fits the 224 active lines to 16:9");
   check(rd32(ram, 0x80033274u) == 0x24040000u
         && sites_are(ram, wide, 1) && sites_are(ram, geo, 0),
         "widescreen alone reserves full ending buffers");
   check(rd32(ram, 0x8001edd8u) == 0x0c205100u
         && rd32(ram, geo->code_address) == geo->code[0]
         && !patch_manager_geometry() && !patch_manager_take_winding(ram),
         "widescreen alone uses larger buffers without changing PGXP");
   wr32(ram, geo->code_address, 0);
   frame(ram);
   check(rd32(ram, geo->code_address) == geo->code[0],
         "restore a cleared frame hook when only widescreen is on");
   frame(ram);
   check(!written_calls, "the shared hook stays in without rewrites");
   wr32(ram, 0x800757b0u, 0x801ab154u);
   wr32(ram, 0x80075780u, 0x801bfbb0u);
   wr32(ram, 0x8001edd8u, 0x0c012345u);
   frame(ram);
   check(rd32(ram, 0x8001edd8u) == 0x0c012345u && sites_are(ram, wide, 0)
         && !patch_manager_widescreen_scale && !patch_manager_widescreen_crop()
         && rd32(ram, 0x800757b0u) == 0x801ab154u
         && rd32(ram, 0x80075780u) == 0x801bfbb0u,
         "losing the shared call suspends the camera without moving live packets");
   patch_manager_select(0, "enabled");
   frame(ram);
   check(!written_calls && sites_are(ram, wide, 0) && sites_are(ram, geo, 0),
         "neither patch can expand a draw without the frame hook");
   wr32(ram, 0x8001edd8u, 0x0c00cf14u);
   frame(ram);
   check(sites_are(ram, wide, 1) && sites_are(ram, geo, 1)
         && patch_manager_widescreen_scale == 49152u,
         "both patches resume with the shared call");
   wr32(ram, 0x80033274u, 0x24040002u);
   frame(ram);
   check(rd32(ram, 0x80033274u) == 0x24040002u
         && rd32(ram, 0x80033c8cu) == 0x0c005b2cu
         && !patch_manager_widescreen_scale && !patch_manager_widescreen_crop()
         && sites_are(ram, geo, 1),
         "a replaced allocator releases only the camera and its framing");
   patch_manager_select(0, NULL);
   wr32(ram, 0x80033274u, 0x24040001u);
   wr32(ram, 0x8001edd8u, 0x0c00cf14u);
   frame(ram);
   check(rd32(ram, 0x8001edd8u) == 0x0c205100u,
         "a restored original call regains the shared hook");

   /* A previous widescreen state has no sky visibility hooks. */
   wr32(ram, 0x8004ecb8u, 0x4802d800u);
   wr32(ram, 0x8004f0d4u, 0x4802d800u);
   wr32(ram, 0x8004f57cu, 0x4802d800u);
   frame(ram);
   check(sites_are(ram, wide, 1) && sites_are(ram, geo, 0)
         && (rd32(ram, 0x8004ecb8u) >> 26) == 2
         && (rd32(ram, 0x8004f0d4u) >> 26) == 2
         && (rd32(ram, 0x8004f57cu) >> 26) == 2,
         "the wider sky follows the camera without geometry correction");

   /* A restored camera-only version has no overlay entry or code. */
   wr32(ram, 0x80016784u, 0x3c028007u);
   wr32(ram, wide->code_address + 24u, 0);
   frame(ram);
   check(sites_are(ram, wide, 1) && code_is(ram, wide),
         "the camera-only version gains the overlay hook and its code");
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      patch_manager_set_widescreen_hint(cases[i].scale);
      patch_manager_select(1, "auto");
      frame(ram);
      check(rd32(ram, wide->param_address) == cases[i].scale
            && patch_manager_widescreen_aspect == cases[i].aspect
            && !patch_manager_widescreen_word,
            "Auto scales the camera and leaves the GTE alone");
      patch_manager_set_widescreen_hint(0);
      patch_manager_select(1, "auto");
      frame(ram);
      check(!patch_manager_widescreen_scale && sites_are(ram, wide, 0)
            && !patch_manager_widescreen_crop(),
            "Auto restores the original picture without a hint");
      patch_manager_select(1, cases[i].value);
      frame(ram);
      check(rd32(ram, wide->param_address) == cases[i].scale
            && patch_manager_widescreen_aspect == cases[i].aspect
            && patch_manager_widescreen_crop()
            && patch_manager_widescreen_crop()->first == 8,
            "an explicit camera scale works without a hint");
   }
   patch_manager_set_widescreen_hint(49152u);
   patch_manager_select(1, "disabled");
   frame(ram);
   check(!patch_manager_widescreen_scale && sites_are(ram, wide, 0)
         && rd32(ram, 0x8001edd8u) == 0x0c00cf14u,
         "OFF wins over the hint and releases the frame hook");
   wr32(ram, 0x8001eddcu, 0x241b0c00u);
   wr32(ram, 0x80033c90u, 0xa7bb0010u);
   frame(ram);
   check(!rd32(ram, 0x8001eddcu) && rd32(ram, 0x80033c90u) == 0xa7b10010u
         && sites_are(ram, wide, 0),
         "OFF restores the earlier camera without the ending fix");
   wr32(ram, 0x8001eddcu, 0x241b0c00u);
   wr32(ram, 0x80033c90u, 0xa7bb0010u);
   wr32(ram, 0x80033274u, 0x24040002u);
   frame(ram);
   check(!written_calls && rd32(ram, 0x80033c90u) == 0xa7bb0010u,
         "an unknown allocator prevents camera migration");
   wr32(ram, 0x80033274u, 0x24040000u);
   patch_manager_select(1, "21:9");
   frame(ram);
   check(!rd32(ram, 0x8001eddcu) && rd32(ram, 0x80033c90u) == 0xa7b10010u
         && sites_are(ram, wide, 1) && rd32(ram, wide->param_address) == 36864u,
         "a 16:9 preview state uses the selected camera");
   patch_manager_select(0, "enabled");
   frame(ram);
   check(sites_are(ram, wide, 1) && sites_are(ram, geo, 1),
         "the camera works with the geometry hook");
   patch_manager_select(0, NULL);
   frame(ram);
   check(rd32(ram, 0x8001edd8u) == 0x0c205100u
         && !patch_manager_geometry() && sites_are(ram, geo, 0),
         "turning geometry off preserves the widescreen buffers");
   patch_manager_select(0, "enabled");
   frame(ram);
   patch_manager_select(1, NULL);
   frame(ram);
   check(!patch_manager_widescreen_crop() && !patch_manager_widescreen_scale
         && sites_are(ram, wide, 0) && sites_are(ram, geo, 1),
         "turning widescreen off preserves Geometry Correction");
   patch_manager_select(0, NULL);
   patch_manager_select(1, "16:9");
   wr32(ram, 0x800757d8u, 14);
   wr32(ram, 0x8007566cu, 3);
   wr32(ram, 0x80076f50u, 0x801d37f8u);
   wr32(ram, 0x80076fd4u, 0x801e67f8u);
   frame(ram);
   check(sites_are(ram, wide, 0) && patch_manager_widescreen_scale == 65536u
         && patch_manager_widescreen_aspect == 4.0f / 3.0f
         && rd32(ram, 0x8001edd8u) == 0x0c00cf14u,
         "a loaded small buffer keeps the original camera and aspect");
   wr32(ram, 0x80076fd4u, 0x801ef7f8u);
   frame(ram);
   check(sites_are(ram, wide, 1) && patch_manager_widescreen_scale == 49152u
         && patch_manager_widescreen_aspect == 16.0f / 9.0f
         && rd32(ram, 0x8001edd8u) == 0x0c205100u,
         "wide again with full buffers");
   patch_manager_set_game(NULL);
   check(!patch_manager_widescreen_crop(), "unload clears the border");
}

static void spyro_fps_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *fps = &game->patches[2];
   const patch_manager_loop_t *loops;
   unsigned presents, fields;

   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   patch_manager_set_ram_size(0x200000u);
   memset(ram, 0, RAM_SIZE);
   plant(ram, fps);
   frame(ram);
   check(!fps->default_value && !strcmp(fps->label, "FPS Unlock")
         && !patch_manager_has_fps_type(game) && sites_are(ram, fps, 0),
         "Spyro FPS Unlock is optional and interpolated only");
   check(game->num_patches == 4 && game->patches[3].default_value &&
         !strcmp(game->patches[3].default_value, "enabled"),
         "Spyro Code Optimizations defaults to enabled");
   patch_manager_select(3, "enabled");
   frame(ram);
   check(patch_manager_loops(&loops) == 1 &&
         rd32(ram, 0x8005dc74u) == 0x24050001u,
         "Code Optimizations alone leaves the VSync timeout unchanged");
   patch_manager_select(3, NULL);
   check(!patch_manager_loops(&loops) && !loops,
         "no Spyro polling loop when both options are off");

   patch_manager_select(2, "60");
   wr32(ram, 0x8005dc74u, 0x24050002u);
   frame(ram);
   check(!written_calls && rd32(ram, 0x8005dc74u) == 0x24050002u &&
         rd32(ram, 0x8001227cu) == 0x0c007b57u,
         "an unknown VSync timeout prevents installing FPS Unlock");
   plant(ram, fps);
   wr32(ram, 0x8001f084u, 0);
   frame(ram);
   check(!written_calls && rd32(ram, 0x8001227cu) == 0x0c007b57u,
         "a missing DrawSync prevents installing the redraw call");
   plant(ram, fps);
   frame(ram);
   check(sites_are(ram, fps, 1) && rd32(ram, fps->param_address) == 2
         && rd32(ram, 0x8005dc74u) == 0x24050010u
         && patch_manager_stock_time(59.826, &presents, &fields)
         && presents == 1 && fields == 1 && patch_manager_cpu_percent() == 180
         && !patch_manager_gpu_shift() && !patch_manager_geometry(),
         "60 presents once per field without requiring Geometry Correction");
   check(patch_manager_loops(&loops) == 1 && loops &&
         loops[0].head == 0x8005dd34u && loops[0].num_words == 25,
         "the interpreter recognizes the complete Spyro VSync wait");

   wr32(ram, 0x8005dc74u, 0x24050001u);
   patch_manager_select(3, "enabled");
   patch_manager_select(2, "120");
   frame(ram);
   check(rd32(ram, 0x8005dc74u) == 0x24050010u,
         "120 lengthens the VSync timeout");
   check(rd32(ram, fps->param_address) == 4
         && patch_manager_stock_time(59.826, &presents, &fields)
         && presents == 2 && fields == 1 && patch_manager_cpu_percent() == 180,
         "120 presents twice per field with the same gameplay clock");
   check(patch_manager_loops(&loops) == 1,
         "120 and Code Optimizations share a single VSync wait");
   patch_manager_select(3, NULL);
   patch_manager_select(2, NULL);
   /* A restored extra draw has yet to return through the sync call.
    * Disabling the next draw cannot change the current return path. */
   wr32(ram, fps->state_address + 4, 1);
   wr32(ram, fps->state_address + 8, 0x801fff00u);
   frame(ram);
   check(rd32(ram, 0x8001f084u) == fps->writes[1].value &&
         rd32(ram, 0x8001227cu) == fps->writes[0].original &&
         rd32(ram, 0x8001f11cu) == fps->writes[2].original &&
         rd32(ram, 0x8005dc74u) == 0x24050001u &&
         rd32(ram, fps->state_address + 8) == 0x801fff00u,
         "a restored extra draw retains its return hook");
   frame(ram);
   check(!written_calls && rd32(ram, 0x8001f084u) == fps->writes[1].value,
         "the return hook waits for the draw to finish");
   wr32(ram, fps->state_address + 4, 0);
   frame(ram);
   check(sites_are(ram, fps, 0) && !patch_manager_cpu_percent()
         && !patch_manager_stock_time(59.826, &presents, &fields),
         "switching FPS Unlock off releases the three hooks and clock floor");
   check(!patch_manager_loops(&loops) && !loops,
         "switching FPS Unlock off removes the VSync wait");
   patch_manager_select(2, "60");
   frame(ram);
   check(sites_are(ram, fps, 1) && !rd32(ram, fps->state_address + 8) &&
         !rd32(ram, fps->state_address + 28),
         "a fresh enable discards previous redraw history");
   patch_manager_set_game(NULL);
}

/* Geometry Correction shares the frame hook with Widescreen. Only
 * Geometry Correction changes terrain and spends the winding budget. */
static void spyro_geometry_test(uint8_t *ram, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t start = 0x80820000u;
   uint32_t limit = start + 0x60000u;

   check(game->num_patches == 4 && !strcmp(p->label, "Geometry Correction")
         && !p->default_value && p->num_values == 1
         && !strcmp(p->values[0].value, "enabled")
         && !strcmp(p->values[0].label, "ON"),
         "Spyro offers one Geometry Correction switch, off by default");
   patch_manager_set_game(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   patch_manager_set_ram_size(0x200000u);
   memset(ram, 0, RAM_SIZE);
   memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
   plant(ram, p);
   wr32(ram, 0x8001edd8u, 0x0c00cf14u);
   wr32(ram, 0x800269ccu, 0x4a180001u);
   wr32(ram, 0x80025b68u, 0x20210310u);
   frame(ram);
   check(!written_calls && rd32(ram, 0x80025b68u) == 0x20210310u,
         "off leaves an unrelated terrain immediate alone");
   patch_manager_select(0, "enabled");
   frame(ram);
   check(!written_calls && rd32(ram, 0x80025b68u) == 0x20210310u,
         "geometry waits for the exact terrain instructions");
   wr32(ram, 0x80025b68u, 0x20210100u);
   patch_manager_select(0, "unknown");
   check(!patch_manager_geometry(), "an unknown value is off");
   patch_manager_select(0, "enabled");
   patch_manager_set_memory(NULL, 0);
   frame(ram);
   check(!patch_manager_geometry() && sites_are(ram, p, 0),
         "no geometry option takes effect without patch memory");
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   frame(ram);
   check(patch_manager_geometry() == PATCH_MANAGER_GEOMETRY_TRACKED &&
         sites_are(ram, p, 1) && rd32(ram, 0x8001edd8u) == 0x0c205100u,
         "restoring patch memory activates the selection");
   check(rd32(ram, 0x80025b68u) == 0x20210300u &&
         rd32(ram, 0x80026224u) == 0x2273ffa0u,
         "both terrain tests use the wider overlap");
   check(rd32(ram, 0x80026a84u) == PATCH_MANAGER_RTPS_X16 &&
         rd32(ram, 0x800269ccu) == PATCH_MANAGER_RTPS_TERRAIN &&
         rd32(ram, 0x800262c0u) == PATCH_MANAGER_RTPS_FAR &&
         (rd32(ram, 0x80027a64u) >> 26) == 2 &&
         rd32(ram, 0x80028d34u) != 0x18200044u,
         "terrain hooks distinguish projection units");
   check((rd32(ram, 0x80027bd4u) >> 26) == 2,
         "split quads use the step ordering hook");

   /* A state with the sky clipper can still use the original draw order. */
   wr32(ram, 0x80051634u, 0x28620100u);
   frame(ram);
   check(sites_are(ram, p, 1) && (rd32(ram, 0x80051634u) >> 26) == 2,
         "restore portal ordering alongside the sky clipper");

   wr32(ram, p->state_address, 2);
   wr32(ram, 0x800757b0u, start);
   wr32(ram, 0x80075710u, limit);
   wr32(ram, 0x80075780u, 0x801a3bb0u);
   check(!patch_manager_take_winding(ram), "wait for the relocated frame");
   wr32(ram, 0x80075780u, limit);
   check(patch_manager_take_winding(ram) && rd32(ram, p->state_address) == 1,
         "one correction spends one decision");
   patch_manager_set_ram_size(0x800000u);
   wr32(ram, 0x800757b0u, 0x80400000u);
   wr32(ram, 0x80075710u, 0x80460000u);
   wr32(ram, 0x80075780u, 0x80460000u);
   check(!patch_manager_take_winding(ram),
         "wait for an old expanded RAM draw to finish");
   wr32(ram, 0x800757b0u, start);
   wr32(ram, 0x80075710u, limit);
   wr32(ram, 0x80075780u, limit);
   wr32(ram, 0x800758b0u, 1);
   check(!patch_manager_take_winding(ram), "stop after an arena overflow");
   wr32(ram, 0x800758b0u, 0);
   wr32(ram, 0x80075710u, start + 0x3fffu);
   check(!patch_manager_take_winding(ram) && rd32(ram, p->state_address) == 1,
         "leave sprite records their space without spending the budget");
   wr32(ram, 0x80075710u, start + 0x4000u);
   check(patch_manager_take_winding(ram) && !patch_manager_take_winding(ram),
         "use the last decision at the exact margin, then stop");
   wr32(ram, p->state_address, 1);
   patch_manager_set_memory(NULL, 0);
   check(!patch_manager_geometry() && !patch_manager_take_winding(ram),
         "losing patch memory suspends winding immediately");
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   frame(ram);
   check(patch_manager_take_winding(ram), "the restored frame keeps its budget");

   wr32(ram, p->state_address, 1);
   patch_manager_select(0, "disabled");
   frame(ram);
   check(!patch_manager_geometry() && !patch_manager_take_winding(ram) &&
         sites_are(ram, p, 0) && rd32(ram, 0x800757b0u) == start &&
         rd32(ram, 0x8004ff2cu) == 0x02649820u,
         "off restores all instructions and leaves the current arena alone");
   patch_manager_set_ram_size(0x200000u);
   patch_manager_set_game(NULL);
}

static int unit_game(const patch_manager_game_t *game, const char *serial);

/* A serial's games: the one found, and each other executable on a disc of
 * that serial, each checked on its own; then the chain: with an other's
 * executable in memory, the first set is the other's patches that go in */
/* Burning Road's Fast I/O: the routine that reads sectors for every
 * load begins with a jump to the code and a nop, the patch asks the core
 * for the disc image (PATCH_MANAGER_IMAGE_READ), and it is on unless
 * turned off. Four more words are two more jumps into the code, each
 * with a nop after it (the stream's fill and its copy), and the last is
 * a call for the darkness the loading screen begins at */
/* A PAL list carries every value of the NTSC list (as the PAL rates),
 * so one options file is the same setting on every disc of a game; and
 * its strings are NTSC ones, the old PAL strings left to the select's
 * counterparts */
static void pal_values_test(const patch_manager_game_t *game)
{
   unsigned i, j, k;
   int ok = 1;
   for (i = 0; i < game->num_patches; i++)
   {
      const patch_manager_patch_t *p = &game->patches[i];
      if (!p->values_pal)
         continue;
      for (j = 0; j < p->num_values; j++)
      {
         int found = 0;
         for (k = 0; k < p->num_values_pal; k++)
            if (!strcmp(p->values[j].value, p->values_pal[k].value))
               found = 1;
         if (!found)
         {
            printf("  %s: \"%s\" not in the PAL list\n", p->key,
                  p->values[j].value);
            ok = 0;
         }
      }
      for (k = 0; k < p->num_values_pal; k++)
         if (!strcmp(p->values_pal[k].value, "49.76")
               || !strcmp(p->values_pal[k].value, "99.52")
               || !strcmp(p->values_pal[k].value, "100"))
            ok = 0;
   }
   check(ok, "a PAL list has every NTSC value, under the NTSC strings");
}

static void burning_road_fastio_test(const patch_manager_game_t *game)
{
   const patch_manager_patch_t *fastio = patch_named(game, "_fastio");
   int ok = fastio && fastio->num_writes == 13
      && (fastio->flags & PATCH_MANAGER_IMAGE_READ)
      && fastio->default_value && !strcmp(fastio->default_value, "enabled");
   if (ok)
   {
      const patch_manager_write_t *w = fastio->writes;
      ok = w[0].value == (0x08000000u | ((fastio->code_address >> 2) & 0x3FFFFFFu))
         && w[0].original == 0x27BDFFD8u
         && w[1].address == w[0].address + 4
         && w[1].value == 0 && w[1].original == 0xAFB00018u
         && w[2].value >> 26 == 2 && w[3].address == w[2].address + 4
         && w[3].value == 0
         && w[4].value >> 26 == 2 && w[5].address == w[4].address + 4
         && w[5].value == 0 && w[4].address == w[0].address - 0x4C
         && w[6].value >> 26 == 3 && w[6].original == 0x340200FEu
         /* the music's pause: a call of CdControlB becomes one of the
          * code, which goes on to it or to CdControl, 0x284 before it */
         && w[7].value >> 26 == 3 && w[7].original >> 26 == 3
         && w[7].value != w[7].original
         /* the sounds to the SPU: a call of SpuWrite becomes one of
          * the code */
         && w[8].value >> 26 == 3 && w[8].original >> 26 == 3
         && w[8].value != w[8].original
         /* the texture pages' unscrambling and the track's three
          * calls: calls of the game's become calls of the code */
         && w[9].value >> 26 == 3 && w[9].original >> 26 == 3
         && w[10].value >> 26 == 3 && w[10].original >> 26 == 3
         && w[10].original == w[11].original
         && w[11].original == w[12].original
         && w[10].value == w[11].value && w[11].value == w[12].value
         && fastio->code_words >= 3;
      if (ok)
      {
         /* the code makes each pair of words it lies over before it
          * goes on past them: addiu sp, sp, -40; j; sw s0, 24(sp) for
          * the read, and the fill's two round its own j */
         unsigned i, read = 0, fill = 0;
         for (i = 0; i + 2 < fastio->code_words; i++)
         {
            if (fastio->code[i] == w[0].original
                  && fastio->code[i + 1] == (0x08000000u
                     | (((w[0].address + 8) >> 2) & 0x3FFFFFFu))
                  && fastio->code[i + 2] == w[1].original)
               read++;
            if (fastio->code[i] == w[2].original
                  && fastio->code[i + 1] == (0x08000000u
                     | (((w[2].address + 8) >> 2) & 0x3FFFFFFu))
                  && fastio->code[i + 2] == w[3].original)
               fill++;
         }
         ok = read == 1 && fill == 1;
      }
   }
   check(ok, "Burning Road's Fast I/O words and the code that makes them");
}

static int unit(const char *serial)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   const patch_manager_game_t *g;
   int r = 0;

   if (!game)
      return unit_game(game, serial);
   for (g = game; g; g = g->other)
   {
      patch_manager_game_t one = *g;
      one.other = NULL;
      r |= unit_game(&one, serial);
   }
   for (g = game->other; g; g = g->other)
   {
      uint8_t *ram = (uint8_t *)calloc(1, RAM_SIZE);
      const patch_manager_patch_t *p = &g->patches[0];
      unsigned w;
      if (!ram)
         return 1;
      unit_pmem = (uint8_t *)calloc(1, PATCH_MANAGER_MEM_SIZE);
      patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
      patch_manager_set_ram_size(unit_ram_size = 0x800000u);
      check(rd32(ram, game->id_address) != game->id_word,
            "memory starts without the first executable's id word");
      for (w = 0; w < p->num_writes; w++)
         wr32(ram, p->writes[w].address, p->writes[w].original);
      wr32(ram, g->id_address, g->id_word);
      check(rd32(ram, game->id_address) != game->id_word,
            "the other executable lacks the first's id word");
      patch_manager_set_game(game);
      patch_manager_select(0, p->values[0].value);
      patch_manager_frame(ram, note_written);
      for (w = 0; w < p->num_writes; w++)
         check(rd32(ram, p->writes[w].address) == p->writes[w].value,
               "the other executable's patch goes in under the first's serial");
      check(patch_manager_game() == game, "the frontend keeps the first game");
      patch_manager_select(0, NULL);
      patch_manager_frame(ram, note_written);
      for (w = 0; w < p->num_writes; w++)
         check(rd32(ram, p->writes[w].address) == p->writes[w].original,
               "and comes out");
      patch_manager_set_game(NULL);
      free(ram);
      free(unit_pmem);
      unit_pmem = NULL;
   }
   return r | (failures != 0);
}

/* Where a patch keeps things in patch memory: its code, the words it
 * keeps, and the word its setting is written to. Patch memory is the
 * megabyte at PATCH_MEM_BASE; a patch keeping its state in the game's
 * own RAM claims nothing here. */
#define PM_TEST_MEM_BASE 0x80800000u
#define PM_TEST_MEM_END  0x80900000u

static void pm_claim(uint32_t lo, uint32_t words, uint32_t *a_lo,
      uint32_t *a_hi, unsigned *n)
{
   if (!words || lo < PM_TEST_MEM_BASE || lo >= PM_TEST_MEM_END)
      return;
   a_lo[*n] = lo;
   a_hi[*n] = lo + 4u * words;
   (*n)++;
}

/* A patch's code, second code, state and setting, and its groups' code */
#define PM_TEST_CLAIMS 16

static void claims_of(const patch_manager_patch_t *p, uint32_t *lo,
      uint32_t *hi, unsigned *n)
{
   unsigned g;

   pm_claim(p->code_address, p->code_words, lo, hi, n);
   pm_claim(p->code2_address, p->code2_words, lo, hi, n);
   pm_claim(p->state_address, p->state_words, lo, hi, n);
   pm_claim(p->param_address, 1u, lo, hi, n);
   for (g = 0; g < p->num_groups && *n < PM_TEST_CLAIMS; g++)
      pm_claim(p->groups[g].code_address, p->groups[g].code_words, lo, hi,
            n);
}

/* No two patches of a game may claim the same patch memory. Each patch
 * has its code there, the words it keeps, and the word its setting is
 * written to; a patch whose memory another patch's falls inside is
 * written over as that one is installed or its setting changes, and
 * what the first one kept there is gone under it. */
static void patch_memory_claims_test(const patch_manager_game_t *game,
      const char *serial)
{
   unsigned i, j;
   for (i = 0; i < game->num_patches; i++)
   {
      const patch_manager_patch_t *a = &game->patches[i];
      uint32_t a_lo[PM_TEST_CLAIMS], a_hi[PM_TEST_CLAIMS];
      unsigned an = 0, bn, x, y;
      claims_of(a, a_lo, a_hi, &an);
      for (j = i + 1; j < game->num_patches; j++)
      {
         const patch_manager_patch_t *b = &game->patches[j];
         uint32_t b_lo[PM_TEST_CLAIMS], b_hi[PM_TEST_CLAIMS];
         bn = 0;
         claims_of(b, b_lo, b_hi, &bn);
         for (x = 0; x < an; x++)
            for (y = 0; y < bn; y++)
               if (a_lo[x] < b_hi[y] && b_lo[y] < a_hi[x])
               {
                  printf("FAIL: %s: %s 0x%08X..0x%08X and %s "
                        "0x%08X..0x%08X are the same memory\n",
                        serial, a->label, (unsigned)a_lo[x],
                        (unsigned)a_hi[x], b->label,
                        (unsigned)b_lo[y], (unsigned)b_hi[y]);
                  check(0, "two patches claim the same patch memory");
               }
      }
   }
}

/* No two patches of a game may replace the same word of it. A patch
 * goes in where it finds the game's own words and comes out by putting
 * them back: a word two patches replace is one that the second never
 * finds as the game's, and that the first puts back from under it. */
/* Every word a patch replaces: its own and its groups' */
static unsigned patch_sites(const patch_manager_patch_t *p, uint32_t *out,
      unsigned max)
{
   unsigned n = 0, g, k;
   for (k = 0; k < p->num_writes && n < max; k++)
      if (p->writes[k].value != p->writes[k].original)
         out[n++] = p->writes[k].address;
   for (g = 0; g < p->num_groups; g++)
      for (k = 0; k < p->groups[g].num_writes && n < max; k++)
         if (p->groups[g].writes[k].value != p->groups[g].writes[k].original)
            out[n++] = p->groups[g].writes[k].address;
   return n;
}

/* No two patches of a game may replace the same word of it, in their own
 * words or their groups'. A patch goes in where it finds the game's own
 * words and comes out by putting them back: a word two patches replace
 * is one that the second never finds as the game's, and that the first
 * puts back from under it. A word a patch writes as it was (a guard that
 * names the part of the game) replaces nothing. */
static void patch_site_claims_test(const patch_manager_game_t *game,
      const char *serial)
{
   static uint32_t a_at[4096], b_at[4096];
   unsigned i, j, x, y, an, bn;
   for (i = 0; i < game->num_patches; i++)
   {
      const patch_manager_patch_t *a = &game->patches[i];
      an = patch_sites(a, a_at, 4096);
      for (j = i + 1; j < game->num_patches; j++)
      {
         const patch_manager_patch_t *b = &game->patches[j];
         bn = patch_sites(b, b_at, 4096);
         for (x = 0; x < an; x++)
            for (y = 0; y < bn; y++)
               if (a_at[x] == b_at[y])
               {
                  printf("FAIL: %s: %s and %s both replace 0x%08X\n",
                        serial, a->label, b->label, (unsigned)a_at[x]);
                  check(0, "two patches replace the same word");
               }
      }
   }
}

/* An option shown only beside a patch that loads from the disc image
 * needs such a patch in its game, or it is never shown */
static void with_image_read_test(const patch_manager_game_t *game)
{
   unsigned i, with = 0, reads = 0;
   for (i = 0; i < game->num_patches; i++)
   {
      if (game->patches[i].flags & PATCH_MANAGER_WITH_IMAGE_READ)
         with++;
      if (game->patches[i].flags & PATCH_MANAGER_IMAGE_READ)
         reads++;
   }
   check(!with || reads,
         "an option shown with image reads has a patch that reads");
}

static int unit_game(const patch_manager_game_t *game, const char *serial)
{
   uint8_t *ram                     = (uint8_t *)calloc(1, RAM_SIZE);
   unsigned n;

   unit_pmem                        = (uint8_t *)calloc(1,
         PATCH_MANAGER_MEM_SIZE);
   if (!game || !ram || !unit_pmem)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   patch_memory_claims_test(game, serial);
   pal_values_test(game);
   patch_site_claims_test(game, serial);
   with_image_read_test(game);
   patch_manager_set_memory(unit_pmem, PATCH_MANAGER_MEM_SIZE);
   check(!patch_manager_find("XXXX-00000"), "an unknown serial has no patches");
   if (spyro_frame_user(game->patches))
      spyro_region_test(ram, game);
   if (!strcmp(serial, "SLUS-01222") || !strcmp(serial, "SLES-02605")
         || !strcmp(serial, "SLPS-02878"))
   {
      cmr2_widescreen_test(ram, game);
      cmr2_distance_test(ram, game);
   }
   if (!strcmp(serial, "SLUS-00611"))
   {
      toca_road_test(ram, game);
      toca_view_test(ram, game);
   }
   if (!strcmp(serial, "SCUS-94228"))
   {
      spyro_geometry_test(ram, game);
      spyro_widescreen_test(ram, game);
      spyro_fps_test(ram, game);
      geometry_perspective_test(ram, game);
   }
   if (!strcmp(serial, "SLUS-00324") || !strcmp(serial, "SLES-00345")
         || !strcmp(serial, "SLPS-00518"))
   {
      patch_memory_test(ram, game);
      geometry_copies_test(game);
      burning_road_fastio_test(game);
      geometry_perspective_test(ram, game);
   }

   /* Wipeout's Graphics Enhancements: with FPS Unlock the GPU must draw at
    * least four times as fast as the console's, or the game falls behind
    * to a quarter of its speed */
   for (n = 0; n < game->num_patches && !strcmp(serial, "SCUS-94301"); n++)
   {
      const patch_manager_patch_t *p = &game->patches[n];
      size_t k = strlen(p->key);
      if (k > 4 && !strcmp(p->key + k - 4, "_gfx"))
         check(p->values[0].gpu_shift >= 2,
               "graphics enhancements ask for a GPU at least 4x the console's");
   }

   /* A patch that keeps what it needs past 2 MiB is off on a console of
    * 2 MiB whatever its option says: nothing of it goes in */
   patch_manager_set_game(game);
   for (n = 0; n < game->num_patches; n++)
   {
      const patch_manager_patch_t *p = &game->patches[n];
      unsigned w;
      if (!(p->flags & PATCH_MANAGER_EXPANSION_RAM))
         continue;
      memset(ram, 0, RAM_SIZE);
      for (w = 0; w < p->num_writes; w++)
         wr32(ram, p->writes[w].address, p->writes[w].original);
      patch_manager_set_ram_size(unit_ram_size = 0x200000u);
      patch_manager_select(n, p->values[0].value);
      patch_manager_frame(ram, note_written);
      for (w = 0; w < p->num_writes; w++)
         check(rd32(ram, p->writes[w].address) == p->writes[w].original,
               "an expansion RAM patch stays out with 2 MiB");
      patch_manager_set_ram_size(unit_ram_size = 0x800000u);
      patch_manager_select(n, p->values[0].value);
      patch_manager_frame(ram, note_written);
      for (w = 0; w < p->num_writes; w++)
         check(rd32(ram, p->writes[w].address) == p->writes[w].value,
               "an expansion RAM patch goes in with 8 MiB");
      patch_manager_select(n, NULL);
      patch_manager_frame(ram, note_written);
   }
   patch_manager_set_game(NULL);
   /* the rest of this check: every patch on a console that has what it
    * needs */
   patch_manager_set_ram_size(unit_ram_size = 0x800000u);
   memset(ram, 0, RAM_SIZE);
   check(!patch_manager_find(NULL), "no serial has no patches");

   for (n = 0; n < game->num_patches; n++)
   {
      const patch_manager_patch_t *p = &game->patches[n];
      unsigned i, j, v;
      /* A patch may have no words of the game of its own where it is a
       * setting another patch of the game acts on: the list of what
       * stays in the memory past 2 MiB is read by the patch that does
       * the loading, which owns the words */
      int acted_on = 0;

      if (p->flags & PATCH_MANAGER_EXPANSION_RAM)
         for (i = 0; i < game->num_patches; i++)
            if (game->patches[i].flags
                  & (PATCH_MANAGER_RESIDENT_PARAM
                     | PATCH_MANAGER_ON_WITH_RESIDENT))
               acted_on = 1;

      /* the table itself */
      check(p->num_values
            && (p->num_writes || p->num_shared || p->num_groups
               || p->values[0].geometry || acted_on),
            "a patch has values and a behavior");
      if ((p->flags & PATCH_MANAGER_WIDESCREEN) && p->state_address)
      {
         /* the first value that is an aspect (Auto, a value of no scale
          * of its own, comes first) */
         const patch_manager_value_t *wide = p->values;
         while (!wide->param && wide < p->values + p->num_values - 1)
            wide++;
         patch_manager_set_game(game);
         plant(ram, p);
         if (!strcmp(serial, "SLUS-00611"))
            toca_display(ram);
         wr32(ram, p->ready.address, 0);
         patch_manager_select(n, wide->value);
         check(patch_manager_widescreen_scale
               || (p->flags & PATCH_MANAGER_WIDESCREEN_IN),
               "selection sets frontend aspect before boot");
         if (p->ready.address)
         {
            patch_manager_frame(ram, note_written);
            wr32(ram, p->state_address, 1);
            check(!patch_manager_widescreen_project(), "projection waits for the game");
            set_ready(ram, &p->ready, 1);
            check(patch_manager_frame(ram, note_written)
                  && patch_manager_widescreen_scale, "widescreen follows readiness");
            check(!patch_manager_widescreen_project(), "menu draws use the game's projection");
            wr32(ram, p->state_address, 1);
            check(patch_manager_widescreen_project() && patch_manager_widescreen_scale,
                  "the race draw gets wider projection at the selected aspect");
            wr32(ram, p->state_address, 0);
            wr32(ram, p->state_address + 8, 1);
            check(!patch_manager_widescreen_project() && patch_manager_widescreen_scale,
                  "legacy buffer tags no longer select the frontend aspect");
            patch_manager_select(n, NULL);
            check(!patch_manager_widescreen_scale && patch_manager_frame(ram, note_written)
                  && sites_are(ram, p, 0), "widescreen and its hooks clear on disable");
            patch_manager_select(n, wide->value);
            patch_manager_frame(ram, note_written);
            wr32(ram, p->ready.address, 0);
            wr32(ram, p->state_address, 1);
            check(patch_manager_frame(ram, note_written)
                  && !patch_manager_widescreen_project(),
                  "reset clears projection");
            check((patch_manager_widescreen_scale != 0)
                  == !(p->flags & PATCH_MANAGER_WIDESCREEN_IN),
                  "only an aspect tied to the running game clears on reset");
         }
         else
         {
            /* no word to wait for: in at once, the GTE's word the
             * code's */
            check(patch_manager_frame(ram, note_written)
                  && patch_manager_widescreen_scale && sites_are(ram, p, 1),
                  "widescreen goes in with its setting");
            wr32(ram, p->state_address, 0);
            check(!patch_manager_widescreen_project(),
                  "a picture that is no race's keeps the game's projection");
            wr32(ram, p->state_address, 1);
            check(patch_manager_widescreen_project(),
                  "the race draw gets wider projection at the selected aspect");
            patch_manager_select(n, NULL);
            check(!patch_manager_widescreen_scale
                  && patch_manager_frame(ram, note_written)
                  && sites_are(ram, p, 0),
                  "widescreen and its hooks clear on disable");
            check(!patch_manager_widescreen_project(),
                  "off is the game's projection");
            patch_manager_select(n, wide->value);
            patch_manager_frame(ram, note_written);
         }
         /* every aspect: its scale to the GTE and the patch's code, and
          * the frontend aspect that scale makes of 4:3 */
         set_ready(ram, &p->ready, 1);
         for (i = 0; i < p->num_values; i++)
         {
            const double want = p->values[i].param
               ? 4.0 * 65536.0 / (3.0 * p->values[i].param) : 0.0;
            if (!p->values[i].param)
            {
               /* Auto: the hint's aspect, none without one */
               patch_manager_set_widescreen_hint(wide->param);
               patch_manager_select(n, p->values[i].value);
               patch_manager_frame(ram, note_written);
               check(patch_manager_widescreen_scale == wide->param,
                     "Auto takes the hint's aspect");
               patch_manager_set_widescreen_hint(0);
               patch_manager_select(n, p->values[i].value);
               patch_manager_frame(ram, note_written);
               check(!patch_manager_widescreen_scale,
                     "Auto without a hint is off");
               patch_manager_set_widescreen_hint(49152u);
               continue;
            }
            patch_manager_select(n, p->values[i].value);
            patch_manager_frame(ram, note_written);
            check(p->values[i].param && p->values[i].param < 65536u
                  && patch_manager_widescreen_scale == p->values[i].param
                  && rd32(ram, p->param_address) == p->values[i].param
                  && patch_manager_widescreen_aspect > want - 1e-4
                  && patch_manager_widescreen_aspect < want + 1e-4,
                  "each aspect sets its scale and the frontend aspect");
         }
         patch_manager_set_game(NULL);
         check(!patch_manager_widescreen_scale, "unload clears the selected aspect");
      }
      /* Geometry Correction: the setting is the game's, and off is none */
      if (p->values[0].geometry)
      {
         patch_manager_set_game(game);
         for (i = 0; i < p->num_values; i++)
         {
            patch_manager_select(n, p->values[i].value);
            check(patch_manager_geometry() == p->values[i].geometry,
                  "Geometry Correction follows its setting");
         }
         patch_manager_select(n, NULL);
         check(patch_manager_geometry() == 0,
               "Geometry Correction off is none");
      }
      if (p->default_value)
      {
         int known = 0;
         for (v = 0; v < p->num_values; v++)
            if (!strcmp(p->values[v].value, p->default_value))
               known = 1;
         check(known, "a patch's default is one of its values");
      }
      for (j = 0; j < p->num_shared; j++)
      {
         const patch_manager_shared_t *s = p->shared[j];
         check(s->num_loops != 0, "a shared set has something in it");
         for (i = 0; i < s->num_loops; i++)
         {
            const patch_manager_loop_t *l = &s->loops[i];
            unsigned k, w, back = 0;
            check(l->num_words && (l->head >> 24) == 0x80 && !(l->head & 3)
                  && (l->head & 0x1FFFFF) + 4 * l->num_words <= RAM_SIZE,
                  "a loop lies in the game's memory");
            /* a turn ends in a branch back to the head */
            for (w = 0; w < l->num_words; w++)
            {
               uint32_t op = l->words[w] >> 26;
               if ((op == 4 || op == 5 || op == 1 || op == 6 || op == 7)
                     && l->head + 4 * w + 4
                     + ((uint32_t)(int32_t)(int16_t)(l->words[w] & 0xFFFF)
                        << 2) == l->head)
                  back = 1;
            }
            check(back, "a loop's words hold the branch back to its head");
            for (k = 0; k < i; k++)
               check(s->loops[k].head + 4 * s->loops[k].num_words <= l->head
                     || l->head + 4 * l->num_words <= s->loops[k].head,
                     "loops do not overlap");
         }
      }
      /* the bytes of patch memory the game is known to load keep the
       * value a console has there: nothing of a patch's code lies on one
       * but a zero byte (patch_manager.h) */
      for (i = 0; i < PATCH_MANAGER_MEM_GAME_LOADS; i++)
      {
         static const uint32_t loads[] = { PATCH_MANAGER_MEM_GAME_LOAD };
         uint32_t a = loads[i];
         uint32_t c = p->code_address & 0x1FFFFFFFu;
         uint32_t d = p->code2_address & 0x1FFFFFFFu;
         if (p->code_words && a >= c && a < c + 4 * p->code_words)
            check(!((p->code[(a - c) >> 2] >> (8 * (a & 3))) & 0xFF),
                  "a patch's code leaves the game's loads in patch memory 0");
         if (p->code2_words && a >= d && a < d + 4 * p->code2_words)
            check(!((p->code2[(a - d) >> 2] >> (8 * (a & 3))) & 0xFF),
                  "a patch's second stretch leaves them 0");
      }
      /* a patch of shared sets alone: below */
      if (!p->num_writes)
         continue;
      check(p->num_values && (p->num_writes || p->num_groups
               || p->code_words), "a patch has values and something to put in");
      for (i = 0; i < p->num_writes; i++)
      {
         uint32_t a = p->writes[i].address;
         check(!(a & 3) && (a & 0x1FFFFFFFu) < RAM_SIZE,
               "a write is a word of the console's memory");
         check(p->writes[i].value != p->writes[i].original,
               "a write changes its word");
         check(a < (p->state_address ? p->state_address : p->param_address)
               || a >= p->code_address + 4 * p->code_words,
               "a write is outside the patch's own code");
         check(a < p->code2_address
               || a >= p->code2_address + 4 * p->code2_words,
               "a write is outside the patch's second stretch of code");
         for (j = 0; j < i; j++)
            check(p->writes[j].address != a, "a word is written once");
      }
      if (p->code_words)
      {
         check(p->state_address + 4 * p->state_words <= p->code_address
               || p->code_address + 4 * p->code_words <= p->state_address,
               "the code is clear of what it keeps");
         check(in_memory(p->code_address, 4 * p->code_words),
               "the code is in the console's memory or patch memory");
         check(!in_pmem(p->code_address, 4)
               || (in_pmem(p->param_address, 4) && (!p->state_address
                  ? !p->state_words : in_pmem(p->state_address, 4 * p->state_words))),
               "code in patch memory keeps its state there too");
         check(p->param_address >= p->state_address
               && p->param_address < p->code_address,
               "the setting is in what the code keeps");
      }
      if (p->code2_words)
      {
         uint32_t at = p->code2_address & 0x1FFFFFFFu;
         check(p->code2 && !(at & 3)
               && (at + 4 * p->code2_words <= RAM_SIZE
                  || (at >= PATCH_MANAGER_MEM_BASE
                     && at + 4 * p->code2_words <= PATCH_MANAGER_MEM_BASE
                     + PATCH_MANAGER_MEM_SIZE)),
               "the second stretch is in the console's memory or patch memory");
         check(p->code2_address + 4 * p->code2_words <= p->state_address
               || p->code2_address >= p->code_address + 4 * p->code_words,
               "the second stretch is clear of the first and what it keeps");
      }

      for (v = 0; v < p->num_values; v++)
      {
         const patch_manager_value_t *val = &p->values[v];

         memset(ram, 0, RAM_SIZE);
         memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
         patch_manager_set_game(game);
         check(patch_manager_rate(59.94) == 59.94
               && !patch_manager_cpu_percent()
               && !patch_manager_gpu_shift(), "nothing is asked for with every patch off");
         patch_manager_select(n, val->value);
         check(patch_manager_rate(59.94) == 59.94
               && !patch_manager_cpu_percent()
               && !patch_manager_gpu_shift(),
               "nothing is asked for until the patch is in");

         if (!p->num_writes)
         {
            /* only groups: its code and setting go in, in patch memory,
             * and the game's memory is left as it is */
            uint32_t a;
            memcpy(before, ram, RAM_SIZE);
            frame(ram);
            frame(ram);
            check(in_pmem(p->code_address, 4 * p->code_words)
                  && rd32(ram, p->code_address) == p->code[0]
                  && rd32(ram, p->param_address) == unit_param(p, val),
                  "a patch of groups alone puts its code and setting in");
            /* but the condition's word, which frame() sets */
            for (a = 0; a < RAM_SIZE; a += 4)
               if (rd32(before, a) != rd32(ram, a)
                     && a != (p->ready.address & (RAM_SIZE - 4)))
                  break;
            if (a < RAM_SIZE)
               fprintf(stderr, "  %08x: %08x -> %08x\n", (unsigned)a,
                     (unsigned)rd32(before, a), (unsigned)rd32(ram, a));
            check(a == RAM_SIZE,
                  "a patch of groups alone writes nothing of the game's");
            continue;
         }

         /* not the game: nothing */
         frame(ram);
         check(!written_calls, "memory that is not the game's is left alone");

         /* all but one word the game's: nothing */
         plant(ram, p);
         wr32(ram, p->writes[p->num_writes - 1].address, 0x12345678u);
         frame(ram);
         check(!written_calls && (p->num_writes < 2
                  || rd32(ram, p->writes[0].address) == p->writes[0].original),
               "a game with one word another's is left alone");

         /* the game: in */
         plant(ram, p);
         for (i = 0; i < p->state_words; i++)
            wr32(ram, p->state_address + 4 * i, 0xDEADBEEFu);
         memcpy(before, ram, RAM_SIZE);
         check(frame(ram), "a patch going in is reported");
         if (in_pmem(p->code_address, 4))
         {
            /* code in patch memory: the game's memory changes at the
             * patch's words alone */
            uint32_t a;
            for (a = 0; a < RAM_SIZE; a += 4)
               if (rd32(before, a) != rd32(ram, a))
               {
                  for (i = 0; i < p->num_writes; i++)
                     if ((p->writes[i].address & (RAM_SIZE - 4)) == a)
                        break;
                  check(i < p->num_writes || (spyro_frame_user(p)
                           && a == (spyro_frame_user(p)->call & (RAM_SIZE - 4))
                           && rd32(ram, a) == 0x0c205100u),
                        "a patch in patch memory writes the game's memory"
                        " at its words alone");
               }
         }
         check(patch_manager_rate(59.94) == value_rate(val, 59.94)
               && patch_manager_rate(59.826) == value_rate(val, 59.826),
               "the rate is the setting's once it is in");
         check(patch_manager_cpu_percent() == val->cpu_percent
               && patch_manager_gpu_shift() == val->gpu_shift,
               "the clocks are the setting's once it is in");
         check(sites_are(ram, p, 1), "every word is replaced");
         check(code_is(ram, p), "the code is in place");
         for (i = 0; i < p->num_writes; i++)
            check(was_written(p->writes[i].address),
                  "each replaced word is reported");
         for (i = 0; i < p->code_words; i++)
            check(was_written(p->code_address + 4 * i),
                  "the code is reported");
         if (p->code_words)
         {
            check(rd32(ram, p->param_address) == unit_param(p, val),
                  "the setting is in place");
            for (i = 0; i < p->state_words; i++)
               if (p->state_address + 4 * i != p->param_address)
                  check(!rd32(ram, p->state_address + 4 * i),
                        "what the code keeps starts clear");
         }


         /* again: nothing more */
         if (p->state_words)
            wr32(ram, p->state_address + 4 * (p->state_words - 1), 0x55u);
         frame(ram);
         check(!written_calls, "a patch that is in is not written again");
         check(!p->state_words || rd32(ram, p->state_address
                  + 4 * (p->state_words - 1)) == 0x55u,
               "what the code keeps is the code's");

         /* the program clears the code as it starts: the code again */
         if (p->code_words)
         {
            for (i = 0; i < p->code_words; i++)
               wr32(ram, p->code_address + 4 * i, 0);
            frame(ram);
            check(code_is(ram, p) && sites_are(ram, p, 1),
                  "code the program cleared is written again");
            for (i = 0; i < p->code_words; i++)
               check(was_written(p->code_address + 4 * i),
                     "the code written again is reported");
         }

         /* a word of the second stretch the game's own again (its code
          * there is never run): written again, and reported */
         if (p->code2_words)
         {
            wr32(ram, p->code2_address + 4 * (p->code2_words - 1),
                  ~p->code2[p->code2_words - 1]);
            frame(ram);
            check(code_is(ram, p), "the second stretch is written again");
            check(was_written(p->code2_address + 4 * (p->code2_words - 1)),
                  "the second stretch written again is reported");
         }

         /* another setting: its word alone */
         if (p->num_values > 1 && p->code_words)
         {
            const patch_manager_value_t *other =
               &p->values[(v + 1) % p->num_values];
            patch_manager_select(n, other->value);
            frame(ram);
            check(rd32(ram, p->param_address) == unit_param(p, other)
                  && !written_calls && sites_are(ram, p, 1),
                  "another setting changes its word alone");
            check(patch_manager_rate(59.94) == value_rate(other, 59.94),
                  "the rate follows the setting");
            patch_manager_select(n, val->value);
            frame(ram);
         }

         /* an earlier version in the same place, this one's words added
          * after it: one of the game's words led to another entry point,
          * one was still the game's own, the added code was not there.
          * The processor may be in the code: what it keeps is left, the
          * words go where they belong, and off takes it out */
         if (p->code_words > 1 && p->num_writes > 1 && p->state_words > 1)
         {
            unsigned tail = p->code_words - (p->code_words + 3) / 4;
            unsigned keep = p->state_words - 1;
            int led = -1;
            if (p->state_address + 4 * keep == p->param_address)
               keep--;
            for (i = 0; i < p->num_writes && led < 0; i++)
               if ((p->writes[i].value >> 26) == 3
                     && p->writes[i].value != (0x0C000000u
                        | ((p->code_address & 0x0FFFFFFFu) >> 2)))
                  led = (int)i;
            if (led >= 0)
            {
               unsigned own = led ? 0 : 1;
               wr32(ram, p->writes[led].address, 0x0C000000u
                     | ((p->code_address & 0x0FFFFFFFu) >> 2));
               wr32(ram, p->writes[own].address, p->writes[own].original);
               for (i = tail; i < p->code_words; i++)
                  wr32(ram, p->code_address + 4 * i, 0);
               wr32(ram, p->state_address + 4 * keep, 0x66u);
               frame(ram);
               check(code_is(ram, p) && sites_are(ram, p, 1),
                     "a version added to an earlier one goes in");
               check(rd32(ram, p->state_address + 4 * keep) == 0x66u
                     && rd32(ram, p->param_address) == unit_param(p, val),
                     "what the earlier version keeps is left as it is");
               check(patch_manager_rate(59.94) == value_rate(val, 59.94),
                     "the rate is the setting's with the added version in");
               wr32(ram, p->writes[led].address, 0x0C000000u
                     | ((p->code_address & 0x0FFFFFFFu) >> 2));
               patch_manager_select(n, NULL);
               frame(ram);
               check(sites_are(ram, p, 0),
                     "off takes an earlier version in the same place out");
               patch_manager_select(n, val->value);
               frame(ram);
               check(code_is(ram, p) && sites_are(ram, p, 1),
                     "and on again puts this one in");
            }
         }

         /* an earlier version's constant: a site where this version
          * changes an instruction's immediate alone holds another
          * immediate. This version goes in, and off takes it out */
         for (i = 0; i < p->num_writes; i++)
            if ((p->writes[i].value & 0xFFFF0000u)
                  == (p->writes[i].original & 0xFFFF0000u)
                  && p->writes[i].value != p->writes[i].original)
               break;
         if (i < p->num_writes && !(p->flags & PATCH_MANAGER_EXACT_WORDS))
         {
            const uint32_t old = (p->writes[i].value & 0xFFFF0000u)
               | ((p->writes[i].value + 0x10u) & 0xFFFFu);
            wr32(ram, p->writes[i].address, old);
            frame(ram);
            check(sites_are(ram, p, 1),
                  "an earlier version's constant is replaced by this one's");
            wr32(ram, p->writes[i].address, old);
            patch_manager_select(n, NULL);
            frame(ram);
            check(sites_are(ram, p, 0),
                  "off takes an earlier version's constant out");
            patch_manager_select(n, val->value);
            frame(ram);
            check(code_is(ram, p) && sites_are(ram, p, 1),
                  "and on again puts this one in");
         }

         /* an earlier version in the same place led a word into the
          * first stretch that this one leads into the second: the word
          * goes there, what the code keeps is left, and off takes it out */
         if (p->code_words > 2 && p->code2_words && p->state_words > 1)
         {
            unsigned keep = p->state_words - 1;
            int led = -1;
            if (p->state_address + 4 * keep == p->param_address)
               keep--;
            for (i = 0; i < p->num_writes && led < 0; i++)
            {
               uint32_t to = 0x80000000u
                  | ((p->writes[i].value & 0x03FFFFFFu) << 2);
               if ((p->writes[i].value >> 26) == 3 && to >= p->code2_address
                     && to < p->code2_address + 4 * p->code2_words)
                  led = (int)i;
            }
            if (led >= 0)
            {
               uint32_t was = 0x0C000000u
                  | (((p->code_address + 8) & 0x0FFFFFFFu) >> 2);
               wr32(ram, p->writes[led].address, was);
               wr32(ram, p->state_address + 4 * keep, 0x77u);
               frame(ram);
               check(code_is(ram, p) && sites_are(ram, p, 1),
                     "a word led into the first stretch is led into the second");
               check(rd32(ram, p->state_address + 4 * keep) == 0x77u,
                     "and what the code keeps is left as it is");
               check(patch_manager_rate(59.94) == value_rate(val, 59.94),
                     "and the rate is the setting's");
               wr32(ram, p->writes[led].address, was);
               patch_manager_select(n, NULL);
               frame(ram);
               check(sites_are(ram, p, 0),
                     "off takes a word led into the first stretch out");
               patch_manager_select(n, val->value);
               frame(ram);
               check(code_is(ram, p) && sites_are(ram, p, 1),
                     "and on again leads it into the second");
            }
         }

         /* an earlier version, its code elsewhere: left where it is, the
          * words that led into it lead into this one, and off takes them
          * out as it does this one's */
         for (j = 0; j < p->num_old_code_addresses; j++)
         {
            uint32_t old   = p->old_code_addresses[j];
            unsigned moved = 0;
            uint32_t span  = 4 * p->num_gone;
            int pass;

            /* what of it the words below lead into: the entry points this
             * version's words lead into, at the same offsets, and a word
             * for each site it had that this one has not. Its code can
             * reach past that, up to the next code (pm_old_code_end) */
            for (i = 0; i < p->num_writes; i++)
            {
               uint32_t value  = p->writes[i].value;
               uint32_t target = 0x80000000u | ((value & 0x03FFFFFFu) << 2);
               if (((value >> 26) == 3 || (value >> 26) == 2)
                     && target >= p->code_address
                     && target < p->code_address + 4 * p->code_words
                     && target - p->code_address + 4 > span)
                  span = target - p->code_address + 4;
            }
            check((old + span <= p->state_address
                     || old >= p->state_address + 4 * p->state_words)
                  && (old + span <= p->code_address
                     || old >= p->code_address + 4 * p->code_words),
                  "an earlier version's code is clear of this one's");
            /* passes 2 and 3: the earlier version had no word of its own
             * at the last site, which is the game's own. Passes 4 and 5:
             * it led one site to another of its entry points than this
             * version leads it to, the next one along */
            for (pass = 0; pass < 6; pass++)
            {
               unsigned other = pass >= 4;

               memset(ram, 0, RAM_SIZE);
               memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
               plant(ram, p);
               for (i = 0; i < p->num_writes - (pass == 2 || pass == 3); i++)
               {
                  uint32_t value  = p->writes[i].value;
                  uint32_t target = 0x80000000u | ((value & 0x03FFFFFFu) << 2);
                  /* a jal, or a j (a stub of the patch's), into its
                   * code */
                  if (((value >> 26) == 3 || (value >> 26) == 2)
                        && target >= p->code_address
                        && target < p->code_address + 4 * p->code_words)
                  {
                     uint32_t entry = target - p->code_address;
                     if (other && (value >> 26) == 3)
                     {
                        entry = entry ? entry - 8 : 8;
                        other = 0;
                     }
                     wr32(ram, p->writes[i].address, (value & 0xFC000000u)
                           | (((entry + old) & 0x0FFFFFFFu) >> 2));
                     moved++;
                  }
                  else
                     wr32(ram, p->writes[i].address, value);
               }
               /* the earlier version's words this one has not: a j into
                * its code, or (pass 2) something else of the game's */
               for (i = 0; i < p->num_gone; i++)
                  wr32(ram, p->gone[i].address, pass == 2 ? 0x22222222u
                        : 0x08000000u | (((old + 4 * i) & 0x0FFFFFFFu) >> 2));
               wr32(ram, old, 0x11111111u);
               if (p->state_words)
                  wr32(ram, p->state_address + 4 * (p->state_words - 1),
                        0x33333333u);
               patch_manager_select(n, pass & 1 ? NULL : val->value);
               frame(ram);
               check(rd32(ram, old) == 0x11111111u,
                     "an earlier version's code is left as it is");
               if (!(pass & 1) && p->state_words
                     && p->state_address + 4 * (p->state_words - 1)
                        != p->param_address)
               {
                  /* Pass 2 leaves the last site original. With just one
                   * site that is a fresh install, even for a patch that
                   * keeps state when upgrading an earlier version. */
                  int keep = (p->flags & PATCH_MANAGER_STATE_KEPT)
                        && (pass != 2 || p->num_writes > 1);
                  check(rd32(ram, p->state_address
                              + 4 * (p->state_words - 1))
                           == (keep ? 0x33333333u : 0),
                        "an upgrade keeps state only where requested, "
                        "and a fresh install clears it");
               }
               for (i = 0; i < p->num_gone; i++)
                  check(rd32(ram, p->gone[i].address) == (pass == 2
                           ? 0x22222222u : p->gone[i].original),
                        "an earlier version's word this one has not is the "
                        "game's again, and nothing else there is touched");
               if (pass & 1)
                  check(sites_are(ram, p, 0),
                        "off takes an earlier version out");
               else
                  check(sites_are(ram, p, 1) && code_is(ram, p)
                        && rd32(ram, p->param_address) == unit_param(p, val),
                        "an earlier version is led into this one");
            }
            check(moved, "an earlier version had words leading into its code");
            patch_manager_select(n, val->value);
            memset(ram, 0, RAM_SIZE);
            memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
            plant(ram, p);
            frame(ram);
         }

         /* a value it has not: off */
         patch_manager_select(n, "no such value");
         check(patch_manager_rate(59.94) == 59.94, "an unknown value is off");
         patch_manager_select(n, val->value);

         /* the parts of the game that come and go: a part's words are
          * put in when the part is loaded, left alone while another
          * part is where it goes, put in again when it comes back, and
          * not while the patch's own words are not in */
         for (j = 0; j < p->num_groups; j++)
         {
            const patch_manager_group_t *g = &p->groups[j];
            unsigned k;

            /* a Real group goes in with that type only */
            patch_manager_set_fps_type(g->real != 0);
            check(g->num_writes != 0, "a group has words");
            if (g->code_words)
            {
               uint32_t lo = g->code_address, hi = lo + 4 * g->code_words;
               check(!(lo & 3) && in_memory(lo, 4 * g->code_words),
                     "a group's code is in the console's memory or patch"
                     " memory");
               check(hi <= p->state_address
                     || lo >= p->code_address + 4 * p->code_words,
                     "a group's code is clear of the patch's");
               for (k = 0; k < g->num_writes; k++)
                  check(g->writes[k].address < lo
                        || g->writes[k].address >= hi,
                        "a group's word is outside its code");
            }
            for (k = 0; k < g->num_writes; k++)
               check(g->writes[k].value != g->writes[k].original,
                     "a group's word changes something");
            /* a hook replaces a control transfer of the game's (jal, j,
             * jr), and one that enters the group's code enters a stub
             * (a j, its first word: the stub keeps every register the
             * game can see, and the jal's return address is the game's) */
            for (k = 0; k < g->num_writes; k++)
            {
               uint32_t was = g->writes[k].original;
               uint32_t now = g->writes[k].value;
               uint32_t to  = (now & 0x03FFFFFFu) << 2 | 0x80000000u;

               /* a Real group may edit the game's logic for the shorter
                * tick in place (rr/real/real_edits.py), and call its own
                * helpers, leaves that keep every register the game has
                * live there */
               if (g->real)
                  continue;
               check((was >> 26) == 2 || (was >> 26) == 3
                     || (was & 0xFC1FFFFFu) == 8u,
                     "a group's word replaces a jal, a j or a jr");
               if (g->code_words && (now >> 26) == 3
                     && to >= g->code_address
                     && to < g->code_address + 4 * g->code_words)
               {
                  check(!(to & 7), "a hook enters its code at a stub");
                  check((g->code[(to - g->code_address) / 4] >> 26) == 2,
                        "a stub of a group's code is a j");
               }
            }
            group_put(ram, g, GROUP_OTHER);
            frame(ram);
            check(group_is(ram, g, GROUP_OTHER) && !written_calls,
                  "another part where a group goes is left alone");
            if ((g->real && !val->real_den)
                  || (g->ready.address == p->param_address
                     && !(val->param & g->ready.mask)))
            {
               /* a condition on the setting that this one does not
                * meet: the group stays out */
               group_put(ram, g, GROUP_OWN);
               frame(ram);
               check(group_is(ram, g, GROUP_OWN),
                     "a group whose condition the setting does not meet"
                     " stays out");
               continue;
            }
            group_put(ram, g, GROUP_OWN);
            frame(ram);
            /* the part a group is written over has to have stopped
             * changing: at the first sight of it that takes a sync */
            if (!group_is(ram, g, GROUP_PATCHED))
               frame(ram);
            check(group_is(ram, g, GROUP_PATCHED),
                  "a group is put in when its part is loaded");
            for (k = 0; k < g->num_writes; k++)
               check(was_written(g->writes[k].address),
                     "each word of a group put in is reported");
            frame(ram);
            check(!written_calls, "a group that is in is not written again");
            group_put(ram, g, GROUP_OTHER);
            frame(ram);
            group_put(ram, g, GROUP_OWN);
            frame(ram);
            if (!group_is(ram, g, GROUP_PATCHED))
               frame(ram);
            check(group_is(ram, g, GROUP_PATCHED),
                  "a group is put in again when its part comes back");
            /* not without the patch's own words */
            plant(ram, p);
            group_put(ram, g, GROUP_OWN);
            patch_manager_select(n, NULL);
            frame(ram);
            check(group_is(ram, g, GROUP_OWN),
                  "a group stays out while the patch is off");
            patch_manager_select(n, val->value);
            frame(ram);
            check(sites_are(ram, p, 1) && group_is(ram, g, GROUP_PATCHED),
                  "the patch and then its group go in");
         }
         patch_manager_set_fps_type(0);

         /* off: the game's words, the code left */
         patch_manager_select(n, NULL);
         frame(ram);
         check(sites_are(ram, p, 0), "off puts the game's words back");
         check(code_is(ram, p), "off leaves the code");
         for (i = 0; i < p->num_writes; i++)
            check(was_written(p->writes[i].address),
                  "each word put back is reported");
         frame(ram);
         check(!written_calls, "a patch that is off is not written again");
         for (j = 0; j < p->num_groups; j++)
            check(group_is(ram, &p->groups[j], GROUP_OWN),
                  "off puts a group's words back");
      }
   }
   shared_sets(game);
   ready_test(ram);
   patch_manager_set_game(NULL);
   check(!patch_manager_game(), "no game is no game");
   {
      const patch_manager_loop_t *loops = (const patch_manager_loop_t *)ram;
      check(!patch_manager_loops(&loops) && !loops, "and has no loops");
   }
   patch_manager_set_memory(NULL, 0);
   free(unit_pmem);
   unit_pmem = NULL;
   free(ram);
   return failures != 0;
}

/* ---- core ------------------------------------------------------------- */

#define SECTOR 2352

/* A Mode 2 Form 1 sector's error codes, which the core checks */
static uint32_t edc_table[256];
static uint8_t ecc_f[256];
static uint8_t ecc_b[256];

static void ecc_tables(void)
{
   unsigned i, j;
   for (i = 0; i < 256; i++)
   {
      uint32_t edc = i;
      unsigned f   = (i << 1) ^ ((i & 0x80) ? 0x11D : 0);
      for (j = 0; j < 8; j++)
         edc = (edc >> 1) ^ ((edc & 1) ? 0xD8018001u : 0);
      edc_table[i]  = edc;
      ecc_f[i]      = (uint8_t)f;
      ecc_b[i ^ f]  = (uint8_t)i;
   }
}

static void ecc_block(const uint8_t *src, unsigned major_count,
      unsigned minor_count, unsigned major_mult, unsigned minor_inc,
      uint8_t *dest)
{
   unsigned size = major_count * minor_count;
   unsigned major, minor;
   for (major = 0; major < major_count; major++)
   {
      unsigned index = (major >> 1) * major_mult + (major & 1);
      uint8_t a      = 0;
      uint8_t b      = 0;
      for (minor = 0; minor < minor_count; minor++)
      {
         uint8_t t = src[index];
         index    += minor_inc;
         if (index >= size)
            index -= size;
         a ^= t;
         b ^= t;
         a  = ecc_f[a];
      }
      a                         = ecc_b[ecc_f[a] ^ b];
      dest[major]               = a;
      dest[major + major_count] = a ^ b;
   }
}

static void put_sector(FILE *f, unsigned lba, const uint8_t *data)
{
   static uint8_t raw[SECTOR];
   uint8_t address[4];
   uint32_t edc = 0;
   unsigned a   = lba + 150;
   unsigned i;

   if (!edc_table[1])
      ecc_tables();
   memset(raw, 0, sizeof(raw));
   memset(raw + 1, 0xFF, 10);
   raw[12] = (uint8_t)(((a / 75 / 60) / 10) << 4 | ((a / 75 / 60) % 10));
   raw[13] = (uint8_t)((((a / 75) % 60) / 10) << 4 | (((a / 75) % 60) % 10));
   raw[14] = (uint8_t)(((a % 75) / 10) << 4 | ((a % 75) % 10));
   raw[15] = 2;
   if (data)
      memcpy(raw + 24, data, 2048);
   for (i = 16; i < 2072; i++)
      edc = (edc >> 8) ^ edc_table[(edc ^ raw[i]) & 0xFF];
   raw[2072] = (uint8_t)edc;
   raw[2073] = (uint8_t)(edc >> 8);
   raw[2074] = (uint8_t)(edc >> 16);
   raw[2075] = (uint8_t)(edc >> 24);
   /* Mode 2's parity is worked out with the address clear */
   memcpy(address, raw + 12, 4);
   memset(raw + 12, 0, 4);
   ecc_block(raw + 12, 86, 24, 2, 86, raw + 2076);
   ecc_block(raw + 12, 52, 43, 86, 88, raw + 2248);
   memcpy(raw + 12, address, 4);
   fwrite(raw, 1, SECTOR, f);
}

static void dir_record(uint8_t *d, const char *name, unsigned name_len,
      unsigned lba, unsigned size, int dir)
{
   unsigned len = 33 + name_len + !(name_len & 1);
   memset(d, 0, len);
   d[0]  = (uint8_t)len;
   d[2]  = (uint8_t)lba;
   d[9]  = (uint8_t)lba;
   d[10] = (uint8_t)size;
   d[11] = (uint8_t)(size >> 8);
   d[16] = (uint8_t)(size >> 8);
   d[17] = (uint8_t)size;
   d[25] = dir ? 2 : 0;
   d[28] = 1;
   d[31] = 1;
   d[32] = (uint8_t)name_len;
   memcpy(d + 33, name, name_len);
}

/* A disc: a volume whose root has SYSTEM.CNF, with boot as its BOOT line's
 * value. No file of that name need be there for the core to know the disc */
static int write_disc(const char *base, const char *boot)
{
   static uint8_t s[2048];
   char path[256];
   char cnf[128];
   FILE *f;
   unsigned i;

   sprintf(path, "%s.cue", base);
   f = fopen(path, "wb");
   if (!f)
      return 0;
   fprintf(f, "FILE \"%s.bin\" BINARY\n  TRACK 01 MODE2/2352\n"
         "    INDEX 01 00:00:00\n", base);
   fclose(f);

   sprintf(path, "%s.bin", base);
   f = fopen(path, "wb");
   if (!f)
      return 0;
   for (i = 0; i < 16; i++)
      put_sector(f, i, NULL);
   /* the primary volume descriptor, its root at 18; the terminator */
   memset(s, 0, sizeof(s));
   s[0] = 1;
   memcpy(s + 1, "CD001", 5);
   s[6] = 1;
   dir_record(s + 156, "\0", 1, 18, 2048, 1);
   put_sector(f, 16, s);
   memset(s, 0, sizeof(s));
   s[0] = 0xFF;
   memcpy(s + 1, "CD001", 5);
   put_sector(f, 17, s);
   /* the root: itself, its parent, SYSTEM.CNF at 19 */
   sprintf(cnf, "BOOT = %s\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n",
         boot);
   memset(s, 0, sizeof(s));
   dir_record(s, "\0", 1, 18, 2048, 1);
   dir_record(s + 34, "\1", 1, 18, 2048, 1);
   dir_record(s + 68, "SYSTEM.CNF;1", 12, 19, (unsigned)strlen(cnf), 0);
   put_sector(f, 18, s);
   memset(s, 0, sizeof(s));
   memcpy(s, cnf, strlen(cnf));
   put_sector(f, 19, s);
   for (i = 20; i < 400; i++)
      put_sector(f, i, NULL);
   fclose(f);
   return 1;
}

struct core
{
   void (*set_environment)(retro_environment_t);
   void (*set_video_refresh)(retro_video_refresh_t);
   void (*set_audio_sample)(retro_audio_sample_t);
   void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
   void (*set_input_poll)(retro_input_poll_t);
   void (*set_input_state)(retro_input_state_t);
   void (*init)(void);
   void (*deinit)(void);
   bool (*load_game)(const struct retro_game_info *);
   void (*unload_game)(void);
   void (*run)(void);
   void (*get_system_av_info)(struct retro_system_av_info *);
   void *(*get_memory_data)(unsigned);
   size_t (*serialize_size)(void);
   bool (*serialize)(void *, size_t);
   bool (*unserialize)(const void *, size_t);
   void (*cheat_set)(unsigned, bool, const char *);
   void (*cheat_reset)(void);
};

/* The frontend: the patch's option as value says, everything else at its
 * default; what the core set its options to, and the frame rate it gave */
static const char *opt_key;
static const char *opt_value;
/* a setting of the game's first patch that is on: the paths that know free
 * code run with one selected, the console's own with every patch off */
static const char *lane_on;
/* one more option, for the CPU's dynarec */
#define PIC_NONE 0xFFFFFFFFu
/* What host_video saw of the last frame: the colour at its centre, how
 * many of its pixels have it and a number for all of them; PIC_NONE for a
 * frame repeated */
static uint32_t pic_colour;
static unsigned long pic_pixels;
static uint32_t pic_hash;
/* the rows from a fifth to three fifths of the picture's height (the
 * battle's 3D, clear of its menu): their hash, and their pixels that
 * are nearly white */
static uint32_t pic_mid_hash;
static unsigned pic_mid_white;
/* and how many of its pixels are black (each channel below 0x10) */
static unsigned long pic_black;
static unsigned long pic_area;
static int can_dupe;
/* what GET_SAVESTATE_CONTEXT answers; -1: not answered */
static int state_context = -1;

/* More options of the core's, for the picture test */
#define PIC_OPTS 4
static const char *pic_opt_key[PIC_OPTS];
static const char *pic_opt_value[PIC_OPTS];

static const char *extra_key;
static const char *extra_value;
/* PGXP's mode, NULL for the core's own */
static const char *pgxp_mode;
/* a frontend that takes states of a size the core gives, as RetroArch */
static int variable_size;
static bool opt_updated;
static int saw_category;
static int saw_option;
static double fps_now;
static float aspect_now;
static unsigned video_height;
static double sample_rate_now;
static unsigned long audio_frames;
/* The CPU clock option's value, NULL for none */
static const char *cpu_scale;
/* The 8 MiB RAM option's value, NULL for the console's 2 MiB */
static const char *pm_test_ram_8mb;
/* Widescreen (Hint)'s value, NULL for off: a widescreen patch set to
 * Auto is in only with it */
static const char *pm_test_ws_hint;
#ifdef HAVE_HW
#define OPT_CPU_FREQ_SCALE "beetle_psx_hw_cpu_freq_scale"
#define OPT_CPU_DYNAREC    "beetle_psx_hw_cpu_dynarec"
#define OPT_LANE_TIME      "beetle_psx_hw_patch_lane_time"
#define OPT_LANE_HOOK      "beetle_psx_hw_patch_lane_hook"
#define OPT_PGXP_MODE      "beetle_psx_hw_pgxp_mode"
#define OPT_INTERNAL_RES   "beetle_psx_hw_internal_resolution"
#define OPT_GPU_THREAD     "beetle_psx_hw_gpu_thread"
#define OPT_FRAME_DUPING   "beetle_psx_hw_frame_duping"
#define OPT_ENABLE_8MB_RAM "beetle_psx_hw_enable_8mb_ram"
#define OPT_WS_HINT        "beetle_psx_hw_widescreen_hint"
#define OPT_FF7_FPS        "beetle_psx_hw_patch_scus94163_fps"
#define OPT_FF7_GFX        "beetle_psx_hw_patch_scus94163_gfx"
#define OPT_FPS_TYPE       "beetle_psx_hw_patch_fps_type"
#else
#define OPT_CPU_FREQ_SCALE "beetle_psx_cpu_freq_scale"
#define OPT_CPU_DYNAREC    "beetle_psx_cpu_dynarec"
#define OPT_LANE_TIME      "beetle_psx_patch_lane_time"
#define OPT_LANE_HOOK      "beetle_psx_patch_lane_hook"
#define OPT_PGXP_MODE      "beetle_psx_pgxp_mode"
#define OPT_INTERNAL_RES   "beetle_psx_internal_resolution"
#define OPT_GPU_THREAD     "beetle_psx_gpu_thread"
#define OPT_FRAME_DUPING   "beetle_psx_frame_duping"
#define OPT_ENABLE_8MB_RAM "beetle_psx_enable_8mb_ram"
#define OPT_WS_HINT        "beetle_psx_widescreen_hint"
#define OPT_FF7_FPS        "beetle_psx_patch_scus94163_fps"
#define OPT_FF7_GFX        "beetle_psx_patch_scus94163_gfx"
#define OPT_FPS_TYPE       "beetle_psx_patch_fps_type"
#endif
/* every patch's option starts at the patch's default */
static int defaults_ok;
static const patch_manager_game_t *opt_game;

static void scan_options(const struct retro_core_options_v2 *o)
{
   const struct retro_core_option_v2_category *c;
   const struct retro_core_option_v2_definition *d;

   saw_category = 0;
   saw_option   = 0;
   defaults_ok  = 1;
   if (!o)
      return;
   for (d = o->definitions; d && d->key; d++)
   {
      unsigned n;
      for (n = 0; opt_game && n < opt_game->num_patches; n++)
      {
         const patch_manager_patch_t *p = &opt_game->patches[n];
         const char *want = p->default_value ? p->default_value : "disabled";
         if (!strcmp(d->key, p->key)
               && (!d->default_value || strcmp(d->default_value, want)))
            defaults_ok = 0;
      }
   }
   for (c = o->categories; c && c->key; c++)
      if (!strcmp(c->key, "patch_manager"))
         saw_category = 1;
   for (d = o->definitions; d && d->key; d++)
      if (opt_key && !strcmp(d->key, opt_key) && d->category_key
            && !strcmp(d->category_key, "patch_manager"))
      {
         saw_option = 1;
         if (strstr(d->key, "_patch_cmr2_distance"))
            check(d->values[0].value && !strcmp(d->values[0].value, "disabled")
                  && d->values[0].label && !strcmp(d->values[0].label, "OFF")
                  && d->values[1].value && !strcmp(d->values[1].value, "enabled")
                  && d->values[1].label && !strcmp(d->values[1].label, "ON")
                  && !d->values[2].value,
                  "Extended Draw Distance offers only OFF and ON");
         if (opt_game && spyro_frame_user(opt_game->patches))
         {
            const patch_manager_patch_t *p = patch_named(opt_game, d->key);
            unsigned j;
            check(p != NULL, "the Spyro option belongs to this game");
            if (!p)
               continue;
            check(d->values[0].value && !strcmp(d->values[0].value, "disabled")
                  && d->values[0].label && !strcmp(d->values[0].label, "OFF"),
                  "Spyro offers OFF first");
            for (j = 0; j < p->num_values; j++)
               check(d->values[j + 1].value && d->values[j + 1].label
                     && !strcmp(d->values[j + 1].value, p->values[j].value)
                     && !strcmp(d->values[j + 1].label, p->values[j].label),
                     "the frontend offers each Spyro setting");
            check(!d->values[j + 1].value, "no extra Spyro settings");
         }
      }
}

/* the turns the core says it passed, as a game is unloaded */
static unsigned long turns_passed;
/* the times the core said its dynarec stopped at a bad load or store */
static unsigned long dynarec_faults;

static void RETRO_CALLCONV host_log(enum retro_log_level level,
      const char *fmt, ...)
{
   (void)level;
   if (fmt && strstr(fmt, "Segfault at cycle"))
      dynarec_faults++;
   if (fmt && strstr(fmt, "turns of waiting loops"))
   {
      va_list ap;
      va_start(ap, fmt);
      turns_passed = va_arg(ap, unsigned long);
      va_end(ap);
   }
}

static bool RETRO_CALLCONV host_env(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = host_log;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = ".";
         return true;
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
         *(unsigned *)data = 2;
         return true;
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
         scan_options((const struct retro_core_options_v2 *)data);
         return true;
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
         scan_options(((const struct retro_core_options_v2_intl *)data)->us);
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = NULL;
         if (var->key && opt_key && opt_value && !strcmp(var->key, opt_key))
         {
            var->value = opt_value;
            return true;
         }
         if (var->key && extra_key && extra_value
               && !strcmp(var->key, extra_key))
         {
            var->value = extra_value;
            return true;
         }
         if (var->key && pgxp_mode && !strcmp(var->key, OPT_PGXP_MODE))
         {
            var->value = pgxp_mode;
            return true;
         }
         if (var->key)
         {
            unsigned i;
            for (i = 0; i < PIC_OPTS; i++)
               if (pic_opt_key[i] && !strcmp(var->key, pic_opt_key[i]))
               {
                  var->value = pic_opt_value[i];
                  return true;
               }
         }
         if (var->key && pm_test_ram_8mb
               && !strcmp(var->key, OPT_ENABLE_8MB_RAM))
         {
            var->value = pm_test_ram_8mb;
            return true;
         }
         if (var->key && pm_test_ws_hint
               && !strcmp(var->key, OPT_WS_HINT))
         {
            var->value = pm_test_ws_hint;
            return true;
         }
         if (var->key && cpu_scale
               && !strcmp(var->key, OPT_CPU_FREQ_SCALE))
         {
            var->value = cpu_scale;
            return true;
         }
         return false;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = opt_updated;
         opt_updated   = false;
         return true;
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         aspect_now = ((const struct retro_system_av_info *)data)->geometry.aspect_ratio;
         fps_now = ((const struct retro_system_av_info *)data)->timing.fps;
         sample_rate_now =
            ((const struct retro_system_av_info *)data)->timing.sample_rate;
         return true;
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
         aspect_now = ((const struct retro_game_geometry *)data)->aspect_ratio;
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = can_dupe != 0;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (state_context < 0)
            return false;
         *(int *)data = state_context;
         return true;
      case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
         if (!variable_size)
            return false;
         *(uint64_t *)data |= RETRO_SERIALIZATION_QUIRK_FRONT_VARIABLE_SIZE;
         return true;
   }
   return false;
}

/* The last pictures that were new, while pic_back_on: how many blocks of
 * 16 by 16 of the newest are nearer the picture two before it than either
 * is to the one between them. A thing that moves on does not come back; a
 * picture out of its order, or drawn in part, is nearly all blocks that
 * do. A picture that differs from the one before in pic_back_same pixels
 * or fewer is not new */
#define PIC_BACK_W 384u
#define PIC_BACK_H 240u
static int pic_back_on;
static unsigned pic_back_n, pic_back_new, pic_back_blocks, pic_back_same;
static unsigned pic_back_rows = PIC_BACK_H;   /* looked at */
static uint8_t pic_back[3][PIC_BACK_H][PIC_BACK_W][3];

static unsigned pic_block(uint8_t (*a)[PIC_BACK_W][3],
      uint8_t (*b)[PIC_BACK_W][3], unsigned x, unsigned y)
{
   unsigned i, j, k, sum = 0;
   for (j = y; j < y + 16; j++)
      for (i = x; i < x + 16; i++)
         for (k = 0; k < 3; k++)
            sum += a[j][i][k] > b[j][i][k] ? a[j][i][k] - b[j][i][k]
               : b[j][i][k] - a[j][i][k];
   return sum;
}

/* new pictures less than six presents after the one before (the first not
 * counted: where the count begins is by chance) */
static unsigned pic_back_quick;

static void pic_back_add(const uint8_t *d, unsigned w, unsigned h, size_t p)
{
   static uint8_t now[PIC_BACK_H][PIC_BACK_W][3];
   static unsigned since;
   unsigned x, y, n = 0;

   memset(now, 0, sizeof(now));
   for (y = 0; y < h && y < pic_back_rows; y++)
      for (x = 0; x < w && x < PIC_BACK_W; x++)
         memcpy(now[y][x], d + y * p + x * 4, 3);
   for (y = 0; y < PIC_BACK_H; y++)
      for (x = 0; x < PIC_BACK_W; x++)
         if (memcmp(now[y][x], pic_back[0][y][x], 3))
            n++;
   since = pic_back_n ? since + 1 : 0;
   if (pic_back_n && n <= pic_back_same)
      return;
   if (!pic_back_n)
      pic_back_quick = 0;
   else if (pic_back_n > 1 && since < 6)
      pic_back_quick++;
   since = 0;
   memmove(pic_back[1], pic_back[0], 2 * sizeof(pic_back[0]));
   memcpy(pic_back[0], now, sizeof(now));
   pic_back_n++;
   pic_back_new++;
   if (pic_back_n < 3)
      return;
   for (y = 0; y < PIC_BACK_H; y += 16)
      for (x = 0; x < PIC_BACK_W; x += 16)
      {
         unsigned a = pic_block(pic_back[0], pic_back[1], x, y);
         unsigned b = pic_block(pic_back[1], pic_back[2], x, y);
         unsigned c = pic_block(pic_back[0], pic_back[2], x, y);
         unsigned least = a < b ? a : b;
         if (least > 12u * 256u && c * 3u < least)
            pic_back_blocks++;
      }
}

/* The last PIC_NEAR * 2 + 1 pictures' upper part (the battle's 3D), while
 * pic_glare_on: of the middle one, how many pixels are brighter than in
 * the picture PIC_NEAR before and in the one PIC_NEAR after it, where most
 * of the picture stands still between those two. At 120 they are the
 * battle's frames, or as far between them: a thing between two frames is
 * not brighter than in both, but one stretched across others is */
#define PIC_NEAR    8u
#define PIC_GLARE_H 155u
static int pic_glare_on;
static unsigned pic_glare_n, pic_glare_most, pic_glare_seen, pic_glare_over;

static void pic_glare_add(const uint8_t *d, unsigned w, unsigned h, size_t p)
{
   static uint16_t ring[PIC_NEAR * 2 + 1][PIC_GLARE_H][PIC_BACK_W];
   static uint32_t whole[PIC_NEAR * 2 + 1][PIC_GLARE_H][PIC_BACK_W];
   const unsigned size = PIC_NEAR * 2 + 1, at = pic_glare_n % size;
   unsigned x, y, moved = 0, n = 0, a, m;
   for (y = 0; y < PIC_GLARE_H; y++)
      for (x = 0; x < PIC_BACK_W; x++)
      {
         uint32_t v = 0;
         if (y < h && x < w)
            memcpy(&v, d + y * p + x * 4, 4);
         v &= 0xFFFFFFu;
         whole[at][y][x] = v;
         ring[at][y][x]  = (uint16_t)((v & 0xFF) + ((v >> 8) & 0xFF)
               + (v >> 16));
      }
   pic_glare_n++;
   if (pic_glare_n < size)
      return;
   a = pic_glare_n % size;            /* the oldest; the newest is at */
   m = (a + PIC_NEAR) % size;
   for (y = 0; y < PIC_GLARE_H; y++)
      for (x = 0; x < PIC_BACK_W; x++)
      {
         unsigned most = ring[a][y][x] > ring[at][y][x] ? ring[a][y][x]
            : ring[at][y][x];
         if (whole[a][y][x] != whole[at][y][x])
            moved++;
         if (ring[m][y][x] > most + 60u)
            n++;
      }
   if (moved > PIC_GLARE_H * PIC_BACK_W / 2)
      return;
   pic_glare_seen++;
   if (n > 2500)
      pic_glare_over++;
   if (n > pic_glare_most)
      pic_glare_most = n;
}

/* The sharp edges a picture has more than either of the ones PIC_NEAR
 * before and after it (what is torn has many), and how far all of it goes
 * from picture to picture in PIC_NEAR of them, in thousands: what turns
 * right round goes far and ends near */
#define PIC_WAYS 64u
static unsigned pic_edge_on, pic_edge_n, pic_edge_most, pic_edge_over,
                pic_way_most;
static unsigned pic_ways[PIC_WAYS];   /* the last pictures', each */

static void pic_edge_add(const uint8_t *d, unsigned w, unsigned h, size_t p)
{
   static uint16_t was[PIC_GLARE_H][PIC_BACK_W];
   static unsigned edges[PIC_NEAR * 2 + 1], ways[PIC_NEAR];
   const unsigned size = PIC_NEAR * 2 + 1;
   unsigned x, y, e = 0, way = 0;
   for (y = 0; y < PIC_GLARE_H; y++)
   {
      unsigned left = 0;
      for (x = 0; x < PIC_BACK_W; x++)
      {
         uint32_t v = 0;
         unsigned l;
         if (y < h && x < w)
            memcpy(&v, d + y * p + x * 4, 4);
         l = (v & 0xFF) + ((v >> 8) & 0xFF) + ((v >> 16) & 0xFF);
         if (x && (l > left ? l - left : left - l) > 50)
            e++;
         way += l > was[y][x] ? l - was[y][x] : was[y][x] - l;
         was[y][x] = (uint16_t)l;
         left      = l;
      }
   }
   edges[pic_edge_n % size]    = e;
   ways[pic_edge_n % PIC_NEAR] = way / 1000;
   pic_ways[pic_edge_n % PIC_WAYS] = way / 1000;
   pic_edge_n++;
   if (pic_edge_n < size)
      return;
   {
      unsigned a = edges[pic_edge_n % size],
               m = edges[(pic_edge_n + PIC_NEAR) % size];
      if (a > e)
         e = a;
      if (m > e && m - e > 400)
         pic_edge_over++;
      if (m > e && m - e > pic_edge_most)
         pic_edge_most = m - e;
   }
   for (x = way = 0; x < PIC_NEAR; x++)
      way += ways[x];
   if (way > pic_way_most)
      pic_way_most = way;
}

/* The pictures of a run as blocks of 16 by 16, each the sum of its light, to
 * be held against another run's: two of them, PIC_RUN presents long */
#define PIC_RUN    400u
#define PIC_RUN_W  20u
#define PIC_RUN_H  13u
static int pic_run_on;            /* 1 or 2: the run being kept */
static unsigned pic_run_n;
static uint32_t pic_run[2][PIC_RUN][PIC_RUN_H][PIC_RUN_W];

static void pic_run_add(const uint8_t *d, unsigned w, unsigned h, size_t p)
{
   unsigned x, y, k;
   if (pic_run_n >= PIC_RUN)
      return;
   memset(pic_run[pic_run_on - 1][pic_run_n], 0, sizeof(pic_run[0][0]));
   for (y = 8; y < h && y < 8 + PIC_RUN_H * 16; y++)
      for (x = 16; x < w && x < 16 + PIC_RUN_W * 16; x++)
         for (k = 0; k < 3; k++)
            pic_run[pic_run_on - 1][pic_run_n][(y - 8) / 16][(x - 16) / 16]
               += d[y * p + x * 4 + k];
   pic_run_n++;
}

/* How far, a pixel's colour of 765, the second run's picture i has a block
 * outside of what is round it in the first run's pictures i and before */
static unsigned pic_run_out(unsigned i, unsigned before)
{
   unsigned most = 0, x, y, k, u, v;
   for (y = 0; y < PIC_RUN_H; y++)
      for (x = 0; x < PIC_RUN_W; x++)
      {
         uint32_t lo = ~0u, hi = 0, at = pic_run[1][i][y][x];
         for (k = 0; k < 2; k++)
            for (v = y ? y - 1 : 0; v <= y + 1 && v < PIC_RUN_H; v++)
               for (u = x ? x - 1 : 0; u <= x + 1 && u < PIC_RUN_W; u++)
               {
                  uint32_t a = pic_run[0][k ? before : i][v][u];
                  if (a < lo)
                     lo = a;
                  if (a > hi)
                     hi = a;
               }
         if (at < lo && (lo - at) / 256 > most)
            most = (lo - at) / 256;
         if (at > hi && (at - hi) / 256 > most)
            most = (at - hi) / 256;
      }
   return most;
}

/* A strip of the last two pictures, to tell how far one slid sideways */
#define PIC_STRIP_W 160
#define PIC_STRIP_H 24
static int pic_strip_on;
static uint8_t pic_strip[2][PIC_STRIP_H][PIC_STRIP_W];

static void pic_strip_add(const uint8_t *d, unsigned w, unsigned h, size_t p)
{
   unsigned y;
   if (w < PIC_STRIP_W * 2 || h < PIC_STRIP_H * 4)
      return;
   memcpy(pic_strip[0], pic_strip[1], sizeof(pic_strip[0]));
   for (y = 0; y < PIC_STRIP_H; y++)
   {
      const uint8_t *row = d + (h / 4 + y) * p + (w - PIC_STRIP_W) / 2 * 4u;
      unsigned x;
      for (x = 0; x < PIC_STRIP_W; x++)
         pic_strip[1][y][x] = row[x * 4u + 1u];
   }
}

/* pixels to the right, 4 at the most; 0 for none */
static int pic_strip_slid(void)
{
   unsigned long least = ~0ul;
   int by = 0, k;
   for (k = 0; k < 9; k++)
   {
      const int on = k & 1 ? (k + 1) / 2 : -(k / 2);
      unsigned long off = 0;
      int x, y;
      for (y = 0; y < PIC_STRIP_H; y++)
         for (x = 4; x < PIC_STRIP_W - 4; x++)
         {
            const int a = pic_strip[0][y][x - on], b = pic_strip[1][y][x];
            off += (unsigned long)(a > b ? a - b : b - a);
         }
      if (off < least)
      {
         least = off;
         by    = on;
      }
   }
   return by;
}

static void RETRO_CALLCONV host_video(const void *d, unsigned w, unsigned h,
      size_t p)
{
   if (pic_strip_on && d && w && h)
      pic_strip_add((const uint8_t *)d, w, h, p);
   if (pic_run_on && d && w && h)
      pic_run_add((const uint8_t *)d, w, h, p);
   if (pic_glare_on && d && w && h)
      pic_glare_add((const uint8_t *)d, w, h, p);
   if (pic_edge_on && d && w && h)
      pic_edge_add((const uint8_t *)d, w, h, p);
   if (pic_back_on && d && w && h)
      pic_back_add((const uint8_t *)d, w, h, p);
   video_height = h;
   pic_colour = PIC_NONE;
   pic_pixels = 0;
   pic_hash   = 0;
   pic_mid_hash  = 0;
   pic_mid_white = 0;
   pic_black  = 0;
   pic_area   = (unsigned long)w * h;
   if (d && w && h)
   {
      const uint8_t *row = (const uint8_t *)d;
      unsigned x, y;
      uint32_t px;
      memcpy(&pic_colour, row + (size_t)(h / 2) * p + (size_t)(w / 2) * 4, 4);
      pic_colour &= 0xFFFFFFu;
      pic_hash    = 2166136261u ^ w ^ (h << 16);
      for (y = 0; y < h; y++, row += p)
         for (x = 0; x < w; x++)
         {
            memcpy(&px, row + (size_t)x * 4, 4);
            px &= 0xFFFFFFu;
            if (px == pic_colour)
               pic_pixels++;
            if (!(px & 0xF0F0F0u))
               pic_black++;
            pic_hash = (pic_hash ^ px) * 16777619u;
            if (y >= h / 5 && y < h * 3 / 5)
            {
               pic_mid_hash = (pic_mid_hash ^ px) * 16777619u;
               if ((px & 0xF0F0F0u) == 0xF0F0F0u)
                  pic_mid_white++;
            }
         }
   }
}

static void RETRO_CALLCONV host_audio(int16_t l, int16_t r)
{
   (void)l; (void)r;
   audio_frames++;
}

static size_t RETRO_CALLCONV host_audio_batch(const int16_t *d, size_t n)
{
   (void)d;
   audio_frames += (unsigned long)n;
   return n;
}

static void RETRO_CALLCONV host_poll(void) { }

/* the first pad's buttons, one bit per RETRO_DEVICE_ID_JOYPAD_* */
static unsigned host_pad;

static int16_t RETRO_CALLCONV host_input(unsigned a, unsigned b, unsigned c,
      unsigned d)
{
   (void)c;
   return (int16_t)(a == 0 && b == RETRO_DEVICE_JOYPAD && d < 16
         ? (host_pad >> d) & 1u : 0);
}

static int core_syms(core_handle_t h, struct core *c)
{
#define SYM(field, name) \
   do { \
      core_proc_t s = CORE_SYM(h, name); \
      if (!s) { printf("FAIL: the core has no %s\n", name); return 0; } \
      memcpy(&c->field, &s, sizeof(s)); \
   } while (0)
   SYM(set_environment,        "retro_set_environment");
   SYM(set_video_refresh,      "retro_set_video_refresh");
   SYM(set_audio_sample,       "retro_set_audio_sample");
   SYM(set_audio_sample_batch, "retro_set_audio_sample_batch");
   SYM(set_input_poll,         "retro_set_input_poll");
   SYM(set_input_state,        "retro_set_input_state");
   SYM(init,                   "retro_init");
   SYM(deinit,                 "retro_deinit");
   SYM(load_game,              "retro_load_game");
   SYM(unload_game,            "retro_unload_game");
   SYM(run,                    "retro_run");
   SYM(get_system_av_info,     "retro_get_system_av_info");
   SYM(get_memory_data,        "retro_get_memory_data");
   SYM(serialize_size,         "retro_serialize_size");
   SYM(serialize,              "retro_serialize");
   SYM(unserialize,            "retro_unserialize");
   SYM(cheat_set,              "retro_cheat_set");
   SYM(cheat_reset,            "retro_cheat_reset");
#undef SYM
   return 1;
}

static int load(struct core *c, const char *cue)
{
   struct retro_game_info info;
   struct retro_system_av_info av;

   c->set_environment(host_env);
   c->set_video_refresh(host_video);
   c->set_audio_sample(host_audio);
   c->set_audio_sample_batch(host_audio_batch);
   c->set_input_poll(host_poll);
   c->set_input_state(host_input);
   c->init();
   memset(&info, 0, sizeof(info));
   info.path = cue;
   if (!c->load_game(&info))
   {
      printf("FAIL: the core does not load %s\n", cue);
      c->deinit();
      return 0;
   }
   c->get_system_av_info(&av);
   aspect_now      = av.geometry.aspect_ratio;
   fps_now         = av.timing.fps;
   sample_rate_now = av.timing.sample_rate;
   return 1;
}

static void unload(struct core *c)
{
   c->unload_game();
   c->deinit();
}

/* frames run, past the console's first ones after power on, and the sound
 * frames a second they made at the rate given */
static double sound_rate(struct core *c, unsigned frames)
{
   unsigned i;
   for (i = 0; i < 30; i++)
      c->run();
   audio_frames = 0;
   for (i = 0; i < frames; i++)
      c->run();
   return (double)audio_frames * fps_now / frames;
}

/* pmem from the core's: the "data" entry of a savestate's PMEMD section
 * (mednafen/state.c: a 32-byte header; sections of a 32-byte name and a
 * size; entries of a length-prefixed name, a size and the bytes) */
static int core_pmem(struct core *c)
{
   size_t size = c->serialize_size(), at = 32;
   uint8_t *st = (uint8_t *)malloc(size ? size : 1);
   int found   = 0;

   if (!unit_pmem)
      unit_pmem = (uint8_t *)calloc(1, PATCH_MANAGER_MEM_SIZE);
   if (!unit_pmem)
   {
      free(st);
      return 0;
   }
   memset(unit_pmem, 0, PATCH_MANAGER_MEM_SIZE);
   if (!st || !c->serialize(st, size))
   {
      free(st);
      return 0;
   }
   while (at + 36 <= size && !found)
   {
      uint32_t len = rd32le(st + at + 32);
      size_t   e   = at + 36, end = at + 36 + len;
      if (end > size || !st[at])
         break;
      if (!strcmp((const char *)st + at, "PMEMD"))
         while (e < end)
         {
            unsigned n   = st[e];
            uint32_t bytes = rd32le(st + e + 1 + n);
            if (n == 4 && !memcmp(st + e + 1, "data", 4)
                  && bytes <= PATCH_MANAGER_MEM_SIZE)
            {
               memcpy(unit_pmem, st + e + 5 + n, bytes);
               found = 1;
            }
            e += 5 + n + bytes;
         }
      at = end;
   }
   free(st);
   return found;
}

static int about(double a, double b)
{
   double d = a - b;
   return d < b * 0.01 && d > -b * 0.01;
}

/* The BIOS image's program, from the console's reset vector: a loop that
 * writes PATCH_MANAGER_IDLE_PORT and counts its turns in the word at
 * IDLE_COUNT, and calls the routine whose address is in the word at
 * IDLE_HOOK while that is not zero */
#define IDLE_COUNT 0x400u
#define IDLE_HOOK  0x404u
#define HOOK_DONE  0x408u
#define HOOK_CALLS 0x40Cu
#define HOOK_CODE  0x800u
#define HOOK_STACK 0x2000u
static const uint32_t idle_loop[] = {
   0x3C080000u | (PATCH_MANAGER_IDLE_PORT >> 16),     /* lui   $t0, port  */
   0x35080000u | (PATCH_MANAGER_IDLE_PORT & 0xFFFFu), /* ori   $t0, port  */
   0x3C098000u,                                       /* lui   $t1, 0x8000 */
   0xAD000000u,                                       /* sw    $0, ($t0)  */
   0x8D2A0000u | IDLE_COUNT,                          /* lw    $t2, ($t1) */
   0x8D2B0000u | IDLE_HOOK,                           /* lw    $t3, ($t1) */
   0x254A0001u,                                       /* addiu $t2, 1     */
   0x1160FFFBu,                                       /* beqz  $t3, the sw */
   0xAD2A0000u | IDLE_COUNT,                          /* sw    $t2, ($t1) */
   0x0160F809u,                                       /* jalr  $t3        */
   0x00000000u,                                       /* nop              */
   0x0BF00000u,                                       /* j     the start  */
   0x00000000u                                        /* nop              */
};

/* A call of the game's loop that a patch leaves to the first loop of a
 * tick: where the loop makes it, the routine it calls, and where in the
 * patch's state the count of the tick's loops is, zero on the first */
struct tick_call
{
   const char *serial;
   uint32_t site;
   uint32_t routine;
   uint32_t loop_word;
};

static const struct tick_call tick_calls[] = {
   /* the routine that brings in rows of texture, as far as the view has
    * come since the handler last looked: started again by a loop that
    * has no handler, it loses its place */
   {"SCUS-94300", 0x80011C4Cu, 0x80037A40u, 4}
};

#define JAL_WORD(a) (0x0C000000u | (((a) & 0x0FFFFFFFu) >> 2))

/* Does the patch replace the word at site: the call is that patch's */
static int writes_at(const patch_manager_patch_t *p, uint32_t site)
{
   unsigned i;
   for (i = 0; i < p->num_writes; i++)
      if (p->writes[i].address == site)
         return 1;
   return 0;
}

/* Runs the patch's entry point for that call on the console, on a loop
 * that is not a tick's first and then on one that is, with a routine
 * that counts its calls where the game's is. The calls counted, or -1
 * where the patch does not replace the call or the console did not get
 * through */
static int tick_call_count(struct core *c, uint8_t *ram,
      const patch_manager_patch_t *p, const struct tick_call *t)
{
   uint32_t entry = 0;
   uint32_t state = p->state_address + t->loop_word;
   uint32_t a     = HOOK_CODE;
   unsigned i;

   for (i = 0; i < p->num_writes; i++)
      if (p->writes[i].address == t->site
            && (p->writes[i].value >> 26) == 3)
         entry = 0x80000000u | ((p->writes[i].value & 0x03FFFFFFu) << 2);
   if (entry < p->code_address
         || entry >= p->code_address + 4 * p->code_words)
      return -1;

   /* the routine: count, and back */
   wr32(ram, t->routine + 0x00, 0x3C098000u);              /* lui $t1, 0x8000 */
   wr32(ram, t->routine + 0x04, 0x8D280000u | HOOK_CALLS); /* lw $t0, ($t1) */
   wr32(ram, t->routine + 0x08, 0x00000000u);
   wr32(ram, t->routine + 0x0C, 0x25080001u);              /* addiu $t0, 1 */
   wr32(ram, t->routine + 0x10, 0x03E00008u);              /* jr $ra */
   wr32(ram, t->routine + 0x14, 0xAD280000u | HOOK_CALLS); /* sw $t0, ($t1) */

   /* the hook: a stack, the entry point on a later loop of a tick, then
    * on its first; the hook off and the word that says so */
#define EMIT(w) do { wr32(ram, a, (w)); a += 4; } while (0)
   EMIT(0x3C1D8000u);                              /* lui $sp, 0x8000 */
   EMIT(0x37BD0000u | HOOK_STACK);                 /* ori $sp, stack */
   EMIT(0x27BDFFE0u);                              /* addiu $sp, -32 */
   EMIT(0xAFBF001Cu);                              /* sw $ra, 28($sp) */
   EMIT(0x3C100000u | (state >> 16));              /* lui $s0, state */
   EMIT(0x36100000u | (state & 0xFFFFu));          /* ori $s0, state */
   EMIT(0x34080001u);                              /* ori $t0, $0, 1 */
   EMIT(JAL_WORD(entry));
   EMIT(0xAE080000u);                              /* sw $t0, ($s0) */
   EMIT(JAL_WORD(entry));
   EMIT(0xAE000000u);                              /* sw $0, ($s0) */
   EMIT(0x3C098000u);                              /* lui $t1, 0x8000 */
   EMIT(0xAD200000u | IDLE_HOOK);                  /* sw $0, hook */
   EMIT(0x34080001u);                              /* ori $t0, $0, 1 */
   EMIT(0xAD280000u | HOOK_DONE);                  /* sw $t0, done */
   EMIT(0x8FBF001Cu);                              /* lw $ra, 28($sp) */
   EMIT(0x00000000u);
   EMIT(0x03E00008u);                              /* jr $ra */
   EMIT(0x27BD0020u);                              /* addiu $sp, 32 */
#undef EMIT
   wr32(ram, HOOK_CALLS, 0);
   wr32(ram, HOOK_DONE, 0);
   wr32(ram, IDLE_HOOK, 0x80000000u | HOOK_CODE);
   for (i = 0; i < 4 && !rd32(ram, HOOK_DONE); i++)
      c->run();
   wr32(ram, IDLE_HOOK, 0);
   if (!rd32(ram, HOOK_DONE))
      return -1;
   return (int)rd32(ram, HOOK_CALLS);
}

/* The loop's turns in ten frames */
static uint32_t idle_turns(struct core *c)
{
   const uint8_t *ram = (const uint8_t *)
      c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   uint32_t from;
   unsigned i;
   if (!ram)
      return 0;
   c->run();
   from = rd32(ram, IDLE_COUNT);
   for (i = 0; i < 10; i++)
      c->run();
   return rd32(ram, IDLE_COUNT) - from;
}



static int core_test(const char *core_path, const char *serial)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   core_handle_t h                  = CORE_OPEN(core_path);
   struct core c;
   char boot[64];
   double base_fps;
   uint32_t base_idle, v_idle;
   unsigned n, v;
   FILE *f;

   opt_game = game;
   if (!game)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   /* the core has its own BIOS; one it finds here must not be a real
    * one. This one is idle_loop, and nothing after it */
   f = fopen("scph5501.bin", "wb");
   if (f)
   {
      static uint8_t rom[4096];
      unsigned i;
      for (i = 0; i < sizeof(idle_loop) / sizeof(idle_loop[0]); i++)
         wr32(rom, 4 * i, idle_loop[i]);
      fwrite(rom, 1, sizeof(rom), f);
      memset(rom, 0, sizeof(rom));
      for (i = 1; i < 128; i++)
         fwrite(rom, 1, sizeof(rom), f);
      fclose(f);
   }
   /* SLUS-012.34: cdrom:SLUS-012.34;1 */
   sprintf(boot, "cdrom:%.8s.%.2s;1", serial, serial + 8);
   if (!write_disc("pm_patched", boot)
         || !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
   {
      printf("FAIL: cannot write the discs\n");
      return 1;
   }

   /* a disc of another serial: no category */
   opt_key   = game->patches[0].key;
   opt_value = NULL;
   if (!load(&c, "pm_other.cue"))
      return 1;
   check(!saw_category && !saw_option,
         "a disc without patches has no Patch Manager category");
   base_fps  = fps_now;
   base_idle = idle_turns(&c);
   check(base_idle > 1000,
         "a write to the idle port is a write to nothing without patches");
   unload(&c);

   for (n = 0; n < game->num_patches; n++)
   {
      const patch_manager_patch_t *p = &game->patches[n];

      opt_key = p->key;
      for (v = 0; v < p->num_values; v++)
      {
         const patch_manager_value_t *val = &p->values[v];
         double want_fps = value_rate(val, base_fps);
         uint8_t *ram;
         unsigned i;

         int spyro_wide = spyro_frame_user(p)
            && (p->flags & PATCH_MANAGER_WIDESCREEN);

         opt_value = val->value;
         /* a patch that keeps what it needs past 2 MiB goes in only on a
          * console with 8 MiB (on 2 MiB it stays out: unit) */
         pm_test_ram_8mb = (p->flags & PATCH_MANAGER_EXPANSION_RAM)
            ? "enabled" : NULL;
         /* a widescreen patch's Auto takes Widescreen (Hint)'s aspect,
          * and is not in without one */
         pm_test_ws_hint = (p->flags & PATCH_MANAGER_WIDESCREEN)
               && !val->param ? "enabled (16:9)" : NULL;
         if (!load(&c, "pm_patched.cue"))
            return 1;
         check(saw_category && saw_option,
               "the disc has its patch's option in the Patch Manager category");
         check(defaults_ok, "each patch's option starts at its default");
         check(about(fps_now, base_fps),
               "the frame rate is the console's until the patch is in");
         v_idle = idle_turns(&c);
         /* (with the console's own time kept the GPU's event stays real, so
          * the next event is at most EventCycles away: fewer turns are
          * passed) */
         check(v_idle && v_idle < base_idle
               / ((p->flags & PATCH_MANAGER_STOCK_TIME) ? 2 : 8),
               "a write to the idle port passes the time to the next event");
         ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         if (!ram)
         {
            printf("FAIL: the core gives no memory\n");
            return 1;
         }
         plant(ram, p);
         /* the program started */
         set_ready(ram, &p->ready, 1);
         c.run();
         if (p->code_address - (0x80000000u | PATCH_MANAGER_MEM_BASE)
               < PATCH_MANAGER_MEM_SIZE)
            check(core_pmem(&c), "a state holds patch memory");
         check(sites_are(ram, p, 1) && code_is(ram, p),
               "the game's words are replaced within a frame");
         for (i = 0; !v && p->code_words
               && i < sizeof(tick_calls) / sizeof(tick_calls[0]); i++)
            if (!strcmp(tick_calls[i].serial, serial)
                  && writes_at(p, tick_calls[i].site))
            {
               uint32_t loops = rd32(ram, p->state_address
                     + tick_calls[i].loop_word);
               check(tick_call_count(&c, ram, p, &tick_calls[i]) == 1,
                     "a call left to a tick's first loop is made on that "
                     "loop and on no other");
               wr32(ram, p->state_address + tick_calls[i].loop_word, loops);
            }
         c.run();
         check(about(fps_now, want_fps),
               "the frame rate is the setting's once the patch is in");
         /* The idle ROM never programs GP1 display ranges. The PAL
          * patch therefore sees the reset window, not Spyro's 256 lines. */
         if (spyro_wide)
            check(about(aspect_now, 4.0 * 65536.0 / (3.0 * unit_param(p, val)))
                  && video_height == (spyro_frame_user(p)->pal ? 288 : 224),
                  "Spyro presents the active picture at the selected aspect");
         check(about(sound_rate(&c, 120), 44100.0),
               "a frame's sound is a frame's at that rate");

         /* off while it runs */
         opt_value   = "disabled";
         opt_updated = true;
         c.run();
         c.run();
         check(sites_are(ram, p, 0),
               "the game's words are back within a frame of off");
         check(about(fps_now, base_fps), "the frame rate is the console's again");
         if (spyro_wide)
            check(aspect_now != 16.0f / 9.0f && video_height == 240,
                  "Spyro restores the original picture on disable");
         check(about(sound_rate(&c, 120), 44100.0),
               "a frame's sound is a frame's at the console's rate");

         /* and on again */
         opt_value   = val->value;
         opt_updated = true;
         c.run();
         c.run();
         check(sites_are(ram, p, 1), "on again replaces them again");
         check(about(fps_now, want_fps), "the frame rate is the setting's again");
         unload(&c);
         pm_test_ram_8mb = NULL;
         pm_test_ws_hint = NULL;
      }
   }

   /* and gone for the next disc */
   opt_value = NULL;
   if (!load(&c, "pm_other.cue"))
      return 1;
   check(!saw_category && about(fps_now, base_fps),
         "the next disc has neither the category nor the rate");
   unload(&c);

   return failures != 0;
}

/* The BIOS image's program for patch memory: pmem_test.S, which says what
 * it leaves in RAM for the checks below */
static const uint32_t pmem_program[] = {
   0x3C108080u, 0x3C11A080u, 0x3C128000u, 0x3C131F80u, 0x3C0A1234u, 0x354A5678u,
   0xAE2A1000u, 0x8E2B1000u, 0x340C0002u, 0x156A0002u, 0x00000000u, 0x340C0001u,
   0xAE4C040Cu, 0x04110001u, 0x00000000u, 0x03E0A025u, 0x26840178u, 0x02202825u,
   0x0FF00065u, 0x3406001Au, 0x268401E0u, 0x3C058000u, 0x34A51000u, 0x0FF00065u,
   0x3406000Eu, 0x3C0803FFu, 0x3508FFFFu, 0xAE282000u, 0x3C080200u, 0x3508FF00u,
   0xAE282004u, 0xAE202008u, 0x3C080010u, 0x35080010u, 0xAE28200Cu, 0x3C080F65u,
   0x35084B21u, 0xAE6810F0u, 0x3C080400u, 0x35080002u, 0xAE681814u, 0x3C080080u,
   0x35082000u, 0xAE6810A0u, 0xAE6010A4u, 0x3C080100u, 0x35080401u, 0xAE6810A8u,
   0x8E6810A8u, 0x00000000u, 0x00084602u, 0x31080001u, 0x1500FFFBu, 0x00000000u,
   0x3C080400u, 0xAE681814u, 0x3C08C000u, 0xAE681810u, 0xAE601810u, 0x3C080001u,
   0x35080001u, 0xAE681810u, 0x8E681810u, 0x00000000u, 0x3108FFFFu, 0xAE480414u,
   0x3C080080u, 0x3508300Cu, 0xAE6810E0u, 0x34080004u, 0xAE6810E4u, 0x3C081100u,
   0x35080002u, 0xAE6810E8u, 0x8E6810E8u, 0x00000000u, 0x00084602u, 0x31080001u,
   0x1500FFFBu, 0x00000000u, 0x8E28300Cu, 0x00000000u, 0xAE48041Cu, 0x8E6810F4u,
   0x00000000u, 0xAE480418u, 0x8E4C040Cu, 0x34080001u, 0x11880006u, 0x00000000u,
   0x8E480400u, 0x00000000u, 0x25080001u, 0x1000FFFCu, 0xAE480400u, 0x34080001u,
   0xAE480420u, 0x3C088000u, 0x35081000u, 0x01000008u, 0x00000000u, 0x8C880000u,
   0x24840004u, 0x24C6FFFFu, 0xACA80000u, 0x14C0FFFBu, 0x24A50004u, 0x03E00008u,
   0x00000000u, 0x3C048080u, 0x8C820100u, 0x00000000u, 0x24420001u, 0xAC820100u,
   0x3C058000u, 0xA0820104u, 0xA4820106u, 0x24860110u, 0xACC2FFF8u, 0x90880104u,
   0x94890106u, 0x8CCAFFF8u, 0x304B00FFu, 0x010B4026u, 0x304BFFFFu, 0x012B4826u,
   0x01425026u, 0x01094025u, 0x010A4025u, 0x8CA90424u, 0x00000000u, 0x01094025u,
   0xACA80424u, 0x03E00008u, 0xACA20408u, 0x0C200000u, 0x00000000u, 0x8E080100u,
   0x340903E8u, 0x1509FFFBu, 0x00000000u, 0x3C0A2442u, 0x354A0100u, 0xAE2A000Cu,
   0xAE4A0410u, 0x0220F809u, 0x00000000u, 0x1000FFFDu, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u
};

/* a BIOS image of the program in words, then zeros to 512 KiB */
static int write_bios_as(const char *name, const uint32_t *words, unsigned n)
{
   static uint8_t rom[4096];
   unsigned i;
   FILE *f = fopen(name, "wb");
   if (!f)
      return 0;
   memset(rom, 0, sizeof(rom));
   for (i = 0; i < n && 4 * i < sizeof(rom); i++)
      wr32(rom, 4 * i, words[i]);
   fwrite(rom, 1, sizeof(rom), f);
   memset(rom, 0, sizeof(rom));
   for (i = 1; i < 128; i++)
      fwrite(rom, 1, sizeof(rom), f);
   fclose(f);
   return 1;
}

static int write_bios(const uint32_t *words, unsigned n)
{
   return write_bios_as("scph5501.bin", words, n);
}

/* The count the routine in patch memory keeps, as it copies it to RAM */
static uint32_t pmem_count(const uint8_t *ram)
{
   return rd32(ram, 0x408);
}

/* Frames run, with the count after them */
static uint32_t pmem_run(struct core *c, const uint8_t *ram, unsigned frames)
{
   while (frames--)
      c->run();
   return pmem_count(ram);
}

/* Patch memory, with the dynarec option at dynarec ("disabled" for the
 * interpreter): not there with a disc without patches, where the bus is
 * as it was; there with one, where code in RAM calls code in it with a
 * single jal and comes back, code there reads and writes it, the program
 * changing that code is seen, a GPU linked list there is drawn and the
 * ordering-table DMA writes there, and a savestate keeps it, also loaded
 * into the core started again */
static int pmem_test(const char *core_path, const char *serial,
      const char *dynarec)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   core_handle_t h                  = CORE_OPEN(core_path);
   struct core c;
   char boot[64];
   const uint8_t *ram;
   uint8_t *st = NULL;
   size_t size = 0;
   uint32_t c1, c2;
   size_t size0;
   unsigned i;

   if (!game)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   sprintf(boot, "cdrom:%.8s.%.2s;1", serial, serial + 8);
   write_bios(pmem_program, sizeof(pmem_program) / sizeof(pmem_program[0]));
   if (!write_disc("pm_patched", boot)
         || !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
   {
      printf("FAIL: cannot write the BIOS image and discs\n");
      return 1;
   }
#ifdef HAVE_HW
   extra_key   = "beetle_psx_hw_cpu_dynarec";
#else
   extra_key   = "beetle_psx_cpu_dynarec";
#endif
   extra_value = dynarec;
   /* the patches stay off: they write the game's words, not this */
   opt_key     = game->patches[0].key;
   opt_value   = NULL;

   if (!load(&c, "pm_other.cue"))
      return 1;
   ram = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: the core gives no memory\n");
      return 1;
   }
   for (i = 0; i < 30; i++)
      c.run();
   check(rd32(ram, 0x40c) == 2,
         "without patches a word written at 0xa0801000 does not read back");
   check((rd32(ram, 0x418) & 0x8000) != 0,
         "without patches DMA from 0x00802000 is a bus error");
   check(rd32(ram, 0x414) != 0x03E0,
         "without patches no linked list is drawn from there");
   check(rd32(ram, 0x400) > 1000 && !rd32(ram, 0x420),
         "without patches the program goes on without calling there");
   unload(&c);

   variable_size = 1;
   if (!load(&c, "pm_patched.cue"))
      return 1;
   ram   = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   size0 = c.serialize_size();
   for (i = 0; i < 600 && !rd32(ram, 0x410); i++)
      c.run();
   check(rd32(ram, 0x40c) == 1,
         "with patches a word written to patch memory reads back");
   check(rd32(ram, 0x420) == 1 && rd32(ram, 0x410) == 0x24420100u,
         "code in RAM calls code in patch memory with a jal, and returns");
   check(rd32(ram, 0x414) == 0x03E0,
         "a GPU linked list in patch memory is drawn");
   check(rd32(ram, 0x41c) == 0x00803008u,
         "the ordering-table DMA writes patch memory");
   check(!(rd32(ram, 0x418) & 0x8000), "and neither DMA is a bus error");
   c1 = pmem_run(&c, ram, 3);
   c2 = pmem_run(&c, ram, 3);
   check(c1 > 1000 + 0x100 * 4 && (c1 - 1000) % 0x100 == 0 && c2 > c1
         && (c2 - c1) % 0x100 == 0,
         "the routine changed by the program in patch memory runs changed");
   check(rd32(ram, 0x424) == 0,
         "bytes, halfwords and words written there read back");

   size = c.serialize_size();
   check(size && size == size0,
         "a frontend taking variable-size states is given one size, the"
         " most patch memory can take, before and after it is used");
   st   = (uint8_t *)malloc(size ? size : 1);
   check(st && c.serialize(st, size), "a state is saved");
   c1 = pmem_count(ram);
   c2 = pmem_run(&c, ram, 5);
   check(st && c.unserialize(st, size) && pmem_count(ram) == c1,
         "the state loads");
   check(pmem_run(&c, ram, 5) == c2,
         "and runs on as it did from it: patch memory is in the state");
   unload(&c);
   if (!load(&c, "pm_patched.cue"))
      return 1;
   ram = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c.run();
   check(st && c.unserialize(st, size) && pmem_count(ram) == c1,
         "the state loads into the core started again");
   check(pmem_run(&c, ram, 5) == c2,
         "and runs on as it did: the code in patch memory with it");
   unload(&c);
   variable_size = 0;
   free(st);

   /* and gone for the next disc */
   if (!load(&c, "pm_other.cue"))
      return 1;
   ram = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   for (i = 0; i < 30; i++)
      c.run();
   check(rd32(ram, 0x40c) == 2 && (rd32(ram, 0x418) & 0x8000),
         "the next disc without patches has no patch memory");
   unload(&c);
   return failures != 0;
}

/* The BIOS image's program for a load of the game's own in the patch
 * memory window: stray_test.S, which says what it leaves in RAM */
static const uint32_t stray_program[] = {
   0x3C131F80u, 0x3C128000u, 0x3C110080u, 0xAE601124u, 0x8E681120u, 0x00000000u,
   0x92297568u, 0x00000000u, 0x8E6A1120u, 0x00000000u, 0x01485023u, 0x314AFFFFu,
   0xAE4A0400u, 0xAE490404u, 0x340B0001u, 0xAE4B0408u, 0x1000FFFFu, 0x00000000u
};

/* The program's load, on a disc of serial or one without patches */
static int stray_run(struct core *c, const char *cue, uint32_t *clocks,
      uint32_t *byte)
{
   const uint8_t *ram;
   unsigned i;

   if (!load(c, cue))
      return 0;
   ram = (const uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   for (i = 0; ram && i < 10 && rd32(ram, 0x408) != 1; i++)
      c->run();
   if (!ram || rd32(ram, 0x408) != 1)
   {
      unload(c);
      return 0;
   }
   *clocks = rd32(ram, 0x400);
   *byte   = rd32(ram, 0x404);
   unload(c);
   return 1;
}

/* A load of the game's own in the patch memory window (FF7's kernel makes
 * one at 0x00807568) with the dynarec option at dynarec: with a disc that
 * has patches, its patches off, it takes the time it takes with a disc
 * without them, where nothing answers, and reads what a patch left there:
 * nothing, here */
static int stray_test(const char *core_path, const char *serial,
      const char *dynarec)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   core_handle_t h                  = CORE_OPEN(core_path);
   struct core c;
   char boot[64];
   uint32_t clocks0 = 0, byte0 = 0, clocks1 = 0, byte1 = 0;

   if (!game)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   sprintf(boot, "cdrom:%.8s.%.2s;1", serial, serial + 8);
   write_bios(stray_program, sizeof(stray_program) / sizeof(stray_program[0]));
   if (!write_disc("pm_patched", boot)
         || !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
   {
      printf("FAIL: cannot write the BIOS image and discs\n");
      return 1;
   }
#ifdef HAVE_HW
   extra_key   = "beetle_psx_hw_cpu_dynarec";
#else
   extra_key   = "beetle_psx_cpu_dynarec";
#endif
   extra_value = dynarec;
   opt_key     = game->patches[0].key;
   opt_value   = NULL;
   check(stray_run(&c, "pm_other.cue", &clocks0, &byte0),
         "without patches the program loads there");
   check(stray_run(&c, "pm_patched.cue", &clocks1, &byte1),
         "with patches the program loads there");
   if (clocks1 != clocks0)
      printf("  clocks over the load: %u with patches, %u without\n",
            (unsigned)clocks1, (unsigned)clocks0);
   check(clocks1 == clocks0,
         "the game's load there takes the time it takes without patches");
   check(byte0 == 0 && byte1 == 0, "and reads 0, as without patches");
   return failures != 0;
}

/* The BIOS image's program for polling loops: wait_test.S, which says
 * what the test puts after it and what it leaves in RAM */
static const uint32_t wait_program[] = {
   0x0BF00075u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x3C1A1F80u, 0x8F5B1070u, 0x00000000u, 0x337B0001u, 0x13600008u, 0xAF401070u,
   0x3C1BBFC0u, 0x8F7B0808u, 0x00000000u, 0x8F7A0000u, 0x00000000u, 0x275A0001u,
   0xAF7A0000u, 0x8C1A0404u, 0x00000000u, 0x275A0001u, 0xAC1A0404u, 0x401A7000u,
   0x00000000u, 0x03400008u, 0x42000010u, 0x3C131F80u, 0x3C14BFC0u, 0x3C080001u,
   0x3508E988u, 0x3C09FFFEu, 0xAD280130u, 0x8E900800u, 0x8E8A0804u, 0x26880810u,
   0x02004825u, 0x8D0B0000u, 0x25080004u, 0x254AFFFFu, 0xAD2B0000u, 0x1540FFFBu,
   0x25290004u, 0x04110001u, 0x00000000u, 0x27EC0098u, 0x0FF000C5u, 0x340D0000u,
   0x8E89080Cu, 0x04110001u, 0x00000000u, 0x27EC0088u, 0x0FF000C5u, 0x340D0000u,
   0xAE601104u, 0x34080100u, 0xAE681114u, 0x340803E8u, 0xAE681128u, 0x34080258u,
   0xAE681124u, 0xAE601070u, 0xAE601074u, 0x3C080040u, 0x35080401u, 0x40886000u,
   0x00000000u, 0x3C158000u, 0x36B51000u, 0x26960A00u, 0x8E970808u, 0x8EC80000u,
   0x8EC90004u, 0x1100001Du, 0x26D60008u, 0xAE691074u, 0x3C1D801Fu, 0x37BDF000u,
   0xAFA80010u, 0x8EE40000u, 0x2403FFFFu, 0x02000008u, 0x24840001u, 0x10000002u,
   0x34080000u, 0x34080001u, 0xAEA80000u, 0x96681100u, 0x96691110u, 0x966A1120u,
   0xAEA80004u, 0xAEA90008u, 0xAEAA000Cu, 0x8FA80010u, 0x8EE90000u, 0xAEA80010u,
   0xAEA90014u, 0xAEA20018u, 0x8C080404u, 0x00000000u, 0xAEA8001Cu, 0x1000FFE1u,
   0x26B50020u, 0x34080001u, 0xAC080400u, 0x1000FFFFu, 0x00000000u, 0x000C7402u,
   0x3C0F3C18u, 0x01EE7825u, 0xAD2F0000u, 0x318EFFFFu, 0x3C0F3718u, 0x01EE7825u,
   0xAD2F0004u, 0x3C0F0300u, 0x35EF0008u, 0xAD2F0008u, 0x03E00008u, 0xAD20000Cu,
   0x00000000u, 0x00000000u
};

#define WAIT_TABLE   0x800u
#define WAIT_WAITS   0xA00u
#define WAIT_DONE    0x400u
#define WAIT_LOG     0x1000u

/* The waits made: the turns the loop is given, and the interrupts let
 * through (1 the vertical blank, 0x40 the timer). A count of vertical
 * blanks comes within a frame; 0x8000 turns are the library's own */
static const uint32_t wait_waits[][2] = {
   {0x8000, 0x41}, {0x8000, 0x01}, {37, 0x00}, {3, 0x00}, {2, 0x00},
   {1, 0x00}, {1000, 0x41}, {5000, 0x40}, {20000, 0x01}, {17639, 0x41},
   {0x8000, 0x41}, {300, 0x41}, {4, 0x41}, {0x8000, 0x01}, {9, 0x40},
   {70000, 0x40}, {0x8000, 0x41}
};
#define WAIT_COUNT (sizeof(wait_waits) / sizeof(wait_waits[0]))

struct wait_result
{
   uint8_t *ram;
   uint8_t *state;
   size_t state_size;
   unsigned long passed;
   int done;
};

/* The program run to its end with the patch on or off */
static int wait_run(struct core *c, const char *value,
      struct wait_result *r)
{
   const uint8_t *ram;
   unsigned i;

   memset(r, 0, sizeof(*r));
   opt_value    = value;
   turns_passed = 0;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (const uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: the core gives no memory\n");
      return 0;
   }
   for (i = 0; i < 600 && rd32(ram, WAIT_DONE) != 1; i++)
      c->run();
   r->done = rd32(ram, WAIT_DONE) == 1;
   c->run();
   c->run();
   r->ram        = (uint8_t *)malloc(RAM_SIZE);
   r->state_size = c->serialize_size();
   r->state      = (uint8_t *)malloc(r->state_size ? r->state_size : 1);
   /* (the core writes what a state takes, not all of the size it asks) */
   if (r->state)
      memset(r->state, 0, r->state_size ? r->state_size : 1);
   if (!r->ram || !r->state || !c->serialize(r->state, r->state_size))
   {
      printf("FAIL: no state\n");
      return 0;
   }
   memcpy(r->ram, ram, RAM_SIZE);
   unload(c);
   r->passed = turns_passed;
   return 1;
}

/* The waits for a halfword the vertical blank's callback clears (five
 * words, no give-up), of the list wait_test took its loop from: the same
 * program, which sets the word to -1 before each and whose interrupt
 * handler adds one to it. The loop's delay slot may set $s0, so the
 * loop's head is loaded again for each wait. */
static void wait_flags(struct core *c, const char *serial,
      const char *dynarec, const patch_manager_shared_t *set,
      const char *value, uint32_t *image, unsigned image_words)
{
   static const uint32_t enter[2][4] = {
      /* sw t0, 16(sp); lw a0, 0(s7); li v1, -1; jr s0 */
      {0xAFA80010u, 0x8EE40000u, 0x2403FFFFu, 0x02000008u},
      /* lw s0, 0x800(s4); li v1, -1; sw v1, 0(s7); jr s0 */
      {0x8E900800u, 0x2403FFFFu, 0xAEE30000u, 0x02000008u}
   };
   struct wait_result on, off;
   unsigned i, j, l, at = 0, waits = 10;

   for (i = 0; i + 4 <= WAIT_TABLE / 4 && !at; i++)
      if (!memcmp(&image[i], enter[0], sizeof(enter[0])))
         at = i;
   check(at != 0, "the program enters a wait where the test looks");
   if (!at)
      return;
   memcpy(&image[at], enter[1], sizeof(enter[1]));
   for (i = 0; i < WAIT_COUNT; i++)
   {
      image[WAIT_WAITS / 4 + 2 * i]     = i < waits;
      image[WAIT_WAITS / 4 + 2 * i + 1] = i % 3 ? 0x41 : 0x01;
   }
   for (l = 0; l < set->num_loops; l++)
   {
      const patch_manager_loop_t *loop = &set->loops[l];
      if (loop->num_words != 5 || (loop->words[1] >> 16) != 0x9442u)
         continue;
      image[WAIT_TABLE / 4 + 0] = loop->head;
      image[WAIT_TABLE / 4 + 1] = loop->num_words;
      image[WAIT_TABLE / 4 + 2] = (loop->words[0] << 16)
         + (uint32_t)(int32_t)(int16_t)(loop->words[1] & 0xFFFFu);
      image[WAIT_TABLE / 4 + 3] = 0x80030000u;
      for (i = 0; i < loop->num_words; i++)
         image[WAIT_TABLE / 4 + 4 + i] = loop->words[i];
      if (!write_bios(image, image_words)
            || !wait_run(c, NULL, &off) || !wait_run(c, value, &on))
      {
         check(0, "the waits for a halfword run");
         return;
      }
      check(off.done && on.done, "the program makes every wait for a"
            " halfword");
      for (i = 0; i < waits; i++)
         for (j = 0; j < 32; j += 4)
            if (rd32(off.ram, WAIT_LOG + 32 * i + j)
                  != rd32(on.ram, WAIT_LOG + 32 * i + j))
            {
               printf("halfword wait %u, word %u: %08lx with every turn"
                     " run, %08lx with turns passed\n", i, j / 4,
                     (unsigned long)rd32(off.ram, WAIT_LOG + 32 * i + j),
                     (unsigned long)rd32(on.ram, WAIT_LOG + 32 * i + j));
               check(0, "a wait for a halfword ends at the same time with"
                     " turns passed");
            }
      check(!memcmp(off.ram, on.ram, RAM_SIZE)
            && off.state_size == on.state_size
            && !memcmp(off.state, on.state, on.state_size),
            "memory and savestate are the same after waits for a halfword");
      check(!off.passed, "no turn is passed with the patch off");
      check(on.passed > 1000, "the interpreter passes the turns of a wait"
            " for a halfword with the patch on");
      printf("wait %s %s, the halfword's at %08lx: %lu turns passed\n",
            serial, dynarec, (unsigned long)loop->head, on.passed);
      free(off.ram);
      free(off.state);
      free(on.ram);
      free(on.state);
   }
}

static int wait_test(const char *core_path, const char *serial,
      const char *dynarec)
{
   const patch_manager_shared_t *set  = NULL;
   const patch_manager_game_t *game = patch_manager_find(serial);
   const patch_manager_loop_t *loop = NULL;
   const patch_manager_patch_t *patch = NULL;
   core_handle_t h                  = CORE_OPEN(core_path);
   static uint32_t image[1024];
   struct wait_result on, off;
   struct core c;
   char boot[64];
   uint32_t count_at = 0, gives_up = 0;
   unsigned n, j, i, ends = 0, giveups = 0, ram8;

   if (!game)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   /* The game's wait for a count of vertical blanks, in the set of a
    * patch that writes nothing and has no code (nor writes in the parts
    * of the game that come and go): it takes its turns left from 16(sp),
    * counts them down there, and reads the count it waits for */
   for (n = 0; n < game->num_patches && !loop; n++)
      for (j = 0; !game->patches[n].num_writes && !game->patches[n].code
            && !game->patches[n].num_groups
            && j < game->patches[n].num_shared && !loop; j++)
         for (i = 0; i < game->patches[n].shared[j]->num_loops; i++)
         {
            const patch_manager_loop_t *l = &game->patches[n].shared[j]->loops[i];
            if (l->num_words > 4 && l->words[0] == 0x8FA20010u
                  && l->words[2] == 0x2442FFFFu && l->words[3] == 0xAFA20010u)
            {
               loop  = l;
               set   = game->patches[n].shared[j];
               patch = &game->patches[n];
               break;
            }
         }
   if (!loop)
   {
      printf("wait %s: no such loop listed, nothing to test\n", serial);
      return 0;
   }
   /* its count: lui v0, hi; lw v0, lo(v0). Its give-up: the first jal */
   for (i = 0; i + 1 < loop->num_words; i++)
   {
      if (!count_at && (loop->words[i] >> 16) == 0x3C02u
            && (loop->words[i + 1] >> 16) == 0x8C42u)
         count_at = (loop->words[i] << 16)
            + (uint32_t)(int32_t)(int16_t)(loop->words[i + 1] & 0xFFFFu);
      if (!gives_up && (loop->words[i] >> 26) == 3)
         gives_up = 0x80000000u | ((loop->words[i] & 0x03FFFFFFu) << 2);
   }
   check(count_at && gives_up && loop->num_words <= (WAIT_WAITS - WAIT_TABLE
            - 16) / 4, "the loop reads a count and has a give-up");

   memset(image, 0, sizeof(image));
   memcpy(image, wait_program, sizeof(wait_program));
   image[WAIT_TABLE / 4 + 0] = loop->head;
   image[WAIT_TABLE / 4 + 1] = loop->num_words;
   image[WAIT_TABLE / 4 + 2] = count_at;
   image[WAIT_TABLE / 4 + 3] = gives_up;
   for (i = 0; i < loop->num_words; i++)
      image[WAIT_TABLE / 4 + 4 + i] = loop->words[i];
   for (i = 0; i < WAIT_COUNT; i++)
   {
      image[WAIT_WAITS / 4 + 2 * i]     = wait_waits[i][0];
      image[WAIT_WAITS / 4 + 2 * i + 1] = wait_waits[i][1];
   }
   sprintf(boot, "cdrom:%.8s.%.2s;1", serial, serial + 8);
   if (!write_bios(image, sizeof(image) / sizeof(image[0]))
         || !write_disc("pm_patched", boot))
   {
      printf("FAIL: cannot write the BIOS image and disc\n");
      return 1;
   }
#ifdef HAVE_HW
   extra_key   = "beetle_psx_hw_cpu_dynarec";
#else
   extra_key   = "beetle_psx_cpu_dynarec";
#endif
   extra_value = dynarec;
   opt_key     = patch->key;

   /* Twice: with the console's 2 MiB and the stack where the program
    * puts it, then with 8 MiB and the stack moved past the first 2 MiB
    * (as the BIOS puts a game's with 8 MiB): the turns' countdown is
    * then in RAM that a 2 MiB mask would fold onto other words */
   for (ram8 = 0; ram8 < 2; ram8++)
   {
      ends = giveups = 0;
      if (ram8)
      {
         for (i = 0; i < sizeof(image) / sizeof(image[0]); i++)
            if (image[i] == 0x3C1D801Fu)       /* lui $sp, 0x801f */
               image[i] = 0x3C1D807Fu;      /* lui $sp, 0x807f */
         if (!write_bios(image, sizeof(image) / sizeof(image[0])))
         {
            printf("FAIL: cannot write the BIOS image\n");
            return 1;
         }
         pm_test_ram_8mb = "enabled";
      }
      if (!wait_run(&c, NULL, &off) || !wait_run(&c, patch->values[0].value, &on))
         return 1;
      check(off.done && on.done, "the program makes every wait");
      for (i = 0; i < WAIT_COUNT; i++)
      {
         const uint32_t *w = wait_waits[i];
         uint32_t a        = WAIT_LOG + 32 * i;

         if (rd32(off.ram, a) == 1)
         {
            giveups++;
            check(rd32(off.ram, a + 16) == 0xFFFFFFFFu,
                  "a wait given up has used its turns");
         }
         else
         {
            ends++;
            check(rd32(off.ram, a + 16) < w[0],
                  "a wait ended by the count has turns left");
         }
         for (j = 0; j < 32; j += 4)
            if (rd32(off.ram, a + j) != rd32(on.ram, a + j))
            {
               printf("wait %u (%lu turns, interrupts %lx), word %u: %08lx"
                     " with every turn run, %08lx with turns passed\n", i,
                     (unsigned long)w[0], (unsigned long)w[1], j / 4,
                     (unsigned long)rd32(off.ram, a + j),
                     (unsigned long)rd32(on.ram, a + j));
               check(0, "a wait ends at the same time, with the same turns"
                     " left, count and interrupts, with turns passed");
            }
      }
      check(ends >= 4 && giveups >= 4,
            "waits end both ways: by the count and by the give-up");
      check(!memcmp(off.ram, on.ram, RAM_SIZE),
            "the console's memory is the same with turns passed");
      check(off.state_size == on.state_size
            && !memcmp(off.state, on.state, on.state_size),
            "and so is all of its state: the savestate, byte for byte");
      check(!off.passed, "no turn is passed with the patch off");
      if (!strcmp(dynarec, "run_interpreter"))
         check(!on.passed, "the Lightrec interpreter runs every turn");
      else
         check(on.passed > 1000, "the CPU passes VSync turns with the patch on");
      printf("wait %s %s %s: %u waits ended by the count, %u given up,"
            " %lu turns passed\n", serial, dynarec,
            ram8 ? "8 MiB" : "2 MiB", ends, giveups, on.passed);
      free(off.ram);
      free(off.state);
      free(on.ram);
      free(on.state);
      pm_test_ram_8mb = NULL;
   }
   /* (Lightrec runs these as ever) */
   if (!strcmp(dynarec, "disabled"))
      wait_flags(&c, serial, dynarec, set, patch->values[0].value, image,
            sizeof(image) / sizeof(image[0]));
   return failures != 0;
}

/* The patch's code takes none of the console's time: the BIOS image's
 * program (tools/patch_manager/free_test.S) waits for the word at 0x400,
 * puts "jr $ra; nop" in the last two words of the patch's code, and times
 * with root counter 2 at the system clock 32 calls of it (at 0x500) and 32
 * of the same instructions with each call made to the instruction after it
 * instead (at 0x504), then sets the word at 0x408. With the patch in, the
 * two are the same but for the counter's step: the calls go into the
 * patch's code. Under the patch's CPU floor the counter steps once in
 * several of the CPU's clocks, so the two may differ by that one step; a
 * routine that took time would differ by 32 calls' worth. (Jumps through
 * registers before each, and calls in both, so the recompiler's blocks
 * begin and end at the same instructions in both.) */
static void free_program(uint32_t *w, uint32_t routine)
{
   static const uint32_t body[] = {
      0x3C1D801Fu, 0x3C081F80u, 0x35081120u, 0x3C0B8000u, 0x8D6A0400u, 0x00000000u,
      0x1140FFFDu, 0x00000000u, 0x3C090000u, 0x35290000u, 0x3C0A03E0u, 0x354A0008u,
      0xAD2A0000u, 0xAD200004u, 0xAD000004u, 0x3C0DBFC0u, 0x25AD0054u, 0x3C18BFC0u,
      0x271800A0u, 0x01A00008u, 0x00000000u, 0x34120020u, 0x8D100000u, 0x0120F809u,
      0x00000000u, 0x2652FFFFu, 0x1640FFFCu, 0x00000000u, 0x8D110000u, 0x00000000u,
      0x02308823u, 0xAD710500u, 0x3C0DBFC0u, 0x25AD0090u, 0x01A00008u, 0x00000000u,
      0x34120020u, 0x8D100000u, 0x0300F809u, 0x00000000u, 0x2652FFFFu, 0x1640FFFCu,
      0x00000000u, 0x8D110000u, 0x00000000u, 0x02308823u, 0xAD710504u, 0x340A0001u,
      0xAD6A0408u, 0x1000FFFFu, 0x00000000u
   };
   unsigned i;
   for (i = 0; i < sizeof(body) / sizeof(body[0]); i++)
      w[i] = body[i];
   w[8] |= routine >> 16;
   w[9] |= routine & 0xFFFFu;
}

#define FREE_WORDS 51

static int free_run(struct core *c, const patch_manager_patch_t *p,
      int on, uint32_t *with, uint32_t *without)
{
   uint8_t *ram;
   unsigned i;

   opt_value = on ? p->values[0].value : NULL;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   if (on)
      plant(ram, p);
   c->run();
   c->run();
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x408); i++)
      c->run();
   *with    = rd32(ram, 0x500) & 0xFFFFu;
   *without = rd32(ram, 0x504) & 0xFFFFu;
   i        = rd32(ram, 0x408) == 1;
   unload(c);
   return (int)i;
}

static void free_test(struct core *c, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t program[FREE_WORDS];
   uint32_t with, without;

   if (!p->code_words)
      return;
   free_program(program, p->code_address + 4 * p->code_words - 8);
   write_bios(program, FREE_WORDS);
   check(free_run(c, p, 1, &with, &without)
         && (with == without || (p->values[0].cpu_percent > 100
               && (with == without + 1 || with + 1 == without))),
         "a call into the patch's code takes none of the console's time");
   if (getenv("PM_VERBOSE"))
      printf("  free call: %u with, %u without\n", (unsigned)with,
            (unsigned)without);
   check(free_run(c, p, 0, &with, &without) && with > without,
         "the same call with the patch off takes its time");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* A wait at PATCH_MANAGER_IDLE_PORT goes on at every line's end: the BIOS
 * image's program (tools/patch_manager/wait_lines_test.S) has root counter 1
 * count the display's lines and waits at the port 400 times for the next */
#define WAIT_LINES_WORDS 32

static const uint32_t wait_lines_program[WAIT_LINES_WORDS] = {
   0x3C081F80u, 0x3C0B8000u, 0x340A0100u, 0xAD0A1114u, 0x0000A025u, 0x0000A825u,
   0x34120190u, 0x8D101110u, 0x00000000u, 0xAD002060u, 0x8D031110u, 0x00000000u,
   0x1070FFFCu, 0x00701023u, 0x3042FFFFu, 0x02A2A821u, 0x0282082Bu, 0x10200002u,
   0x00608025u, 0x0040A025u, 0x2652FFFFu, 0x1640FFF3u, 0x00000000u, 0xAD740500u,
   0xAD750504u, 0x340A0001u, 0xAD6A0408u, 0x1000FFFFu, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u
};

static void wait_lines_test(struct core *c, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t most = 0, lines = 0;
   uint8_t *ram;
   unsigned i;
   int ok = 0;

   write_bios(wait_lines_program, WAIT_LINES_WORDS);
   opt_value = p->values[0].value;
   if (load(c, "pm_patched.cue"))
   {
      ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
      if (ram)
      {
         for (i = 0; i < 20 && !rd32(ram, 0x408); i++)
            c->run();
         most  = rd32(ram, 0x500);
         lines = rd32(ram, 0x504);
         ok    = rd32(ram, 0x408) == 1;
      }
      unload(c);
   }
   if (getenv("PM_VERBOSE"))
      printf("  waits for a line: %u lines, the longest %u\n",
            (unsigned)lines, (unsigned)most);
   check(ok && most == 1 && lines == 400,
         "a wait for the next event ends with the display's line");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* Loads in the delay slots that lead into and out of the patch's code take
 * none of the console's time and leave none of its pipeline's: the BIOS
 * image's program (tools/patch_manager/free_load_test.S) times calls of a
 * routine of the patch's code that returns with a load in its jump's delay
 * slot, and calls with a load in the call's delay slot, each against the
 * same instructions with the call made to the instruction after it */
static void free_load_program(uint32_t *w, uint32_t routines)
{
   static const uint32_t body[] = {
      0x3C1D801Fu, 0x3C081F80u, 0x35081120u, 0x3C0B8000u, 0x8D6A0400u, 0x00000000u,
      0x1140FFFDu, 0x00000000u, 0x3C090000u, 0x35290000u, 0x3C0A03E0u, 0x354A0008u,
      0xAD2A0000u, 0x3C0C8D61u, 0x358C0400u, 0xAD2C0004u, 0xAD2A0008u, 0xAD20000Cu,
      0x252F0008u, 0xAD000004u, 0x3C0DBFC0u, 0x25AD0060u, 0x01A00008u, 0x00000000u,
      0x34120400u, 0x00009825u, 0x8D100000u, 0x0120F809u, 0x00000000u, 0x02619821u,
      0x2652FFFFu, 0x1640FFFBu, 0x00000000u, 0x8D110000u, 0x00000000u, 0x02308823u,
      0xAD710500u, 0xAD730510u, 0x3C0DBFC0u, 0x25AD00B0u, 0x3C18BFC0u, 0x271800C4u,
      0x01A00008u, 0x00000000u, 0x34120400u, 0x00009825u, 0x8D100000u, 0x0300F809u,
      0x34010001u, 0x02619821u, 0x2652FFFFu, 0x1640FFFBu, 0x00000000u, 0x8D110000u,
      0x00000000u, 0x02308823u, 0xAD710504u, 0xAD730514u, 0x3C0DBFC0u, 0x25AD00F8u,
      0x01A00008u, 0x00000000u, 0x34120400u, 0x8D100000u, 0x01E0F809u, 0x8D610400u,
      0x2652FFFFu, 0x1640FFFCu, 0x00000000u, 0x8D110000u, 0x00000000u, 0x02308823u,
      0xAD710508u, 0x3C0DBFC0u, 0x25AD013Cu, 0x3C18BFC0u, 0x2718014Cu, 0x01A00008u,
      0x00000000u, 0x34120400u, 0x8D100000u, 0x0300F809u, 0x8D610400u, 0x2652FFFFu,
      0x1640FFFCu, 0x00000000u, 0x8D110000u, 0x00000000u, 0x02308823u, 0xAD71050Cu,
      0x340A0001u, 0xAD6A0408u, 0x1000FFFFu, 0x00000000u, 0x00000000u, 0x00000000u
   };
   unsigned i;
   for (i = 0; i < sizeof(body) / sizeof(body[0]); i++)
      w[i] = body[i];
   w[8] |= routines >> 16;
   w[9] |= routines & 0xFFFFu;
}

#define FREE_LOAD_WORDS 96

static int free_load_run(struct core *c, const patch_manager_patch_t *p,
      uint32_t *t)
{
   uint8_t *ram;
   unsigned i;

   opt_value = p->values[0].value;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   plant(ram, p);
   c->run();
   c->run();
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x408); i++)
      c->run();
   for (i = 0; i < 4; i++)
      t[i] = rd32(ram, 0x500 + 4 * i) & 0xFFFFu;
   t[4] = rd32(ram, 0x510);
   t[5] = rd32(ram, 0x514);
   i = rd32(ram, 0x408) == 1;
   unload(c);
   return (int)i;
}

static void free_load_test(struct core *c, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t program[FREE_LOAD_WORDS], t[6];
   int ok;

   if (!p->code_words)
      return;
   free_load_program(program, p->code_address + 4 * p->code_words - 16);
   write_bios(program, FREE_LOAD_WORDS);
   ok = free_load_run(c, p, t);
   if (getenv("PM_VERBOSE"))
      printf("  free loads: leaving %u with, %u without (sums %u, %u);"
            " entering %u with, %u without\n", (unsigned)t[0], (unsigned)t[1],
            (unsigned)t[4], (unsigned)t[5], (unsigned)t[2], (unsigned)t[3]);
   /* (under the patch's CPU floor the counter steps once in several of
    * the CPU's clocks: the two may differ by that one step, as in
    * free_test) */
   check(ok && (t[0] == t[1] || (p->values[0].cpu_percent > 100
               && (t[0] == t[1] + 1 || t[0] + 1 == t[1]))),
         "a load in the delay slot leaving the patch's code takes no time");
   check(ok && t[4] == 1024 && t[5] == 1024,
         "and is done when the game goes on");
   check(ok && (t[2] == t[3] || (p->values[0].cpu_percent > 100
               && (t[2] == t[3] + 1 || t[2] + 1 == t[3]))),
         "one in the delay slot entering it takes its own");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}


/* Free GPU and DMA work (gpu.c "Free GPU work", dma.c "Free DMA"): the
 * BIOS image's program (tools/patch_manager/gpu_free_test.S) times with
 * root counter 2 the game's own linked-list DMA of a 320x240 fill, while
 * which a routine is called: in the patch's code (a free range) or in a
 * free section (PATCH_MANAGER_FREE_PORT). The routine is empty, or it
 * draws through GP0, sends a packet by linked-list DMA, clears an
 * ordering table by DMA, waits for the GPU as DrawSync does and
 * acknowledges the DMA interrupts. The game's times to its DMA's end, to
 * the GPU's idle and to the next vertical blank, and DICR and I_STAT, are
 * the same either way; what the routine draws is there */
static const uint32_t gpu_free_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x3C1D801Fu, 0x3C020800u, 0x34420800u, 0xAD0210F0u,
   0x3C020084u, 0xAD0210F4u, 0x3C020400u, 0x34420002u, 0xAD021814u, 0xAD001124u,
   0x8D420400u, 0x00000000u, 0x1040FFFDu, 0x00000000u, 0x8D420408u, 0x8D49040Cu,
   0x00021200u, 0x3C0BBFC0u, 0x256B018Cu, 0x01625821u, 0x340C0040u, 0x01206825u,
   0x8D620000u, 0x256B0004u, 0xADA20000u, 0x258CFFFFu, 0x1580FFFBu, 0x25AD0004u,
   0x8D4E0404u, 0xAD001070u, 0x8D101120u, 0x34020600u, 0xAD0210A0u, 0xAD0010A4u,
   0x3C020100u, 0x34420401u, 0xAD0210A8u, 0xAD0E2068u, 0x0120F809u, 0x00000000u,
   0xAD002068u, 0x8D0210A8u, 0x00000000u, 0x00021602u, 0x30420001u, 0x1440FFFBu,
   0x00000000u, 0x8D111120u, 0x8D021814u, 0x00000000u, 0x00021682u, 0x30420001u,
   0x1040FFFBu, 0x00000000u, 0x8D121120u, 0x8D0210F4u, 0x00000000u, 0xAD420508u,
   0x8D021070u, 0x00000000u, 0xAD42050Cu, 0x8D021070u, 0x00000000u, 0x30420001u,
   0x1040FFFCu, 0x00000000u, 0x8D131120u, 0x02308823u, 0xAD510500u, 0x02509023u,
   0xAD520504u, 0x02709823u, 0xAD530510u, 0x00002025u, 0x0FF00059u, 0x34050514u,
   0x3C040100u, 0x0FF00059u, 0x34050518u, 0x3C040100u, 0x34840040u, 0x0FF00059u,
   0x3405051Cu, 0x34020001u, 0xAD420418u, 0x1000FFFFu, 0x00000000u, 0x3C02C000u,
   0xAD021810u, 0xAD041810u, 0x3C020001u, 0x34420001u, 0xAD021810u, 0x8D021810u,
   0x00AA2825u, 0x03E00008u, 0xACA20000u, 0x03E00008u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x3C041F80u, 0x3C020200u, 0x344200F8u, 0xAC821810u, 0x3C020100u,
   0xAC821810u, 0x3C020010u, 0x34420040u, 0xAC821810u, 0x34020680u, 0xAC8210A0u,
   0xAC8010A4u, 0x3C020100u, 0x34420401u, 0xAC8210A8u, 0x8C8210A8u, 0x00000000u,
   0x00021602u, 0x30420001u, 0x10400003u, 0x00000000u, 0x1000FFF9u, 0xAC802060u,
   0x3402073Cu, 0xAC8210E0u, 0x34020010u, 0xAC8210E4u, 0x3C021100u, 0x34420002u,
   0xAC8210E8u, 0x8C8210E8u, 0x00000000u, 0x00021602u, 0x30420001u, 0x10400003u,
   0x00000000u, 0x1000FFF9u, 0xAC802060u, 0x8C821814u, 0x00000000u, 0x00021682u,
   0x30420001u, 0x14400003u, 0x00000000u, 0x1000FFF9u, 0xAC802060u, 0x3C027F00u,
   0xAC8210F4u, 0x03E00008u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u
};

#define GPU_FREE_ROUTINE_WORDS 64
#define GPU_FREE_RESULTS 8

static int gpu_free_run(struct core *c, const patch_manager_patch_t *p,
      int on, int section, int work, uint32_t *res)
{
   uint8_t *ram;
   unsigned i;

   opt_value = on ? p->values[0].value : NULL;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   if (on)
      plant(ram, p);
   c->run();
   c->run();
   /* the game's packet: green over 320x240 at (0,0); the routine's:
    * blue over 64x16 at (64,256) */
   wr32(ram, 0x600, 0x03FFFFFFu);
   wr32(ram, 0x604, 0x0200FF00u);
   wr32(ram, 0x608, 0x00000000u);
   wr32(ram, 0x60C, 0x00F00140u);
   wr32(ram, 0x680, 0x03FFFFFFu);
   wr32(ram, 0x684, 0x02FF0000u);
   wr32(ram, 0x688, 0x01000040u);
   wr32(ram, 0x68C, 0x00100040u);
   wr32(ram, 0x404, (uint32_t)section);
   wr32(ram, 0x408, (uint32_t)work);
   wr32(ram, 0x40C, section ? 0x80000800u
         : p->code_address + 4 * (p->code_words - GPU_FREE_ROUTINE_WORDS));
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
      c->run();
   for (i = 0; i < GPU_FREE_RESULTS; i++)
      res[i] = rd32(ram, 0x500 + 4 * i);
   res[0] &= 0xFFFFu;
   res[1] &= 0xFFFFu;
   res[4] &= 0xFFFFu;
   res[5] &= 0xFFFFu;
   res[6] &= 0xFFFFu;
   res[7] &= 0xFFFFu;
   i = rd32(ram, 0x418) == 1 && (!work
         || (rd32(ram, 0x700) == 0x00FFFFFFu && rd32(ram, 0x73C) == 0x738u));
   unload(c);
   return (int)i;
}

/* A list of random drawing commands for the program above, from 0x680 on,
 * its packets at 0x20000: polygons, lines, polylines and rectangles of
 * every kind, texture and settings between them, uploads and copies. cut:
 * the packets' lengths: 1 a word each, so that each comes to the GPU
 * before the command it is part of is whole; else at random, some with
 * commands whole and some that end within one */
static const uint8_t *state_section(const uint8_t *st, size_t size,
      const char *name, uint32_t *bytes);
static uint32_t packets_seed;

static uint32_t packets_rnd(void)
{
   packets_seed = packets_seed * 1103515245u + 12345u;
   return packets_seed >> 12;
}

static uint32_t packets_xy(void)
{
   return (packets_rnd() % 480u) << 16 | packets_rnd() % 600u;
}

static unsigned packets_command(uint32_t *w)
{
   uint32_t colour = packets_rnd() & 0xFFFFFFu;
   uint32_t cc     = 0x20u + packets_rnd() % 0x60u;
   unsigned n      = 0, i, corners;

   if (!(packets_rnd() & 15))
      switch (packets_rnd() & 3)
      {
         case 0:     /* the page and the window */
            w[n++] = 0xE1000000u | (packets_rnd() & 0x1FFu);
            w[n++] = 0xE2000000u | (packets_rnd() & 0x3Fu);
            return n;
         case 1:     /* the drawing area */
            w[n++] = 0xE3000000u | (packets_rnd() & 63u);
            w[n++] = 0xE4000000u | (256u + (packets_rnd() & 255u)) << 10
               | (512u + (packets_rnd() & 511u));
            return n;
         case 2:     /* a copy */
            w[n++] = 0x80000000u;
            w[n++] = packets_xy();
            w[n++] = packets_xy();
            w[n++] = 0x00100020u;
            return n;
         default:    /* an upload */
            w[n++] = 0xA0000000u;
            w[n++] = packets_xy();
            w[n++] = 0x00040004u;
            for (i = 0; i < 8; i++)
               w[n++] = packets_rnd() * 2654435761u;
            return n;
      }
   w[n++] = cc << 24 | colour;
   if (cc < 0x40u)
   {
      corners = (cc & 8) ? 4 : 3;
      for (i = 0; i < corners; i++)
      {
         if (i && (cc & 0x10))
            w[n++] = packets_rnd() & 0xFFFFFFu;
         w[n++] = packets_xy();
         if (cc & 4)
            w[n++] = (i == 1 ? packets_rnd() & 0x1FFu : packets_rnd() & 0x7FFFu)
               << 16 | (packets_rnd() & 0xFFFFu);
      }
   }
   else if (cc < 0x60u)
   {
      corners = (cc & 8) ? 2 + (packets_rnd() & 3) : 2;
      for (i = 0; i < corners; i++)
      {
         if (i && (cc & 0x10))
            w[n++] = packets_rnd() & 0xFFFFFFu;
         w[n++] = packets_xy();
      }
      if (cc & 8)
         w[n++] = 0x55555555u;
   }
   else
   {
      w[n++] = packets_xy();
      if (cc & 4)
         w[n++] = (packets_rnd() & 0x7FFFu) << 16 | (packets_rnd() & 0xFFFFu);
      if (!(cc & 0x18))
         w[n++] = 0x00200030u;
   }
   return n;
}

static int gpu_packets_run(struct core *c, const patch_manager_patch_t *p,
      int cut, uint32_t *hash)
{
   static uint32_t words[0x4000];
   uint32_t at = 0x680u, to = 0x20000u, i, n = 0, len;
   uint8_t *ram, *state;
   size_t size;
   uint32_t off = 0;

   packets_seed = 0x5EEDu;
   words[n++]   = 0xE3000000u;
   words[n++]   = 0xE407FFFFu;
   words[n++]   = 0xE5000000u;
   while (n < 0x3F00u)
      n += packets_command(words + n);

   opt_value = p->values[0].value;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   plant(ram, p);
   c->run();
   c->run();
   wr32(ram, 0x600, 0x00FFFFFFu);
   for (i = 0; i < n; i += len)
   {
      len = cut ? 1u : 1u + packets_rnd() % ((packets_rnd() & 1) ? 12u : 60u);
      if (len > n - i)
         len = n - i;
      /* (the first packet, where the program has it, is none) */
      wr32(ram, at, (at == 0x680u ? 0 : rd32(ram, at) & 0xFF000000u) | to);
      wr32(ram, to, len << 24);
      memcpy(ram + to + 4, words + i, len * 4);
      at  = to;
      to += 4 + len * 4;
   }
   wr32(ram, at, (rd32(ram, at) & 0xFF000000u) | 0xFFFFFFu);
   wr32(ram, 0x404, 1);
   wr32(ram, 0x408, 1);
   wr32(ram, 0x40C, 0x80000800u);
   wr32(ram, 0x400, 1);
   for (i = 0; i < 20 && !rd32(ram, 0x418); i++)
      c->run();
   i     = rd32(ram, 0x418) == 1;
   size  = c->serialize_size();
   state = (uint8_t *)malloc(size);
   *hash = 0;
   if (state && c->serialize(state, size))
   {
      const uint8_t *e = state_section(state, size, "GPU", &off);
      const uint8_t *end = e ? e + off : NULL;

      while (e && e < end)
      {
         const uint32_t bytes = rd32le(e + 1 + e[0]);
         const uint8_t *d     = e + 5 + e[0];

         if (e[0] == 13 && !memcmp(e + 1, "&GPURAM[0][0]", 13))
         {
            uint32_t k;
            for (k = 0; k < bytes; k++)
               *hash = (*hash ^ d[k]) * 16777619u;
         }
         e = d + bytes;
      }
   }
   free(state);
   unload(c);
   return (int)i;
}

static void gpu_packets_test(struct core *c, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t by_word = 0, whole = 0;

   write_bios(gpu_free_program,
         sizeof(gpu_free_program) / sizeof(gpu_free_program[0]));
   check(gpu_packets_run(c, p, 1, &by_word) && gpu_packets_run(c, p, 0, &whole)
         && by_word, "the free lists' test program runs");
   check(by_word == whole,
         "a free list draws the same however its packets are cut");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

static void gpu_free_test(struct core *c, const patch_manager_game_t *game)
{
   const patch_manager_patch_t *p = &game->patches[0];
   uint32_t without[GPU_FREE_RESULTS], with[GPU_FREE_RESULTS];
   int section;

   if (p->code_words < GPU_FREE_ROUTINE_WORDS)
      return;
   write_bios(gpu_free_program,
         sizeof(gpu_free_program) / sizeof(gpu_free_program[0]));
   for (section = 0; section < 2; section++)
   {
      int ok = gpu_free_run(c, p, 1, section, 0, without)
         && gpu_free_run(c, p, 1, section, 1, with);
      if (getenv("PM_GPU_FREE_VERBOSE"))
         printf("  %s: dma %u/%u idle %u/%u dicr %08x/%08x istat %08x/%08x"
               " vblank %u/%u pixels %04x %04x %04x / %04x %04x %04x\n",
               section ? "section" : "range",
               (unsigned)without[0], (unsigned)with[0],
               (unsigned)without[1], (unsigned)with[1],
               (unsigned)without[2], (unsigned)with[2],
               (unsigned)without[3], (unsigned)with[3],
               (unsigned)without[4], (unsigned)with[4],
               (unsigned)without[5], (unsigned)without[6],
               (unsigned)without[7], (unsigned)with[5],
               (unsigned)with[6], (unsigned)with[7]);
      check(ok, section
            ? "the free GPU test program runs, a section's DMA done"
            : "the free GPU test program runs, the patch code's DMA done");
      if (!ok)
         continue;
      check(without[0] && with[0] == without[0],
            "free work leaves the game's DMA its time");
      check(without[1] && with[1] == without[1],
            "free work leaves the game's drawing its time");
      check(with[4] == without[4],
            "free work leaves the vertical blank where it was");
      check(with[2] == without[2] && with[3] == without[3],
            "free work leaves the DMA's and the interrupts' flags alone");
      check(with[5] == 0x03E0u && without[5] == 0x03E0u,
            "the game's drawing is drawn");
      check(with[6] == 0x001Fu && with[7] == 0x7C00u
            && !without[6] && !without[7],
            "the free work's drawing is drawn");
   }
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}


/* A free section opened with 2 puts the console's RAM, the GTE's
 * registers and the scratchpad back as they were when it closes; one
 * opened with 1 leaves what was done in it
 * (tools/patch_manager/keep_test.S) */
static const uint32_t keep_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x40026000u, 0x3C014000u, 0x00411025u, 0x40826000u,
   0x00000000u, 0x8D420400u, 0x00000000u, 0x1040FFFDu, 0x00000000u, 0x3C021234u,
   0x34425678u, 0x48C20000u, 0x34030ABCu, 0x48834800u, 0xAD020000u, 0xAD420600u,
   0x8D4E0404u, 0x00000000u, 0xAD0E2068u, 0x48C00000u, 0x48804800u, 0xAD000000u,
   0xAD400600u, 0xAD002068u, 0x48420000u, 0x48034800u, 0xAD420500u, 0xAD430504u,
   0x8D020000u, 0x00000000u, 0xAD420508u, 0x8D420600u, 0x00000000u, 0xAD42050Cu,
   0x34020001u, 0xAD420418u, 0x1000FFFFu, 0x00000000u
};

static int keep_run(struct core *c, uint32_t mode, uint32_t *res)
{
   uint8_t *ram;
   unsigned i;

   opt_value = lane_on;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   c->run();
   wr32(ram, 0x404, mode);
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
      c->run();
   for (i = 0; i < 4; i++)
      res[i] = rd32(ram, 0x500 + 4 * i);
   i = rd32(ram, 0x418) == 1;
   unload(c);
   return (int)i;
}

static void keep_test(struct core *c)
{
   uint32_t res[4];

   write_bios(keep_program, sizeof(keep_program) / sizeof(keep_program[0]));
   check(keep_run(c, 2, res) && res[0] == 0x12345678u && res[1] == 0xABCu
         && res[2] == 0x12345678u && res[3] == 0x12345678u,
         "a section opened with 2 puts the RAM, the GTE and the scratchpad back");
   check(keep_run(c, 1, res) && !res[0] && !res[1] && !res[2] && !res[3],
         "a section opened with 1 leaves them as it made them");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* Every kind of store made in a section opened with 2, each to a page of
 * its own, from code the dynarec has compiled
 * (tools/patch_manager/keep_store_test.S) */
static const uint32_t keep_store_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x40026000u, 0x3C014000u, 0x00411025u, 0x40826000u,
   0x3C020800u, 0xAD0210F0u, 0x8D420400u, 0x00000000u, 0x1040FFFDu, 0x0040B825u,
   0x3C108001u, 0x3C115A5Au, 0x3631A5A5u, 0x00009025u, 0x00009825u, 0x0000A025u,
   0x34150100u, 0x261D6000u, 0x261C7000u, 0x3C168002u, 0x02002025u, 0x3405000Eu,
   0xAC910000u, 0x24A5FFFFu, 0x14A0FFFDu, 0x24841000u, 0x34020002u, 0xAD022068u,
   0x16E00002u, 0xAAC0C003u, 0x00000000u, 0x16E00002u, 0xBAC0D000u, 0x00000000u,
   0x04110028u, 0x00000000u, 0x04110018u, 0x00000000u, 0x38633FFFu, 0x02639825u,
   0x34020003u, 0xAD022068u, 0x04110012u, 0x00000000u, 0x02439025u, 0x0411001Du,
   0x00000000u, 0xAD002068u, 0x0411000Cu, 0x00000000u, 0x02439025u, 0x26B5FFFFu,
   0x16A0FFDFu, 0x00000000u, 0xAD520500u, 0xAD530504u, 0xAD540508u, 0x34020001u,
   0xAD420418u, 0x1000FFFFu, 0x00000000u, 0x02002025u, 0x00001825u, 0x34050001u,
   0x8C820000u, 0x24841000u, 0x10510002u, 0x00000000u, 0x00651825u, 0x00052840u,
   0x2CA24000u, 0x1440FFF8u, 0x00000000u, 0x03E00008u, 0x00000000u, 0x3C198001u,
   0x48804800u, 0x48805000u, 0x340B8001u, 0x3C0C1234u, 0xAF200000u, 0x358C5678u,
   0x3C0D1235u, 0xA7201000u, 0x25ADFFFFu, 0x000B7400u, 0xA3202000u, 0x000E7403u,
   0xAB203003u, 0xBB204000u, 0xEB295000u, 0xAFA00000u, 0xAF800000u, 0x17200002u,
   0xAEC08000u, 0x00000000u, 0x17200002u, 0xEACA9000u, 0x00000000u, 0x3C0F1234u,
   0x35EF5678u, 0x018F6026u, 0x000C602Bu, 0x028CA021u, 0x3C0F1234u, 0x35EFFFFFu,
   0x01AF6826u, 0x000D682Bu, 0x028DA021u, 0x240F8001u, 0x01CF7026u, 0x000E702Bu,
   0x028EA021u, 0x3C0F0001u, 0x35EFA004u, 0xAD0F10E0u, 0x340F0002u, 0xAD0F10E4u,
   0x3C0F1100u, 0x35EF0002u, 0xAD0F10E8u, 0x8D0F10E8u, 0x3C180100u, 0x01F87824u,
   0x15E0FFFCu, 0x00000000u, 0x3C0FA001u, 0x35EFB000u, 0x03E00008u, 0xADE00000u,
};

static void keep_store_test(struct core *c)
{
   uint8_t *ram;
   unsigned i;

   write_bios(keep_store_program,
         sizeof(keep_store_program) / sizeof(keep_store_program[0]));
   opt_value = lane_on;
   if (load(c, "pm_patched.cue")
         && (ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM)))
   {
      c->run();
      wr32(ram, 0x400, 1);
      for (i = 0; i < 120 && !rd32(ram, 0x418); i++)
         c->run();
      if (getenv("PM_VERBOSE"))
         printf("  section's stores: %04x not put back, %04x not made,"
               " %u registers wrong, %u frames\n",
               (unsigned)rd32(ram, 0x500), (unsigned)rd32(ram, 0x504),
               (unsigned)rd32(ram, 0x508), i);
      check(rd32(ram, 0x418) == 1 && !rd32(ram, 0x504),
            "a section's stores of every kind are made");
      check(rd32(ram, 0x418) == 1 && !rd32(ram, 0x500),
            "what a section's stores of every kind wrote is put back");
      check(rd32(ram, 0x418) == 1 && !rd32(ram, 0x508),
            "a register set in two steps is right with a section's store"
            " between them");
      unload(c);
   }
   else
      check(0, "the section's stores test program runs");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* Free work drawn while the game is half way through a quad
 * (tools/patch_manager/lane_quad_test.S): the game's quad is finished
 * from its own vertices, the free work's quad drawn too and nothing
 * between them, inline and on the GPU thread alike */
static const uint32_t lane_quad_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0xAD001074u, 0xAD001814u, 0x3C02E100u, 0x34420400u,
   0xAD021810u, 0x3C02E300u, 0xAD021810u, 0x3C02E407u, 0x3442FFFFu, 0xAD021810u,
   0x3C02E500u, 0xAD021810u, 0x3C02E600u, 0xAD021810u, 0x3C020200u, 0xAD021810u,
   0xAD001810u, 0x3C020040u, 0x34420100u, 0xAD021810u, 0x8D420400u, 0x00000000u,
   0x1040FFFDu, 0x00000000u, 0x3C033800u, 0x346300FFu, 0xAD031810u, 0xAD001810u,
   0x340300FFu, 0xAD031810u, 0x34020020u, 0xAD021810u, 0xAD031810u, 0x3C020020u,
   0xAD021810u, 0x34040FA0u, 0x1480FFFFu, 0x2484FFFFu, 0x34020001u, 0xAD022068u,
   0x3C033800u, 0x3463FF00u, 0xAD031810u, 0x34020080u, 0xAD021810u, 0x3403FF00u,
   0xAD031810u, 0x340200A0u, 0xAD021810u, 0xAD031810u, 0x3C020020u, 0x34420080u,
   0xAD021810u, 0xAD031810u, 0x3C020020u, 0x344200A0u, 0xAD021810u, 0xAD002068u,
   0x340300FFu, 0xAD031810u, 0x3C020020u, 0x34420020u, 0xAD021810u, 0x34040FA0u,
   0x1480FFFFu, 0x2484FFFFu, 0x3C05001Cu, 0x0FF00054u, 0x34A5001Cu, 0xAD420500u,
   0x3C050018u, 0x0FF00054u, 0x34A50064u, 0xAD420504u, 0x3C05000Au, 0x0FF00054u,
   0x34A50096u, 0xAD420508u, 0x34020001u, 0xAD420418u, 0x1000FFFFu, 0x00000000u,
   0x3C020100u, 0xAD021810u, 0x3C02C000u, 0xAD021810u, 0xAD051810u, 0x3C020001u,
   0x34420002u, 0xAD021810u, 0x8D021810u, 0x03E00008u, 0x3042FFFFu, 0x00000000u,
};

static int lane_quad_run(struct core *c, const char *thread, uint32_t *res)
{
   const char *key = extra_key, *value = extra_value;
   uint8_t *ram;
   unsigned i;
   int ok;

   extra_key   = OPT_GPU_THREAD;
   extra_value = thread;
   opt_value   = lane_on;
   ok          = load(c, "pm_patched.cue");
   extra_key   = key;
   extra_value = value;
   if (!ok)
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      unload(c);
      return 0;
   }
   c->run();
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
      c->run();
   for (i = 0; i < 3; i++)
      res[i] = rd32(ram, 0x500 + 4 * i);
   ok = rd32(ram, 0x418) == 1;
   unload(c);
   return ok;
}

static void lane_quad_test(struct core *c)
{
   static const char *const threads[] = { "disabled", "2" };
   uint32_t res[3];
   unsigned i;

   write_bios(lane_quad_program,
         sizeof(lane_quad_program) / sizeof(lane_quad_program[0]));
   for (i = 0; i < 2; i++)
   {
      int ok = lane_quad_run(c, threads[i], res);
      if (getenv("PM_VERBOSE"))
         printf("  quad, GPU thread %s: %04x %04x %04x\n", threads[i],
               (unsigned)res[0], (unsigned)res[1], (unsigned)res[2]);
      check(ok && res[0] == 0x001Fu,
            "a quad half way through free work is finished from its own"
            " vertices");
      check(ok && res[1] == 0, "nothing is drawn between the two quads");
      check(ok && res[2] == 0x03E0u, "the free work's quad is drawn");
   }
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* Wait for the host to open the section, report that it is open, then
 * wait for permission to close it. Read the restored word as the guest. */
static const uint32_t cheat_section_program[] = {
   0x3C081F80u, 0x3C0A8000u,
   0x8D420400u, 0, 0x1040FFFDu, 0, /* wait at RAM[400] */
   0x34020002u, 0xAD022068u,        /* open a RAM-restoring section */
   0x34020022u, 0xA1420FFFu,        /* touch only the first page at 0xFFF */
   0x3402BEEFu, 0xAD420600u,        /* live RAM differs from the kept copy */
   0x34020001u, 0xAD420410u,        /* RAM[410] = open */
   0xAD002060u,                     /* idle until next event */
   0x8D420420u, 0, 0x1040FFFCu, 0, /* wait at RAM[420] */
   0xAD002068u,                     /* close the section */
   0x8D420600u, 0, 0xAD420500u,     /* RAM[500] = restored word */
   0x34020001u, 0xAD420418u,        /* RAM[418] = closed */
   0x8D420430u, 0, 0x1040FFFDu, 0, /* wait at RAM[430] before opening again */
   0x1000FFE4u, 0
};

static void cheat_section_case(struct core *c, uint32_t kept,
      uint32_t live, uint32_t expected, bool load_state, bool split_page)
{
   uint8_t *ram, *state = NULL;
   size_t size;
   unsigned i;

   if (!load(c, "pm_patched.cue"))
   {
      check(0, "load cheat section fixture");
      return;
   }
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c->run();
   wr32(ram, 0x600, kept);
   /* A false guard keeps the code from modifying either fixture value. */
   if (split_page)
   {
      ram[0xFFF] = 0xFE;
      ram[0x1000] = 0x22;
      c->cheat_set(0, true, "A4000604 ABCDEF12 A7000FFF 11112222 00000000 FFFF");
   }
   else
      c->cheat_set(0, true, "A4000604 ABCDEF12 A7000600 11112222 00000000 FFFF");
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x410); i++)
      c->run();
   check(rd32(ram, 0x410) == 1 && !rd32(ram, 0x418),
         "guest opened the RAM-restoring section and is waiting");
   if (split_page)
   {
      check(ram[0xFFF] == 0x22 && ram[0x1000] == 0x22,
            "guest made the live halfword match on just one page");
      c->cheat_set(0, false, NULL);
      check(ram[0xFFF] == 0x11 && ram[0x1000] == 0x11,
            "disable restores both live bytes");
      wr32(ram, 0x420, 1);
      for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
         c->run();
      check(rd32(ram, 0x418) == 1 && ram[0xFFF] == 0xFE && ram[0x1000] == 0x22,
            "closing preserves the whole kept halfword across pages");
      goto done;
   }
   if (load_state)
   {
      check(rd32(ram, 0x600) == 0xBEEF && kept != 0xBEEF,
            "save while live RAM and kept RAM have different values");
      size = c->serialize_size();
      state = (uint8_t *)malloc(size);
      if (!state || !c->serialize(state, size))
      {
         check(0, "save the open section");
         goto done;
      }
      wr32(ram, 0x420, 1);
      for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
         c->run();
      check(rd32(ram, 0x418) == 1 && rd32(ram, 0x500) == kept,
            "first close proves the kept value differs from the saved live value");
      wr32(ram, 0x600, 0xFACE);
      wr32(ram, 0x410, 0);
      wr32(ram, 0x418, 0);
      wr32(ram, 0x420, 0);
      wr32(ram, 0x430, 1);
      for (i = 0; i < 10 && !rd32(ram, 0x410); i++)
         c->run();
      check(rd32(ram, 0x410) == 1 && !rd32(ram, 0x418),
            "guest opened a second section with different kept RAM");
      wr32(ram, 0x420, 1);
      for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
         c->run();
      check(rd32(ram, 0x418) == 1 && rd32(ram, 0x500) == 0xFACE,
            "guest closed the second section and read its distinct kept RAM");
      if (!c->unserialize(state, size))
      {
         check(0, "load the open section");
         goto done;
      }
      check(rd32(ram, 0x410) == 1 && rd32(ram, 0x600) == 0xBEEF,
            "loading the open section restores its separate live value");
      check(!rd32(ram, 0x418), "loading returns to before the guest closed the section");
   }
   wr32(ram, 0x600, live);
   c->cheat_set(0, false, NULL);
   check(rd32(ram, 0x600) == (live == 0x2222 ? 0x1111 : live),
         "disable restores a matching live value and preserves a third value");
   wr32(ram, 0x420, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
      c->run();
   if (rd32(ram, 0x500) != expected)
      printf("  guest read %04X after close, expected %04X\n",
            (unsigned)rd32(ram, 0x500), (unsigned)expected);
   check(rd32(ram, 0x418) == 1 && rd32(ram, 0x500) == expected,
         "the guest reads the expected value after the section closes");
done:
   free(state);
   unload(c);
}

static void cheat_parser_test(struct core *c)
{
   static const char * const invalid[] = {
      "D0093014 80093016BEEF", "E0093014 80093016BEEF",
      "50000202 80093016BEEF", "C2090000 80093016BEEF",
      "A7000600 80093016BEEF", "A6000600 80093016BEEF",
      "90000600 80093016BEEF", "A8000600 11112222 80093016BEEF",
      "A800060011112222 80093016BEEF",
      "C2090000 0001 FF093016 12345678",
      "C2000600 0001 80000700DEADBEEF",
      "80093016BEEF 80000600 0",
      "00000000 80093016BEEF",
      "A77FFFFF 11112222",
      "D0093014 0001 FF0930160000 80093016BEEF",
      "80093016BEEF C2000600 0002 0xF6000000+0x00000000",
      "80093016BEEF 50000202 0001 0xF6000000+0x00000000",
      "80093016BEEF 50000202 0001 50000302 0002",
      "80093016BEEF 50000100 0000 C2000600 0002",
      "80093016BEEF 0x", "80093016BEEF 0X",
      "80093016BEEF 0x+0 80000720 CAFE",
      "80093016BEEF 0x0", "80093016BEEF 0X0X0",
      "80093016BEEF 80000720 0x0xCAFE",
      "80093016BEEF 80000720 0x0 xCAFE",
      "0x0xA4000604+0xABCDEF12 80000720 CAFE",
      "12345", "80093016BEEF 12345", "0", "", NULL
   };
   const char *guarded = "A4000604 ABCDEF12 A7000600 11112222 00000000 FFFF";
   char *long_code;
   uint8_t *ram;
   unsigned i;
   bool long_ok = true;

   if (!load(c, "pm_patched.cue"))
   {
      check(0, "load cheat parser fixture");
      return;
   }
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c->run();
   wr32(ram, 0x600, 0x1111);
   wr32(ram, 0x604, 0xABCDEF12u);
   c->cheat_set(0, true, guarded);
   c->run();
   check(rd32(ram, 0x600) == 0x2222, "guarded A7 applies");

   wr32(ram, 0x604, 0);
   for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
   {
      wr32(ram, 0x604, 0);
      c->cheat_set(0, true, invalid[i]);
      c->run();
      check(rd32(ram, 0x600) == 0x2222 && !rd32(ram, 0x93014) && !rd32(ram, 0x720),
            "malformed enabled replacement preserves the slot and its RAM");
      wr32(ram, 0x600, 0x1111);
      wr32(ram, 0x604, 0xABCDEF12u);
      c->run();
      check(rd32(ram, 0x600) == 0x2222,
            "the previously installed slot still applies after a rejected replacement");
      if (rd32(ram, 0x600) != 0x2222)
      {
         c->cheat_set(0, true, guarded);
         c->run();
      }
      wr32(ram, 0x93014, 0);
      wr32(ram, 0x720, 0);
   }
   wr32(ram, 0x604, 0);
   c->cheat_set(0, true, guarded);
   c->run();
   check(rd32(ram, 0x600) == 0x2222, "identical resubmission has no undo");
   c->cheat_set(0, false, NULL);
   check(rd32(ram, 0x600) == 0x1111, "explicit disable still restores A7");

   c->cheat_set(0, true,
         "80000000 80093010 1234 FF0930129999 0x80093014 5678 "
         "50000202 0100 80093020 1000 50000204 0100 90093024 FFFFFF01 0+0");
   c->run();
   check(rd32(ram, 0x93010) == 0x1234 && rd32(ram, 0x93014) == 0x5678,
         "recover a split code, accept a legacy 0x prefix and skip standalone unknown");
   check(rd32(ram, 0x93020) == 0x10001000 &&
         rd32(ram, 0x93024) == 0xFFFFFF01u && rd32(ram, 0x93028) == 1,
         "50/80 keeps the legacy increment and 50/90 uses all 16 bits");
   c->cheat_reset();

   wr32(ram, 0x600, 0);
   wr32(ram, 0x700, 0);
   c->cheat_set(0, true,
         "50000202 0001 D0000600 1234 0xF6000000+0x00000000 0+0 80000700 0010");
   c->run();
   check(!rd32(ram, 0x700), "reserved padding preserves a false slide condition");
   wr32(ram, 0x600, 0x1234);
   c->run();
   check(rd32(ram, 0x700) == 0x00110010, "a legacy slide can cross reserved padding");
   c->cheat_reset();

   c->cheat_set(0, true, "C2000600 0002 0xF6000000+0x00000000 0+0 80000708 0000");
   c->run();
   check(rd32(ram, 0x708) == 0x1234, "a legacy copy can cross reserved padding");
   c->cheat_reset();

   c->cheat_set(0, true, "50000204 0001 50000302 0002 80000710 0010");
   c->run();
   check(rd32(ram, 0x710) == 0x00120010 && rd32(ram, 0x714) == 0x0014,
         "a second slide replaces the count and strides of the first");
   c->cheat_reset();

   c->cheat_set(0, true, "50000100 0000 C2000600 0002 80000718 0000");
   c->run();
   check(rd32(ram, 0x718) == 0x1234, "a copy after a slide uses its own count and strides");
   c->cheat_reset();

   wr32(ram, 0x600, 0);
   wr32(ram, 0x700, 0);
   c->cheat_set(0, true, "50000202 0001 D0000600 1234 80000700 0010");
   c->run();
   check(!rd32(ram, 0x700), "a false condition skips the entire slide");
   wr32(ram, 0x600, 0x1234);
   c->run();
   check(rd32(ram, 0x700) == 0x00110010, "a condition can follow the legacy slide prefix");
   c->cheat_reset();

   c->cheat_set(0, true, "0xA4000604 0xABCDEF12 80000704BEEF 00000000 FFFF");
   c->run();
   check(!rd32(ram, 0x704), "a prefixed A4 with a false guard skips the write");
   wr32(ram, 0x604, 0xABCDEF12u);
   c->run();
   check(rd32(ram, 0x704) == 0xBEEF, "a prefixed A4 with a matching guard allows the write");
   c->cheat_reset();

   c->cheat_set(0, true, "80000604 0000xA4000604+0xABCDEF12 80000720 BEEF");
   c->run();
   check(rd32(ram, 0x604) == 0xABCD0000u && !rd32(ram, 0x720),
         "a trailing zero in the preceding operand cannot hide an A4 guard");
   c->cheat_reset();
   wr32(ram, 0x720, 0);
   c->cheat_set(0, true, "80000604 0001xA4000604+0xABCDEF12 80000720 BEEF");
   c->run();
   check(rd32(ram, 0x604) == 0xABCD0001u && !rd32(ram, 0x720),
         "a different preceding operand takes the same A4 guard path");
   c->cheat_reset();
   c->cheat_set(0, true, "80000604 EF12xA4000604+0xABCDEF12 80000720 BEEF");
   c->run();
   check(rd32(ram, 0x604) == 0xABCDEF12u && rd32(ram, 0x720) == 0xBEEF,
         "a matching A4 guard still allows the write after a separator");
   c->cheat_reset();

   c->cheat_set(0, true, "50000202 0101 10093034 0001");
   c->run();
   check(rd32(ram, 0x93034) == 0x00020001,
         "legacy increment slide uses the low byte of the step");
   c->cheat_reset();

   c->cheat_set(0, true,
         "D0093010 1234 0xF6000000+0x00000000 0+0 80093030 BEEF");
   wr32(ram, 0x93010, 0);
   c->run();
   check(!rd32(ram, 0x93030), "reserved padding preserves a false comparison");
   wr32(ram, 0x93010, 0x1234);
   c->run();
   check(rd32(ram, 0x93030) == 0xBEEF,
         "foreign universal-list padding leaves the Beetle condition pending");
   c->cheat_reset();

   c->cheat_set(0, true, "808FFFFF 1234");
   c->run();
   /* The last byte of mapped Patch Manager RAM can also be a legacy
    * boundary. Use an A4 on the last full word to observe the write. */
   c->cheat_set(1, true, "A48FFFFC 34000000 8009302C 9ABC");
   c->run();
   check(rd32(ram, 0x9302C) == 0x9ABC, "legacy 80 writes the mapped byte at a boundary");
   c->cheat_reset();

   wr32(ram, 0x600, 0x1234);
   c->cheat_set(0, true, "A7000600 12345678 A7000600 56789ABC");
   c->run();
   check(rd32(ram, 0x600) == 0x9ABC, "matching writes chain");
   c->cheat_reset();
   check(rd32(ram, 0x600) == 0x1234, "restore unwinds the chain");

   c->cheat_set(0, true, "A8000600 349A");
   c->run();
   check(rd32(ram, 0x600) == 0x129A, "A8 replaces only its matching byte");
   c->cheat_set(0, false, NULL);
   check(rd32(ram, 0x600) == 0x1234, "A8 disable restores only its matching byte");

   /* Slots apply in index order whatever order they come in: one set
    * before an installed later slot, then replaced by a longer one, then
    * by a shorter one; the later slot's write lands last each time. */
   c->cheat_set(1, true, "80000740 2222");
   c->cheat_set(0, true, "80000740 1111 80000744 1111");
   c->run();
   check(rd32(ram, 0x740) == 0x2222 && rd32(ram, 0x744) == 0x1111,
         "a slot set before an installed later slot applies before it");
   c->cheat_set(0, true, "80000740 3333 80000744 3333 80000748 3333");
   c->run();
   check(rd32(ram, 0x740) == 0x2222 && rd32(ram, 0x748) == 0x3333,
         "a longer replacement keeps its place before the later slot");
   wr32(ram, 0x744, 0);
   wr32(ram, 0x748, 0);
   c->cheat_set(0, true, "80000744 4444");
   c->cheat_set(1, true, "80000748 5555");
   c->run();
   check(rd32(ram, 0x744) == 0x4444 && rd32(ram, 0x748) == 0x5555,
         "shorter replacements of both slots apply");
   c->cheat_set(1, true, "80000744 6666");
   c->run();
   check(rd32(ram, 0x744) == 0x6666, "the later slot still writes last");
   c->cheat_reset();

   long_code = (char *)malloc(1000 * 13 + 1);
   if (long_code)
   {
      for (i = 0; i < 1000; i++)
         sprintf(long_code + 13 * i, "80%06X%04X ", 0x94000 + 4 * i, i + 1);
      c->cheat_set(0, true, long_code);
      c->run();
      for (i = 0; i < 1000; i++)
         if (rd32(ram, 0x94000 + 4 * i) != i + 1)
            long_ok = false;
      c->cheat_reset();
   }
   check(long_code && long_ok, "all 1,000 commands reach guest RAM");
   free(long_code);
   unload(c);

   if (!load(c, "pm_other.cue"))
   {
      check(0, "load fixture with no Patch Manager RAM");
      return;
   }
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c->run();
   ram[0x1FFFFF] = 0xA5;
   c->cheat_set(0, true, "907FFFFF 12345678");
   c->run();
   check(ram[0x1FFFFF] == 0xA5, "90 needs a fully mapped destination");
   c->cheat_set(0, true, "807FFFFF 1234");
   c->run();
   check(ram[0x1FFFFF] == 0x34, "80 still writes the last mapped byte");
   unload(c);
}

/* Warm two instructions through a mirror and sample them after external
 * writes. Only a changed RAM word may replace the cached instruction. */
static const uint32_t cheat_cache_program[] = {
   0x3C081F80u, 0x3C0A8000u,
   0x3C09FFFEu, 0x3C0B0001u, 0x356BE988u, 0xAD2B0130u, /* enable I-cache */
   0x3C108020u, 0x36100600u, 0x26110100u, /* $s0 = mirror+600, $s1 = mirror+700 */
   0x8D420400u, 0, 0x1040FFFDu, 0,        /* wait for code at RAM[600] and [700] */
   0x0200F809u, 0, 0xAD420500u,          /* warm both instructions and record $v0 */
   0x0220F809u, 0, 0xAD420504u,
   0x8D420404u, 0, 0x1040FFFDu, 0,        /* wait for the crossing write */
   0x0200F809u, 0, 0xAD420514u,
   0x8D420408u, 0, 0x1040FFFDu, 0,        /* wait for the crossing undo */
   0x0220F809u, 0, 0xAD420518u,
   0x8D42040Cu, 0, 0x1040FFFDu, 0,        /* wait to open the section */
   0x34020002u, 0xAD022068u,               /* open */
   0x3C022402u, 0x34420044u, 0xAD420700u, /* change only the second instruction */
   0xAD002068u,                           /* close */
   0x0200F809u, 0, 0xAD420508u,          /* execute both instructions again */
   0x0220F809u, 0, 0xAD42050Cu,
   0x34020001u, 0xAD420510u,
   0x8D420414u, 0, 0x1040FFFDu, 0,        /* wait for a change in the second word */
   0x0200F809u, 0, 0xAD42051Cu,
   0x8D42041Cu, 0, 0x1040FFFDu, 0,        /* wait for undo to change the second word */
   0x0220F809u, 0, 0xAD420520u,
   0x1000FFFFu, 0
};

static void cheat_cache_test(struct core *c)
{
   uint8_t *ram;
   unsigned offset, i;

   if (!write_bios(cheat_cache_program,
            sizeof(cheat_cache_program) / sizeof(cheat_cache_program[0])) ||
       !load(c, "pm_patched.cue"))
   {
      check(0, "load the instruction-cache fixture");
      return;
   }
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c->run();
   for (offset = 0x600; offset <= 0x700; offset += 0x100)
   {
      wr32(ram, offset, 0x24020011u); /* addiu $v0, $zero, 0x11 */
      wr32(ram, offset + 4, 0x03E00008u); /* jr $ra */
      wr32(ram, offset + 8, 0);
   }
   wr32(ram, 0x400, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x504); i++)
      c->run();
   check(rd32(ram, 0x500) == 0x11 && rd32(ram, 0x504) == 0x11,
         "guest warmed both instructions through a cached mirror");
   wr32(ram, 0x600, 0x24020022u);
   wr32(ram, 0x700, 0x24020033u);
   ram[0x5FF] = 0;
   c->cheat_set(0, true, "800005FF 22AA");
   c->run();
   check(ram[0x5FF] == 0xAA && rd32(ram, 0x600) == 0x24020022u,
         "crossing cheat changed the first word only");
   wr32(ram, 0x404, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x514); i++)
      c->run();
   check(rd32(ram, 0x514) == 0x11, "crossing cheat keeps the untouched cached word");

   ram[0x6FF] = 0xAA;
   c->cheat_set(0, true, "A70006FF 33BB33AA");
   c->cheat_set(0, false, NULL);
   check(ram[0x6FF] == 0xBB && rd32(ram, 0x700) == 0x24020033u,
         "crossing undo changed the first word only");
   wr32(ram, 0x408, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x518); i++)
      c->run();
   check(rd32(ram, 0x518) == 0x11, "crossing undo keeps the untouched cached word");

   wr32(ram, 0x40C, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x510); i++)
      c->run();
   check(rd32(ram, 0x510) == 1 && rd32(ram, 0x600) == 0x24020022u &&
         rd32(ram, 0x700) == 0x24020033u,
         "guest finished the section and RAM contains both host edits");
   check(rd32(ram, 0x508) == 0x11, "section close preserves an untouched cached word");
   check(rd32(ram, 0x50C) == 0x33, "section close refreshes the restored cached word");

   c->cheat_set(0, true, "800005FF 44AA");
   c->run();
   check(ram[0x5FF] == 0xAA && rd32(ram, 0x600) == 0x24020044u,
         "crossing cheat changed the second word only");
   wr32(ram, 0x414, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x51C); i++)
      c->run();
   check(rd32(ram, 0x51C) == 0x44, "crossing cheat refreshes the changed cached word");

   c->cheat_set(0, true, "A70006FF 55BB33BB");
   c->cheat_set(0, false, NULL);
   check(ram[0x6FF] == 0xBB && rd32(ram, 0x700) == 0x24020055u,
         "crossing undo changed the second word only");
   wr32(ram, 0x41C, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x520); i++)
      c->run();
   check(rd32(ram, 0x520) == 0x55, "crossing undo refreshes the changed cached word");
   unload(c);
}

static int cheat_mode(const char *core_path, const char *dynarec)
{
   const patch_manager_game_t *game = patch_manager_find("SCUS-94300");
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;

   if (!game || !h || !core_syms(h, &c) ||
       !write_bios(cheat_section_program,
            sizeof(cheat_section_program) / sizeof(cheat_section_program[0])) ||
       !write_disc("pm_patched", "cdrom:SCUS_943.00;1") ||
       !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
      return 1;
   extra_key = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   /* Free sections run only with a patch on */
   opt_key = game->patches[0].key;
   lane_on = game->patches[0].values[0].value;
   opt_value = lane_on;
   variable_size = 1;
   cheat_section_case(&c, 0x2222, 0x2222, 0x1111, true, false);
   cheat_section_case(&c, 0xCAFE, 0x2222, 0xCAFE, true, false);
   cheat_section_case(&c, 0x2222, 0xCAFE, 0x1111, true, false);
   cheat_section_case(&c, 0x2222, 0x2222, 0x1111, false, false);
   cheat_section_case(&c, 0, 0, 0, false, true);
   cheat_parser_test(&c);
   if (!strcmp(dynarec, "disabled"))
      cheat_cache_test(&c);
   variable_size = 0;
   return failures != 0;
}


/* A section opened while one is open is part of it: its close leaves the
 * first open, which puts the RAM back only as it closes
 * (tools/patch_manager/nest_test.S) */
static const uint32_t nest_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x8D420400u, 0x00000000u, 0x1040FFFDu,
   0x00000000u, 0x3C021234u, 0x34425678u, 0xAD420600u, 0x340E0002u,
   0xAD0E2068u, 0xAD400600u, 0x340E0001u, 0xAD0E2068u, 0xAD002068u,
   0x8D420600u, 0x00000000u, 0xAD420500u, 0xAD002068u, 0x8D420600u,
   0x00000000u, 0xAD420504u, 0x34020001u, 0xAD420418u, 0x1000FFFFu,
   0x00000000u, 0x00000000u, 0x00000000u
};

static void nest_test(struct core *c)
{
   uint32_t res[4];

   write_bios(nest_program, sizeof(nest_program) / sizeof(nest_program[0]));
   check(keep_run(c, 2, res) && !res[0],
         "a section opened inside one leaves it open as it closes");
   check(res[1] == 0x12345678u,
         "the first section puts the RAM back as it closes");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* What a section opened with 2 puts back is all the section changed:
 * words, bytes and halves the processor stored in many pages, an ordering
 * table the DMA cleared, the GTE and the scratchpad; and a state saved
 * while the section is open goes on to the same end, also loaded by the
 * other CPU core (tools/patch_manager/section_test.S) */
static const uint32_t section_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x40026000u, 0x3C014000u, 0x00411025u, 0x40826000u,
   0x00000000u, 0x00008025u, 0x00008825u, 0x00009025u, 0x3C020800u, 0xAD0210F0u,
   0x8D420400u, 0x00000000u, 0x1040FFFDu, 0x00000000u, 0x3C021234u, 0x34425678u,
   0x48C20000u, 0x34030ABCu, 0x48834800u, 0xAD020000u, 0x34020001u, 0xAD420410u,
   0x8D420408u, 0x00000000u, 0x1040FFFDu, 0x00000000u, 0x8D4E0404u, 0x8D580424u,
   0x8D590428u, 0xAD0E2068u, 0x48C00000u, 0x48804800u, 0xAD000000u, 0x3C0B8010u,
   0x3C0C8018u, 0xAD6B0000u, 0x256B1004u, 0x0179102Bu, 0x1440FFFCu, 0x00000000u,
   0x3402005Au, 0xA1821001u, 0x3402A55Au, 0xA5822002u, 0x3C02CAFEu, 0x3442F00Du,
   0xA9823004u, 0xB9823001u, 0x3C020019u, 0x34420040u, 0xAD0210E0u, 0x34020010u,
   0xAD0210E4u, 0x3C021100u, 0x34420002u, 0xAD0210E8u, 0x34020001u, 0xAD42041Cu,
   0x8D42042Cu, 0x00000000u, 0x1040000Au, 0x00000000u, 0x34020003u, 0xAD022068u,
   0x48500000u, 0x8D110000u, 0x3C028010u, 0x8C520000u, 0x48C00000u, 0xAD000000u,
   0xAC480000u, 0x8D4F0414u, 0x00000000u, 0x11E00006u, 0x00000000u, 0xAD002060u,
   0x8D420420u, 0x00000000u, 0x1040FFFCu, 0x00000000u, 0xAD002068u, 0x2718FFFFu,
   0x1F00FFCAu, 0x00000000u, 0x48420000u, 0x48034800u, 0xAD420500u, 0xAD430504u,
   0x8D020000u, 0x00000000u, 0xAD420508u, 0xAD500510u, 0xAD510514u, 0xAD520518u,
   0x34020001u, 0xAD420418u, 0x1000FFFFu, 0x00000000u
};

#define SECTION_RAM 0x200000

/* The program writes 3 to the port in its section */
static uint32_t section_back;

/* The program run to its end: the RAM as it was before the section in
 * before, as it is after in after. wait: it waits in the section, where a
 * state is saved (to state, *size its size) or, when *size is set, the
 * one given is loaded in place of running to there. times sections are
 * made, each storing in the pages up to the address end */
static int section_run_n(struct core *c, uint32_t mode, int wait,
      uint8_t *before, uint8_t *after, uint8_t *state, size_t *size,
      uint32_t times, uint32_t end)
{
   uint8_t *ram;
   unsigned i;
   int ok = 0;

   opt_value = lane_on;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   c->run();
   if (state && *size)
   {
      c->run();
      if (!c->unserialize(state, *size))
      {
         unload(c);
         return 0;
      }
   }
   else
   {
      wr32(ram, 0x404, mode);
      wr32(ram, 0x414, (uint32_t)wait);
      wr32(ram, 0x424, times);
      wr32(ram, 0x42C, section_back);
      wr32(ram, 0x428, end);
      wr32(ram, 0x400, 1);
      for (i = 0; i < 10 && !rd32(ram, 0x410); i++)
         c->run();
      wr32(ram, 0x408, 1);
      if (before)
         memcpy(before, ram, SECTION_RAM);
      if (wait)
      {
         for (i = 0; i < 10 && !rd32(ram, 0x41c); i++)
            c->run();
         if (!rd32(ram, 0x41c))
         {
            unload(c);
            return 0;
         }
         if (state)
         {
            *size = c->serialize_size();
            if (!*size || !c->serialize(state, *size))
            {
               unload(c);
               return 0;
            }
         }
      }
   }
   if (wait)
      wr32(ram, 0x420, 1);
   for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
      c->run();
   ok = rd32(ram, 0x418) == 1;
   memcpy(after, ram, SECTION_RAM);
   unload(c);
   return ok;
}

static int section_run(struct core *c, uint32_t mode, int wait,
      uint8_t *before, uint8_t *after, uint8_t *state, size_t *size)
{
   return section_run_n(c, mode, wait, before, after, state, size, 1,
         0x80180000u);
}

/* after is before but for what the program stores once the section is
 * closed */
static int section_put_back(const uint8_t *before, const uint8_t *after)
{
   uint32_t a;
   for (a = 0; a < SECTION_RAM; a += 4)
   {
      if (a == 0x418 || (a >= 0x500 && a < 0x51C))
         continue;
      if (rd32(before, a) != rd32(after, a))
      {
         if (getenv("PM_VERBOSE"))
            printf("  0x%06x: %08x before, %08x after\n", (unsigned)a,
                  (unsigned)rd32(before, a), (unsigned)rd32(after, a));
         return 0;
      }
   }
   return rd32(after, 0x500) == 0x12345678u && rd32(after, 0x504) == 0xABCu
      && rd32(after, 0x508) == 0x12345678u;
}

static void section_test(struct core *c, const char *dynarec)
{
   static uint8_t before[SECTION_RAM], after[SECTION_RAM], other[SECTION_RAM];
   static uint8_t state[32u << 20];
   size_t size = 0;

   write_bios(section_program,
         sizeof(section_program) / sizeof(section_program[0]));
   check(section_run(c, 2, 0, before, after, NULL, NULL)
         && section_put_back(before, after),
         "a section opened with 2 puts back all it changed");
   section_back = 1;
   check(section_run(c, 2, 0, before, after, NULL, NULL)
         && section_put_back(before, after)
         && rd32(after, 0x510) == 0x12345678u
         && rd32(after, 0x514) == 0x12345678u
         && rd32(after, 0x518) == rd32(before, 0x100000),
         "3 puts all of it back in the open section, which goes on");
   section_back = 0;
   check(section_run(c, 1, 0, before, after, NULL, NULL)
         && !rd32(after, 0x500) && !rd32(after, 0x504) && !rd32(after, 0x508)
         && rd32(after, 0x41c) == 1
         && rd32(after, 0x100000) == 0x80100000u
         && rd32(after, 0x17F1FC) == 0x8017F1FCu
         && after[0x181001] == 0x5A && rd32(after, 0x182000) == 0xA55A0000u
         && rd32(after, 0x183000) == 0xFEF00D00u
         && rd32(after, 0x183004) == (rd32(before, 0x183004) & 0xFFFFFF00u) + 0xCAu
         && rd32(after, 0x190040) == 0x0019003Cu
         && rd32(after, 0x190004) == 0x00FFFFFFu,
         "a section opened with 1 leaves all of it");
   check(section_run(c, 2, 1, before, after, state, &size)
         && section_put_back(before, after),
         "a section that waits puts back all it changed");
   check(size && section_run(c, 2, 1, NULL, other, state, &size)
         && !memcmp(after, other, SECTION_RAM),
         "a state saved in an open section goes on as the run did");
   if (getenv("PM_VERBOSE"))
   {
      /* what a section that puts back costs the host: 2000 of them, each
       * storing in 13 pages, against 2000 that put nothing back */
      clock_t t0 = clock(), t1, t2;
      int ok     = section_run_n(c, 2, 0, NULL, other, NULL, NULL, 2000,
            0x80108000u);
      t1 = clock();
      ok = ok && section_run_n(c, 1, 0, NULL, other, NULL, NULL, 2000,
            0x80108000u);
      t2 = clock();
      printf("  a section opened with 2: %.1f us of the host each%s\n",
            ((double)(t1 - t0) - (double)(t2 - t1)) * 1e6 / CLOCKS_PER_SEC
            / 2000.0, ok ? "" : " (not run to the end)");
   }
   /* and under the other CPU core */
   extra_value = strcmp(dynarec, "disabled") ? "disabled" : "execute";
   check(size && section_run(c, 2, 1, NULL, other, state, &size)
         && !memcmp(after, other, SECTION_RAM),
         "and loaded by the other CPU core");
   extra_value = dynarec;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* The BIOS image's program for code a section changes. It writes a routine
 * that returns 1 to 0x80010044, and in a section opened with 2 a word at
 * 0x80010000 and the routine's first, which now returns 2. Called there
 * 20000 times, longer than the dynarec runs at once, and once more when the
 * section has closed, it leaves what the last call in it and that one
 * returned at 0x500 and 0x504 */
static const uint32_t section_code_program[] = {
   0x3C081F80u, 0x3C0A8001u, 0x3C09FFFEu, 0x3C020001u, 0x3442E988u, 0xAD220130u,
   0x3C0B2402u, 0x35620001u, 0xAD420044u, 0x3C0203E0u, 0x34420008u, 0xAD420048u,
   0xAD40004Cu, 0xAD400000u, 0x3C0C8000u, 0x35590044u, 0x34124E20u, 0x34020002u,
   0xAD022068u, 0xAD420000u, 0x35620002u, 0xAD420044u, 0x0320F809u, 0x00000000u,
   0x2652FFFFu, 0x1E40FFFCu, 0x00408021u, 0xAD002068u, 0x0320F809u, 0x00000000u,
   0x00408821u, 0xAD900500u, 0xAD910504u, 0x34020001u, 0xAD820418u, 0x1000FFFFu,
   0x00000000u
};

static void section_code_test(struct core *c)
{
   uint8_t *ram;
   unsigned i;

   write_bios(section_code_program,
         sizeof(section_code_program) / sizeof(section_code_program[0]));
   opt_value = lane_on;
   if (load(c, "pm_patched.cue"))
   {
      ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
      for (i = 0; i < 10 && !rd32(ram, 0x418); i++)
         c->run();
      check(rd32(ram, 0x500) == 2, "a section runs the code it has changed");
      check(rd32(ram, 0x504) == 1 && rd32(ram, 0x10044) == 0x24020001u,
            "code a section has changed is as it was when it has closed");
      unload(c);
   }
   else
      check(0, "a disc for code a section changes");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* The BIOS image's program for a fault in a free section: fault_test.S,
 * which says what it leaves in RAM */
static const uint32_t fault_program[] = {
   0x3C0A8000u, 0x3C08BFC0u, 0x25080070u, 0x3C09BFC0u, 0x252900B4u, 0x01405825u,
   0x8D0C0000u, 0x25080004u, 0xAD6C0080u, 0x1509FFFCu, 0x256B0004u, 0x40806000u,
   0x00000000u, 0x3C081F80u, 0xAD001124u, 0x8D420400u, 0x00000000u, 0x1040FFFDu,
   0x00000000u, 0x3402DEADu, 0xAD420600u, 0x34020002u, 0xAD022068u, 0x34021234u,
   0xAD420600u, 0xAD420602u, 0x1000FFFFu, 0x00000000u, 0x3C0A8000u, 0x3C081F80u,
   0x8D0B1120u, 0x340D03E8u, 0x25ADFFFFu, 0x15A0FFFEu, 0x00000000u, 0x8D0C1120u,
   0x400D6800u, 0xAD4B0510u, 0xAD4C0514u, 0xAD4D0518u, 0x340E0001u, 0xAD4E0418u,
   0xAD002068u, 0x1000FFFFu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u
};

/* An address error in a section that keeps RAM: the section closes, what
 * it kept put back, and the handler the console runs then, which never
 * returns, has the console's time (on the interpreter: the dynarec takes
 * no address errors) */
static void fault_test(struct core *c, const char *dynarec)
{
   uint8_t *ram;
   unsigned i;

   if (strcmp(dynarec, "disabled"))
      return;
   write_bios(fault_program,
         sizeof(fault_program) / sizeof(fault_program[0]));
   opt_value = lane_on;
   if (!load(c, "pm_patched.cue"))
   {
      check(0, "a fault in a section: the disc loads");
      return;
   }
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (ram)
   {
      c->run();
      wr32(ram, 0x400, 1);
      for (i = 0; i < 10 && rd32(ram, 0x418) != 1; i++)
         c->run();
      c->run();
      if (getenv("PM_VERBOSE"))
         printf("  fault: counter %04x to %04x, cause %08x, 0x600 %08x\n",
               (unsigned)rd32(ram, 0x510), (unsigned)rd32(ram, 0x514),
               (unsigned)rd32(ram, 0x518), (unsigned)rd32(ram, 0x600));
      check(rd32(ram, 0x418) == 1
            && ((rd32(ram, 0x518) >> 2) & 0x1F) == 5,
            "a store at an odd address in a section is an address error");
      check(((rd32(ram, 0x514) - rd32(ram, 0x510)) & 0xFFFF) != 0,
            "the handler of a fault in a section has the console's time");
      check(rd32(ram, 0x600) == 0xDEAD,
            "and what the section kept is put back");
   }
   else
      check(0, "a fault in a section: the console's RAM");
   unload(c);
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

/* Free code and free sections (PATCH_MANAGER_FREE_PORT) on a CPU core */
/* Free work at the presents to come (PATCH_MANAGER_LATER_PORT): a routine
 * that changes every register and the memory the program's loop uses is run
 * at each present's start, and the loop comes to what it does without it, in
 * the same time (tools/patch_manager/later_test.S) */
static const uint32_t later_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0x3C024000u, 0x34420001u, 0x40826000u, 0x00000000u,
   0x8D420400u, 0x00000000u, 0x1040FFFDu, 0x00000000u, 0x3C0BA080u, 0xAD601000u,
   0x8D420408u, 0x00000000u, 0xAD621004u, 0x8D420404u, 0x00000000u, 0x10400007u,
   0x00000000u, 0x34030001u, 0xAD032068u, 0x3C03BFC0u, 0x24630114u, 0xAD032090u,
   0xAD002068u, 0x3C100004u, 0x361093E0u, 0x00008825u, 0x00009025u, 0x00009825u,
   0x0000A025u, 0xAD001124u, 0xAD001120u, 0x34020007u, 0xAD420600u, 0xAD020000u,
   0x48824800u, 0x8D420600u, 0x02509026u, 0x02228821u, 0x02300019u, 0x00001810u,
   0x02639821u, 0x8D0C0000u, 0x480D4800u, 0x24420003u, 0xAD420600u, 0x018D6021u,
   0x028CA021u, 0xAD100000u, 0x2610FFFFu, 0x1600FFF1u, 0x48904800u, 0x8D021120u,
   0xAD510500u, 0xAD520504u, 0xAD530508u, 0xAD54050Cu, 0x8D430600u, 0x3042FFFFu,
   0xAD430510u, 0xAD420514u, 0x8D621000u, 0x00000000u, 0xAD420518u, 0x34020001u,
   0xAD420418u, 0x1000FFFFu, 0x00000000u, 0x3C088000u, 0x3C091F80u, 0x34025A5Au,
   0xAD020600u, 0xAD220000u, 0x48824800u, 0x00420018u, 0x3C0AA080u, 0x8D431000u,
   0x8D441004u, 0x24630001u, 0xAD431000u, 0x0064282Bu, 0x2401FFFFu, 0x2406FFFFu,
   0x2407FFFFu, 0x240BFFFFu, 0x240CFFFFu, 0x240DFFFFu, 0x240EFFFFu, 0x240FFFFFu,
   0x2410FFFFu, 0x2411FFFFu, 0x2412FFFFu, 0x2413FFFFu, 0x2414FFFFu, 0x2415FFFFu,
   0x2416FFFFu, 0x2417FFFFu, 0x2418FFFFu, 0x2419FFFFu, 0x241CFFFFu, 0x241DFFFFu,
   0x241EFFFFu, 0x241FFFFFu, 0xAD252090u, 0x1000FFFFu, 0x00000000u
};

#define LATER_RESULTS 7

/* limit: the runs after which the routine asks for no more; 0: it is not
 * left at all. save: a state is saved after so many frames, and the results
 * are those of the run from it, loaded by the core started again */
static int later_run(struct core *c, uint32_t limit, unsigned save,
      uint32_t *res, unsigned *frames)
{
   uint8_t *ram, *st = NULL;
   size_t size = 0;
   unsigned i;
   int ok = 1;

   opt_value = lane_on;
   if (!load(c, "pm_patched.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   c->run();
   wr32(ram, 0x404, limit != 0);
   wr32(ram, 0x408, limit);
   wr32(ram, 0x400, 1);
   for (i = 0; i < 400 && !rd32(ram, 0x418); i++)
   {
      if (save && i == save)
      {
         size = c->serialize_size();
         st   = (uint8_t *)malloc(size ? size : 1);
         ok   = st && size && c->serialize(st, size);
         unload(c);
         if (!ok || !load(c, "pm_patched.cue"))
         {
            free(st);
            return 0;
         }
         ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         c->run();
         ok = c->unserialize(st, size);
         free(st);
      }
      c->run();
   }
   *frames = i;
   for (i = 0; i < LATER_RESULTS; i++)
      res[i] = rd32(ram, 0x500 + 4 * i);
   ok = ok && rd32(ram, 0x418) == 1;
   unload(c);
   return ok;
}

static void later_test(struct core *c)
{
   uint32_t without[LATER_RESULTS], with[LATER_RESULTS];
   unsigned frames = 0, n = 0;
   int ok;

   write_bios(later_program,
         sizeof(later_program) / sizeof(later_program[0]));
   ok = later_run(c, 0, 0, without, &n);
   check(ok && n > 12 && !without[6], "the loop runs for a while by itself");
   ok = later_run(c, 1000, 0, with, &frames);
   if (getenv("PM_VERBOSE"))
      printf("  free work left: %u runs in %u frames, time %u and %u\n",
            (unsigned)with[6], frames, (unsigned)with[5],
            (unsigned)without[5]);
   check(ok && frames == n && with[6] + 2 >= frames && with[6] <= frames,
         "free work left for the presents to come is run once in each");
   check(ok && !memcmp(with, without, 5 * sizeof(with[0])),
         "and the program's registers and memory are as without it");
   check(ok && with[5] == without[5], "and so is its time");
   ok = later_run(c, 3, 0, with, &frames);
   check(ok && with[6] == 3, "it is run no more once it says so");
   check(ok && !memcmp(with, without, 6 * sizeof(with[0])),
         "the program goes on as without it");
   ok = later_run(c, 12, 8, with, &frames);
   check(ok && with[6] == 12, "a state has the work that is left");
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
}

static int free_mode(const char *core_path, const char *serial,
      const char *dynarec)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   core_handle_t h                  = CORE_OPEN(core_path);
   struct core c;
   char boot[64];

   if (!game)
   {
      printf("FAIL: no patches for %s\n", serial);
      return 1;
   }
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   sprintf(boot, "cdrom:%.8s.%.2s;1", serial, serial + 8);
   if (!write_disc("pm_patched", boot)
         || !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
   {
      printf("FAIL: cannot write the discs\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   opt_key     = game->patches[0].key;
   lane_on     = game->patches[0].values[0].value;
   free_test(&c, game);
   wait_lines_test(&c, game);
   free_load_test(&c, game);
   gpu_free_test(&c, game);
   gpu_packets_test(&c, game);
   keep_test(&c);
   keep_store_test(&c);
   lane_quad_test(&c);
   nest_test(&c);
   later_test(&c);
   section_test(&c, dynarec);
   section_code_test(&c);
   fault_test(&c, dynarec);
   extra_key = extra_value = NULL;
   return failures != 0;
}

/* The CPU clock option leaves the console's devices their time: with the
 * CPU above its own clock a frame holds the same sound as at it (each span
 * of the CPU's clocks is brought to a device's with what it leaves over
 * carried, overclock_cpu_span_to_device; rounding each span up gave the
 * devices more time, a tenth of a percent at 230%), the CPU runs more in
 * it, and a run goes on from a savestate as it went on, whatever the core
 * that loads it had left over itself. On the BIOS program idle_loop, no
 * patches. */
static int clock_run(struct core *c, const char *scale, unsigned before,
      uint8_t *state, size_t *size, unsigned long *sound, uint32_t *turns)
{
   const uint8_t *ram;
   unsigned i;

   cpu_scale = scale;
   opt_value = NULL;
   if (!load(c, "pm_other.cue"))
      return 0;
   ram = (const uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   for (i = 0; i < before; i++)
      c->run();
   if (state && !*size)
   {
      *size = c->serialize_size();
      if (!*size || !c->serialize(state, *size))
         return 0;
   }
   else if (state && !c->unserialize(state, *size))
      return 0;
   audio_frames = 0;
   for (i = 0; i < 240; i++)
      c->run();
   *sound = audio_frames;
   *turns = rd32(ram, IDLE_COUNT);
   unload(c);
   cpu_scale = NULL;
   return 1;
}

static int clock_test(const char *core_path, const char *dynarec)
{
   static uint8_t state[32u << 20];
   static const char *const scales[] = { "150%", "230%", "450%" };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   unsigned long base, s, a, b;
   uint32_t base_turns, turns, ta, tb;
   size_t size = 0;
   unsigned i;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]))
         || !write_disc("pm_other", "cdrom:XXXX-000.00;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   check(clock_run(&c, NULL, 30, NULL, NULL, &base, &base_turns),
         "the console runs at its own clock");
   for (i = 0; i < sizeof(scales) / sizeof(scales[0]); i++)
   {
      check(clock_run(&c, scales[i], 30, NULL, NULL, &s, &turns),
            "the console runs with the CPU above its clock");
      if (getenv("PM_VERBOSE"))
         printf("  CPU %s: %lu samples in 240 frames (%lu at its own), "
               "%u turns (%u)\n", scales[i], s, base, (unsigned)turns,
               (unsigned)base_turns);
      /* 240 frames of 737.1375 samples: within one sample */
      check(s + 1 >= base && s <= base + 1,
            "a frame holds the console's sound under a CPU overclock");
      check(turns > base_turns, "and the CPU runs more in it");
   }
   {
      /* A state handed in a frontend's larger buffer (RetroArch's is the
       * fixed 16 MiB of a non-variable-size core) loads no slower than the
       * state alone: what follows its last section is not searched for
       * one a state may not have (the overclock's, the patches') */
      static uint8_t big[16u << 20];
      size_t n = 0;
      clock_t t0, t1, t2;
      unsigned k;
      cpu_scale = NULL;
      opt_value = NULL;
      if (load(&c, "pm_other.cue"))
      {
         n = c.serialize_size();
         memset(big, 0, sizeof(big));
         if (n && n <= sizeof(big) && c.serialize(big, n))
         {
            /* what the state holds: its header's count of bytes */
            size_t used = rd32(big, 20);
            if (!used || used > n)
               used = n;
            t0 = clock();
            for (k = 0; k < 40; k++)
               c.unserialize(big, used);
            t1 = clock();
            for (k = 0; k < 40; k++)
               c.unserialize(big, sizeof(big));
            t2 = clock();
            if (getenv("PM_VERBOSE"))
               printf("  40 loads: %ld clocks the state alone, %ld in 16 MiB\n",
                     (long)(t1 - t0), (long)(t2 - t1));
            check(t2 - t1 < 3 * (t1 - t0) + CLOCKS_PER_SEC / 100,
                  "a state in a larger buffer loads as fast as the state");
         }
         else
            check(0, "a state is made");
         unload(&c);
      }
   }
   check(clock_run(&c, "230%", 120, state, &size, &a, &ta)
         && clock_run(&c, "230%", 77, state, &size, &b, &tb)
         && a == b && ta == tb,
         "an overclocked run goes on from its savestate as it went on");
   if (getenv("PM_VERBOSE"))
      printf("  from the state: %lu and %lu samples, %u and %u turns\n",
            a, b, (unsigned)ta, (unsigned)tb);
   extra_key = extra_value = NULL;
   return failures != 0;
}

/* A patch that keeps the console's time (PATCH_MANAGER_STOCK_TIME; the
 * lane's own patch, of no game): at every setting, on an NTSC and a PAL
 * console, a program sees the vertical blanks, the horizontal blanks and
 * the system clock in a field, and the field bit, that it sees with the
 * patch off, a field holds the console's sound, the core presents the
 * setting's pictures in the console's fields, and the frontend is told
 * the setting's rate and the sample rate that plays the console's time at
 * it (tools/patch_manager/stock_test.S) */
static const uint32_t stock_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0xAD001074u, 0x34020100u, 0xAD021114u, 0x34020200u,
   0xAD021124u, 0x00008025u, 0x00008825u, 0x00009025u, 0x00009825u, 0x0000A025u,
   0x0000A825u, 0x0000B025u, 0x0000B825u, 0x8D021070u, 0x00000000u, 0x30420001u,
   0x1040FFFCu, 0x00000000u, 0x8D041110u, 0x8D051120u, 0x8D061814u, 0x2402FFFEu,
   0xAD021070u, 0x00901023u, 0x3042FFFFu, 0x00808025u, 0x02429021u, 0xAD420404u,
   0xAD52040Cu, 0x00B11023u, 0x3042FFFFu, 0x00A08825u, 0x02629821u, 0xAD420408u,
   0xAD530410u, 0x00063342u, 0x30C60001u, 0x10D50002u, 0x00C0A825u, 0x26D60001u,
   0xAD560414u, 0x8D420420u, 0x00000000u, 0x10400002u, 0x00000000u, 0xAD021814u,
   0x26940001u, 0x1000FFDDu, 0xAD540400u, 0x00000000u
};

struct stock_seen
{
   double fields;    /* vertical blanks the program counted */
   double presents;  /* pictures a field */
   double sound;     /* samples a field */
   double hblanks;   /* horizontal blanks a field */
   double eighths;   /* the system clock's eighths a field, 16 bits of them */
   double flips;     /* changes of the field bit a field */
   double fps, rate; /* what the frontend was told */
};

static int stock_run(struct core *c, const char *cue, const char *value,
      uint32_t gp1, struct stock_seen *seen)
{
   const uint8_t *ram;
   uint8_t *wram;
   uint32_t v0, h0, e0, x0;
   unsigned i;

   opt_value = value;
   if (!load(c, cue))
      return 0;
   wram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   ram  = wram;
   if (!ram)
      return 0;
   c->run();
   wr32(wram, 0x420, gp1);
   for (i = 0; i < 40; i++)
      c->run();
   v0 = rd32(ram, 0x400);
   h0 = rd32(ram, 0x40C);
   e0 = rd32(ram, 0x410);
   x0 = rd32(ram, 0x414);
   audio_frames = 0;
   for (i = 0; i < 360; i++)
      c->run();
   seen->fields   = (double)(rd32(ram, 0x400) - v0);
   if (seen->fields < 1.0)
   {
      unload(c);
      return 0;
   }
   seen->presents = 360.0 / seen->fields;
   seen->sound    = (double)audio_frames / seen->fields;
   seen->hblanks  = (double)(rd32(ram, 0x40C) - h0) / seen->fields;
   seen->eighths  = (double)(rd32(ram, 0x410) - e0) / seen->fields;
   seen->flips    = (double)(rd32(ram, 0x414) - x0) / seen->fields;
   seen->fps      = fps_now;
   seen->rate     = sample_rate_now;
   i              = value == NULL || rd32(ram, 0xFF0) == 1;
   unload(c);
   return (int)i;
}

static double stock_abs(double a)
{
   return a < 0 ? -a : a;
}

static void stock_disc(struct core *c, const char *cue, int pal,
      uint32_t gp1)
{
   static const struct
   {
      const char *value;
      double rate;        /* 0: the console's, or twice it */
      unsigned presents, fields;
   } ntsc[] = {
      {"59.83", 0.0, 1, 1}, {"60", 60.0, 1, 1}, {"90", 90.0, 3, 2},
      {"119.65", 0.0, 2, 1}, {"119.88", 119.88, 2, 1}, {"120", 120.0, 2, 1}
   }, palv[] = {
      /* a PAL list's values are the NTSC strings, the PAL rates */
      {"59.83", 0.0, 1, 1}, {"60", 50.0, 1, 1}, {"90", 75.0, 3, 2},
      {"119.65", 0.0, 2, 1}, {"119.88", 100.0, 2, 1}, {"120", 100.0, 2, 1}
   };
   struct stock_seen off, on;
   unsigned i, n = pal ? sizeof(palv) / sizeof(palv[0])
      : sizeof(ntsc) / sizeof(ntsc[0]);

   check(stock_run(c, cue, NULL, gp1, &off) && off.sound > 700.0
         && stock_abs(off.presents - 1.0) < 0.01
         && stock_abs(off.rate - 44100.0) < 0.01,
         "the console's own time is seen with the patch off");
   if (getenv("PM_VERBOSE"))
      printf("  off: %.3f Hz %.1f Hz, a field: %.3f pictures, %.2f samples,"
            " %.3f hblanks, %.2f eighths, %.3f flips\n", off.fps, off.rate,
            off.presents, off.sound, off.hblanks, off.eighths, off.flips);
   for (i = 0; i < n; i++)
   {
      const char *value = pal ? palv[i].value : ntsc[i].value;
      const double ratio = pal
         ? (double)palv[i].presents / palv[i].fields
         : (double)ntsc[i].presents / ntsc[i].fields;
      double rate        = pal ? palv[i].rate : ntsc[i].rate;
      int ok             = stock_run(c, cue, value, gp1, &on);

      if (rate == 0.0)
         rate = off.fps * ratio;
      if (getenv("PM_VERBOSE"))
         printf("  %s: %.3f Hz %.1f Hz, a field: %.3f pictures, %.2f samples,"
               " %.3f hblanks, %.2f eighths, %.3f flips\n", value, on.fps,
               on.rate, on.presents, on.sound, on.hblanks, on.eighths,
               on.flips);
      check(ok, "the patch goes in");
      check(stock_abs(on.presents - ratio) < 0.01 * ratio,
            "the setting's pictures are presented in the console's fields");
      check(stock_abs(on.sound - off.sound) < 0.002 * off.sound,
            "a field holds the console's sound at the setting");
      check(stock_abs(on.hblanks - off.hblanks) < 0.01
            && stock_abs(on.eighths - off.eighths) < 1.0,
            "a field has the console's lines and clocks at the setting");
      check(stock_abs(on.flips - off.flips) < 0.01,
            "the field bit is the console's at the setting");
      check(stock_abs(on.fps - rate) < 0.001,
            "the frontend is told the setting's rate");
      check(stock_abs(on.rate - 44100.0 * rate / (off.fps * ratio)) < 0.01,
            "and the sample rate that plays the console's time at it");
   }
}

/* What a program sees between its fields is the console's too
 * (tools/patch_manager/stock_irq_test.S): where the vertical blank's
 * interrupt comes in the code and at what time, how long the GPU is busy
 * with a drawing, root counter 0 in four modes, the horizontal blanks,
 * the system clock and root counter 2's interrupts, field by field, are
 * at every setting what they are at the console's own rate */
static const uint32_t stock_irq_program[] = {
   0x0BF0008Fu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x3C1A1F80u, 0x8F5B1070u, 0x00000000u, 0x337B0001u, 0x13600017u, 0x00000000u,
   0x3C1B8000u, 0x8F7A0400u, 0x00000000u, 0x275A0001u, 0xAF7A0400u, 0x2F5B0040u,
   0x1360000Bu, 0x00000000u, 0x001AD140u, 0x3C1B8000u, 0x035BD021u, 0x401B7000u,
   0x00000000u, 0xAF5B1000u, 0x3C1B1F80u, 0x8F7B1120u, 0x00000000u, 0xAF5B1004u,
   0x3C1A1F80u, 0x241BFFFEu, 0x10000010u, 0xAF5B1070u, 0x3C1B8000u, 0x8F7A0404u,
   0x8F7B0408u, 0x275A0001u, 0x337B0010u, 0x13600004u, 0x00000000u, 0x401B7000u,
   0x00000000u, 0x035BD021u, 0x3C1B8000u, 0xAF7A0404u, 0x3C1A1F80u, 0x341B0001u,
   0xAF5B1070u, 0x401A7000u, 0x00000000u, 0x03400008u, 0x42000010u, 0x3C081F80u,
   0x3C0A8000u, 0xAD001814u, 0x3C020800u, 0x34420001u, 0xAD021814u, 0x3C020300u,
   0xAD021814u, 0x34023000u, 0x8D430408u, 0x00000000u, 0x30630010u, 0x10600002u,
   0x00000000u, 0x34020030u, 0xAD021128u, 0x34020258u, 0xAD021124u, 0x34020100u,
   0xAD021114u, 0xAD001070u, 0x34020041u, 0xAD021074u, 0x3C020400u, 0x34420002u,
   0xAD021814u, 0x3C020765u, 0x34424B21u, 0xAD0210F0u, 0x35442000u, 0x34050040u,
   0x3C060300u, 0x34072010u, 0x00C71025u, 0xAC820000u, 0x3C020240u, 0x34424040u,
   0xAC820004u, 0x34020200u, 0xAC820008u, 0x3C020040u, 0x34420040u, 0xAC82000Cu,
   0x24840010u, 0x24A5FFFFu, 0x14A0FFF3u, 0x24E70010u, 0x3C0203FFu, 0x3442FFFFu,
   0xAC82FFF0u, 0x3C020040u, 0x34420401u, 0x40826000u, 0x0000B825u, 0x8D450408u,
   0x00000000u, 0x30A20001u, 0x1040002Bu, 0x00000000u, 0x34020001u, 0xAD022068u,
   0x30A20002u, 0x10400011u, 0x00000000u, 0x8D021100u, 0x8D021110u, 0x8D021120u,
   0x95021DAAu, 0x8D021C00u, 0x91021800u, 0x8D021800u, 0x8D021070u, 0x8D021074u,
   0x8D0210F0u, 0x8D0210F4u, 0x8D021814u, 0x8D021824u, 0x95021044u, 0x95021054u,
   0x00000000u, 0x30A20008u, 0x10400012u, 0x3C03808Fu, 0x8C620100u, 0x00000000u,
   0xAC620100u, 0x90620109u, 0x00000000u, 0xA0620109u, 0x9462010Au, 0x00000000u,
   0xA462010Au, 0x88620113u, 0x98620110u, 0x00000000u, 0x3C03A08Fu, 0x8C620114u,
   0x00000000u, 0xAC620114u, 0x00000000u, 0xAD002068u, 0x30A20010u, 0x104000C1u,
   0x00000000u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u, 0x24630001u,
   0x24630001u, 0x8D420400u, 0x00000000u, 0x1057FF0Bu, 0x00000000u, 0x0040B825u,
   0x2EE30040u, 0x1060FF07u, 0x00000000u, 0x0017B140u, 0x02CAB021u, 0x32E30003u,
   0x00031880u, 0x3C04BFC0u, 0x2484080Cu, 0x00832021u, 0x8C830000u, 0x00000000u,
   0xAD031104u, 0x8D420408u, 0x00001825u, 0x30420004u, 0x1040000Fu, 0x00000000u,
   0x34022000u, 0xAD0210A0u, 0xAD0010A4u, 0x3C020100u, 0x34420401u, 0xAD0210A8u,
   0x8D0210A8u, 0x24630001u, 0x00021602u, 0x30420001u, 0x1440FFFBu, 0x00000000u,
   0x10000010u, 0x00000000u, 0x3C020200u, 0x34420080u, 0xAD021810u, 0xAD001810u,
   0x3C0200F0u, 0x34420140u, 0xAD021810u, 0x3C020200u, 0x34428000u, 0xAD021810u,
   0x34020200u, 0xAD021810u, 0x3C020040u, 0x34420040u, 0xAD021810u, 0x8D021814u,
   0x24630001u, 0x00021682u, 0x30420001u, 0x1040FFFBu, 0x00000000u, 0xAEC31008u,
   0x8D021100u, 0x00000000u, 0xAEC2100Cu, 0x8D021110u, 0x00000000u, 0xAEC21010u,
   0x8D021120u, 0x00000000u, 0xAEC21014u, 0x8D420404u, 0x00000000u, 0xAEC21018u,
   0x8D021814u, 0x00000000u, 0xAEC2101Cu, 0x1000FEC3u, 0x00000000u, 0x00000000u,
   0x00000100u, 0x00000103u, 0x00000105u
};

#define STOCK_IRQ_LOG   0x1000u
#define STOCK_IRQ_BYTES (64u * 32u)

/* (the program's word at 0x408, for the runs that follow) */
static uint32_t stock_irq_what;

static int stock_irq_run(struct core *c, const char *cue, const char *value,
      uint8_t *log)
{
   const uint8_t *ram;
   unsigned i;
   int ok;

   opt_value = value;
   if (!load(c, cue))
      return 0;
   ram = (const uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
      return 0;
   wr32((uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM), 0x408,
         stock_irq_what);
   for (i = 0; i < 400 && rd32(ram, 0x400) < 66; i++)
      c->run();
   memcpy(log, ram + STOCK_IRQ_LOG, STOCK_IRQ_BYTES);
   ok = rd32(ram, 0x400) >= 66 && rd32(ram, 0x404) > 60
      && (!value || rd32(ram, 0xFF0) == 1);
   unload(c);
   return ok;
}

/* The fields of a that are not b's */
static unsigned stock_irq_differ(const uint8_t *a, const uint8_t *b,
      const char *value)
{
   unsigned f, w, differ = 0;

   for (f = 1; f < 64; f++)
   {
      int same = 1;
      for (w = 0; w < 8; w++)
         if (rd32(a, 32 * f + 4 * w) != rd32(b, 32 * f + 4 * w))
            same = 0;
      if (same)
         continue;
      if (getenv("PM_VERBOSE") && differ < 3)
      {
         printf("  %s field %u:", value, f);
         for (w = 0; w < 8; w++)
            printf(" %08lx/%08lx", (unsigned long)rd32(a, 32 * f + 4 * w),
                  (unsigned long)rd32(b, 32 * f + 4 * w));
         printf("\n");
      }
      differ++;
   }
   if (getenv("PM_VERBOSE"))
      printf("  %s: %u of 63 fields differ\n", value, differ);
   return differ;
}

static void stock_irq_disc(struct core *c, const char *cue, int pal,
      int exact)
{
   static const char *const ntsc[] = { "90", "119.65", "120" };
   static const char *const palv[] = { "90", "119.65", "120" };
   static uint8_t off[STOCK_IRQ_BYTES], own[STOCK_IRQ_BYTES];
   static uint8_t at[STOCK_IRQ_BYTES];
   unsigned i;

   check(stock_irq_run(c, cue, NULL, off),
         "the program runs its fields with the patch off");
   /* a picture a field: the setting whose scan is the console's */
   check(stock_irq_run(c, cue, "60", own)
         && (!stock_irq_differ(off, own, "60") || !exact),
         "a field's interrupts, counters and drawing time are the"
         " console's with the patch in");
   for (i = 0; i < 3; i++)
   {
      const char *value = pal ? palv[i] : ntsc[i];
      check(stock_irq_run(c, cue, value, at)
            && !stock_irq_differ(own, at, value),
            "and the same at a setting with more pictures than fields");
   }
   /* nothing of the game before is left in the core */
   check(stock_irq_run(c, cue, NULL, at)
         && !stock_irq_differ(off, at, "off again"),
         "the patch off again is the console as it was");
}

/* What free code reads of a device leaves the device where it was
 * (tools/patch_manager/stock_irq_test.S with the word at 0x408): a run
 * whose free sections read a register of every device ends, to the byte
 * of its state, as the run whose sections are empty does - the root
 * counters, the interrupts' times, the SPU, the CD and the console's RAM
 * among it */
static uint8_t *free_read_run(struct core *c, const char *value,
      uint32_t what, size_t *size)
{
   uint8_t *ram, *st = NULL;
   unsigned i;

   opt_value = value;
   if (!load(c, "pm_lane.cue"))
      return NULL;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   for (i = 0; ram && i < 150; i++)
   {
      if (i == 10)
         wr32(ram, 0x408, what);
      if (i == 130)
         wr32(ram, 0x408, 0);
      c->run();
   }
   if (ram && rd32(ram, 0x400) > 20)
   {
      *size = c->serialize_size();
      st    = (uint8_t *)calloc(1, *size);
      if (st && !c->serialize(st, *size))
      {
         free(st);
         st = NULL;
      }
   }
   unload(c);
   return st;
}

/* The two runs' states the same, or under PM_VERBOSE the sections that
 * differ */
static void free_read_same(const uint8_t *empty, size_t empty_size,
      const uint8_t *read, size_t read_size, const char *what)
{
   check(empty && read && empty_size == read_size
         && !memcmp(empty, read, empty_size), what);
   if (getenv("PM_VERBOSE") && empty && read && empty_size == read_size)
   {
      size_t p = 32;
      while (p + 36 <= empty_size && empty[p])
      {
         const uint32_t n = (uint32_t)empty[p + 32]
            | ((uint32_t)empty[p + 33] << 8)
            | ((uint32_t)empty[p + 34] << 16)
            | ((uint32_t)empty[p + 35] << 24);
         if (n > empty_size - p - 36)
            break;
         if (memcmp(empty + p, read + p, 36 + n))
            printf("  section %.32s differs\n", (const char *)empty + p);
         p += 36 + n;
      }
   }
}

static void free_read_test(struct core *c, const char *value)
{
   size_t empty_size = 0, read_size = 0;
   uint8_t *empty = free_read_run(c, value, 1, &empty_size);
   uint8_t *read  = free_read_run(c, value, 3, &read_size);

   check(empty && read, "the runs with free sections are made");
   free_read_same(empty, empty_size, read, read_size,
         "what free code reads of the devices leaves them, the"
         " interrupts and the console's RAM as they were");
   free(read);
   /* and loads and stores of patch memory there: they run no events at
    * free code's standing time */
   read = free_read_run(c, value, 9, &read_size);
   free_read_same(empty, empty_size, read, read_size,
         "free code's loads and stores of patch memory leave the devices,"
         " the interrupts and the console's RAM as they were");
   free(empty);
   free(read);
}

/* An entry of a section of the core's savestate (core_pmem's walk): its
 * value as a little-endian integer of up to 4 bytes, or -1 */
static int32_t state_int(struct core *c, const char *section,
      const char *name)
{
   size_t size = c->serialize_size(), at = 32;
   uint8_t *st = (uint8_t *)malloc(size ? size : 1);
   int32_t v   = -1;

   if (!st || !c->serialize(st, size))
   {
      free(st);
      return -1;
   }
   while (at + 36 <= size && v < 0)
   {
      uint32_t len = rd32le(st + at + 32);
      size_t   e   = at + 36, end = at + 36 + len;
      if (end > size || !st[at])
         break;
      if (!strcmp((const char *)st + at, section))
         while (e < end)
         {
            unsigned n     = st[e];
            uint32_t bytes = rd32le(st + e + 1 + n);
            if (n == strlen(name) && !memcmp(st + e + 1, name, n)
                  && bytes >= 1 && bytes <= 4)
            {
               uint32_t u = 0;
               memcpy(&u, st + e + 5 + n, bytes);
               v = (int32_t)u;
               break;
            }
            e += 5 + n + bytes;
         }
      at = end;
   }
   free(st);
   return v;
}

/* The scan's line where a run ends is the console's own (GPUSTOCK) */
static int stock_on_scan(struct core *c)
{
   const int32_t scan  = state_int(c, "GPU", "scanline");
   const int32_t stock = state_int(c, "GPUSTOCK", "scanline");
   return scan >= 0 && scan == stock;
}

/* Run at more pictures than fields to a run end in the middle of the
 * console's field (the scan's line not the console's there) */
static int stock_mid_field(struct core *c, const char *cue,
      const char *more)
{
   unsigned i;

   opt_value = more;
   if (!load(c, cue))
      return 0;
   for (i = 0; i < 10; i++)
      c->run();
   for (i = 0; i < 8; i++)
   {
      if (!stock_on_scan(c))
         return 1;
      c->run();
   }
   unload(c);
   return 0;
}

/* A state made at a run end in the middle of the console's field, loaded
 * at the setting of a picture a field, and that setting chosen there: from
 * the second run on each ends where the console's field does (settings
 * whose scan is the console's rate times its presents a field: one of a
 * rate of its own, as 60 Hz, has no such grid) */
static void stock_reanchor(struct core *c, const char *cue)
{
   const char *more = "119.65";
   const char *own  = "59.83";
   size_t size;
   uint8_t *st = NULL;
   unsigned i;
   int on = 1;

   if (stock_mid_field(c, cue, more))
   {
      size = c->serialize_size();
      st   = (uint8_t *)malloc(size ? size : 1);
      if (st && !c->serialize(st, size))
      {
         free(st);
         st = NULL;
      }
      unload(c);
   }
   check(st != NULL, "a state is made at a run end in the middle of a field");
   opt_value = own;
   if (st && load(c, cue))
   {
      c->run();
      check(c->unserialize(st, size), "and loads at a picture a field");
      c->run();
      for (i = 0; i < 4; i++)
      {
         c->run();
         on &= stock_on_scan(c);
      }
      check(on, "its runs end where the console's field does");
      unload(c);
   }
   free(st);
   on = 1;
   if (stock_mid_field(c, cue, more))
   {
      opt_value   = own;
      opt_updated = true;
      c->run();
      for (i = 0; i < 4; i++)
      {
         c->run();
         on &= stock_on_scan(c);
      }
      unload(c);
   }
   else
      on = 0;
   check(on, "and so with that setting chosen at such a run end");
   opt_value = NULL;
}

/* A state made with more pictures than fields, loaded with every patch
 * off: the core goes on from it, at the console's own rate by the next
 * run, and its fields go by */
static void stock_state_off(struct core *c, const char *cue)
{
   size_t size = 0;
   uint8_t *st = NULL;
   uint32_t from = 0;
   unsigned i;

   if (stock_mid_field(c, cue, "119.65"))
   {
      size = c->serialize_size();
      st   = (uint8_t *)malloc(size ? size : 1);
      if (st && !c->serialize(st, size))
      {
         free(st);
         st = NULL;
      }
      unload(c);
   }
   check(st != NULL, "a state is made at more pictures than fields");
   opt_value = NULL;
   if (st && load(c, cue))
   {
      for (i = 0; i < 3; i++)
         c->run();
      check(c->unserialize(st, size), "and loads with the patches off");
      for (i = 0; i < 12; i++)
      {
         c->run();
         if (i == 1)
            from = (uint32_t)state_int(c, "GPU", "scanline");
      }
      check(state_int(c, "GPUSTOCK", "scanline") < 0
            && (uint32_t)state_int(c, "GPU", "scanline") == from,
            "and the console's own frames follow");
      unload(c);
   }
   free(st);
}

/* A display moved while the console's own field is in its vertical
 * blank (tools/patch_manager/flip_test.S): at a setting of more pictures
 * than fields the scan has shown the first lines of its picture by then,
 * which the console's beam has not, so they are the moved display's too:
 * every picture the frontend gets is one buffer's alone, red or green
 * whole, as with the patch off. Where the blank comes half way through a
 * present, the rest of it is the field's picture as it was when the blank
 * began: the program drawing into that buffer once the display has moved
 * (blue) shows nowhere */
static const uint32_t flip_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0xAD001074u, 0x34020100u, 0xAD021114u, 0xAD001814u,
   0x3C020800u, 0x34420001u, 0xAD021814u, 0x3C020500u, 0xAD021814u, 0x3C0206C6u,
   0x34420260u, 0xAD021814u, 0x3C020704u, 0x34420010u, 0xAD021814u, 0x3C020300u,
   0xAD021814u, 0x3C020200u, 0x344200FFu, 0xAD021810u, 0xAD001810u, 0x3C0200F0u,
   0x34420140u, 0xAD021810u, 0x3C020200u, 0x3442FF00u, 0xAD021810u, 0x3C0300F0u,
   0xAD031810u, 0x3C0200F0u, 0x34420140u, 0xAD021810u, 0x00008025u, 0x00008825u,
   0x3C120500u, 0x8D021070u, 0x00000000u, 0x30420001u, 0x1040FFFCu, 0x00000000u,
   0x2402FFFEu, 0xAD021070u, 0x8D041110u, 0x00000000u, 0x8D021110u, 0x00000000u,
   0x00441023u, 0x3042FFFFu, 0x2C420010u, 0x1440FFFAu, 0x00000000u, 0x26310001u,
   0xAD510400u, 0x8D420420u, 0x00000000u, 0x14400003u, 0x00000000u, 0x3C020800u,
   0x34420001u, 0xAD021814u, 0x3A1000F0u, 0x00101280u, 0x00521025u, 0xAD021814u,
   0x8D420424u, 0x00000000u, 0x1040FFE0u, 0x00000000u, 0x3A0500F0u, 0x00051C00u,
   0x3C0600F0u, 0x34C60140u, 0x3C0202FFu, 0xAD021810u, 0xAD031810u, 0xAD061810u,
   0x8D041110u, 0x00000000u, 0x8D021110u, 0x00000000u, 0x00441023u, 0x3042FFFFu,
   0x2C420078u, 0x1440FFFAu, 0x00000000u, 0x3C020200u, 0x14A00003u, 0x3442FF00u,
   0x3C020200u, 0x344200FFu, 0xAD021810u, 0xAD031810u, 0x1000FFC6u, 0xAD061810u,
};

/* a PAL console's display mode for the program, after its first run */
static void stock_flip_mode(struct core *c, int pal)
{
   uint8_t *wram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   c->run();
   if (wram && pal)
      wr32(wram, 0x420, 0x08000009u);
}

static void stock_flip_disc(struct core *c, const char *cue, int pal,
      const char *value, int scribble)
{
   unsigned long whole = 0;
   unsigned i, shown = 0, torn = 0, red = 0, green = 0, blue = 0;
   uint8_t *wram;

   opt_value = value;
   if (!load(c, cue))
   {
      check(0, "the display moved in the vertical blank: the disc loads");
      return;
   }
   stock_flip_mode(c, pal);
   wram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (wram && scribble)
      wr32(wram, 0x424, 1);
   for (i = 0; i < 40; i++)
      c->run();
   for (i = 0; i < 240; i++)
   {
      c->run();
      if (pic_colour == 0x0000F8u)
         blue++;
      if (pic_colour != 0xF80000u && pic_colour != 0x00F800u)
         continue;
      if (pic_colour == 0x00F800u)
         green++;
      else
         red++;
      shown++;
      if (pic_pixels > whole)
         whole = pic_pixels;
   }
   unload(c);
   /* the same again, each picture against the whole one's count */
   if (load(c, cue))
   {
      stock_flip_mode(c, pal);
      wram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
      if (wram && scribble)
         wr32(wram, 0x424, 1);
      for (i = 0; i < 40; i++)
         c->run();
      for (i = 0; i < 240; i++)
      {
         c->run();
         if (pic_colour == 0x0000F8u)
            blue++;
         if (pic_colour != 0xF80000u && pic_colour != 0x00F800u)
            continue;
         if (pic_pixels != whole)
            torn++;
      }
      unload(c);
   }
   if (getenv("PM_VERBOSE"))
      printf("  flip %s%s: %u pictures (%u red, %u green, %u blue),"
            " %u not whole, %lu pixels, last %06x\n",
            value ? value : "off", scribble ? " drawing" : "", shown, red,
            green, blue, torn, whole, (unsigned)pic_colour);
   check(shown > 100 && red && green,
         "the display moved in the vertical blank: both buffers are shown");
   check(!torn, "each picture is one buffer's alone, its first lines too");
   check(!blue, "drawing into the buffer no longer shown shows nowhere");
   opt_value = NULL;
}

/* Drawing in 480i with the console's time kept (the lane's own patch;
 * tools/patch_manager/skip_test.S): without dfe a program's drawing
 * skips the rows of the field the console shows, whatever field the
 * setting's scan is in. Each of the first 64 fields' rectangles has one
 * of its two rows drawn: they alternate where the display is on, and in
 * the vertical blank are the same one. At every setting they are the rows
 * drawn with the patch off */
static const uint32_t skip_program[] = {
   0x3C081F80u, 0x3C0A8000u, 0xAD001074u, 0xAD001814u, 0x3C020200u, 0xAD021810u,
   0xAD001810u, 0x3C020010u, 0x34420080u, 0xAD021810u, 0x3C020800u, 0x34420024u,
   0xAD021814u, 0x3C020500u, 0xAD021814u, 0x3C020300u, 0xAD021814u, 0x3C02E100u,
   0xAD021810u, 0x3C02E300u, 0xAD021810u, 0x3C02E407u, 0x3442FFFFu, 0xAD021810u,
   0x3C02E500u, 0xAD021810u, 0x0000A025u, 0x8D021070u, 0x00000000u, 0x30420001u,
   0x1040FFFCu, 0x00000000u, 0x2402FFFEu, 0xAD021070u, 0x34020100u, 0xAD021114u,
   0x8D490404u, 0x8D021110u, 0x00000000u, 0x0049102Bu, 0x1440FFFCu, 0x00000000u,
   0x2E820040u, 0x10400010u, 0x00000000u, 0x3C0260FFu, 0x3442FFFFu, 0xAD021810u,
   0xAD141810u, 0x3C040002u, 0x34840001u, 0xAD041810u, 0x3C02C000u, 0xAD021810u,
   0xAD141810u, 0xAD041810u, 0x8D031810u, 0x00141080u, 0x004A1021u, 0xAC430500u,
   0x26940001u, 0x1000FFDDu, 0xAD540400u, 0x00000000u
};

static int skip_run(struct core *c, const char *value, uint32_t line,
      uint32_t *rows)
{
   uint8_t *ram;
   unsigned i;

   opt_value = value;
   if (!load(c, "pm_lane.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (ram)
      wr32(ram, 0x404, line);
   for (i = 0; ram && i < 400 && rd32(ram, 0x400) < 70; i++)
      c->run();
   if (!ram || rd32(ram, 0x400) < 70)
   {
      unload(c);
      return 0;
   }
   for (i = 0; i < 64; i++)
      rows[i] = rd32(ram, 0x500 + 4 * i);
   unload(c);
   return 1;
}

static void skip_test(struct core *c)
{
   static const char *const values[] = { "59.83", "60", "90", "119.65",
      "119.88", "120" };
   static const uint32_t at[] = { 60, 0 };
   uint32_t off[64], on[64];
   unsigned i, v, k;

   if (!write_bios(skip_program,
            sizeof(skip_program) / sizeof(skip_program[0])))
   {
      printf("FAIL: cannot write the BIOS\n");
      failures++;
      return;
   }
   for (k = 0; k < 2; k++)
   {
      unsigned one = 0, alt = 0;

      check(skip_run(c, NULL, at[k], off),
            "480i drawing runs with the patch off");
      for (i = 0; i < 64; i++)
      {
         if (off[i] == 0x00007FFFu || off[i] == 0x7FFF0000u)
            one++;
         if (i && off[i] != off[i - 1])
            alt++;
      }
      check(one == 64, "one row of the two is drawn in each field");
      if (at[k])
         check(alt == 63, "the rows alternate with the fields");
      else
         check(alt == 0, "the row drawn in the vertical blank is the same");
      for (v = 0; v < sizeof(values) / sizeof(values[0]); v++)
      {
         unsigned same = 0;
         int ok = skip_run(c, values[v], at[k], on);
         for (i = 0; ok && i < 64; i++)
            if (on[i] == off[i])
               same++;
         if (getenv("PM_VERBOSE"))
            printf("  %s, line %u: %u of 64 fields' rows the console's\n",
                  values[v], (unsigned)at[k], same);
         check(ok && same == 64,
               "the rows drawn at the setting are the console's field's");
      }
   }
}

static int stock_mode(const char *core_path, const char *dynarec)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(stock_program,
            sizeof(stock_program) / sizeof(stock_program[0]))
         /* (a PAL console's image too) */
         || !write_bios_as("scph5502.bin", stock_program,
            sizeof(stock_program) / sizeof(stock_program[0]))
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1")
         || !write_disc("pm_lane_pal", "cdrom:SLES_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the discs\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   opt_key     = OPT_LANE_TIME;
   /* progressive, then interlaced: the fields alternate */
   stock_disc(&c, "pm_lane.cue", 0, 0);
   stock_disc(&c, "pm_lane.cue", 0, 0x08000024u);
   stock_disc(&c, "pm_lane_pal.cue", 1, 0x08000008u);
   stock_disc(&c, "pm_lane_pal.cue", 1, 0x0800002Cu);
   if (!write_bios(flip_program,
            sizeof(flip_program) / sizeof(flip_program[0]))
         || !write_bios_as("scph5502.bin", flip_program,
            sizeof(flip_program) / sizeof(flip_program[0])))
   {
      printf("FAIL: cannot write the BIOS\n");
      return 1;
   }
   stock_flip_disc(&c, "pm_lane.cue", 0, NULL, 0);
   stock_flip_disc(&c, "pm_lane.cue", 0, "90", 0);
   stock_flip_disc(&c, "pm_lane.cue", 0, "119.65", 0);
   stock_flip_disc(&c, "pm_lane.cue", 0, "120", 0);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, NULL, 0);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, "90", 0);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, "119.65", 0);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, "120", 0);
   /* and drawing into the buffer the display has left */
   stock_flip_disc(&c, "pm_lane.cue", 0, NULL, 1);
   stock_flip_disc(&c, "pm_lane.cue", 0, "60", 1);
   stock_flip_disc(&c, "pm_lane.cue", 0, "90", 1);
   stock_flip_disc(&c, "pm_lane.cue", 0, "120", 1);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, NULL, 1);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, "60", 1);
   stock_flip_disc(&c, "pm_lane_pal.cue", 1, "90", 1);
   if (!write_bios(stock_irq_program,
            sizeof(stock_irq_program) / sizeof(stock_irq_program[0]))
         || !write_bios_as("scph5502.bin", stock_irq_program,
            sizeof(stock_irq_program) / sizeof(stock_irq_program[0])))
   {
      printf("FAIL: cannot write the BIOS\n");
      return 1;
   }
   /* (a dynarec takes an interrupt where it next stops for an event,
    * and with the console's time kept the GPU's event is never virtual:
    * against the patch off only the interpreter is held to the cycle) */
   /* (free code reads the devices only with a setting on: with the lane's
    * time option off the console's own paths run and no free section is
    * open) */
   free_read_test(&c, "120");
   stock_reanchor(&c, "pm_lane.cue");
   stock_state_off(&c, "pm_lane.cue");
   stock_reanchor(&c, "pm_lane_pal.cue");
   stock_state_off(&c, "pm_lane_pal.cue");
   stock_irq_disc(&c, "pm_lane.cue", 0, !strcmp(dynarec, "disabled"));
   stock_irq_disc(&c, "pm_lane_pal.cue", 1, !strcmp(dynarec, "disabled"));
   /* and with the drawing sent as a linked list by DMA */
   stock_irq_what = 4;
   stock_irq_disc(&c, "pm_lane.cue", 0, !strcmp(dynarec, "disabled"));
   stock_irq_what = 0;
   /* and with root counter 2's interrupt every 384 clocks and a long
    * block in the wait: the console's frame end, found by a device's
    * read, stops the processor at once, and a vertical blank in a line no
    * other event comes near is taken at its time with the patch off too.
    * A dynarec takes an interrupt where the console's GPU event and the
    * scan's line end are both passed, and only stops at once for a
    * device's access that reaches an event of the console's */
   stock_irq_what = 16;
   stock_irq_disc(&c, "pm_lane.cue", 0, !strcmp(dynarec, "disabled"));
   stock_irq_disc(&c, "pm_lane_pal.cue", 1, !strcmp(dynarec, "disabled"));
   stock_irq_what = 0;
   skip_test(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
   return failures != 0;
}

/* Pictures a patch has the core present (PATCH_MANAGER_PICTURE_PORT; the
 * lane's own patch, of no game; tools/patch_manager/picture_test.S): a
 * program draws three pictures in a free section, each in the buffer the
 * display does not show, and schedules them. The pictures the frontend
 * gets at those presents are the three, in order, and the display's own
 * at the others; VRAM, the GPU's state and the console's RAM are then
 * what they are in a run that drew none, to the bit, also with writes
 * outside the pictures' rectangle; a picture not shown leaves nothing; a
 * state saved with pictures scheduled shows them after its load, in the
 * run that made it and, at the console's resolution, in another; where
 * its pictures cannot be brought back the picture shown last is. */
static const uint32_t picture_program[] = {
   0x10000011u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x3C081F80u, 0x3C0A8000u, 0x3C0B8080u, 0xAD001074u, 0xAD001124u, 0xAD001814u,
   0x3C020800u, 0x34420001u, 0xAD021814u, 0x3C020500u, 0xAD021814u, 0x3C0206C6u,
   0x34420260u, 0xAD021814u, 0x3C020704u, 0x34420010u, 0xAD021814u, 0x3C020300u,
   0xAD021814u, 0x3C02E100u, 0xAD021810u, 0x3C02E300u, 0xAD021810u, 0x3C02E403u,
   0x3442BD3Fu, 0xAD021810u, 0x3C02E500u, 0xAD021810u, 0x3C020200u, 0x34420080u,
   0xAD021810u, 0xAD001810u, 0x3C1600F0u, 0x36D60140u, 0xAD161810u, 0x3C020200u,
   0x34428000u, 0xAD021810u, 0x3C1700F0u, 0xAD171810u, 0xAD161810u, 0x0000C025u,
   0x8D021070u, 0x00000000u, 0x30420001u, 0x1040FFFCu, 0x00000000u, 0x2402FFFEu,
   0xAD021070u, 0x27180001u, 0xAD580400u, 0x3C020800u, 0x34420001u, 0xAD021814u,
   0x8D500420u, 0x00000000u, 0x16000013u, 0x00000000u, 0x3C05BFC0u, 0x34A50008u,
   0x34060004u, 0x8CA20000u, 0x00000000u, 0x14580007u, 0x00000000u, 0x8CB00004u,
   0x8CA20008u, 0x8CA3000Cu, 0xAD420428u, 0x10000006u, 0xAD430430u, 0x24C6FFFFu,
   0x14C0FFF4u, 0x24A50010u, 0x1000FFDFu, 0x00000000u, 0xAD400420u, 0x3C1700F0u,
   0x3C030500u, 0x32020200u, 0x10400002u, 0x00000000u, 0x0000B825u, 0x32020280u,
   0x10400003u, 0x00000000u, 0x3C030503u, 0x3463C000u, 0x32020800u, 0x10400005u,
   0x00000000u, 0x3C1700F4u, 0x36F70010u, 0x3C030503u, 0x3463D010u, 0xAD031814u,
   0x8D42042Cu, 0x00000000u, 0x1440FFFFu, 0x2442FFFFu, 0x32020080u, 0x10400006u,
   0x00000000u, 0x8D450430u, 0x0FF0013Au, 0x340600F0u, 0x100000B8u, 0x00000000u,
   0x3C028000u, 0xAD021810u, 0x24020280u, 0xAD021810u, 0x3C020100u, 0x34420280u,
   0xAD021810u, 0x3C020080u, 0x34420100u, 0xAD021810u, 0x3C020211u, 0x34422233u,
   0xAD021810u, 0x240202C0u, 0xAD021810u, 0x3C030010u, 0x34630010u, 0xAD031810u,
   0x3C020244u, 0x34425566u, 0xAD021810u, 0x240202D0u, 0xAD021810u, 0xAD031810u,
   0x8D111120u, 0x34020002u, 0xAD022068u, 0x25640100u, 0x0000A025u, 0x0000A825u,
   0x0000C825u, 0x00007825u, 0x00007025u, 0x32020010u, 0x10400006u, 0x00000000u,
   0x34020004u, 0xAD620100u, 0x34020001u, 0xAD620104u, 0xAD042064u, 0x8D122064u,
   0x32020001u, 0x10400078u, 0x00000000u, 0x34020001u, 0xAD620100u, 0x340203E8u,
   0xAD620104u, 0x3C02000Au, 0x34420064u, 0xAD620108u, 0x34020007u, 0xAD62010Cu,
   0xAD042064u, 0x8D6F010Cu, 0x8D4D0434u, 0x00000000u, 0x15A00002u, 0x00000000u,
   0x340D0003u, 0x00009825u, 0x00131A00u, 0x34630001u, 0xAD630100u, 0xAD770104u,
   0x32022000u, 0x10400004u, 0xAD760108u, 0x3C0200A0u, 0x34420140u, 0xAD620108u,
   0xAD60010Cu, 0x32020008u, 0x14400002u, 0x00000000u, 0xAD042064u, 0x8D62010Cu,
   0x0014A040u, 0x0282A025u, 0x32020400u, 0x14400046u, 0x00000000u, 0x02602825u,
   0x0FF0013Au, 0x00173402u, 0x32020002u, 0x1040002Au, 0x00000000u, 0x3C0202FFu,
   0x3442FFFFu, 0xAD021810u, 0x34020200u, 0xAD021810u, 0x3C030010u, 0x34630010u,
   0xAD031810u, 0x3C02A000u, 0xAD021810u, 0x34020210u, 0xAD021810u, 0x3C020001u,
   0x34420002u, 0xAD021810u, 0x3C027FFFu, 0x34427FFFu, 0xAD021810u, 0x3C028000u,
   0xAD021810u, 0xAD001810u, 0x34020220u, 0xAD021810u, 0xAD031810u, 0x3C02E300u,
   0x34420230u, 0xAD021810u, 0x3C02E400u, 0x34423E3Fu, 0xAD021810u, 0x3C0260FFu,
   0x3442FFFFu, 0xAD021810u, 0x34020230u, 0xAD021810u, 0xAD031810u, 0x3C02E300u,
   0xAD021810u, 0x3C02E403u, 0x3442BD3Fu, 0xAD021810u, 0x32020004u, 0x10400003u,
   0x00000000u, 0x16600012u, 0x00000000u, 0x00131A00u, 0x34630002u, 0xAD630100u,
   0x8D420428u, 0x3C0300FFu, 0x3463FFFFu, 0x02431824u, 0x00621821u, 0x00731821u,
   0xAD63010Cu, 0x32020008u, 0x14400002u, 0x00000000u, 0xAD042064u, 0x8D62010Cu,
   0x0015A840u, 0x02A2A825u, 0x26730001u, 0x026D102Au, 0x1440FFA3u, 0x00000000u,
   0x32020100u, 0x10400006u, 0x00000000u, 0x34020103u, 0xAD620100u, 0xAD60010Cu,
   0xAD042064u, 0x8D6E010Cu, 0x32020010u, 0x10400006u, 0x00000000u, 0x34020004u,
   0xAD620100u, 0xAD600104u, 0xAD042064u, 0x8D79010Cu, 0xAD002068u, 0x8D021120u,
   0xAD520440u, 0x00511023u, 0x3042FFFFu, 0xAD420454u, 0xAD540444u, 0xAD550448u,
   0xAD4F044Cu, 0xAD590450u, 0xAD4E0458u, 0x8D420424u, 0x00000000u, 0x24420001u,
   0x1000FF03u, 0xAD420424u, 0x000512C0u, 0x3C0302F8u, 0x00431025u, 0xAD021810u,
   0xAD171810u, 0xAD161810u, 0x320200C0u, 0x10400079u, 0x00000000u, 0x00061280u,
   0x3C03E300u, 0x00621825u, 0xAD031810u, 0x24C300EFu, 0x00031A80u, 0x3463013Fu,
   0x3C01E400u, 0x00611825u, 0xAD031810u, 0x000612C0u, 0x3C03E500u, 0x00621825u,
   0xAD031810u, 0x32024000u, 0x10400006u, 0x00000000u, 0x34020005u, 0xAD620100u,
   0x3C020800u, 0xAD620104u, 0xAD042064u, 0x32028000u, 0x10400018u, 0x00000000u,
   0x34020105u, 0xAD620100u, 0x3C02F800u, 0x3C1A0010u, 0x00100C02u, 0x10200003u,
   0x00000000u, 0x3C02E800u, 0x3C1A0011u, 0x375A0010u, 0xAD620104u, 0xAD042064u,
   0x000612C0u, 0x3C03E540u, 0x00621825u, 0xAD031810u, 0x3C026000u, 0x344200FFu,
   0xAD021810u, 0x3C0200E0u, 0x344200C8u, 0xAD021810u, 0xAD1A1810u, 0x3C023000u,
   0x344200FFu, 0xAD021810u, 0x00051900u, 0x24630014u, 0x3C010014u, 0x00611825u,
   0xAD031810u, 0x3402FF00u, 0xAD021810u, 0x00051D00u, 0x3C01003Cu, 0x3421012Cu,
   0x00611821u, 0xAD031810u, 0x3C0200FFu, 0xAD021810u, 0x3C0200DCu, 0x34420064u,
   0xAD021810u, 0x32021000u, 0x1040001Eu, 0x00000000u, 0x3C02E100u, 0x34420020u,
   0xAD021810u, 0x241A0400u, 0x8D021814u, 0x3C030400u, 0x00431024u, 0x1040FFFCu,
   0x00000000u, 0x3C026240u, 0x34424040u, 0xAD021810u, 0x001A1880u, 0x007A1821u,
   0x306300FFu, 0x001AD840u, 0x037AD821u, 0x337B007Fu, 0x001BDC00u, 0x007B1825u,
   0xAD031810u, 0x3C020010u, 0x34420010u, 0xAD021810u, 0x275AFFFFu, 0x1740FFEAu,
   0x00000000u, 0x3C02E100u, 0xAD021810u, 0x3C02E403u, 0x3442BD3Fu, 0xAD021810u,
   0x3C02E300u, 0xAD021810u, 0x3C02E500u, 0xAD021810u, 0x3C028000u, 0xAD021810u,
   0x24C3005Au, 0x00031C00u, 0x34630082u, 0xAD031810u, 0x24C30096u, 0x00031C00u,
   0x346300FAu, 0xAD031810u, 0x3C020010u, 0x34420010u, 0xAD021810u, 0x03E00008u,
   0x00000000u, 0x00000000u
};

#define PIC_RED   0x00800000u
#define PIC_GREEN 0x00008000u
#define PIC_SLOT(k) (0x000000F8u | ((uint32_t)(k) << 11))
#define PIC_MANY  16

struct pic_run
{
   struct core *c;
   uint8_t *ram;
   /* the run's number of the frame last run, and the present it showed
    * once the port's count is known */
   long run, present0;
   int known;
};

static void pic_frame(struct pic_run *r)
{
   pic_colour = PIC_NONE;
   pic_pixels = 0;
   r->c->run();
   r->run++;
}

/* The present the frame last run showed */
static uint32_t pic_present(const struct pic_run *r)
{
   return (uint32_t)(r->present0 + r->run) & 0xFFFFFFu;
}

/* Has the program do what (picture_test.S) with the pictures lead
 * presents on and its work delay turns of a loop into the frame, and runs
 * until it has: nonzero then, the port's read at 0x440 */
static int pic_do(struct pic_run *r, uint32_t what, uint32_t lead,
      uint32_t delay)
{
   const uint32_t done = rd32(r->ram, 0x424);
   unsigned i;

   wr32(r->ram, 0x428, lead);
   wr32(r->ram, 0x42C, delay);
   wr32(r->ram, 0x420, what);
   for (i = 0; i < 8; i++)
   {
      pic_frame(r);
      if (rd32(r->ram, 0x424) != done)
      {
         if (!r->known)
         {
            r->present0 = (long)(rd32(r->ram, 0x440) & 0xFFFFFFu) - r->run;
            r->known    = 1;
         }
         return 1;
      }
   }
   return 0;
}

static int pic_start(struct pic_run *r, struct core *c)
{
   unsigned i;

   memset(r, 0, sizeof(*r));
   r->c = c;
   if (!load(c, "pm_lane.cue"))
      return 0;
   r->ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!r->ram)
      return 0;
   /* (past the frames the core takes to know the display's mode) */
   for (i = 0; i < 60; i++)
      pic_frame(r);
   return 1;
}

/* A section of a state: its bytes and their count, NULL for none */
static const uint8_t *state_section(const uint8_t *st, size_t size,
      const char *name, uint32_t *bytes)
{
   size_t p = 32;
   while (p + 36 <= size && st[p])
   {
      const uint32_t n = (uint32_t)st[p + 32] | ((uint32_t)st[p + 33] << 8)
         | ((uint32_t)st[p + 34] << 16) | ((uint32_t)st[p + 35] << 24);
      if (n > size - p - 36)
         break;
      if (!strncmp((const char *)st + p, name, 32))
      {
         *bytes = n;
         return st + p + 36;
      }
      p += 36 + n;
   }
   *bytes = 0;
   return NULL;
}

/* The frames from the one after the program's work to the last picture's
 * and two more: each the picture scheduled for its present, the display's
 * own (of the colour own) at the others. shown: a bit for each of the
 * three pictures that is scheduled, the first lowest */
static int pic_frames_of(struct pic_run *r, uint32_t first, unsigned shown,
      unsigned long full, int first_done, uint32_t own)
{
   int ok = 1;
   unsigned i;

   for (i = 0; i < 8; i++)
   {
      uint32_t p, want = own;
      if (i || !first_done)
         pic_frame(r);
      p = (pic_present(r) - first) & 0xFFFFFFu;
      if (p < 3 && ((shown >> p) & 1))
         want = PIC_SLOT(p);
      if (pic_colour != want || pic_pixels != full)
      {
         if (getenv("PM_VERBOSE"))
            printf("  present %lu (picture %ld): %08lx x %lu, not %08lx x"
                  " %lu\n", (unsigned long)pic_present(r), (long)p,
                  (unsigned long)pic_colour, pic_pixels,
                  (unsigned long)want, full);
         ok = 0;
      }
   }
   return ok;
}

/* The frames after the state of pic_frames' sixteen-picture run: the
 * pictures from the seventh on at their presents, the display's own
 * after them */
static int pic_many(struct pic_run *r, uint32_t first, unsigned long full)
{
   int ok = 1;
   unsigned i;

   for (i = 0; i < PIC_MANY - 6 + 2; i++)
   {
      const uint32_t p = (pic_present(r) + 1 - first) & 0xFFFFFFu;
      uint32_t want    = p < PIC_MANY ? PIC_SLOT(p) : PIC_RED;
      pic_frame(r);
      if (pic_colour != want || pic_pixels != full)
      {
         if (getenv("PM_VERBOSE"))
            printf("  present %lu: %08lx x %lu, not %08lx\n",
                  (unsigned long)pic_present(r), (unsigned long)pic_colour,
                  pic_pixels, (unsigned long)want);
         ok = 0;
      }
   }
   return ok;
}

/* (the first shown pictures of the three, on the red display) */
static int pic_frames(struct pic_run *r, uint32_t first, unsigned shown,
      unsigned long full, int first_done)
{
   return pic_frames_of(r, first, (1u << shown) - 1, full, first_done,
         PIC_RED);
}

/* One run of the program doing first, then, if not 0, mid, and then what,
 * then twenty frames: the state at the end, malloc'd, and what the
 * program left */
static uint8_t *pic_state_after2(struct core *c, uint32_t first,
      uint32_t mid, uint32_t what, size_t *size, uint32_t *res)
{
   struct pic_run r;
   uint8_t *st = NULL;
   unsigned i;

   if (!pic_start(&r, c))
      return NULL;
   if (pic_do(&r, first, 0, 0) && (!mid || pic_do(&r, mid, 0, 0))
         && pic_do(&r, what, 1, 0))
   {
      for (i = 0; i < 20; i++)
         pic_frame(&r);
      for (i = 0; i < 6; i++)
         res[i] = rd32(r.ram, 0x440 + 4 * i);
      *size = c->serialize_size();
      st    = (uint8_t *)calloc(1, *size);
      if (st && !c->serialize(st, *size))
      {
         free(st);
         st = NULL;
      }
      if (st)
      {
         /* the console's RAM beside it, less what the program keeps of
          * its own work */
         uint8_t *both = (uint8_t *)realloc(st, *size + RAM_SIZE);
         if (both)
         {
            st = both;
            memcpy(st + *size, r.ram, RAM_SIZE);
            memset(st + *size + 0x400, 0, 0x100);
         }
      }
   }
   unload(c);
   return st;
}

static uint8_t *pic_state_after(struct core *c, uint32_t what,
      size_t *size, uint32_t *res)
{
   return pic_state_after2(c, 0x20, 0, what, size, res);
}

static int pic_same(const uint8_t *a, size_t an, const uint8_t *b,
      size_t bn, const char *name)
{
   uint32_t na, nb;
   const uint8_t *sa = state_section(a, an, name, &na);
   const uint8_t *sb = state_section(b, bn, name, &nb);
   return sa && sb && na == nb && !memcmp(sa, sb, na);
}

static void picture_test(struct core *c, const char *scale,
      const char *thread)
{
   struct pic_run r;
   uint8_t *st = NULL, *plain, *drawn;
   size_t st_size = 0, plain_size = 0, drawn_size = 0;
   uint32_t res[6], res2[6], first;
   unsigned long full;
   const int native = !strcmp(scale, "1x(native)");
   int ok;
   unsigned i;

   pic_opt_key[1]   = OPT_INTERNAL_RES;
   pic_opt_value[1] = scale;
   pic_opt_key[2]   = OPT_GPU_THREAD;
   pic_opt_value[2] = thread;
   pic_opt_key[3]   = OPT_FRAME_DUPING;
   pic_opt_value[3] = "disabled";
   can_dupe         = 0;

   /* the pictures at their presents, a present ahead */
   check(pic_start(&r, c), "the core loads the lane's disc");
   pic_frame(&r);
   full = pic_pixels;
   check(pic_colour == PIC_RED && full > 0,
         "the display's own picture is shown");
   check(pic_do(&r, 0x20, 0, 0), "the program reads the port");
   ok = pic_do(&r, 0x11, 1, 0);
   check(ok && rd32(r.ram, 0x444) == 7 && rd32(r.ram, 0x448) == 7,
         "three pictures are drawn and scheduled");
   check(rd32(r.ram, 0x44C) == 0,
         "a rectangle that leaves VRAM is refused");
   check((rd32(r.ram, 0x440) >> 24) == 0x12,
         "the port reads the setting's presents and fields");
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   check(((pic_present(&r) - rd32(r.ram, 0x440)) & 0xFFFFFFu) == 0,
         "the port's count is the present of the frame run");
   check(pic_frames(&r, first, 3, full, 0),
         "the pictures presented are the slots at their presents, in order");
   check((rd32(r.ram, 0x450) & 0xFFFF) == 0,
         "VRAM after each picture is VRAM before it (checking mode)");
   /* for the frame being run, with the work done late in it */
   ok    = pic_do(&r, 0x01, 0, 60000);
   first = rd32(r.ram, 0x440) & 0xFFFFFFu;
   check(ok && pic_frames(&r, first, 3, full, 1),
         "a picture for the frame being scanned out is shown in it");
   /* a hold: the presents after a slot's own that have none scheduled
    * show the newest held slot's picture, so many of them and no more */
   ok    = pic_do(&r, 0x01, 1u | (2u << 24), 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   for (i = 0; i < 8; i++)
   {
      uint32_t p, want = PIC_RED;
      pic_frame(&r);
      p = (pic_present(&r) - first) & 0xFFFFFFu;
      if (p < 3)
         want = PIC_SLOT(p);
      else if (p < 5)
         want = PIC_SLOT(2);
      if (pic_colour != want || pic_pixels != full)
         ok = 0;
   }
   check(ok, "a held slot is shown at the presents after its own, and no"
         " longer than its hold");
   /* a state with pictures scheduled */
   ok    = pic_do(&r, 0x01, 3, 0);
   first = (rd32(r.ram, 0x440) + 3) & 0xFFFFFFu;
   pic_frame(&r);
   st_size = c->serialize_size();
   st      = (uint8_t *)calloc(1, st_size);
   check(ok && st && c->serialize(st, st_size),
         "a state is saved with pictures scheduled");
   {
      const long run = r.run;
      check(pic_frames(&r, first, 3, full, 0), "they are shown after it");
      check(st && c->unserialize(st, st_size), "the state loads");
      r.run = run;
      check(pic_frames(&r, first, 3, full, 0),
            "and they are shown again after its load");
      unload(c);
      /* another run of the core: the state's own pixels at the console's
       * resolution, the picture shown last above it */
      check(pic_start(&r, c) && st && c->unserialize(st, st_size),
            "the state loads in another run of the core");
      r.present0 = (long)((first - 2) & 0xFFFFFFu) - r.run;
      check(pic_frames(&r, first, native ? 3 : 0, full, 0), native
            ? "which shows the pictures from the state's pixels"
            : "which repeats the picture shown last for those it has not");
      unload(c);
   }
   free(st);

   /* a frontend that repeats frames gets each picture as a new one */
   pic_opt_value[3] = "enabled";
   can_dupe         = 1;
   check(pic_start(&r, c) && pic_do(&r, 0x20, 0, 0),
         "the core loads with frame duping");
   for (i = 0; i < 4; i++)
      pic_frame(&r);
   check(pic_colour == PIC_NONE, "an unchanged display is repeated");
   ok    = pic_do(&r, 0x01, 1, 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   for (i = 0; i < 3; i++)
   {
      pic_frame(&r);
      ok = ok && pic_colour == PIC_SLOT((pic_present(&r) - first) & 3)
         && pic_pixels == full;
   }
   check(ok, "each picture is a new frame for it");
   pic_frame(&r);
   check(pic_colour == PIC_RED && pic_pixels == full,
         "and so is the display's own after them");
   pic_frame(&r);
   pic_frame(&r);
   check(pic_colour == PIC_NONE, "which is then repeated again");
   unload(c);
   pic_opt_value[3] = "disabled";
   can_dupe         = 0;

   /* a slot dropped is not shown; a picture is the one the game's own
    * drawing of it makes, pixel for pixel; the display's place in VRAM is
    * where a picture is shown, wherever it was drawn */
   check(pic_start(&r, c) && pic_do(&r, 0x20, 0, 0),
         "the core loads for the pictures' pixels");
   pic_frame(&r);
   ok    = pic_do(&r, 0x111, 1, 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   check(ok && rd32(r.ram, 0x458) == 1
         && pic_frames_of(&r, first, 5, full, 0, PIC_RED)
         && (rd32(r.ram, 0x450) & 0xFFFF) == 0,
         "a slot dropped is not shown, the others are");
   {
      uint32_t slot[3], own[3], red;
      pic_frame(&r);
      red   = pic_hash;
      ok    = pic_do(&r, 0x51, 1, 0);
      first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
      for (i = 0; i < 3; i++)
         slot[i] = red;
      for (i = 0; i < 6; i++)
      {
         const uint32_t p = (pic_present(&r) - first) & 0xFFFFFFu;
         if (p < 3)
            slot[p] = pic_hash;
         pic_frame(&r);
      }
      check(ok && pic_hash == red && slot[0] != red && slot[1] != red
            && slot[2] != red && slot[0] != slot[1] && slot[1] != slot[2]
            && slot[0] != slot[2] && (rd32(r.ram, 0x450) & 0xFFFF) == 0,
            "three pictures with a shaded triangle are shown");
      for (i = 0; i < 3; i++)
      {
         wr32(r.ram, 0x430, i);
         ok = pic_do(&r, 0x80, 0, 0) && ok;
         pic_frame(&r);
         pic_frame(&r);
         own[i] = pic_hash;
      }
      check(ok && own[0] == slot[0] && own[1] == slot[1]
            && own[2] == slot[2],
            "each is the picture the game's own drawing of it shows");
   }
   unload(c);
   /* semi-transparent rectangles over the fill and the triangle, many of
    * them: the picture shown is the game's own drawing of it, and VRAM is
    * as it was (a picture's commands are the picture's, whatever the GPU
    * thread has read of them) */
   check(pic_start(&r, c) && pic_do(&r, 0x20, 0, 0),
         "the core loads for blended rectangles");
   {
      uint32_t slot[3], own[3], red;
      unsigned j;
      pic_frame(&r);
      red   = pic_hash;
      ok    = pic_do(&r, 0x1051, 1, 0);
      first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
      for (i = 0; i < 3; i++)
         slot[i] = red;
      for (i = 0; i < 6; i++)
      {
         const uint32_t p = (pic_present(&r) - first) & 0xFFFFFFu;
         if (p < 3)
            slot[p] = pic_hash;
         pic_frame(&r);
      }
      check(ok && pic_hash == red && slot[0] != red && slot[1] != red
            && slot[2] != red && (rd32(r.ram, 0x450) & 0xFFFF) == 0,
            "three pictures with blended rectangles are shown, VRAM as it was");
      for (i = 0; i < 3; i++)
      {
         wr32(r.ram, 0x430, i);
         ok = pic_do(&r, 0x1080, 0, 0) && ok;
         /* (the game's lane takes its time over a thousand rectangles) */
         for (j = 0; j < 12; j++)
            pic_frame(&r);
         own[i] = pic_hash;
      }
      check(ok && own[0] == slot[0] && own[1] == slot[1]
            && own[2] == slot[2],
            "each is the picture the game's own drawing of it shows");
   }
   unload(c);
   /* a rectangle that is not on whole tiles of the overlay */
   check(pic_start(&r, c) && pic_do(&r, 0x820, 0, 0),
         "the core loads for a rectangle off the overlay's tiles");
   ok    = pic_do(&r, 0x811, 1, 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   for (i = 0; i < 3; i++)
   {
      pic_frame(&r);
      ok = ok && pic_colour == PIC_SLOT((pic_present(&r) - first) & 3)
         && pic_pixels == full;
   }
   check(ok && rd32(r.ram, 0x444) == 7 && rd32(r.ram, 0x448) == 7
         && (rd32(r.ram, 0x450) & 0xFFFF) == 0,
         "its pictures are shown whole and VRAM is as it was");
   unload(c);
   check(pic_start(&r, c) && pic_do(&r, 0x220, 0, 0),
         "the core loads for a display elsewhere in VRAM");
   for (i = 0; i < 4; i++)
      pic_frame(&r);
   check(pic_colour == PIC_GREEN && pic_pixels == full,
         "the display is the other buffer");
   ok    = pic_do(&r, 0x211, 1, 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   check(ok && rd32(r.ram, 0x444) == 7 && rd32(r.ram, 0x448) == 7
         && pic_frames_of(&r, first, 7, full, 0, PIC_GREEN)
         && (rd32(r.ram, 0x450) & 0xFFFF) == 0,
         "pictures drawn in the first buffer are shown at the display's");
   unload(c);

   /* every slot at once: sixteen pictures, at sixteen presents in a row,
    * also after a state saved with ten of them still to come is loaded,
    * in this run and in another */
   check(pic_start(&r, c) && pic_do(&r, 0x20, 0, 0),
         "the core loads for sixteen pictures");
   wr32(r.ram, 0x434, PIC_MANY);
   ok    = pic_do(&r, 0x01, 1, 0);
   first = (rd32(r.ram, 0x440) + 1) & 0xFFFFFFu;
   check(ok && rd32(r.ram, 0x444) == 0xFFFF && rd32(r.ram, 0x448) == 0xFFFF,
         "sixteen pictures are drawn and scheduled");
   for (i = 0; i < 6; i++)
      pic_frame(&r);
   st_size = c->serialize_size();
   st      = (uint8_t *)calloc(1, st_size);
   check(st && c->serialize(st, st_size),
         "a state is saved with ten of them to come");
   {
      const long run = r.run;
      ok = pic_many(&r, first, full);
      check(st && c->unserialize(st, st_size), "the state loads");
      r.run = run;
      check(ok && pic_many(&r, first, full),
            "all sixteen are shown, in order, and after the load");
      unload(c);
      check(pic_start(&r, c) && st && c->unserialize(st, st_size),
            "the state loads in another run of the core");
      r.present0 = (long)((first + 5) & 0xFFFFFFu) - r.run;
      check(native ? pic_many(&r, first, full) : 1,
            "which shows the ten from the state's pixels");
   }
   free(st);
   st = NULL;
   wr32(r.ram, 0x434, 0);
   unload(c);

   /* nothing of the pictures is left in the console */
   plain = pic_state_after(c, 0x20, &plain_size, res);
   drawn = pic_state_after(c, 0x03, &drawn_size, res2);
   check(plain && drawn && res2[1] == 7 && res2[2] == 7,
         "the runs to compare are made");
   if (plain && drawn)
   {
      check(pic_same(plain, plain_size, drawn, drawn_size, "GPU"),
            "VRAM and the GPU's state are those of a run without pictures");
      check(!memcmp(plain + plain_size, drawn + drawn_size, RAM_SIZE),
            "and so is the console's RAM");
      check(res[5] == res2[5],
            "and the time the game's work took");
   }
   free(drawn);
   drawn = pic_state_after(c, 0x07, &drawn_size, res2);
   check(plain && drawn && res2[1] == 7 && res2[2] == 1
         && pic_same(plain, plain_size, drawn, drawn_size, "GPU"),
         "a picture not shown leaves VRAM as it was");
   free(drawn);
   free(plain);
   /* a picture started and left at that is over when the section is: what
    * the game then draws in its rectangle stays */
   plain = pic_state_after2(c, 0x20, 0x80, 0x20, &plain_size, res);
   drawn = pic_state_after2(c, 0x401, 0x80, 0x03, &drawn_size, res2);
   check(plain && drawn && res2[1] == 7 && res2[2] == 7
         && pic_same(plain, plain_size, drawn, drawn_size, "GPU")
         && !memcmp(plain + plain_size, drawn + drawn_size, RAM_SIZE),
         "a picture only started leaves the game's drawing after it alone");
   free(drawn);
   free(plain);
   for (i = 1; i < PIC_OPTS; i++)
      pic_opt_key[i] = NULL;
}

/* Three presents in two fields: every second field begins inside a
 * present. The display is moved there, to the other buffer and back, and
 * the pictures that come after are from that present on, which is part
 * scanned: it is the first picture whole, the lines above the move too */
static void picture_late(struct core *c)
{
   struct pic_run r;
   unsigned long full;
   unsigned k, inside = 0;

   opt_value = "90";
   if (!pic_start(&r, c))
   {
      check(0, "the pictures' program starts at 90");
      opt_value = "120";
      return;
   }
   full = pic_pixels;
   /* (the lines scanned are kept from the first picture on) */
   pic_do(&r, 1, 0, 0);
   for (k = 0; k < 8; k++)
      pic_frame(&r);
   for (k = 0; k < 8; k++)
   {
      const int other = !(k & 1);
      const int did   = pic_do(&r, other ? 0x201 : 1, 0, 0);
      const uint32_t first = rd32(r.ram, 0x440) & 0xFFFFFFu;
      check(did && rd32(r.ram, 0x448) == 7, "the pictures are shown");
      if (pic_present(&r) == first)
         inside++;
      check(pic_frames_of(&r, first, 7, full, 1,
               other ? PIC_GREEN : PIC_RED),
            "a present the display moves in is its picture, whole");
      pic_frame(&r);
   }
   if (getenv("PM_VERBOSE"))
      printf("  %u of 8 for the present being scanned\n", inside);
   check(inside >= 4, "the pictures are for the present being scanned");
   unload(c);
   opt_value = "120";
}

static int picture_mode(const char *core_path, const char *dynarec)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(picture_program,
            sizeof(picture_program) / sizeof(picture_program[0]))
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   pic_opt_key[0]   = OPT_CPU_DYNAREC;
   pic_opt_value[0] = dynarec;
   opt_key          = OPT_LANE_TIME;
   opt_value        = "120";
   picture_test(&c, "1x(native)", "disabled");
   picture_test(&c, "1x(native)", "1");
   picture_test(&c, "2x", "2");
   picture_test(&c, "4x", "disabled");
   picture_late(&c);
   /* and with PGXP keeping its values for the game's vertices */
   pgxp_mode = "memory only";
   picture_test(&c, "2x", "1");
   pgxp_mode = NULL;
   pic_opt_key[0] = NULL;
   opt_key        = NULL;
   opt_value      = NULL;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
   return failures != 0;
}

/* Interrupts at a patch's hook (the lane's hook patch, of no game;
 * tools/patch_manager/hook_test.S): a routine's `jr $ra` replaced by a
 * jump into the patch's code, which returns. The program runs the same
 * loop of calls with the routine as the game has it and with the hook,
 * root counter 2's interrupt coming at every instruction in turn, and
 * logs where each interrupt is taken and its cause. With the hook every
 * one is taken where and as without it: at the hook's word the cause is
 * the game's own instruction's, and none is taken in the patch's code */
static const uint32_t hook_program[] = {
   0x0BF0009Du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x3C1A8000u, 0x8F5B0404u, 0x00000000u, 0x277B0001u, 0xAF5B0404u, 0x277BFFFFu,
   0x2F7A00FFu, 0x1340000Fu, 0x001BD900u, 0x3C1A8000u, 0x8F5A0408u, 0x00000000u,
   0x037AD821u, 0x3C1A1F80u, 0x8F5A1120u, 0x00000000u, 0xAF7A0008u, 0x401A7000u,
   0x00000000u, 0xAF7A0000u, 0x401A6800u, 0x00000000u, 0xAF7A0004u, 0x3C1A8000u,
   0x8F5B0404u, 0x3C1A1F80u, 0x337B001Fu, 0x277B07D3u, 0xAF5B1128u, 0x241BFFBFu,
   0xAF5B1070u, 0x401A7000u, 0x00000000u, 0x03400008u, 0x42000010u, 0x0260F809u,
   0x00000000u, 0x2652FFFFu, 0x1640FFFCu, 0x00000000u, 0x03200008u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
   0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x03E00008u,
   0x00000000u, 0x3C1D801Fu, 0x3C08BFC0u, 0x2508020Cu, 0x3C098000u, 0x35290F80u,
   0x3C0A8000u, 0x354A1F80u, 0x240B001Au, 0x8D0C0000u, 0x25080004u, 0xAD2C0000u,
   0xAD4C0000u, 0x25290004u, 0x256BFFFFu, 0x1560FFF9u, 0x254A0004u, 0x3C0B8000u,
   0x8D6C0400u, 0x00000000u, 0x1180FFFDu, 0x00000000u, 0x3C081F80u, 0x240C0058u,
   0xAD0C1124u, 0x240C0040u, 0xAD0C1074u, 0x24160002u, 0x3C0E8000u, 0x35CE2000u,
   0x3C0D8000u, 0x35AD1F80u, 0x04110010u, 0x00000000u, 0xAD6F0410u, 0x3C0E8000u,
   0x35CE3000u, 0x3C0D8000u, 0x35AD0F80u, 0x04110009u, 0x00000000u, 0xAD6F0414u,
   0x26D6FFFFu, 0x16C0FFF0u, 0x00000000u, 0x240C0001u, 0xAD6C040Cu, 0x1000FFFFu,
   0x00000000u, 0x03E0B825u, 0x3C0C0040u, 0x408C6000u, 0xAD600404u, 0xAD6E0408u,
   0x25B30040u, 0x34129C40u, 0x3C19BFC0u, 0x27390384u, 0x240C07D3u, 0xAD0C1128u,
   0x240CFFBFu, 0xAD0C1070u, 0xAD001120u, 0x3C0C0040u, 0x358C0401u, 0x408C6000u,
   0x00000000u, 0x01A00008u, 0x00000000u, 0x3C0C0040u, 0x408C6000u, 0x00000000u,
   0x8D6F0404u, 0x02E00008u, 0x00000000u, 0x00000000u
};

#define HOOK_LOG 255

static int hook_run(struct core *c, const char *value, uint32_t *site,
      unsigned *na, unsigned *nb, uint32_t *loga, uint32_t *logb)
{
   uint8_t *ram;
   unsigned i;
   int done;

   opt_value = value;
   if (!load(c, "pm_lane.cue"))
      return 0;
   ram = (uint8_t *)c->get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      unload(c);
      return 0;
   }
   for (i = 0; i < 3; i++)
      c->run();
   *site = rd32(ram, 0xFE0);
   wr32(ram, 0x400, 1);
   for (i = 0; i < 40 && !rd32(ram, 0x40C); i++)
      c->run();
   done = rd32(ram, 0x40C) == 1;
   *na  = rd32(ram, 0x410);
   *nb  = rd32(ram, 0x414);
   for (i = 0; i < 4 * HOOK_LOG; i++)
   {
      loga[i] = rd32(ram, 0x2000 + 4 * i);
      logb[i] = rd32(ram, 0x3000 + 4 * i);
   }
   unload(c);
   return done;
}

/* an address in a block as its offset, marked */
static uint32_t hook_where(uint32_t epc, uint32_t block)
{
   return epc - block < 0x68 ? 0x10000000u | (epc - block) : epc;
}

/* the second block's log with the patch off, for the run with it on */
static uint32_t hook_off_b[4 * HOOK_LOG];
static unsigned hook_off_nb;

static void hook_test(struct core *c, const char *value, int exact)
{
   static uint32_t loga[4 * HOOK_LOG], logb[4 * HOOK_LOG];
   unsigned na = 0, nb = 0, i, n, same = 1, at_site = 0, in_code = 0;
   uint32_t site = 0, late_a = 0, late_b = 0;
   int ok = hook_run(c, value, &site, &na, &nb, loga, logb);

   check(ok, "the program runs both loops");
   if (value)
      check(site == 0x08200040u, "the hook is in");
   check(na >= 100 && nb >= 100, "interrupts come in both loops");
   n = na < HOOK_LOG ? na : HOOK_LOG;
   for (i = 0; i < n; i++)
   {
      uint32_t a = hook_where(loga[4 * i], 0x80001F80u);
      uint32_t b = hook_where(logb[4 * i], 0x80000F80u);
      /* the system clock's cycles from the interrupt's coming to the
       * handler's read of the counter */
      uint32_t la = loga[4 * i + 2] & 0xFFFFu, lb = logb[4 * i + 2] & 0xFFFFu;
      if (a != b || loga[4 * i + 1] != logb[4 * i + 1])
      {
         if (same && getenv("PM_VERBOSE"))
            printf("  interrupt %u: %08x cause %08x without, %08x cause"
                  " %08x with\n", i, (unsigned)a, (unsigned)loga[4 * i + 1],
                  (unsigned)b, (unsigned)logb[4 * i + 1]);
         same = 0;
      }
      if (a == 0x10000060u)
         at_site++;
      if ((logb[4 * i] & 0x1FFFFFFFu) >= 0x00800000u)
         in_code++;
      if (la > late_a)
         late_a = la;
      if (lb > late_b)
         late_b = lb;
   }
   /* (a dynarec takes an interrupt where it next stops for an event,
    * at the end of a block: only the interpreter is held to the cycle,
    * and both are to none in the patch's code, and to none taken later
    * with the hook than the latest without it, give or take a block) */
   if (exact)
   {
      check(na == nb, "as many interrupts with the hook as without");
      check(at_site > 0, "interrupts come at the hook's word");
      check(same, "each is taken where and as without the hook");
   }
   check(!in_code, "none in the patch's code");
   check(late_b <= late_a + 32, "none later with the hook than without");
   /* (a dynarec too takes one at once where the events that raised it
    * ran, not at its next stop: how far that is would depend on how
    * many stops the devices make) */
   check(late_a <= 128, "each is taken within 128 cycles of its coming");
   if (!value)
   {
      memcpy(hook_off_b, logb, sizeof(hook_off_b));
      hook_off_nb = nb;
   }
   else
   {
      /* the same block, the same code but the hook's word, with the
       * patch off and on: on either CPU core every interrupt is taken
       * where, when and as without the hook */
      unsigned m = nb < HOOK_LOG ? nb : HOOK_LOG, k = 0;
      if (nb == hook_off_nb)
         for (k = 0; k < m; k++)
            if (memcmp(&hook_off_b[4 * k], &logb[4 * k], 12))
               break;
      if (k < m && getenv("PM_VERBOSE"))
         printf("  interrupt %u of the hook's block: %08x %08x %04x off,"
               " %08x %08x %04x on\n", k, (unsigned)hook_off_b[4 * k],
               (unsigned)hook_off_b[4 * k + 1],
               (unsigned)(hook_off_b[4 * k + 2] & 0xFFFFu),
               (unsigned)logb[4 * k], (unsigned)logb[4 * k + 1],
               (unsigned)(logb[4 * k + 2] & 0xFFFFu));
      check(nb == hook_off_nb && k == m,
            "the hook's block's interrupts are those of the patch off");
   }
   if (getenv("PM_VERBOSE"))
      printf("  hook %s: %u and %u interrupts, %u at the hook's word, %u"
            " in the patch's code, latest %u and %u cycles after coming\n",
            value ? value : "off", na, nb, at_site, in_code,
            (unsigned)late_a, (unsigned)late_b);
}

static int hook_mode(const char *core_path, const char *dynarec)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(hook_program,
            sizeof(hook_program) / sizeof(hook_program[0]))
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   opt_key     = OPT_LANE_HOOK;
   hook_test(&c, NULL, !strcmp(dynarec, "disabled"));
   hook_test(&c, "enabled", !strcmp(dynarec, "disabled"));
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
   return failures != 0;
}

/* The BIOS image's program for stores in branch delay slots:
 * dsstore_test.S, which says what it leaves in RAM */
static const uint32_t dsstore_program[] = {
   0x3C108000u, 0x3C118001u, 0x3C08BFC0u, 0x250801B0u, 0x02204825u, 0x340A0005u,
   0x8D0B0000u, 0x25080004u, 0xAD2B0000u, 0x254AFFFFu, 0x1540FFFBu, 0x25290004u,
   0x3C12005Bu, 0x36528D80u, 0x0220F809u, 0x00000000u, 0x2652FFFFu, 0x1640FFFCu,
   0x00000000u, 0xAE020400u, 0x34130BB8u, 0x00005825u, 0x3C08BFC0u, 0x250801C4u,
   0x26290004u, 0x340A0004u, 0x910C0000u, 0x25080001u, 0x25290001u, 0x256B0001u,
   0x254AFFFFu, 0x1540FFFAu, 0xA12CFFFFu, 0x0220F809u, 0x00000000u, 0x2673FFFFu,
   0x1660FFF1u, 0x00000000u, 0xAE020404u, 0xAE0B040Cu, 0x3C081111u, 0x35082222u,
   0xAE080420u, 0x3C083333u, 0x35084444u, 0xAE080424u, 0x3C085555u, 0x35086666u,
   0xAE080428u, 0x3C087777u, 0x35088888u, 0xAE08042Cu, 0x0000A025u, 0x34130BB8u,
   0x8E040420u, 0x8E050424u, 0x8E060428u, 0x8E07042Cu, 0x24840001u, 0x24A50001u,
   0x24C60001u, 0x24E70001u, 0x3C08BFC0u, 0x250801C4u, 0x26290004u, 0x340A0004u,
   0x910C0000u, 0x25080001u, 0x25290001u, 0x254AFFFFu, 0x1540FFFBu, 0xA12CFFFFu,
   0x3C0F8000u, 0x8DEF0420u, 0xAE040430u, 0xAE050434u, 0xAE060438u, 0xAE0F043Cu,
   0x8E0E0420u, 0x00000000u, 0x15EE0010u, 0x00000000u, 0x8E0E0420u, 0x00000000u,
   0x25CE0001u, 0x148E000Bu, 0x00000000u, 0x8E0E0424u, 0x00000000u, 0x25CE0001u,
   0x14AE0006u, 0x00000000u, 0x8E0E0428u, 0x00000000u, 0x25CE0001u, 0x10CE0002u,
   0x00000000u, 0x26940001u, 0x0220F809u, 0x00000000u, 0x2673FFFFu, 0x1660FFD0u,
   0x00000000u, 0xAE140410u, 0x340D0001u, 0xAE0D0408u, 0x1000FFFFu, 0x00000000u,
   0x24020001u, 0x24030002u, 0x00431021u, 0x03E00008u, 0x00000000u, 0x24030005u,
   0x00000000u, 0x00000000u
};

/* A byte copy loop whose store is in its branch's delay slot overwrites
 * the interior of a routine the dynarec has compiled: the routine must run
 * as it was written, and the loop copy all of its bytes. With the
 * dynarec option at dynarec. */
static int dsstore_mode(const char *core_path, const char *dynarec)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   const uint8_t *ram;
   unsigned i;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(dsstore_program,
            sizeof(dsstore_program) / sizeof(dsstore_program[0]))
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   opt_key     = NULL;
   opt_value   = NULL;
   if (!load(&c, "pm_lane.cue"))
      return 1;
   ram = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   for (i = 0; ram && i < 600 && rd32(ram, 0x408) != 1; i++)
      c.run();
   check(ram && rd32(ram, 0x408) == 1, "the program runs to its end");
   if (ram)
   {
      printf("  result before %u, after %u, bytes copied %u, registers lost %u\n",
            (unsigned)rd32(ram, 0x400), (unsigned)rd32(ram, 0x404),
            (unsigned)rd32(ram, 0x40C), (unsigned)rd32(ram, 0x410));
      check(rd32(ram, 0x400) == 3, "the routine returns 1 + 2");
      check(rd32(ram, 0x40C) == 12000, "the loop copies 12000 bytes");
      check(rd32(ram, 0x404) == 6,
            "the routine as the copy left it returns 1 + 5");
      check(rd32(ram, 0x410) == 0,
            "a register holds its value across such a store");
   }
   unload(&c);
   extra_key = extra_value = NULL;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
   return failures != 0;
}

/* The BIOS image's program for loads and stores where nothing is mapped:
 * unmapped_test.S, which says what it leaves in RAM */
static const uint32_t unmapped_program[] = {
   0x3C108000u, 0x3C08BF81u, 0x3C0A0003u, 0x354A0D40u, 0x00005825u, 0x00006025u,
   0xAD0C0000u, 0x8D090000u, 0x258C0001u, 0x254AFFFFu, 0x1540FFFBu, 0x01695821u,
   0xAE0B0400u, 0xAE0C0404u, 0x340D0001u, 0xAE0D0408u, 0x1000FFFFu, 0x00000000u,
   0x00000000u, 0x00000000u
};

/* Loads and stores where nothing is mapped answer as the bus does, on
 * either CPU core: the dynarec goes on with them, as the interpreter
 * does, and does not stop. With the dynarec option at dynarec. */
static int unmapped_mode(const char *core_path, const char *dynarec)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   const uint8_t *ram;
   unsigned i;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   if (!write_bios(unmapped_program,
            sizeof(unmapped_program) / sizeof(unmapped_program[0]))
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = dynarec;
   opt_key     = NULL;
   opt_value   = NULL;
   dynarec_faults = 0;
   if (!load(&c, "pm_lane.cue"))
      return 1;
   ram = (const uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   for (i = 0; ram && i < 600 && rd32(ram, 0x408) != 1; i++)
      c.run();
   check(ram && rd32(ram, 0x408) == 1, "the program runs to its end");
   if (ram)
   {
      printf("  turns %u, the loads' sum %u, dynarec stops %lu\n",
            (unsigned)rd32(ram, 0x404), (unsigned)rd32(ram, 0x400),
            dynarec_faults);
      check(rd32(ram, 0x404) == 200000, "the loop runs all its turns");
      check(rd32(ram, 0x400) == 0, "nothing mapped answers 0");
      check(!dynarec_faults, "the dynarec goes on");
   }
   unload(&c);
   extra_key = extra_value = NULL;
   write_bios(idle_loop, sizeof(idle_loop) / sizeof(idle_loop[0]));
   return failures != 0;
}

/* The lane's disc and the picture program as the BIOS, in the directory
 * the host is run in, for a host that cannot write the console's RAM
 * (tools/patch_manager/picture_hw.sh): each of up to four arguments
 * "blank:what:lead:picture" has the program do what (hexadecimal, see
 * picture_test.S) at that vertical blank. */
/* picture-rows <ppm>: the first and the last row that are not of one colour
 * (but for what an output's dither adds), from 1 (0: none), and the rows
 * there are */
static int picture_rows(const char *path)
{
   FILE *f = fopen(path, "rb");
   unsigned w, h, x, y, top = 0, last = 0;
   uint8_t *row;
   if (!f || fscanf(f, "P6 %u %u %*u", &w, &h) != 2 || fgetc(f) == EOF
         || !(row = (uint8_t *)malloc(w * 3u + 3u)))
      return 1;
   for (y = 0; y < h && fread(row, 3, w, f) == w; y++)
      for (x = 3; x < w * 3u && last != y + 1; x++)
         if (abs((int)row[x] - (int)row[x % 3u]) > 16)
         {
            last = y + 1;
            if (!top)
               top = last;
         }
   fclose(f);
   free(row);
   printf("%u-%u/%u\n", top, last, h);
   return 0;
}

static int picture_files(int n, char **spec)
{
   static uint32_t words[sizeof(picture_program)
      / sizeof(picture_program[0])];
   const unsigned count = sizeof(words) / sizeof(words[0]);
   int i;

   memcpy(words, picture_program, sizeof(words));
   for (i = 0; i < n && i < 4; i++)
   {
      unsigned long at = 0, what = 0, lead = 0, scene = 0;
      if (sscanf(spec[i], "%lu:%lx:%lu:%lu", &at, &what, &lead, &scene) < 2)
      {
         printf("FAIL: %s is not blank:what:lead:picture\n", spec[i]);
         return 1;
      }
      words[2 + 4 * i] = (uint32_t)at;
      words[3 + 4 * i] = (uint32_t)what;
      words[4 + 4 * i] = (uint32_t)lead;
      words[5 + 4 * i] = (uint32_t)scene;
   }
   if (!write_bios(words, count)
         || !write_disc("pm_lane", "cdrom:SLUS_Z00.0Z;1"))
   {
      printf("FAIL: cannot write the BIOS or the disc\n");
      return 1;
   }
   return 0;
}

/* The Unlocked FPS Type option: which games have it, the PAL list, and that
 * Real is only where a group is checked for it */
/* A part of a game that needs a faster CPU with the Real type has it
 * while its words are in; with another part loaded there, or with
 * Interpolated, the clock is the setting's own, and the game's pace with
 * it */
static void fps_type_clock(const char *serial)
{
   const patch_manager_game_t *game = patch_manager_find(serial);
   const patch_manager_patch_t *p;
   uint8_t *ram  = (uint8_t *)calloc(1, RAM_SIZE);
   uint8_t *pmem = (uint8_t *)calloc(1, PATCH_MANAGER_MEM_SIZE);
   unsigned g, i, with = 0;

   check(game && ram && pmem, "a game of parts and its memory");
   if (!game || !ram || !pmem)
   {
      free(ram);
      free(pmem);
      return;
   }
   p = &game->patches[0];
   patch_manager_set_memory(pmem, PATCH_MANAGER_MEM_SIZE);
   patch_manager_set_game(game);
   patch_manager_select(0, "60");
   patch_manager_set_fps_type(1);
   wr32(ram, p->ready.address, 1);
   for (g = 0; g < p->num_groups; g++)
   {
      const patch_manager_group_t *grp = &p->groups[g];
      if (grp->cpu_percent)
         with++;
      group_put(ram, grp, GROUP_OWN);
      for (i = 0; i < 3; i++)
         frame(ram);
      check(group_is(ram, grp, GROUP_PATCHED), "the part's words are in");
      check(patch_manager_cpu_percent() == grp->cpu_percent,
            "the CPU has the clock the part needs");
      if (grp->real)
      {
         patch_manager_set_fps_type(0);
         frame(ram);
         check(!patch_manager_cpu_percent(),
               "with Interpolated the clock is the game's own");
         patch_manager_set_fps_type(1);
         for (i = 0; i < 3; i++)
            frame(ram);
         check(patch_manager_cpu_percent() == grp->cpu_percent,
               "and the part's again with Real");
      }
      group_put(ram, grp, GROUP_OTHER);
      frame(ram);
      check(!patch_manager_cpu_percent(),
            "with another part there the clock is the game's own");
   }
   check(with == 2, "the field and the world map need a faster CPU");
   patch_manager_set_fps_type(0);
   patch_manager_select(0, NULL);
   patch_manager_set_game(NULL);
   patch_manager_set_memory(NULL, 0);
   free(ram);
   free(pmem);
}

static int fps_type_mode(void)
{
   static const char *const serials[] = {
      "SCUS-94300", "SCES-00001", "SLPS-00001", "SCUS-94301", "SLUS-00214", "SCES-00242", "SLPS-00150",
      "SCUS-94163",
      "SCUS-94164",
      "SCUS-94165", "SLUS-90049"
   };
   static const char *const palv[] = {"30", "50", "60", "90", "120"};
   const patch_manager_game_t *lane = patch_manager_find("SLES-Z000Z");
   const patch_manager_patch_t *lp  = NULL;
   unsigned i, j, k, n;

   check(!patch_manager_has_fps_type(NULL), "no game has no type option");
   for (i = 0; i < sizeof(serials) / sizeof(serials[0]); i++)
   {
      const patch_manager_game_t *g = patch_manager_find(serials[i]);
      patch_manager_patch_t q;
      patch_manager_game_t none;

      check(g && patch_manager_has_fps_type(g),
            "a game with an FPS Unlock has the type option");
      if (!g)
         continue;
      /* Real is Interpolated wherever no group is checked for it: only
       * the field of the three NTSC releases of the game with the
       * 0x16xxx serials, Ridge Racer's race on the Turbo Mode Bonus
       * Disc and the USA, European and Japanese discs, and Ridge Racer
       * Revolution's on the USA, European and Japanese discs have one
       * so far */
      patch_manager_set_fps_type(1);
      for (j = 0; j < g->num_patches; j++)
         for (k = 0; k < g->patches[j].num_groups; k++)
            check(!patch_manager_group_real(&g->patches[j].groups[k])
                  || !strncmp(serials[i], "SCUS-9416", 9)
                  || !strcmp(serials[i], "SLUS-90049")
                  || !strcmp(serials[i], "SCUS-94300")
                  || !strcmp(serials[i], "SCES-00001")
                  || !strcmp(serials[i], "SLPS-00001")
                  || !strcmp(serials[i], "SLUS-00214")
                  || !strcmp(serials[i], "SLPS-00150")
                  || !strcmp(serials[i], "SCES-00242"),
                  "no group of another game runs as Real yet");
      patch_manager_set_fps_type(0);
      q          = g->patches[0];
      q.flags   &= ~PATCH_MANAGER_FPS_TYPE;
      none.serial      = "X";
      none.patches     = &q;
      none.num_patches = 1;
      check(!patch_manager_has_fps_type(&none),
            "without a flagged patch there is no type option");
   }
   /* Burning Road has only Interpolated (patch_manager/burning_road/
    * README.md, "Why no Real"): no type option */
   for (i = 0; i < 3; i++)
   {
      static const char *const br[] = {"SLUS-00324", "SLES-00345",
         "SLPS-00518"};
      const patch_manager_game_t *g = patch_manager_find(br[i]);
      check(g && !patch_manager_has_fps_type(g),
            "Burning Road has no FPS Unlock Type option");
   }
   fps_type_clock("SCUS-94163");
   fps_type_clock("SCES-00867");
   fps_type_clock("SLPS-00700");
   fps_type_clock("SLPS-01057");
   check(lane != NULL, "the lane has patches");
   for (i = 0; lane && i < lane->num_patches; i++)
      if (lane->patches[i].flags & PATCH_MANAGER_FPS_TYPE)
         lp = &lane->patches[i];
   check(lp && lp->num_groups == 2, "the lane has an FPS unlock of two groups");
   if (!lp)
      return 1;
   patch_manager_set_pal(0);
   check(patch_manager_values(lp, &n) == lp->values && n == 6
         && !strcmp(lp->values[0].value, "59.83")
         && !strcmp(lp->values[5].value, "120"),
         "the NTSC list is as it was");
   patch_manager_set_pal(1);
   {
      const patch_manager_value_t *v = patch_manager_values(lp, &n);
      check(n == 5, "the PAL list has five rates");
      for (i = 0; i < n && i < 5; i++)
         check(!strcmp(v[i].value, palv[i]), "the PAL list is 30 50 60 90 120");
   }
   patch_manager_set_pal(0);
   patch_manager_set_fps_type(0);
   check(!patch_manager_fps_real()
         && !patch_manager_group_real(&lp->groups[0])
         && !patch_manager_group_real(&lp->groups[1]),
         "Interpolated: no group is Real");
   patch_manager_set_fps_type(1);
   check(patch_manager_fps_real() && patch_manager_group_real(&lp->groups[0])
         && !patch_manager_group_real(&lp->groups[1])
         && !patch_manager_group_real(NULL),
         "Real: a checked group is, an unchecked one stays Interpolated");
   patch_manager_set_fps_type(0);
   return failures != 0;
}

/* Final Fantasy VII's chocobo race at 120 (a disc and a console's BIOS
 * of the user's, ff7choco <core> <cue>, the BIOS as scph5501.bin in the
 * working directory): from power on through the opening to a field, the
 * race asked for by the field's request (0x8009ABF4, 0x8009ACE6 = 1),
 * started, and run on to a place where it draws its background (the
 * reverse ordering table the race clears for it); then at 120 every picture between
 * the race's ticks has the background the race draws, as its own
 * pictures do: none is blacker than the pictures beside it by more than
 * one pixel in 200 (without it, 1,236 of the 84,000) */
#define FF7_UP    4u
#define FF7_START 3u
#define FF7_A     8u
#define FF7_B     0u

static void ff7_run(struct core *c, unsigned n)
{
   while (n--)
      c->run();
}

static void ff7_tap(struct core *c, unsigned button, unsigned k)
{
   host_pad |= 1u << button;
   ff7_run(c, k);
   host_pad &= ~(1u << button);
   ff7_run(c, 4);
}

/* Where each release has the words the ff7real lane reads and sets */
struct ff7_words
{
   const char *name;
   uint32_t module;    /* what runs: 1 a field, 3 the world map */
   uint32_t map;       /* the field's number */
   uint32_t request;   /* the field's request, two words */
   uint32_t callback;  /* the vertical blank callback's mode */
   uint32_t actor;     /* the first actor's place, x then y */
   uint32_t no_fights; /* the world's encounters off, a byte */
   uint32_t w_place;   /* on the world map: the actor's place */
   uint32_t w_walked;  /* the ticks walked */
   uint32_t w_fields;  /* the fields of a tick */
   uint32_t w_list;    /* the first of the scripts' entities */
   uint32_t env[2];    /* the layers' drawing offset in each of the
                        * field's two frames, the scroll in it */
   uint32_t effects;   /* the effects on models, 0x400 bytes */
   uint32_t status;    /* a fight: what is drawn of the first actor's
                        * state, the next 0x74 bytes on */
   uint32_t states;    /* the first actor's state itself */
   uint32_t counts;    /* what his counts down began at */
   uint32_t queue;     /* what the actors are to do, 16 of two words; the
                        * next one's number at + 0x84 */
   uint32_t w_bridge;  /* on the world map: a hanging bridge, its tile 4, 14 */
   uint32_t windows;   /* the message windows, 0x30 bytes each */
   uint32_t windows_n; /* how many there are, a byte */
   uint32_t script;    /* the ending's: where it is in its list of steps, */
   uint32_t roll;      /* the list for the end of the game, */
   uint32_t stars;     /* and the part of it with the stars, 0 none */
};
static const struct ff7_words ff7_releases[] = {
   {"us",  0x9C560, 0x9A05C, 0x9ABF4, 0x95DD4, 0x74EB0, 0x9AC2F,
      0x109D4C, 0x11627C, 0x11650C, 0x10AD38, {0xE8FD0, 0x10086C}, 0xDFDFC,
      0x151200, 0xF83E0, 0xF5BB8, 0xF3958, 0xC6910, 0x83274, 0x71E2C,
      0xA6528, 0xA5048, 0xA6374},
   {"pal", 0x9C42C, 0x99F2C, 0x9AAC0, 0x95CA8, 0x74D94, 0x9AAFB,
      0x109D10, 0x116240, 0x1164D0, 0x10ACFC, {0xE8FE8, 0x100884}, 0xDFE14,
      0x151214, 0xF83F4, 0xF5BCC, 0xF396C, 0xC68D4, 0x83148, 0x71D10,
      0xA6904, 0xA5424, 0xA6750},
   {"int", 0x9BBB0, 0x996B0, 0x9A244, 0x9542C, 0x74D18, 0x9A27F,
      0x109D1C, 0x11624C, 0x1164DC, 0x10AD08, {0xDB134, 0xF29D0}, 0xD5A9C,
      0x1515FC, 0xF87DC, 0xF5FB4, 0xF3D54, 0xC68E0, 0x828CC, 0x71C94,
      0xA57E8, 0xA4B80, 0xA5674},
   {"jp",  0x9ACF8, 0x987F4, 0x9938C, 0x9456C, 0x73E68, 0x993C7,
      0x109B8C, 0x1160B8, 0x116348, 0x10AB78, {0xE865C, 0xFFD6C}, 0xDF51C,
      0x151294, 0xF8478, 0xF5E84, 0xF3C24, 0xC5F50, 0x81A0C, 0x70DE4,
      0xA4924, 0xA3D18, 0}
};
static const struct ff7_words *ff7_at = &ff7_releases[0];

/* the opening, then a field */
static void ff7_to_field(struct core *c, const uint8_t *ram)
{
   unsigned i;
   ff7_run(c, 2500);
   ff7_tap(c, FF7_UP, 3);
   ff7_run(c, 20);
   ff7_tap(c, FF7_A, 3);
   ff7_run(c, 60);
   for (i = 0; i < 600 && rd32(ram, ff7_at->module) != 1; i++)
   {
      /* (from about when the title comes: out of the load screen, where
       * a press took "Continue") */
      if (i >= 10)
      {
         ff7_tap(c, FF7_B, 3);
         ff7_run(c, 60);
      }
      ff7_tap(c, FF7_UP, 3);
      ff7_run(c, 12);
      ff7_tap(c, FF7_A, 3);
      ff7_run(c, 20);
   }
   check(rd32(ram, ff7_at->module) == 1, "the game reaches a field");
}

/* the race draws its background (the NTSC-U module's words) */
static int ff7_choco_bg(const uint8_t *ram)
{
   const uint32_t courses = rd32(ram, 0xB7500u) & 0x1FFFFFu;
   const uint32_t leader  = rd32(ram, 0xB753Cu);
   uint32_t place, at;
   if (leader > 7 || !courses)
      return 0;
   place = (uint32_t)(int32_t)(int16_t)(rd32(ram, 0xB75CCu + leader * 0xA4u)
         & 0xFFFFu);
   at    = courses + (place & 0xFFFFu) * 24u + 0x17u;
   return at < 0x200000u && (ram[at] & 1);
}

static int ff7_choco_mode(const char *core_path, const char *cue)
{
   enum { N = 96, NEAR = 4 };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   unsigned long black[N], worst = 0, area = 0;
   uint32_t hash[N];
   unsigned i, j, changes = 0;
   uint8_t *ram;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   /* the race, by the field's request, asked again until the field
    * takes it */
   for (i = 0; i < 200 && rd32(ram, 0x9C560) != 7; i++)
   {
      if (rd32(ram, 0x9C560) == 1)
      {
         wr32(ram, 0x9ACE4, 0x00010000u);
         wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
      }
      ff7_run(&c, 60);
   }
   ff7_run(&c, 300);
   check(rd32(ram, 0x9C560) == 7, "the field's request starts the race");
   for (i = 0; i < 3; i++)
   {
      ff7_tap(&c, FF7_START, 8);
      ff7_run(&c, 120);
   }
   /* on to where the race draws a background (its course's flags, the
    * byte at +0x17 of the course record of the leader's place) */
   for (i = 0; i < 400 && !ff7_choco_bg(ram); i++)
      ff7_run(&c, 30);
   check(ff7_choco_bg(ram), "the race comes to a place with a background");
   /* at 120 */
   opt_value   = "120";
   opt_updated = true;
   ff7_run(&c, 240);
   for (i = 0; i < N; i++)
   {
      c.run();
      black[i] = pic_black;
      hash[i]  = pic_hash;
      if (pic_area > area)
         area = pic_area;
      if (i && hash[i] != hash[i - 1])
         changes++;
   }
   for (i = 0; i < N; i++)
   {
      unsigned long least = black[i];
      for (j = i > NEAR ? i - NEAR : 0; j < N && j <= i + NEAR; j++)
         if (black[j] < least)
            least = black[j];
      if (black[i] - least > worst)
         worst = black[i] - least;
   }
   if (getenv("PM_VERBOSE"))
      printf("  race at 120: %u new pictures in %u, %lu pixels, the most"
            " a picture is blacker than those beside it: %lu\n",
            changes, (unsigned)N, area, worst);
   check(rd32(ram, 0x9C560) == 7 && changes > N / 2 && ff7_choco_bg(ram),
         "the race runs at 120 with pictures between its ticks");
   check(area && worst <= area / 200,
         "every picture between has the race's background");
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Final Fantasy VII's snowboard, ff7back <core> <cue> as ff7choco: entered
 * by the field's request and raced. No picture between is after one it
 * comes before: at 90 and 120 no more of the picture goes back to where it
 * was than with the patch off. (Its display reads the clock as it is
 * drawn, and its snow's picture is of a count its drawing adds to.) */
static int ff7_back_mode(const char *core_path, const char *cue)
{
   static const char *const rates[] = {NULL, "90", "120"};
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram;
   void *at;
   size_t size;
   unsigned i, r, back[3];

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   for (i = 0; i < 200 && rd32(ram, 0x9C560) != 8; i++)
   {
      if (rd32(ram, 0x9C560) == 1)
      {
         wr32(ram, 0x9ACE4, 0x00020000u);
         wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
      }
      ff7_run(&c, 60);
   }
   check(rd32(ram, 0x9C560) == 8, "the field's request starts the snowboard");
   /* its menus, until its clock runs (the byte at 0x801027A4) */
   for (i = 0; i < 60 && !ram[0x1027A4]; i++)
   {
      ff7_tap(&c, FF7_B, 8);
      ff7_run(&c, 60);
      if (ram[0x1027A4])
         break;
      ff7_tap(&c, FF7_A, 8);
      ff7_run(&c, 60);
   }
   check(ram[0x1027A4], "the race is on");
   /* (up held, the board goes on for the length of the test) */
   host_pad |= 1u << FF7_UP;
   ff7_run(&c, 300);
   size = c.serialize_size();
   at   = malloc(size ? size : 1);
   check(at && c.serialize(at, size), "a state in the race");
   for (r = 0; at && r < 3; r++)
   {
      if (!c.unserialize(at, size))
         break;
      opt_value   = rates[r];
      opt_updated = true;
      ff7_run(&c, 60);
      pic_back_on     = 1;
      pic_back_n      = 0;
      pic_back_new    = 0;
      pic_back_blocks = 0;
      ff7_run(&c, r == 0 ? 300 : r == 1 ? 450 : 600);
      pic_back_on = 0;
      back[r]     = pic_back_blocks;
      if (getenv("PM_VERBOSE"))
         printf("  %s: %u new pictures in 300 fields, %u blocks went"
               " back\n", r ? rates[r] : "off", pic_back_new, back[r]);
      check(pic_back_new >= (r == 0 ? 250u : r == 1 ? 330u : 380u),
            "the board goes on, with pictures between");
      check(back[r] <= back[0], "no picture is after one it comes before");
   }
   host_pad &= ~(1u << FF7_UP);
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Final Fantasy VII's pictures between ticks drawn again exactly, ff7redraw
 * <core> <cue> [release] as ff7real: the minigames and the world map, each
 * entered by the field's request and played. A builder's state in patch
 * memory has a word for tests, the fraction every picture between is at:
 * put in a savestate as 4096, each is the tick's own state, so whatever the
 * builder draws twice, leaves out or reads after the tick stepped it is a
 * picture of its own. There must be no more pictures than the game makes
 * with the patch off. */
struct ff7_redraw_at
{
   const char *name;
   unsigned module;
   unsigned request;   /* the minigame's number; 6 the world map, 7 a
                        * scene of the field's */
   uint32_t magic;     /* the builder's state in patch memory */
   unsigned word;      /* its fraction for tests */
   unsigned pad;       /* held */
};

/* the fraction in the state's bytes; 0 where the builder has no state */
static int ff7_put_fraction(uint8_t *state, size_t size, uint32_t magic,
      unsigned word)
{
   size_t i;
   for (i = 0; i + 4 * (word + 1) <= size; i++)
      if (     state[i]     == (magic & 0xFF)
            && state[i + 1] == ((magic >> 8) & 0xFF)
            && state[i + 2] == ((magic >> 16) & 0xFF)
            && state[i + 3] == (magic >> 24))
      {
         state[i + word * 4]     = 0x00;
         state[i + word * 4 + 1] = 0x10;
         state[i + word * 4 + 2] = 0x00;
         state[i + word * 4 + 3] = 0x00;
         return 1;
      }
   return 0;
}

static int ff7_redraw_mode(const char *core_path, const char *cue,
      const char *release)
{
   static const struct ff7_redraw_at games[] = {
      {"motorcycle", 6,  0, MG_MAGIC, 26, FF7_UP},
      {"chocobo",    7,  1, CH_MAGIC, 23, FF7_UP},
      {"snowboard",  8,  2, SB_MAGIC, 26, FF7_UP},
      {"submarine",  10, 4, SM_MAGIC, 24, FF7_UP},
      {"coaster",    11, 5, JT_MAGIC, 26, FF7_UP},
      {"world map",  3,  6, WM_MAGIC, 26, 5},
      {"field",      1,  7, FB_MAGIC, 5,  FF7_UP}
   };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *field, *at;
   size_t size;
   uint32_t m, q;
   unsigned g, i, n[2];

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   m = ff7_at->module;
   q = ff7_at->request;
   ff7_to_field(&c, ram);
   size  = c.serialize_size();
   field = (uint8_t *)malloc(size ? size : 1);
   at    = (uint8_t *)malloc(size ? size : 1);
   check(field && at && c.serialize(field, size), "a state in the field");
   for (g = 0; field && at && g < sizeof(games) / sizeof(games[0]); g++)
   {
      const struct ff7_redraw_at *s = &games[g];
      host_pad    = 0;
      opt_value   = NULL;
      opt_updated = true;
      if (!c.unserialize(field, size))
         break;
      for (i = 0; i < 60 && s->request == 7
            && (rd32(ram, ff7_at->map) & 0xFFFFu) != 0xD8u; i++)
      {
         wr32(ram, q, 0x00D80100u);
         wr32(ram, q + 4u, 0u);
         ff7_run(&c, 20);
      }
      for (i = 0; i < 200 && rd32(ram, m) != s->module; i++)
      {
         if (rd32(ram, m) == 1 && s->request < 6)
         {
            wr32(ram, q + 0xF0u, (uint32_t)s->request << 16);
            wr32(ram, q, (rd32(ram, q) & 0xFFFF0000u) | 0x0C00u);
         }
         else if (rd32(ram, m) == 1)
         {
            wr32(ram, q, 0x00010100u);
            wr32(ram, q + 4u, 0u);
         }
         ff7_run(&c, 60);
      }
      ff7_run(&c, 600);
      /* past what comes before the play */
      for (i = 0; i < (s->module == 7 ? 12u : 8u); i++)
      {
         ff7_tap(&c, FF7_A, 8);
         ff7_run(&c, 60);
         ff7_tap(&c, FF7_B, 8);
         ff7_run(&c, 60);
         if (s->module == 7)
         {
            ff7_tap(&c, FF7_START, 8);
            ff7_run(&c, 60);
         }
      }
      host_pad |= 1u << s->pad;
      opt_value   = "120";
      opt_updated = true;
      ff7_run(&c, 300);
      if (rd32(ram, m) != s->module || !c.serialize(at, size))
      {
         check(0, "the field's request starts each");
         continue;
      }
      for (i = 0; i < 2; i++)
      {
         if (i && !ff7_put_fraction(at, size, s->magic, s->word))
         {
            check(0, "the builder's state is in the savestate");
            break;
         }
         opt_value   = i ? "120" : NULL;
         opt_updated = true;
         if (!c.unserialize(at, size))
            break;
         ff7_run(&c, i ? 60 : 30);
         /* (the edge of a figure's shadow on the world map) */
         pic_back_same = 24;
         pic_back_on   = 1;
         pic_back_n    = 0;
         pic_back_new  = 0;
         ff7_run(&c, i ? 480 : 240);
         pic_back_on   = 0;
         pic_back_same = 0;
         n[i]          = pic_back_new;
      }
      if (i < 2)
         continue;
      if (getenv("PM_VERBOSE"))
         printf("  %s: %u pictures in 240 fields, %u at 120 with every one"
               " between the tick's own\n", s->name, n[0], n[1]);
      check(n[0] > 40, "it is played");
      check(n[1] >= n[0] / 2 && n[1] <= n[0] + n[0] / 12 + 2,
            "a picture between at the tick's place is the tick's picture");
   }
   host_pad = 0;
   free(field);
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Presents one picture (its rows looked at, pic_back_rows) is held at the
 * most over n of them */
static unsigned ff7_held(struct core *c, unsigned n)
{
   unsigned i, last = 0, held = 0, most = 0;
   pic_back_on  = 1;
   pic_back_n   = 0;
   pic_back_new = 0;
   for (i = 0; i < n; i++)
   {
      c->run();
      held = pic_back_new == last ? held + 1 : 0;
      last = pic_back_new;
      if (held > most)
         most = held;
   }
   pic_back_on = 0;
   return most + 1;
}

/* Fights whose stage or effects ask for more, each from a state in the
 * field: a lift whose walls pass, the last ones (rings that turn; a flash
 * of one frame and cuts), and one with smoke, whose pieces change places
 * in the order they are made */
static void ff7_fights(struct core *c, uint8_t *ram, const uint8_t *field,
      uint8_t *at, size_t size)
{
   static const unsigned fights[4] = {460, 924, 925, 622};
   const uint32_t m = ff7_at->module;
   unsigned g, i, held, made;
   for (g = 0; g < 4; g++)
   {
      host_pad    = 0;
      opt_value   = NULL;
      opt_updated = true;
      if (!c->unserialize(field, size))
         break;
      wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
      for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
      {
         if (rd32(ram, m) == 1)
            wr32(ram, ff7_at->request, ((uint32_t)fights[g] << 16) | 0x0200u);
         ff7_run(c, 60);
      }
      ff7_run(c, fights[g] == 622 ? 800 : 700);
      if (fights[g] == 622)
      {
         ff7_tap(c, FF7_A, 6);
         ff7_run(c, 30);
         ff7_tap(c, FF7_A, 6);
      }
      opt_value   = "120";
      opt_updated = true;
      ff7_run(c, 40);
      if (rd32(ram, m) != 2 || !c->serialize(at, size))
      {
         check(0, "the field's request starts each fight");
         continue;
      }
      pic_glare_on   = 1;
      pic_glare_n    = 0;
      pic_glare_most = pic_glare_seen = 0;
      ff7_run(c, 700);
      pic_glare_on   = 0;
      if (!ff7_put_fraction(at, size, BT_MAGIC, 5)
            || !c->unserialize(at, size))
      {
         check(0, "the builder's state is in the savestate");
         continue;
      }
      ff7_run(c, 16);
      pic_back_same = 24;
      pic_back_rows = PIC_GLARE_H;
      held          = ff7_held(c, 240);
      made          = pic_back_new;
      pic_back_same = 0;
      pic_back_rows = PIC_BACK_H;
      if (getenv("PM_VERBOSE"))
         printf("  fight %u: %u pictures in 30 frames, one held %u presents,"
               " %u pixels brighter\n", fights[g], made, held,
               pic_glare_most);
      check(made >= 25 && made <= 32,
            "a stage's parts and light between are the frame's");
      check(held <= 12, "the view after a cut is on show for its time");
      if (fights[g] == 622)
         check(pic_glare_most < 2700, "smoke is not stretched");
   }
}

static void ff7_first_turn(struct core *c, size_t size)
{
   uint8_t *st = (uint8_t *)malloc(size ? size : 1);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 100);
   if (st && c->serialize(st, size)
         && ff7_put_fraction(st, size, BT_MAGIC, 5)
         && c->unserialize(st, size))
   {
      ff7_run(c, 16);
      pic_back_same = 24;
      pic_back_rows = PIC_GLARE_H;   /* not the menu's gauges */
      pic_back_on   = 1;
      pic_back_n    = pic_back_new = 0;
      ff7_run(c, 960);
      pic_back_on   = 0;
      pic_back_same = 0;
      pic_back_rows = PIC_BACK_H;
      if (getenv("PM_VERBOSE"))
         printf("  %u pictures in 120 frames past the first turn, %u of them"
               " not a frame's\n", pic_back_new, pic_back_quick);
      check(pic_back_new >= 60 && !pic_back_quick,
            "the marker comes with the frame it is in");
   }
   else
      check(0, "the builder's state is in the savestate");
   free(st);
}

/* Fights in which a draw leaves something changed behind it, or a frame is
 * another in more than its place: rain, whose drops each draw of the stage
 * lets fall; the signs over the silenced, turned by each draw of one, and
 * the count over the sentenced, which goes on once he is drawn; one
 * who falls apart and is put together with his angles written the other
 * way; and one where a frame comes late. With every picture between the
 * frame's own there is none that is not a frame's */
static void ff7_fights_own(struct core *c, uint8_t *ram,
      const uint8_t *field, uint8_t *at, size_t size)
{
   static const unsigned fights[5] = {20, 300, 364, 988, 300};
   static const char *what[5] = {
      "the rain between is the frame's",
      "a sign over an actor keeps its page between",
      "one who falls apart has his pieces between",
      "a frame that is late does not show before its pictures between",
      "a count down over an actor is the frame's between"
   };
   const uint32_t m = ff7_at->module;
   unsigned g, i;
   for (g = 0; g < 5; g++)
   {
      host_pad    = 0;
      opt_value   = NULL;
      opt_updated = true;
      if (!c->unserialize(field, size))
         break;
      wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
      for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
      {
         if (rd32(ram, m) == 1)
            wr32(ram, ff7_at->request, ((uint32_t)fights[g] << 16) | 0x0200u);
         ff7_run(c, 60);
      }
      ff7_run(c, 300);
      if (g == 4)
      {
         /* sentenced, some way to go */
         ram[ff7_at->counts + 18u] = 200;
         wr32(ram, ff7_at->states, rd32(ram, ff7_at->states) | 0x200000u);
      }
      if (g == 1)
         for (i = 0; i < 6; i++)
            wr32(ram, ff7_at->status + i * 0x74u,
                  rd32(ram, ff7_at->status + i * 0x74u) | 0x80u);
      opt_value   = "120";
      opt_updated = true;
      ff7_run(c, 40);
      if (rd32(ram, m) != 2 || !c->serialize(at, size))
      {
         check(0, "the field's request starts each fight");
         continue;
      }
      pic_edge_on   = 1;
      pic_edge_n    = 0;
      pic_edge_most = pic_way_most = 0;
      ff7_run(c, 2200);
      pic_edge_on   = 0;
      if (!ff7_put_fraction(at, size, BT_MAGIC, 5)
            || !c->unserialize(at, size))
      {
         check(0, "the builder's state is in the savestate");
         continue;
      }
      ff7_run(c, 16);
      pic_back_same = 24;
      pic_back_rows = PIC_GLARE_H;
      pic_back_on   = 1;
      pic_back_n    = pic_back_new = 0;
      ff7_run(c, 1500);
      pic_back_on   = 0;
      pic_back_same = 0;
      pic_back_rows = PIC_BACK_H;
      if (getenv("PM_VERBOSE"))
         printf("  fight %u: %u pictures in 187 frames, %u of them not a"
               " frame's; %u the way\n", fights[g], pic_back_new,
               pic_back_quick, pic_way_most);
      check(pic_back_new >= 60 && !pic_back_quick, what[g]);
      if (fights[g] == 364)
         check(pic_way_most < 8000, "nor does he turn right round for it");
   }
}

/* A limit break: the flames round the one who has it, cones one in the
 * other, a new one every four frames as the oldest ends. In that frame
 * each has another place among them than it had in the frame before */
static void ff7_limit(struct core *c, uint8_t *ram, const uint8_t *field,
      size_t size)
{
   const uint32_t m = ff7_at->module;
   unsigned i;
   host_pad    = 0;
   opt_value   = NULL;
   opt_updated = true;
   if (!c->unserialize(field, size))
      return;
   wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
   wr32(ram, m + 0x204u, 0x270F270Fu);
   ram[m + 0x1E7u] = 0xFF;              /* the gauge */
   for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
   {
      if (rd32(ram, m) == 1)
         wr32(ram, ff7_at->request, 0x012C0200u);
      ff7_run(c, 60);
   }
   ff7_run(c, 900);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   check(rd32(ram, m) == 2, "the field's request starts the fight");
   for (i = 0; i < 3; i++)
   {
      ff7_tap(c, FF7_A, 6);
      ff7_run(c, 40);
   }
   pic_edge_on   = 1;
   pic_edge_n    = 0;
   pic_way_most  = 0;
   ff7_run(c, 180);
   pic_edge_most = 0;
   ff7_run(c, 30);
   if (getenv("PM_VERBOSE"))
      printf("  a limit break's flames: %u edges of their own, %u the way\n",
            pic_edge_most, pic_way_most);
   check(pic_way_most > 1000 && pic_edge_most < 400,
         "a thing made of many is put between as the ones it was");
   pic_edge_on   = 0;
}

/* A blow at all of them that one leaps back from, faster than a place may
 * move and be the same, the camera with him: he goes with it in the
 * pictures between, or he is before it and away again in every frame */
static void ff7_leap(struct core *c, uint8_t *ram, const uint8_t *field,
      size_t size)
{
   const uint32_t m = ff7_at->module;
   uint32_t n;
   unsigned i, most = 0, all = 0;
   host_pad    = 0;
   opt_value   = NULL;
   opt_updated = true;
   if (!c->unserialize(field, size))
      return;
   wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
   wr32(ram, m + 0x204u, 0x270F270Fu);
   for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
   {
      if (rd32(ram, m) == 1)
         wr32(ram, ff7_at->request, 0x014C0200u);
      ff7_run(c, 60);
   }
   ff7_run(c, 500);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   check(rd32(ram, m) == 2, "the field's request starts the fight");
   n = rd32(ram, ff7_at->queue + 0x84u) & 15u;
   wr32(ram, ff7_at->queue + n * 8u, 0x1A000006u);
   wr32(ram, ff7_at->queue + n * 8u + 4u, 0x01F00000u);
   wr32(ram, ff7_at->queue + 0x84u, (n + 1u) & 15u);
   pic_edge_on   = 1;
   pic_edge_n    = 0;
   ff7_run(c, PIC_WAYS);
   pic_edge_on   = 0;
   /* what of the way in two frames, eight presents each, is gone in the
    * same present of both: an eighth where all of it goes evenly */
   for (i = PIC_WAYS - 16; i < PIC_WAYS; i++)
      all += pic_ways[i];
   for (i = PIC_WAYS - 16; i < PIC_WAYS - 8; i++)
      if (pic_ways[i] + pic_ways[i + 8] > most)
         most = pic_ways[i] + pic_ways[i + 8];
   if (getenv("PM_VERBOSE"))
      printf("  a leap back: %u of %u the way in one present\n", most, all);
   check(all > 500 && most * 100 < all * 27,
         "one who leaps back goes with the camera between");
}

/* A fight whose views swing round the enemies, for some frames faster than
 * a view may turn and be the same: it is turned in the pictures between all
 * the way, and nearly every present has one of its own */
static unsigned ff7_swing(struct core *c, uint8_t *ram, const uint8_t *field,
      size_t size, unsigned fight)
{
   const uint32_t m = ff7_at->module;
   unsigned i;
   host_pad    = 0;
   opt_value   = NULL;
   opt_updated = true;
   if (!c->unserialize(field, size))
      return 0;
   wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
   wr32(ram, m + 0x204u, 0x270F270Fu);
   for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
   {
      if (rd32(ram, m) == 1)
         wr32(ram, ff7_at->request, ((uint32_t)fight << 16) | 0x0200u);
      ff7_run(c, 60);
   }
   ff7_run(c, 500);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   check(rd32(ram, m) == 2, "the field's request starts the fight");
   pic_back_same = 24;
   pic_back_rows = PIC_GLARE_H;
   pic_back_on   = 1;
   pic_back_n    = pic_back_new = 0;
   ff7_run(c, 2400);
   pic_back_on   = 0;
   pic_back_same = 0;
   pic_back_rows = PIC_BACK_H;
   if (getenv("PM_VERBOSE"))
      printf("  fight %u's views swing round: %u pictures in 2400 presents\n",
            fight, pic_back_new);
   return pic_back_new;
}

/* Final Fantasy VII's scenes, ff7scenes <core> <cue> [release] as ff7real:
 * each asked for by the field's request and run at 120 twice from one state,
 * with every picture between the tick's own and as it is. As it is nearly
 * every present has a new picture where something of the scene moves all the
 * time, and no picture shows, anywhere, what is in neither of the ticks it
 * is between. And a fade from one colour to another, begun as a script does,
 * goes on between the ticks */
/* the light of the next present's picture, in all */
static uint32_t ff7_light(struct core *c)
{
   uint32_t all = 0;
   unsigned x, y;
   pic_run_on = 1;
   pic_run_n  = 0;
   ff7_run(c, 1);
   pic_run_on = 0;
   for (y = 0; y < PIC_RUN_H; y++)
      for (x = 0; x < PIC_RUN_W; x++)
         all += pic_run[0][0][y][x] / 256;
   return all;
}

/* The light of the pictures while a way out is taken, asked for or walked
 * into just before: from nine tenths of what it was to one tenth, the
 * presents there are to each time it goes down. The game has it down every
 * second field, four presents at 120; and it does not come up again. 0: it
 * did, or the way was not taken */
static unsigned ff7_way_out(struct core *c, unsigned presents)
{
   uint32_t from = 0, was = 0;
   unsigned i, n = 0, steps = 0, up = 0;
   for (i = 0; i < presents; i++)
   {
      const uint32_t all = ff7_light(c);
      if (all > from)
         from = all;
      if (all * 10 < from * 9 && all * 10 > from)
      {
         n++;
         steps += all < was;
         up    += all > was + was / 50;
      }
      was = all;
      if (all * 20 < from)
         break;
   }
   if (getenv("PM_VERBOSE"))
      printf("  the way out: %u presents, %u steps down, %u up\n", n, steps,
            up);
   return up || steps < 4 ? 0 : (n * 10 + steps / 2) / steps;
}

/* Into a fight, asked for of a scene: the picture turned and drawn over
 * itself, a step every second field, first as the game has it, each field's
 * pictures kept, then at 120. There nearly every present has a picture of its
 * own, and a step in four of them is the game's to the pixel */
static void ff7_into_fight(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   static uint32_t kept[60];
   unsigned i, k, n = 0, same = 0;
   uint32_t was = 0;
   for (k = 0; k < 2; k++)
   {
      if (!c->unserialize(state, size))
         return;
      opt_value   = k ? "120" : NULL;
      opt_updated = true;
      ff7_run(c, k ? 60 : 30);
      wr32(ram, ff7_at->request, 0x012C0200u);
      ff7_run(c, k ? 24 : 12);
      for (i = 0; i < (k ? 100u : 60u); i++)
      {
         ff7_run(c, 1);
         if (k)
         {
            unsigned j;
            n += pic_hash != was;
            for (j = 0; j < 60 && kept[j] != pic_hash; j++)
               ;
            same += j < 60 && pic_hash != was;
         }
         else
            kept[i] = pic_hash;
         was = pic_hash;
      }
   }
   if (getenv("PM_VERBOSE"))
      printf("  into a fight: %u new pictures in 100, %u of them the game's\n",
            n, same);
   check(n >= 90 && same >= 20 && same <= 40,
         "the way into a fight goes on between its steps");
}

/* the most presents in a row with a picture of their own, of so many */
static unsigned ff7_on_its_way(struct core *c, unsigned presents)
{
   unsigned most = 0, n = 0;
   uint32_t was = pic_hash;
   while (presents--)
   {
      ff7_run(c, 1);
      n    = pic_hash != was ? n + 1 : 0;
      most = n > most ? n : most;
      was  = pic_hash;
   }
   return most;
}

/* A scene's view that its script moves three pixels in four ticks, 60 in 80:
 * at 120 it goes on a pixel in five or six presents, as the way has it, and
 * not with the ticks, in four or eight */
static void ff7_view_moves(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   const uint32_t q = ff7_at->request;
   unsigned i, since = 0, least = ~0u, most = 0, steps = 0, far = 0;
   opt_value   = NULL;
   opt_updated = true;
   if (!c->unserialize(state, size))
   {
      check(0, "a scene to move the view in");
      return;
   }
   for (i = 0; i < 60 && (rd32(ram, ff7_at->map) & 0xFFFFu) != 145u; i++)
   {
      if (rd32(ram, ff7_at->module) == 1)
      {
         wr32(ram, q, 0x00910100u);
         wr32(ram, q + 4u, 0x0B2D01C5u);
         wr32(ram, q + 0x20u, (rd32(ram, q + 0x20u) & 0xFFFFu) | 0x780000u);
      }
      ff7_run(c, 60);
   }
   ff7_run(c, 300);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   for (i = 0; i < 2; i++)
   {
      /* there at once, then on a line: the place, the ticks, what to do */
      wr32(ram, q + 8u, (rd32(ram, q + 8u) & 0xFFFFu)
            | (i ? 0u : (uint32_t)-60 << 16));
      wr32(ram, q + 0xCu, (rd32(ram, q + 0xCu) & 0xFFFF0000u) | 0x24u);
      wr32(ram, q + 0x20u, (rd32(ram, q + 0x20u) & 0xFFFF0000u) | 80u);
      wr32(ram, q + 0x1Cu, (rd32(ram, q + 0x1Cu) & 0xFFu)
            | (i ? 0x500u : 0x400u));
      if (i)
         pic_strip_on = 1;
      ff7_run(c, 40);
   }
   for (i = 0; i < 240; i++)
   {
      int by;
      ff7_run(c, 1);
      since++;
      by = pic_strip_slid();
      if (!by)
         continue;
      if (by < -1 || by > 1)
         far++;
      if (steps++)
      {
         if (since < least)
            least = since;
         if (since > most)
            most = since;
      }
      since = 0;
   }
   pic_strip_on = 0;
   if (getenv("PM_VERBOSE"))
      printf("  the view: %u steps, %u to %u presents each, %u longer\n",
            steps, least, most, far);
   check(steps >= 40 && !far && least >= 5 && most <= 6,
         "a view that a script moves goes on evenly between its ticks");
}

/* The end of the game, asked for of a scene: the roll of names and, where
 * the release has them, the stars after it, which fly a step in two fields
 * and at 120 have a picture at every present. The roll waits for a place in
 * the music of the scene before it, which is stepped over */
static void ff7_ending(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   unsigned i, n;
   opt_value   = "120";
   opt_updated = true;
   if (!c->unserialize(state, size))
   {
      check(0, "a scene to end the game from");
      return;
   }
   ff7_run(c, 60);
   wr32(ram, ff7_at->request, 0x0500u);
   for (i = 0; i < 100 && (rd32(ram, ff7_at->script) & 0x1FFFFFu)
         != ff7_at->roll + 0x28u; i++)
      ff7_run(c, 30);
   wr32(ram, ff7_at->script, 0x80000000u | (ff7_at->roll + 0x2Cu));
   ff7_run(c, 2400);
   check((rd32(ram, ff7_at->script) & 0x1FFFFFu) - ff7_at->roll - 0x80u
         < 0x1000u, "the names at the end of the game roll");
   if (!ff7_at->stars)
      return;
   wr32(ram, ff7_at->script, 0x80000000u | ff7_at->stars);
   ff7_run(c, 600);
   n = ff7_on_its_way(c, 400);
   if (getenv("PM_VERBOSE"))
      printf("  the stars: %u new pictures in a row\n", n);
   check(n >= 200, "the stars have a picture at every present");
}

/* The menus, a picture a field: at 120 their windows come in with one at
 * every present. The main menu, asked for of a scene, and then what a fight
 * has brought, the fight won once each foe has a point left */
static void ff7_menus(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   unsigned i, k, most, won = 0;
   unsigned still;
   uint32_t mode;
   if (!c->unserialize(state, size))
      return;
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 120);
   ff7_tap(c, 9u, 8);
   /* (the scene goes dark first) */
   for (i = 0, mode = 1; i < 300 && mode; i++)
   {
      ff7_run(c, 1);
      mode = rd32(ram, ff7_at->callback) & 0xFFFFu;
   }
   ff7_run(c, 8);
   most = ff7_on_its_way(c, 120);
   if (c->unserialize(state, size))
   {
      ff7_run(c, 60);
      wr32(ram, ff7_at->request, 0x012C0200u);
      ff7_run(c, 900);
      for (i = 0; i < 400 && mode != 4u; i++)
      {
         for (k = 4; k < 10; k++)
            if (rd32(ram, ff7_at->states + k * 0x68u + 0x2Cu))
               wr32(ram, ff7_at->states + k * 0x68u + 0x2Cu, 1u);
         ff7_tap(c, FF7_A, 8);
         ff7_run(c, 12);
         mode = rd32(ram, ff7_at->callback) & 0xFFFFu;
      }
      won = ff7_on_its_way(c, 120);
   }
   for (k = 0; k < 4; k++)
   {
      /* the names, the party, the shop, the save screen, as a field asks
       * for them; the names and the shop fade in by little more than a
       * colour of 32 a field, which has few between */
      static const uint32_t asked[4] = {6, 7, 8, 14};
      static const unsigned least[4] = {2, 12, 2, 12};
      unsigned way;
      if (!c->unserialize(state, size))
         break;
      ff7_run(c, 60);
      wr32(ram, ff7_at->request, asked[k] << 8);
      /* (the scene goes dark, and stays so as the module loads) */
      for (i = 0, still = 0; i < 600 && still < 12; i++)
      {
         const uint32_t was = pic_hash;
         ff7_run(c, 1);
         still = i > 60 && pic_hash == was ? still + 1 : 0;
      }
      way = ff7_on_its_way(c, 400);
      if (getenv("PM_VERBOSE"))
         printf("  menu %u: %u new pictures in a row\n", asked[k], way);
      check(way >= least[k], "every menu has pictures between its own");
   }
   if (getenv("PM_VERBOSE"))
      printf("  menus: %u and %u new pictures in a row\n", most, won);
   check(most >= 14, "the main menu's windows come in at every present");
   check(won >= 14, "what a fight has brought comes in at every present");
}

struct ff7_scene_at
{
   uint32_t map, x, y, triangle;
   unsigned moving;     /* new pictures in PIC_RUN presents, at least */
   int turned;          /* and one is turned there */
   const char *what;
};

static void ff7_scene_fade(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   const uint32_t at = ff7_at->request + 0x4Cu;
   unsigned i, x, y, n = 0;
   uint32_t was = 0;
   if (!c->unserialize(state, size))
      return;
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   /* its kind and level, its ticks; from black, to white; taken away */
   wr32(ram, at + 4u, (rd32(ram, at + 4u) & 0xFFFF0000u) | 10u);
   wr32(ram, at + 12u, 0u);
   wr32(ram, at + 16u, 0x00F00000u);
   wr32(ram, at + 20u, 0x00F000F0u);
   wr32(ram, at, 0x0000000Cu);
   pic_run_on = 1;
   pic_run_n  = 0;
   ff7_run(c, 48);
   pic_run_on = 0;
   for (i = 0; i < pic_run_n; i++)
   {
      uint32_t all = 0;
      for (y = 0; y < PIC_RUN_H; y++)
         for (x = 0; x < PIC_RUN_W; x++)
            all += pic_run[0][i][y][x] / 256;
      if (i && all + PIC_RUN_W * PIC_RUN_H < was)
         n++;
      was = all;
   }
   if (getenv("PM_VERBOSE"))
      printf("  a fade to a colour, 10 ticks: %u steps\n", n);
   check(n >= 18, "a fade to a colour goes on between the ticks");
}

/* A message window put there, a quarter of its size, which is a half, three
 * quarters and all of it later, as one opens: at 120 four pictures to each
 * time it grows, every one with it larger than the one before had it. The
 * words are set in each of the four presents of a tick in turn: how many of
 * them it goes that way from (not from all: the game changes them before it
 * draws the tick, not after) */
static unsigned ff7_window_steps(struct core *c, uint8_t *ram,
      const void *state, size_t size)
{
   const uint32_t at = ff7_at->windows;
   unsigned i, k, x, y, phase, n = 0;
   for (phase = 0; phase < 4; phase++)
   {
      uint32_t was = 0;
      unsigned larger = 0, smaller = 0;
      if (!c->unserialize(state, size))
         return 0;
      opt_value   = "120";
      opt_updated = true;
      ff7_run(c, 60 + phase);
      /* its text (none, in the next one's words), its place, its size */
      wr32(ram, at + 0x30u, 0xFFFFFFFFu);
      wr32(ram, at, 0x80000030u + at);
      wr32(ram, at + 4u, (32u << 16) | 32u);
      wr32(ram, at + 8u, (160u << 16) | 256u);
      wr32(ram, at + 12u, (40u << 16) | 64u);
      wr32(ram, at + 16u, 0u);
      wr32(ram, at + 0x2Cu, 2u);
      ram[ff7_at->windows_n] = 1;
      ff7_run(c, 15);
      pic_run_on = 1;
      pic_run_n  = 0;
      ff7_run(c, 1);
      for (k = 2; k < 5; k++)
      {
         wr32(ram, at + 12u, ((40u * k) << 16) | (64u * k));
         ff7_run(c, 16);
      }
      pic_run_on = 0;
      for (i = 1; i < pic_run_n; i++)
      {
         uint32_t off = 0;
         for (y = 0; y < PIC_RUN_H; y++)
            for (x = 0; x < PIC_RUN_W; x++)
            {
               uint32_t a = pic_run[0][0][y][x], b = pic_run[0][i][y][x];
               off += (a > b ? a - b : b - a) / 256;
            }
         larger  += off > was + 150;
         smaller += off + 150 < was;
         was = off;
      }
      if (getenv("PM_VERBOSE"))
         printf("  a window grows three times: %u larger, %u smaller\n",
               larger, smaller);
      n += (larger == 11 || larger == 12) && !smaller;
   }
   return n;
}

/* The one who stands there turned most of a right angle in one tick, as a
 * script turns one or a leg goes in a run, four times: how much of what the
 * pictures change by they do in the most of each time's presents */
static void ff7_scene_turn(struct core *c, uint8_t *ram, const void *state,
      size_t size)
{
   const uint32_t facing = ff7_at->actor + 0x2Cu;
   unsigned i, k, most = 0, all = 0;
   if (!c->unserialize(state, size))
      return;
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   pic_edge_on = 1;
   ff7_run(c, 1);
   pic_edge_n  = 0;
   for (k = 0; k < 4; k++)
   {
      unsigned top = 0;
      ram[facing]       = (uint8_t)(ram[facing] + 57u);
      ram[facing - 2u]  = ram[facing];
      ff7_run(c, 16);
      for (i = k * 16; i < k * 16 + 16; i++)
      {
         all += pic_ways[i];
         if (pic_ways[i] > top)
            top = pic_ways[i];
      }
      most += top;
   }
   pic_edge_on = 0;
   if (getenv("PM_VERBOSE"))
      printf("  turned in a tick: %u of %u in one present\n", most, all);
   check(all > 40 && most * 5 < all * 2, "one who is turned turns between");
}

static int ff7_scenes_mode(const char *core_path, const char *cue,
      const char *release)
{
   static const struct ff7_scene_at scenes[] = {
      {710, 453, 2861, 120, 390, 0,
         "a background faster than a cut is smooth"},
      {705, 0xFF2D, 1416, 42, 390, 0,
         "a background that goes round has no gap where it begins again"},
      {117, 1237, 345, 78, 0, 1,
         "nothing between is in neither tick"}
   };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *field, *at;
   size_t size;
   uint32_t m, q;
   unsigned g, i, k, n, out, most;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   m = ff7_at->module;
   q = ff7_at->request;
   /* the credits over the title fly in a step in two fields */
   ff7_run(&c, 2700);
   opt_value   = "120";
   opt_updated = true;
   n           = ff7_on_its_way(&c, 1000);
   if (getenv("PM_VERBOSE"))
      printf("  the credits: %u new pictures in a row\n", n);
   check(n >= 20, "the opening's credits have a picture at every present");
   opt_value   = NULL;
   opt_updated = true;
   ff7_to_field(&c, ram);
   size  = c.serialize_size();
   field = (uint8_t *)malloc(size ? size : 1);
   at    = (uint8_t *)malloc(size ? size : 1);
   check(field && at && c.serialize(field, size), "a state in the field");
   for (g = 0; field && at && g < sizeof(scenes) / sizeof(scenes[0]); g++)
   {
      const struct ff7_scene_at *s = &scenes[g];
      host_pad    = 0;
      opt_value   = NULL;
      opt_updated = true;
      if (!c.unserialize(field, size))
         break;
      for (i = 0; i < 60 && (rd32(ram, ff7_at->map) & 0xFFFFu) != s->map; i++)
      {
         if (rd32(ram, m) == 1)
         {
            wr32(ram, q, (s->map << 16) | 0x0100u);
            wr32(ram, q + 4u, (s->y << 16) | s->x);
            wr32(ram, q + 0x20u, (rd32(ram, q + 0x20u) & 0xFFFFu)
                  | (s->triangle << 16));
         }
         ff7_run(&c, 60);
      }
      ff7_run(&c, 300);
      opt_value   = "120";
      opt_updated = true;
      ff7_run(&c, 240);
      if ((rd32(ram, ff7_at->map) & 0xFFFFu) != s->map
            || !c.serialize(at, size))
      {
         check(0, "the field's request starts each scene");
         continue;
      }
      if (!g)
         ff7_scene_fade(&c, ram, at, size);
      if (s->turned)
      {
         ff7_scene_turn(&c, ram, at, size);
         ff7_into_fight(&c, ram, at, size);
         ff7_menus(&c, ram, at, size);
         ff7_ending(&c, ram, at, size);
         ff7_view_moves(&c, ram, field, size);
         check(ff7_window_steps(&c, ram, at, size) >= 3,
               "a message window grows between the ticks");
      }
      n = out = most = 0;
      for (k = 2; k--; )
      {
         size_t b;
         if (!c.unserialize(at, size))
            break;
         if (k)
         {
            if (!ff7_put_fraction(at, size, FB_MAGIC, 5)
                  || !c.unserialize(at, size))
               break;
         }
         else
         {
            /* and as it was */
            for (b = 0; b + 24 <= size; b++)
               if (rd32le(at + b) == FB_MAGIC)
               {
                  memset(at + b + 20, 0, 4);
                  break;
               }
            if (!c.unserialize(at, size))
               break;
         }
         ff7_run(&c, 16);
         pic_run_on = k ? 1 : 2;
         pic_run_n  = 0;
         for (i = 0; i < PIC_RUN; i++)
         {
            uint32_t was = pic_hash;
            ff7_run(&c, 1);
            n += !k && i && pic_hash != was;
         }
         pic_run_on = 0;
      }
      check(k == ~0u, "the builder's state is in the savestate");
      for (i = 8; i < PIC_RUN; i++)
      {
         k    = pic_run_out(i, i - 4);
         out += k > 48;
         if (k > most)
            most = k;
      }
      if (getenv("PM_VERBOSE"))
         printf("  scene %u: %u new pictures in %u presents; %u with what is"
               " in neither tick, by %u at most\n", (unsigned)s->map, n,
               PIC_RUN, out, most);
      check(n >= s->moving && !out, s->what);
      if (!g && c.unserialize(at, size))
      {
         /* out of it again, into the next one of the list */
         ff7_run(&c, 60);
         wr32(ram, q, (scenes[1].map << 16) | 0x0100u);
         wr32(ram, q + 4u, (scenes[1].y << 16) | scenes[1].x);
         k = ff7_way_out(&c, 400);
         check(k && k <= 25, "the way out of a scene goes dark every field");
      }
   }
   host_pad = 0;
   free(field);
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* The world map's land, ff7land <core> <cue> [release] as ff7real: the map
 * entered by the field's request, the one walked put by a coast, seen from
 * behind. With Graphics Enhancements the land and the sea are drawn far out:
 * what is near is as without it and what was sky is not; so in every picture
 * with FPS Unlock, and not in one once it is off again. And a hanging
 * bridge swings as the game has it */
#define FF7_LAND_X 200000u
#define FF7_LAND_Z 150000u

/* The one walked, put elsewhere: where he is and where he was */
static void ff7_land_put(uint8_t *ram, uint32_t x, uint32_t y, uint32_t z)
{
   const uint32_t e = rd32(ram, ff7_at->w_list + 8u) & 0x1FFFFFu;
   unsigned i;
   for (i = 0; i < 2; i++)
   {
      wr32(ram, e + 12u + i * 16u, x);
      wr32(ram, e + 16u + i * 16u, y);
      wr32(ram, e + 20u + i * 16u, z);
   }
}

/* What the last picture kept of run is from the first run's first one: a
 * pixel's colour of 765, of the rows of blocks y .. end the most */
static unsigned ff7_land_off(unsigned i, unsigned y, unsigned end)
{
   unsigned x, most = 0;
   for (; y < end; y++)
      for (x = 0; x < 12; x++)
      {
         uint32_t a = pic_run[0][0][y][x], b = pic_run[1][i][y][x];
         uint32_t d = (a > b ? a - b : b - a) / 256;
         if (d > most)
            most = d;
      }
   return most;
}

/* The pictures of n presents from the state on, with the two settings */
static void ff7_land_run(struct core *c, const void *state, size_t size,
      const char *fps, const char *gfx, const char *dynarec, int to,
      unsigned n)
{
   if (!c->unserialize(state, size))
      return;
   opt_value        = fps;
   pic_opt_key[0]   = OPT_FF7_GFX;
   pic_opt_value[0] = gfx;
   extra_value      = dynarec;
   opt_updated      = true;
   ff7_run(c, 60);
   pic_run_on = to;
   pic_run_n  = 0;
   ff7_run(c, n);
   pic_run_on = 0;
}

static int ff7_land_mode(const char *core_path, const char *cue,
      const char *release)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *world, *on, *bridge;
   size_t size;
   uint32_t m;
   unsigned i, k, near_off, far_off, none;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   m = ff7_at->module;
   ff7_to_field(&c, ram);
   for (i = 0; i < 200 && ram[m] != 3; i++)
   {
      wr32(ram, ff7_at->request, 0x00010100u);
      wr32(ram, ff7_at->request + 4, 0u);
      ff7_run(&c, 20);
   }
   check(ram[m] == 3, "the field's request leads to the world map");
   ff7_run(&c, 600);
   for (i = 0; i < 6; i++)
   {
      ff7_tap(&c, FF7_A, 4);
      ff7_run(&c, 30);
   }
   size   = c.serialize_size();
   bridge = (uint8_t *)malloc(size ? size : 1);
   ff7_land_put(ram, 4u * 8192u + 3731u, 1500u, 14u * 8192u + 3742u);
   ff7_run(&c, 300);
   check(bridge && c.serialize(bridge, size), "a state on a bridge");
   ff7_land_put(ram, FF7_LAND_X, 400u, FF7_LAND_Z);
   ff7_run(&c, 200);
   /* seen from behind, and round to the coast */
   ff7_tap(&c, 12u, 6);
   ff7_run(&c, 200);
   ff7_tap(&c, 10u, 90);
   ff7_run(&c, 200);
   world = (uint8_t *)malloc(size ? size : 1);
   on    = (uint8_t *)malloc(size ? size : 1);
   check(world && on && c.serialize(world, size), "a state on the world map");
   for (k = 0; world && on && k < 2; k++)
   {
      const char *dynarec = k ? "disabled" : "execute";
      ff7_land_run(&c, world, size, NULL, NULL, dynarec, 1, 1);
      ff7_land_run(&c, world, size, NULL, "enabled", dynarec, 2, 1);
      near_off = ff7_land_off(0, 5, 13);
      far_off  = ff7_land_off(0, 0, 4);
      if (getenv("PM_VERBOSE"))
         printf("  %s: near %u off, far %u\n", dynarec, near_off, far_off);
      check(near_off <= 24, "the land that is near is as the game draws it");
      check(far_off > 90, "land is drawn where the game has none");
   }
   if (world && on)
   {
      check(c.serialize(on, size), "a state with the land far out");
      /* every picture between has it */
      ff7_land_run(&c, world, size, "120", "enabled", "execute", 2, 32);
      for (none = 0, i = 0; i < 32; i++)
         none += ff7_land_off(i, 0, 4) <= 90;
      if (getenv("PM_VERBOSE"))
         printf("  at 120: %u of 32 pictures without it\n", none);
      check(!none, "with FPS Unlock every picture has it");
      /* and off again, from a state with it on */
      ff7_land_run(&c, on, size, NULL, NULL, "execute", 2, 1);
      near_off = ff7_land_off(0, 0, 13);
      if (getenv("PM_VERBOSE"))
         printf("  off again: %u off\n", near_off);
      check(near_off <= 24, "off again, the game draws its own land");
   }
   if (world)
   {
      pic_opt_value[0] = NULL;
      check(ff7_window_steps(&c, ram, world, size) >= 3,
            "a message window grows between the ticks there");
   }
   /* swung far: the pictures of both, and the first and the last of them
    * to say that it does */
   for (k = 0; bridge && k < 2; k++)
      if (c.unserialize(bridge, size))
      {
         const uint32_t at = ff7_at->w_bridge + 4u;
         wr32(ram, at, (rd32(ram, at) & 0xFFFFu) | (800u << 16));
         opt_value        = NULL;
         pic_opt_value[0] = k ? "enabled" : NULL;
         opt_updated      = true;
         ff7_run(&c, 60);
         pic_run_on = (int)k + 1;
         pic_run_n  = 0;
         ff7_run(&c, 24);
         pic_run_on = 0;
      }
   near_off = far_off = 0;
   for (i = 0; bridge && i < 24; i++)
   {
      unsigned y, x;
      for (y = 2; y < 13; y++)
         for (x = 0; x < 12; x++)
         {
            uint32_t a = pic_run[0][i][y][x], b = pic_run[1][i][y][x];
            uint32_t s = pic_run[0][0][y][x];
            uint32_t o = (a > b ? a - b : b - a) / 256;
            uint32_t w = (a > s ? a - s : s - a) / 256;
            near_off   = o > near_off ? (unsigned)o : near_off;
            far_off    = w > far_off ? (unsigned)w : far_off;
         }
   }
   if (getenv("PM_VERBOSE"))
      printf("  a bridge: %u off, swinging by %u\n", near_off, far_off);
   check(far_off > 60 && near_off <= 24, "a bridge swings as the game's does");
   pic_opt_key[0] = NULL;
   free(bridge);
   free(world);
   free(on);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* The world map's ways, ff7world <core> <cue> [release] as ff7real: entered
 * by the field's request where the ship is, by a cave under a mountain with
 * snow on it, and on the snowfield, and gone about in at 120. With every
 * picture between as the tick itself there is one picture to a tick: the
 * wake, the prints, the view's height and what else there is are in all of
 * them. As they are played, the world's edge is passed like any other place,
 * and what blows over the snowfield goes on by as much in every picture */
struct ff7_way
{
   uint32_t map;
   unsigned held;       /* the buttons held, FF7_UP and the turn of the view */
   const char *what;
};

/* Off the field, on the world map by the way asked for */
static int ff7_world_enter(struct core *c, uint8_t *ram, const void *field,
      size_t size, uint32_t map)
{
   unsigned i;
   host_pad    = 0;
   opt_value   = NULL;
   opt_updated = true;
   if (!c->unserialize(field, size))
      return 0;
   for (i = 0; i < 200 && ram[ff7_at->module] != 3; i++)
   {
      wr32(ram, ff7_at->request, (map << 16) | 0x0100u);
      wr32(ram, ff7_at->request + 4, 0u);
      ff7_run(c, 20);
   }
   ff7_run(c, 900);
   for (i = 0; i < 6; i++)
   {
      ff7_tap(c, FF7_A, 4);
      ff7_run(c, 40);
   }
   opt_value   = "120";
   opt_updated = true;
   ff7_run(c, 60);
   return ram[ff7_at->module] == 3;
}

static int ff7_world_mode(const char *core_path, const char *cue,
      const char *release)
{
   static const struct ff7_way ways[] = {
      {36, 1u << FF7_UP, "a ship and its wake are the tick's in all pictures"},
      {26, 1u << 11, "so is the view that turns by a mountain"},
      {26, 1u << FF7_UP, "and the prints in the snow"}
   };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *field, *at;
   size_t size;
   uint32_t was;
   unsigned g, i, x, y, n;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   size  = c.serialize_size();
   field = (uint8_t *)malloc(size ? size : 1);
   at    = (uint8_t *)malloc(size ? size : 1);
   check(field && at && c.serialize(field, size), "a state in the field");
   for (g = 0; field && at && g < sizeof(ways) / sizeof(ways[0]); g++)
   {
      if (!ff7_world_enter(&c, ram, field, size, ways[g].map)
            || !c.serialize(at, size)
            || !ff7_put_fraction(at, size, WM_MAGIC, 26)
            || !c.unserialize(at, size))
      {
         check(0, "the field's request leads to the world map");
         continue;
      }
      ff7_run(&c, 8);
      host_pad = ways[g].held;
      for (n = i = 0; i < 100; i++)
      {
         was = pic_hash;
         ff7_run(&c, 1);
         n += pic_hash != was;
      }
      host_pad = 0;
      if (getenv("PM_VERBOSE"))
         printf("  way %u: %u pictures in 25 ticks\n",
               (unsigned)ways[g].map, n);
      check(n >= 20 && n <= 26, ways[g].what);
   }
   /* into a place, a few steps up from where its way out leads to */
   if (field && ff7_world_enter(&c, ram, field, size, 2))
   {
      host_pad = 1u << FF7_UP;
      i        = ff7_way_out(&c, 1200);
      host_pad = 0;
      check(i && i <= 25, "and so does the way off the world map");
   }
   /* the main menu from there, whose vertical blanks and presents are not
    * where a field's are: as its windows come in over the dark no picture
    * has less light than the one before */
   if (field && ff7_world_enter(&c, ram, field, size, 2))
   {
      uint32_t light = 1, last = 0, most = 0;
      unsigned back = 0;
      ff7_tap(&c, 9u, 8);
      for (i = 0; i < 600 && light; i++)
         light = ff7_light(&c);
      for (i = 0; i < 200; i++)
      {
         light = ff7_light(&c);
         back += light + light / 100 < last;
         last  = light;
         most  = light > most ? light : most;
      }
      if (getenv("PM_VERBOSE"))
         printf("  the menu from the world: light %u, %u back\n", most, back);
      check(most && back < 2, "a menu's windows come in without going back");
   }
   /* the one there put on, a step a tick, over the edge: the presents with
    * no picture of their own */
   if (field && ff7_world_enter(&c, ram, field, size, 26))
   {
      const uint32_t z = 0x38000u;
      ff7_land_put(ram, FF7_LAND_X, 400u, z - 2000u);
      ff7_run(&c, 200);
      for (n = i = 0; i < 80; i++)
      {
         if (!(i & 3))
            ff7_land_put(ram, FF7_LAND_X, 400u, (z - 2000u + i * 50u) % z);
         was = pic_hash;
         ff7_run(&c, 1);
         n += i >= 16 && pic_hash == was;
      }
      if (getenv("PM_VERBOSE"))
         printf("  over the edge: %u of 64 presents with nothing new\n", n);
      check(n < 2, "the edge of the world is passed evenly");
   }
   /* and the snowfield: how much each picture is from the one before */
   if (field && ff7_world_enter(&c, ram, field, size, 60))
   {
      uint32_t least = ~0u, most = 0;
      host_pad   = 1u << FF7_UP;
      ff7_run(&c, 8);
      pic_run_on = 1;
      pic_run_n  = 0;
      ff7_run(&c, 21);
      pic_run_on = 0;
      host_pad   = 0;
      for (i = 1; i < 21; i++)
      {
         uint32_t off = 0;
         for (y = 0; y < PIC_RUN_H; y++)
            for (x = 0; x < PIC_RUN_W; x++)
            {
               uint32_t a = pic_run[0][i - 1][y][x], b = pic_run[0][i][y][x];
               off += (a > b ? a - b : b - a) / 256;
            }
         least = off < least ? off : least;
         most  = off > most ? off : most;
      }
      if (getenv("PM_VERBOSE"))
         printf("  over the snowfield: from %u to %u a picture\n",
               (unsigned)least, (unsigned)most);
      check(most > 100 && most < least * 3,
            "what blows over the snowfield goes on evenly");
   }
   free(field);
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Final Fantasy VII's first fight, ff7cast <core> <cue> [release] as
 * ff7redraw: asked for by the field's request (formation 300, one in the
 * party), and a spell of ice cast that beats one of the two enemies. Its
 * faces are made in another order every frame, and the one beaten is
 * tinted once he is drawn. With every picture between the frame's own
 * (ff7_put_fraction) there are no more pictures than frames; and as they
 * are played none has a brightness that neither frame beside it has. Then
 * on for more than 256 frames, where the game's count of them begins
 * again: there are pictures between all along */
static int ff7_cast_mode(const char *core_path, const char *cue,
      const char *release)
{
   static const unsigned keys[4] = {5, FF7_A, FF7_A, FF7_A};
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *at, *field;
   size_t size;
   uint32_t m;
   unsigned i, most = 0;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   m = ff7_at->module;
   ff7_to_field(&c, ram);
   size  = c.serialize_size();
   field = (uint8_t *)malloc(size ? size : 1);
   check(field && c.serialize(field, size), "a state in the field");
   wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
   for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
   {
      if (rd32(ram, m) == 1)
         wr32(ram, ff7_at->request, 0x012C0200u);
      ff7_run(&c, 60);
   }
   check(rd32(ram, m) == 2, "the field's request starts the fight");
   /* from its start past the first turn, every picture between made the
    * frame's own: the menu puts the marker over the one whose turn it is a
    * field at a time, and a picture between is not to have it before the
    * frame does */
   at = (uint8_t *)malloc(size ? size : 1);
   ff7_run(&c, 260);
   if (at && c.serialize(at, size))
   {
      ff7_first_turn(&c, size);
      host_pad = 0;
      check(c.unserialize(at, size), "back to the fight's start");
   }
   free(at);
   opt_value   = NULL;
   opt_updated = true;
   ff7_run(&c, 640);
   /* down to the magic, the first of it, at the first enemy */
   for (i = 0; i < 4; i++)
   {
      ff7_tap(&c, keys[i], 6);
      ff7_run(&c, 40);
   }
   opt_value   = "120";
   opt_updated = true;
   ff7_run(&c, 60);
   at = (uint8_t *)malloc(size ? size : 1);
   check(at && c.serialize(at, size), "a state in the fight");
   if (at)
   {
      pic_glare_on   = 1;
      pic_glare_n    = 0;
      pic_glare_most = pic_glare_seen = 0;
      ff7_run(&c, 640);
      pic_glare_on   = 0;
      if (getenv("PM_VERBOSE"))
         printf("  %u pictures, the most brighter than the frames beside"
               " it: %u pixels\n", pic_glare_seen, pic_glare_most);
      check(pic_glare_seen > 60 && pic_glare_most < 2700,
            "a picture between has no light neither frame has");
      /* the fight goes on, the enemies' turns with it */
      pic_back_rows = PIC_GLARE_H;
      most          = ff7_held(&c, 2300);
      pic_back_rows = PIC_BACK_H;
      if (getenv("PM_VERBOSE"))
         printf("  the longest one picture is held in 287 frames: %u"
               " presents\n", most);
      check(rd32(ram, m) == 2 && most < 5,
            "there are pictures between where the count of frames begins"
            " again");
   }
   if (at && ff7_put_fraction(at, size, BT_MAGIC, 5)
         && c.unserialize(at, size))
   {
      ff7_run(&c, 16);
      pic_back_same = 24;
      pic_back_rows = PIC_GLARE_H;
      pic_back_on   = 1;
      pic_back_n    = 0;
      pic_back_new  = 0;
      ff7_run(&c, 640);
      pic_back_on   = 0;
      pic_back_same = 0;
      pic_back_rows = PIC_BACK_H;
      if (getenv("PM_VERBOSE"))
         printf("  %u pictures in 80 frames with every one between the"
               " frame's own\n", pic_back_new);
      check(pic_back_new >= 60 && pic_back_new <= 84,
            "a picture between at the frame's place is the frame's");
   }
   else
      check(0, "the builder's state is in the savestate");
   if (field && at)
   {
      ff7_fights(&c, ram, field, at, size);
      ff7_fights_own(&c, ram, field, at, size);
      ff7_limit(&c, ram, field, size);
      ff7_leap(&c, ram, field, size);
      {
         /* (chance has it that the NTSC-U disc's fight has more of them, and
          * more cuts between them) */
         static const unsigned least[4] = { 2362, 2380, 2367, 2382 };
         unsigned n = ff7_swing(&c, ram, field, size, 224);
         check(n >= (ff7_at == &ff7_releases[0] ? 2300u : 2353u),
               "a view that turns on fast is turned between");
         n = ff7_swing(&c, ram, field, size, 464);
         check(n >= least[ff7_at - ff7_releases],
               "and one that turns by 50 degrees a frame");
      }
   }
   free(field);
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Of the faces of the battle's models that a frame does not draw (kept at
 * 0x80810100 and 0x8086C040, four words each), how many have their place
 * in its depth and how many none. A face only the frame before draws is
 * put there; with none it was before all else, dark over what is lit */
static void ff7_faces_hidden(const uint8_t *state, size_t size,
      unsigned *with, unsigned *without)
{
   static const uint32_t side[2] = {0x10100u, 0x6C040u};
   const size_t mark = 0x8B000u + 44u;   /* the state, its mark */
   size_t i;
   unsigned g, k;
   *with = *without = 0;
   for (i = mark; i + 24 <= size; i++)
      if (rd32le(state + i) == BT_MAGIC)
         break;
   if (i + 24 > size)
      return;
   for (g = 0; g < 2; g++)
      for (k = 0; k < 4080; k++)
      {
         const uint8_t *f = state + i - mark + side[g] + k * 16;
         const uint32_t a = rd32le(f);
         if ((a & 0x7FFFFu) || !(rd32le(f + 4) | rd32le(f + 8) | rd32le(f + 12)))
            continue;
         if (a >> 19)
            ++*with;
         else
            ++*without;
      }
}

/* n presents of the fight saved at, a spell cast: so many rows down in the
 * command menu, then rows down and columns across in its list */
static void ff7_cast_one(struct core *c, const uint8_t *at, size_t size,
      unsigned menu, unsigned down, unsigned across, unsigned n)
{
   unsigned char key[32];
   unsigned i, keys = 0;
   if (!c->unserialize(at, size))
      return;
   ff7_run(c, 40);
   while (menu--)
      key[keys++] = 5;
   key[keys++] = FF7_A;
   while (down--)
      key[keys++] = 5;
   while (across--)
      key[keys++] = 7;
   key[keys++] = FF7_A;
   key[keys++] = FF7_A;
   for (i = 0; i < keys; i++)
   {
      ff7_tap(c, key[i], 12);
      ff7_run(c, 16);
   }
   pic_glare_on   = pic_edge_on = 1;
   pic_glare_n    = pic_edge_n  = 0;
   pic_glare_most = pic_glare_seen = pic_glare_over = 0;
   pic_edge_most  = pic_edge_over  = pic_way_most   = 0;
   ff7_run(c, n);
   pic_glare_on   = pic_edge_on = 0;
   if (getenv("PM_VERBOSE"))
      printf("  %u presents: %u pictures with light of their own (%u), %u"
            " with edges of their own (%u), %u the way\n", n, pic_glare_over,
            pic_glare_most, pic_edge_over, pic_edge_most, pic_way_most);
}

/* n presents of the fight saved at, all in it to be done by the one in the
 * party (a command, what of it): with every picture between the frame's own
 * there is none that is not a frame's */
static void ff7_done_own(struct core *c, uint8_t *ram, const uint8_t *at,
      size_t size, unsigned command, unsigned which, unsigned presents,
      const char *what)
{
   uint8_t *st = (uint8_t *)malloc(size);
   uint32_t n;
   if (!st)
      return;
   memcpy(st, at, size);
   if (!ff7_put_fraction(st, size, BT_MAGIC, 5)
         || !c->unserialize(st, size))
   {
      check(0, "the builder's state is in the savestate");
      free(st);
      return;
   }
   n = rd32(ram, ff7_at->queue + 0x84u) & 15u;
   wr32(ram, ff7_at->queue + n * 8u, 6u | (uint32_t)command << 24);
   wr32(ram, ff7_at->queue + n * 8u + 4u, 0x01F00000u | which);
   wr32(ram, ff7_at->queue + 0x84u, (n + 1u) & 15u);
   ff7_run(c, 16);
   pic_back_same = 24;
   pic_back_rows = PIC_GLARE_H;
   pic_back_on   = 1;
   pic_back_n    = pic_back_new = 0;
   ff7_run(c, presents);
   pic_back_on   = 0;
   pic_back_same = 0;
   pic_back_rows = PIC_BACK_H;
   if (getenv("PM_VERBOSE"))
      printf("  command %u, %u: %u pictures in %u frames, %u of them not"
            " a frame's\n", command, which, pic_back_new, presents / 8,
            pic_back_quick);
   check(pic_back_new >= presents / 10 && !pic_back_quick, what);
   free(st);
}

/* Final Fantasy VII's big magic and summons, ff7spells <core> <cue>
 * [release] as ff7cast: a fight with every spell in hand and the pictures
 * between at 120. What they are made of is put between piece by piece, or
 * they come apart in every picture between: a column's faces, whichever
 * of them show; rows of strips and sparks of which some begin or end; a
 * picture made off screen in a frame whose list the console has yet to
 * draw; a figure whose angles are written the other way from one frame to
 * the next */
static int ff7_spells_mode(const char *core_path, const char *cue,
      const char *release)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint8_t *ram, *at;
   size_t size;
   uint32_t m;
   unsigned i;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   m = ff7_at->module;
   ff7_to_field(&c, ram);
   /* one in the party, his hits and magic points, and the two materia
    * that hold every spell and every summon */
   wr32(ram, m + 0x67Cu, 0xFFFFFF00u);
   wr32(ram, m + 0x204u, 0x270F270Fu);
   wr32(ram, m + 0x208u, 0x03E703E7u);
   wr32(ram, m + 0x210u, 0x03E7270Fu);
   wr32(ram, m + 0x218u, 0xFFFFFF49u);
   wr32(ram, m + 0x21Cu, 0xFFFFFF5Au);
   for (i = 0; i < 200 && rd32(ram, m) != 2; i++)
   {
      if (rd32(ram, m) == 1)
         wr32(ram, ff7_at->request, 0x012C0200u);
      ff7_run(&c, 60);
   }
   check(rd32(ram, m) == 2, "the field's request starts the fight");
   ff7_run(&c, 900);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(&c, 60);
   size = c.serialize_size();
   at   = (uint8_t *)malloc(size ? size : 1);
   check(at && c.serialize(at, size), "a state in the fight");
   if (at)
   {
      /* a column of light round the one who casts it */
      ff7_cast_one(&c, at, size, 1, 14, 1, 1300);
      check(pic_glare_seen > 300 && pic_glare_over <= 20,
            "what is drawn of many pieces is whole between");
      /* solid things that turn, faces coming and going */
      ff7_cast_one(&c, at, size, 1, 11, 0, 680);
      check(pic_glare_seen > 100 && pic_glare_most < 7500,
            "a solid's faces between are the ones it shows");
      /* rows of strips, from another number of them */
      ff7_cast_one(&c, at, size, 1, 17, 2, 1300);
      check(pic_edge_n > 1200 && pic_way_most < 20000,
            "a sheet of other pieces is the frame's");
      /* the last summon: tunnels, of rings that begin and end */
      ff7_cast_one(&c, at, size, 2, 15, 0, 3170);
      check(pic_edge_over < 110,
            "the pieces that begin and end between leave the rest in place");
      check(pic_edge_most < 3700,
            "a sheet some of whose pieces are new is not put between");
      check(pic_glare_most < 10000,
            "a second one of the same thing is not taken for the first");
      check(pic_glare_over < 700,
            "a picture between begins as clear as the frame does");
      /* the sixth: a picture of the enemies made off screen, then cut */
      ff7_cast_one(&c, at, size, 2, 5, 0, 3200);
      check(pic_edge_most < 6000,
            "a picture between has what the list before it draws off"
            " screen");
      pic_edge_on  = 1;
      pic_edge_n   = 0;
      pic_way_most = 0;
      ff7_run(&c, 100);
      pic_edge_on  = 0;
      if (getenv("PM_VERBOSE"))
         printf("  %u the way as the figure stands again\n", pic_way_most);
      check(pic_way_most > 1000 && pic_way_most < 7200,
            "a figure between turns the short way");
      /* the fourteenth: the view swings along a tunnel of wind, made of
       * pieces, by 17 to 34 degrees a frame (the Japanese lists have
       * another in its place) */
      if (ff7_at < &ff7_releases[2])
      {
         ff7_cast_one(&c, at, size, 2, 13, 0, 3000);
         pic_back_same = 24;
         pic_back_rows = PIC_GLARE_H;
         pic_back_on   = 1;
         pic_back_n    = pic_back_new = 0;
         ff7_run(&c, 200);
         pic_back_on   = 0;
         pic_back_same = 0;
         pic_back_rows = PIC_BACK_H;
         if (getenv("PM_VERBOSE"))
            printf("  the tunnel: %u pictures in 200 presents\n",
                  pic_back_new);
         check(pic_back_new >= 183,
               "a view that swings along a tunnel is turned between");
      }
      /* a skill that hides the stage, and lets it be seen again once the
       * frame's is drawn, before the pictures between are */
      ff7_done_own(&c, ram, at, size, 13, 0x17, 2560,
            "a stage the frame hides is not in the pictures between");
      /* enemies struck down: what they hold goes as they do */
      ff7_done_own(&c, ram, at, size, 4, 0x1C, 1200,
            "what an actor holds is the frame's between");
      /* the third: its heat is each frame's picture, copied, over the
       * next's (it goes by a frame's time whether the copy is late: on
       * the PAL disc it is) */
      ff7_cast_one(&c, at, size, 2, 2, 0, 3200);
      check(pic_edge_n > 3000 && pic_edge_most < 8000,
            "a picture between has what the list before it copies");
      if (c.serialize(at, size))
      {
         unsigned with, without;
         ff7_faces_hidden(at, size, &with, &without);
         if (getenv("PM_VERBOSE"))
            printf("  %u faces not drawn have their place in the depth, %u"
                  " none\n", with, without);
         check(with > 50 && without * 10 < with,
               "a face a frame does not draw has its place in the depth");
      }
   }
   free(at);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* Final Fantasy VII's battle at 120 in a scene whose ordering tables and
 * packets are many (formation 0x14: a cave with rain, the command menu
 * up), ff7battle <core> <cue> as ff7choco: from power on to a field,
 * three in the party, the battle asked for by the field's request
 * (0x8009ABF4: byte 1 = 2, the halfword at +2 the formation) and run on;
 * then at 120 nearly every present is a picture of its own. The pictures'
 * packets go past the frame's in its pool only where there is room, and
 * a draw there puts its packets among an entry's others: without room
 * elsewhere and those tables cleared, a new picture came only with the
 * menu's (46 in 96) */
static int ff7_battle_one(const char *core_path, const char *cue,
      uint32_t formation)
{
   enum { N = 96 };
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   uint32_t last = 0;
   unsigned i, changes = 0;
   uint8_t *ram;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   /* three in the party (the savemap's party bytes): Cloud, Barret, Tifa */
   wr32(ram, 0x9CBDC, (rd32(ram, 0x9CBDC) & 0xFF000000u) | 0x020100u);
   for (i = 0; i < 200 && rd32(ram, 0x9C560) != 2; i++)
   {
      if (rd32(ram, 0x9C560) == 1)
         wr32(ram, 0x9ABF4, (formation << 16) | 0x0200u
               | (rd32(ram, 0x9ABF4) & 0xFFu));
      ff7_run(&c, 60);
   }
   check(rd32(ram, 0x9C560) == 2, "the field's request starts the battle");
   ff7_run(&c, 600);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(&c, 240);
   for (i = 0; i < N; i++)
   {
      c.run();
      if (i && pic_hash != last)
         changes++;
      last = pic_hash;
   }
   if (getenv("PM_VERBOSE"))
      printf("  formation 0x%lx at 120: %u new pictures in %u\n",
            (unsigned long)formation, changes, (unsigned)N);
   check(rd32(ram, 0x9C560) == 2 && changes > 2 * N / 3,
         "the battle runs at 120 with pictures between its 3D's frames");
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

static int ff7_battle_mode(const char *core_path, const char *cue)
{
   return ff7_battle_one(core_path, cue, 0x14u);
}

/* The field's Real type at 60, ff7real <core> <cue> [release] as ff7battle: from
 * the opening's field the field's request takes the game to a scene of
 * walkways (code 1, the scene and the place in the next word), and a
 * state is kept there. Walked down to the line that leads to the next
 * scene, with the type Real the actor's places are the game's own ticks'
 * in order with places between them, and the line is crossed at the
 * place the game's own tick crosses it at (the tick whose pass asks for
 * the scene is the game's own, whole). In the next scene, where a word
 * past the four windows' records is set and the second actor's animation
 * steps every tick, the places between are there too. Where the layers
 * scroll with the actor both of the game's frames have their own tick's
 * scroll, and a script's pan takes its own time. At twice the
 * console's rate the Real type's ticks are the console's fields, with a
 * picture between each two. On the world map, whose logic steps by the
 * fields of a tick, the Real type's ticks are a field. */
#define FF7_DOWN  5u
#define FF7_LEFT  6u
enum { FF7_REAL_RUNS = 40 };

struct ff7_walk
{
   uint32_t place[FF7_REAL_RUNS];   /* each run's, until the scene is asked */
   unsigned n;
   uint32_t asked_at;               /* the place when it was, 0 never */
   unsigned next_distinct;          /* places in the next scene's walk */
};

static unsigned ff7_distinct(const uint32_t *v, unsigned n, uint32_t *out)
{
   unsigned i, k = 0;
   for (i = 0; i < n; i++)
      if (!k || out[k - 1] != v[i])
         out[k++] = v[i];
   return k;
}

static void ff7_real_walk(struct core *c, uint8_t *ram, const void *state,
      size_t size, const char *fps, const char *type, struct ff7_walk *w)
{
   uint32_t next[24], d[24];
   unsigned i;

   memset(w, 0, sizeof(*w));
   if (!c->unserialize(state, size))
      return;
   opt_value        = fps;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type;
   opt_updated      = true;
   ff7_run(c, 90);
   host_pad |= 1u << FF7_DOWN;
   for (i = 0; i < FF7_REAL_RUNS; i++)
   {
      c->run();
      if (ram[ff7_at->callback])
      {
         w->asked_at = rd32(ram, ff7_at->actor + 4);
         break;
      }
      w->place[w->n++] = rd32(ram, ff7_at->actor + 4);
   }
   host_pad &= ~(1u << FF7_DOWN);
   /* the next scene */
   for (i = 0; i < 40 && (rd32(ram, ff7_at->map) & 0xFFFFu) != 0x7Cu; i++)
      ff7_run(c, 20);
   ff7_run(c, 200);
   host_pad |= 1u << FF7_LEFT;
   for (i = 0; i < 24; i++)
   {
      c->run();
      next[i] = rd32(ram, ff7_at->actor);
   }
   host_pad &= ~(1u << FF7_LEFT);
   w->next_distinct = ff7_distinct(next, 24, d);
   pic_opt_key[0] = NULL;
}

/* A scene whose layers scroll with the actor, walked across. The game
 * draws two frames in turn, each with the scroll in its own drawing
 * offset: the most the two were apart (pixels, either way), and how far
 * the scroll went. The two are a tick apart */
static unsigned ff7_real_scroll(struct core *c, uint8_t *ram,
      const void *state, size_t size, const char *type, unsigned *went)
{
   unsigned i, k, apart = 0;
   int first = 0, last = 0;

   *went = 0;
   if (!c->unserialize(state, size))
      return ~0u;
   opt_value        = "60";
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type;
   opt_updated      = true;
   ff7_run(c, 40);
   host_pad |= 1u << FF7_LEFT;
   for (i = 0; i < 60; i++)
   {
      int x[2], d;
      c->run();
      for (k = 0; k < 2; k++)
         x[k] = (int)(rd32(ram, ff7_at->env[k]) & 0x7FFu);
      d = x[0] > x[1] ? x[0] - x[1] : x[1] - x[0];
      if (d > (int)apart)
         apart = (unsigned)d;
      last = x[0];
      if (!i)
         first = last;
   }
   host_pad &= ~(1u << FF7_LEFT);
   pic_opt_key[0] = NULL;
   *went = (unsigned)(last > first ? last - first : first - last);
   return apart;
}

/* The effects on models (a blink, a glow), stepped as they are drawn: the
 * fields of 300 their state changed in */
static unsigned ff7_real_effects(struct core *c, uint8_t *ram,
      const void *state, size_t size, const char *type)
{
   static uint8_t was[0x400];
   unsigned i, n = 0;

   if (!c->unserialize(state, size))
      return 0;
   opt_value        = type ? "60" : NULL;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type ? type : "interpolated";
   opt_updated      = true;
   ff7_run(c, 40);
   memcpy(was, ram + ff7_at->effects, sizeof(was));
   for (i = 0; i < 300; i++)
   {
      c->run();
      if (memcmp(was, ram + ff7_at->effects, sizeof(was)))
         n++;
      memcpy(was, ram + ff7_at->effects, sizeof(was));
   }
   pic_opt_key[0] = NULL;
   return n;
}

/* A scene with no pad, its models moving where they stand: the pictures
 * of 48 fields */
#define FF7_POSES 48
static unsigned ff7_real_poses(struct core *c, const void *state,
      size_t size, const char *type, uint32_t *hash)
{
   unsigned i, n = 0;

   if (!c->unserialize(state, size))
      return 0;
   opt_value        = "60";
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type;
   opt_updated      = true;
   ff7_run(c, 60);
   for (i = 0; i < FF7_POSES; i++)
   {
      c->run();
      hash[i] = pic_hash;
      if (i && hash[i] != hash[i - 1])
         n++;
   }
   pic_opt_key[0] = NULL;
   return n;
}

/* A pan of the camera as a scene's script asks for one, over 20 of the
 * game's ticks: the fields it takes, 0 for one that never ends */
static unsigned ff7_real_pan(struct core *c, uint8_t *ram,
      const void *state, size_t size, const char *type)
{
   uint32_t at = ff7_at->request + 0x28u;   /* the actors' count */
   unsigned i;

   if (!c->unserialize(state, size))
      return 0;
   opt_value        = type ? "60" : NULL;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type ? type : "interpolated";
   opt_updated      = true;
   ff7_run(c, 41);
   wr32(ram, at - 0x1Cu, rd32(ram, at - 0x1Cu) & 0xFFFF0000u);
   wr32(ram, at - 0x20u, rd32(ram, at - 0x20u) & 0x0000FFFFu);
   wr32(ram, at - 8u, (rd32(ram, at - 8u) & 0xFFFF0000u) | 20u);
   ram[at - 0xBu] = 5;   /* from here to a place, evenly */
   ram[at - 9u]   = 0;   /* asked for */
   for (i = 1; i < 200; i++)
   {
      c->run();
      if (ram[at - 9u] == 2)
         break;
   }
   pic_opt_key[0] = NULL;
   return i < 200 ? i : 0;
}

/* The same at twice the console's rate, or at `fps`: walked up the scene's walkway
 * for 24 presents, the places and the pictures that are new */
static void ff7_real_fast(struct core *c, uint8_t *ram, const void *state,
      size_t size, const char *fps, const char *type, unsigned *places,
      unsigned *pictures)
{
   uint32_t at[24], d[24], last = 0;
   unsigned i;

   *places = *pictures = 0;
   if (!c->unserialize(state, size))
      return;
   opt_value        = fps;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type;
   opt_updated      = true;
   ff7_run(c, 240);
   host_pad |= 1u << FF7_UP;
   ff7_run(c, 16);
   for (i = 0; i < 24; i++)
   {
      c->run();
      at[i] = rd32(ram, ff7_at->actor + 4);
      if (i && pic_hash != last)
         (*pictures)++;
      last = pic_hash;
   }
   host_pad &= ~(1u << FF7_UP);
   *places = ff7_distinct(at, 24, d);
   pic_opt_key[0] = NULL;
}

/* The world map, entered by the field's request too: walked down for 24
 * presents, the places and the new pictures, and the fields of a tick the
 * game is left stepping by */
static void ff7_real_world(struct core *c, uint8_t *ram, const void *state,
      size_t size, const char *fps, const char *type, const char *then,
      unsigned *places, unsigned *pictures, uint32_t *fields,
      unsigned *walked)
{
   uint32_t at[24], d[24], last = 0, count = 0;
   unsigned i;

   *places = *pictures = *walked = 0;
   *fields = 0;
   if (!c->unserialize(state, size))
      return;
   opt_value        = fps;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = type;
   opt_updated      = true;
   ff7_run(c, 40);
   host_pad |= 1u << FF7_DOWN;
   ff7_run(c, 16);
   if (then)
   {
      /* the type changed while the game runs */
      pic_opt_value[0] = then;
      opt_updated      = true;
      ff7_run(c, 16);
   }
   count = rd32(ram, ff7_at->w_walked);
   for (i = 0; i < 24; i++)
   {
      c->run();
      at[i] = rd32(ram, ff7_at->w_place);
      if (i && pic_hash != last)
         (*pictures)++;
      last = pic_hash;
   }
   host_pad &= ~(1u << FF7_DOWN);
   *places = ff7_distinct(at, 24, d);
   *fields = rd32(ram, ff7_at->w_fields);
   *walked = (unsigned)(rd32(ram, ff7_at->w_walked) - count);
   pic_opt_key[0] = NULL;
}

static int ff7_real_mode(const char *core_path, const char *cue,
      const char *release)
{
   unsigned wp[6], wn[6], ww[6];
   uint32_t wf[6];
   void *world;
   unsigned fast_places[3], fast_pictures[3];
   unsigned went[2], apart[2], pan[2], steps[2];
   void *scrolls;
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   struct ff7_walk off, real;
   uint32_t po[FF7_REAL_RUNS], pr[FF7_REAL_RUNS];
   unsigned i, j, no, nr, found = 0;
   size_t size;
   uint8_t *ram;
   void *state;

   for (i = 0; i < sizeof(ff7_releases) / sizeof(ff7_releases[0]); i++)
      if (!strcmp(ff7_releases[i].name, release))
         break;
   if (i == sizeof(ff7_releases) / sizeof(ff7_releases[0]))
   {
      printf("FAIL: no release %s (us, pal, int, jp)\n", release);
      return 1;
   }
   ff7_at = &ff7_releases[i];
   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   for (i = 0; i < 60 && (rd32(ram, ff7_at->map) & 0xFFFFu) != 0x7Bu; i++)
   {
      wr32(ram, ff7_at->request, 0x007B0100u);
      wr32(ram, ff7_at->request + 4, 0x05060133u);
      ff7_run(&c, 20);
   }
   check((rd32(ram, ff7_at->map) & 0xFFFFu) == 0x7Bu,
         "the field's request leads to the scene");
   ff7_run(&c, 300);
   size  = c.serialize_size();
   state = malloc(size ? size : 1);
   if (!state || !c.serialize(state, size))
   {
      printf("FAIL: no state\n");
      unload(&c);
      return 1;
   }
   ff7_real_walk(&c, ram, state, size, NULL, "interpolated", &off);
   ff7_real_walk(&c, ram, state, size, "60", "real", &real);
   no = ff7_distinct(off.place, off.n, po);
   nr = ff7_distinct(real.place, real.n, pr);
   /* the game's own places once it moves, in order, among the Real
    * type's (whose ticks may begin a tick earlier) */
   for (i = 1, j = 0; i < no && j < nr; j++)
      if (pr[j] == po[i])
      {
         i++;
         found++;
      }
   if (getenv("PM_VERBOSE"))
      printf("  off: %u places, asked at %08X; real: %u places, %u of the"
            " game's own, asked at %08X; the next scene: %u and %u places"
            " in 24 runs\n", no, (unsigned)off.asked_at, nr, found,
            (unsigned)real.asked_at, off.next_distinct, real.next_distinct);
   check(no >= 4 && off.asked_at, "the walk crosses the line to the next scene");
   check(found + 1 == no,
         "the Real type's ticks are the game's own, in order");
   check(nr >= no + 3, "with places between them");
   check(real.asked_at == off.asked_at,
         "the line is crossed at the game's own tick's place");
   check(off.next_distinct >= 8
         && real.next_distinct >= off.next_distinct + 6,
         "the next scene has places between too");
   /* at twice the rate the logic ticks the console's fields and every
    * present has a picture of its own */
   ff7_real_fast(&c, ram, state, size, "120", "interpolated", &fast_places[0],
         &fast_pictures[0]);
   ff7_real_fast(&c, ram, state, size, "120", "real", &fast_places[1],
         &fast_pictures[1]);
   ff7_real_fast(&c, ram, state, size, "90", "real", &fast_places[2],
         &fast_pictures[2]);
   if (getenv("PM_VERBOSE"))
      printf("  at twice the rate, 24 presents: %u places and %u new"
            " pictures, with the Real type %u and %u\n", fast_places[0],
            fast_pictures[0], fast_places[1], fast_pictures[1]);
   if (getenv("PM_VERBOSE"))
      printf("  at 90: %u places and %u new pictures\n", fast_places[2],
            fast_pictures[2]);
   check(fast_places[2] >= 14 && fast_pictures[2] >= 22,
         "at three presents in two fields too");
   check(fast_places[0] >= 5 && fast_places[1] >= 2 * fast_places[0] - 2,
         "at twice the rate the Real type ticks the fields");
   check(fast_pictures[1] >= 20,
         "with a picture of its own at every present");
   steps[0] = ff7_real_effects(&c, ram, state, size, NULL);
   steps[1] = ff7_real_effects(&c, ram, state, size, "real");
   if (getenv("PM_VERBOSE"))
      printf("  the effects on models stepped %u and %u times in 300"
            " fields\n", steps[0], steps[1]);
   check(steps[0] >= 10, "the scene has an effect on a model");
   check(steps[1] <= steps[0] + 4 + steps[0] / 8,
         "effects on models step at the game's own rate");
   /* a scene that scrolls: both of the game's frames have the scroll of
    * their own tick */
   scrolls = NULL;
   if (c.unserialize(state, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 60 && (rd32(ram, ff7_at->map) & 0xFFFFu) != 0x41u; i++)
      {
         wr32(ram, ff7_at->request, 0x00410100u);
         wr32(ram, ff7_at->request + 4, 0u);
         ff7_run(&c, 20);
      }
      check((rd32(ram, ff7_at->map) & 0xFFFFu) == 0x41u,
            "the field's request leads to a scene that scrolls");
      ff7_run(&c, 300);
      scrolls = malloc(size ? size : 1);
      if (scrolls && !c.serialize(scrolls, size))
      {
         free(scrolls);
         scrolls = NULL;
      }
   }
   if (scrolls)
   {
      apart[0] = ff7_real_scroll(&c, ram, scrolls, size, "interpolated",
            &went[0]);
      apart[1] = ff7_real_scroll(&c, ram, scrolls, size, "real", &went[1]);
      pan[0]   = ff7_real_pan(&c, ram, scrolls, size, NULL);
      pan[1]   = ff7_real_pan(&c, ram, scrolls, size, "real");
      if (getenv("PM_VERBOSE"))
         printf("  scrolled %u and %u pixels, the two frames %u and %u"
               " apart; a pan in %u and %u fields\n", went[0], went[1],
               apart[0], apart[1], pan[0], pan[1]);
      check(went[0] >= 12 && went[1] + 3 >= went[0] && went[1] <= went[0] + 3,
            "the scene scrolls as far with the Real type");
      check(apart[1] <= apart[0],
            "both frames have the scroll of their own tick");
      check(pan[0] >= 38 && pan[1] + 2 >= pan[0] && pan[1] <= pan[0] + 2,
            "a script's pan takes the time the game gives it");
      free(scrolls);
   }
   else
      check(0, "a state in the scene that scrolls");
   /* models that move where they stand: the Real type's ticks have the
    * poses between the game's, Interpolated's own pictures */
   if (c.unserialize(state, size))
   {
      uint32_t hi[FF7_POSES], hr[FF7_POSES];
      unsigned ni = 0, nr = 0, same = 0;
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 60 && (rd32(ram, ff7_at->map) & 0xFFFFu) != 0x7Cu; i++)
      {
         wr32(ram, ff7_at->request, 0x007C0100u);
         wr32(ram, ff7_at->request + 4, 0u);
         ff7_run(&c, 20);
      }
      check((rd32(ram, ff7_at->map) & 0xFFFFu) == 0x7Cu,
            "the field's request leads to a scene of a standing model");
      ff7_run(&c, 300);
      scrolls = malloc(size ? size : 1);
      if (scrolls && c.serialize(scrolls, size))
      {
         ni = ff7_real_poses(&c, scrolls, size, "interpolated", hi);
         nr = ff7_real_poses(&c, scrolls, size, "real", hr);
         for (i = 4; i < FF7_POSES - 4; i++)
            for (j = i - 4; j <= i + 4; j++)
               if (hr[i] == hi[j])
               {
                  same++;
                  break;
               }
      }
      free(scrolls);
      if (getenv("PM_VERBOSE"))
         printf("  a standing model: %u and %u new pictures in %u, %u of"
               " %u the same\n", ni, nr, FF7_POSES - 1, same, FF7_POSES - 8);
      check(ni >= FF7_POSES / 2, "the standing model moves");
      check(nr + 2 >= ni && same + 2 >= FF7_POSES - 8,
            "a standing model has the poses between with the Real type");
   }
   /* the type changed to Interpolated while the game runs: the pictures
    * between two ticks are back */
   if (c.unserialize(state, size))
   {
      uint32_t last = 0;
      unsigned back = 0;
      opt_value        = "60";
      pic_opt_key[0]   = OPT_FPS_TYPE;
      pic_opt_value[0] = "real";
      opt_updated      = true;
      host_pad |= 1u << FF7_UP;
      ff7_run(&c, 30);
      pic_opt_value[0] = "interpolated";
      opt_updated      = true;
      ff7_run(&c, 8);
      for (i = 0; i < 24; i++)
      {
         c.run();
         if (i && pic_hash != last)
            back++;
         last = pic_hash;
      }
      host_pad &= ~(1u << FF7_UP);
      pic_opt_key[0] = NULL;
      if (getenv("PM_VERBOSE"))
         printf("  the type changed to Interpolated: %u new pictures in"
               " 24\n", back);
      check(back >= 16, "the type changed while the game runs");
   }
   /* the world map: its logic steps by the fields of a tick, which with
    * the Real type are one */
   world = NULL;
   if (c.unserialize(state, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 200 && ram[ff7_at->module] != 3; i++)
      {
         wr32(ram, ff7_at->request, 0x00010100u);
         wr32(ram, ff7_at->request + 4, 0u);
         ff7_run(&c, 20);
      }
      check(ram[ff7_at->module] == 3, "the field's request leads to the world map");
      ff7_run(&c, 600);
      for (i = 0; i < 6; i++)
      {
         ff7_tap(&c, FF7_A, 4);
         ff7_run(&c, 30);
      }
      ff7_run(&c, 60);
      /* entered this way the world has its encounters off (a byte of
       * the game's): on, so that the ticks walked are counted */
      ram[ff7_at->no_fights] = 0;
      world = malloc(size ? size : 1);
      if (world && !c.serialize(world, size))
      {
         free(world);
         world = NULL;
      }
   }
   if (world)
   {
      ff7_real_world(&c, ram, world, size, NULL, "interpolated", NULL,
            &wp[0], &wn[0], &wf[0], &ww[0]);
      ff7_real_world(&c, ram, world, size, "60", "real", NULL,
            &wp[1], &wn[1], &wf[1], &ww[1]);
      ff7_real_world(&c, ram, world, size, "120", "interpolated", NULL,
            &wp[2], &wn[2], &wf[2], &ww[2]);
      ff7_real_world(&c, ram, world, size, "120", "real", NULL,
            &wp[3], &wn[3], &wf[3], &ww[3]);
      ff7_real_world(&c, ram, world, size, "60", "real", "interpolated",
            &wp[4], &wn[4], &wf[4], &ww[4]);
      ff7_real_world(&c, ram, world, size, "90", "real", NULL,
            &wp[5], &wn[5], &wf[5], &ww[5]);
      if (getenv("PM_VERBOSE"))
         for (i = 0; i < 6; i++)
            printf("  the world map %u: %u places, %u new pictures in 24"
                  " presents, ticks of %u, %u counted as walked\n", i,
                  wp[i], wn[i], (unsigned)wf[i], ww[i]);
      check(wp[0] >= 10 && wp[0] <= 13 && wf[0] == 2,
            "the world map is walked a tick of two fields");
      check(wp[1] >= 2 * wp[0] - 2 && wn[1] >= 20 && wf[1] == 1,
            "with the Real type the world map ticks the fields");
      check(wp[2] >= 5 && wp[3] >= 2 * wp[2] - 2 && wn[3] >= 20
            && wf[3] == 1,
            "and at twice the rate, a picture at every present");
      check(wp[5] >= 14 && wp[5] <= 17 && wn[5] >= 22 && wf[5] == 1,
            "and at three presents in two fields");
      /* the ticks walked, which the encounters' roll goes by, are
       * counted as many to the field as the game counts */
      check(ww[0] >= 11 && ww[0] <= 13 && ww[1] == ww[0]
            && ww[2] >= 5 && ww[2] <= 7 && ww[3] == ww[2],
            "the ticks walked are counted at the game's own rate");
      check(wp[4] <= 13 && wf[4] == 2,
            "the type changed back, the world map ticks two fields");
      /* an entity a script moves for a count of ticks (a byte of its
       * record): ticks of the game's own two fields while it does */
      if (c.unserialize(world, size))
      {
         uint32_t e, was, held, after;
         opt_value        = "60";
         pic_opt_key[0]   = OPT_FPS_TYPE;
         pic_opt_value[0] = "real";
         opt_updated      = true;
         ff7_run(&c, 40);
         was = rd32(ram, ff7_at->w_fields);
         e   = rd32(ram, rd32(ram, ff7_at->w_list) & 0x1FFFFFu) & 0x1FFFFFu;
         ram[e + 86] = 5;
         ff7_run(&c, 6);
         held = rd32(ram, ff7_at->w_fields);
         check(ram[e + 86] == 5, "the entity's count is left as set");
         ram[e + 86] = 0;
         ff7_run(&c, 6);
         after = rd32(ram, ff7_at->w_fields);
         pic_opt_key[0] = NULL;
         if (getenv("PM_VERBOSE"))
            printf("  a script's count of ticks: ticks of %u, %u with it,"
                  " %u after\n", (unsigned)was, (unsigned)held,
                  (unsigned)after);
         check(was == 1 && held == 2 && after == 1,
               "a script's count of ticks has the game's own ticks");
      }
      free(world);
   }
   else
      check(0, "a state on the world map");
   free(state);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* The field's pictures a tick sooner, ff7early <core> <cue> as ff7real: a
 * scene whose lamps the game steps by uploads (a new palette every few
 * ticks, the uploads waiting in the library's queue behind the drawing of
 * the picture before), walked and stood in. With FPS Unlock every picture
 * the game shows with it off is shown two fields sooner, at 60 and at
 * 120, each one, lamps and all: the tick's own picture is
 * made at the end of its logic and shown at its flip, where the game shows
 * the tick before's. The same on the world map, on the motorcycle and in
 * the submarine, entered by the field's request, in the chocobo race
 * (a bet placed and the race started), and on the roller
 * coaster, the snowboard and in Fort Condor (a unit set and the game
 * started), a field a tick, one field sooner. In the battle the 3D's
 * frames three fields sooner or four. */
enum { FF7_EARLY_FIELDS = 160 };

static void ff7_early_run(struct core *c, const void *state, size_t size,
      const char *fps, unsigned presents, unsigned pad, unsigned held,
      uint32_t *hash)
{
   unsigned i, k;

   memset(hash, 0, FF7_EARLY_FIELDS * 2 * sizeof(*hash));
   if (!c->unserialize(state, size))
      return;
   opt_value        = fps;
   pic_opt_key[0]   = OPT_FPS_TYPE;
   pic_opt_value[0] = "interpolated";
   opt_updated      = true;
   ff7_run(c, 2 * presents);
   host_pad |= 1u << pad;
   for (i = 0; i < FF7_EARLY_FIELDS; i++)
   {
      if (i == held)
         host_pad &= ~(1u << pad);
      for (k = 0; k < presents; k++)
      {
         c->run();
         hash[i * presents + k] = pic_hash;
      }
   }
   host_pad &= ~(1u << pad);
   pic_opt_key[0] = NULL;
}

/* The game's pictures that are not shown lead presents sooner: of the
 * ones from the tenth field on */
static unsigned ff7_early_late(const uint32_t *off, const uint32_t *on,
      unsigned presents, unsigned lead, unsigned *changes)
{
   unsigned i, late = 0;

   *changes = 0;
   for (i = 10; i < FF7_EARLY_FIELDS; i++)
      if (off[i] != off[i - 1])
      {
         (*changes)++;
         if (on[i * presents - lead] != off[i])
            late++;
      }
   return late;
}

/* At 120 two fields are four presents; three where the rate's first
 * present of a field is the run before (which it is depends on the run
 * the rate was set at), and where a tick's work was done too late for its
 * first picture, from which tick on all are a present later */
static unsigned ff7_early_late120(const uint32_t *off, const uint32_t *on,
      unsigned *changes)
{
   unsigned i, late = 0;

   *changes = 0;
   for (i = 10; i < FF7_EARLY_FIELDS; i++)
      if (off[i] != off[i - 1])
      {
         (*changes)++;
         if (on[i * 2 - 4] != off[i] && on[i * 2 - 3] != off[i])
            late++;
      }
   return late;
}

static int ff7_early_mode(const char *core_path, const char *cue)
{
   static uint32_t off[FF7_EARLY_FIELDS * 2], on[FF7_EARLY_FIELDS * 2];
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   unsigned i, changes, late;
   size_t size;
   uint8_t *ram;
   void *state, *first;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   for (i = 0; i < 60 && (rd32(ram, 0x9A05C) & 0xFFFFu) != 0x75u; i++)
   {
      wr32(ram, 0x9ABF4, 0x00750100u);
      wr32(ram, 0x9ABF8, 0u);
      ff7_run(&c, 20);
   }
   check((rd32(ram, 0x9A05C) & 0xFFFFu) == 0x75u,
         "the field's request leads to the scene");
   ff7_run(&c, 300);
   size  = c.serialize_size();
   state = malloc(size ? size : 1);
   if (!state || !c.serialize(state, size))
   {
      printf("FAIL: no state\n");
      unload(&c);
      return 1;
   }
   first = malloc(size ? size : 1);
   if (!first)
   {
      printf("FAIL: no memory\n");
      unload(&c);
      return 1;
   }
   memcpy(first, state, size);
   ff7_early_run(&c, state, size, NULL, 1, FF7_UP, 40, off);
   ff7_early_run(&c, state, size, "60", 1, FF7_UP, 40, on);
   late = ff7_early_late(off, on, 1, 2, &changes);
   if (getenv("PM_VERBOSE"))
      printf("  at 60: %u of the game's %u pictures not two fields"
            " sooner\n", late, changes);
   check(changes >= 40, "the scene's pictures change, walked and stood in");
   check(late == 0, "at 60 every picture of the game's is shown two fields"
         " sooner");
   ff7_early_run(&c, state, size, "120", 2, FF7_UP, 40, on);
   late = ff7_early_late120(off, on, &changes);
   if (getenv("PM_VERBOSE"))
      printf("  at 120: %u of the game's %u pictures not two fields"
            " sooner\n", late, changes);
   check(late == 0, "and at 120");
   /* the world map: its builder makes the tick's own picture at the wait,
    * the scene drawn again from the tick's state, for the tick's flip */
   if (c.unserialize(state, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 200 && ram[0x9C560] != 3; i++)
      {
         wr32(ram, 0x9ABF4, 0x00010100u);
         wr32(ram, 0x9ABF8, 0u);
         ff7_run(&c, 20);
      }
      check(ram[0x9C560] == 3, "the field's request leads to the world map");
      ff7_run(&c, 600);
      for (i = 0; i < 6; i++)
      {
         ff7_tap(&c, FF7_A, 4);
         ff7_run(&c, 30);
      }
      ff7_run(&c, 60);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 120, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 120, on);
         late = ff7_early_late(off, on, 1, 2, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the world map at 60: %u of the game's %u pictures not"
                  " two fields sooner\n", late, changes);
         check(changes >= 40, "the world map's pictures change");
         check(late == 0, "on the world map at 60 every picture of the"
               " game's is shown two fields sooner");
         ff7_early_run(&c, state, size, "120", 2, FF7_LEFT, 120, on);
         late = ff7_early_late120(off, on, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the world map at 120: %u of %u\n", late, changes);
         check(late == 0, "and at 120");
         /* walked into a place the world map goes out by a fade the game
          * draws a field at a time, each level into both of its buffers
          * with the display flipped every field. At 120 a present that
          * begins as the console's vertical blank does is the field's
          * picture that just ended, whole (the software renderer scans a
          * present line by line): the pictures darken in order, never one
          * darker than the one after it */
         if (c.unserialize(state, size))
         {
            unsigned long black[64], top = 0;
            unsigned n = 0, back = 0, j;
            opt_value        = "120";
            pic_opt_key[0]   = OPT_FPS_TYPE;
            pic_opt_value[0] = "interpolated";
            opt_updated      = true;
            ff7_run(&c, 4);
            host_pad |= 1u << FF7_LEFT;
            ff7_run(&c, 60);
            host_pad &= ~(1u << FF7_LEFT);
            host_pad |= 1u << FF7_UP;
            /* the last 64 presents up to the first that is all black */
            for (i = 0; i < 900; i++)
            {
               c.run();
               black[n++ & 63] = pic_black;
               if (pic_area && pic_black >= pic_area - pic_area / 50)
                  break;
            }
            host_pad &= ~(1u << FF7_UP);
            pic_opt_key[0] = NULL;
            for (j = n > 64 ? n - 64 : 0; j < n; j++)
            {
               if (black[j & 63] + pic_area / 100 < top)
                  back++;
               if (black[j & 63] > top)
                  top = black[j & 63];
            }
            if (n > 64)
               n = 64;
            if (getenv("PM_VERBOSE"))
               printf("  the world map's fade out at 120: %u presents, %u"
                     " brighter than one before\n", n, back);
            check(n == 64 && i < 900,
                  "the world map fades out when a place is walked into");
            check(back == 0, "its pictures darken in order");
         }
      }
      else
         check(0, "a state on the world map");
   }
   /* the motorcycle, a minigame the field's request enters too (0x0C00,
    * the game's index 0): the tick's own picture is the buffer its build
    * made, drawn at the tick's wait */
   if (c.unserialize(first, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 6; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9ACE4, 0u);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 6, "the field's request leads to the motorcycle");
      ff7_run(&c, 600);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 40, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 40, on);
         late = ff7_early_late(off, on, 1, 2, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the motorcycle at 60: %u of the game's %u pictures"
                  " not two fields sooner\n", late, changes);
         check(changes >= 40, "the motorcycle's pictures change");
         check(late == 0, "on the motorcycle at 60 every picture of the"
               " game's is shown two fields sooner");
         ff7_early_run(&c, state, size, "120", 2, FF7_LEFT, 40, on);
         late = ff7_early_late120(off, on, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the motorcycle at 120: %u of %u\n", late, changes);
         check(late == 0, "and at 120, two fields or a present less");
      }
      else
         check(0, "a state on the motorcycle");
   }
   /* the submarine (the game's index 4): the tick's own picture is its
    * buffer as built */
   if (c.unserialize(first, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 10; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9ACE4, 4u << 16);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 10, "the field's request leads to the submarine");
      ff7_run(&c, 600);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 40, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 40, on);
         late = ff7_early_late(off, on, 1, 2, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the submarine at 60: %u of the game's %u pictures"
                  " not two fields sooner\n", late, changes);
         check(changes >= 40, "the submarine's pictures change");
         check(late == 0, "on the submarine at 60 every picture of the"
               " game's is shown two fields sooner");
      }
      else
         check(0, "a state on the submarine");
   }
   /* the chocobo race (index 1), a bet placed and the race started: the
    * tick's own picture is its buffer as built with the head-up display
    * drawn into it */
   if (c.unserialize(first, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 7; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9ACE4, 1u << 16);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 7, "the field's request leads to the chocobo"
            " race");
      ff7_run(&c, 660);
      host_pad |= 1u << FF7_A;
      ff7_run(&c, 4);
      host_pad &= ~(1u << FF7_A);
      ff7_run(&c, 60);
      host_pad |= 1u << FF7_START;
      ff7_run(&c, 4);
      host_pad &= ~(1u << FF7_START);
      ff7_run(&c, 260);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 40, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 40, on);
         late = ff7_early_late(off, on, 1, 2, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the chocobo race at 60: %u of the game's %u pictures"
                  " not two fields sooner\n", late, changes);
         check(changes >= 60, "the race's pictures change");
         check(late == 0, "in the chocobo race at 60 every picture of the"
               " game's is shown two fields sooner");
         ff7_early_run(&c, state, size, "120", 2, FF7_LEFT, 40, on);
         late = ff7_early_late120(off, on, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the chocobo race at 120: %u of %u\n", late, changes);
         check(late == 0, "and at 120, two fields or a present less");
      }
      else
         check(0, "a state in the chocobo race");
   }
   /* the battle (the field's request, three in the party): a 3D frame
    * is four fields, and the game shows one five fields after its wait
    * ends. Its 3D rows (the menu's are drawn every field) are shown
    * three or four fields sooner at 60, never an older frame after a
    * newer; and the hand that points at a target, which the game draws
    * over the 3D every field, is in every picture */
   if (c.unserialize(first, size))
   {
      static uint32_t boff[FF7_EARLY_FIELDS], bon[FF7_EARLY_FIELDS];
      static unsigned woff[FF7_EARLY_FIELDS], won[FF7_EARLY_FIELDS];
      unsigned run, j, back = 0, base = 0, hand = ~0u, nohand = 0, last = 0;
      opt_value   = NULL;
      opt_updated = true;
      wr32(ram, 0x9CBDC, (rd32(ram, 0x9CBDC) & 0xFF000000u) | 0x020100u);
      for (i = 0; i < 200 && rd32(ram, 0x9C560) != 2; i++)
      {
         if (rd32(ram, 0x9C560) == 1)
            wr32(ram, 0x9ABF4, (0x14u << 16) | 0x0200u
                  | (rd32(ram, 0x9ABF4) & 0xFFu));
         ff7_run(&c, 60);
      }
      check(rd32(ram, 0x9C560) == 2, "the field's request starts the battle");
      ff7_run(&c, 700);
      if (c.serialize(state, size))
      {
         for (run = 0; run < 2; run++)
         {
            if (!c.unserialize(state, size))
               break;
            opt_value        = run ? "60" : NULL;
            pic_opt_key[0]   = OPT_FPS_TYPE;
            pic_opt_value[0] = "interpolated";
            opt_updated      = true;
            ff7_run(&c, 2);
            for (i = 0; i < FF7_EARLY_FIELDS; i++)
            {
               /* the command at the 60th field, the hand from then on */
               if (i == 60)
                  host_pad |= 1u << FF7_A;
               if (i == 64)
                  host_pad &= ~(1u << FF7_A);
               c.run();
               (run ? bon : boff)[i] = pic_mid_hash;
               (run ? won : woff)[i] = pic_mid_white;
            }
            host_pad &= ~(1u << FF7_A);
            pic_opt_key[0] = NULL;
         }
         late = changes = 0;
         for (i = 12; i < 60; i++)
            if (boff[i] != boff[i - 1])
            {
               changes++;
               if (bon[i - 3] != boff[i] && bon[i - 4] != boff[i])
                  late++;
            }
         /* the game's frames among the pictures shown, in the game's
          * order */
         for (i = 0; i < 60; i++)
         {
            for (j = 0; j < 60 && boff[j] != bon[i]; j++)
               ;
            if (j < 60)
            {
               if (j < last)
                  back++;
               last = j;
            }
         }
         for (i = 0; i < 56; i++)
            if (woff[i] > base)
               base = woff[i];
         for (i = 72; i < 100; i++)
            if (woff[i] < hand)
               hand = woff[i];
         for (i = 76; i < 100; i++)
            if (won[i] < (base + hand) / 2)
               nohand++;
         if (getenv("PM_VERBOSE"))
            printf("  the battle at 60: %u of the game's %u 3D frames not"
                  " three fields sooner, %u back; white %u without the"
                  " hand, %u with; %u of 24 pictures without it\n",
                  late, changes, back, base, hand, nohand);
         check(changes >= 8, "the battle's 3D frames change");
         check(late == 0, "in the battle at 60 every 3D frame of the"
               " game's is shown three fields sooner or four");
         check(back == 0, "and none after a newer one");
         check(hand > base + 20, "the hand that points at a target is"
               " seen in the game's pictures");
         check(nohand == 0, "and in every picture at 60");
      }
      else
         check(0, "a state in the battle");
   }
   /* the roller coaster (index 5), whose tick is a field: the game shows
    * a tick's picture at the flip after its own, so one field sooner */
   if (c.unserialize(first, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 11; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9ACE4, 5u << 16);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 11, "the field's request leads to the coaster");
      ff7_run(&c, 600);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 40, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 40, on);
         late = ff7_early_late(off, on, 1, 1, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the coaster at 60: %u of the game's %u pictures"
                  " not a field sooner\n", late, changes);
         check(changes >= 100, "the coaster's pictures change");
         check(late == 0, "on the coaster at 60 every picture of the"
               " game's is shown a field sooner");
      }
      else
         check(0, "a state on the coaster");
   }
   /* the snowboard (index 2), ridden down with up held, a field a tick
    * there: one field sooner, as the coaster */
   if (c.unserialize(first, size))
   {
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 8; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9ACE4, 2u << 16);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 8, "the field's request leads to the snowboard");
      ff7_run(&c, 600);
      host_pad |= 1u << FF7_UP;
      ff7_run(&c, 400);
      host_pad &= ~(1u << FF7_UP);
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_UP, FF7_EARLY_FIELDS,
               off);
         ff7_early_run(&c, state, size, "60", 1, FF7_UP, FF7_EARLY_FIELDS,
               on);
         late = ff7_early_late(off, on, 1, 1, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  the snowboard at 60: %u of the game's %u pictures"
                  " not a field sooner\n", late, changes);
         check(changes >= 100, "the snowboard's pictures change");
         check(late == 0, "on the snowboard at 60 every picture of the"
               " game's is shown a field sooner");
      }
      else
         check(0, "a state on the snowboard");
   }
   /* Fort Condor (index 3), a unit bought and set and the game started,
    * a field a tick: one field sooner; and its pictures between are made
    * at all (they were not: the builder's count of its areas' words was
    * not the areas') */
   if (c.unserialize(first, size))
   {
      static const struct { unsigned pad, held, after; } keys[] = {
         {FF7_DOWN, 50, 30}, {FF7_A, 4, 60}, {FF7_A, 4, 60},
         {FF7_B, 4, 60}, {FF7_UP, 4, 30}, {FF7_A, 4, 400}
      };
      unsigned made = 0, j, k;
      opt_value   = NULL;
      opt_updated = true;
      for (i = 0; i < 100 && ram[0x9C560] != 9; i++)
      {
         if (ram[0x9C560] == 1)
         {
            wr32(ram, 0x9D260, 50000);
            wr32(ram, 0x9ACE4, 3u << 16);
            wr32(ram, 0x9ABF4, (rd32(ram, 0x9ABF4) & 0xFFFF0000u) | 0x0C00u);
         }
         ff7_run(&c, 60);
      }
      check(ram[0x9C560] == 9, "the field's request leads to Fort Condor");
      ff7_run(&c, 600);
      for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
      {
         host_pad |= 1u << keys[i].pad;
         ff7_run(&c, keys[i].held);
         host_pad &= ~(1u << keys[i].pad);
         ff7_run(&c, keys[i].after);
      }
      if (c.serialize(state, size))
      {
         ff7_early_run(&c, state, size, NULL, 1, FF7_LEFT, 20, off);
         ff7_early_run(&c, state, size, "60", 1, FF7_LEFT, 20, on);
         late = ff7_early_late(off, on, 1, 1, &changes);
         if (getenv("PM_VERBOSE"))
            printf("  Fort Condor at 60: %u of the game's %u pictures"
                  " not a field sooner\n", late, changes);
         check(changes >= 100, "Fort Condor's pictures change");
         /* (the hand and the gauge are moved in the wait itself, after
          * the early picture is made: a picture in which one of them
          * moves is the game's but for that) */
         check(late <= 3, "in Fort Condor at 60 the game's pictures are"
               " shown a field sooner");
         ff7_early_run(&c, state, size, "120", 2, FF7_LEFT, 20, on);
         for (i = 20; i < FF7_EARLY_FIELDS * 2; i++)
         {
            for (j = 0; j < FF7_EARLY_FIELDS && off[j] != on[i]; j++)
               ;
            for (k = 20; j == FF7_EARLY_FIELDS && k < i && on[k] != on[i];
                  k++)
               ;
            if (j == FF7_EARLY_FIELDS && k == i)
               made++;
         }
         if (getenv("PM_VERBOSE"))
            printf("  Fort Condor at 120: %u pictures not the game's\n",
                  made);
         check(made >= 8, "at 120 Fort Condor shows pictures between the"
               " game's");
      }
      else
         check(0, "a state in Fort Condor");
   }
   free(first);
   free(state);
   unload(&c);
   /* the battle on the interpreter, where a frame is now and then built
    * too late for its first picture and all are put a present later:
    * after frames in a row that are not late they are a present sooner
    * again, so the last of 300 fields' frames are four fields sooner */
   extra_value = "disabled";
   opt_value   = NULL;
   if (load(&c, cue)
         && (ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM)))
   {
      enum { BF = 300 };
      static uint32_t boff[BF], bon[BF];
      unsigned run, three = 0, four = 0;
      ff7_to_field(&c, ram);
      wr32(ram, 0x9CBDC, (rd32(ram, 0x9CBDC) & 0xFF000000u) | 0x020100u);
      for (i = 0; i < 200 && rd32(ram, 0x9C560) != 2; i++)
      {
         if (rd32(ram, 0x9C560) == 1)
            wr32(ram, 0x9ABF4, (0x14u << 16) | 0x0200u
                  | (rd32(ram, 0x9ABF4) & 0xFFu));
         ff7_run(&c, 60);
      }
      check(rd32(ram, 0x9C560) == 2, "the field's request starts the battle"
            " on the interpreter");
      ff7_run(&c, 700);
      size  = c.serialize_size();
      state = malloc(size ? size : 1);
      if (state && c.serialize(state, size))
      {
         for (run = 0; run < 2; run++)
         {
            if (!c.unserialize(state, size))
               break;
            opt_value        = run ? "60" : NULL;
            pic_opt_key[0]   = OPT_FPS_TYPE;
            pic_opt_value[0] = "interpolated";
            opt_updated      = true;
            ff7_run(&c, 2);
            for (i = 0; i < BF; i++)
            {
               c.run();
               (run ? bon : boff)[i] = pic_mid_hash;
            }
            pic_opt_key[0] = NULL;
         }
         for (i = 200; i < BF; i++)
            if (boff[i] != boff[i - 1])
            {
               if (bon[i - 4] == boff[i])
                  four++;
               else
                  three++;
            }
         if (getenv("PM_VERBOSE"))
            printf("  the battle on the interpreter at 60, fields 200 to"
                  " 300: %u 3D frames four fields sooner, %u not\n",
                  four, three);
         check(four >= 15 && three == 0, "the battle's 3D frames are four"
               " fields sooner again after a frame that was built late");
      }
      else
         check(0, "a state in the battle on the interpreter");
      free(state);
      unload(&c);
   }
   else
      check(0, "the core loads with the interpreter");
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

/* A netplay state with core-presented pictures queued, netstate <core>
 * <cue> as ff7battle: a state saved in netplay's context, frames run on
 * and a second saved; then the first loaded, the same frames run again
 * and the second saved again. Netplay checks peers' states against each
 * other, so the second must come out the same bytes both times (the
 * pictures' numbers in the pool are this run's own, not saved in it).
 * After a load back a few frames, as netplay's rollback does, the
 * pictures are those the frames made the first time: the pool's, found
 * again by their slots */
static int netstate_back(struct core *c, unsigned k, size_t size,
      uint8_t *s1, uint8_t *s2, uint8_t *s3, unsigned *changes)
{
   uint32_t first[24];
   unsigned i, same = 0;

   *changes = 0;
   if (!c->serialize(s1, size))
      return -1;
   for (i = 0; i < k; i++)
   {
      c->run();
      first[i] = pic_hash;
      if (i && first[i] != first[i - 1])
         (*changes)++;
   }
   if (!c->serialize(s2, size) || !c->unserialize(s1, size))
      return -1;
   for (i = 0; i < k; i++)
   {
      c->run();
      if (pic_hash == first[i])
         same++;
   }
   if (!c->serialize(s3, size))
      return -1;
   return (int)same;
}

static int netstate_mode(const char *core_path, const char *cue)
{
   core_handle_t h = CORE_OPEN(core_path);
   struct core c;
   unsigned i, changes = 0;
   int r;
   size_t size;
   uint8_t *ram, *s1, *s2, *s3;

   if (!h || !core_syms(h, &c))
   {
      printf("FAIL: cannot open %s\n", core_path);
      return 1;
   }
   extra_key   = OPT_CPU_DYNAREC;
   extra_value = "execute";
   opt_key     = OPT_FF7_FPS;
   opt_value   = NULL;
   if (!load(&c, cue))
      return 1;
   ram = (uint8_t *)c.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   if (!ram)
   {
      printf("FAIL: no RAM\n");
      unload(&c);
      return 1;
   }
   ff7_to_field(&c, ram);
   wr32(ram, 0x9CBDC, (rd32(ram, 0x9CBDC) & 0xFF000000u) | 0x020100u);
   for (i = 0; i < 200 && rd32(ram, 0x9C560) != 2; i++)
   {
      if (rd32(ram, 0x9C560) == 1)
         wr32(ram, 0x9ABF4, (0x14u << 16) | 0x0200u
               | (rd32(ram, 0x9ABF4) & 0xFFu));
      ff7_run(&c, 60);
   }
   check(rd32(ram, 0x9C560) == 2, "the field's request starts the battle");
   ff7_run(&c, 600);
   opt_value   = "120";
   opt_updated = true;
   ff7_run(&c, 240);

   state_context = RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY;
   size = c.serialize_size();
   s1   = (uint8_t *)malloc(size ? size : 1);
   s2   = (uint8_t *)malloc(size ? size : 1);
   s3   = (uint8_t *)malloc(size ? size : 1);
   if (!s1 || !s2 || !s3)
   {
      printf("FAIL: no memory\n");
      unload(&c);
      return 1;
   }
   /* a long way back: the same bytes */
   r = netstate_back(&c, 24, size, s1, s2, s3, &changes);
   check(r >= 0, "the netplay states are saved and loaded");
   check(changes > 2 * 24 / 3,
         "pictures are presented between the 3D's frames");
   check(r >= 0 && !memcmp(s2, s3, size),
         "the same frames save the same netplay state");
   /* a short way back: the same pictures */
   r = netstate_back(&c, 3, size, s1, s2, s3, &changes);
   if (getenv("PM_VERBOSE"))
      printf("  after a load 3 frames back, %d of 3 pictures the same\n", r);
   check(r == 3, "the pictures after the load are the ones before it");
   check(!memcmp(s2, s3, size),
         "the same frames save the same netplay state again");
   state_context = -1;
   free(s1);
   free(s2);
   free(s3);
   unload(&c);
   extra_key = extra_value = NULL;
   opt_key   = NULL;
   opt_value = NULL;
   return failures != 0;
}

int main(int argc, char **argv)
{
   int r;

   if (argc == 3 && !strcmp(argv[1], "unit"))
   {
      /* Widescreen (Hint) at 16:9, as the core gives it: a widescreen
       * patch's first value, Auto, is then an aspect as the others are */
      patch_manager_set_widescreen_hint(49152u);
      r = unit(argv[2]);
   }
   else if (argc == 4 && !strcmp(argv[1], "core"))
      r = core_test(argv[2], argv[3]);
   else if (argc == 5 && (!strcmp(argv[1], "pmem")
            || !strcmp(argv[1], "pmem-pgxp")))
   {
      /* with PGXP on, the words of a list in patch memory go to the GPU
       * with the values PGXP keeps for patch memory, apart from RAM's */
      if (argv[1][4])
         pgxp_mode = "memory only";
      r = pmem_test(argv[2], argv[3], argv[4]);
   }
   else if (argc == 5 && !strcmp(argv[1], "stray"))
      r = stray_test(argv[2], argv[3], argv[4]);
   else if (argc == 5 && !strcmp(argv[1], "wait"))
      r = wait_test(argv[2], argv[3], argv[4]);
   else if (argc == 4 && !strcmp(argv[1], "clock"))
      r = clock_test(argv[2], argv[3]);
   else if (argc == 5 && !strcmp(argv[1], "free"))
      r = free_mode(argv[2], argv[3], argv[4]);
   else if (argc == 4 && !strcmp(argv[1], "stock"))
      r = stock_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "picture"))
      r = picture_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "hook"))
      r = hook_mode(argv[2], argv[3]);
   else if (argc == 2 && !strcmp(argv[1], "fpstype"))
      r = fps_type_mode();
   else if (argc == 4 && !strcmp(argv[1], "dsstore"))
      r = dsstore_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "unmapped"))
      r = unmapped_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "cheats"))
      r = cheat_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "ff7choco"))
      r = ff7_choco_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "ff7battle"))
      r = ff7_battle_mode(argv[2], argv[3]);
   else if (argc == 4 && !strcmp(argv[1], "netstate"))
      r = netstate_mode(argv[2], argv[3]);
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7real"))
      r = ff7_real_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if (argc == 4 && !strcmp(argv[1], "ff7back"))
      r = ff7_back_mode(argv[2], argv[3]);
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7redraw"))
      r = ff7_redraw_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7scenes"))
      r = ff7_scenes_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7land"))
      r = ff7_land_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7world"))
      r = ff7_world_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7cast"))
      r = ff7_cast_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if ((argc == 4 || argc == 5) && !strcmp(argv[1], "ff7spells"))
      r = ff7_spells_mode(argv[2], argv[3], argc == 5 ? argv[4] : "us");
   else if (argc == 4 && !strcmp(argv[1], "ff7early"))
      r = ff7_early_mode(argv[2], argv[3]);
   else if (argc >= 3 && !strcmp(argv[1], "picture-files"))
      return picture_files(argc - 2, argv + 2);
   else if (argc == 3 && !strcmp(argv[1], "picture-rows"))
      return picture_rows(argv[2]);
   else
   {
      printf("usage: %s unit <serial> | core <core> <serial>"
            " | pmem <core> <serial> <dynarec>"
            " | pmem-pgxp <core> <serial> <dynarec>"
            " | stray <core> <serial> <dynarec>"
            " | wait <core> <serial> <dynarec> | clock <core> <dynarec>"
            " | free <core> <serial> <dynarec> | stock <core> <dynarec>"
            " | picture <core> <dynarec> | hook <core> <dynarec>"
            " | dsstore <core> <dynarec> | unmapped <core> <dynarec>"
            " | cheats <core> <dynarec> | fpstype | ff7choco <core> <cue>"
            " | ff7battle <core> <cue>", argv[0]);
      printf(" | netstate <core> <cue> | ff7real <core> <cue>"
            " [us|pal|int|jp]"
            " | ff7early <core> <cue> | ff7back <core> <cue>"
            " | ff7redraw <core> <cue> [us|pal|int|jp]"
            " | ff7scenes <core> <cue> [us|pal|int|jp]"
            " | ff7land <core> <cue> [us|pal|int|jp]"
            " | ff7world <core> <cue> [us|pal|int|jp]"
            " | ff7cast <core> <cue> [us|pal|int|jp]"
            " | ff7spells <core> <cue> [us|pal|int|jp]"
            " | picture-files <blank:what:lead:picture>..."
            " | picture-rows <ppm>\n");
      return 2;
   }
   if (argc == 5)
      printf("%s %s %s: %s\n", argv[1], argv[3], argv[4],
            r ? "FAILED" : "ok");
   else if (!strcmp(argv[1], "clock") || !strcmp(argv[1], "stock")
         || !strcmp(argv[1], "picture") || !strcmp(argv[1], "hook")
         || !strcmp(argv[1], "cheats"))
      printf("%s %s: %s\n", argv[1], argv[3], r ? "FAILED" : "ok");
   else
      printf("%s %s: %s\n", argv[1], argv[argc - 1], r ? "FAILED" : "ok");
   return r;
}
