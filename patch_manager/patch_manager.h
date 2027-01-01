#ifndef PATCH_MANAGER_H__
#define PATCH_MANAGER_H__

#include <stddef.h>
#include <stdint.h>

#include <retro_common_api.h>

RETRO_BEGIN_DECLS

/* Built-in enhancement patches for single games, each a core option in the
 * Patch Manager category, which is there while such a game is loaded.
 *
 * A patch is words written into the game's memory. Nothing of it is kept
 * outside the emulated machine: every frame the memory is read and brought
 * to what the option says, so a reset, a savestate from another setting
 * and the option changed while the game runs are all the same case. */

/* A word of the console's second expansion area nothing answers at. A
 * patch's code that waits in a loop for an interrupt to change something
 * writes a word there each turn, and while a disc with patches is loaded
 * the core lets the time to its next event pass without running the
 * processor through it: no interrupt comes sooner. On a console the write
 * does nothing and the loop is as it reads. */
#define PATCH_MANAGER_IDLE_PORT 0x1F802060u

/* A patch's code takes none of the console's time (its code is a free
 * range of the CPU, patch_manager_free_ranges), and work it does by
 * calling the game's own routines goes in a free section: a write of 1
 * here opens one, 0 closes it, 2 opens one that at its close puts the
 * console's RAM, the scratchpad and the GTE back as they were when it was
 * opened, 3 puts them back so now and leaves that section open. A
 * section opened while one is open is part of it: its close ends nothing
 * (a patch's code that the game's routines reach, called from another
 * patch's section). In a
 * section the CPU's clock stands still, no interrupt is taken
 * (one that comes is taken at the close), and the GPU and DMA channels 2
 * and 6 run its work at once on a lane of their own, so the game's
 * drawing, transfers and interrupts go on as if it had not been done.
 * Nothing in a section may wait for an interrupt. Only with a disc that
 * has patches. */
#define PATCH_MANAGER_FREE_PORT 0x1F802068u

/* Free work left for the presents to come, for a patch whose work at one
 * place in a game's frame would make that present the long one. A patch's
 * code writes here the address of a routine; 0 takes it back. From the next present on, at each one's start, the core
 * runs the routine where the game's code next stands with interrupts on
 * and none waiting, as if in a section opened with 2
 * (PATCH_MANAGER_FREE_PORT), $sp and the other registers the game's. The
 * routine ends by writing 1 here, for the next present's start too, or 0,
 * for no more, and then staying in a loop: the game's code goes on where it
 * was, with no time gone by and its registers, RAM, scratchpad and GTE as
 * they were. What the routine keeps is in patch memory. Where the game is
 * by then is the routine's to look at: it may have left the wait the work
 * was for. Only with a disc that has patches. */
#define PATCH_MANAGER_LATER_PORT 0x1F802090u

/* Pictures of a patch's own that the core presents. A patch that leaves
 * the game the console's time (PATCH_MANAGER_STOCK_TIME) shows more
 * pictures than the game draws: in a free section it has the game's own
 * routines draw one, in the game's own buffer, and the core keeps it and
 * shows it at the present the patch names, VRAM left as it was.
 *
 * A write here is the address, in the console's RAM or in patch memory,
 * of four words: op | slot << 8, x | y << 16, w | h << 16, present. The
 * last is written back: 1 done, 0 not.
 *   SAVE  starts a picture in slot 0..15 over the rectangle of VRAM (the
 *         game's buffer being drawn): what is there is kept aside. Free
 *         code then draws as the game would. Anything else it writes in
 *         VRAM meanwhile is kept aside too.
 *   SHOW  ends it: the rectangle becomes the slot's picture, at the
 *         renderer's resolution, VRAM is put back, and the slot is
 *         scheduled for the present with that number (its low 24 bits).
 *         The present the frame being run shows may be named. A slot
 *         with a picture and none being drawn is scheduled again. Bits
 *         24..27 are a hold: so many presents after its own show the
 *         picture too, where no slot is scheduled for them (the newest
 *         such slot's).
 *   DROP  forgets the slot, a picture being drawn in it too.
 *   PART  what is drawn from here on in the picture lies this much further
 *         right and down than its places say: x and y in 4096ths of a
 *         pixel, signed. A hardware renderer puts it there at its own
 *         resolution; the software one keeps to whole pixels.
 *         0 at a picture's start. With slot 1 to 3 it is for what comes
 *         after a drawing offset (GP0 E5h) with that number in its bits
 *         22 and 23, which the console does not look at.
 *   CHECK (x: 1 on, 0 off) has every picture from here on compare all of
 *         VRAM after it with VRAM before it; written back are the
 *         pictures that left a difference, and above them (<< 16) the
 *         requests refused.
 * A picture not shown when the game's own work comes to the GPU again,
 * or at the next SAVE, is not made. A read gives the number of the
 * present the frame being run shows in bits 0..23, and above it the
 * presents (24..27) in so many of the console's fields (28..31) of the
 * setting. At its present the slot's picture is shown in place of the
 * display's, its first pixel at the display's first; a line the slot
 * does not cover is the display's own, as is a 24-bit display. A slot
 * whose picture a savestate could not bring back shows the picture shown
 * last. Only with a disc that has patches. A hardware renderer keeps the
 * pictures itself, at its own resolution, and shows one that is as wide as
 * the display at least (with Vulkan SHOW is refused otherwise, and on a
 * 24-bit display), and
 * a savestate made there has the slots without their pixels. */
