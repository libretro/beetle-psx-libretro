#include <string.h>

#include "patch_manager.h"
#include "../libretro_options.h"

#define COUNT(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/* Code Optimizations: what each game's does. The numbers are the host's
 * instructions a frame with it on against off, FPS Unlock off, on the
 * interpreter (tools: callgrind over 40 frames of each scene) */
#define CO_INFO_WAITS(numbers) \
   "Skips the game's busy wait for the next picture: after drawing, the " \
   "game's library spins in a loop that only reads a counter until the " \
   "vertical blank changes it. The interpreter and the dynamic " \
   "recompiler can both skip repeated turns of the VSync loop. " \
   numbers
#define RR_CO_INFO CO_INFO_WAITS( \
   "Interpreter work saved: about 10% in a race, 12% in the loading game, " \
   "27% in the menus.")
#define CO_INFO_SCUS94301 CO_INFO_WAITS( \
   "Interpreter work saved: about 27% in a race, 46% in the menus; none " \
   "while a race loads, where the game does not wait.")
#define CO_INFO_BURNING_ROAD \
   "Reduces CPU usage while waiting for the next frame in menus and races."
/* (its numbers the host's time over 600 frames of each scene) */
#define CO_INFO_SCUS94163 CO_INFO_WAITS( \
   "Interpreter work saved: about 14% in the field, 18% in a battle, 15% " \
   "on the world map.")
#define CO_INFO_SLUS00214 CO_INFO_WAITS( \
   "Interpreter work saved: about 9% in a race, 12% in the loading game, " \
   "20% on the title screen.")

/* jal to an address in the game's segment */
#define JAL(a) (0x0C000000u | (((a) & 0x0FFFFFFFu) >> 2))

/* ---- Ridge Racer (USA), SCUS-94300 ------------------------------------
 *
 * FPS Unlock. A race runs a tick every two fields. With the option on the
 * console's vertical blank is at 60, 90 or 120 a second and the race, and
 * the race the title screen gives way to, is drawn at each one: the cars
 * and the view in between where a tick found them and where it left them.
 * rr/rr_fps.c is the code and says how. The game's ticks, the pad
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
#include "rr/rr_fps_code.h"

/* What each Ridge Racer patch does, in every version's option */
#define RR_FPS_INFO \
   "Draws races, replays, the title demo, the credits and the game " \
   "played while it loads at up to 120 fps at the game's own speed: " \
   "cars and camera move every frame between the game's steps, and " \
   "the controls are read as often as before. The console's own rate " \
   "and twice it keep the game's speed exactly; the round rates are " \
   "exact, for a display at that rate, the game up to 0.5% faster. The " \
   "CPU runs at no less than 230%, 340% or 450%, the GPU's rasterizer " \
   "at 2x or 4x."
#define RR_GFX_INFO \
   "Draws the course, the scenery and the other cars twice as far " \
   "ahead, and shows the cars' detailed models twice as far, so less " \
   "appears from nowhere a short way before the car."
#define RR_GEOMETRY_INFO \
   "Polygons at their exact positions and textures in perspective, " \
   "with fewer polygons where the game split them to hide the warp. " \
   "Internal does it for this game alone at a fraction of PGXP's cost, " \
   "and sets PGXP's own options aside while it is on; PGXP leaves it to " \
   "PGXP's options."
#include "rr/rr_gal_code.h"
/* The Real FPS type (rr/real/real_scus94300.py): the race's logic for a
 * tick a field, its phase in the FPS code's state */
#include "rr/rr_scus94300_real_code.h"
typedef char rr_real_phase_fits[
   RR_REAL_PHASE == RR_FPS_STATE + 0xFFCu ? 1 : -1];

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
/* rr_gal.c's, in patch memory; the entry here that it took the place of
 * (RR_FPS_CODE + 0x68) is left to what was in it when a state was made */
#define RR_GALAXIAN JAL(RR_GAL_WAIT)
#define RR_GALRAND  JAL(RR_FPS_CODE + 0x70)
#define RR_STREAM   JAL(RR_FPS_CODE + 0x78)
#define RR_ROTOR    JAL(RR_FPS_CODE + 0x80)
#define RR_NAMERING JAL(RR_FPS_CODE + 0x88)
#define RR_NAMEBACK JAL(RR_FPS_CODE + 0x90)
#define RR_NAMEVIEW JAL(RR_FPS_CODE + 0x98)
#define RR_NAMEWAVE JAL(RR_FPS_CODE + 0xA0)
#define RR_NAMETILT JAL(RR_FPS_CODE + 0xA8)
#define RR_ROLL     JAL(RR_FPS_CODE + 0xB0)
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
   {0x80015664u, RR_ROLL,     0x0C005FC6u},
   /* the window the race's handler draws its picture in */
   {0x800151FCu, RR_WINDOW,   0x0C00A4BAu},
   /* the game played while it loads: the wait for its frame's end, with
    * the picture between ticks (rr_gal.c), and the rand that brings back
    * a star */
   {0x8002DDF8u, RR_GALAXIAN, RR_OLD},
   {0x8002D5FCu, RR_GALRAND,  0x0C0103ECu},
   /* the loop's bringing in of the course's textures, a tick's work */
   {0x80011C4Cu, RR_STREAM,   0x0C00DE90u},
   /* the helicopter's rotor, which turns by the tick's count */
   {0x80038BA8u, RR_ROTOR,    0x0C005F90u},
   /* the screen a record's name is put in on: its handler's drawing, and
    * in that the view, the letters' wave and the chosen one's tilt and
    * bob */
   {0x8003BEFCu, RR_NAMERING, 0x0C00ED97u},
   {0x8003BF04u, RR_NAMEBACK, 0x0C0064CDu},
   {0x8003B704u, RR_NAMEVIEW, 0x0C005FE1u},
   {0x8003B878u, RR_NAMEWAVE, 0x0C012395u},
   {0x8003B924u, RR_NAMETILT, 0x0C012395u},
   {0x8003B998u, RR_SWING,    0x0C012395u},
   /* VSync() */
   {0x8002DD4Cu, RR_VSYNC, RR_OLD}, {0x8002DDDCu, RR_VSYNC, RR_OLD},
   {0x8002DF6Cu, RR_VSYNC, RR_OLD}, {0x8002DF80u, RR_VSYNC, RR_OLD},
   {0x80037A74u, RR_VSYNC, RR_OLD},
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
 * round rates are a few tenths of a percent faster. A Real at the
 * console's rate and 60: a tick of the race a field, the whole of it in
 * each, at a CPU clock of 270% */
static const patch_manager_value_t scus94300_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "60fps",     2, 0,   60000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "90fps",     3, 0,   90000,  340, 2},
   {"119.65", "119.65fps", 4, 120, 0,      450, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 450, 2},
   {"120",    "120fps",    4, 0,   120000, 450, 2}
};

static const patch_manager_group_t scus94300_fps_groups[] = {
   {scus94300_real_writes, COUNT(scus94300_real_writes), {0u, 0u},
      rr_real_code, RR_REAL_CODE, COUNT(rr_real_code), 1}
};

/* On a PAL console: its own rate and twice it, and the round rates */
static const patch_manager_value_t rr_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      230, 1},
   {"60",     "50fps",           2, 0,   50000,  230, 1},
   {"90",     "75fps",           3, 0,   75000,  340, 2},
   {"119.65", "99.52fps",        4, 120, 0,      450, 2},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 450, 2},
   {"120",    "100fps",          4, 0,   100000, 450, 2}
};

/* The same with a Real at the console's rate and 50 (the European disc's) */
static const patch_manager_value_t rr_real_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      230, 1, 0, 0, 0, 2, 270},
   {"60",     "50fps",           2, 0,   50000,  230, 1, 0, 0, 0, 2, 270},
   {"90",     "75fps",           3, 0,   75000,  340, 2},
   {"119.65", "99.52fps",        4, 120, 0,      450, 2},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 450, 2},
   {"120",    "100fps",          4, 0,   100000, 450, 2}
};

/* The first version, races and the title screen's race; the second, with
 * replays; the third, before the game played while it loads; the fourth,
 * before what flies over the course and the name screen */
static const uint32_t scus94300_fps_old_code[] = {
   0x801EE800u, 0x801F0800u, 0x801F2800u, 0x801F4900u
};

/* An option that is on or off */
/* Every game's Fast I/O says the same thing */
#define PM_FASTIO_INFO \
   "Reads the game's files from the disc image at once instead of " \
   "through the emulated drive, so loading is as fast as the disk " \
   "the image is on, byte for byte what the drive would bring. " \
   "'CD Loading Speed' still paces what this does not cover, among " \
   "them streamed sound and video and the seeking, and can stay at " \
   "its native speed. Off on a real disc in a drive. Savestates, " \
   "netplay and run-ahead want it the same on both sides."

static const patch_manager_value_t pm_on_values[] = {
   {"enabled", "ON", 0, 0, 0, 0, 0}
};


/* PATCH_MANAGER_WIDESCREEN: the core's widescreen aspects (its 21:9 is
 * 64:27), as 4:3 over the aspect in Q16. Auto is the aspect of the
 * core's Widescreen (Hint) where its Widescreen Mode Type is Auto, off
 * otherwise (patch_manager_set_widescreen_hint): its param is no scale */
#define PM_WIDESCREEN_AUTO "auto"
static const patch_manager_value_t pm_widescreen_values[] = {
   {PM_WIDESCREEN_AUTO, "Auto", 0, 0, 0, 0, 0},
   {"16:9",  "16:9",  49152u, 0, 0, 0, 0},
   {"16:10", "16:10", 54613u, 0, 0, 0, 0},
   {"32:9",  "32:9",  24576u, 0, 0, 0, 0},
   {"21:9",  "21:9",  36864u, 0, 0, 0, 0}
};

static const patch_manager_value_t pm_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

/* The waits the interpreter passes the turns of */
/* libetc's VSync(): its wait for the count of vertical blanks, given up
 * after its turns */
static const uint32_t scus94300_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x24841904u,
   0x0C010078u, 0x00000000u, 0x0C013A05u, 0x00002021u, 0x34040003u,
   0x0C0138C2u, 0x00002821u, 0x08013A7Eu, 0x00000000u, 0x3C028008u,
   0x8C42961Cu, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t scus94300_loops[] = {
   {0x8004E994u, scus94300_loop_vsync, COUNT(scus94300_loop_vsync)}
};

static const patch_manager_shared_t scus94300_waits = {
   scus94300_loops, COUNT(scus94300_loops)
};

static const patch_manager_shared_t *const scus94300_shared[] = {
   &scus94300_waits
};

/* Graphics Enhancements. The course drawn twice as far: the game walks a
 * fan of cells before the camera and draws those in its zone of the
 * course and the next and the one before; with the option the fan is
 * twice as deep and the zones reach further, the cells past the game's
 * list of 64 drawn after it by the same passes. rr/rr_gfx.c is the
 * code and says how. The writes: the two calls of the routine that makes
 * the list (in the race's handler and in the routine the title screen's
 * race, the replays and FPS Unlock's pictures draw with), and the far
 * colour's call that follows the passes in each. FPS Unlock's words are
 * left alone: the passes are called through them */
#include "rr/rr_gfx_code.h"

/* j to an address in the game's segment */
#define J(a) (0x08000000u | (((a) & 0x0FFFFFFFu) >> 2))

#define RR_GFX_CELLS JAL(RR_GFX_CODE + 0x00)
#define RR_GFX_MORE  JAL(RR_GFX_CODE + 0x08)

static const patch_manager_write_t scus94300_gfx_writes[] = {
   {0x80014EFCu, RR_GFX_CELLS, 0x0C0048ECu},
   {0x800125E8u, RR_GFX_CELLS, 0x0C0048ECu},
   {0x80014F88u, RR_GFX_MORE,  0x0C0119CDu},
   {0x80012674u, RR_GFX_MORE,  0x0C0119CDu},
   /* a car's model by its distance from the camera (the two distances
    * summed): the whole one to 0xd00, the simple one to 0x2500, none
    * past it. Twice as far */
   {0x80020C70u, 0x28621A00u, 0x28620D00u},
   {0x80021034u, 0x28624A00u, 0x28622500u},
   /* past the game's own distances, a car's model is drawn in a free
    * section (rr/rr_gfx_cull.S) */
   {0x80020C74u, J(RR_GFX_LOD_FULL), 0x104000EFu},
   {0x80021038u, J(RR_GFX_LOD_SIMPLE), 0x1040002Au},
   {0x800210E4u, J(RR_GFX_LOD_DONE), 0x12C00003u},
   /* the shift of a depth to its place in the ordering table, which in
    * the far block leaves out what the game draws itself
    * (rr/rr_gfx_cull.S) */
   {0x800343B0u, J(RR_GFX_CULL_800343B0), 0x00529007u},
   {0x800347C0u, J(RR_GFX_CULL_800347C0), 0x00529007u},
   {0x80034980u, J(RR_GFX_CULL_80034980), 0x00621007u},
   {0x80034A90u, J(RR_GFX_CULL_80034A90), 0x00434807u},
   {0x80034BF8u, J(RR_GFX_CULL_80034BF8), 0x00621007u},
   {0x80034D08u, J(RR_GFX_CULL_80034D08), 0x00434807u},
   {0x80034E7Cu, J(RR_GFX_CULL_80034E7C), 0x00621007u},
   {0x80035010u, J(RR_GFX_CULL_80035010), 0x00621007u},
   {0x80035134u, J(RR_GFX_CULL_80035134), 0x00434807u},
   {0x800352B0u, J(RR_GFX_CULL_800352B0), 0x00621007u},
   {0x800353B0u, J(RR_GFX_CULL_800353B0), 0x00434807u},
   {0x80035524u, J(RR_GFX_CULL_80035524), 0x00621007u},
   {0x80035754u, J(RR_GFX_CULL_80035754), 0x00621007u},
   {0x80035A50u, J(RR_GFX_CULL_80035A50), 0x00508007u},
   {0x80035BB4u, J(RR_GFX_CULL_80035BB4), 0x00621007u},
   {0x80035CB4u, J(RR_GFX_CULL_80035CB4), 0x00434007u},
   {0x80035E28u, J(RR_GFX_CULL_80035E28), 0x00621007u},
   {0x80035FC8u, J(RR_GFX_CULL_80035FC8), 0x00621007u},
   {0x800362B0u, J(RR_GFX_CULL_800362B0), 0x00508007u},
   {0x800363F4u, J(RR_GFX_CULL_800363F4), 0x00621007u},
   {0x80036504u, J(RR_GFX_CULL_80036504), 0x00434007u},
   {0x80036678u, J(RR_GFX_CULL_80036678), 0x00621007u},
   {0x8003690Cu, J(RR_GFX_CULL_8003690C), 0x00621007u},
   {0x80036C14u, J(RR_GFX_CULL_80036C14), 0x00518807u},
   {0x80036E50u, J(RR_GFX_CULL_80036E50), 0x00621007u},
   {0x8003714Cu, J(RR_GFX_CULL_8003714C), 0x00518807u},
   {0x80037340u, J(RR_GFX_CULL_80037340), 0x00621007u},
   {0x80046C1Cu, J(RR_GFX_CULL_80046C1C), 0x00431007u},
   {0x80046E14u, J(RR_GFX_CULL_80046E14), 0x00431007u},
   {0x80047598u, J(RR_GFX_CULL_80047598), 0x00431007u}
};

/* Where earlier versions of the code were kept: the first; the second,
 * which made the cells' list only when the camera's cell, its sixteenth
 * or its zone changed and left the far block out; the third, whose far
 * block went through every cell; the fourth, which did not tell the
 * core of the far block's half scale; and the fifth, which put its
 * primitives in the game's own buffer; the sixth, which drew
 * the cars' farther models in the game's time; and the seventh, which
 * drew its far block for the pictures FPS Unlock throws away. The other
 * versions of the game had the fifth, the sixth and the seventh */
static const uint32_t scus94300_gfx_old_code[] = {
   0x80888000u, 0x80890000u, 0x80898000u, 0x808A0000u, 0x808A8000u,
   0x808B0000u, 0x808B8000u
};

/* The setting is the zones either way of the camera's that are drawn.
 * The GPU's own clock: what the patch draws more is read from patch
 * memory (rr_gfx.c's buffers), which takes none of the GPU's time, so a
 * race waits for its pictures as it does without the patch */
static const patch_manager_value_t scus94300_gfx_values[] = {
   {"enabled", "ON", 4, 0, 0, 0, 0, 0, 0}
};

/* Geometry Correction. The two routines that draw the course, and the
 * four that draw what stands by it, split each face into a grid before
 * it is projected, to hide the warp of a texture drawn without
 * perspective: by the face's own count less its
 * depth / 1024, so a near face more. A face nearer than the routine's near
 * depth (its struct's +0x1c) also needs the split to be drawn at all, the
 * pieces of one that reaches past the screen culled alone and none of
 * them bigger than the GPU draws: those keep it. One past it is drawn
 * whole, its count 0, as the game draws a far one: the far branch goes
 * straight to the counts' clamp with the high count 0 (its delay slot),
 * past the subtraction, and the near path loads the high count itself
 * (lb, the sign-extended high byte the sra made), in a load delay slot.
 * The first course routine keeps the low count in s4 and the high in s3,
 * the second the other way round.
 *
 * And the end of the frame's ordering table being cleared (ClearOTag's
 * jr $ra, from the game's loop and from FPS Unlock's pictures) tells the
 * core a picture begins (PATCH_MANAGER_GEOMETRY_PORT): what the game's
 * tick projected before FPS Unlock draws its picture is not part of it */
/* what the code keeps: its setting, and a word to spare */
#define RR_GEOM_PARAM 0x80820008u
#define RR_GEOM_CODE  0x80820010u

static const uint32_t scus94300_geometry_code[] = {
   /* the frame's own table (its 704 places from the frame's +0x70):
    * ClearOTag returns its last place's address, the frame's +0xb6c.
    * Graphics Enhancements clears a table of its own in the picture */
   0x3C018013u, /* lui   $at, 0x8013          */
   0x8C210EA4u, /* lw    $at, 0x0ea4($at)     the frame */
   0x00000000u, /* nop                        */
   0x24210B6Cu, /* addiu $at, $at, 0x0b6c     */
   0x14220002u, /* bne   $at, $v0, the jr     */
   0x3C011F80u, /* lui   $at, 0x1f80          */
   0xAC21206Cu, /* sw    $at, 0x206c($at)     a picture begins */
   0x03E00008u, /* jr    $ra                  */
   0x00000000u  /* nop                        */
};

static const patch_manager_write_t scus94300_geometry_writes[] = {
   /* 0x800340cc: beqz $v1, the clamp's move $s4, $zero (was to the
    * subtraction); move $s3, $zero (was sra $s3, $v0, 24); lb $s3,
    * 9($s1) (was a nop) */
   {0x80034200u, 0x10600065u, 0x10600061u},
   {0x80034204u, 0x00009821u, 0x00029E03u},
   {0x8003420Cu, 0x82330009u, 0x00000000u},
   /* 0x800344e0: the same with $s3 and $s4 the other way round */
   {0x80034610u, 0x10600065u, 0x10600061u},
   {0x80034614u, 0x0000A021u, 0x0002A603u},
   {0x8003461Cu, 0x82340009u, 0x00000000u},
   /* the four routines that draw what stands by the course, their counts
    * in $s5 and $s2 or $s4: the far branch to the clamp's move of the
    * second count to 0, with move $s5, $zero in its delay slot (was a
    * nop) */
   {0x80035890u, 0x1040006Cu, 0x10400061u},
   {0x80035894u, 0x0000A821u, 0x00000000u},
   {0x800360F0u, 0x1040006Cu, 0x10400061u},
   {0x800360F4u, 0x0000A821u, 0x00000000u},
   {0x80036F8Cu, 0x1040006Cu, 0x10400061u},
   {0x80036F90u, 0x0000A821u, 0x00000000u},
   /* the third keeps one count, 4 less the depth / 1024, its delay slot
    * the depth's shift: to the negu $s4 of the second, which clamps to
    * 0, then move $s5, $zero */
   {0x80036A4Cu, 0x1040006Au, 0x10400067u},
   /* 0x80047e38 sends those faces, a strip: each face's first and third
    * corners are the two points before, copied from where SWC2 left
    * them. Through SXY2, which nothing reads there, in place of $t6 and
    * $t7, which nothing reads after: lwc2 14, 92($a1); swc2 14,
    * 8($a0); lwc2 14, 96($a1); swc2 14, 24($a0). The copies are then
    * known for the vertices they are */
   {0x800481A0u, 0xC8AE005Cu, 0x8CAE005Cu},
   {0x800481A4u, 0xE88E0008u, 0x8CAF0060u},
   {0x800481A8u, 0xC8AE0060u, 0xAC8E0008u},
   {0x800481ACu, 0xE88E0018u, 0xAC8F0018u},
   /* ClearOTag's return */
   {0x80041960u, J(RR_GEOM_CODE), 0x03E00008u}
};

static const patch_manager_value_t scus94300_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

/* Fast I/O: the game's files brought in from the disc image in one call,
 * in place of the one routine it loads a file with. rr/rr_fio.c is the
 * code and says how; the word it goes over is that routine's first,
 * which names it */
#include "rr/rr_fio_code.h"

/* jal CdRead: the one call of the loading routine the core does
 * instead, which the routine still makes with the file it is loading
 * still in s1 */
#define RR_FIO_CDREAD_OLD 0x0C0129F2u

/* jal CdReadSync: the routine's asking how many sectors are still to
 * come, answered once after a read the core did */
#define RR_FIO_CDSYNC_OLD 0x0C0129EAu

static const patch_manager_write_t scus94300_fio_writes[] = {
   {0x80032910u, JAL(RR_FIO_CODE), RR_FIO_CDREAD_OLD},
   {0x8003292Cu, JAL(RR_FIO_CODE + 0x08), RR_FIO_CDSYNC_OLD},
   /* the load's last loop asking how long the game played while the
    * disc loads has run (jal 0x8002cabc): rr_fio_gal */
   {0x80032CF0u, JAL(RR_FIO_CODE + 0x10), 0x0C00B2AFu}
};

/* Skip Galaxian Minigame at Start: the game played while the disc loads
 * is left out while Fast I/O brings the files (rr/rr_skip.S). The
 * load's calls of that game's frame (jal 0x8002de6c) and of its frame's
 * end (jal 0x8002ddd4), every one of them but the frame its start draws
 * to no screen, and the two words its last loop reads the pad with
 * (lui v0, 0x801d; lhu v0, 0x6de2(v0)) */
#include "rr/rr_skip_code.h"
#define RR_SKIP_INFO \
   "With Fast I/O on: goes from the console's start-up straight to " \
   "the title, without the game that is played while the disc " \
   "loads. Does nothing while Fast I/O is off or the disc is a real " \
   "one in a drive."
#define RR_SKIP_FRAME_OLD 0x0C00B79Bu
#define RR_SKIP_END_OLD   0x0C00B775u
static const patch_manager_write_t scus94300_skip_writes[] = {
   {0x800328D8u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x800328F8u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80032918u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80032954u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80032D04u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80037D10u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80037D54u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80037DD0u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80037DFCu, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x80037F18u, JAL(RR_SKIP_CODE), RR_SKIP_FRAME_OLD},
   {0x800328E0u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80032900u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80032920u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x8003295Cu, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80032D0Cu, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80037D4Cu, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80037D90u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80037DF4u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80037F10u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80037FC8u, JAL(RR_SKIP_CODE + 0x08), RR_SKIP_END_OLD},
   {0x80032D14u, JAL(RR_SKIP_CODE + 0x10), 0x3C02801Du},
   {0x80032D18u, 0x00000000u, 0x94426DE2u}
};

/* Widescreen: rr/rr_ws.c is the code and says how. The game's loop's
 * call of ClearOTag sets the GTE's word for a race's picture, the game
 * played while it loads clears it, and DrawOTag's call of the GPU's
 * driver hands the list to the code, which narrows its 2D */
#include "rr/rr_ws_code.h"

#define RR_WS_INFO \
   "Widens the race, its demo and its replay to the selected aspect " \
   "ratio, with the HUD kept to the screen's sides and middle; the " \
   "title, the menus and the other screens are shown at 4:3 in the " \
   "middle. Auto follows Widescreen (Hint)."

/* the writes' words: the code's entries, each 8 bytes */
#define RR_WS_CLEAR(code)    JAL((code) + 0x00u)
#define RR_WS_OTAG(code)     JAL((code) + 0x08u)
#define RR_WS_GALCLEAR(code) JAL((code) + 0x10u)
#define RR_WS_FACING(code)   JAL((code) + 0x18u)
#define RR_WS_CULL(code)     JAL((code) + 0x20u)
#define RR_WS_SPRITE(code)   JAL((code) + 0x28u)
#define RR_WS_PICTURE(code)  JAL((code) + 0x30u)
/* jalr $v0: DrawOTag's call of the GPU's driver */
#define RR_WS_OTAG_OLD 0x0040F809u

static const patch_manager_write_t scus94300_ws_writes[] = {
   {0x80011C00u, RR_WS_CLEAR(RR_WS_CODE),    JAL(0x800418BCu)},
   {0x8002DEE4u, RR_WS_GALCLEAR(RR_WS_CODE), JAL(0x800418BCu)},
   {0x80041A9Cu, RR_WS_OTAG(RR_WS_CODE),     RR_WS_OTAG_OLD}
};

#define RR_WS_PATCH(key, writes, code, code_address, state, param, words, \
      flags) \
   { \
      key, \
      "Widescreen (Restart)", \
      RR_WS_INFO, \
      pm_widescreen_values, \
      writes, \
      code, \
      code_address, \
      state, \
      param, \
      NULL, 0, \
      COUNT(code), \
      words, \
      COUNT(pm_widescreen_values), \
      COUNT(writes), \
      NULL, 0, 0, \
      /* its copies of the game's 2D are linked into the game's lists */ \
      PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_STATE_KEPT | (flags), \
      NULL, 0, \
      PM_WIDESCREEN_AUTO \
   }

