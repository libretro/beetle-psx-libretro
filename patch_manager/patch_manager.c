#include <string.h>

#include "patch_manager.h"
#include "../libretro_options.h"

#define COUNT(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/* jal to an address in the game's segment */
#define JAL(a) (0x0C000000u | (((a) & 0x0FFFFFFFu) >> 2))

/* ---- Ridge Racer (USA), SCUS-94300 ------------------------------------
 *
 * FPS Unlock. A race runs a tick every two fields. With the option on the
 * console's vertical blank is at 60, 90 or 120 a second and the race, and
 * the race the title screen gives way to, is drawn at each one: the cars
 * and the view in between where a tick found them and where it left them.
 * scus94300/rr_fps.c is the code and says how. The game's ticks, the pad
 * they read and all they count are the game's own, as often as they ever
 * were.
 *
 * The writes point the game at that code: every call of VSync() (a field
 * of the game is as many vertical blanks as the rate has for it, so menus,
 * loading and the library's timeouts keep their pace); the loop's wait for
 * the frame's end, which is what holds a race to every second field; its
 * reading of the pad, its ticks of the CD and the sound and its call of
 * the mode's handler; the handlers' calls that make the course's and the
 * scenery's primitives; and two rotations beside the course that go by the
 * tick's count.
 *
 * A tick's own work and a picture have to fit one vertical blank, where
 * the console had two fields for them, and the GPU draws as many pictures
 * a tick as the rate has: hence the clocks. */
#include "scus94300/rr_fps_code.h"

#define RR_VSYNC    JAL(RR_FPS_CODE + 0x00)
#define RR_WAIT     JAL(RR_FPS_CODE + 0x08)
#define RR_PAD      JAL(RR_FPS_CODE + 0x10)
#define RR_CD       JAL(RR_FPS_CODE + 0x18)
#define RR_SOUND    JAL(RR_FPS_CODE + 0x20)
#define RR_DISPATCH JAL(RR_FPS_CODE + 0x28)
#define RR_TRACK1   JAL(RR_FPS_CODE + 0x30)
#define RR_TRACK2   JAL(RR_FPS_CODE + 0x38)
#define RR_SCENERY1 JAL(RR_FPS_CODE + 0x40)
#define RR_SCENERY2 JAL(RR_FPS_CODE + 0x48)
#define RR_SPIN     JAL(RR_FPS_CODE + 0x50)
#define RR_SWING    JAL(RR_FPS_CODE + 0x58)
#define RR_WINDOW   JAL(RR_FPS_CODE + 0x60)
/* jal VSync */
#define RR_OLD      0x0C013A09u

static const patch_manager_write_t scus94300_fps_writes[] = {
   /* the loop: CD, sound, handler, wait (the VSync(0) after it goes), pad */
   {0x80011C08u, RR_CD,       0x0C00E81Fu},
   {0x80011C10u, RR_SOUND,    0x0C00E9FEu},
   {0x80011C3Cu, RR_DISPATCH, 0x0040F809u},
   {0x80011C54u, RR_WAIT,     RR_OLD},
   {0x80011C90u, 0x00000000u, RR_OLD},
   {0x80011C98u, RR_PAD,      0x0C00B82Fu},
   /* the race's handler: the course's and the scenery's primitives */
   {0x80014F48u, RR_TRACK1,   0x0C00D033u},
   {0x80014F68u, RR_TRACK2,   0x0C00D13Au},
   {0x80014FFCu, RR_SCENERY1, 0x0C00D9DEu},
   {0x8001500Cu, RR_SCENERY2, 0x0C00563Au},
   /* the same in the routines the title screen's race draws with */
   {0x80012634u, RR_TRACK1,   0x0C00D033u},
   {0x80012654u, RR_TRACK2,   0x0C00D13Au},
   {0x80012A4Cu, RR_SCENERY1, 0x0C00D9DEu},
   {0x80012A5Cu, RR_SCENERY2, 0x0C00563Au},
   /* what turns and swings beside the course by the tick's count */
   {0x800161A8u, RR_SPIN,     0x0C005FABu},
   {0x800168D0u, RR_SWING,    0x0C012395u},
   /* the window the race's handler draws its picture in */
   {0x800151FCu, RR_WINDOW,   0x0C00A4BAu},
   /* VSync() */
   {0x8002DD4Cu, RR_VSYNC, RR_OLD}, {0x8002DDDCu, RR_VSYNC, RR_OLD},
   {0x8002DDF8u, RR_VSYNC, RR_OLD}, {0x8002DF6Cu, RR_VSYNC, RR_OLD},
   {0x8002DF80u, RR_VSYNC, RR_OLD}, {0x80037A74u, RR_VSYNC, RR_OLD},
   {0x80037AFCu, RR_VSYNC, RR_OLD}, {0x80037D38u, RR_VSYNC, RR_OLD},
   {0x80037DE0u, RR_VSYNC, RR_OLD}, {0x80043B74u, RR_VSYNC, RR_OLD},
   {0x80043BACu, RR_VSYNC, RR_OLD}, {0x8004B078u, RR_VSYNC, RR_OLD},
   {0x8004B0B0u, RR_VSYNC, RR_OLD}, {0x8004B22Cu, RR_VSYNC, RR_OLD},
   {0x8004B260u, RR_VSYNC, RR_OLD}, {0x8004B5C8u, RR_VSYNC, RR_OLD},
   {0x8004B614u, RR_VSYNC, RR_OLD}, {0x8004BA34u, RR_VSYNC, RR_OLD},
   {0x8004BA9Cu, RR_VSYNC, RR_OLD}, {0x8004BAF4u, RR_VSYNC, RR_OLD},
   {0x8004BC5Cu, RR_VSYNC, RR_OLD}, {0x8004BD38u, RR_VSYNC, RR_OLD},
   {0x8004C080u, RR_VSYNC, RR_OLD}, {0x8004C120u, RR_VSYNC, RR_OLD},
   {0x8004C15Cu, RR_VSYNC, RR_OLD}
};