#define PATCH_MANAGER_PICTURE_PORT 0x1F802064u
#define PATCH_MANAGER_PICTURE_SAVE  1u
#define PATCH_MANAGER_PICTURE_SHOW  2u
#define PATCH_MANAGER_PICTURE_DROP  3u
#define PATCH_MANAGER_PICTURE_CHECK 4u
#define PATCH_MANAGER_PICTURE_PART  5u

/* A picture's beginning, for Geometry Correction (Internal): a patch's
 * code that has the game draw a picture again (FPS Unlock's pictures
 * between two ticks) writes a word here before the picture's first
 * vertex. The vertices projected before it, the tick's own drawing and
 * logic, are then not looked at for that picture. On a console nothing
 * answers and the write does nothing. */
#define PATCH_MANAGER_GEOMETRY_PORT 0x1F80206Cu

/* Depths at another scale, for Geometry Correction (Internal): a patch's
 * code that has the game draw with its view scaled down (Ridge Racer's
 * Graphics Enhancements draws what lies far at half scale: the same
 * screen positions, every depth half) writes the factor here before it
 * projects, and 1 after. The core records those depths times the factor,
 * so that a point drawn at both scales is one point. Each picture starts
 * at 1. On a console nothing answers and the write does nothing. */
#define PATCH_MANAGER_GEOMETRY_SCALE_PORT 0x1F802070u

/* Where the present the frame being run shows is (with
 * PATCH_MANAGER_PICTURE_PORT's present number): a read gives the lines of
 * its scan gone by, from the vertical blank its present began at, in bits
 * 0..15, and the lines its scan has in bits 16..31. A patch that has the
 * core present its pictures between a game's knows from it how far the
 * present is when the game is at a given place, to the line, and not to
 * the present only. Only with a disc that has patches. */
#define PATCH_MANAGER_PICTURE_PHASE_PORT 0x1F802074u

/* A stretch of the disc into the console's RAM in one call, for a patch
 * that loads for the game instead of the drive. A patch's code writes
 * here the address of four words, in the console's RAM or in patch
 * memory: the first sector, the bytes wanted, where they go in the
 * console's RAM, and a word written back, 1 where it was done and 0
 * where it was not. The core copies them from the disc straight into the
 * console's RAM before the write ends: no time passes, and nothing is in
 * flight, so a savestate can never land in the middle of one.
 *
 * Refused (0) where no patch of the game asks for it
 * (PATCH_MANAGER_IMAGE_READ), where the disc is a drive rather than an
 * image (the frontend's play from a real disc: its pace is the drive's
 * own and there is nothing to read from), where there is no disc or the
 * tray is open, where the stretch is not on the disc, and where it would
 * go outside the console's RAM. A read gives 1 while it would be done
 * and 0 while it would be refused, so a patch can ask before it builds a
 * request. On a console nothing answers and the write does nothing.
 * Only with a disc that has patches. */
#define PATCH_MANAGER_READ_PORT 0x1F802078u

/* Sound samples from the console's RAM into the sound processor's in one
 * call, for a patch that loads for the game: what the game's upload of
 * them (libspu's SpuWrite, by DMA or through the data port) would leave
 * in the SPU, without the transfer's time. A patch's code writes here
 * the address of four words, in the console's RAM or in patch memory:
 * the SPU's transfer address as the game sets it (the register at
 * 0x1F801DA6, in eights of a byte), where the bytes are in the console's
 * RAM, how many bytes (a halfword's worth more where odd), and a word
 * written back, 1 where it was done and 0 where it was not. The core
 * writes the transfer address through the register and the halfwords as
 * the SPU's DMA writes them, its interrupt address looked at as it goes,
 * before the write ends: no time passes and nothing is in flight.
 *
 * Refused (0) wherever PATCH_MANAGER_READ_PORT is (it is part of a load
 * that the core makes from the image: on a real disc the game's own
 * upload goes ahead), where the bytes do not all lie in the console's
 * RAM, where they start at an odd address, and where they are more than
 * the SPU's RAM. A read gives what PATCH_MANAGER_READ_PORT's read gives.
 * On a console nothing answers and the write does nothing. Only with a
 * disc that has patches. */
#define PATCH_MANAGER_SPU_PORT 0x1F80207Cu