static const patch_manager_patch_t scus94300_patches[] = {
   {
      BEETLE_OPT(patch_scus94300_fps),
      "FPS Unlock",
      RR_FPS_INFO,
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
      COUNT(scus94300_fps_writes),
      rr_gal_code,
      RR_GAL_CODE,
      COUNT(rr_gal_code),
      PATCH_MANAGER_FPS_TYPE, NULL, 0,
      NULL, scus94300_shared, COUNT(scus94300_shared),
      scus94300_fps_groups, COUNT(scus94300_fps_groups)
   },
   {
      BEETLE_OPT(patch_scus94300_opt),
      "Code Optimizations",
      RR_CO_INFO,
      pm_on_values,
      NULL,
      NULL,
      0, 0, 0,
      NULL, 0,
      0, 0,
      COUNT(pm_on_values),
      0,
      NULL, 0, 0,
      0, NULL, 0,
      "enabled",
      scus94300_shared,
      COUNT(scus94300_shared)
   },
   {
      BEETLE_OPT(patch_scus94300_gfx),
      "Graphics Enhancements",
      RR_GFX_INFO,
      scus94300_gfx_values,
      scus94300_gfx_writes,
      rr_gfx_code,
      RR_GFX_CODE,
      RR_GFX_STATE,
      RR_GFX_PARAM,
      scus94300_gfx_old_code,
      COUNT(scus94300_gfx_old_code),
      COUNT(rr_gfx_code),
      RR_GFX_STATE_WORDS,
      COUNT(scus94300_gfx_values),
      COUNT(scus94300_gfx_writes),
      NULL, 0, 0,
      /* its far block's ordering table, in what it keeps, is in the
       * game's picture */
      PATCH_MANAGER_STATE_KEPT
   },
   {
      BEETLE_OPT(patch_scus94300_geometry),
      "Geometry Correction",
      RR_GEOMETRY_INFO,
      scus94300_geometry_values,
      scus94300_geometry_writes,
      scus94300_geometry_code,
      RR_GEOM_CODE,
      RR_GEOM_PARAM,
      RR_GEOM_PARAM,
      NULL, 0,
      COUNT(scus94300_geometry_code), 2,
      COUNT(scus94300_geometry_values),
      COUNT(scus94300_geometry_writes)
   },
   {
      BEETLE_OPT(patch_scus94300_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      scus94300_fio_writes,
      rr_fio_code,
      RR_FIO_CODE,
      RR_FIO_STATE,
      RR_FIO_STATE,
      NULL,
      0,
      COUNT(rr_fio_code),
      RR_FIO_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(scus94300_fio_writes),
      NULL, 0, 0,
      PATCH_MANAGER_IMAGE_READ,
      NULL, 0,
      "enabled",
      NULL, 0
   },
   {
      BEETLE_OPT(patch_scus94300_skip),
      "Skip Galaxian Minigame at Start",
      RR_SKIP_INFO,
      pm_on_values,
      scus94300_skip_writes,
      rr_skip_code,
      RR_SKIP_CODE,
      RR_SKIP_STATE,
      RR_SKIP_STATE,
      NULL,
      0,
      COUNT(rr_skip_code),
      RR_SKIP_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(scus94300_skip_writes),
      NULL, 0, 0,
      PATCH_MANAGER_WITH_IMAGE_READ,
      NULL, 0,
      NULL,
      NULL, 0
   },
   RR_WS_PATCH(BEETLE_OPT(patch_scus94300_widescreen), scus94300_ws_writes,
         rr_ws_code, RR_WS_CODE, RR_WS_STATE, RR_WS_PARAM,
         RR_WS_STATE_WORDS, 0)
};

/* The other versions of Ridge Racer: the same patches */
#include "rr/rr_sces00001_patches.h"
#include "rr/rr_slps00001_patches.h"
#include "rr/rr_slus90049_patches.h"

/* ---- Final Fantasy VII (USA), SCUS-94163 -------------------------------
 *
 * FPS Unlock. The game keeps the console's own time at every setting
 * (PATCH_MANAGER_STOCK_TIME): its code, its vertical blanks and every
 * device run as on the console, and the core presents the setting's rate.
 * The field's pictures between ticks are built at the end of each tick's
 * logic as free work and handed to the core's picture slots
 * (ff7/ff_build.c); with a renderer that has none the game's own
 * pictures are presented, each at every present of its time. The field's, the battle's, the world map's and the
 * minigames' code are loaded over each other at 0x800a0000, so their words
 * are groups. */
/* the vertical blank count: the kernel has started */
#define FF_KERNEL_READY {0x80051568u, 0xFFFFFFFFu}
#include "ff7/ff_fps_code.h"

#define FF_LOGIC    JAL(FF_FPS_CODE + 0x00)
#define FF_MODEL    JAL(FF_FPS_CODE + 0x08)
#define FF_LOAD     JAL(FF_FPS_CODE + 0x10)
#define FF_RL_WAIT   JAL(FF_FPS_CODE + 0x18)
#define FF_RL_SCRIPT JAL(FF_FPS_CODE + 0x20)
#define FF_RL_PAD    JAL(FF_FPS_CODE + 0x28)
#define FF_RL_424C   JAL(FF_FPS_CODE + 0x30)
#define FF_RL_4BEC   JAL(FF_FPS_CODE + 0x38)
#define FF_RL_14D8   JAL(FF_FPS_CODE + 0x40)
#define FF_RL_PASS   JAL(FF_FPS_CODE + 0x48)
#define FF_RL_496C   JAL(FF_FPS_CODE + 0x50)
#define FF_FADE_OUT  JAL(FF_FPS_CODE + 0x58)
#define FF_SWIRL_ON  J(FF_FPS_CODE + 0x60)
#define FF_MENU      JAL(FF_FPS_CODE + 0x68)
#define FF_LIST      JAL(FF_FPS_CODE + 0x70)

/* The field's pictures between ticks: the logic's last call, ModelsDraw's
 * two ModelDraw calls, the scene's three LoadImage calls. The field draws
 * a picture a tick of two fields: at every setting the builder makes the
 * presents between (one at 59.83 and 60, two at 90, three at 120) */
static const patch_manager_write_t scus94163_build_writes[] = {
   {0x800A297Cu, FF_LOGIC, 0x0C02A0C1u},
   {0x800AAFB8u, FF_MODEL, 0x0C02B88Fu}, {0x800AAFE8u, FF_MODEL, 0x0C02B88Fu},
   {0x800B1D38u, FF_LOAD, 0x0C011000u}, {0x800B1D88u, FF_LOAD, 0x0C011000u},
   {0x800B1E04u, FF_LOAD, 0x0C011000u},
   /* the models' and the scene's other uploads in their drawing */
   {0x800AC8B8u, FF_LOAD, 0x0C011000u}, {0x800AD824u, FF_LOAD, 0x0C011000u},
   {0x800ADA6Cu, FF_LOAD, 0x0C011000u}, {0x800CDACCu, FF_LOAD, 0x0C011000u},
   {0x800CDBD4u, FF_LOAD, 0x0C011000u}
};

/* The CPU's clock with the Real type, in the field and on the world map
 * alone (the rest of the game keeps the clock it has, and its pace with
 * it): a tick of the world map's does not fit a field at the console's
 * (three fields in four had a new picture), nor one of a field with much
 * to draw (one in two); every one has at this */
#define FF_REAL_CPU 150u
/* and on a PAL disc, whose fields are a fifth longer: as many cycles to a
 * field. With more the library's VSync, which gives up after so many turns
 * of its loop, can end a wait before the field does */
#define FF_REAL_CPU_PAL 125u

/* The Real type in the field (ff7/ff_real.c; above the console's rate the
 * builder's pictures come between): the tick's wait
 * is a field, and a tick that is not the first of two of them leaves out the
 * scripts, the other logic and the actors' movement but for the pad's
 * reading and the pass; only with that type */
static const patch_manager_write_t scus94163_real_writes[] = {
   {0x800A2A68u, FF_RL_WAIT,   0x0C00F3B7u},
   {0x800A26B4u, FF_RL_SCRIPT, 0x0C02E997u},
   {0x800A26CCu, FF_RL_PAD,    0x0C02910Cu},
   {0x800A26D4u, FF_RL_496C,   0x0C02925Bu},
   {0x800A26DCu, FF_RL_424C,   0x0C029093u},
   {0x800A26E4u, FF_RL_424C,   0x0C029093u},
   {0x800A26ECu, FF_RL_4BEC,   0x0C0292FBu},
   {0x800A271Cu, FF_RL_14D8,   0x0C028536u},
   {0x800A2948u, FF_RL_PASS,   0x0C029969u}
};

#include "ff7/bt_fps_code.h"

#define BT_J(a)        (0x08000000u | (((a) & 0x0FFFFFFFu) >> 2))
#define BT_WAIT        JAL(BT_FPS_CODE + 0x00)
#define BT_STAGE       JAL(BT_FPS_CODE + 0x08)
#define BT_ACTOR_P     JAL(BT_FPS_CODE + 0x10)
#define BT_ACTOR_E     JAL(BT_FPS_CODE + 0x18)
#define BT_SHADOW_P    JAL(BT_FPS_CODE + 0x20)
#define BT_SHADOW_E    JAL(BT_FPS_CODE + 0x28)
#define BT_POST_STAGE  BT_J(BT_FPS_CODE + 0x30)
#define BT_POST_ACTOR  BT_J(BT_FPS_CODE + 0x38)
#define BT_POST_SHADOW BT_J(BT_FPS_CODE + 0x40)
#define BT_ROT_ROOT    JAL(BT_FPS_CODE + 0x48)
#define BT_ROT_BONE    JAL(BT_FPS_CODE + 0x50)
#define BT_POST_EMIT   BT_J(BT_FPS_CODE + 0x58)
#define BT_EMIT        BT_J(BT_FPS_CODE + 0x60)

/* The battle's pictures between its 3D frames (ff7/bt_build.c),
 * built at the frame's wait: the wait's VSync, the 3D build's stage, actor
 * and shadow draws and their returns, the RotMatrix calls of a model's and
 * a shadow's draw (the pose as the animation leaves it), the effects'
 * parts draw's return. Each replaces a jal or a jr of the game's. The
 * battle draws a picture a frame of four fields: at every setting the
 * builder makes the presents between */
static const patch_manager_write_t scus94163_battle_writes[] = {
   {0x800D8AA0u, BT_WAIT,     0x0C00F3B7u},
   {0x800B8440u, BT_STAGE,    0x0C02E55Au},
   {0x800BA460u, BT_ACTOR_P,  0x0C02E966u}, {0x800BA530u, BT_ACTOR_E, 0x0C02E966u},
   {0x800BA490u, BT_SHADOW_P, 0x0C02EC0Cu}, {0x800BA558u, BT_SHADOW_E, 0x0C02EC0Cu},
   /* the three routines' returns (jr $ra, a nop in its delay slot) */
   {0x800BA114u, BT_POST_STAGE,  0x03E00008u},
   {0x800BACE4u, BT_POST_ACTOR,  0x03E00008u},
   {0x800BB2A0u, BT_POST_SHADOW, 0x03E00008u},
   {0x800BA758u, BT_ROT_ROOT, 0x0C00F087u}, {0x800BA7E4u, BT_ROT_BONE, 0x0C00F087u},
   {0x800BABE0u, BT_ROT_BONE, 0x0C00F087u}, {0x800BAC30u, BT_ROT_BONE, 0x0C00F087u},
   /* and the actor's other RotMatrix calls (an attached part, a turned
    * one), and the shadow's */
   {0x800BB794u, BT_ROT_BONE, 0x0C00F087u}, {0x800C1430u, BT_ROT_BONE, 0x0C00F087u},
   {0x800BB10Cu, BT_ROT_BONE, 0x0C00F087u},
   /* the parts draw's return (jr $ra, move $v0,$a3 in its delay slot):
    * where each call of an effect's ends its packets; and where it begins
    * a model's faces (lui $at, 0x800D) */
   {0x800D32ACu, BT_POST_EMIT, 0x03E00008u},
   {0x800D2AACu, BT_EMIT,      0x3C01800Du},
};

/* The minigames' pictures between ticks (ff7/mg_fps.S): in their
 * own part of patch memory, put in with each minigame's words */
#include "ff7/mg_code.h"
#define MG_GB_LAST  JAL(MG_CODE + 0x00)
#define MG_GB_PART1 JAL(MG_CODE + 0x08)
#define MG_GB_PART2 JAL(MG_CODE + 0x10)
#define MG_GB_PART3 JAL(MG_CODE + 0x18)
#define MG_GB_PART4 JAL(MG_CODE + 0x20)
#define MG_GB_MODEL JAL(MG_CODE + 0x28)
#define MG_GB_VSYNC JAL(MG_CODE + 0x30)
#define MG_CH_WAIT   JAL(MG_CODE + 0x38)
#define MG_CH_BONES1 JAL(MG_CODE + 0x40)
#define MG_CH_BONES2 JAL(MG_CODE + 0x48)
#define MG_CH_BONES3 JAL(MG_CODE + 0x50)
#define MG_SB_EXEC   JAL(MG_CODE + 0x58)
#define MG_SB_VSYNC  JAL(MG_CODE + 0x60)
#define MG_CD_EXEC   JAL(MG_CODE + 0x68)
#define MG_CD_VSYNC  JAL(MG_CODE + 0x70)
#define MG_JT_VSYNC  JAL(MG_CODE + 0x78)
#define MG_JT_DRAW_A JAL(MG_CODE + 0x80)
#define MG_JT_DRAW_B JAL(MG_CODE + 0x88)
#define MG_JT_BEAMS  JAL(MG_CODE + 0x90)
#define MG_SM_KEEP   JAL(MG_CODE + 0x98)
#define MG_SM_VSYNC  JAL(MG_CODE + 0xA0)

/* The motorcycle (MINI/HIGHWAY.BIN): its loop's last routine, before
 * which what the tick drew with is kept, and its VSync(2), after its
 * DrawSync(0), where the pictures between its ticks are built
 * (ff7/mg_gbike.c); and the riders', the effects' and the bodies'
 * drawing calls, kept as each tick makes them */
static const patch_manager_write_t scus94163_gbike_writes[] = {
   {0x800A0278u, MG_GB_LAST,  0x0C02ADCEu},
   {0x800A0288u, MG_GB_VSYNC, 0x0C00F3B7u},
   {0x800A97E8u, MG_GB_PART1, 0x0C028AB7u},
   {0x800A9C34u, MG_GB_PART2, 0x0C028AB7u},
   {0x800A9DC8u, MG_GB_PART3, 0x0C028AB7u},
   {0x800B0594u, MG_GB_PART4, 0x0C028AB7u},
   {0x800AFE4Cu, MG_GB_MODEL, 0x0C02C4ACu}
};

/* The chocobo race (MINI/CHOCOBO.BIN): its loop's VSync(2), where the
 * pictures between its ticks are built from the camera and the bones the
 * tick left (ff7/mg_choco.c), and its calls that set a model's
 * bones, whose entries are kept as each tick makes them. The same code as
 * the motorcycle's: a module's words are in while it is loaded */
static const patch_manager_write_t scus94163_chocobo_writes[] = {
   {0x800A0C80u, MG_CH_WAIT,   0x0C00F3B7u},
   {0x800A07F0u, MG_CH_BONES1, 0x0C02BC47u},
   {0x800A0824u, MG_CH_BONES2, 0x0C02BC47u},
   {0x800A14A0u, MG_CH_BONES3, 0x0C02BC47u}
};

/* The snowboard (MINI/SNOBO.BIN): its loop's call that draws the queue of
 * objects, before which the view and the queue are kept, and its present's
 * VSync, where the pictures between its ticks are built
 * (ff7/mg_snow.c) */
static const patch_manager_write_t scus94163_snowboard_writes[] = {
   {0x800A04FCu, MG_SB_EXEC,  0x0C02ABA6u},
   {0x800A1710u, MG_SB_VSYNC, 0x0C00F3B7u}
};

/* Fort Condor (MINI/CONDOR.BIN): the call of the routine that draws every
 * screen, before which the words it draws from are kept, and its
 * present's VSync(0), where the pictures between its ticks are built
 * (ff7/mg_condor.c) */
static const patch_manager_write_t scus94163_condor_writes[] = {
   {0x800B7EA0u, MG_CD_EXEC,  0x0C02E59Au},
   {0x800B7978u, MG_CD_VSYNC, 0x0C00F3B7u}
};

/* The roller coaster (MINI/JET.BIN): its present's VSync(0), where the
 * pictures between are built, and the draws its pictures are built
 * again from: the things' two (0x800a0874, 0x800a0d78) and the beams'
 * (0x800a3e58) */
static const patch_manager_write_t scus94163_coaster_writes[] = {
   {0x800A0770u, MG_JT_VSYNC,  0x0C00F3B7u},
   {0x800A6A94u, MG_JT_DRAW_A, 0x0C02821Du},
   {0x800A6AB4u, MG_JT_DRAW_B, 0x0C02835Eu},
   {0x800A4728u, MG_JT_BEAMS,  0x0C028F96u}
};

/* The submarine (MINI/SUBMAR.BIN): the first call of its drawing part,
 * where what the drawing reads is kept, and its loop's VSync(2), where the
 * pictures between are built */
static const patch_manager_write_t scus94163_submarine_writes[] = {
   {0x800A06C4u, MG_SM_KEEP,  0x0C0286FAu},
   {0x800A0B3Cu, MG_SM_VSYNC, 0x0C00F3B7u}
};

/* The world map (WORLD.BIN): its tick's wait, where the pictures between
 * its ticks are built from the places, the camera and the bones the tick
 * left (ff7/wm_build.c), and its models' draw, whose bones are kept
 * as each build makes them. In their own part of patch memory, put in with
 * the module's words */
#include "ff7/wm_code.h"
#define WM_WAIT  JAL(WM_CODE + 0x00)
#define WM_MODEL JAL(WM_CODE + 0x18)
#define WM_PUTDRAW JAL(WM_CODE + 0x08)
#define WM_PUTDISP JAL(WM_CODE + 0x10)
static const patch_manager_write_t scus94163_world_writes[] = {
   {0x800A1664u, WM_WAIT,  0x0C00F3B7u},
   {0x800A167Cu, WM_PUTDRAW, 0x0C0110ECu},
   {0x800A168Cu, WM_PUTDISP, 0x0C01112Bu},
   {0x800B6218u, WM_MODEL, 0x0C03022Au}

};

/* The Real type on the world map (ff7/wm_fps.S): the world's logic steps
 * by the fields of a tick, 2, stored where the world is entered; with
 * that type 1 is, a tick a field long, and the wait's code sets the
 * running game's by these words */
static const patch_manager_write_t scus94163_world_real_writes[] = {
   {0x800A1180u, 0x34020001u, 0x3C018011u},
   {0x800A1184u, 0x3C018011u, 0xAC22650Cu},
   {0x800A1188u, 0xAC22650Cu, 0x34020001u},
   /* the ticks walked are counted, and an encounter rolled for, every
    * second tick of a field */
   {0x800A4CA4u, JAL(WM_CODE + 0x20), 0x0C02E0CBu}
};

/* The same on a PAL disc (SCES-00867, 10867, 20867) for the motorcycle, the chocobo
 * race and Fort Condor: the modules' code is the same (the first two have 5
 * words more from one place on, which the guest's addresses follow), the jal words the sites held
 * are the PAL executable's own (its kernel is 0x134 bytes lower) */
static const patch_manager_write_t scus94163_pal_gbike_writes[] = {
   {0x800A0278u, MG_GB_LAST,  0x0C02ADD3u},
   {0x800A0288u, MG_GB_VSYNC, 0x0C00F36Au},
   {0x800A97FCu, MG_GB_PART1, 0x0C028AB7u},
   {0x800A9C48u, MG_GB_PART2, 0x0C028AB7u},
   {0x800A9DDCu, MG_GB_PART3, 0x0C028AB7u},
   {0x800B05A8u, MG_GB_PART4, 0x0C028AB7u},
   {0x800AFE60u, MG_GB_MODEL, 0x0C02C4B1u}
};

static const patch_manager_write_t scus94163_pal_chocobo_writes[] = {
   {0x800A0C80u, MG_CH_WAIT,   0x0C00F36Au},
   {0x800A07F0u, MG_CH_BONES1, 0x0C02BC4Cu},
   {0x800A0824u, MG_CH_BONES2, 0x0C02BC4Cu},
   {0x800A14A0u, MG_CH_BONES3, 0x0C02BC4Cu}
};

static const patch_manager_write_t scus94163_pal_condor_writes[] = {
   {0x800B7EA0u, MG_CD_EXEC,  0x0C02E59Au},
   {0x800B7978u, MG_CD_VSYNC, 0x0C00F36Au}
};

/* JET.BIN on a PAL disc: the same places, its data 24 bytes further on */
static const patch_manager_write_t scus94163_pal_coaster_writes[] = {
   {0x800A0770u, MG_JT_VSYNC,  0x0C00F36Au},
   {0x800A6A94u, MG_JT_DRAW_A, 0x0C02821Du},
   {0x800A6AB4u, MG_JT_DRAW_B, 0x0C02835Eu},
   {0x800A4728u, MG_JT_BEAMS,  0x0C028F96u}
};

/* SUBMAR.BIN on a PAL disc: the same places, what they call 20 bytes
 * further on */
static const patch_manager_write_t scus94163_pal_submarine_writes[] = {
   {0x800A06C4u, MG_SM_KEEP,  0x0C0286FFu},
   {0x800A0B3Cu, MG_SM_VSYNC, 0x0C00F36Au}
};

static const patch_manager_write_t scus94163_pal_snowboard_writes[] = {
   {0x800A04FCu, MG_SB_EXEC,  0x0C02995Eu},
   {0x800A1718u, MG_SB_VSYNC, 0x0C00F36Au}
};

/* The way out of a scene and off the world map: the vertical blank
 * callback's step of the fade, in the program that stays (ff7/ff_blank.c),
 * of each release */
static const patch_manager_write_t scus94163_fade_writes[] = {
   {0x800114BCu, FF_FADE_OUT, 0x0C004E00u}
};
static const patch_manager_write_t scus94163_pal_fade_writes[] = {
   {0x800114BCu, FF_FADE_OUT, 0x0C004E07u}
};
static const patch_manager_write_t slps01057_fade_writes[] = {
   {0x800114BCu, FF_FADE_OUT, 0x0C004DF7u}
};
static const patch_manager_write_t slps00700_fade_writes[] = {
   {0x800114BCu, FF_FADE_OUT, 0x0C004DD4u}
};

/* The menus: the calls that turn the display to the picture drawn last. In
 * the kernel the results' after a fight (the vertical blank's) and the main
 * menu's; and in the modules of the shop, the names, the save screen (two)
 * and the party, each a group of its own */
static const patch_manager_write_t scus94163_kernel_menu_writes[] = {
   {0x80022B94u, FF_MENU, 0x0C01112Bu}, {0x80024CE8u, FF_MENU, 0x0C01112Bu}
};
static const patch_manager_write_t scus94163_shop_menu_writes[] = {
   {0x801D421Cu, FF_MENU, 0x0C01112Bu}
};
static const patch_manager_write_t scus94163_name_menu_writes[] = {
   {0x801D1420u, FF_MENU, 0x0C01112Bu}
};
static const patch_manager_write_t scus94163_save_menu_writes[] = {
   {0x801D1880u, FF_MENU, 0x0C01112Bu}, {0x801D4DC8u, FF_MENU, 0x0C01112Bu}
};
static const patch_manager_write_t scus94163_form_menu_writes[] = {
   {0x801D1BE8u, FF_MENU, 0x0C01112Bu}
};
static const patch_manager_write_t scus94163_pal_kernel_menu_writes[] = {
   {0x80022BBCu, FF_MENU, 0x0C0110DEu}, {0x80024D10u, FF_MENU, 0x0C0110DEu}
};
static const patch_manager_write_t scus94163_pal_shop_menu_writes[] = {
   {0x801D4228u, FF_MENU, 0x0C0110DEu}
};
static const patch_manager_write_t scus94163_pal_name_menu_writes[] = {
   {0x801D1420u, FF_MENU, 0x0C0110DEu}
};
static const patch_manager_write_t scus94163_pal_save_menu_writes[] = {
   {0x801D1880u, FF_MENU, 0x0C0110DEu}, {0x801D4DC8u, FF_MENU, 0x0C0110DEu}
};
static const patch_manager_write_t scus94163_pal_form_menu_writes[] = {
   {0x801D1BE8u, FF_MENU, 0x0C0110DEu}
};
static const patch_manager_write_t slps01057_kernel_menu_writes[] = {
   {0x80022B64u, FF_MENU, 0x0C0110B9u}, {0x80024C94u, FF_MENU, 0x0C0110B9u}
};
static const patch_manager_write_t slps01057_shop_menu_writes[] = {
   {0x801D402Cu, FF_MENU, 0x0C0110B9u}
};
static const patch_manager_write_t slps01057_name_menu_writes[] = {
   {0x801D13E8u, FF_MENU, 0x0C0110B9u}
};
static const patch_manager_write_t slps01057_save_menu_writes[] = {
   {0x801D18D8u, FF_MENU, 0x0C0110B9u}, {0x801D4F5Cu, FF_MENU, 0x0C0110B9u}
};
static const patch_manager_write_t slps01057_form_menu_writes[] = {
   {0x801D1B84u, FF_MENU, 0x0C0110B9u}
};
static const patch_manager_write_t slps00700_kernel_menu_writes[] = {
   {0x80022A14u, FF_MENU, 0x0C011093u}, {0x80024B44u, FF_MENU, 0x0C011093u}
};
static const patch_manager_write_t slps00700_shop_menu_writes[] = {
   {0x801D402Cu, FF_MENU, 0x0C011093u}
};
static const patch_manager_write_t slps00700_name_menu_writes[] = {
   {0x801D13E8u, FF_MENU, 0x0C011093u}
};
static const patch_manager_write_t slps00700_save_menu_writes[] = {
   {0x801D172Cu, FF_MENU, 0x0C011093u}, {0x801D4BE4u, FF_MENU, 0x0C011093u}
};
static const patch_manager_write_t slps00700_form_menu_writes[] = {
   {0x801D1B84u, FF_MENU, 0x0C011093u}
};
/* The opening's credits (ENDING.X): their loop's turn of the display, and its
 * call that has the next list drawn */
static const patch_manager_write_t scus94163_credits_writes[] = {
   {0x800A2790u, FF_MENU, 0x0C01112Bu}, {0x800A06E8u, FF_LIST, 0x0C0110CFu},
   {0x800A1DE4u, FF_LIST, 0x0C0110CFu}
};
static const patch_manager_write_t scus94163_pal_credits_writes[] = {
   {0x800A2B6Cu, FF_MENU, 0x0C0110DEu}, {0x800A0AB0u, FF_LIST, 0x0C011082u},
   {0x800A21ACu, FF_LIST, 0x0C011082u}
};
static const patch_manager_write_t slps01057_credits_writes[] = {
   {0x800A22C8u, FF_MENU, 0x0C0110B9u}, {0x800A0224u, FF_LIST, 0x0C01105Du},
   {0x800A191Cu, FF_LIST, 0x0C01105Du}
};
static const patch_manager_write_t slps00700_credits_writes[] = {
   {0x800A1C38u, FF_MENU, 0x0C011093u}, {0x800A0224u, FF_LIST, 0x0C011037u}
};
/* The swirl into a fight: the first two words of the callback's part of it,
 * likewise (Fast I/O has the call of it) */
static const patch_manager_write_t scus94163_swirl_writes[] = {
   {0x800140A4u, FF_SWIRL_ON, 0x3C02801Au}, {0x800140A8u, 0u, 0x8C42DAA0u}
};
static const patch_manager_write_t scus94163_pal_swirl_writes[] = {
   {0x800140C0u, FF_SWIRL_ON, 0x3C02801Au}, {0x800140C4u, 0u, 0x8C42DAA0u}
};
static const patch_manager_write_t slps01057_swirl_writes[] = {
   {0x80014080u, FF_SWIRL_ON, 0x3C02801Au}, {0x80014084u, 0u, 0x8C42DAA0u}
};
static const patch_manager_write_t slps00700_swirl_writes[] = {
   {0x80013FF4u, FF_SWIRL_ON, 0x3C02801Au}, {0x80013FF8u, 0u, 0x8C42DAA0u}
};

static const patch_manager_group_t scus94163_fps_groups[] = {
   {scus94163_build_writes, COUNT(scus94163_build_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_fade_writes, COUNT(scus94163_fade_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_swirl_writes, COUNT(scus94163_swirl_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_kernel_menu_writes, COUNT(scus94163_kernel_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_shop_menu_writes, COUNT(scus94163_shop_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_name_menu_writes, COUNT(scus94163_name_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_save_menu_writes, COUNT(scus94163_save_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_form_menu_writes, COUNT(scus94163_form_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_credits_writes, COUNT(scus94163_credits_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_battle_writes, COUNT(scus94163_battle_writes), {0u, 0u},
      bt_fps_code, BT_FPS_CODE, COUNT(bt_fps_code)},
   {scus94163_gbike_writes, COUNT(scus94163_gbike_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_chocobo_writes, COUNT(scus94163_chocobo_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_snowboard_writes, COUNT(scus94163_snowboard_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_condor_writes, COUNT(scus94163_condor_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_coaster_writes, COUNT(scus94163_coaster_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_submarine_writes, COUNT(scus94163_submarine_writes), {0u, 0u},
      mg_code, MG_CODE, COUNT(mg_code)},
   {scus94163_world_writes, COUNT(scus94163_world_writes), {0u, 0u},
      wm_code, WM_CODE, COUNT(wm_code)},
   {scus94163_real_writes, COUNT(scus94163_real_writes), {0u, 0u},
      NULL, 0, 0, 1, FF_REAL_CPU},
   {scus94163_world_real_writes, COUNT(scus94163_world_real_writes),
      {0u, 0u}, wm_code, WM_CODE, COUNT(wm_code), 1, FF_REAL_CPU}
};
#define FF_GROUPS scus94163_fps_groups, COUNT(scus94163_fps_groups)

/* The field on a PAL disc: the field module's code is at the same
 * addresses as the NTSC-U one's, and these words the same but for the
 * kernel's LoadImage (jal 0x80043ecc), which is elsewhere; the code is
 * ff_fps_pal_code, the field's built with a PAL disc's addresses
 * (ff7/ff_addr.h) */
static const patch_manager_write_t scus94163_pal_build_writes[] = {
   {0x800A297Cu, FF_LOGIC, 0x0C02A0C1u},
   {0x800AAFB8u, FF_MODEL, 0x0C02B88Fu}, {0x800AAFE8u, FF_MODEL, 0x0C02B88Fu},
   {0x800B1D38u, FF_LOAD, 0x0C010FB3u}, {0x800B1D88u, FF_LOAD, 0x0C010FB3u},
   {0x800B1E04u, FF_LOAD, 0x0C010FB3u},
   {0x800AC8B8u, FF_LOAD, 0x0C010FB3u}, {0x800AD824u, FF_LOAD, 0x0C010FB3u},
   {0x800ADA6Cu, FF_LOAD, 0x0C010FB3u}, {0x800CDACCu, FF_LOAD, 0x0C010FB3u},
   {0x800CDBD4u, FF_LOAD, 0x0C010FB3u}
};

/* The battle on a PAL disc: the battle module's code is at the same
 * addresses, and these words the same but for the kernel's VSync (jal
 * 0x8003CDA8) and RotMatrix (jal 0x8003C0E8); the code is
 * bt_fps_pal_code (ff7/ff_addr.h) */
static const patch_manager_write_t scus94163_pal_battle_writes[] = {
   {0x800D8AA0u, BT_WAIT,     0x0C00F36Au},
   {0x800B8440u, BT_STAGE,    0x0C02E55Au},
   {0x800BA460u, BT_ACTOR_P,  0x0C02E966u}, {0x800BA530u, BT_ACTOR_E, 0x0C02E966u},
   {0x800BA490u, BT_SHADOW_P, 0x0C02EC0Cu}, {0x800BA558u, BT_SHADOW_E, 0x0C02EC0Cu},
   {0x800BA114u, BT_POST_STAGE,  0x03E00008u},
   {0x800BACE4u, BT_POST_ACTOR,  0x03E00008u},
   {0x800BB2A0u, BT_POST_SHADOW, 0x03E00008u},
   {0x800BA758u, BT_ROT_ROOT, 0x0C00F03Au}, {0x800BA7E4u, BT_ROT_BONE, 0x0C00F03Au},
   {0x800BABE0u, BT_ROT_BONE, 0x0C00F03Au}, {0x800BAC30u, BT_ROT_BONE, 0x0C00F03Au},
   {0x800BB794u, BT_ROT_BONE, 0x0C00F03Au}, {0x800C1430u, BT_ROT_BONE, 0x0C00F03Au},
   {0x800BB10Cu, BT_ROT_BONE, 0x0C00F03Au},
   {0x800D32ACu, BT_POST_EMIT, 0x03E00008u},
   {0x800D2AACu, BT_EMIT,      0x3C01800Du},
};

/* The world map on a PAL disc: WORLD.BIN is 12 bytes shorter before its
 * wait and 60 from its model draw on (ff7/ff_addr.h); the jal words are
 * the PAL executable's and module's own */
static const patch_manager_write_t scus94163_pal_world_writes[] = {
   {0x800A1658u, WM_WAIT,    0x0C00F36Au},
   {0x800A1670u, WM_PUTDRAW, 0x0C01109Fu},
   {0x800A1680u, WM_PUTDISP, 0x0C0110DEu},
   {0x800B61DCu, WM_MODEL,   0x0C03021Bu}
};

/* The Real type of this release: the same calls, the same store */
static const patch_manager_write_t scus94163_pal_real_writes[] = {
   {0x800A2A68u, FF_RL_WAIT,   0x0C00F36Au},
   {0x800A26B4u, FF_RL_SCRIPT, 0x0C02E997u},
   {0x800A26CCu, FF_RL_PAD,    0x0C02910Cu},
   {0x800A26D4u, FF_RL_496C,   0x0C02925Bu},
   {0x800A26DCu, FF_RL_424C,   0x0C029093u},
   {0x800A26E4u, FF_RL_424C,   0x0C029093u},
   {0x800A26ECu, FF_RL_4BEC,   0x0C0292FBu},
   {0x800A271Cu, FF_RL_14D8,   0x0C028536u},
   {0x800A2948u, FF_RL_PASS,   0x0C029969u}
};
static const patch_manager_write_t scus94163_pal_world_real_writes[] = {
   {0x800A1174u, 0x34020001u, 0x3C018011u},
   {0x800A1178u, 0x3C018011u, 0xAC2264D0u},
   {0x800A117Cu, 0xAC2264D0u, 0x34020001u},
   {0x800A4C98u, JAL(WM_CODE + 0x20), 0x0C02E0BCu}
};

static const patch_manager_group_t scus94163_pal_fps_groups[] = {
   {scus94163_pal_gbike_writes, COUNT(scus94163_pal_gbike_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_chocobo_writes, COUNT(scus94163_pal_chocobo_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_snowboard_writes, COUNT(scus94163_pal_snowboard_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_condor_writes, COUNT(scus94163_pal_condor_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_coaster_writes, COUNT(scus94163_pal_coaster_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_submarine_writes, COUNT(scus94163_pal_submarine_writes),
      {0u, 0u}, mg_code_pal, MG_CODE, COUNT(mg_code_pal)},
   {scus94163_pal_build_writes, COUNT(scus94163_pal_build_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_pal_fade_writes, COUNT(scus94163_pal_fade_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_pal_swirl_writes, COUNT(scus94163_pal_swirl_writes), {0u, 0u},
      NULL, 0, 0},
   {scus94163_pal_kernel_menu_writes, COUNT(scus94163_pal_kernel_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_shop_menu_writes, COUNT(scus94163_pal_shop_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_name_menu_writes, COUNT(scus94163_pal_name_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_save_menu_writes, COUNT(scus94163_pal_save_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_form_menu_writes, COUNT(scus94163_pal_form_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_credits_writes, COUNT(scus94163_pal_credits_writes),
      {0u, 0u}, NULL, 0, 0},
   {scus94163_pal_battle_writes, COUNT(scus94163_pal_battle_writes),
      {0u, 0u}, bt_fps_pal_code, BT_FPS_CODE, COUNT(bt_fps_pal_code)},
   {scus94163_pal_world_writes, COUNT(scus94163_pal_world_writes), {0u, 0u},
      wm_pal_code, WM_CODE, COUNT(wm_pal_code)},
   {scus94163_pal_real_writes, COUNT(scus94163_pal_real_writes), {0u, 0u},
      NULL, 0, 0, 1, FF_REAL_CPU_PAL},
   {scus94163_pal_world_real_writes, COUNT(scus94163_pal_world_real_writes),
      {0u, 0u}, wm_pal_code, WM_CODE, COUNT(wm_pal_code), 1, FF_REAL_CPU_PAL}
};


/* The International release (SLPS-01057): the field module's code and
 * data are 3244 bytes lower than the American one's, the battle module's
 * code at the same addresses but for its end, its data 0x3FC higher, the
 * world map's 48 bytes lower from 0x800A8280; the jal words are the
 * release's own (ff7/README.md 12.3, ff7/ff_addr.h) */
/* The original Japanese release (SLPS-00700): the field module's code
 * 156 bytes lower around its loop and 1260 from its model draw on, the
 * battle module's 3D build 1952 bytes further on and its wait 980, the
 * world map's model draw 316 lower; the jal words the release's own
 * (ff7/README.md 12.5, ff7/ff_addr.h) */
static const patch_manager_write_t slps00700_build_writes[] = {
   {0x800A2914u, FF_LOGIC, 0x0C02A09Au},
   {0x800AAF1Cu, FF_MODEL, 0x0C02B754u}, {0x800AAF4Cu, FF_MODEL, 0x0C02B754u},
   {0x800B184Cu, FF_LOAD, 0x0C010F68u}, {0x800B189Cu, FF_LOAD, 0x0C010F68u},
   {0x800B1918u, FF_LOAD, 0x0C010F68u},
   {0x800AC3CCu, FF_LOAD, 0x0C010F68u}, {0x800AD338u, FF_LOAD, 0x0C010F68u},
   {0x800AD580u, FF_LOAD, 0x0C010F68u}, {0x800CD5E0u, FF_LOAD, 0x0C010F68u},
   {0x800CD6E8u, FF_LOAD, 0x0C010F68u}
};
static const patch_manager_write_t slps00700_battle_writes[] = {
   {0x800D8E74u, BT_WAIT,     0x0C00F323u},
   {0x800B8BE0u, BT_STAGE,    0x0C02E742u},
   {0x800BAC00u, BT_ACTOR_P,  0x0C02EB4Eu}, {0x800BACD0u, BT_ACTOR_E, 0x0C02EB4Eu},
   {0x800BAC30u, BT_SHADOW_P, 0x0C02EDF4u}, {0x800BACF8u, BT_SHADOW_E, 0x0C02EDF4u},
   {0x800BA8B4u, BT_POST_STAGE,  0x03E00008u},
   {0x800BB484u, BT_POST_ACTOR,  0x03E00008u},
   {0x800BBA40u, BT_POST_SHADOW, 0x03E00008u},
   {0x800BAEF8u, BT_ROT_ROOT, 0x0C00EFF3u}, {0x800BAF84u, BT_ROT_BONE, 0x0C00EFF3u},
   {0x800BB380u, BT_ROT_BONE, 0x0C00EFF3u}, {0x800BB3D0u, BT_ROT_BONE, 0x0C00EFF3u},
   {0x800BBF34u, BT_ROT_BONE, 0x0C00EFF3u}, {0x800C1BC8u, BT_ROT_BONE, 0x0C00EFF3u},
   {0x800BB8ACu, BT_ROT_BONE, 0x0C00EFF3u},
   {0x800D3688u, BT_POST_EMIT, 0x03E00008u},
   {0x800D2E88u, BT_EMIT,      0x3C01800Du},
};
static const patch_manager_write_t slps00700_world_writes[] = {
   {0x800A1660u, WM_WAIT,    0x0C00F323u},
   {0x800A1678u, WM_PUTDRAW, 0x0C011054u},
   {0x800A1688u, WM_PUTDISP, 0x0C011093u},
   {0x800B60DCu, WM_MODEL,   0x0C02FFBAu}
};
/* Its minigames, on disc 2 (the .BIN files in FIELD): the motorcycle
 * where the American one is, the snowboard's code there but for words
 * either way (its data 0x2BCC on), Fort Condor 180 bytes lower, the
 * coaster where the American one is up to 0x800A7088 (ff7/mg_*.c); the
 * jal words the release's own, the code mg_code_jp (ff7/mg_addr.h); the
 * chocobo race's routines each where the race's own calls of it go; the
 * submarine (FIELD/SUBMAR.BIN) its code laid out apart and its data
 * moved by part (ff7/mg_sub.c) */
static const patch_manager_write_t slps00700_gbike_writes[] = {
   {0x800A0278u, MG_GB_LAST,  0x0C02ADCEu},
   {0x800A0288u, MG_GB_VSYNC, 0x0C00F323u},
   {0x800A97E8u, MG_GB_PART1, 0x0C028AB7u},
   {0x800A9C34u, MG_GB_PART2, 0x0C028AB7u},
   {0x800A9DC8u, MG_GB_PART3, 0x0C028AB7u},
   {0x800B0594u, MG_GB_PART4, 0x0C028AB7u},
   {0x800AFE4Cu, MG_GB_MODEL, 0x0C02C4ACu}
};
static const patch_manager_write_t slps00700_chocobo_writes[] = {
   {0x800A0C84u, MG_CH_WAIT,   0x0C00F323u},
   {0x800A07F0u, MG_CH_BONES1, 0x0C02BC5Bu},
   {0x800A0824u, MG_CH_BONES2, 0x0C02BC5Bu},
   {0x800A14A4u, MG_CH_BONES3, 0x0C02BC5Bu}
};
static const patch_manager_write_t slps00700_snowboard_writes[] = {
   {0x800A04FCu, MG_SB_EXEC,  0x0C02ABA3u},
   {0x800A1710u, MG_SB_VSYNC, 0x0C00F323u}
};
static const patch_manager_write_t slps00700_condor_writes[] = {
   {0x800B7DECu, MG_CD_EXEC,  0x0C02E56Du},
   {0x800B78C4u, MG_CD_VSYNC, 0x0C00F323u}
};
static const patch_manager_write_t slps00700_coaster_writes[] = {
   {0x800A0770u, MG_JT_VSYNC,  0x0C00F323u},
   {0x800A6A94u, MG_JT_DRAW_A, 0x0C02821Du},
   {0x800A6AB4u, MG_JT_DRAW_B, 0x0C02835Eu},
   {0x800A4728u, MG_JT_BEAMS,  0x0C028F96u}
};
static const patch_manager_write_t slps00700_submarine_writes[] = {
   {0x800A0684u, MG_SM_KEEP,  0x0C0286F0u},
   {0x800A0AF4u, MG_SM_VSYNC, 0x0C00F323u}
};
/* The Real type of this release: the same calls, the same store */
static const patch_manager_write_t slps00700_real_writes[] = {
   {0x800A29E4u, FF_RL_WAIT,   0x0C00F323u},
   {0x800A264Cu, FF_RL_SCRIPT, 0x0C02E85Cu},
   {0x800A2664u, FF_RL_PAD,    0x0C0290EBu},
   {0x800A266Cu, FF_RL_496C,   0x0C02923Au},
   {0x800A2674u, FF_RL_424C,   0x0C029072u},
   {0x800A267Cu, FF_RL_424C,   0x0C029072u},
   {0x800A2684u, FF_RL_4BEC,   0x0C0292DAu},
   {0x800A26B4u, FF_RL_14D8,   0x0C028528u},
   {0x800A28E0u, FF_RL_PASS,   0x0C029942u}
};
static const patch_manager_write_t slps00700_world_real_writes[] = {
   {0x800A117Cu, 0x34020001u, 0x3C018011u},
   {0x800A1180u, 0x3C018011u, 0xAC226348u},
   {0x800A1184u, 0xAC226348u, 0x34020001u},
   {0x800A4C98u, JAL(WM_CODE + 0x20), 0x0C02E059u}
};

static const patch_manager_group_t slps00700_fps_groups[] = {
   {slps00700_gbike_writes, COUNT(slps00700_gbike_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_chocobo_writes, COUNT(slps00700_chocobo_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_snowboard_writes, COUNT(slps00700_snowboard_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_condor_writes, COUNT(slps00700_condor_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_coaster_writes, COUNT(slps00700_coaster_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_submarine_writes, COUNT(slps00700_submarine_writes), {0u, 0u},
      mg_code_jp, MG_CODE, COUNT(mg_code_jp)},
   {slps00700_build_writes, COUNT(slps00700_build_writes), {0u, 0u},
      NULL, 0, 0},
   {slps00700_fade_writes, COUNT(slps00700_fade_writes), {0u, 0u},
      NULL, 0, 0},
   {slps00700_swirl_writes, COUNT(slps00700_swirl_writes), {0u, 0u},
      NULL, 0, 0},
   {slps00700_kernel_menu_writes, COUNT(slps00700_kernel_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_shop_menu_writes, COUNT(slps00700_shop_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_name_menu_writes, COUNT(slps00700_name_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_save_menu_writes, COUNT(slps00700_save_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_form_menu_writes, COUNT(slps00700_form_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_credits_writes, COUNT(slps00700_credits_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps00700_battle_writes, COUNT(slps00700_battle_writes),
      {0u, 0u}, bt_fps_jp_code, BT_FPS_CODE, COUNT(bt_fps_jp_code)},
   {slps00700_world_writes, COUNT(slps00700_world_writes), {0u, 0u},
      wm_jp_code, WM_CODE, COUNT(wm_jp_code)},
   {slps00700_real_writes, COUNT(slps00700_real_writes), {0u, 0u},
      NULL, 0, 0, 1, FF_REAL_CPU},
   {slps00700_world_real_writes, COUNT(slps00700_world_real_writes),
      {0u, 0u}, wm_jp_code, WM_CODE, COUNT(wm_jp_code), 1, FF_REAL_CPU}
};

static const patch_manager_write_t slps01057_build_writes[] = {
   {0x800A1CD0u, FF_LOGIC, 0x0C029D96u},
   {0x800AA30Cu, FF_MODEL, 0x0C02B564u}, {0x800AA33Cu, FF_MODEL, 0x0C02B564u},
   {0x800B108Cu, FF_LOAD, 0x0C010F8Eu}, {0x800B10DCu, FF_LOAD, 0x0C010F8Eu},
   {0x800B1158u, FF_LOAD, 0x0C010F8Eu},
   {0x800ABC0Cu, FF_LOAD, 0x0C010F8Eu}, {0x800ACB78u, FF_LOAD, 0x0C010F8Eu},
   {0x800ACDC0u, FF_LOAD, 0x0C010F8Eu}, {0x800C77B0u, FF_LOAD, 0x0C010F8Eu},
   {0x800C7898u, FF_LOAD, 0x0C010F8Eu}
};
static const patch_manager_write_t slps01057_battle_writes[] = {
   {0x800D8A98u, BT_WAIT,     0x0C00F345u},
   {0x800B8440u, BT_STAGE,    0x0C02E55Au},
   {0x800BA460u, BT_ACTOR_P,  0x0C02E966u}, {0x800BA530u, BT_ACTOR_E, 0x0C02E966u},
   {0x800BA490u, BT_SHADOW_P, 0x0C02EC0Cu}, {0x800BA558u, BT_SHADOW_E, 0x0C02EC0Cu},
   {0x800BA114u, BT_POST_STAGE,  0x03E00008u},
   {0x800BACE4u, BT_POST_ACTOR,  0x03E00008u},
   {0x800BB2A0u, BT_POST_SHADOW, 0x03E00008u},
   {0x800BA758u, BT_ROT_ROOT, 0x0C00F015u}, {0x800BA7E4u, BT_ROT_BONE, 0x0C00F015u},
   {0x800BABE0u, BT_ROT_BONE, 0x0C00F015u}, {0x800BAC30u, BT_ROT_BONE, 0x0C00F015u},
   {0x800BB794u, BT_ROT_BONE, 0x0C00F015u}, {0x800C1430u, BT_ROT_BONE, 0x0C00F015u},
   {0x800BB10Cu, BT_ROT_BONE, 0x0C00F015u},
   {0x800D32ACu, BT_POST_EMIT, 0x03E00008u},
   {0x800D2AACu, BT_EMIT,      0x3C01800Du},
};
static const patch_manager_write_t slps01057_world_writes[] = {
   {0x800A1664u, WM_WAIT,    0x0C00F345u},
   {0x800A167Cu, WM_PUTDRAW, 0x0C01107Au},
   {0x800A168Cu, WM_PUTDISP, 0x0C0110B9u},
   {0x800B61E8u, WM_MODEL,   0x0C03021Eu}
};
/* The minigames on the International release: the modules' code and
 * data where the American ones have them but for the chocobo race's
 * (0x9B8 more from its bones' setter on, ff7/mg_choco.c), the jal words
 * the release's own; the code is mg_code_int (ff7/mg_addr.h) */
static const patch_manager_write_t slps01057_gbike_writes[] = {
   {0x800A0278u, MG_GB_LAST,  0x0C02ADCEu},
   {0x800A0288u, MG_GB_VSYNC, 0x0C00F345u},
   {0x800A97E8u, MG_GB_PART1, 0x0C028AB7u},
   {0x800A9C34u, MG_GB_PART2, 0x0C028AB7u},
   {0x800A9DC8u, MG_GB_PART3, 0x0C028AB7u},
   {0x800B0594u, MG_GB_PART4, 0x0C028AB7u},
   {0x800AFE4Cu, MG_GB_MODEL, 0x0C02C4ACu}
};
static const patch_manager_write_t slps01057_chocobo_writes[] = {
   {0x800A0C80u, MG_CH_WAIT,   0x0C00F345u},
   {0x800A07F0u, MG_CH_BONES1, 0x0C02BEB5u},
   {0x800A0824u, MG_CH_BONES2, 0x0C02BEB5u},
   {0x800A14A0u, MG_CH_BONES3, 0x0C02BEB5u}
};
static const patch_manager_write_t slps01057_snowboard_writes[] = {
   {0x800A04FCu, MG_SB_EXEC,  0x0C02ABA6u},
   {0x800A1710u, MG_SB_VSYNC, 0x0C00F345u}
};
static const patch_manager_write_t slps01057_condor_writes[] = {
   {0x800B7EA0u, MG_CD_EXEC,  0x0C02E59Au},
   {0x800B7978u, MG_CD_VSYNC, 0x0C00F345u}
};
static const patch_manager_write_t slps01057_coaster_writes[] = {
   {0x800A0770u, MG_JT_VSYNC,  0x0C00F345u},
   {0x800A6A94u, MG_JT_DRAW_A, 0x0C02821Du},
   {0x800A6AB4u, MG_JT_DRAW_B, 0x0C02835Eu},
   {0x800A4728u, MG_JT_BEAMS,  0x0C028F96u}
};
static const patch_manager_write_t slps01057_submarine_writes[] = {
   {0x800A06C4u, MG_SM_KEEP,  0x0C0286FAu},
   {0x800A0B3Cu, MG_SM_VSYNC, 0x0C00F345u}
};
/* The Real type of this release: the same calls, the same store */
static const patch_manager_write_t slps01057_real_writes[] = {
   {0x800A1DBCu, FF_RL_WAIT,   0x0C00F345u},
   {0x800A1A08u, FF_RL_SCRIPT, 0x0C02E66Cu},
   {0x800A1A20u, FF_RL_PAD,    0x0C028DE1u},
   {0x800A1A28u, FF_RL_496C,   0x0C028F30u},
   {0x800A1A30u, FF_RL_424C,   0x0C028D68u},
   {0x800A1A38u, FF_RL_424C,   0x0C028D68u},
   {0x800A1A40u, FF_RL_4BEC,   0x0C028FD0u},
   {0x800A1A70u, FF_RL_14D8,   0x0C02820Bu},
   {0x800A1C9Cu, FF_RL_PASS,   0x0C02963Eu}
};
static const patch_manager_write_t slps01057_world_real_writes[] = {
   {0x800A1180u, 0x34020001u, 0x3C018011u},
   {0x800A1184u, 0x3C018011u, 0xAC2264DCu},
   {0x800A1188u, 0xAC2264DCu, 0x34020001u},
   {0x800A4CA4u, JAL(WM_CODE + 0x20), 0x0C02E0BFu}
};

static const patch_manager_group_t slps01057_fps_groups[] = {
   {slps01057_gbike_writes, COUNT(slps01057_gbike_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_chocobo_writes, COUNT(slps01057_chocobo_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_snowboard_writes, COUNT(slps01057_snowboard_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_condor_writes, COUNT(slps01057_condor_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_coaster_writes, COUNT(slps01057_coaster_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_submarine_writes, COUNT(slps01057_submarine_writes), {0u, 0u},
      mg_code_int, MG_CODE, COUNT(mg_code_int)},
   {slps01057_build_writes, COUNT(slps01057_build_writes), {0u, 0u},
      NULL, 0, 0},
   {slps01057_fade_writes, COUNT(slps01057_fade_writes), {0u, 0u},
      NULL, 0, 0},
   {slps01057_swirl_writes, COUNT(slps01057_swirl_writes), {0u, 0u},
      NULL, 0, 0},
   {slps01057_kernel_menu_writes, COUNT(slps01057_kernel_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_shop_menu_writes, COUNT(slps01057_shop_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_name_menu_writes, COUNT(slps01057_name_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_save_menu_writes, COUNT(slps01057_save_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_form_menu_writes, COUNT(slps01057_form_menu_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_credits_writes, COUNT(slps01057_credits_writes),
      {0u, 0u}, NULL, 0, 0},
   {slps01057_battle_writes, COUNT(slps01057_battle_writes),
      {0u, 0u}, bt_fps_int_code, BT_FPS_CODE, COUNT(bt_fps_int_code)},
   {slps01057_world_writes, COUNT(slps01057_world_writes), {0u, 0u},
      wm_int_code, WM_CODE, COUNT(wm_int_code)},
   {slps01057_real_writes, COUNT(slps01057_real_writes), {0u, 0u},
      NULL, 0, 0, 1, FF_REAL_CPU},
   {slps01057_world_real_writes, COUNT(slps01057_world_real_writes),
      {0u, 0u}, wm_int_code, WM_CODE, COUNT(wm_int_code), 1, FF_REAL_CPU}
};


/* Expansion RAM Enhancements: on a console with 8 MiB, a module the game
 * swaps in is kept unpacked in the RAM past its 2 MiB, and the next swap
 * to it leaves the disc alone and copies what is kept instead of reading
 * the file and unpacking it again. ff7/ff_xram.c is the code and says
 * how. The writes: the first word of the game's read of a file, where a
 * read whose module is kept is left undone, and the first word of its
 * unpack, where what is kept is copied and a module unpacked for the
 * first time is kept. Both are in the kernel, which is read once and
 * stays, and the words they go over name the kernel: no word of the
 * game's is asked about before they are written */
#include "ff7/ff_xram_code.h"

/* addiu $sp, $sp, -0x20 (the read), addiu $sp, $sp, -0x28 (the unpack) */
#define FF_XRAM_READ_OLD   0x27BDFFE0u
#define FF_XRAM_UNPACK_OLD 0x27BDFFD8u

static const patch_manager_write_t scus94163_xram_writes[] = {
   {0x80033E34u, J(FF_XRAM_CODE + 0x00), FF_XRAM_READ_OLD},
   {0x80015CA0u, J(FF_XRAM_CODE + 0x08), FF_XRAM_UNPACK_OLD},
   /* a read that unpacks as it comes: its first step in the loader's
    * table of steps by state (0xB, 0x800347B4), where its sectors come
    * from the image once the game has gone on from posting it. The call
    * in the post that sets its unpacker going (jal 0x80034d2c) goes to
    * the game's own routine by way of the patch's code, so that a state
    * from a core that took the read there has it posted as the game
    * posts it. libcd's jal CdRead and jal CdReadSync in its read of a
    * directory sector */
   {0x8004A660u, FF_XRAM_STEP, 0x800347B4u},
   {0x80033EB8u, JAL(FF_XRAM_POST), 0x0C00D34Bu},
   {0x80040530u, JAL(FF_XRAM_DIRREAD), 0x0C01074Au},
   {0x8004053Cu, JAL(FF_XRAM_DIRSYNC), 0x0C01078Cu},
   /* the same two calls where the kernel reads the one sector of a file
    * it has just looked up, with the file at 0x10 of its stack as libcd
    * has it: at every field's start (0x80034350) and at boot
    * (0x80034F5C) */
   {0x800343ACu, JAL(FF_XRAM_DIRREAD), 0x0C01074Au},
   {0x800343B8u, JAL(FF_XRAM_DIRSYNC), 0x0C01078Cu},
   {0x80034F94u, JAL(FF_XRAM_DIRREAD), 0x0C01074Au},
   {0x80034FA0u, JAL(FF_XRAM_DIRSYNC), 0x0C01078Cu},
   /* the vertical blank's call of a step of the swirl into a battle (jal
    * 0x800140A4), whose steps left are left out once the screen is black
    * and the battle has all it needs */
   {0x800115BCu, JAL(FF_XRAM_SWIRL), 0x0C005029u}
};

/* a PAL disc's kernel has the two of them elsewhere, and its code has
 * the addresses they lead back to */
static const patch_manager_write_t sces00867_xram_writes[] = {
   {0x80033E3Cu, J(FF_XRAM_CODE + 0x00), FF_XRAM_READ_OLD},
   {0x80015CBCu, J(FF_XRAM_CODE + 0x08), FF_XRAM_UNPACK_OLD},
   {0x8004A52Cu, FF_XRAM_STEP, 0x800347A8u},
   {0x80033EBCu, JAL(FF_XRAM_POST), 0x0C00D342u},
   {0x80040424u, JAL(FF_XRAM_DIRREAD), 0x0C010707u},
   {0x80040430u, JAL(FF_XRAM_DIRSYNC), 0x0C010749u},
   {0x800343B0u, JAL(FF_XRAM_DIRREAD), 0x0C010707u},
   {0x800343BCu, JAL(FF_XRAM_DIRSYNC), 0x0C010749u},
   {0x80034F70u, JAL(FF_XRAM_DIRREAD), 0x0C010707u},
   {0x80034F7Cu, JAL(FF_XRAM_DIRSYNC), 0x0C010749u},
   {0x800115BCu, JAL(FF_XRAM_SWIRL), 0x0C005030u}
};

/* the first Japanese release (SLPS-00700, 00701, 00702) and the
 * International one (SLPS-01057, 01058, 01059): the same words where
 * each kernel has them (ff7/README.md 12.2) */
static const patch_manager_write_t slps00700_xram_writes[] = {
   {0x80033C3Cu, J(FF_XRAM_CODE + 0x00), FF_XRAM_READ_OLD},
   {0x80015BF8u, J(FF_XRAM_CODE + 0x08), FF_XRAM_UNPACK_OLD},
   {0x8004A428u, FF_XRAM_STEP, 0x800345BCu},
   {0x80033CC0u, JAL(FF_XRAM_POST), 0x0C00D2CDu},
   {0x800402E0u, JAL(FF_XRAM_DIRREAD), 0x0C0106B6u},
   {0x800402ECu, JAL(FF_XRAM_DIRSYNC), 0x0C0106F8u},
   {0x800341B4u, JAL(FF_XRAM_DIRREAD), 0x0C0106B6u},
   {0x800341C0u, JAL(FF_XRAM_DIRSYNC), 0x0C0106F8u},
   {0x80034D9Cu, JAL(FF_XRAM_DIRREAD), 0x0C0106B6u},
   {0x80034DA8u, JAL(FF_XRAM_DIRSYNC), 0x0C0106F8u},
   {0x800115BCu, JAL(FF_XRAM_SWIRL), 0x0C004FFDu}
};
static const patch_manager_write_t slps01057_xram_writes[] = {
   {0x80033DA8u, J(FF_XRAM_CODE + 0x00), FF_XRAM_READ_OLD},
   {0x80015C7Cu, J(FF_XRAM_CODE + 0x08), FF_XRAM_UNPACK_OLD},
   {0x8004A4B0u, FF_XRAM_STEP, 0x80034714u},
   {0x80033E28u, JAL(FF_XRAM_POST), 0x0C00D31Du},
   {0x80040368u, JAL(FF_XRAM_DIRREAD), 0x0C0106D8u},
   {0x80040374u, JAL(FF_XRAM_DIRSYNC), 0x0C01071Au},
   {0x8003431Cu, JAL(FF_XRAM_DIRREAD), 0x0C0106D8u},
   {0x80034328u, JAL(FF_XRAM_DIRSYNC), 0x0C01071Au},
   {0x80034EDCu, JAL(FF_XRAM_DIRREAD), 0x0C0106D8u},
   {0x80034EE8u, JAL(FF_XRAM_DIRSYNC), 0x0C01071Au},
   {0x800115BCu, JAL(FF_XRAM_SWIRL), 0x0C005020u}
};

/* The battle's last call before it waits for the swirl into it to end
 * (the battle module, BATTLE.X at 0x800A0000, the same in every region:
 * jal 0x800B7FDC), where it says it waits, its files all in */
static const patch_manager_write_t ff_bwait_writes[] = {
   {0x800B3188u, JAL(FF_XRAM_BWAIT), 0x0C02DFF7u}
};
static const patch_manager_group_t ff_fio_groups[] = {
   {ff_bwait_writes, COUNT(ff_bwait_writes), {0u, 0u}, NULL, 0, 0}
};
/* the first Japanese release's BATTLE.X is not the others' */
static const patch_manager_write_t ff_bwait_jp_writes[] = {
   {0x800B3974u, JAL(FF_XRAM_BWAIT), 0x0C02E1DFu}
};
static const patch_manager_group_t ff_fio_jp_groups[] = {
   {ff_bwait_jp_writes, COUNT(ff_bwait_jp_writes), {0u, 0u}, NULL, 0, 0}
};

static const patch_manager_value_t scus94163_xram_values[] = {
   {"auto", "Auto", 0, 0, 0, 0, 0}
};

/* Fast I/O owns the two words of the game: it is what the loading goes
 * through, and the expansion RAM option is the list of what stays in the
 * memory past 2 MiB on top of it (PATCH_MANAGER_ON_WITH_RESIDENT puts
 * the words in for that list with Fast I/O's own setting off) */
#define FF_FASTIO_PATCH(writes, code, groups) \
   { \
      BEETLE_OPT(patch_scus94163_fastio), \
      "Fast I/O", \
      PM_FASTIO_INFO, \
      pm_on_values, \
      writes, \
      code, \
      FF_XRAM_CODE, \
      FF_XRAM_STATE, \
      FF_XRAM_STATE, \
      NULL, \
      0, \
      COUNT(code), \
      FF_XRAM_STATE_WORDS, \
      COUNT(pm_on_values), \
      COUNT(writes), \
      NULL, 0, 0, \
      PATCH_MANAGER_IMAGE_READ | PATCH_MANAGER_RESIDENT_PARAM \
         | PATCH_MANAGER_ON_WITH_RESIDENT, \
      NULL, 0, \
      "enabled", \
      NULL, 0, \
      groups, COUNT(groups) \
   }

#define FF_XRAM_PATCH \
   { \
      BEETLE_OPT(patch_scus94163_xram), \
      "Expansion RAM Enhancements", \
      FF_XRAM_INFO, \
      scus94163_xram_values, \
      NULL, NULL, 0, 0, 0, \
      NULL, 0, 0, 0, \
      COUNT(scus94163_xram_values), \
      0, \
      NULL, 0, 0, \
      PATCH_MANAGER_EXPANSION_RAM, \
      NULL, 0, \
      "auto", \
      NULL, 0, \
      NULL, 0 \
   }

#define FF_XRAM_INFO \
   "With 'Enable 8 MB RAM' on: keeps the parts of the game it swaps " \
   "between in the RAM past the console's own 2 MB, and goes from one " \
   "to another by copying what is kept instead of loading and " \
   "unpacking it again, so a swap starts at once. What is kept is the " \
   "console's own memory, so a savestate holds it and wants this " \
   "setting the same on both sides. Auto is on whenever 8 MB RAM is; " \
   "without it this does nothing."


/* Graphics Enhancements: the world map's land drawn far out by the core
 * (ff7/wm_gfx.c says how). The writes: the call of the land's drawing in
 * the frame's build, the calls that ask how far down the land's bend puts
 * a model, and one in the sky's drawing, once where it ends is known */
#include "ff7/wm_gfx_code.h"

#define WM_GFX_LAND   JAL(WM_GFX_CODE + 0x00)
#define WM_GFX_BENT   JAL(WM_GFX_CODE + 0x08)
#define WM_GFX_EFFECT JAL(WM_GFX_CODE + 0x10)
#define WM_GFX_SKY    JAL(WM_GFX_CODE + 0x18)

static const patch_manager_write_t scus94163_gfx_writes[] = {
   {0x800A82A0u, WM_GFX_LAND,   0x0C029C7Au},
   {0x800AAF0Cu, WM_GFX_BENT,   0x0C02AA3Eu},
   {0x800B0D14u, WM_GFX_EFFECT, 0x0C02AA3Eu},
   {0x800B417Cu, WM_GFX_BENT,   0x0C02AA3Eu},
   {0x800AE6F8u, WM_GFX_SKY,    0x0C028770u}
};
static const patch_manager_write_t sces00867_gfx_writes[] = {
   {0x800A8264u, WM_GFX_LAND,   0x0C029C77u},
   {0x800AAED0u, WM_GFX_BENT,   0x0C02AA2Fu},
   {0x800B0CD8u, WM_GFX_EFFECT, 0x0C02AA2Fu},
   {0x800B4140u, WM_GFX_BENT,   0x0C02AA2Fu},
   {0x800AE6BCu, WM_GFX_SKY,    0x0C02876Du}
};
static const patch_manager_write_t slps01057_gfx_writes[] = {
   {0x800A8270u, WM_GFX_LAND,   0x0C029C7Au},
   {0x800AAEDCu, WM_GFX_BENT,   0x0C02AA32u},
   {0x800B0CE4u, WM_GFX_EFFECT, 0x0C02AA32u},
   {0x800B414Cu, WM_GFX_BENT,   0x0C02AA32u},
   {0x800AE6C8u, WM_GFX_SKY,    0x0C028770u}
};
static const patch_manager_write_t slps00700_gfx_writes[] = {
   {0x800A8294u, WM_GFX_LAND,   0x0C029C77u},
   {0x800AAF00u, WM_GFX_BENT,   0x0C02AA3Bu},
   {0x800B0CE0u, WM_GFX_EFFECT, 0x0C02AA3Bu},
   {0x800B4148u, WM_GFX_BENT,   0x0C02AA3Bu},
   {0x800AE6C4u, WM_GFX_SKY,    0x0C02876Fu}
};
#define FF_GFX_GROUP(serial) \
static const patch_manager_group_t serial##_gfx_groups[] = { \
   {serial##_gfx_writes, COUNT(serial##_gfx_writes), {0u, 0u}, NULL, 0, 0} \
};
FF_GFX_GROUP(scus94163)
FF_GFX_GROUP(sces00867)
FF_GFX_GROUP(slps01057)
FF_GFX_GROUP(slps00700)

#define FF_GFX_PATCH(serial, code, ready) \
   { \
      BEETLE_OPT(patch_scus94163_gfx), \
      "Graphics Enhancements", \
      "Draws the world map's land out to the horizon, several times as " \
      "far as the game does. Needs a disc image, not a disc in a drive.", \
      pm_on_values, \
      NULL, \
      code, \
      WM_GFX_CODE, \
      WM_GFX_STATE, \
      WM_GFX_STATE, \
      NULL, \
      0, \
      COUNT(code), \
      1, \
      COUNT(pm_on_values), \
      0, \
      NULL, 0, 0, \
      0, \
      NULL, 0, \
      NULL, \
      NULL, 0, \
      serial##_gfx_groups, COUNT(serial##_gfx_groups), \
      {ready, 0xFFFFFFFFu} \
   }

/* The code's setting is the presents in two fields. Not 90 yet: at three
 * presents in two fields the game's flip comes in the middle of a present
 * (ff7/FINDINGS.md) */
static const patch_manager_value_t scus94163_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      0, 0, 0, 0, 0, 2},
   {"60",     "60fps",     2, 0,   60000,  0, 0, 0, 0, 0, 2},
   {"90",     "90fps",     3, 0,   90000,  0, 0, 3, 2, 0, 2},
   {"119.65", "119.65fps", 4, 120, 0,      0, 0, 0, 0, 0, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 0, 0, 0, 0, 0, 2},
   {"120",    "120fps",    4, 0,   120000, 0, 0, 0, 0, 0, 2}
};

/* A PAL console's: the rates are the 50 Hz ones (the game's own pace is
 * kept as on the NTSC one, at 25 ticks a second) */
static const patch_manager_value_t scus94163_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      0, 0, 0, 0, 0, 2},
   {"60",     "50fps",           2, 0,   50000,  0, 0, 0, 0, 0, 2},
   {"90",     "75fps",           3, 0,   75000,  0, 0, 3, 2, 0, 2},
   {"119.65", "99.52fps",        4, 120, 0,      0, 0, 0, 0, 0, 2},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 0, 0, 2, 1, 0, 2},
   {"120",    "100fps",          4, 0,   100000, 0, 0, 2, 1, 0, 2}
};

/* Code Optimizations. The waits the interpreter passes the turns of
 * (patch_manager_loop_t): libetc's VSync(), its wait for the count of
 * vertical blanks, given up after its turns; and the battle's and the
 * world map's waits for a halfword an interrupt's callback changes. Each
 * release has them at its own addresses, with its own words */
#define FF_VSYNC_LOOP(printf_, a1, a2, back, vcount) \
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u, \
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048001u, 0x248405A8u, \
   printf_, 0x00000000u, a1, 0x00002021u, 0x34040003u, a2, 0x00002821u, \
   back, 0x00000000u, 0x3C028005u, vcount, 0x00000000u, 0x0044102Au, \
   0x1440FFE8u, 0x00000000u
#define FF_FLAG_LOOP(flag, slot) \
   0x3C028009u, flag, 0x00000000u, 0x1440FFFCu, slot

static const uint32_t scus94163_loop_vsync[] = {
   FF_VSYNC_LOOP(0x0C010B52u, 0x0C010AE8u, 0x0C010AECu, 0x0800F42Cu,
         0x8C421568u)
};
static const uint32_t scus94163_loop_battle[] = {
   FF_FLAG_LOOP(0x94425DD4u, 0x00000000u)
};
static const uint32_t scus94163_loop_world1[] = {
   FF_FLAG_LOOP(0x94425DD4u, 0x3C108011u)
};
static const uint32_t scus94163_loop_world2[] = {
   FF_FLAG_LOOP(0x94425DD4u, 0x3C128013u)
};
static const patch_manager_loop_t scus94163_loops[] = {
   {0x8003D04Cu, scus94163_loop_vsync, COUNT(scus94163_loop_vsync)},
   {0x800B3190u, scus94163_loop_battle, COUNT(scus94163_loop_battle)},
   {0x800A0EA0u, scus94163_loop_world1, COUNT(scus94163_loop_world1)},
   {0x800A0F90u, scus94163_loop_world2, COUNT(scus94163_loop_world2)}
};

static const uint32_t sces00867_loop_vsync[] = {
   FF_VSYNC_LOOP(0x0C010B0Fu, 0x0C010AA5u, 0x0C010AA9u, 0x0800F3DFu,
         0x8C421434u)
};
static const uint32_t sces00867_loop_battle[] = {
   FF_FLAG_LOOP(0x94425CA8u, 0x00000000u)
};
static const uint32_t sces00867_loop_world2[] = {
   FF_FLAG_LOOP(0x94425CA8u, 0x3C128013u)
};
static const patch_manager_loop_t sces00867_loops[] = {
   {0x8003CF18u, sces00867_loop_vsync, COUNT(sces00867_loop_vsync)},
   {0x800B3190u, sces00867_loop_battle, COUNT(sces00867_loop_battle)},
   /* the first world wait's delay slot a nop: the battle's words */
   {0x800A0E90u, sces00867_loop_battle, COUNT(sces00867_loop_battle)},
   {0x800A0F84u, sces00867_loop_world2, COUNT(sces00867_loop_world2)}
};

static const uint32_t slps00700_loop_vsync[] = {
   FF_VSYNC_LOOP(0x0C010ABAu, 0x0C010A50u, 0x0C010A54u, 0x0800F398u,
         0x8C421330u)
};
static const uint32_t slps00700_loop_battle[] = {
   FF_FLAG_LOOP(0x9442456Cu, 0x00000000u)
};
static const uint32_t slps00700_loop_world1[] = {
   FF_FLAG_LOOP(0x9442456Cu, 0x3C108011u)
};
static const uint32_t slps00700_loop_world2[] = {
   FF_FLAG_LOOP(0x9442456Cu, 0x3C128013u)
};
static const patch_manager_loop_t slps00700_loops[] = {
   {0x8003CDFCu, slps00700_loop_vsync, COUNT(slps00700_loop_vsync)},
   {0x800B397Cu, slps00700_loop_battle, COUNT(slps00700_loop_battle)},
   {0x800A0E9Cu, slps00700_loop_world1, COUNT(slps00700_loop_world1)},
   {0x800A0F8Cu, slps00700_loop_world2, COUNT(slps00700_loop_world2)}
};

static const uint32_t slps01057_loop_vsync[] = {
   FF_VSYNC_LOOP(0x0C010AE0u, 0x0C010A76u, 0x0C010A7Au, 0x0800F3BAu,
         0x8C4213B8u)
};
static const uint32_t slps01057_loop_battle[] = {
   FF_FLAG_LOOP(0x9442542Cu, 0x00000000u)
};
static const uint32_t slps01057_loop_world1[] = {
   FF_FLAG_LOOP(0x9442542Cu, 0x3C108011u)
};
static const uint32_t slps01057_loop_world2[] = {
   FF_FLAG_LOOP(0x9442542Cu, 0x3C128013u)
};
static const patch_manager_loop_t slps01057_loops[] = {
   {0x8003CE84u, slps01057_loop_vsync, COUNT(slps01057_loop_vsync)},
   {0x800B3190u, slps01057_loop_battle, COUNT(slps01057_loop_battle)},
   {0x800A0EA0u, slps01057_loop_world1, COUNT(slps01057_loop_world1)},
   {0x800A0F90u, slps01057_loop_world2, COUNT(slps01057_loop_world2)}
};

#define FF_SHARED(name, loops) \
   static const patch_manager_shared_t name##_waits = { \
      loops, COUNT(loops) \
   }; \
   static const patch_manager_shared_t *const name##_shared[] = { \
      &name##_waits \
   };
FF_SHARED(scus94163, scus94163_loops)
FF_SHARED(sces00867, sces00867_loops)
FF_SHARED(slps00700, slps00700_loops)
FF_SHARED(slps01057, slps01057_loops)

#define FF_OPT_PATCH(shared) \
   { \
      BEETLE_OPT(patch_scus94163_opt), \
      "Code Optimizations", \
      CO_INFO_SCUS94163, \
      pm_on_values, \
      NULL, \
      NULL, \
      0, 0, 0, \
      NULL, 0, \
      0, 0, \
      COUNT(pm_on_values), \
      0, \
      NULL, 0, 0, \
      0, NULL, 0, \
      "enabled", \
      shared, \
      COUNT(shared) \
   }

static const patch_manager_patch_t scus94163_patches[] = {
   {
      BEETLE_OPT(patch_scus94163_fps),
      "FPS Unlock",
      "Presents up to 120 fps with the game's own timing kept.",
      scus94163_fps_values,
      NULL,
      ff_fps_code,
      FF_FPS_CODE,
      FF_FPS_STATE,
      FF_FPS_STATE,
      NULL,
      0,
      COUNT(ff_fps_code),
      FF_FPS_STATE_WORDS,
      COUNT(scus94163_fps_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_FPS_TYPE,
      NULL, 0,
      NULL, scus94163_shared, COUNT(scus94163_shared),
      FF_GROUPS,
      FF_KERNEL_READY
   },
   FF_FASTIO_PATCH(scus94163_xram_writes, ff_xram_code, ff_fio_groups),
   FF_XRAM_PATCH,
   FF_OPT_PATCH(scus94163_shared),
   FF_GFX_PATCH(scus94163, wm_gfx_code, 0x80051568u)
};

/* A PAL disc: the same option, for the modules done so far (the roller
 * coaster and the submarine keep the console's own time, as on NTSC-U) */
static const patch_manager_patch_t scus94163_pal_patches[] = {
   {
      BEETLE_OPT(patch_scus94163_fps),
      "FPS Unlock",
      "Presents up to 100 fps with the game's own timing kept.",
      scus94163_fps_values_pal,
      NULL,
      ff_fps_pal_code,
      FF_FPS_CODE,
      FF_FPS_STATE,
      FF_FPS_STATE,
      NULL,
      0,
      COUNT(ff_fps_pal_code),
      FF_FPS_STATE_WORDS,
      COUNT(scus94163_fps_values_pal),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_FPS_TYPE,
      NULL, 0,
      NULL, sces00867_shared, COUNT(sces00867_shared),
      scus94163_pal_fps_groups, COUNT(scus94163_pal_fps_groups),
      {0x80051434u, 0xFFFFFFFFu}
   },
   FF_FASTIO_PATCH(sces00867_xram_writes, ff_xram_pal_code, ff_fio_groups),
   FF_XRAM_PATCH,
   FF_OPT_PATCH(sces00867_shared),
   FF_GFX_PATCH(sces00867, wm_gfx_pal_code, 0x80051434u)
};

/* The Japanese releases: Fast I/O and Expansion RAM Enhancements; FPS
 * Unlock for the field, the battle and the world map, and on the
 * International one for the six minigames (the original's disc 1 has none
 * of them; its discs 2 and 3 have not been read) */
static const patch_manager_patch_t slps00700_patches[] = {
   {
      BEETLE_OPT(patch_scus94163_fps),
      "FPS Unlock",
      "Presents up to 120 fps with the game's own timing kept.",
      scus94163_fps_values,
      NULL,
      ff_fps_jp_code,
      FF_FPS_CODE,
      FF_FPS_STATE,
      FF_FPS_STATE,
      NULL,
      0,
      COUNT(ff_fps_jp_code),
      FF_FPS_STATE_WORDS,
      COUNT(scus94163_fps_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_FPS_TYPE,
      NULL, 0,
      NULL, slps00700_shared, COUNT(slps00700_shared),
      slps00700_fps_groups, COUNT(slps00700_fps_groups),
      {0x80051330u, 0xFFFFFFFFu}
   },
   FF_FASTIO_PATCH(slps00700_xram_writes, ff_xram_jp_code, ff_fio_jp_groups),
   FF_XRAM_PATCH,
   FF_OPT_PATCH(slps00700_shared),
   FF_GFX_PATCH(slps00700, wm_gfx_jp_code, 0x80051330u)
};
static const patch_manager_patch_t slps01057_patches[] = {
   {
      BEETLE_OPT(patch_scus94163_fps),
      "FPS Unlock",
      "Presents up to 120 fps with the game's own timing kept.",
      scus94163_fps_values,
      NULL,
      ff_fps_int_code,
      FF_FPS_CODE,
      FF_FPS_STATE,
      FF_FPS_STATE,
      NULL,
      0,
      COUNT(ff_fps_int_code),
      FF_FPS_STATE_WORDS,
      COUNT(scus94163_fps_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_FPS_TYPE,
      NULL, 0,
      NULL, slps01057_shared, COUNT(slps01057_shared),
      slps01057_fps_groups, COUNT(slps01057_fps_groups),
      {0x800513B8u, 0xFFFFFFFFu}
   },
   FF_FASTIO_PATCH(slps01057_xram_writes, ff_xram_int_code, ff_fio_groups),
   FF_XRAM_PATCH,
   FF_OPT_PATCH(slps01057_shared),
   FF_GFX_PATCH(slps01057, wm_gfx_int_code, 0x800513B8u)
};

/* ---------------------------------------------------------------------- */
/* Wipeout (USA): FPS Unlock.
 *
 * The console's vertical blank at the rate, the game's own pace kept: its
 * wait for the frame's end is for two fields' worth of vertical blanks,
 * its other waits for a field's worth. */
#include "wipeout/wo_fps_code.h"

#define WO_VSYNC    JAL(WO_FPS_CODE + 0x00)
/* the first version's entry (WO_FPS_CODE + 0x08) is wo_flipwait alone:
 * wo_flipwait2 goes before it */
#define WO_FLIPWAIT JAL(WO_FLIPWAIT2)
#define WO_SKIP     JAL(WO_FPS_CODE + 0x10)
/* the first version's entry (WO_FPS_CODE + 0x18) is wo_flip alone:
 * wo_flip2 goes before it */
#define WO_FLIP     JAL(WO_FLIP2)
#define WO_HUDLOGIC JAL(WO_FPS_CODE + 0x20)
#define WO_HUD      JAL(WO_FPS_CODE + 0x28)
#define WO_SETPOS   JAL(WO_FPS_CODE + 0x30)
#define WO_TRACK_IN  JAL(WO_FPS_CODE + 0x38)
#define WO_TRACK_OUT JAL(WO_FPS_CODE + 0x40)
#define WO_OBJECTS  JAL(WO_FPS_CODE + 0x48)
/* the first version's entry (WO_FPS_CODE + 0x50) is wo_mat alone: wo_mat2
 * goes before it */
#define WO_MAT      JAL(WO_MAT2)
#define WO_MAT_OLD  0x0C007AB7u
#define WO_J(a)     (0x08000000u | (((a) & 0x0FFFFFFFu) >> 2))
/* jal VSync */
#define WO_OLD      0x0C01B082u

static const patch_manager_write_t scus94301_fps_writes[] = {
   /* the frame's end: its wait, and the second one it may add */
   {0x8001A414u, WO_FLIPWAIT, WO_OLD},
   {0x8001A458u, WO_SKIP,     WO_OLD},
   /* the race loop's flip, and the HUD's logic in its draw section */
   {0x8003C764u, WO_FLIP,     0x0C0068F2u},
   {0x80035C3Cu, WO_HUDLOGIC, 0x0C00DBE8u},
   {0x8003BDA8u, WO_HUD,      0x0C00D4E0u},
   /* the ship drawer placing a model */
   {0x80021F08u, WO_SETPOS,   0x0C0079C6u},
   /* the draw section's track (inside view, outside view) and objects:
    * where it begins and ends */
   {0x8003BE7Cu, WO_TRACK_IN,  0x0C007DDDu},
   {0x8003BE68u, WO_TRACK_OUT, 0x0C007FD5u},
   {0x8003BF6Cu, WO_OBJECTS,  0x0C0050A0u},
   /* the drawing's views from an object's matrix in the world: the
    * camera's parent's, between two ticks, during a redraw */
   {0x80010060u, WO_MAT, WO_MAT_OLD}, {0x80010474u, WO_MAT, WO_MAT_OLD},
   {0x80010EA0u, WO_MAT, WO_MAT_OLD}, {0x800124DCu, WO_MAT, WO_MAT_OLD},
   {0x80020448u, WO_MAT, WO_MAT_OLD}, {0x80021E48u, WO_MAT, WO_MAT_OLD},
   {0x80044770u, WO_MAT, WO_MAT_OLD},
   /* the race's end, in the routine that draws the HUD: not in a redraw
    * (a nop, the test it leads into in its delay slot) */
   {0x80036728u, JAL(WO_GATE), 0x00000000u},
   /* a voice keyed on or off: a sample's time before the next (the j
    * that ends each write) */
   {0x80070028u, WO_J(WO_KEYWAIT), 0x0801C0A3u},
   {0x80070048u, WO_J(WO_KEYWAIT), 0x0801C0A3u},
   /* the weapons' and particles' drawing in the tick's logic, and the
    * particles' view: kept, and drawn again between the ticks into each
    * picture as its ordering table is cleared (ClearOTag's return) */
   {0x800299D4u, JAL(WO_WDRAW), 0x0C006B7Du},
   {0x8002A2F0u, JAL(WO_WDRAW), 0x0C006B7Du},
   {0x8002AB94u, JAL(WO_WDRAW), 0x0C006B7Du},
   {0x8002B584u, JAL(WO_WDRAW), 0x0C006B7Du},
   {0x8002C358u, JAL(WO_WDRAW), 0x0C006B7Du},
   /* the rescue droid's, by the ships' control before the tick's view is
    * set: drawn by the view of the tick before, as stock shows it */
   {0x8005BBC0u, JAL(WO_DDRAW), 0x0C006B7Du},
   {0x8003B2CCu, JAL(WO_FXDRAW), 0x0C010C81u},
   {0x80043280u, WO_MAT, WO_MAT_OLD},
   {0x80068108u, WO_J(WO_CLROT), 0x03E00008u},
   /* VSync() */
   {0x8001951Cu, WO_VSYNC, WO_OLD}, {0x800198E0u, WO_VSYNC, WO_OLD},
   {0x8001995Cu, WO_VSYNC, WO_OLD}, {0x800239DCu, WO_VSYNC, WO_OLD},
   {0x8003C290u, WO_VSYNC, WO_OLD}, {0x8003C9F0u, WO_VSYNC, WO_OLD},
   {0x8003CB14u, WO_VSYNC, WO_OLD}, {0x8003E07Cu, WO_VSYNC, WO_OLD},
   {0x8003F7B8u, WO_VSYNC, WO_OLD}, {0x8003FD58u, WO_VSYNC, WO_OLD},
   {0x80048E38u, WO_VSYNC, WO_OLD}, {0x80048EBCu, WO_VSYNC, WO_OLD},
   {0x80048F98u, WO_VSYNC, WO_OLD}, {0x8004EA28u, WO_VSYNC, WO_OLD},
   {0x8004F648u, WO_VSYNC, WO_OLD}, {0x800560DCu, WO_VSYNC, WO_OLD},
   {0x8006A29Cu, WO_VSYNC, WO_OLD},
   /* (the look at the time in each turn of the library's wait for the
    * GPU: until the console's next event) */
   {0x8006A2D4u, JAL(WO_GPUWAIT), WO_OLD},
   {0x800725DCu, WO_VSYNC, WO_OLD}, {0x80072610u, WO_VSYNC, WO_OLD},
   {0x800727FCu, WO_VSYNC, WO_OLD}, {0x8007282Cu, WO_VSYNC, WO_OLD},
   {0x80072BA8u, WO_VSYNC, WO_OLD}, {0x80072BE8u, WO_VSYNC, WO_OLD},
   {0x80073030u, WO_VSYNC, WO_OLD}, {0x800730A4u, WO_VSYNC, WO_OLD},
   {0x800730ECu, WO_VSYNC, WO_OLD}, {0x80073248u, WO_VSYNC, WO_OLD},
   {0x80073340u, WO_VSYNC, WO_OLD}, {0x80073690u, WO_VSYNC, WO_OLD},
   {0x80073730u, WO_VSYNC, WO_OLD}, {0x8007375Cu, WO_VSYNC, WO_OLD},
   {0x80073870u, WO_VSYNC, WO_OLD}, {0x8007389Cu, WO_VSYNC, WO_OLD},
};

static const patch_manager_value_t scus94301_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      330, 1},
   {"60",     "60fps",     2, 0,   60000,  330, 1},
   {"90",     "90fps",     3, 0,   90000,  520, 2},
   {"119.65", "119.65fps", 4, 120, 0,      750, 2},
   {"119.88", "119.88fps", 4, 0,   119880, 750, 2},
   {"120",    "120fps",    4, 0,   120000, 750, 2}
};

/* The waits the interpreter passes the turns of */
/* libetc's VSync(): its wait for the count of vertical blanks, given up
 * after its turns */
static const uint32_t scus94301_loop_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Cu, 0x00000000u, 0x3C048002u, 0x24848DA8u,
   0x0C01DB26u, 0x00000000u, 0x0C01B18Bu, 0x00002021u, 0x34040003u,
   0x0C01B1ABu, 0x00002821u, 0x0801B0F7u, 0x00000000u, 0x3C028008u,
   0x8C42D04Cu, 0x00000000u, 0x0044102Au, 0x1440FFE8u, 0x00000000u
};
static const patch_manager_loop_t scus94301_loops[] = {
   {0x8006C378u, scus94301_loop_vsync, COUNT(scus94301_loop_vsync)}
};

static const patch_manager_shared_t scus94301_waits = {
   scus94301_loops, COUNT(scus94301_loops)
};

/* Graphics Enhancements: the track, the scenery and the other ships
 * drawn twice as far, and the track's finer detail twice as far.
 * wipeout/wo_gfx.c is the code and says how. The writes: the end of the
 * scenery, the track routines' middle and far drawer calls, the ship
 * drawer's model call and its distances, and the first words of
 * SetRotMatrix and SetTransMatrix, which set the view at half scale for
 * the far scenery */
#include "wipeout/wo_gfx_code.h"

#define WO_GFX_SCENE JAL(WO_GFX_CODE + 0x00)
#define WO_GFX_MID   JAL(WO_GFX_CODE + 0x08)
#define WO_GFX_FAR   JAL(WO_GFX_CODE + 0x10)
#define WO_GFX_SHIP  JAL(WO_GFX_CODE + 0x18)
#define WO_GFX_ROT   WO_J(WO_GFX_CODE + 0x20)
#define WO_GFX_TRANS WO_J(WO_GFX_CODE + 0x28)
#define WO_GFX_OBJ   JAL(WO_GFX_CODE + 0x30)

static const patch_manager_write_t scus94301_gfx_writes[] = {
   /* lw v0, 0x48(gp), after the scenery's loop; its delay slot a nop */
   {0x80020648u, WO_GFX_SCENE, 0x8F820048u},
   /* the middle (0x80010434) and far (0x80010000) drawers' calls, in the
    * view inside the ship (four ways it faces) and behind it */
   {0x8001F8A0u, WO_GFX_MID, 0x0C00410Du},
   {0x8001FAA8u, WO_GFX_MID, 0x0C00410Du},
   {0x8001FCE4u, WO_GFX_MID, 0x0C00410Du},
   {0x8001FE84u, WO_GFX_MID, 0x0C00410Du},
   {0x80020060u, WO_GFX_MID, 0x0C00410Du},
   {0x8001F81Cu, WO_GFX_FAR, 0x0C004000u},
   {0x8001FA24u, WO_GFX_FAR, 0x0C004000u},
   {0x8001FC60u, WO_GFX_FAR, 0x0C004000u},
   {0x8001FE00u, WO_GFX_FAR, 0x0C004000u},
   {0x8001FFDCu, WO_GFX_FAR, 0x0C004000u},
   /* a ship's model, and the distances (/ 8) it is drawn to and drawn
    * simpler past: three times as far */
   {0x80021F8Cu, WO_GFX_SHIP, 0x0C004926u},
   {0x80021E60u, 0x2A221770u, 0x2A2207D0u},
   {0x80021EC8u, 0x2A2212C0u, 0x2A220640u},
   /* the scenery's loop's object drawer calls: what the game draws is
    * noted, so the far scenery draws the rest; an object too far for the
    * GTE's 16 bits drawn as the far scenery is */
   {0x800205E8u, WO_GFX_OBJ, 0x0C004926u},
   {0x80020620u, WO_GFX_OBJ, 0x0C004926u},
   /* SetRotMatrix and SetTransMatrix: lw t0, 0(a0) and lw t0, 0x14(a0) */
   {0x80065560u, WO_GFX_ROT,   0x8C880000u},
   {0x800655F0u, WO_GFX_TRANS, 0x8C880014u}
};

/* The GPU draws more in a picture: with FPS Unlock at 60 a GPU clock of
 * 2x falls so far behind that the game runs at a quarter of its speed, at
 * 4x it keeps up; 8x leaves room for the larger pools of 8 MiB */
#define WO_GFX_GPU_SHIFT 3
/* Geometry Correction: the track is subdivided for its textures, a tile
 * a quad, not for perspective, so it is drawn as it is either way */
/* And what the game copies a polygon's corners with keeps them known for
 * the vertices they are: wipeout/gen_geom.py says how, and makes the
 * code and the writes */
#include "wipeout/wo_geom_code.h"

static const patch_manager_value_t scus94301_gfx_values[] = {
   {"enabled", "ON", 1, 0, 0, 0, WO_GFX_GPU_SHIFT, 0, 0}
};

static const patch_manager_shared_t *const scus94301_shared[] = {
   &scus94301_waits
};

/* Expansion RAM Enhancements: on a console with 8 MiB, the disc's
 * sectors the game reads are kept in the RAM past its 2 MiB, and a read
 * of sectors kept there is done from it at once, without the drive.
 * wipeout/wo_xram.c is the code and says how. The writes: the position
 * of a read's first sector in the game's iso9660.c (a file's read, the
 * directory search's first and next), where a read found kept is done
 * and the game led on past its wait; and every wait for those reads,
 * where one the drive finished is kept */
#include "wipeout/wo_xram_code.h"

/* jal 0x80046e40 (the position), jal 0x80071d48 (the wait for a read) */
#define WO_XRAM_POS_OLD  0x0C011B90u
#define WO_XRAM_SYNC_OLD 0x0C01C752u
/* jal 0x80046b9c (the game's LZSS) */
#define WO_XRAM_LZSS_OLD 0x0C011AE7u

static const patch_manager_write_t scus94301_xram_writes[] = {
   {0x80047C00u, JAL(WO_XRAM_CODE + 0x00), WO_XRAM_POS_OLD},
   {0x800474C0u, JAL(WO_XRAM_CODE + 0x08), WO_XRAM_POS_OLD},
   {0x80047648u, JAL(WO_XRAM_CODE + 0x10), WO_XRAM_POS_OLD},
   {0x80047C94u, JAL(WO_XRAM_CODE + 0x18), WO_XRAM_SYNC_OLD},
   {0x80047CC8u, JAL(WO_XRAM_CODE + 0x18), WO_XRAM_SYNC_OLD},
   {0x8004755Cu, JAL(WO_XRAM_CODE + 0x20), WO_XRAM_SYNC_OLD},
   {0x8004758Cu, JAL(WO_XRAM_CODE + 0x20), WO_XRAM_SYNC_OLD},
   {0x800476E4u, JAL(WO_XRAM_CODE + 0x20), WO_XRAM_SYNC_OLD},
   {0x80047714u, JAL(WO_XRAM_CODE + 0x20), WO_XRAM_SYNC_OLD},
   /* the call of the game's LZSS, in its file loader */
   {0x8003D5F4u, JAL(WO_XRAM_CODE + 0x28), WO_XRAM_LZSS_OLD},
   /* the CD start-up the game runs again after every race: the
    * positions of its two reads, the volume descriptor and the path
    * table */
   {0x80047024u, JAL(WO_XRAM_CODE + 0x30), WO_XRAM_POS_OLD},
   {0x80047100u, JAL(WO_XRAM_CODE + 0x38), WO_XRAM_POS_OLD},
   /* "LOADING" written over the picture (jal 0x800375fc): leaving a
    * race, and in the game's main loop */
   {0x8003CAC0u, JAL(WO_XRAM_CODE + 0x40), 0x0C00DD7Fu},
   {0x80019A7Cu, JAL(WO_XRAM_CODE + 0x40), 0x0C00DD7Fu},
   /* the screen before a race (jal 0x8005c1e0) */
   {0x80019CACu, JAL(WO_XRAM_CODE + 0x48), 0x0C017078u},
   {0x80019CA4u, JAL(WO_XRAM_CODE + 0x50), 0x0C0130C6u}
};

static const patch_manager_value_t scus94301_xram_values[] = {
   {"auto", "Auto", 0, 0, 0, 0, 0}
};

/* Widescreen: Ridge Racer's code (rr/rr_ws.c), Wipeout's addresses in
 * wipeout/wo_ws.h. The race loop's ClearOTag sets the GTE's word for
 * its picture, every other ClearOTag of the game's clears it, and
 * DrawOTag's call of the GPU's driver hands the code the list */
#include "wipeout/wo_ws_code.h"

#define WO_WS_CLEAROTAG JAL(0x80068090u)

static const patch_manager_write_t scus94301_ws_writes[] = {
   {0x8003A6F0u, RR_WS_CLEAR(WO_WS_CODE),    WO_WS_CLEAROTAG},
   {0x80019578u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8001983Cu, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x80019A24u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8003CA78u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x80042E2Cu, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x80042EF8u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x800480F0u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8004830Cu, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x80055B74u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8005C004u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8005C3D8u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x8005C3E8u, RR_WS_GALCLEAR(WO_WS_CODE), WO_WS_CLEAROTAG},
   {0x800681C4u, RR_WS_OTAG(WO_WS_CODE),     RR_WS_OTAG_OLD},
   /* the track from inside the ship: the quarter the view faces */
   {0x8001F7B0u, RR_WS_FACING(WO_WS_CODE),   JAL(0x800202A0u)},
   /* the scenery's objects kept to the wider screen's sides */
   {0x8002056Cu, RR_WS_CULL(WO_WS_CODE),     0x260300A0u},
   {0x80020570u, 0x00000000u,                0x00031023u},
   /* the object drawer's sprites as narrow as the middles they are put
    * about: its load moved into the call's delay slot, four times */
   {0x80013084u, RR_WS_SPRITE(WO_WS_CODE),   0x8D020000u},
   {0x80013088u, 0x8D020000u,                0x00000000u},
   {0x800132D8u, RR_WS_SPRITE(WO_WS_CODE),   0x8D020000u},
   {0x800132DCu, 0x8D020000u,                0x00000000u},
   {0x80013E54u, RR_WS_SPRITE(WO_WS_CODE),   0x8D020000u},
   {0x80013E58u, 0x8D020000u,                0x00000000u},
   {0x800140A8u, RR_WS_SPRITE(WO_WS_CODE),   0x8D020000u},
   {0x800140ACu, 0x8D020000u,                0x00000000u},
   /* the whole-screen pictures loaded straight into VRAM (the venue's):
    * the first of each pair of loads, the picture narrowed first */
   {0x8004C4A0u, RR_WS_PICTURE(WO_WS_CODE),  JAL(0x80067E78u)},
   {0x8005C374u, RR_WS_PICTURE(WO_WS_CODE),  JAL(0x80067E78u)}
};

static const patch_manager_patch_t scus94301_patches[] = {
   {
      BEETLE_OPT(patch_scus94301_fps),
      "FPS Unlock",
      "Draws races, time trials, the demo and the results at "
      "up to 120 fps at the game's own speed: ships and camera move every "
      "frame, between where the game's 30 steps a second put them, and the "
      "controls are read as often as they always were. 59.83 and 119.65 "
      "are the console's own rate and twice it; 60, 90, 119.88 and 120 are "
      "exact, for a display at that rate, the game up to 0.3% faster. The "
      "game's own drops to 20 fps are gone. The CPU runs at 330%, 520% or "
      "750% at least, the GPU's rasterizer at 2x or 4x.",
      scus94301_fps_values,
      scus94301_fps_writes,
      wo_fps_code,
      WO_FPS_CODE,
      WO_FPS_STATE,
      WO_FPS_STATE,
      NULL,
      0,
      COUNT(wo_fps_code),
      WO_FPS_STATE_WORDS,
      COUNT(scus94301_fps_values),
      COUNT(scus94301_fps_writes),
      wo_fps_code2,
      WO_FPS_CODE2,
      COUNT(wo_fps_code2),
      PATCH_MANAGER_FPS_TYPE, NULL, 0,
      NULL, scus94301_shared, COUNT(scus94301_shared)
   },
   {
      BEETLE_OPT(patch_scus94301_opt),
      "Code Optimizations",
      CO_INFO_SCUS94301,
      pm_on_values,
      NULL,
      NULL,
      0, 0, 0,
      NULL, 0,
      0, 0,
      COUNT(pm_on_values),
      0,
      NULL, 0, 0,
      0, NULL, 0,
      "enabled",
      scus94301_shared,
      COUNT(scus94301_shared)
   },
   {
      BEETLE_OPT(patch_scus94301_geometry),
      "Geometry Correction",
      "Polygons at their exact positions and textures in perspective. "
      "Internal does it for this game alone at a fraction of PGXP's cost, "
      "and sets PGXP's own options aside while it is on; PGXP leaves it to "
      "PGXP's options.",
      pm_geometry_values,
      scus94301_geometry_writes,
      wo_geom_code,
      WO_GEOM_CODE,
      WO_GEOM_PARAM,
      WO_GEOM_PARAM,
      NULL, 0,
      COUNT(wo_geom_code), 2,
      COUNT(pm_geometry_values),
      COUNT(scus94301_geometry_writes),
      NULL, 0, 0,
      0, NULL, 0,
      NULL,
      NULL, 0
   },
   {
      BEETLE_OPT(patch_scus94301_gfx),
      "Graphics Enhancements",
      "Draws the track, the scenery and the other ships three times as "
      "far, including what the game would leave out, and keeps the "
      "track's finer detail and the ships' detailed models three times "
      "as far, so less appears from nowhere or changes a short way "
      "before the ship.",
      scus94301_gfx_values,
      scus94301_gfx_writes,
      wo_gfx_code,
      WO_GFX_CODE,
      WO_GFX_STATE,
      WO_GFX_STATE + 4,
      NULL, 0,
      COUNT(wo_gfx_code),
      WO_GFX_STATE_WORDS,
      COUNT(scus94301_gfx_values),
      COUNT(scus94301_gfx_writes),
      NULL, 0, 0,
      PATCH_MANAGER_RAM_PARAM
   },
   {
      BEETLE_OPT(patch_scus94301_fastio),
      "Fast I/O",
      PM_FASTIO_INFO,
      pm_on_values,
      scus94301_xram_writes,
      wo_xram_code,
      WO_XRAM_CODE,
      WO_XRAM_STATE,
      WO_XRAM_STATE,
      NULL,
      0,
      COUNT(wo_xram_code),
      WO_XRAM_STATE_WORDS,
      COUNT(pm_on_values),
      COUNT(scus94301_xram_writes),
      NULL, 0, 0,
      PATCH_MANAGER_IMAGE_READ | PATCH_MANAGER_RESIDENT_PARAM
         | PATCH_MANAGER_ON_WITH_RESIDENT,
      NULL, 0,
      "enabled",
      NULL, 0
   },
   {
      BEETLE_OPT(patch_scus94301_xram),
      "Expansion RAM Enhancements",
      "With 'Enable 8 MB RAM' on: keeps what the game has read from the "
      "disc in the RAM past the console's own 2 MB, and reads it from "
      "there again instead of from the disc at all. Auto is on whenever "
      "8 MB RAM is; without it this does nothing. A savestate holds what "
      "is kept and wants this setting the same on both sides.",
      scus94301_xram_values,
      NULL, NULL, 0, 0, 0,
      NULL, 0, 0, 0,
      COUNT(scus94301_xram_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_EXPANSION_RAM,
      NULL, 0,
      "auto",
      NULL, 0
   },
   {
      BEETLE_OPT(patch_scus94301_widescreen),
      "Widescreen (Restart)",
      "Widens the race and its demo to the selected aspect ratio, with "
      "the HUD kept to the screen's sides and middle; the menus and the "
      "other screens are shown at 4:3 in the middle. Auto follows "
      "Widescreen (Hint).",
      pm_widescreen_values,
      scus94301_ws_writes,
      wo_ws_code,
      WO_WS_CODE,
      WO_WS_STATE,
      WO_WS_PARAM,
      NULL, 0,
      COUNT(wo_ws_code),
      WO_WS_STATE_WORDS,
      COUNT(pm_widescreen_values),
      COUNT(scus94301_ws_writes),
      NULL, 0, 0,
      /* its copies of the game's 2D are linked into the game's lists */
      PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_STATE_KEPT,
      NULL, 0,
      PM_WIDESCREEN_AUTO
   }
};

/* ---------------------------------------------------------------------- */

#include "rrr/rrr_slus00214_patches.h"
#include "rrr/rrr_sces00242_patches.h"
#include "rrr/rrr_slps00150_patches.h"
#include "rrr/rrr_slps00150r1_patches.h"

/* ---------------------------------------------------------------------- */

/* Burning Road, every version (burning_road/generate.py has each one's
 * addresses). The track renderer adds narrow textured quads along
 * subdivided road faces to cover cracks in native rasterization; the
 * filler repeats the edge's texture coordinates across its width. Its
 * writes put the strips in bucket 0x166e of the 0x1770-entry draw table,
 * immediately in front of the backdrop at 0x176f, so they only fill gaps
 * behind the road. */
#include "burning_road/burning_road.h"

/* FPS Unlock calls the far drawer between ticks. Move both together
 * so a state taken in either can finish in its original code. */
static const uint32_t burning_road_fps_old_code[] = { 0x80840000u };
static const uint32_t burning_road_gfx_old_code[] = { 0x80870000u };

/* The first race wait used an address also used by older Fast I/O
 * versions. A saved branch to it belongs to the race wait alone. */
static const uint32_t burning_road_wait_old_code[] = { 0x80827010u };

/* Fast I/O's code of before, in a savestate made with it: the first
 * versions' at 0x80827010, then 0x80827020 and 0x80827030, each over the
 * last (patch code takes none of the console's time, so no state is
 * made inside it); the words that lead into any of them are led into
 * this one's */
static const uint32_t burning_road_fastio_old_code[] = {
   0x80827010u, 0x80827020u, 0x80827030u
};

/* Widescreen's code of before, widescreen.c's of its own: at 0x80820020
 * + n * 0x1000 (n = 0..3), then 0x80824020. A state from an earlier core
 * has the game's words lead into it; those this version writes are led
 * into this one, the others put back (its gone writes) */
static const uint32_t burning_road_widescreen_old_code[] = {
   0x8081d200u,
   0x80820020u,
   0x80821020u,
   0x80822020u,
   0x80823020u,
   BURNING_ROAD_WS_OLD_CODE
};

#define BR_GEOMETRY_INFO \
   "Polygons at their exact positions and textures in perspective. " \
   "Internal does it for this game alone at a fraction of PGXP's cost, " \
   "and sets PGXP's own options aside while it is on; PGXP leaves it to " \
   "PGXP's options."

static const patch_manager_value_t burning_road_geometry_values[] = {
   {"internal", "ON (Internal)", 0, 0, 0, 0, 0, 0, 0,
      PATCH_MANAGER_GEOMETRY_INTERNAL},
   {"pgxp", "ON (PGXP)", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_PGXP}
};

/* Code Optimizations: the menus' VSync loop. The race's wait on the
 * scanline counter runs in burning_road/wait.S. */
#define BURNING_ROAD_WAITS(v, V) \
static const patch_manager_loop_t burning_road_##v##_loops[] = { \
   {BURNING_ROAD_##V##_LOOP_VSYNC, burning_road_##v##_loop_vsync, \
      COUNT(burning_road_##v##_loop_vsync)} \
}; \
static const patch_manager_shared_t burning_road_##v##_waits = { \
   burning_road_##v##_loops, COUNT(burning_road_##v##_loops) \
}; \
static const patch_manager_shared_t *const burning_road_##v##_shared[] = { \
   &burning_road_##v##_waits \
};

BURNING_ROAD_WAITS(us, US)
BURNING_ROAD_WAITS(eu, EU)
BURNING_ROAD_WAITS(jp, JP)

#define BR_GFX_INFO \
   "Extends the draw distance for the road, scenery and vehicles." \
   " Reduces wheel clipping on the player's car."

/* The far track's faces take none of the console's time: their list
 * in patch memory none of the DMA's (dma.c) and their commands none of
 * the GPU's (gpu.c), so a race goes as it goes without them at the
 * GPU's own clock */
static const patch_manager_value_t burning_road_gfx_values[] = {
   {"enabled", "ON", 1, 0, 0, 0, 0, 0, 0}
};

#define BR_FPS_INFO \
   "Presents races at up to 120 fps with the game's own timing kept: " \
   "pictures between the game's ticks are drawn by its own routines."

/* On a PAL console: its own rate and the multiples the stock time is
 * tested at (the lane's PAL list) */
static const patch_manager_value_t burning_road_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      0, 0, 0, 0},
   {"60",     "50fps",           2, 0,   50000,  0, 0, 0, 0},
   {"90",     "75fps",           3, 0,   75000,  0, 0, 3, 2},
   {"119.65", "99.52fps",        4, 120, 0,      0, 0, 0, 0},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 0, 0, 2, 1},
   {"120",    "100fps",          4, 0,   100000, 0, 0, 2, 1}
};

static const patch_manager_value_t burning_road_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      0, 0, 0, 0},
   {"60",     "60fps",     2, 0,   60000,  0, 0, 0, 0},
   {"119.65", "119.65fps", 4, 120, 0,      0, 0, 0, 0},
   {"119.88", "119.88fps", 4, 0,   119880, 0, 0, 0, 0},
   {"120",    "120fps",    4, 0,   120000, 0, 0, 0, 0}
};

#define BURNING_ROAD_PATCHES(v, V) \
static const patch_manager_patch_t burning_road_##v##_patches[] = { \
   { \
      BEETLE_OPT(patch_burning_road_fps), \
      "FPS Unlock", \
      BR_FPS_INFO, \
      burning_road_fps_values, \
      burning_road_##v##_fps_writes, \
      burning_road_##v##_fps_code, \
      BURNING_ROAD_FPS_CODE, \
      BURNING_ROAD_FPS_STATE, \
      BURNING_ROAD_FPS_STATE, \
      burning_road_fps_old_code, COUNT(burning_road_fps_old_code), \
      COUNT(burning_road_##v##_fps_code), 32, \
      COUNT(burning_road_fps_values), \
      COUNT(burning_road_##v##_fps_writes), \
      NULL, 0, 0, \
      PATCH_MANAGER_STOCK_TIME, \
      burning_road_fps_values_pal, COUNT(burning_road_fps_values_pal), \
      NULL, \
      NULL, 0, \
      NULL, 0, \
      {BURNING_ROAD_##V##_READY, 0x04000000u} \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_road), \
      "Road Texture Correction", \
      "Fixes texture seams where road sections meet. The seams can be more " \
      "noticeable when upscaling.", \
      pm_on_values, \
      burning_road_##v##_road_writes, \
      NULL, 0, 0, 0, \
      NULL, 0, \
      0, 0, \
      COUNT(pm_on_values), \
      COUNT(burning_road_##v##_road_writes) \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_widescreen), \
      "Widescreen (Restart)", \
      "Widens the race, its replay and its HUD to the selected aspect " \
      "ratio, the HUD kept to the screen's sides and middle; the menus " \
      "and the other screens are shown at 4:3 in the middle. Auto " \
      "follows Widescreen (Hint).", \
      pm_widescreen_values, \
      burning_road_##v##_widescreen_writes, \
      burning_road_##v##_widescreen_code, \
      BURNING_ROAD_WS_CODE, \
      BURNING_ROAD_WS_STATE, \
      BURNING_ROAD_WS_STATE + 0x10, \
      burning_road_widescreen_old_code, \
      COUNT(burning_road_widescreen_old_code), \
      COUNT(burning_road_##v##_widescreen_code), \
      BURNING_ROAD_WS_STATE_WORDS, \
      COUNT(pm_widescreen_values), \
      COUNT(burning_road_##v##_widescreen_writes), \
      NULL, 0, 0, \
      /* its copies of the game's 2D are linked into the game's lists */ \
      PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_STATE_KEPT, \
      NULL, 0, \
      PM_WIDESCREEN_AUTO, \
      NULL, 0, \
      NULL, 0, \
      /* the SetGeomOffset call is loaded with the game executable */ \
      {BURNING_ROAD_##V##_READY, 0x04000000u}, \
      burning_road_##v##_widescreen_gone, \
      COUNT(burning_road_##v##_widescreen_gone) \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_geometry), \
      "Geometry Correction", \
      BR_GEOMETRY_INFO, \
      burning_road_geometry_values, \
      burning_road_##v##_geometry_writes, \
      burning_road_geometry_code, \
      BURNING_ROAD_GEOMETRY_CODE, \
      BURNING_ROAD_GEOMETRY_PARAM, \
      BURNING_ROAD_GEOMETRY_PARAM, \
      NULL, 0, \
      COUNT(burning_road_geometry_code), 4, \
      COUNT(burning_road_geometry_values), \
      COUNT(burning_road_##v##_geometry_writes), \
      NULL, 0, 0, \
      PATCH_MANAGER_PERSPECTIVE_PARAM, \
      NULL, 0, \
      NULL, \
      NULL, 0, \
      NULL, 0, \
      /* the track's routines are loaded with the game executable */ \
      {BURNING_ROAD_##V##_READY, 0x04000000u} \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_gfx), \
      "Graphics Enhancements", \
      BR_GFX_INFO, \
      burning_road_gfx_values, \
      burning_road_##v##_gfx_writes, \
      burning_road_##v##_gfx_code, \
      BURNING_ROAD_GFX_CODE, \
      BURNING_ROAD_GFX_STATE, \
      BURNING_ROAD_GFX_STATE + 4, \
      burning_road_gfx_old_code, COUNT(burning_road_gfx_old_code), \
      COUNT(burning_road_##v##_gfx_code), \
      BURNING_ROAD_GFX_STATE_WORDS, \
      COUNT(burning_road_gfx_values), \
      COUNT(burning_road_##v##_gfx_writes), \
      NULL, 0, 0, \
      0, \
      NULL, 0, \
      NULL, \
      NULL, 0, \
      NULL, 0, \
      /* the race's loop is in the game's executable */ \
      {BURNING_ROAD_##V##_READY, 0x04000000u} \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_save_overwrite), \
      "Memory Card Save Overwrite", \
      "Workaround for a bug that causes overwriting a memory card save to " \
      "fail.", \
      pm_on_values, \
      burning_road_##v##_save_overwrite_writes, \
      burning_road_##v##_save_overwrite_code, \
      0x80825020u, 0x80825018u, 0x80825018u, \
      NULL, 0, \
      COUNT(burning_road_##v##_save_overwrite_code), 2, \
      COUNT(pm_on_values), COUNT(burning_road_##v##_save_overwrite_writes), \
      NULL, 0, 0, \
      0, NULL, 0 \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_fastio), \
      "Fast I/O", \
      PM_FASTIO_INFO, \
      pm_on_values, \
      burning_road_##v##_fastio_writes, \
      burning_road_##v##_fastio_code, \
      BURNING_ROAD_FASTIO_CODE, \
      BURNING_ROAD_FASTIO_REQUEST, \
      BURNING_ROAD_FASTIO_REQUEST, \
      burning_road_fastio_old_code, \
      COUNT(burning_road_fastio_old_code), \
      COUNT(burning_road_##v##_fastio_code), 9, \
      COUNT(pm_on_values), COUNT(burning_road_##v##_fastio_writes), \
      NULL, 0, 0, \
      PATCH_MANAGER_IMAGE_READ, \
      NULL, 0, \
      "enabled", \
      NULL, 0, \
      NULL, 0, \
      /* the routine is in the game's executable */ \
      {BURNING_ROAD_##V##_READY, 0x04000000u} \
   }, \
   { \
      BEETLE_OPT(patch_burning_road_opt), \
      "Code Optimizations", \
      CO_INFO_BURNING_ROAD, \
      pm_on_values, \
      burning_road_##v##_wait_writes, \
      burning_road_##v##_wait_code, \
      BURNING_ROAD_WAIT_CODE, BURNING_ROAD_WAIT_PARAM, BURNING_ROAD_WAIT_PARAM, \
      burning_road_wait_old_code, COUNT(burning_road_wait_old_code), \
      COUNT(burning_road_##v##_wait_code), 2, \
      COUNT(pm_on_values), COUNT(burning_road_##v##_wait_writes), \
      NULL, 0, 0, \
      0, NULL, 0, \
      "enabled", \
      burning_road_##v##_shared, \
      COUNT(burning_road_##v##_shared), \
      NULL, 0, \
      {BURNING_ROAD_##V##_READY, 0x04000000u} \
   } \
};

BURNING_ROAD_PATCHES(us, US)
BURNING_ROAD_PATCHES(eu, EU)
BURNING_ROAD_PATCHES(jp, JP)

/* ---------------------------------------------------------------------- */

/* Spyro the Dragon. The US, PAL and Japanese discs share the patch
 * options and guest code sources. */
#include "scus94228/regions.h"
#include "scus94228/geometry_code.h"
#include "scus94228/widescreen_code.h"
#include "scus94228/fps_code.h"

typedef struct
{
   patch_manager_write_t frame;
   patch_manager_group_t frame_code;
   uint32_t limit, cursor, sprites, overflow;
   uint32_t mode, cutscene, first_env, ending_bytes, camera;
   patch_manager_crop_t crop;
} spyro_layout_t;

static const patch_manager_write_t scus94228_old_camera[] = {
   {0x8001EDDCu, 0x241B0C00u, 0x00000000u},
   {0x80033C90u, 0xA7BB0010u, 0xA7B10010u}
};

static const patch_manager_value_t spyro_geometry_values[] = {
   {"enabled", "ON", 0, 0, 0, 0, 0, 0, 0, PATCH_MANAGER_GEOMETRY_TRACKED}
};

/* The stock draw can take a third field at 150% in Gnasty's Loot
 * at 32:9. At 170% Twilight Harbor can still repeat a picture at 120. */
static const patch_manager_value_t spyro_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      180, 0, 0, 0},
   {"60",     "60fps",     2, 0,   60000,  180, 0, 0, 0},
   {"119.65", "119.65fps", 4, 120, 0,      180, 0, 0, 0},
   {"119.88", "119.88fps", 4, 0,   119880, 180, 0, 0, 0},
   {"120",    "120fps",    4, 0,   120000, 180, 0, 0, 0}
};

/* Keep the same option keys on PAL. The game still advances every
 * other field, so redraw once or three times between updates. */
static const patch_manager_value_t spyro_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      180, 0, 0, 0},
   {"60",     "50fps",           2, 0,   50000,  180, 0, 0, 0},
   {"119.65", "99.52fps",        4, 120, 0,      180, 0, 0, 0},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 180, 0, 0, 2, 1},
   {"120",    "100fps",          4, 0,   100000, 180, 0, 0, 2, 1}
};

#define REGION(us, eu, jp) us
#define SPYRO(name) spyro_us_##name
#include "scus94228/patches.h"
#undef SPYRO
#undef REGION

#define REGION(us, eu, jp) eu
#define SPYRO(name) spyro_eu_##name
#include "scus94228/patches.h"
#undef SPYRO
#undef REGION

#define REGION(us, eu, jp) jp
#define SPYRO(name) spyro_jp_##name
#include "scus94228/patches.h"
#undef SPYRO
#undef REGION

/* The test lane's (tools/patch_manager): a patch of no game, with which
 * the lane's own programs see the console keep its time at every setting
 * (PATCH_MANAGER_STOCK_TIME) on an NTSC and on a PAL console. Its serials
 * are ones no disc has, a letter where a disc's has digits; its one word
 * is in memory no program's code is in */
static const patch_manager_write_t lane_time_writes[] = {
   {0x80000FF0u, 0x00000001u, 0x00000000u}
};

static const patch_manager_value_t lane_time_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      0, 0, 0, 0},
   {"60",     "60fps",     2, 0,   60000,  0, 0, 0, 0},
   {"90",     "90fps",     3, 0,   90000,  0, 0, 0, 0},
   {"119.65", "119.65fps", 4, 120, 0,      0, 0, 0, 0},
   {"119.88", "119.88fps", 4, 0,   119880, 0, 0, 0, 0},
   {"120",    "120fps",    4, 0,   120000, 0, 0, 0, 0}
};

static const patch_manager_value_t lane_time_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      0, 0, 0, 0},
   {"60",     "50fps",           2, 0,   50000,  0, 0, 0, 0},
   {"90",     "75fps",           3, 0,   75000,  0, 0, 3, 2},
   {"119.65", "99.52fps",        4, 120, 0,      0, 0, 0, 0},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 0, 0, 2, 1},
   {"120",    "100fps",          4, 0,   100000, 0, 0, 2, 1}
};


/* The PAL list of an FPS unlock, for either FPS type: the console's own
 * 50 (49.76) is the pace of the pictures at 30 too, as the game's menus
 * and in battle its interface run at 50; the others are the pictures the
 * core presents in so many of the console's fields (6 in 5 for 60), the
 * param the nearest whole presents in two fields */
static const patch_manager_value_t pm_fps_values_pal[] = {
   {"30",  "30fps",  2, 0, 0, 0, 0, 0,  0},
   {"50",  "50fps",  2, 0, 0, 0, 0, 0,  0},
   {"60",  "60fps",  2, 0, 0, 0, 0, 6,  5},
   {"90",  "90fps",  4, 0, 0, 0, 0, 9,  5},
   {"120", "120fps", 5, 0, 0, 0, 0, 12, 5}
};

/* And a hook: a routine's `jr $ra` at 0x80000FE0 (memory no program's
 * code is in) replaced by a jump into code of the patch's own that
 * returns, as a patch's hooks replace a control transfer of the game's.
 * The lane's program writes the routine and sees interrupts taken at the
 * word and around it as without the patch */
static const patch_manager_write_t lane_hook_writes[] = {
   {0x80000FE0u, 0x08200040u, 0x03E00008u}
};

static const uint32_t lane_hook_code[] = {
   0x03E00008u, /* jr $ra */
   0x00000000u  /* nop */
};

static const patch_manager_value_t lane_hook_values[] = {
   {"enabled", "Enabled", 1, 0, 0, 0, 0, 0, 0}
};

/* The lane's FPS unlock: no words, two groups of which one is checked for
 * Real and one not (patch_manager_group_real) */
static const patch_manager_group_t lane_fps_groups[] = {
   {NULL, 0, {0u, 0u}, NULL, 0, 0, 1},
   {NULL, 0, {0u, 0u}, NULL, 0, 0, 0}
};

static const patch_manager_patch_t lane_patches[] = {
   {
      BEETLE_OPT(patch_lane_time),
      "Lane: stock time",
      "The test lane's.",
      lane_time_values,
      lane_time_writes,
      NULL, 0, 0, 0,
      NULL, 0,
      0, 0,
      COUNT(lane_time_values),
      COUNT(lane_time_writes),
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME,
      lane_time_values_pal,
      COUNT(lane_time_values_pal)
   },
   {
      BEETLE_OPT(patch_lane_hook),
      "Lane: hook",
      "The test lane's.",
      lane_hook_values,
      lane_hook_writes,
      lane_hook_code, 0x80800100u, 0, 0x808000FCu,
      NULL, 0,
      COUNT(lane_hook_code), 0,
      COUNT(lane_hook_values),
      COUNT(lane_hook_writes)
   },
   {
      BEETLE_OPT(patch_lane_fps),
      "Lane: FPS Unlock",
      "The test lane's.",
      lane_time_values,
      NULL,
      NULL, 0, 0, 0,
      NULL, 0,
      0, 0,
      COUNT(lane_time_values),
      0,
      NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_FPS_TYPE,
      pm_fps_values_pal,
      COUNT(pm_fps_values_pal),
      NULL,
      NULL, 0,
      lane_fps_groups, COUNT(lane_fps_groups)
   }
};

/* ---- Colin McRae Rally 2.0 ------------------------------------------ */

#include "cmr2/addresses.h"
#include "cmr2/code.h"

static const patch_manager_value_t cmr2_distance_values[] = {
   {"enabled", "ON", 0x3FE0, 0, 0, 250, 1}
};

static const patch_manager_value_t cmr2_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      200, 1},
   {"60",     "60fps",     2, 0,   60000,  200, 1},
   {"90",     "90fps",     3, 0,   90000,  200, 1},
   {"119.65", "119.65fps", 4, 120, 0,      200, 1},
   {"119.88", "119.88fps", 4, 0,   119880, 200, 1},
   {"120",    "120fps",    4, 0,   120000, 200, 1}
};

static const patch_manager_value_t cmr2_fps_values_pal[] = {
   {"59.83",  "49.76fps",        2, 0,   0,      200, 1},
   {"60",     "50fps",           2, 0,   50000,  200, 1},
   {"90",     "75fps",           3, 0,   75000,  200, 1, 3, 2},
   {"119.65", "99.52fps",        4, 120, 0,      200, 1},
   {"119.88", "100fps (119.88)", 4, 0,   100000, 200, 1, 2, 1},
   {"120",    "100fps",          4, 0,   100000, 200, 1, 2, 1}
};

/* The US and Japanese discs have the same libetc VSync wait. */
static const uint32_t cmr2_ntsc_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Bu, 0x00000000u, 0x3C048005u, 0x0C00AA35u,
   0x24848840u, 0x0C00F063u, 0x00002021u, 0x24040003u, 0x0C00F067u,
   0x00002821u, 0x0800AAD1u, 0x00000000u, 0x3C028005u, 0x8C42B2B8u,
   0x00000000u, 0x0044102Au, 0x1440FFE9u, 0x00000000u
};
static const uint32_t cmr2_pal_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Bu, 0x00000000u, 0x3C048005u, 0x0C00AA44u,
   0x24848830u, 0x0C00F066u, 0x00002021u, 0x24040003u, 0x0C00F06Au,
   0x00002821u, 0x0800AAE0u, 0x00000000u, 0x3C028005u, 0x8C42B2A8u,
   0x00000000u, 0x0044102Au, 0x1440FFE9u, 0x00000000u
};

#define CMR2_WAITS(tv, site) \
static const patch_manager_loop_t cmr2_##tv##_loops[] = { \
   {site, cmr2_##tv##_vsync, COUNT(cmr2_##tv##_vsync)} \
}; \
static const patch_manager_shared_t cmr2_##tv##_waits = { \
   cmr2_##tv##_loops, COUNT(cmr2_##tv##_loops) \
}; \
static const patch_manager_shared_t *const cmr2_##tv##_shared[] = {&cmr2_##tv##_waits};

CMR2_WAITS(ntsc, 0x8002AAE4u)
CMR2_WAITS(pal,  0x8002AB20u)

static const uint32_t cmr2_old_distance[] = {0x80810000u, 0x80814000u, 0x80818000u};
static const uint32_t cmr2_old_wide[] = {0x80820000u, 0x80824000u, 0x80828000u};
static const uint32_t cmr2_old_fps[] = {0x80830000u, 0x80834000u, 0x80838000u};

/* The stage overlay supplies the view call and scene getter. The
 * track draw is in the resident renderer. The overlay loads while
 * the menu is still visible. The game switches the low nibble of
 * its display mode from 2 (menu) to 5 (stage) under a blank screen. */
#define CMR2_PATCHES(v, V, tv, mode) \
static const patch_manager_write_t cmr2_##v##_wide_writes[] = { \
   {CMR2_ADDR(V, WIDE_SITE), JAL(CMR2_WIDE_CODE), JAL(CMR2_ADDR(V, DRAW_VIEW))} \
}; \
static const patch_manager_write_t cmr2_##v##_fps_writes[] = { \
   {CMR2_ADDR(V, FPS_SITE), JAL(CMR2_FPS_CODE), JAL(CMR2_ADDR(V, GET_SCENE))} \
}; \
static const patch_manager_write_t cmr2_##v##_distance_gone[] = { \
   {CMR2_ADDR(V, OLD_COUNT), 0, 0x24840001u} \
}; \
static const patch_manager_write_t cmr2_##v##_distance_writes[] = { \
   {CMR2_ADDR(V, DISTANCE_SITE), JAL(CMR2_DISTANCE_CODE), \
      JAL(CMR2_ADDR(V, DRAW_TRACK))}, \
   {CMR2_ADDR(V, COUNT_SITE), J(CMR2_DISTANCE_CODE + CMR2_COUNT_ENTRY), \
      J(CMR2_COUNT_RETURN(V))}, \
   {CMR2_ADDR(V, CAMERA_SITE), JAL(CMR2_DISTANCE_CODE + CMR2_CAMERA_ENTRY), \
      JAL(CMR2_ADDR(V, ADD_CAMERA))}, \
   {0x80016ab4u, PATCH_MANAGER_RTPT_FAR, 0x4a280030u}, \
   {0x80018bf0u, PATCH_MANAGER_RTPT_FAR, 0x4a280030u} \
}; \
static const patch_manager_patch_t cmr2_##v##_patches[] = { \
   { \
      BEETLE_OPT(patch_cmr2_fps), \
      "FPS Unlock", \
      "Draws intermediate views of single-player stages at the selected " \
      "frame rate. Physics and the stage clock keep their original timing.", \
      cmr2_fps_values, cmr2_##v##_fps_writes, cmr2_##v##_fps_code, \
      CMR2_FPS_CODE, 0x8082c000u, 0x8082c000u, \
      cmr2_old_fps, COUNT(cmr2_old_fps), \
      COUNT(cmr2_##v##_fps_code), 0x500, COUNT(cmr2_fps_values), \
      COUNT(cmr2_##v##_fps_writes), NULL, 0, 0, \
      PATCH_MANAGER_STATE_KEPT | PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_EXACT_WORDS, \
      cmr2_fps_values_pal, COUNT(cmr2_fps_values_pal) \
   }, \
   { \
      BEETLE_OPT(patch_cmr2_widescreen), \
      "Widescreen (Restart)", \
      "Widens the single-player stage view and keeps the instruments " \
      "at the edge. Auto follows Widescreen (Hint).", \
      pm_widescreen_values, cmr2_##v##_wide_writes, cmr2_##v##_wide_code, \
      CMR2_WIDE_CODE, 0x8081c000u, 0x8081c004u, \
      cmr2_old_wide, COUNT(cmr2_old_wide), \
      COUNT(cmr2_##v##_wide_code), 18, COUNT(pm_widescreen_values), \
      COUNT(cmr2_##v##_wide_writes), NULL, 0, 0, \
      PATCH_MANAGER_STATE_KEPT | PATCH_MANAGER_WIDESCREEN | \
      PATCH_MANAGER_WIDESCREEN_IN | PATCH_MANAGER_EXACT_WORDS, \
      NULL, 0, PM_WIDESCREEN_AUTO, NULL, 0, NULL, 0, {mode, 0xf, 5} \
   }, \
   { \
      BEETLE_OPT(patch_cmr2_distance), \
      "Extended Draw Distance", \
      "Draws more distant terrain, trees and other objects in single-player " \
      "stages at a higher CPU cost.", \
      cmr2_distance_values, cmr2_##v##_distance_writes, cmr2_##v##_distance_code, \
      CMR2_DISTANCE_CODE, 0x8080c000u, 0x8080c000u, \
      cmr2_old_distance, COUNT(cmr2_old_distance), \
      COUNT(cmr2_##v##_distance_code), 2, COUNT(cmr2_distance_values), \
      COUNT(cmr2_##v##_distance_writes), NULL, 0, 0, \
      PATCH_MANAGER_STATE_KEPT | PATCH_MANAGER_EXACT_WORDS, \
      NULL, 0, NULL, NULL, 0, NULL, 0, {0, 0}, \
      cmr2_##v##_distance_gone, COUNT(cmr2_##v##_distance_gone) \
   }, \
   { \
      BEETLE_OPT(patch_cmr2_geometry), \
      "Geometry Correction", \
      "Internal corrects vertex positions and texture perspective for this " \
      "game independently of the PGXP settings. PGXP uses those settings.", \
      pm_geometry_values, NULL, NULL, 0, 0, 0, NULL, 0, \
      0, 0, COUNT(pm_geometry_values), 0, NULL, 0, 0, 0 \
   }, \
   { \
      BEETLE_OPT(patch_cmr2_opt), \
      "Code Optimizations", CO_INFO_WAITS(""), \
      pm_on_values, NULL, NULL, 0, 0, 0, NULL, 0, \
      0, 0, COUNT(pm_on_values), 0, NULL, 0, 0, 0, NULL, 0, \
      "enabled", cmr2_##tv##_shared, COUNT(cmr2_##tv##_shared) \
   } \
};

CMR2_PATCHES(us, US, ntsc, 0x80050898u)
CMR2_PATCHES(jp, JP, ntsc, 0x80050898u)
CMR2_PATCHES(eu, EU, pal,  0x80050888u)

/* TOCA Championship Racing (USA). The front end and the race
 * executable share RAM. Check each set of calls as a unit. */
#include "toca/code.h"

static const uint32_t toca_vsync[] = {
   0x8FA20010u, 0x00000000u, 0x2442FFFFu, 0xAFA20010u, 0x8FA20010u,
   0x00000000u, 0x1443000Bu, 0x00000000u, 0x3C048001u, 0x0C02673Eu,
   0x24844024u, 0x0C021366u, 0x00002021u, 0x24040003u, 0x0C021372u,
   0x00002821u, 0x080234E2u, 0x00000000u, 0x3C02800Au, 0x8C4258A4u,
   0x00000000u, 0x0044102Au, 0x1440FFE9u, 0x00000000u
};
static const patch_manager_loop_t toca_loops[] = {
   {0x8008D328u, toca_vsync, COUNT(toca_vsync)}
};
static const patch_manager_shared_t toca_waits = {
   toca_loops, COUNT(toca_loops)
};
static const patch_manager_shared_t *const toca_shared[] = {&toca_waits};

/* The Silverstone grid misses half steps at 160%. Far can visit
 * 128 sectors in a wide view and misses at 240%. Both use ordinary
 * Patch Manager floors, so the higher clock wins when combined. */
static const patch_manager_value_t toca_fps_values[] = {
   {"59.83",  "59.83fps",  2, 0,   0,      180, 1},
   {"60",     "60fps",     2, 0,   60000,  180, 1},
   {"90",     "90fps",     3, 0,   90000,  180, 1},
   {"119.65", "119.65fps", 4, 120, 0,      180, 1},
   {"119.88", "119.88fps", 4, 0,   119880, 180, 1},
   {"120",    "120fps",    4, 0,   120000, 180, 1}
};
static const patch_manager_value_t toca_distance_values[] = {
   {"far", "Far", 0xFC00, 0, 0, 250, 1}
};

static const patch_manager_write_t toca_fps_writes[] = {
   {0x800354E4u, JAL(TOCA_FPS_CODE), JAL(0x80036D4Cu)},
   {0x80036700u, JAL(TOCA_FPS_CODE + 0x80), JAL(0x800358BCu)},
   {0x8007B870u, JAL(TOCA_FPS_CODE + 0x60), JAL(0x80085D94u)}
};
static const patch_manager_write_t toca_wide_writes[] = {
   {0x80036D54u, JAL(TOCA_WIDE_CODE), JAL(0x8007877Cu)},
   {0x80036708u, JAL(TOCA_WIDE_CODE + 0x60), JAL(0x8007B6ECu)},
   {0x80077D6Cu, JAL(TOCA_WIDE_CODE + 0xA0), JAL(0x8009A340u)}
};
static const patch_manager_write_t toca_distance_writes[] = {
   {0x8007885Cu, JAL(TOCA_DISTANCE_CODE), JAL(0x80078220u)},
   /* Sector lookup, append, camera chain, and all three consumers. */
   {0x80075DFCu, J(TOCA_DISTANCE_CODE + 0x60), 0x3C03800Eu},
   {0x80075E20u, J(TOCA_DISTANCE_CODE + 0x80), 0x3C0A800Eu},
   {0x80075F90u, J(TOCA_DISTANCE_CODE + 0xA0), 0x3C07800Eu},
   {0x8007839Cu, J(TOCA_DISTANCE_CODE + 0xC0), 0x3C12800Eu},
   {0x8007848Cu, J(TOCA_DISTANCE_CODE + 0xE0), 0x3C12800Eu},
   {0x800786ACu, J(TOCA_DISTANCE_CODE + 0x100), 0x3C10800Eu},
   {0x80075F78u, J(TOCA_DISTANCE_CODE + 0x120), 0x8F820544u},
   /* Both textured and untextured object triangles. */
   {0x8009A4ACu, J(TOCA_DISTANCE_CODE + 0x150), 0x48123800u},
   {0x8009A7D8u, J(TOCA_DISTANCE_CODE + 0x190), 0x48123800u}
};

/* The ground, road and subdivided triangles share one track matrix.
 * Object draws between them use their own matrices. */
static const patch_manager_write_t toca_road_writes[] = {
   {0x80078374u, JAL(TOCA_ROAD_CODE), JAL(0x800A16BCu)},
   {0x8009BC50u, PATCH_MANAGER_RTPT_ROAD, 0x4A280030u},
   {0x8009AAC0u, PATCH_MANAGER_RTPT_ROAD, 0x4A280030u},
   {0x8009B024u, PATCH_MANAGER_RTPT_ROAD, 0x4A280030u}
};
/* Track faces are rejected from packed X before the renderer sees
 * the fractional positions. Keep a two-pixel guard on both sides of
 * the view in the road, subdivision and ground tests. */
static const patch_manager_write_t toca_bounds[] = {
   {0x8009AB18u, 0x221000A2u, 0x221000A0u},
   {0x8009AB1Cu, 0x223100A2u, 0x223100A0u},
   {0x8009AB20u, 0x225200A2u, 0x225200A0u},
   {0x8009AB38u, 0x2210FEBCu, 0x2210FEC0u},
   {0x8009AB3Cu, 0x2231FEBCu, 0x2231FEC0u},
   {0x8009AB40u, 0x2252FEBCu, 0x2252FEC0u},
   {0x8009AD8Cu, 0x22D600A2u, 0x22D600A0u},
   {0x8009AD90u, 0x22F700A2u, 0x22F700A0u},
   {0x8009AD94u, 0x21AD00A2u, 0x21AD00A0u},
   {0x8009ADACu, 0x22D6FEBCu, 0x22D6FEC0u},
   {0x8009ADB0u, 0x22F7FEBCu, 0x22F7FEC0u},
   {0x8009ADB4u, 0x21ADFEBCu, 0x21ADFEC0u},
   {0x8009BCBCu, 0x221000A2u, 0x221000A0u},
   {0x8009BCC0u, 0x223100A2u, 0x223100A0u},
   {0x8009BCC4u, 0x225200A2u, 0x225200A0u},
   {0x8009BCDCu, 0x2210FEBCu, 0x2210FEC0u},
   {0x8009BCE0u, 0x2231FEBCu, 0x2231FEC0u},
   {0x8009BCE4u, 0x2252FEBCu, 0x2252FEC0u}
};
static const patch_manager_write_t toca_marks[] = {
   {0x800540ACu, JAL(TOCA_ROAD_CODE + 0xA0), JAL(0x800A16BCu)},
   {0x8009C560u, PATCH_MANAGER_RTPS_MARK, 0x4A180001u},
   {0x8009C5ACu, PATCH_MANAGER_RTPT_MARK, 0x4A280030u}
};

/* Only the two grid calls to the shared projector use the skid matrix.
 * Keep its two loads and put the tagged RTPS in the jump delay slot.
 * Rejoin at SWC2 with the same registers and return address. */
#define TOCA_GRID_CODE (TOCA_ROAD_CODE + (uint32_t)sizeof(toca_road_code))
static const uint32_t toca_grid_code[] = {
   0xC8800000u, /* lwc2 $0,0(a0) */
   0xC8810004u, /* lwc2 $1,4(a0) */
   J(0x8008A498u),
   PATCH_MANAGER_RTPS_GRID
};
static const patch_manager_write_t toca_grid_calls[] = {
   {0x80079274u, JAL(TOCA_GRID_CODE), JAL(0x8008A488u)},
   {0x8007928Cu, JAL(TOCA_GRID_CODE), JAL(0x8008A488u)}
};
static const patch_manager_group_t toca_grid = {
   toca_grid_calls, COUNT(toca_grid_calls), {0, 0},
   toca_grid_code, TOCA_GRID_CODE, COUNT(toca_grid_code)
};

/* Capture the source node before conversion to a GTE transform.
 * Tail calls preserve the loader's return address and argument slots.
 * The billboard hook runs just after the mixed fourth corner store. */
#define TOCA_SCENE_CODE (TOCA_GRID_CODE + (uint32_t)sizeof(toca_grid_code))
static const uint32_t toca_scene_code[] = {
   0x3C081F80u, J(0x8009A1C4u), 0xAD122098u, /* camera in s2 */
   0x3C081F80u, J(0x800A16BCu), 0xAD10209Cu, /* node in s0 */
   0x3C081F80u, J(0x800A16BCu), 0xAD11209Cu, /* node in s1 */
   0x3C081F80u, 0xAD1220A4u, 0xAD1520A8u,   /* source s2, packet s5 */
   0x48089800u, J(0x8009C3E0u), 0,         /* mfc2 t0,SZ3 */
   0x3C081F80u, 0xAD1120ACu, 0xAD1020B0u,   /* source s1, copy s0 */
   J(0x8009A264u), 0xAD1320B4u              /* second copy s3 */
};
static const patch_manager_write_t toca_scene_writes[] = {
   {0x800787E4u, JAL(TOCA_SCENE_CODE), JAL(0x8009A1C4u)},
   {0x80077CFCu, JAL(TOCA_SCENE_CODE + 12), JAL(0x800A16BCu)},
   {0x80077FACu, JAL(TOCA_SCENE_CODE + 12), JAL(0x800A16BCu)},
   {0x80077EACu, JAL(TOCA_SCENE_CODE + 24), JAL(0x800A16BCu)},
   {0x8009A448u, PATCH_MANAGER_RTPT_OBJECT, 0x4A280030u},
   {0x8009A774u, PATCH_MANAGER_RTPT_OBJECT, 0x4A280030u},
   {0x8009C754u, PATCH_MANAGER_RTPT_SKY, 0x4A280030u},
   /* The contact patch uses seven world positions in s3. */
   {0x800539C8u, 0x3C081F80u, 0},
   {0x800539CCu, 0xAD1320A0u, 0},
   {0x800539D0u, PATCH_MANAGER_RTPT_SHADOW_A, 0x4A280030u},
   {0x80053AD0u, PATCH_MANAGER_RTPS_SHADOW, 0x4A180001u},
   {0x80053C48u, PATCH_MANAGER_RTPT_SHADOW_B, 0x4A280030u},
   {0x80053E00u, JAL(TOCA_SCENE_CODE + 60), JAL(0x8009A264u)},
   /* Keep the GTE register identity through the scratch copy. */
   {0x80079384u, PATCH_MANAGER_RTPT_OBJECT, 0x4A280030u},
   {0x800794ECu, 0xE88C0008u, 0xAC820008u},
   {0x800794F8u, 0xE88D000Cu, 0xAC82000Cu},
   {0x80079508u, 0xE88E0010u, 0xAC820010u},
   {0x8009C3D8u, J(TOCA_SCENE_CODE + 36), 0x48089800u}
};
static const patch_manager_group_t toca_scene_group = {
   toca_scene_writes, COUNT(toca_scene_writes), {0, 0},
   toca_scene_code, TOCA_SCENE_CODE, COUNT(toca_scene_code)
};

/* The two track writers have matching depth tests and packet layouts.
 * Replace the near rejection only when both split calls can clip. */
static const patch_manager_write_t toca_split[] = {
   {0x8009AD30u, JAL(TOCA_ROAD_CODE + 0x30), JAL(0x8009B7BCu)},
   {0x8009BED4u, JAL(TOCA_ROAD_CODE + 0x30), JAL(0x8009B7BCu)},
   {0x8009AB64u, JAL(TOCA_ROAD_CODE + 0x68), 0x06200074u},
   {0x8009BD08u, JAL(TOCA_ROAD_CODE + 0x68), 0x06200074u}
};
static const patch_manager_group_t toca_road = {
   toca_road_writes, COUNT(toca_road_writes), {0, 0},
   toca_road_code, TOCA_ROAD_CODE, COUNT(toca_road_code)
};

static const patch_manager_patch_t toca_patches[] = {
   {
      BEETLE_OPT(patch_toca_fps),
      "FPS Unlock",
      "Draws intermediate single-player race views at the selected rate. "
      "The game updates the cars and the race clock at its own pace.",
      toca_fps_values, toca_fps_writes, toca_fps_code,
      TOCA_FPS_CODE, 0x8082C000u, 0x8082C000u,
      NULL, 0,
      COUNT(toca_fps_code), 0x200, COUNT(toca_fps_values),
      COUNT(toca_fps_writes), NULL, 0, 0,
      PATCH_MANAGER_STOCK_TIME | PATCH_MANAGER_EXACT_WORDS,
      NULL, 0, NULL, toca_shared, COUNT(toca_shared)
   },
   {
      BEETLE_OPT(patch_toca_widescreen),
      "Widescreen (Restart)",
      "Widens the single-player race view and keeps the instruments in "
      "proportion. Auto follows Widescreen (Hint).",
      pm_widescreen_values, toca_wide_writes, toca_wide_code,
      TOCA_WIDE_CODE, 0x8080C008u, 0x8080C018u,
      NULL, 0,
      COUNT(toca_wide_code), 10, COUNT(pm_widescreen_values),
      COUNT(toca_wide_writes), NULL, 0, 0,
      PATCH_MANAGER_WIDESCREEN | PATCH_MANAGER_WIDESCREEN_IN |
      PATCH_MANAGER_EXACT_WORDS,
      NULL, 0, PM_WIDESCREEN_AUTO
   },
   {
      BEETLE_OPT(patch_toca_geometry),
      "Geometry Correction",
      "Internal corrects vertex positions and texture perspective for this "
      "game independently of the PGXP settings. PGXP uses those settings.",
      pm_geometry_values, NULL, NULL, 0, 0, 0, NULL, 0,
      0, 0, COUNT(pm_geometry_values), 0, NULL, 0, 0, 0
   },
   {
      BEETLE_OPT(patch_toca_opt),
      "Code Optimizations", CO_INFO_WAITS(""),
      pm_on_values, NULL, NULL, 0, 0, 0, NULL, 0,
      0, 0, COUNT(pm_on_values), 0, NULL, 0, 0, 0, NULL, 0,
      "enabled", toca_shared, COUNT(toca_shared)
   },
   {
      BEETLE_OPT(patch_toca_distance),
      "Draw Distance",
      "Draws more distant track and scenery in single-player races at "
      "a higher CPU cost.",
      toca_distance_values, toca_distance_writes, toca_distance_code,
      TOCA_DISTANCE_CODE, 0x8080C000u, 0x8080C000u, NULL, 0,
      COUNT(toca_distance_code), 2, COUNT(toca_distance_values),
      COUNT(toca_distance_writes), NULL, 0, 0, PATCH_MANAGER_EXACT_WORDS
   }
};

static const patch_manager_game_t patch_manager_games[] = {
   {"SLUS-01222", cmr2_us_patches, COUNT(cmr2_us_patches)},
   {"SLPS-02878", cmr2_jp_patches, COUNT(cmr2_jp_patches)},
   {"SLES-02605", cmr2_eu_patches, COUNT(cmr2_eu_patches)},
   {"SLUS-00611", toca_patches, COUNT(toca_patches)},
   {"SCUS-94228", spyro_us_patches, COUNT(spyro_us_patches)},
   {"SCES-01438", spyro_eu_patches, COUNT(spyro_eu_patches)},
   {"SCPS-10083", spyro_jp_patches, COUNT(spyro_jp_patches)},
   {"SCPS-10085", spyro_jp_patches, COUNT(spyro_jp_patches)},
   {"SCUS-94300", scus94300_patches, COUNT(scus94300_patches)},
   {"SCES-00001", sces00001_patches, COUNT(sces00001_patches)},
   {"SLPS-00001", slps00001_patches, COUNT(slps00001_patches)},
   {"SLUS-90049", slus90049_patches, COUNT(slus90049_patches)},
   {"SCUS-94301", scus94301_patches, COUNT(scus94301_patches)},
   {"SLUS-00214", slus00214_patches, COUNT(slus00214_patches)},
   {"SCES-00242", sces00242_patches, COUNT(sces00242_patches)},
   /* the first Japanese disc and its Rev 1 (rrr_slps00150_patches.h):
    * VSync()'s second word, which differs between them */
   {"SLPS-00150", slps00150_patches, COUNT(slps00150_patches),
      &slps00150r1_game, 0x80063B40u, 0x8C426C1Cu},
   {"SLUS-00324", burning_road_us_patches, COUNT(burning_road_us_patches)},
   {"SLES-00345", burning_road_eu_patches, COUNT(burning_road_eu_patches)},
   {"SLPS-00518", burning_road_jp_patches, COUNT(burning_road_jp_patches)},
   {"SLUS-Z000Z", lane_patches, COUNT(lane_patches)},
   {"SLES-Z000Z", lane_patches, COUNT(lane_patches)},
   {"SCUS-94163", scus94163_patches, COUNT(scus94163_patches)},
   /* discs 2 and 3: the same executable (SCUS_941.64/.65 byte for byte
    * SCUS_941.63) and the same modules, so the same patch */
   {"SCUS-94164", scus94163_patches, COUNT(scus94163_patches)},
   {"SCUS-94165", scus94163_patches, COUNT(scus94163_patches)},
   /* the European discs: 1 is SCES_008.67 (checked); 2 and 3 are
    * SCES-10867 and SCES-20867, the executable assumed byte for byte the
    * first's as the American discs' are */
   {"SCES-00867", scus94163_pal_patches, COUNT(scus94163_pal_patches)},
   {"SCES-10867", scus94163_pal_patches, COUNT(scus94163_pal_patches)},
   {"SCES-20867", scus94163_pal_patches, COUNT(scus94163_pal_patches)},
   /* the Japanese discs: disc 1 of each checked; discs 2 and 3 are
    * assumed to have its executable, and their words are looked at before
    * any is written */
   {"SLPS-00700", slps00700_patches, COUNT(slps00700_patches)},
   {"SLPS-00701", slps00700_patches, COUNT(slps00700_patches)},
   {"SLPS-00702", slps00700_patches, COUNT(slps00700_patches)},
   {"SLPS-01057", slps01057_patches, COUNT(slps01057_patches)},
   {"SLPS-01058", slps01057_patches, COUNT(slps01057_patches)},
   {"SLPS-01059", slps01057_patches, COUNT(slps01057_patches)}
};

#define PATCH_MANAGER_MAX_PATCHES 8

static const patch_manager_game_t *pm_game;
/* The game the frontend set: pm_game is it or one of its others */
static const patch_manager_game_t *pm_base;
/* Only a complete mapping can run guest code that uses patch memory.
 * The code can use buffers anywhere in the window. */
static uint8_t *pm_mem;
uint32_t patch_manager_widescreen_scale;
float patch_manager_widescreen_aspect;
/* The ready 16:9 patch's state word, lent to the GTE, NULL for none */
const uint32_t *patch_manager_widescreen_word;
/* That patch's state address, 0 while none is in and ready */
static uint32_t pm_widescreen_state;
/* Bit n: patch n needs patch memory (see pm_needs_patch_memory) */
static unsigned pm_needs_mem;
/* The game's console is a PAL one */
static int pm_pal;
static const spyro_layout_t *pm_spyro;
/* For each patch of the game 1 + the value it is set to, 0 for off */
static unsigned pm_selected[PATCH_MANAGER_MAX_PATCHES];
/* The scale (Q16) a widescreen patch set to Auto takes, 0 for none */
static uint32_t pm_widescreen_hint;
/* Whether the patch is in the game's memory, as the last frame found it:
 * what it asks of the console counts only then. Until the game's code is
 * there the console runs as its own, the BIOS's start included */
static unsigned char pm_in[PATCH_MANAGER_MAX_PATCHES];
/* what a group is written over, as it was at the last sync
 * (pm_group_settled) */
#define PM_MAX_GROUPS 32u
static uint32_t pm_group_mark[PATCH_MANAGER_MAX_PATCHES][PM_MAX_GROUPS];
static unsigned char pm_group_marked[PATCH_MANAGER_MAX_PATCHES][PM_MAX_GROUPS];
/* patch_manager_free_ranges' */
#define PM_FREE_MAX 8
static uint32_t pm_free_lo[PM_FREE_MAX];
static uint32_t pm_free_len[PM_FREE_MAX];
static unsigned pm_free_n;

static void pm_free_add(uint32_t lo, unsigned words)
{
   if (words && pm_free_n < PM_FREE_MAX)
   {
      pm_free_lo[pm_free_n]  = lo;
      pm_free_len[pm_free_n] = 4 * words;
      pm_free_n++;
   }
}

/* The CPU takes few ranges (CPU_FREE_RANGES): the code in patch memory,
 * all of it a patch's, is one range from the first to the end of the
 * last, which no game code is in; code elsewhere (code2 in the game's
 * memory) a range each */
unsigned patch_manager_free_ranges(uint32_t *lo, uint32_t *len, unsigned max)
{
   unsigned i, n = 0;
   uint32_t mem_lo = 0, mem_end = 0;
   int mem = -1;
   for (i = 0; i < pm_free_n; i++)
   {
      uint32_t at = pm_free_lo[i] & 0x1FFFFFFFu;
      if (at >= PATCH_MANAGER_MEM_BASE
            && at - PATCH_MANAGER_MEM_BASE < PATCH_MANAGER_MEM_SIZE)
      {
         if (mem < 0 || pm_free_lo[i] < mem_lo)
            mem_lo = pm_free_lo[i];
         if (mem < 0 || pm_free_lo[i] + pm_free_len[i] > mem_end)
            mem_end = pm_free_lo[i] + pm_free_len[i];
         if (mem < 0 && n < max)
            mem = (int)n++;
      }
      else if (n < max)
      {
         lo[n]  = pm_free_lo[i];
         len[n] = pm_free_len[i];
         n++;
      }
   }
   if (mem >= 0)
   {
      lo[mem]  = mem_lo;
      len[mem] = mem_end - mem_lo;
   }
   return n;
}

static int pm_word_of(const patch_manager_write_t *writes, unsigned n,
      uint32_t address, uint32_t *word)
{
   unsigned i;
   for (i = 0; i < n; i++)
      if (((writes[i].address ^ address) & 0x1FFFFFFFu) == 0
            && writes[i].value == *word)
      {
         *word = writes[i].original;
         return 1;
      }
   return 0;
}

uint32_t patch_manager_game_word(uint32_t address, uint32_t word)
{
   unsigned i, g;

   if (!pm_game)
      return word;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_patch_t *p = &pm_game->patches[i];

      if (!pm_in[i])
         continue;
      if (pm_word_of(p->writes, p->num_writes, address, &word))
         return word;
      for (g = 0; g < p->num_groups; g++)
         if (pm_word_of(p->groups[g].writes, p->groups[g].num_writes,
                  address, &word))
            return word;
   }
   return word;
}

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

static uint32_t pm_patch_offset(uint32_t address)
{
   return (address & 0x1FFFFFFCu) - PATCH_MANAGER_MEM_BASE;
}

/* Code in main RAM can still use patch memory for its state, a second
 * stretch of code or a group. Keep all the patch's hooks out together. */
static int pm_needs_patch_memory(const patch_manager_patch_t *p)
{
   unsigned i;
   if (pm_patch_offset(p->code_address) < PATCH_MANAGER_MEM_SIZE
         || pm_patch_offset(p->code2_address) < PATCH_MANAGER_MEM_SIZE
         || pm_patch_offset(p->state_address) < PATCH_MANAGER_MEM_SIZE
         || pm_patch_offset(p->param_address) < PATCH_MANAGER_MEM_SIZE)
      return 1;
   for (i = 0; i < p->num_groups; i++)
      if (pm_patch_offset(p->groups[i].code_address) < PATCH_MANAGER_MEM_SIZE)
         return 1;
   return 0;
}

const uint32_t *patch_manager_race_view;

/* A saved draw can still be using its old projection when a setting
 * has already changed for future draws. */
static void pm_lend_race_view(void)
{
   patch_manager_race_view = pm_mem && pm_game && pm_game->patches == toca_patches
      ? (const uint32_t *)(pm_mem + 0xC004) : NULL;
}

void patch_manager_set_game(const patch_manager_game_t *game)
{
   unsigned i;

   pm_game = game;
   pm_base = game;
   pm_lend_race_view();
   pm_spyro = !game ? NULL
      : game->patches == spyro_us_patches ? &spyro_us_layout
      : game->patches == spyro_eu_patches ? &spyro_eu_layout
      : game->patches == spyro_jp_patches ? &spyro_jp_layout : NULL;
   memset(pm_group_marked, 0, sizeof(pm_group_marked));
   patch_manager_widescreen_scale = 0;
   patch_manager_widescreen_aspect = 0.0f;
   patch_manager_widescreen_word = NULL;
   pm_widescreen_state = 0;
   pm_needs_mem = 0;
   for (i = 0; game && i < game->num_patches
         && i < PATCH_MANAGER_MAX_PATCHES; i++)
      if (pm_needs_patch_memory(&game->patches[i]))
         pm_needs_mem |= 1u << i;
   memset(pm_selected, 0, sizeof(pm_selected));
   memset(pm_in, 0, sizeof(pm_in));
   pm_free_n = 0;
}

const patch_manager_game_t *patch_manager_game(void)
{
   return pm_base;
}

void patch_manager_set_pal(int pal)
{
   pm_pal = pal;
}

/* Unlocked FPS Type: 0 Interpolated (the game's own pace, pictures in
 * between), 1 Real (the game's logic ticks at the rate) */
static int pm_fps_real;
/* The most a group whose words are in needs (its cpu_percent) */
static unsigned pm_group_cpu;

void patch_manager_set_fps_type(int real)
{
   pm_fps_real = real != 0;
}

int patch_manager_fps_real(void)
{
   return pm_fps_real;
}

int patch_manager_group_real(const patch_manager_group_t *group)
{
   return pm_fps_real && group && group->real;
}

int patch_manager_has_fps_type(const patch_manager_game_t *game)
{
   unsigned i;
   if (!game)
      return 0;
   for (i = 0; i < game->num_patches; i++)
      if (game->patches[i].flags & PATCH_MANAGER_FPS_TYPE)
         return 1;
   return 0;
}

const patch_manager_value_t *patch_manager_values(
      const patch_manager_patch_t *patch, unsigned *count)
{
   if (pm_pal && patch->values_pal)
   {
      *count = patch->num_values_pal;
      return patch->values_pal;
   }
   *count = patch->num_values;
   return patch->values;
}

/* The console's main RAM: PATCH_MANAGER_EXPANSION_RAM wants 8 MiB */
static uint32_t pm_ram_size = 0x200000u;

/* Textures drawn in perspective: PATCH_MANAGER_PERSPECTIVE_PARAM */
static int pm_perspective;

/* A patch of the game with the flag is on: the memory past 2 MiB may be
 * used (PATCH_MANAGER_EXPANSION_RAM wants 8 MiB of its own), or the disc
 * image may be read (PATCH_MANAGER_IMAGE_READ) */
static int pm_flag_on(unsigned flag)
{
   unsigned i;

   if (!pm_game)
      return 0;
   /* the setting as it was chosen, so that a patch which is in because
    * another wants it does not turn that other one on in its turn */
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
      if ((pm_game->patches[i].flags & flag) && pm_selected[i])
         return 1;
   return 0;
}

static int pm_resident(void)
{
   return pm_ram_size >= 0x800000u
      && pm_flag_on(PATCH_MANAGER_EXPANSION_RAM);
}

int patch_manager_image_read(void)
{
   return pm_flag_on(PATCH_MANAGER_IMAGE_READ);
}

/* What a patch's param word holds at a value: its param, with
 * PATCH_MANAGER_RAM_PARAM whether the console has 8 MiB, and with
 * PATCH_MANAGER_PERSPECTIVE_PARAM whether textures are in perspective */
static uint32_t pm_param(const patch_manager_patch_t *p,
      const patch_manager_value_t *v)
{
   uint32_t param = v->param;
   if ((p->flags & PATCH_MANAGER_RAM_PARAM) && pm_ram_size >= 0x800000u)
      param |= PATCH_MANAGER_PARAM_8MB;
   if ((p->flags & PATCH_MANAGER_PERSPECTIVE_PARAM) && pm_perspective)
      param |= PATCH_MANAGER_PARAM_PERSPECTIVE;
   if ((p->flags & PATCH_MANAGER_RESIDENT_PARAM) && pm_resident())
      param |= PATCH_MANAGER_PARAM_RESIDENT;
   return param;
}

void patch_manager_set_perspective(int on)
{
   pm_perspective = on != 0;
}

void patch_manager_set_ram_size(uint32_t size)
{
   pm_ram_size = size;
}

/* Keep the requested option across a change of mapping. Only settings
 * the machine can apply count towards the aspect, rate and clocks. */
static const patch_manager_value_t *pm_value(unsigned patch)
{
   unsigned n, sel = pm_selected[patch];
   /* A patch whose words another patch's work needs is in while that
    * other one is on, this one's own setting off: the words are the same
    * ones either way, and only one patch may own a word of the game */
   if (!sel && (pm_game->patches[patch].flags
            & PATCH_MANAGER_ON_WITH_RESIDENT) && pm_resident())
      sel = 1;
   if (!sel || (!pm_mem && ((pm_needs_mem >> patch) & 1u)))
      return NULL;
   return &patch_manager_values(&pm_game->patches[patch], &n)[sel - 1];
}

static void pm_update_widescreen(void)
{
   unsigned i;
   patch_manager_widescreen_scale  = 0;
   patch_manager_widescreen_aspect = 0.0f;
   if (!pm_game)
      return;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value(i);
      if (!v || !(pm_game->patches[i].flags & PATCH_MANAGER_WIDESCREEN)
            || !v->param)
         continue;
      if ((pm_game->patches[i].flags & PATCH_MANAGER_WIDESCREEN_IN)
            && (pm_game->patches[i].state_address
               ? pm_game->patches[i].state_address != pm_widescreen_state
               : !pm_in[i]))
         continue;
      patch_manager_widescreen_scale = v->param;
      /* the aspect exactly where it is one of the core's */
      switch (v->param)
      {
         case 54613u: patch_manager_widescreen_aspect = 16.0f / 10.0f; break;
         case 49152u: patch_manager_widescreen_aspect = 16.0f / 9.0f;  break;
         case 36864u: patch_manager_widescreen_aspect = 64.0f / 27.0f; break;
         case 24576u: patch_manager_widescreen_aspect = 32.0f / 9.0f;  break;
         default:
            patch_manager_widescreen_aspect =
               (float)(4.0 * 65536.0 / (3.0 * v->param));
      }
   }
}

/* Lend the state word straight out of patch memory: the GTE tests it
 * per vertex without a call or a copy */
static void pm_lend_widescreen(void)
{
   uint32_t offset = pm_patch_offset(pm_widescreen_state);
   patch_manager_widescreen_word = pm_widescreen_state && pm_mem
         && offset < PATCH_MANAGER_MEM_SIZE
      ? (const uint32_t *)(pm_mem + offset) : NULL;
}

void patch_manager_set_memory(uint8_t *mem, uint32_t size)
{
   pm_mem = size >= PATCH_MANAGER_MEM_SIZE ? mem : NULL;
   pm_lend_race_view();
   pm_update_widescreen();
   pm_lend_widescreen();
}

/* A PAL list's strings before they were the NTSC list's: each and its
 * counterpart (patch_manager_select) */
static const char *const pm_pal_old_values[][2] = {
   {"49.76", "59.83"}, {"50", "60"}, {"75", "90"}, {"99.52", "119.65"},
   {"100", "120"}
};

void patch_manager_select(unsigned patch, const char *value)
{
   const patch_manager_patch_t *p;
   const patch_manager_value_t *values;
   unsigned i, n;

   if (!pm_game || patch >= pm_game->num_patches
         || patch >= PATCH_MANAGER_MAX_PATCHES)
      return;
   p                 = &pm_game->patches[patch];
   pm_selected[patch] = 0;
   if (value && (p->flags & PATCH_MANAGER_WIDESCREEN)
         && !strcmp(value, PM_WIDESCREEN_AUTO))
   {
      /* Auto: the value of the hint's scale, off without one */
      values = patch_manager_values(p, &n);
      for (i = 0; i < n && pm_widescreen_hint; i++)
         if (values[i].param == pm_widescreen_hint)
            pm_selected[patch] = i + 1;
      value = NULL;
   }
   if (value && (!(p->flags & PATCH_MANAGER_EXPANSION_RAM)
         || pm_ram_size >= 0x800000u))
   {
      values = patch_manager_values(p, &n);
      for (i = 0; i < n; i++)
         if (!strcmp(values[i].value, value))
            pm_selected[patch] = i + 1;
      /* A PAL list's values are the NTSC list's strings with the PAL
       * rates as their labels, so one options file means the same on
       * every disc of a game; the strings PAL lists had before are taken
       * as their counterparts (a frontend may pass a saved one on) */
      for (i = 0; !pm_selected[patch] && i < COUNT(pm_pal_old_values); i++)
         if (!strcmp(value, pm_pal_old_values[i][0]))
         {
            unsigned k;
            for (k = 0; k < n; k++)
               if (!strcmp(values[k].value, pm_pal_old_values[i][1]))
                  pm_selected[patch] = k + 1;
         }
   }

   /* The frontend aspect is selected before the game is ready to patch. */
   if (p->flags & PATCH_MANAGER_WIDESCREEN)
      pm_update_widescreen();
}

void patch_manager_set_widescreen_hint(uint32_t scale)
{
   pm_widescreen_hint = scale;
}

int patch_manager_has_widescreen(void)
{
   unsigned i;
   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches; i++)
      if (pm_game->patches[i].flags & PATCH_MANAGER_WIDESCREEN)
         return 1;
   return 0;
}

/* The setting of a patch that is in */
int patch_manager_any_in(void)
{
   unsigned i;

   for (i = 0; i < PATCH_MANAGER_MAX_PATCHES; i++)
      if (pm_in[i] || (pm_selected[i] && pm_value(i)))
         return 1;
   return 0;
}

static const patch_manager_value_t *pm_value_in(unsigned patch)
{
   return pm_in[patch] ? pm_value(patch) : NULL;
}

static double pm_value_rate(const patch_manager_value_t *v, double console)
{
   return v->millihertz ? v->millihertz / 1000.0
      : console * v->fields / 60.0;
}

unsigned patch_manager_geometry(void)
{
   unsigned i, g = 0;
   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value(i);
      if (v && v->geometry > g)
         g = v->geometry;
   }
   return g;
}

int patch_manager_stock_time(double console, unsigned *presents,
      unsigned *fields)
{
   unsigned i;
   int found   = 0;
   double best = 0.0;

   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value_in(i);
      double r;
      if (!v || (!v->fields && !v->millihertz))
      {
         /* the console's own rate, where the patch keeps its time: one
          * picture a field */
         if (v && (pm_game->patches[i].flags & PATCH_MANAGER_STOCK_TIME)
               && !found)
         {
            *presents = 1;
            *fields   = 1;
            found     = 1;
            best      = console;
         }
         continue;
      }
      r = pm_value_rate(v, console);
      if (found && r <= best)
         continue;
      /* the highest rate is the console's (patch_manager_rate): its patch
       * says whose time that is */
      best  = r;
      found = 0;
      if (!(pm_game->patches[i].flags & PATCH_MANAGER_STOCK_TIME))
         continue;
      found = 1;
      if (v->presents && v->present_fields)
      {
         *presents = v->presents;
         *fields   = v->present_fields;
      }
      else
      {
         unsigned halves = (unsigned)(2.0 * r / console + 0.5);
         if (halves < 2)
            halves = 2;
         *presents = (halves & 1) ? halves : halves / 2;
         *fields   = (halves & 1) ? 2 : 1;
      }
   }
   return found;
}

double patch_manager_rate(double console)
{
   unsigned i;
   double rate = console;

   if (!pm_game)
      return console;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_value_t *v = pm_value_in(i);
      double r;
      if (!v || (!v->fields && !v->millihertz))
         continue;
      r = pm_value_rate(v, console);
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
      const patch_manager_value_t *v = pm_value_in(i);
      if (v && v->cpu_percent > percent)
         percent = v->cpu_percent;
      if (v && v->real_den && pm_fps_real
            && (pm_game->patches[i].flags & PATCH_MANAGER_FPS_TYPE)
            && v->real_cpu_percent > percent)
         percent = v->real_cpu_percent;
   }
   /* what a part of the game that is in memory needs */
   if (pm_group_cpu > percent)
      percent = pm_group_cpu;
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
      const patch_manager_value_t *v = pm_value_in(i);
      if (v && v->gpu_shift > shift)
         shift = v->gpu_shift;
   }
   return shift;
}

#define PATCH_MANAGER_MAX_LOOPS 32

static patch_manager_loop_t pm_loops[PATCH_MANAGER_MAX_LOOPS];

unsigned patch_manager_loops(const patch_manager_loop_t **loops)
{
   unsigned i, j, i2, j2, k, n = 0;

   *loops = NULL;
   if (!pm_game)
      return 0;
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
      for (j = 0; pm_value(i) && j < pm_game->patches[i].num_shared; j++)
      {
         const patch_manager_shared_t *s = pm_game->patches[i].shared[j];
         int seen = 0;

         /* once, however many of the patches set on list it */
         for (i2 = 0; i2 <= i; i2++)
            for (j2 = 0; pm_value(i2)
                  && j2 < pm_game->patches[i2].num_shared; j2++)
               if (pm_game->patches[i2].shared[j2] == s
                     && (i2 < i || j2 < j))
                  seen = 1;
         for (k = 0; !seen && k < s->num_loops
               && n < PATCH_MANAGER_MAX_LOOPS; k++)
            pm_loops[n++] = s->loops[k];
      }
   if (n)
      *loops = pm_loops;
   return n;
}

/* An unmapped patch address must never alias a word of main RAM. */
static uint8_t *pm_word(uint8_t *ram, uint32_t address)
{
   uint32_t offset = pm_patch_offset(address);
   if (offset < PATCH_MANAGER_MEM_SIZE)
      return pm_mem ? pm_mem + offset : NULL;
   return ram + (address & 0x1FFFFCu);
}

/* The console's memory is little-endian on every host */
static uint32_t pm_read(const uint8_t *ram, uint32_t address)
{
   const uint8_t *p = pm_word((uint8_t *)ram, address);
   if (!p)
      return 0;
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

int patch_manager_project_far(void)
{
   return pm_game && (pm_game->patches == cmr2_us_patches
         || pm_game->patches == cmr2_jp_patches
         || pm_game->patches == cmr2_eu_patches)
      && pm_read(NULL, CMR2_PROJECT_FAR) == 1;
}

const patch_manager_crop_t *patch_manager_widescreen_crop(void)
{
   return patch_manager_widescreen_scale && pm_spyro ? &pm_spyro->crop : NULL;
}

int patch_manager_widescreen_project(void)
{
   return patch_manager_widescreen_word && *patch_manager_widescreen_word;
}

static int pm_ready(const uint8_t *ram, const patch_manager_ready_t *r)
{
   uint32_t word;
   if (!r->mask)
      return 1;
   word = pm_read(ram, r->address) & r->mask;
   return r->value ? word == r->value : word != 0;
}

static void pm_write(uint8_t *ram, uint32_t address, uint32_t value)
{
   uint8_t *p = pm_word(ram, address);
   if (!p)
      return;
   p[0]       = (uint8_t)value;
   p[1]       = (uint8_t)(value >> 8);
   p[2]       = (uint8_t)(value >> 16);
   p[3]       = (uint8_t)(value >> 24);
}

/* The terrain passes subtract the camera after shifting it right by
 * two (detail) or four (distant mesh). Rotate the missing fraction
 * into the three Q12 accumulators. The game packs (-Y, -Z, X) and
 * adds signed VX to VY << 16, borrowing one from VY for negative VX.
 * Undo that borrow in the same units as the missing translation. */
void patch_manager_project_terrain(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc)
{
   const uint8_t *camera;
   int mask, scale, x, y, z;
   unsigned i;

   if (!pm_spyro || !pm_value_in(0))
      return;

   switch (instr)
   {
      case PATCH_MANAGER_RTPS_FAR:
         mask = 15;
         scale = 1;
         break;
      case PATCH_MANAGER_RTPS_TERRAIN:
         mask = 3;
         scale = 4;
         break;
      case PATCH_MANAGER_RTPS_X16:
      case PATCH_MANAGER_RTPS_CLOSE_X16:
         mask = 3;
         scale = 64;
         break;
      default:
         return;
   }

   camera = ram + (pm_spyro->camera & 0x1fffff);
   /* Use sixteenths throughout so each row has a constant divisor.
    * Divide after rotation to keep fractions and truncate toward zero. */
   x = (camera[4] & mask) * scale;
   y = ((camera[8] & mask) + (vx < 0 ? mask + 1 : 0)) * scale;
   z = -(camera[0] & mask) * scale;
   for (i = 0; i < 3; i++)
   {
      uint32_t a = rotation[i * 3 / 2];
      uint32_t b = rotation[i * 3 / 2 + 1];
      int dx = (int16_t)(i == 1 ? a >> 16 : a);
      int dy = (int16_t)(i == 1 ? b : a >> 16);
      int dz = (int16_t)(i == 1 ? b >> 16 : b);
      acc[i] += (dx * x + dy * y + dz * z) / 16;
   }
}

/* Spyro emits packets upwards and sprites downwards in each frame's
 * arena. Charge only an actual winding change, once there is room for
 * it. The budget belongs to the frame and survives a state load. */
int patch_manager_take_winding(uint8_t *ram)
{
   uint32_t limit, cursor, sprites, budget;

   if (!pm_spyro || !pm_value_in(0))
      return 0;
   limit = pm_read(ram, pm_spyro->limit);
   if (limit != SPYRO_ARENA_FIRST + SPYRO_ARENA_SIZE &&
         limit != SPYRO_ARENA_SECOND + SPYRO_ARENA_SIZE)
      return 0;
   cursor = pm_read(ram, pm_spyro->cursor);
   sprites = pm_read(ram, pm_spyro->sprites);
   if (cursor < limit - SPYRO_ARENA_SIZE || sprites > limit ||
         sprites <= cursor || sprites - cursor < 0x4000u ||
         pm_read(ram, pm_spyro->overflow))
      return 0;
   budget = pm_read(ram, SPYRO_WINDING_BUDGET);
   if (!budget || budget > SPYRO_WINDING_MAX)
      return 0;
   pm_write(ram, SPYRO_WINDING_BUDGET, budget - 1);
   return 1;
}

/* Is from in this version's code, its first stretch or its second */
static int pm_in_code(const patch_manager_patch_t *p, uint32_t from)
{
   return (from >= p->code_address
            && from < p->code_address + 4 * p->code_words)
      || (p->code2_words && from >= p->code2_address
            && from < p->code2_address + 4 * p->code2_words);
}

/* Where an earlier version's code at old ends at the most: at the next
 * code that comes after it, this version's or another earlier one's,
 * which it did not reach into; past all of them, as long as this one's.
 * An earlier version's code can be longer than this one's */
static uint32_t pm_old_code_end(const patch_manager_patch_t *p, uint32_t old)
{
   uint32_t end = 0;
   unsigned i;
   if (p->code_address > old)
      end = p->code_address;
   if (p->code2_words && p->code2_address > old
         && (!end || p->code2_address < end))
      end = p->code2_address;
   for (i = 0; i < p->num_old_code_addresses; i++)
      if (p->old_code_addresses[i] > old
            && (!end || p->old_code_addresses[i] < end))
         end = p->old_code_addresses[i];
   return end ? end : old + 4 * p->code_words;
}

/* Is word what an earlier version of the patch, with its code at one of
 * the old addresses, put where this one puts value: a jal (or a j) into
 * that code. Not always to the entry point this one's goes to: a version
 * can give a site an entry point of its own that an earlier one led
 * elsewhere from */
static int pm_is_old_value(const patch_manager_patch_t *p, uint32_t value,
      uint32_t word)
{
   uint32_t target = 0x80000000u | ((value & 0x03FFFFFFu) << 2);
   uint32_t from   = 0x80000000u | ((word & 0x03FFFFFFu) << 2);
   unsigned i;

   /* this version's word leads into its code by the same kind of jump */
   if (((word >> 26) != 2 && (word >> 26) != 3)
         || (value >> 26) != (word >> 26) || !pm_in_code(p, target))
      return 0;
   for (i = 0; i < p->num_old_code_addresses; i++)
      if (from >= p->old_code_addresses[i]
            && from < pm_old_code_end(p, p->old_code_addresses[i]))
         return 1;
   /* or a jump elsewhere into this code: a version with words added
    * after an earlier one's, which lie where they did, can lead a word of
    * the game's to another entry point than that one had */
   return pm_in_code(p, from);
}

/* An earlier version's constant: a site where this version changes only
 * the immediate of the game's instruction (a distance, a count) holds
 * that instruction with another immediate. Without this a state saved
 * with an earlier version's constant keeps that version in for good,
 * on or off */
static int pm_is_old_constant(uint32_t value, uint32_t original,
      uint32_t word)
{
   return (value & 0xFFFF0000u) == (original & 0xFFFF0000u)
      && (word & 0xFFFF0000u) == (value & 0xFFFF0000u);
}

#define PM_ORIGINAL 0
#define PM_CURRENT  1
#define PM_ANY      2

/* Does every write of the patch find the word it replaces (PM_ORIGINAL),
 * the word it puts there (PM_CURRENT), or that or an earlier version's
 * (PM_ANY)? */
static int pm_words_are(const uint8_t *ram, const patch_manager_patch_t *p,
      const patch_manager_write_t *writes, unsigned num_writes, int which)
{
   unsigned i;
   int patched = 0;

   for (i = 0; i < num_writes; i++)
   {
      uint32_t word = pm_read(ram, writes[i].address);

      if (which == PM_ORIGINAL)
      {
         if (word != writes[i].original)
            return 0;
      }
      else if (word == writes[i].value)
         patched = 1;
      else if (which == PM_CURRENT)
         return 0;
      /* an earlier version's word, or the game's own where an earlier
       * version had no word of its own */
      else if (pm_is_old_value(p, writes[i].value, word))
         patched = 1;
      else if (word != writes[i].original && !(p->flags & PATCH_MANAGER_EXACT_WORDS)
            && pm_is_old_constant(writes[i].value, writes[i].original,
               word))
         patched = 1;
      else if (word != writes[i].original)
         return 0;
   }
   return which == PM_ORIGINAL || patched;
}

static int pm_writes_are(const uint8_t *ram, const patch_manager_patch_t *p,
      int which)
{
   /* a patch of groups alone has no words of the game's to look at: it is
    * in where it is on */
   if (!p->num_writes)
      return 1;
   return pm_words_are(ram, p, p->writes, p->num_writes, which);
}

static void pm_write_words(uint8_t *ram, const patch_manager_write_t *writes,
      unsigned num_writes, int on,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned i;

   for (i = 0; i < num_writes; i++)
   {
      pm_write(ram, writes[i].address,
            on ? writes[i].value : writes[i].original);
      code_written(writes[i].address, 1);
   }
}

static void pm_write_all(uint8_t *ram, const patch_manager_patch_t *p, int on,
      void (*code_written)(uint32_t address, uint32_t words))
{
   pm_write_words(ram, p->writes, p->num_writes, on, code_written);
}

/* A group's code where it differs, from the first word that does */
static void pm_group_code(uint8_t *ram, const patch_manager_group_t *grp,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned j;

   for (j = 0; j < grp->code_words; j++)
      if (pm_read(ram, grp->code_address + 4 * j) != grp->code[j])
         break;
   if (j == grp->code_words)
      return;
   for (; j < grp->code_words; j++)
      pm_write(ram, grp->code_address + 4 * j, grp->code[j]);
   code_written(grp->code_address, grp->code_words);
}

/* Whether a Real group of the patch is in: the Real type, and the patch's
 * setting has a Real */
static int pm_real_group_in(const patch_manager_patch_t *p)
{
   const patch_manager_value_t *v;
   if (!pm_fps_real || !pm_game)
      return 0;
   v = pm_value((unsigned)(p - pm_game->patches));
   return v && v->real_den;
}

/* A group's part of the game is loaded over the last one's, in pieces:
 * its words can be the ones looked for while the rest of it is still
 * being written (a loader of the game's own, which copies what it has
 * written already). A word put in then is copied with it, and the copy
 * is a way into the group's code from somewhere the code knows nothing
 * of. So a group goes in only once what it writes over has stopped
 * changing: the part it covers, a word every 16, as it was at the last
 * sync. */
static uint32_t pm_group_span_mark(const uint8_t *ram,
      const patch_manager_group_t *grp)
{
   uint32_t lo = 0xFFFFFFFFu, hi = 0u, a, step, mark = 2166136261u;
   unsigned i;

   for (i = 0; i < grp->num_writes; i++)
   {
      const uint32_t at = grp->writes[i].address;
      if (at < lo)
         lo = at;
      if (at > hi)
         hi = at;
   }
   if (lo > hi)
      return mark;
   /* a word every so many, at most 1024 of them across the part */
   step = ((hi - lo) / 1024u) & ~3u;
   if (step < 4u)
      step = 4u;
   for (a = lo; a <= hi; a += step)
      mark = (mark ^ pm_read(ram, a)) * 16777619u;
   return mark;
}

/* True once the group's part has been the same at two syncs in a row */
static int pm_group_settled(const uint8_t *ram,
      const patch_manager_patch_t *p, unsigned g,
      const patch_manager_group_t *grp)
{
   unsigned pi;
   uint32_t mark;

   if (!pm_game || g >= PM_MAX_GROUPS)
      return 1;
   pi = (unsigned)(p - pm_game->patches);
   if (pi >= PATCH_MANAGER_MAX_PATCHES)
      return 1;
   mark = pm_group_span_mark(ram, grp);
   if (pm_group_marked[pi][g] && pm_group_mark[pi][g] == mark)
      return 1;
   pm_group_marked[pi][g] = 1;
   pm_group_mark[pi][g]   = mark;
   return 0;
}

/* The patch's groups: each in while its part of the game is, the patch on
 * and its own writes in; out with the patch */
static void pm_groups(uint8_t *ram, const patch_manager_patch_t *p, int on,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned g;

   for (g = 0; g < p->num_groups; g++)
   {
      const patch_manager_group_t *grp = &p->groups[g];

      if (!on || (grp->real && !pm_real_group_in(p)))
      {
         if (pm_words_are(ram, p, grp->writes, grp->num_writes, PM_ANY))
            pm_write_words(ram, grp->writes, grp->num_writes, 0,
                  code_written);
      }
      else if (!pm_ready(ram, &grp->ready))
         continue;
      else if (pm_words_are(ram, p, grp->writes, grp->num_writes,
               PM_ORIGINAL)
            || (!pm_words_are(ram, p, grp->writes, grp->num_writes,
                  PM_CURRENT)
               && pm_words_are(ram, p, grp->writes, grp->num_writes,
                  PM_ANY)))
      {
         if (!pm_group_settled(ram, p, g, grp))
            continue;
         /* the code first, then the way into it */
         pm_group_code(ram, grp, code_written);
         pm_write_words(ram, grp->writes, grp->num_writes, 1, code_written);
      }
      else if (pm_words_are(ram, p, grp->writes, grp->num_writes,
               PM_CURRENT))
         /* in: its code again if the part wrote over it */
         pm_group_code(ram, grp, code_written);
   }
}

/* The second stretch of code: its words where they differ */
static void pm_code2(uint8_t *ram, const patch_manager_patch_t *p,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned j;
   int any = 0;

   for (j = 0; j < p->code2_words; j++)
      if (pm_read(ram, p->code2_address + 4 * j) != p->code2[j])
      {
         pm_write(ram, p->code2_address + 4 * j, p->code2[j]);
         any = 1;
      }
   if (any)
      code_written(p->code2_address, p->code2_words);
}

static void pm_install(uint8_t *ram, const patch_manager_patch_t *p,
      const patch_manager_value_t *v,
      void (*code_written)(uint32_t address, uint32_t words), int keep)
{
   unsigned j;

   /* the code first, then the way into it; what it keeps clear, or as an
    * earlier version left it (PATCH_MANAGER_STATE_KEPT) */
   if (!keep)
      for (j = 0; j < p->state_words; j++)
         pm_write(ram, p->state_address + 4 * j, 0);
   for (j = 0; j < p->code_words; j++)
      pm_write(ram, p->code_address + 4 * j, p->code[j]);
   pm_code2(ram, p, code_written);
   if (p->code_words)
   {
      code_written(p->code_address, p->code_words);
      pm_write(ram, p->param_address, pm_param(p, v));
   }
   pm_write_all(ram, p, 1, code_written);
}

/* The game's own words back where an earlier version had words this one
 * does not, as long as they lead into that version's code */
static void pm_gone(uint8_t *ram, const patch_manager_patch_t *p,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned i, k;
   for (i = 0; i < p->num_gone; i++)
   {
      uint32_t word = pm_read(ram, p->gone[i].address);
      uint32_t from = 0x80000000u | ((word & 0x03FFFFFFu) << 2);
      if ((word >> 26) != 2 && (word >> 26) != 3)
         continue;
      for (k = 0; k < p->num_old_code_addresses; k++)
         if (from >= p->old_code_addresses[k]
               && from < pm_old_code_end(p, p->old_code_addresses[k]))
         {
            pm_write(ram, p->gone[i].address, p->gone[i].original);
            code_written(p->gone[i].address, 1);
            break;
         }
   }
}

/* Check the shared entry before installing either dependent patch.
 * An unrelated call cannot provide space for the additional packets. */
static int pm_spyro_frame_ready(const uint8_t *ram)
{
   const patch_manager_write_t *call = &pm_spyro->frame;
   uint32_t word = pm_read(ram, call->address);
   return word == call->original || word == call->value
      || pm_is_old_value(pm_game->patches, call->value, word);
}

/* One owner for the shared call, after both patches have settled.
 * The hook selects storage for the next frame only. Existing packets
 * and code can still be in use when the last option goes off. */
static void pm_spyro_frame(uint8_t *ram,
      void (*code_written)(uint32_t address, uint32_t words))
{
   const patch_manager_write_t *call = &pm_spyro->frame;
   uint32_t word = pm_read(ram, call->address);
   int on = pm_in[0] || pm_in[1];

   if (on && !pm_in[0])
   {
      const patch_manager_group_t *frame = &pm_spyro->frame_code;
      pm_group_code(ram, frame, code_written);
      pm_free_add(frame->code_address, frame->code_words);
   }
   if (word != (on ? call->value : call->original))
      pm_write_words(ram, call, 1, on, code_written);
}

/* A state can already have the skid hook and neither grid call.
 * Withdraw just the grid if its loop or shared projector changed. */
static void pm_toca_grid(uint8_t *ram, int marks,
      void (*code_written)(uint32_t address, uint32_t words))
{
   unsigned i;
   int grid = marks && pm_read(ram, 0x800540D0u) == JAL(0x8007916Cu) &&
         pm_read(ram, 0x8008A488u) == toca_grid_code[0] &&
         pm_read(ram, 0x8008A48Cu) == toca_grid_code[1] &&
         pm_read(ram, 0x8008A490u) == 0 &&
         pm_read(ram, 0x8008A494u) == 0x4A180001u &&
         pm_read(ram, 0x8008A498u) == 0xE8AE0000u;
   for (i = 0; i < COUNT(toca_grid_calls); i++)
   {
      const patch_manager_write_t *call = toca_grid_calls + i;
      uint32_t word = pm_read(ram, call->address);
      if ((word != call->original && word != call->value) ||
            pm_read(ram, call->address + 4) != 0x02C03821u)
         grid = 0;
   }
   if (grid)
   {
      pm_group_code(ram, &toca_grid, code_written);
      pm_free_add(toca_grid.code_address, toca_grid.code_words);
   }
   for (i = 0; i < COUNT(toca_grid_calls); i++)
   {
      const patch_manager_write_t *call = toca_grid_calls + i;
      if (pm_read(ram, call->address) == (grid ? call->original : call->value))
         pm_write_words(ram, call, 1, grid, code_written);
   }
}

/* An overlay can contain ordinary instructions identical to a patched
 * load or add. Require a surviving scene hook or projection tag before
 * restoring those words. For the guard band, look for one complete
 * three-vertex test. Never write through a word the overlay changed. */
static void pm_toca_restore(uint8_t *ram, const patch_manager_write_t *sites,
      unsigned count, void (*code_written)(uint32_t, uint32_t))
{
   unsigned i;
   if (sites == toca_scene_writes)
   {
      for (i = 0; i < count; i++)
      {
         unsigned op = sites[i].value >> 26; /* J, JAL or COP2 */
         if ((op == 2 || op == 3 || op == 18) &&
               pm_read(ram, sites[i].address) == sites[i].value)
            break;
      }
      if (i == count)
         return;
   }
   else if (sites == toca_bounds)
   {
      for (i = 0; i < count; i += 3)
         if (pm_words_are(ram, toca_patches, sites + i, 3, PM_CURRENT))
            break;
      if (i == count)
         return;
   }
   for (i = 0; i < count; i++)
      if (pm_read(ram, sites[i].address) == sites[i].value)
         pm_write_words(ram, sites + i, 1, 0, code_written);
}

/* Use the same origin on the game's own frames and on extra frames.
 * Either FPS Unlock or Internal geometry can own this call. Switching
 * between the two must leave an in-flight track draw alone. */
static void pm_toca_road(uint8_t *ram,
      void (*code_written)(uint32_t address, uint32_t words))
{
   const patch_manager_write_t *sites = toca_road.writes;
   unsigned n = toca_road.num_writes;
   int on = pm_mem && (pm_in[0] ||
         patch_manager_geometry() == PATCH_MANAGER_GEOMETRY_INTERNAL) &&
         pm_read(ram, 0x80078378u) == 0x02002021u; /* move a0,s0 */
   int installed = pm_words_are(ram, toca_patches, sites, n, PM_CURRENT);
   int partial = !installed && !pm_words_are(ram, toca_patches, sites, n, PM_ORIGINAL);
   int clip = on && !partial &&
         patch_manager_geometry() == PATCH_MANAGER_GEOMETRY_INTERNAL;
   /* This pass consumes the caller's saved camera independently of
    * the track split calls. Only install it as a complete group. */
   int marks = clip && pm_read(ram, 0x80078784u) == 0x00809021u && /* camera in s2 */
         pm_read(ram, 0x800787F8u) == JAL(0x80053E44u) &&
         pm_read(ram, 0x80053E50u) == 0xAFB20060u && /* saved at sp+0x60 */
         pm_read(ram, 0x800540B0u) == 0x02002021u;
   int active = pm_words_are(ram, toca_patches, toca_marks, COUNT(toca_marks), PM_CURRENT);
   unsigned i;

   if (!active && !pm_words_are(ram, toca_patches, toca_marks, COUNT(toca_marks), PM_ORIGINAL))
      marks = 0;
   if (!marks)
      pm_toca_restore(ram, toca_marks, COUNT(toca_marks), code_written);
   if (pm_mem && (!marks || !active))
      pm_write(ram, 0x8080C058u, 0);

   pm_toca_grid(ram, marks, code_written);
   {
      const patch_manager_write_t *writes = toca_scene_writes;
      unsigned count = COUNT(toca_scene_writes);
      int current = pm_words_are(ram, toca_patches, writes, count, PM_CURRENT);
      int scene = marks && (current ||
            pm_words_are(ram, toca_patches, writes, count, PM_ORIGINAL)) &&
            pm_read(ram, 0x800787E8u) == 0 &&
            pm_read(ram, 0x80077D00u) == 0x27A40010u &&
            pm_read(ram, 0x80077FB0u) == 0x27A40040u &&
            pm_read(ram, 0x80077EB0u) == 0x27A40010u &&
            pm_read(ram, 0x80053E04u) == 0xA4820022u &&
            pm_read(ram, 0x8009C3DCu) == 0xAEAA0020u;
      if (pm_mem && (!scene || !current))
      {
         pm_write(ram, 0x8080C080u, 0);
         pm_write(ram, 0x8080C0C0u, 0);
      }
      if (scene)
      {
         pm_group_code(ram, &toca_scene_group, code_written);
         pm_free_add(toca_scene_group.code_address, toca_scene_group.code_words);
         if (!current)
            pm_write_words(ram, writes, count, 1, code_written);
      }
      else
         pm_toca_restore(ram, writes, count, code_written);
   }

   /* The split calls are optional. Leave a changed executable alone and
    * withdraw any surviving calls before withdrawing the matrix hook. */
   for (i = 0; i < COUNT(toca_split); i++)
   {
      uint32_t addr = toca_split[i].address;
      uint32_t word = pm_read(ram, addr);
      int depth = toca_split[i].original == 0x06200074u;
      if ((word != toca_split[i].original && word != toca_split[i].value) ||
            pm_read(ram, addr + 4) != (depth ? 0x02168822u : 0) ||
            (depth && pm_read(ram, addr - 4) != 0x02158822u))
         clip = 0;
   }
   if (clip && pm_words_are(ram, toca_patches, toca_bounds,
            COUNT(toca_bounds), PM_ORIGINAL))
      pm_write_words(ram, toca_bounds, COUNT(toca_bounds), 1, code_written);
   else if (!clip || !pm_words_are(ram, toca_patches, toca_bounds,
            COUNT(toca_bounds), PM_CURRENT))
      pm_toca_restore(ram, toca_bounds, COUNT(toca_bounds), code_written);

   if (!clip)
      pm_toca_restore(ram, toca_split, COUNT(toca_split), code_written);

   if (partial)
   {
      pm_toca_restore(ram, sites, n, code_written);
      return;
   }
   if (on)
   {
      pm_group_code(ram, &toca_road, code_written);
      pm_free_add(toca_road.code_address, toca_road.code_words);
      if (!installed)
         pm_write(ram, 0x8080C03Cu, 0);
   }
   if (on != installed)
      pm_write_words(ram, sites, n, on, code_written);
   if (marks && !active)
      pm_write_words(ram, toca_marks, COUNT(toca_marks), 1, code_written);
   if (clip)
      for (i = 0; i < COUNT(toca_split); i++)
         if (pm_read(ram, toca_split[i].address) == toca_split[i].original)
            pm_write_words(ram, toca_split + i, 1, 1, code_written);
}

/* Loading uses the race resolution. The race flag comes up on black,
 * but falls before the closing wipe. Both draw environments retain
 * the race clear colour until that last picture has been covered. */
static int toca_race_view(const uint8_t *ram)
{
   uint32_t display = pm_read(ram, 0x800A62D0u);
   uint32_t race = pm_read(ram, 0x80011B50u);
   return display && race && pm_read(ram, race + 0x60) == 1 &&
          pm_read(ram, display + 4) == 0x00F00140u &&
          (pm_read(ram, 0x800A626Cu) == 1 ||
           (pm_read(ram, display + 0x78) >> 8) != 0);
}

uint32_t patch_manager_resume(uint8_t *ram, uint32_t pc, const uint32_t *regs)
{
   unsigned i;
   if (!pm_game || pm_game->patches != toca_patches || !pm_mem ||
         !pm_in[0] || patch_manager_geometry() != PATCH_MANAGER_GEOMETRY_INTERNAL ||
         pm_read(ram, 0x8082C000u) != 2 ||
         pm_read(ram, 0x8082C004u) != 0x11 ||
         (pc != 0x8008D328u && pc != 0x8008D370u) ||
         regs[28] != 0x800A5D10u || regs[29] != 0x1F800308u ||
         regs[31] != 0x8008D264u || pm_read(ram, 0x8083FFFCu) != 0x1F800338u ||
         !toca_race_view(ram))
      return pc;
   for (i = 0; i < COUNT(toca_vsync); i++)
      if (pm_read(ram, 0x8008D328u + 4 * i) != toca_vsync[i])
         return pc;

   /* The wait has no pending load. Preserve the call-clobbered registers
    * and multiply results on the redraw stack. */
   for (i = 1; i < 34; i++)
      pm_write(ram, 0x8083FF00u + 4 * i, regs[i]);
   pm_write(ram, 0x8083FF00u, pc);
   return TOCA_FPS_CODE + 0x120;
}

int patch_manager_frame(uint8_t *ram,
      void (*code_written)(uint32_t address, uint32_t words))
{

   unsigned i;
   int changed = 0;
   int frame_ready, small_buffers = 0;
   uint32_t widescreen_state = 0;

   pm_free_n   = 0;
   pm_group_cpu = 0;
   if (!pm_game)
      return 0;
   if (pm_base->other)
   {
      /* the executable in memory: the first of the chain whose id word
       * is there, else the first */
      const patch_manager_game_t *g;
      for (g = pm_base; g; g = g->other)
         if (pm_read(ram, g->id_address) == g->id_word)
            break;
      pm_game = g ? g : pm_base;
   }
   frame_ready = !pm_spyro || pm_spyro_frame_ready(ram);
   for (i = 0; i < pm_game->num_patches && i < PATCH_MANAGER_MAX_PATCHES; i++)
   {
      const patch_manager_patch_t *p = &pm_game->patches[i];
      const patch_manager_value_t *v = pm_value(i);

      if (!frame_ready && i < 2)
         v = NULL;
      if (pm_spyro && i == 1)
      {
         const patch_manager_write_t *alloc = &p->writes[0];
         uint32_t word = pm_read(ram, alloc->address);
         /* A replaced allocator can leave a previously installed
          * camera behind. Release only the known camera hooks. */
         if (word != alloc->original && word != alloc->value &&
               pm_words_are(ram, p, p->writes + 1, p->num_writes - 1, PM_ANY))
            pm_write_words(ram, p->writes + 1, p->num_writes - 1, 0, code_written);

         /* Both the original cheat and the later preview passed the
          * scale through k1. Recognize the pair with either allocation
          * and leave any unrelated version of the game alone. */
         if (pm_spyro == &spyro_us_layout &&
               pm_words_are(ram, p, scus94228_old_camera,
                  COUNT(scus94228_old_camera), PM_CURRENT)
               && (pm_writes_are(ram, p, PM_ORIGINAL)
                  || pm_writes_are(ram, p, PM_ANY)))
            pm_write_words(ram, scus94228_old_camera,
                  COUNT(scus94228_old_camera), 0, code_written);

         /* A loaded 120% ending may still use the smaller buffers.
          * Changing the allocation cannot resize them. Keep the native
          * camera and aspect until the game replaces the buffers. */
         if (v && pm_read(ram, pm_spyro->mode) == 14u
               && pm_read(ram, pm_spyro->cutscene) == 3u
               && pm_read(ram, pm_spyro->first_env + 0xf4) -
               pm_read(ram, pm_spyro->first_env + 0x70) == pm_spyro->ending_bytes)
         {
            small_buffers = 1;
            v = NULL;
         }
      }

      pm_gone(ram, p, code_written);
      if (!v)
      {
         /* Off: the game's own words back, from this version of the patch
          * or an earlier one. The patch's code stays, for the processor
          * may be in it; nothing calls it again */
         if (pm_writes_are(ram, p, PM_ANY))
         {
            /* Spyro must return through spyro_sync while an extra
             * draw is inside the game's draw routine. Stop new draws
             * now and remove that last call once the draw is out. */
            if (pm_spyro && i == 2 &&
                  pm_read(ram, SPYRO_FPS_STATE + 4) == 1)
            {
               unsigned j;
               for (j = 0; j < p->num_writes; j++)
               {
                  const patch_manager_write_t *w = &p->writes[j];
                  if (w->value != JAL(SPYRO_SYNC) &&
                        pm_read(ram, w->address) != w->original)
                     pm_write_words(ram, w, 1, 0, code_written);
               }
            }
            /* A restored Far draw may still have a full sector list.
             * Stop new draws, but keep its camera bound and projection
             * until the draw returns the list to the game. */
            else if ((p->code_address == CMR2_DISTANCE_CODE &&
                      patch_manager_project_far()) ||
                  (p->writes == toca_distance_writes &&
                      pm_read(ram, 0x8080C004u) == 1))
            {
               if (pm_read(ram, p->writes[0].address) != p->writes[0].original)
                  pm_write_words(ram, p->writes, 1, 0, code_written);
            }
            else
               pm_write_all(ram, p, 0, code_written);
         }
         pm_groups(ram, p, 0, code_written);
      }
      else if (!pm_ready(ram, &p->ready))
      {
         /* Not started: nothing put in or written again. What is in
          * stays */
      }
      else if (p->num_writes && pm_writes_are(ram, p, PM_ORIGINAL))
         /* The game as it loads (a patch with no words of its own in the
          * game, only groups, is put in below: its code and setting) */
         pm_install(ram, p, v, code_written, 0);
      else if (pm_writes_are(ram, p, PM_CURRENT))
      {
         /* On already, as in a savestate: this setting. A program that
          * clears memory as it starts can clear the code after the words
          * leading into it were written: the code again */
         unsigned j;
         for (j = 0; j < p->code_words; j++)
            if (pm_read(ram, p->code_address + 4 * j) != p->code[j])
               break;
         if (j < p->code_words)
         {
            for (; j < p->code_words; j++)
               pm_write(ram, p->code_address + 4 * j, p->code[j]);
            code_written(p->code_address, p->code_words);
         }
         pm_code2(ram, p, code_written);
         if (p->code_words && pm_read(ram, p->param_address) != pm_param(p, v))
            pm_write(ram, p->param_address, pm_param(p, v));
      }
      else if (pm_writes_are(ram, p, PM_ANY))
      {
         /* On with an earlier version, as in a savestate from an earlier
          * core: this version beside it. Where this version's code
          * begins as what is there, it is that earlier one with words
          * added after it and the processor may be in it: what it keeps
          * is left as it is, and only the words that differ are written */
         if (p->code_words
               && pm_read(ram, p->code_address) == p->code[0])
         {
            unsigned j;
            for (j = 0; j < p->code_words; j++)
               if (pm_read(ram, p->code_address + 4 * j) != p->code[j])
                  pm_write(ram, p->code_address + 4 * j, p->code[j]);
            code_written(p->code_address, p->code_words);
            pm_code2(ram, p, code_written);
            if (pm_read(ram, p->param_address) != pm_param(p, v))
               pm_write(ram, p->param_address, pm_param(p, v));
            pm_write_all(ram, p, 1, code_written);
         }
         else
            pm_install(ram, p, v, code_written,
                  (p->flags & PATCH_MANAGER_STATE_KEPT) != 0);
      }

      if (v && pm_ready(ram, &p->ready)
            && pm_writes_are(ram, p, PM_CURRENT))
         pm_groups(ram, p, 1, code_written);

      {
         unsigned char in = v && pm_writes_are(ram, p, PM_CURRENT);
         /* a patch that is in: its code takes none of the console's time */
         if (in)
         {
            unsigned g;
            pm_free_add(p->code_address, p->code_words);
            pm_free_add(p->code2_address, p->code2_words);
            for (g = 0; g < p->num_groups; g++)
            {
               const patch_manager_group_t *grp = &p->groups[g];
               if ((!grp->code_words && !grp->cpu_percent)
                     || !pm_words_are(ram, p, grp->writes,
                        grp->num_writes, PM_CURRENT))
                  continue;
               if (grp->code_words)
                  pm_free_add(grp->code_address, grp->code_words);
               if (grp->cpu_percent > pm_group_cpu)
                  pm_group_cpu = grp->cpu_percent;
            }
         }
         if (in && (p->flags & PATCH_MANAGER_WIDESCREEN)
               && pm_ready(ram, &p->ready)
               && (p->writes != toca_wide_writes || toca_race_view(ram)))
            widescreen_state = p->state_address;
         if (in != pm_in[i])
         {
            pm_in[i] = in;
            changed  = 1;
         }
      }
   }
   if (pm_game->patches == toca_patches)
      pm_toca_road(ram, code_written);
   if (pm_spyro)
   {
      if (frame_ready)
         pm_spyro_frame(ram, code_written);
      /* Spyro has no GTE scale word. Its installed camera owns the
       * frontend aspect, except for the small-buffer ending. */
      if (small_buffers)
      {
         patch_manager_widescreen_scale  = 65536u;
         patch_manager_widescreen_aspect = 4.0f / 3.0f;
      }
      else if (changed || (!pm_in[1] && patch_manager_widescreen_scale))
         pm_update_widescreen();
   }
   if (widescreen_state != pm_widescreen_state)
   {
      pm_widescreen_state = widescreen_state;
      pm_lend_widescreen();
      /* a patch whose aspect is only while it is in */
      pm_update_widescreen();
      changed = 1;
   }
   return changed;
}