/* The code's setting is loops a tick: vertical blanks in two fields. The
 * console's own multiples keep the game's speed to the last tick; the
 * round rates are a few tenths of a percent faster */
static const patch_manager_value_t scus94300_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      230, 1},
   {"60",     "60fps",     2, 0,   60000,  230, 1},
   {"90",     "90fps",     3, 0,   90000,  340, 2},
   {"119.65", "119.65fps", 4, 120, 0,      450, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 450, 2},
   {"120",    "120fps",    4, 0,   120000, 450, 2}
};

/* The first version, races and the title screen's race; the second, with
 * replays */
static const uint32_t scus94300_fps_old_code[] = {
   0x801EE800u, 0x801F0800u
};

static const patch_manager_patch_t scus94300_patches[] = {
   {
      BEETLE_OPT(patch_scus94300_fps),
      "FPS Unlock",
      "Draws races, replays, the title demo and the credits at up to 120 "
      "fps at the game's own speed: cars and camera move every frame "
      "between the game's 30 steps a second, and the controls are read as "
      "often as before. 59.83 and 119.65 are the console's own rate and "
      "twice it; 60, 90, 119.88 and 120 are exact, for a display at that "
      "rate, the game up to 0.3% faster. The CPU runs at no less than 230%, 340% or 450%, "
      "the GPU's rasterizer at 2x or 4x.",
      scus94300_fps_values,
      scus94300_fps_writes,
      rr_fps_code,
      RR_FPS_CODE,
      RR_FPS_STATE,
      RR_FPS_STATE,
      scus94300_fps_old_code,
      COUNT(scus94300_fps_old_code),
      COUNT(rr_fps_code),
      RR_FPS_STATE_WORDS,
      COUNT(scus94300_fps_values),
      COUNT(scus94300_fps_writes)
   }
};

/* ---------------------------------------------------------------------- */

static const patch_manager_game_t patch_manager_games[] = {
   {"SCUS-94300", scus94300_patches, COUNT(scus94300_patches)}
};

#define PATCH_MANAGER_MAX_PATCHES 8

static const patch_manager_game_t *pm_game;
/* For each patch of the game 1 + the value it is set to, 0 for off */
static unsigned pm_selected[PATCH_MANAGER_MAX_PATCHES];

const patch_manager_game_t *patch_manager_find(const char *serial)
{
   unsigned i;

   if (!serial)
      return NULL;
   for (i = 0; i < COUNT(patch_manager_games); i++)
      if (!strcmp(patch_manager_games[i].serial, serial))
         return &patch_manager_games[i];
   return NULL;
}

void patch_manager_set_game(const patch_manager_game_t *game)
{
   pm_game = game;
   memset(pm_selected, 0, sizeof(pm_selected));
}

const patch_manager_game_t *patch_manager_game(void)
{
   return pm_game;
}

void patch_manager_select(unsigned patch, const char *value)
{
   const patch_manager_patch_t *p;
   unsigned i;

   if (!pm_game || patch >= pm_game->num_patches
         || patch >= PATCH_MANAGER_MAX_PATCHES)
      return;
   p                 = &pm_game->patches[patch];
   pm_selected[patch] = 0;
   if (!value)
      return;
   for (i = 0; i < p->num_values; i++)
      if (!strcmp(p->values[i].value, value))
         pm_selected[patch] = i + 1;
}

static const patch_manager_value_t *pm_value(unsigned patch)
{
   if (!pm_selected[patch])
      return NULL;
   return &pm_game->patches[patch].values[pm_selected[patch] - 1];
}

double patch_manager_rate(double console)
{
   unsigned i;
   double rate = console;

   if (!pm_game)
      return console;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value(i);
      double r;
      if (!v || (!v->fields && !v->millihertz))
         continue;
      r = v->millihertz ? v->millihertz / 1000.0
         : console * v->fields / 60.0;
      if (r > rate)
         rate = r;
   }
   return rate;
}