/* A packed file unpacked in one call, for a patch that unpacks for the
 * game instead of its own code doing it on the console's processor. A
 * patch's code writes here the address of seven words, in the console's
 * RAM or in patch memory: the format, where the packed bytes are, how
 * many there are at most, where the unpacked bytes go in the console's
 * RAM, how many may go there at most, and two words written back: the
 * bytes written (0 where nothing was) and the packed bytes taken. The
 * core unpacks on the host and writes the console's RAM before the write
 * ends: no time passes and nothing is in flight. Nothing is written
 * where the packed bytes are not whole, are not in the format, or would
 * unpack to more than there is room for, so a patch can leave the unpack
 * to the game's own code then.
 *
 * The packed bytes are in the console's RAM, or, with
 * PATCH_MANAGER_UNPACK_IMAGE in the format, on the disc image from the
 * sector the second word names (refused wherever PATCH_MANAGER_READ_PORT
 * is). A read gives the formats the core unpacks, as 1 << format. On a
 * console nothing answers and the write does nothing. Only with a disc
 * that has patches. The formats (patch_manager_unpack.h):
 *   LZSS32 LZSS with a 4 KiB window, its count of packed bytes before it
 *   GZIP   a gzip member */
#define PATCH_MANAGER_UNPACK_PORT   0x1F802080u
#define PATCH_MANAGER_UNPACK_LZSS32 1u
#define PATCH_MANAGER_UNPACK_GZIP   2u
#define PATCH_MANAGER_UNPACK_IMAGE  0x80000000u

/* Work on the GPU's linked lists in one call, for a patch that walks or
 * rebuilds a game's ordering tables, whose nodes are many and whose walk
 * on the console's processor is slow. A node's first word has its length
 * in words in the top byte and the next node's address below it,
 * 0xFFFFFF ending the list. A patch's code writes here the address of a
 * request, in the console's RAM or in patch memory: the op, its words,
 * then the words the core writes back (word offsets below). Addresses
 * are 24-bit; a range lo .. hi holds lo and stops short of hi; ranges
 * are given as two arrays of n words, lo and hi, in address order and
 * apart. The core does the op on the host before the write ends: no time
 * passes. A read gives the ops there are, as 1 << op. On a console
 * nothing answers and the write does nothing. Only with a disc that has
 * patches.
 *
 *   MOVE: the nodes from h on that lie in lo .. hi, in the list's order,
 *   each put into another list after cur and past what comes before it:
 *   from cur, the walk stops at the end of that list, at a node in the
 *   stop span, or at a node in the ordered range below the node's bound.
 *   A node's bound is from a table of n starts, in address order, and
 *   their bounds: that of the last start at or below the node (0 for
 *   none), the start looked for no further back than for the node before.
 *   A place kept from before is taken for the first node without a walk
 *   where its bound is the kept one.
 *     1 h  2 lo  3 hi  4 cur  5 stop start  6 stop bytes  7 ordered lo
 *     8 ordered hi  9 starts  10 bounds  11 n  12 kept bound  13 kept
 *     place  14 1 where a place is kept
 *     -> 15 the first node's bound  16 its place  (where walked to)
 *        17 nodes moved  18 1 where the first place was walked to
 *
 *   DROP: the list from head with every node in the ranges taken out.
 *     1 head  2 n  3 lo  4 hi  5 changes (pairs: a link's address, its
 *     new word)  6 their room in pairs  7 nodes walked at most (0: no
 *     limit of its own)
 *     -> 8 nodes walked  9 changes listed  10 changes not listed
 *
 *   MARK: the list from head's nodes that are in no range: those in lo ..
 *   hi as bits of a map (bit b of word w the node at lo + 4 * (32w + b)),
 *   the rest listed but for those in either of two spans.
 *     1 head  2 lo  3 hi  4 map  5 its words (cleared first)  6 n  7 lo
 *     8 hi  9 span start  10 span bytes  11 span start  12 span bytes
 *     13 list  14 its room  15 nodes walked at most (0: no limit)
 *     -> 16 nodes listed  17 nodes walked
 *
 *   HEADS: the words of n tables (pairs: a table's first word, its words)
 *   whose link leads into lo .. hi, each listed as its index over all the
 *   tables in turn.
 *     1 lo  2 hi  3 tables  4 n  5 list  6 its room
 *     -> 7 words listed  8 1 where the list held them all, else 0
 *
 *   CLEAR: a table's words each linked to the one after, or before it for
 *   one that goes backwards, but for the one the chain leaves it by (the
 *   last, or the first), which stays. Their top bytes stay.
 *     1 the table's first word  2 its words  3 nonzero: backwards
 *
 *   SPLICE: a MOVE for each word of n tables that a list (HEADS') names:
 *   of the nodes from its link on, into the list from the word as far from
 *   it as asked. The first node's bound and place are kept for the word, in
 *   three arrays by its index over the tables, and are there for it while
 *   the first of them has the key.
 *     1 list  2 its words  3 tables  4 n  5 how far (a table's word to the
 *     other list's)  6 lo  7 hi  8 stop start  9 stop bytes  10 ordered lo
 *     11 ordered hi  12 starts  13 bounds  14 their n  15 keys  16 bounds
 *     kept  17 places kept  18 the key
 *     -> 19 nodes moved */
#define PATCH_MANAGER_CHAIN_PORT  0x1F802084u
#define PATCH_MANAGER_CHAIN_MOVE  2u
#define PATCH_MANAGER_CHAIN_DROP  3u
#define PATCH_MANAGER_CHAIN_MARK  4u
#define PATCH_MANAGER_CHAIN_HEADS 5u
#define PATCH_MANAGER_CHAIN_CLEAR 6u
#define PATCH_MANAGER_CHAIN_SPLICE 7u

/* The land of Final Fantasy VII's world map drawn far out, from its file
 * on the disc, by the host (patch_manager_terrain.c), for a patch in the
 * place of the game's own drawing of it. A patch's code writes here the
 * address of a request (patch_manager_terrain.h has its words), in the
 * console's RAM or in patch memory; the light, the screen's middle and the
 * distance to it are what the GTE holds. The op's top bit is set where it
 * was done, before the write ends; no time passes. A read gives the ops
 * there are, as 1 << op, and 0 where there is no disc image to read. On a
 * console nothing answers and the write does nothing.
 *
 *   DRAW: the land about the place seen as packets in the request's
 *   buffer, put into the ordering table, and the game's own packets of it
 *   left out of that.
 *
 *   BEND: how far down the land's bend puts what stands at PM_TERRAIN_X, Z
 *   from the place seen, into PM_TERRAIN_DRAWN.
 *
 *   HORIZON: the line of the screen the sea ends at, straight ahead, into
 *   PM_TERRAIN_DRAWN (a signed word). Not done where the view is straight
 *   down. */
#define PATCH_MANAGER_TERRAIN_PORT 0x1F802088u
#define PATCH_MANAGER_TERRAIN_DRAW 1u
#define PATCH_MANAGER_TERRAIN_BEND 2u
#define PATCH_MANAGER_TERRAIN_HORIZON 3u

/* The faces of a model of Final Fantasy VII's battles turned and put into
 * an ordering table by the host (patch_manager_faces.c), for free work that
 * draws the battle again. A patch's code writes here the address of a
 * request (patch_manager_faces.h has its words); the matrix and the rest of
 * the GTE are what it holds, and it is left as the game's code leaves it.
 * The op's top bit is set where it was done: otherwise nothing was, and the
 * game's own code has it to do (memory other than the console's RAM and
 * patch memory, or PGXP following the processor's own work, "memory + CPU"). */
#define PATCH_MANAGER_FACES_PORT 0x1F80208Cu

/* TOCA 1's near track faces. The game passes the cursor immediately
 * after its triangle. The vertex base and three packed indices are at
 * 0x8080c040. A nonzero result at 0x8080c048 is the new cursor. */
#define PATCH_MANAGER_TRACK_PORT 0x1F802094u

/* TOCA 1 source transforms and the two halves of a billboard draw. */
#define PATCH_MANAGER_CAMERA_PORT 0x1F802098u
#define PATCH_MANAGER_OBJECT_PORT 0x1F80209Cu
#define PATCH_MANAGER_SHADOW_PORT 0x1F8020A0u
#define PATCH_MANAGER_SPRITE_PORT 0x1F8020A4u
#define PATCH_MANAGER_QUAD_PORT   0x1F8020A8u
#define PATCH_MANAGER_CONTACT_SRC 0x1F8020ACu
#define PATCH_MANAGER_CONTACT_A   0x1F8020B0u
#define PATCH_MANAGER_CONTACT_B   0x1F8020B4u

/* NCLIP's unused bits let an opted-in game patch name the original
 * rendering instructions that may recover winding from PGXP. Bits 8..10
 * identify the emitter; the hardware function and timing remain NCLIP's. */
#define PATCH_MANAGER_NCLIP_WORD 0x4b400046u
#define PATCH_MANAGER_NCLIP_EMITTER_MASK 0x700u

/* RTPS with unused bits identifying the projection units. X16 is a
 * repeat of a normal projection. The close pass scales SZ itself. */
#define PATCH_MANAGER_RTPS_X16       0x4a180041u
#define PATCH_MANAGER_RTPS_TERRAIN   0x4a180081u
#define PATCH_MANAGER_RTPS_CLOSE_X16 0x4a1800c1u
#define PATCH_MANAGER_RTPS_FAR       0x4a180101u

/* Restore the fractional translation only in the PGXP projection. */
void patch_manager_project_terrain(const uint8_t *ram, uint32_t instr,
      int vx, const uint32_t *rotation, int64_t *acc);

/* RTPT with unused bit 6 set. Only a marked, extended scene can
 * project X beyond the range of IR1. */
#define PATCH_MANAGER_RTPT_FAR 0x4a280070u
int patch_manager_project_far(void);

/* TOCA tags its three track RTPTs with unused bits 6 and 7.
 * The three signed Q12 remainders and their valid word follow the
 * widescreen state in patch memory, relative to the Far flag. */