unsigned patch_manager_cpu_percent(void)
{
   unsigned i;
   unsigned percent = 0;

   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value(i);
      if (v && v->cpu_percent > percent)
         percent = v->cpu_percent;
   }
   return percent;
}

unsigned patch_manager_gpu_shift(void)
{
   unsigned i;
   unsigned shift = 0;

   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value(i);
      if (v && v->gpu_shift > shift)
         shift = v->gpu_shift;
   }
   return shift;
}

/* The console's memory is little-endian on every host */
static uint32_t pm_read(const uint8_t *ram, uint32_t address)
{
   const uint8_t *p = ram + (address & 0x1FFFFCu);
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static void pm_write(uint8_t *ram, uint32_t address, uint32_t value)
{
   uint8_t *p = ram + (address & 0x1FFFFCu);
   p[0]       = (uint8_t)value;
   p[1]       = (uint8_t)(value >> 8);
   p[2]       = (uint8_t)(value >> 16);
   p[3]       = (uint8_t)(value >> 24);
}

/* Is word what an earlier version of the patch, with its code at one of
 * the old addresses, put where this one puts value: the same jal, to the
 * same entry point of that code */
static int pm_is_old_value(const patch_manager_patch_t *p, uint32_t value,
      uint32_t word)
{
   uint32_t target = 0x80000000u | ((value & 0x03FFFFFFu) << 2);
   unsigned i;

   if ((value >> 26) != 3 || target < p->code_address
         || target >= p->code_address + 4 * p->code_words)
      return 0;
   for (i = 0; i < p->num_old_code_addresses; i++)
      if (word == JAL(target - p->code_address + p->old_code_addresses[i]))
         return 1;
   return 0;
}

#define PM_ORIGINAL 0
#define PM_CURRENT  1
#define PM_ANY      2

/* Does every write of the patch find the word it replaces (PM_ORIGINAL),
 * the word it puts there (PM_CURRENT), or that or an earlier version's
 * (PM_ANY)? */
static int pm_writes_are(const uint8_t *ram, const patch_manager_patch_t *p,
      int which)
{
   unsigned i;
   int patched = 0;

   for (i = 0; i < p->num_writes; i++)
   {
      uint32_t word = pm_read(ram, p->writes[i].address);

      if (which == PM_ORIGINAL)
      {
         if (word != p->writes[i].original)
            return 0;
      }
      else if (word == p->writes[i].value)
         patched = 1;
      else if (which == PM_CURRENT)
         return 0;
      /* an earlier version's word, or the game's own where an earlier
       * version had no word of its own */
      else if (pm_is_old_value(p, p->writes[i].value, word))
         patched = 1;
      else if (word != p->writes[i].original)
         return 0;
   }
   return which == PM_ORIGINAL || patched;
}

static void pm_write_all(uint8_t *ram, const patch_manager_patch_t *p, int on,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned i;

   for (i = 0; i < p->num_writes; i++)
   {
      pm_write(ram, p->writes[i].address,
            on ? p->writes[i].value : p->writes[i].original);
      code_written(p->writes[i].address, 1);
   }
}

static void pm_install(uint8_t *ram, const patch_manager_patch_t *p,
      const patch_manager_value_t *v,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned j;

   /* the code first, then the way into it */
   for (j = 0; j < p->state_words; j++)
      pm_write(ram, p->state_address + 4 * j, 0);
   for (j = 0; j < p->code_words; j++)
      pm_write(ram, p->code_address + 4 * j, p->code[j]);
   if (p->code_words)
   {
      code_written(p->code_address, p->code_words);
      pm_write(ram, p->param_address, v->param);
   }
   pm_write_all(ram, p, 1, code_written);
}

void patch_manager_frame(uint8_t *ram,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned i;

   if (!pm_game)
      return;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_patch_t *p = &pm_game->patches[i];
      const patch_manager_value_t *v = pm_value(i);

      if (!v)
      {
         /* Off: the game's own words back, from this version of the patch
          * or an earlier one. The patch's code stays, for the processor
          * may be in it; nothing calls it again */
         if (pm_writes_are(ram, p, PM_ANY))
            pm_write_all(ram, p, 0, code_written);
      }
      else if (pm_writes_are(ram, p, PM_ORIGINAL))
         /* The game as it loads */
         pm_install(ram, p, v, code_written);
      else if (pm_writes_are(ram, p, PM_CURRENT))
      {
         /* On already, as in a savestate: this setting */
         if (p->code_words && pm_read(ram, p->param_address) != v->param)
            pm_write(ram, p->param_address, v->param);
      }
      else if (pm_writes_are(ram, p, PM_ANY))
         /* On with an earlier version, as in a savestate from an earlier
          * core: this version beside it */
         pm_install(ram, p, v, code_written);
   }
}