#define PATCH_MANAGER_RTPT_ROAD 0x4a2800f0u
#define PATCH_MANAGER_ROAD_FRACTION 11u
/* The skid pass projects one quad in two calls. */
#define PATCH_MANAGER_RTPS_MARK 0x4a180141u
#define PATCH_MANAGER_RTPT_MARK 0x4a2800b0u
/* The starting grid uses the same matrix and a separate RTPS tag. */
#define PATCH_MANAGER_RTPS_GRID 0x4a1801c1u
#define PATCH_MANAGER_MARK_FRACTION 18u
/* Further tags in the unused command bits select the source space. */
#define PATCH_MANAGER_RTPT_OBJECT   0x4a280130u
#define PATCH_MANAGER_RTPT_SKY      0x4a280170u
#define PATCH_MANAGER_RTPT_SHADOW_A 0x4a2801b0u
#define PATCH_MANAGER_RTPS_SHADOW   0x4a180181u
#define PATCH_MANAGER_RTPT_SHADOW_B 0x4a2801f0u

/* A user state at a known idle point can reconstruct its missing
 * hardware pictures before returning to the interrupted wait. */
uint32_t patch_manager_resume(uint8_t *ram, uint32_t pc, const uint32_t *regs);

/* Reserve a winding correction only if the active patch has space. */
int patch_manager_take_winding(uint8_t *ram);

/* Patch memory: 2 MiB the core maps at physical 0x00800000 (0x80800000
 * cached, 0xA0800000 uncached), just past the mirrors of the console's
 * 2 MiB, while a game with patches is loaded. The game's code does not
 * write there, so a patch's code and what it keeps are safe from it: the
 * code runs from it (jal from the game's own words reaches it), it is
 * read and written like RAM, and the GPU's and ordering-table DMA reach
 * it (a linked list may lie there; the DMA takes no time for its words
 * there, nor the GPU for the commands they are, as the CPU takes none for
 * a patch's code). Savestates keep it. New patches put
 * their code and state here; the game's memory is only written at the
 * words in writes. */
#define PATCH_MANAGER_MEM_BASE 0x00800000u
#define PATCH_MANAGER_MEM_SIZE 0x00200000u

/* A few of the game's loads land in patch memory, where a console answers
 * 0 at no cost. The core charges them no time, but they read what is
 * there, so a patch keeps every byte listed here at 0. FF7's kernel loads
 * the byte at 0x00807568 (a table at 0x7568 indexed past the end of the
 * RAM it covers). Physical addresses; the lane checks every patch's code
 * against them, and a patch's gate checks what its code writes at run
 * time. Add to it what a trace of a new game's loads there finds. */
#define PATCH_MANAGER_MEM_GAME_LOAD 0x00807568u
#define PATCH_MANAGER_MEM_GAME_LOADS 1u

/* One word of the game's code replaced. Each write stands alone: the
 * processor may be anywhere when it is made. A word that leads into the
 * patch's code replaces a control transfer of the game's (jal, j, jr),
 * never another instruction, whose time the console would then lose */
typedef struct patch_manager_write
{
   uint32_t address;
   uint32_t value;
   uint32_t original;
} patch_manager_write_t;

/* A setting of a patch's option */
typedef struct patch_manager_value
{
   const char *value;
   const char *label;
   /* The word the patch's code reads its setting from */
   uint32_t param;
   /* Vertical blanks a second the console runs at: so many thousandths
    * of one with millihertz, or without it fields for each 60 of the
    * console's own; neither for the console's own */
   unsigned fields;
   unsigned millihertz;
   /* The least CPU clock the patched game needs, percent, 0 for any */
   unsigned cpu_percent;
   /* The least GPU drawing clock it needs, as a power of two: the patched
    * game draws more pictures in the time than the console's GPU can */
   unsigned gpu_shift;
   /* With PATCH_MANAGER_STOCK_TIME: the pictures the core presents in so
    * many of the console's fields (3 in 2 for 90 at 60). Both 0: the
    * nearest half to the rate above, which is right for a list made of
    * the console's own rate, half as much again and twice it */
   unsigned presents;
   unsigned present_fields;
   /* Geometry Correction: PATCH_MANAGER_GEOMETRY_* (0 none) */
   unsigned geometry;
   /* For the Real FPS type: the logic ticks the setting's rate, this many
    * to each tick of the game's own (2 for the field at 60); 0 where the
    * setting has no Real, which is Interpolated */
   unsigned real_den;
   /* With the Real type: the least CPU clock, percent, where the whole
    * game needs more than cpu_percent (a tick in each vertical blank); 0
    * for cpu_percent. A game of parts has its parts' own
    * (patch_manager_group_t.cpu_percent). Last, so 0 is left out */
   unsigned real_cpu_percent;
} patch_manager_value_t;

/* patch_manager_value_t.geometry. PGXP: the game's patches for it, and
 * PGXP as its options set it. INTERNAL: the same patches, PGXP's own
 * options set aside, and the core's projected vertices matched to the
 * GPU's picture by picture (PGXP_MODE_PATCH) */
#define PATCH_MANAGER_GEOMETRY_PGXP     1u
#define PATCH_MANAGER_GEOMETRY_INTERNAL 2u
/* Track packed corners through CPU copies and correct winding only at
 * the game's marked drawing instructions. */
#define PATCH_MANAGER_GEOMETRY_TRACKED  3u

/* patch_manager_patch_t.flags */
/* The game keeps the console's own time at every setting: its vertical
 * blank, the root counters' blanks and GPUSTAT's field are the console's
 * (patch_manager_stock_time), every device runs at the console's speed,
 * and only the pictures the core presents come at the setting's rate.
 * Without it the setting's rate is the console's vertical blank itself,
 * which the patch's code is then written for. */
#define PATCH_MANAGER_STOCK_TIME 1u
/* The patch keeps what its code needs in the console's main RAM past the
 * 2 MiB a game uses: it goes in only on a console with 8 MiB (the core's
 * expanded RAM, patch_manager_set_ram_size), and is off elsewhere,
 * whatever its option says */
#define PATCH_MANAGER_EXPANSION_RAM 2u
/* The patch loads from the disc image itself (PATCH_MANAGER_READ_PORT),
 * which the core answers only while such a patch is on */
#define PATCH_MANAGER_IMAGE_READ 128u
/* The patch does something only while one that loads from the disc image
 * is on: its option is shown only then */
#define PATCH_MANAGER_WITH_IMAGE_READ 1024u
/* The patch's param word gets PATCH_MANAGER_PARAM_8MB set beside its
 * value's param on a console with 8 MiB, for code that does more there */
#define PATCH_MANAGER_RAM_PARAM 4u
/* What the code keeps is laid out as its earlier versions kept it: on
 * with an earlier version (a savestate from an earlier core), this one
 * goes on with it, not cleared. What the code keeps can be in the game's
 * picture still (an ordering table of its own linked into the game's,
 * which a paused game sends again without making it anew) */
#define PATCH_MANAGER_STATE_KEPT 8u
/* A wider frontend aspect while selected, plus the GTE's horizontal
 * scale while the installed patch is drawing the wider scene: the
 * value's param is that scale, 4:3 over the aspect, in Q16 */
#define PATCH_MANAGER_WIDESCREEN 16u
/* With PATCH_MANAGER_WIDESCREEN: the wider aspect and the GTE's scale only
 * while the patch is in, for a disc of more than one game where only one
 * of them has the patch (the others and the disc's menu keep 4:3) */
#define PATCH_MANAGER_WIDESCREEN_IN 2048u
/* Accept only the listed instructions. Other immediates at these sites
 * are not earlier settings of the patch. */
#define PATCH_MANAGER_EXACT_WORDS 4096u
/* The patch is an FPS unlock: the Unlocked FPS Type option applies to it
 * (patch_manager_set_fps_type) */
#define PATCH_MANAGER_FPS_TYPE 32u
/* The patch's param word gets PATCH_MANAGER_PARAM_PERSPECTIVE set beside
 * its value's param while the core draws textures in perspective
 * (patch_manager_set_perspective), for code that needs no split faces
 * then */
#define PATCH_MANAGER_PERSPECTIVE_PARAM 64u

/* The patch's words are in while the game's PATCH_MANAGER_EXPANSION_RAM
 * patch is on, this patch's own setting off: its words are the ones that
 * list's work goes through, and only one patch may own a word of the
 * game. Its first value is the one it is in at */
#define PATCH_MANAGER_ON_WITH_RESIDENT 512u

/* PATCH_MANAGER_PARAM_RESIDENT in the patch's param word while the
 * game's PATCH_MANAGER_EXPANSION_RAM patch is on and the console has
 * 8 MiB: what the patch loads may be kept in the memory past 2 MiB */
#define PATCH_MANAGER_RESIDENT_PARAM 256u

#define PATCH_MANAGER_PARAM_8MB 0x80000000u
#define PATCH_MANAGER_PARAM_PERSPECTIVE 0x40000000u
#define PATCH_MANAGER_PARAM_RESIDENT 0x20000000u

/* A loop of the game's own code that only waits: it reads a word of
 * memory until an interrupt changes it, and counts its turns down to a
 * give-up. head is where a turn begins (the address its closing branch
 * goes back to) and words is the code from there, by which the loop is
 * known to be in memory. Nothing is written for it: the interpreter
 * watches a listed loop run and, once two turns in a row have shown what
 * a turn does, passes the turns that follow at once, leaving time,
 * registers, memory and every device as running them would (cpu.c,
 * "Polling loops"). What is seen and heard, and every word of the
 * console's state, is as without it. A loop the interpreter cannot
 * foretell - one that reads a device's register, multiplies, or takes
 * another way or another time from turn to turn - is left to run as ever:
 * listing it does no harm and gains nothing. Lightrec only batches the
 * exact library VSync countdown between scheduled events. */
typedef struct patch_manager_loop
{
   uint32_t head;
   const uint32_t *words;
   unsigned num_words;
} patch_manager_loop_t;

/* What more than one patch of a game wants, there once: in while any
 * patch that lists it is set on, out when none is */
typedef struct patch_manager_shared
{
   const patch_manager_loop_t *loops;
   unsigned num_loops;
} patch_manager_shared_t;

/* A condition for putting a patch or a group in. The masked word
 * must match value, or be nonzero if no value is given. A mask of
 * zero is no condition. */
typedef struct patch_manager_ready
{
   uint32_t address;
   uint32_t mask;
   uint32_t value;
} patch_manager_ready_t;

/* Words of a part of the game that is not always in memory, such as an
 * overlay loaded over another: put in while every one of them is the
 * part's own (it has just been loaded), left alone while they are another
 * part's, taken out with the patch. They lead into the patch's code, which
 * the patch's own writes put in first */
typedef struct patch_manager_group
{
   const patch_manager_write_t *writes;
   unsigned num_writes;
   /* Put in only while this holds; once in, left in */
   patch_manager_ready_t ready;
   /* Code of the group's own, written before its words and again when
    * it is found changed while the group is in and ready holds: kept in
    * memory the part leaves alone while it is loaded */
   const uint32_t *code;
   uint32_t code_address;
   unsigned code_words;
   /* A group of the Real FPS type: its words are in only with that type
    * and a setting that has a Real (real_den), and out otherwise, so a
    * part of a game it does not cover keeps Interpolated whatever the
    * type is */
   unsigned real;
   /* The least CPU clock, percent, while the group's words are in (a whole
    * tick of the part's in each vertical blank); the rest of the game
    * keeps the clock it has. 0 for any. Last, so 0 is left out */
   unsigned cpu_percent;
} patch_manager_group_t;

typedef struct patch_manager_patch
{
   /* The option: key, name, description */
   const char *key;
   const char *label;
   const char *info;
   const patch_manager_value_t *values;
   const patch_manager_write_t *writes;
   /* Code of the patch's own, kept in memory the game leaves alone
    * (patch memory, above, for new patches), with the memory before it
    * for what the code keeps */
   const uint32_t *code;
   uint32_t code_address;
   uint32_t state_address;
   uint32_t param_address;
   /* Where earlier versions of the code were kept. Code is never changed
    * where it lies: the processor is nearly always inside it, waiting for
    * the vertical blank, when a savestate is taken, and a state from an
    * earlier version of the core has that version's code under it. So a
    * version whose code differs gets an address of its own, and the words
    * that lead into an earlier one are pointed at this one, the earlier
    * code left to finish what it was doing. A word that leads into
    * an earlier version is known by where it leads, into that code: a
    * version can point a site at another entry point than the one before
    * it did */
   const uint32_t *old_code_addresses;
   unsigned num_old_code_addresses;
   unsigned code_words;
   unsigned state_words;
   unsigned num_values;
   unsigned num_writes;
   /* More code of the patch's own, elsewhere: in patch memory, or where
    * the memory beside the first is full, a stretch of the game's own
    * code that nothing in the game can reach. Kept as the first is:
    * written with it, written again where it differs, left there when
    * the patch is off. A write can lead into it, also one that an
    * earlier version led into the first. NULL for none */
   const uint32_t *code2;
   uint32_t code2_address;
   unsigned code2_words;
   /* PATCH_MANAGER_* flags */
   unsigned flags;
   /* The settings on a PAL console, where the rates are others (50, 75,
    * 100); NULL for the same as values */
   const patch_manager_value_t *values_pal;
   unsigned num_values_pal;
   /* The option's value as the core starts, NULL for off */
   const char *default_value;
   /* What this patch wants with others */
   const patch_manager_shared_t *const *shared;
   unsigned num_shared;
   /* The patch's writes in the parts of the game that come and go */
   const patch_manager_group_t *groups;
   unsigned num_groups;
   /* Put in, and its code written again, only while this holds; once
    * in, left in */
   patch_manager_ready_t ready;
   /* Words of the game's an earlier version wrote and this one does not
    * (value unused): where one leads into an earlier version's code (a
    * state from an earlier core), the game's own goes back, the patch on
    * or off. NULL for none */
   const patch_manager_write_t *gone;
   unsigned num_gone;
} patch_manager_patch_t;

typedef struct patch_manager_game
{
   const char *serial;
   const patch_manager_patch_t *patches;
   unsigned num_patches;
   /* Another executable on a disc of the same serial, such as a revision:
    * its patches, in the same order with the same settings, are the ones
    * taken while the word at its id_address is its id_word. Each game of
    * the chain has its id word; the first is taken where none is found.
    * NULL for none */
   const struct patch_manager_game *other;
   uint32_t id_address;
   uint32_t id_word;
} patch_manager_game_t;

/* The patches of the disc with this serial ("SCUS-94300"), NULL for none */
const patch_manager_game_t *patch_manager_find(const char *serial);

/* The loaded game, NULL for none, with every patch off */
void patch_manager_set_game(const patch_manager_game_t *game);
const patch_manager_game_t *patch_manager_game(void);

/* The console the loaded game runs on is a PAL one: its patches' settings
 * are the PAL lists. Before the options are made and set */
void patch_manager_set_pal(int pal);

/* The Unlocked FPS Type option: 1 for Real, 0 for Interpolated. A group
 * is run as Real only where this is 1 and the group's real is set
 * (patch_manager_group_real); every other is Interpolated, so a group
 * never runs at a speed it was not checked at */
void patch_manager_set_fps_type(int real);
int patch_manager_fps_real(void);
int patch_manager_group_real(const patch_manager_group_t *group);
/* The game has a patch the option applies to */
int patch_manager_has_fps_type(const patch_manager_game_t *game);

/* The settings of a patch of the loaded game on its console, *count of
 * them */
const patch_manager_value_t *patch_manager_values(
      const patch_manager_patch_t *patch, unsigned *count);

/* The console's main RAM, bytes (2 MiB unless set): before the options
 * are read, as the game is loaded */
void patch_manager_set_ram_size(uint32_t size);

/* Whether the core draws a polygon's texture in perspective now: a
 * hardware renderer with the projected vertices' depths (PGXP's texture
 * correction, which Geometry Correction (Internal) has on). The param
 * word of a patch with PATCH_MANAGER_PERSPECTIVE_PARAM follows it at the
 * next patch_manager_frame */
void patch_manager_set_perspective(int on);

/* Patch number patch of the loaded game set to the option value given:
 * off for NULL or a value it has none for */
void patch_manager_select(unsigned patch, const char *value);

/* A patch with PATCH_MANAGER_STOCK_TIME is turned on, in the game's memory
 * and at a setting with a rate: nonzero, with the pictures the core
 * presents (*presents) in so many of the console's fields (*fields). The
 * rate patch_manager_rate gives is then the rate of those pictures, and
 * the console's time goes presents / fields * console / rate times as
 * fast as the frontend plays it */
int patch_manager_stock_time(double console, unsigned *presents,
      unsigned *fields);

/* The Geometry Correction of the loaded game's options:
 * PATCH_MANAGER_GEOMETRY_*, 0 for none */
unsigned patch_manager_geometry(void);

/* Frontend aspect follows selection. Projection also requires the
 * installed patch to mark the current guest draw. */
/* The selected widescreen setting's scale (Q16) and frontend aspect,
 * 0 for none */
extern uint32_t patch_manager_widescreen_scale;
extern float patch_manager_widescreen_aspect;
/* The installed patch's state word in patch memory while it is in and
 * ready, NULL otherwise: not zero while it draws the wider scene */
extern const uint32_t *patch_manager_widescreen_word;
int patch_manager_widescreen_project(void);

/* TOCA's current draw owns the Far flag and Q16 width scale, in that
 * order. Both words are zero outside the enhanced passes. */
extern const uint32_t *patch_manager_race_view;

/* The scale (Q16, 4:3 over the aspect) a widescreen patch set to Auto
 * takes, 0 for none: the core's Widescreen (Hint) where its Widescreen
 * Mode Type is Auto. Set before the patches' options are selected */
void patch_manager_set_widescreen_hint(uint32_t scale);
/* The loaded game has a widescreen patch (PATCH_MANAGER_WIDESCREEN) */
int patch_manager_has_widescreen(void);
/* The active camera's scanout. NULL restores the frontend settings.
 * Smart overscan follows the programmed window, static uses scanlines
 * relative to the full output of the console. */
typedef struct patch_manager_crop
{
   int pal, overscan, first, last;
} patch_manager_crop_t;
const patch_manager_crop_t *patch_manager_widescreen_crop(void);

/* Vertical blanks a second the patches turned on and in the game's memory
 * run the console at, where its own rate is console */
double patch_manager_rate(double console);

/* The least CPU clock the patches turned on and in need, percent, 0 for
 * any */
unsigned patch_manager_cpu_percent(void);

/* The least GPU drawing clock the patches turned on and in need, as a
 * power of two, 0 for any */
unsigned patch_manager_gpu_shift(void);

/* The polling loops of the shared sets a patch set on lists, each set
 * once: their number, and the first at *loops (NULL for none) */
unsigned patch_manager_loops(const patch_manager_loop_t **loops);

/* The core maps the whole PATCH_MANAGER_MEM_SIZE window or none of it.
 * A missing or short mapping leaves patches that need it inactive. */
void patch_manager_set_memory(uint8_t *mem, uint32_t size);

/* The code of the patches that are in, as ranges of addresses: at most
 * max, the count returned. Brought up to date by patch_manager_frame */
unsigned patch_manager_free_ranges(uint32_t *lo, uint32_t *len, unsigned max);

/* The word of the game's own that a patch that is in replaced at address,
 * where word is that patch's (its own or a group's); else word */
uint32_t patch_manager_game_word(uint32_t address, uint32_t word);

/* Brings the game's memory to the patches turned on. ram is the console's
 * 2 MiB, patch memory the one set above; code_written is told of each run of words changed that the
 * processor may have read as code. Nonzero where a patch went in or out,
 * which changes what the rate and clocks above give */
/* Is a patch in (its words in the game's memory, at a value): the core's
 * paths for free code run only then */
/* A patch of the game that loads from the disc image is on: the core
 * answers PATCH_MANAGER_READ_PORT only then */
int patch_manager_image_read(void);

int patch_manager_any_in(void); /* a patch is selected (on) or in */
int patch_manager_frame(uint8_t *ram,
      void (*code_written)(uint32_t address, uint32_t words));

RETRO_END_DECLS

#endif
