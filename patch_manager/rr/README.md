# Ridge Racer's patches, every version

This directory holds the Patch Manager's code for Ridge Racer, for every
version of the original game: FPS Unlock (with the game played while it
loads, and a Real type), Graphics
Enhancements and Geometry Correction. Code Optimizations
needs no code of its own. What each patch does, and the rules every patch
follows, are in patch_manager.c and AGENTS.md. This file is what is known
about the versions, how their addresses were found, and what is still
open.


## Fast I/O: the game's files from the disc image

The game loads every file with one routine, `RRA_LOADFILE` (0x800328A8 on
SCUS-94300). It is given a `CdlFILE` — four bytes of position on the disc
in binary coded decimal, then the length in bytes — and where the file
goes. It works out the sectors as `(length + 2047) >> 11`, calls
`CdControl(CdlSetloc)` and then `CdRead(sectors, where, 0x80)`, waits,
and gives the length back; it tries ten times over before giving up.

Between those steps the routine draws the game played while the disc
loads (0x8002de6c) and waits for the frame's end (0x8002ddd4): twice
before the read, once for every pass of its wait for the sectors, and
once after. That game is stepped by those frames and by nothing else.

The routine was found by logging the drive's read commands from the core
and walking the console's stack at each one for return addresses in the
game's own code: every read led through libcd and out to it.

Fast I/O (patch_scus94300_fastio, one value `enabled`, default on)
leaves the routine to run as it is and writes over one word of it, the
call of `CdRead` at 0x80032910 (`jal 0x8004a7c8`), to call rr/rr_fio.c
in patch memory at 0x80840000 instead. The file is still in `s1` there
and its position has just been given to the drive; the code turns it
into the sector the drive counts (minute and second times seventy-five,
plus the sector, less the hundred and fifty the drive counts from), asks
the core for the sectors (PATCH_MANAGER_READ_PORT), and answers 1 as
`CdRead` does. The routine's next call, `CdReadSync` at 0x8003292C
(`jal 0x8004a7a8`), is answered by the same code, once, with none to
come: libcd was never told of the read, and asked would find the read
before it past its deadline and start that one again through the
drive. Where the core will not read, the game's own `CdRead`
runs in its place and returns where the call would have.

The whole routine must run: a version of this that went in at its first
word and came back with the file left the game played while the disc
loads without its frames, and the same shape in Ridge Racer Revolution
left the screen before a race waiting for ever.

Checked against the drive: with Fast I/O on the game asks for sectors
478, 238, 494, 502, 844, 941, 1010 and 1064 in that order, which are the
sectors and the order the drive reads without it; and the game played
while the disc loads is on screen from frame 640 to 2240 of a boot at
120 frames a second, the title after it.

### The game played while the disc loads

The start-up load (0x80032AC0..0x80032D54) loads its files with that
routine and unpacks them (0x80037CF4, 0x80037DB8), which draw and wait
for a frame of the game for every piece they do. It ends in a loop of
that game's frames (0x80032CF0..0x80032D28) which goes on until the
count of the game's ticks (`**0x80176920`, read by 0x8002CABC) is 301 or
START is down (0x801D6DE2, bit 0x800). On a console the drive has taken
849 ticks by then, so the loop does nothing there.

With the files in at once the load is done at 466 ticks, which is the
time its unpacking takes at a piece a frame, and the game was over with
it. Fast I/O answers the loop's question too (`jal 0x8002cabc` at
0x80032CF0, `rr_fio_gal`): while the core reads the image the count is
given as none until it is 850, so the game is there to be played for as
long as a console gives it, and START ends it at once, as the loop
always let it.

**Skip Galaxian Minigame at Start** (patch_scus94300_skip, off by
default) leaves the game out while Fast I/O brings the files:
`rr_skip.S`, at 0x80850000 in patch memory, is called in place of every
call of the game's frame (`jal 0x8002de6c`, ten of them) and of its
frame's end (`jal 0x8002ddd4`, ten) in the load, and does nothing while
the core reads; the last loop's read of the pad says START is down. The
title is up about 20 frames after the BIOS, where it was 880. The one
frame the game's start draws (0x8002DF64) is left to it. With Fast I/O
off, or a real disc in a drive, every call is the game's own.

### Fast I/O on the European and Japanese discs

The same rr_fio.c, rr_fio_stubs.S and rr_skip.S, built for each disc
(build.sh's `fio` part; gen_fio.py and gen_skip.py name what they print
after `RR_MACRO`), at the USA disc's patch memory (0x80840000 and
0x80850000). The routines were found by matching each executable
against SCUS-943.00, and every word replaced was read from that
executable. Options `patch_sces00001_fastio` / `_skip` and
`patch_slps00001_fastio` / `_skip`.

| | SCES-00001 | SLPS-00001 |
|---|---|---|
| the loader's `jal CdRead` / `jal CdReadSync` | 0x80032CA0 / 0x80032CBC | 0x800329B0 / 0x800329CC |
| CdRead / CdReadSync | 0x8004af80 / 0x8004af60 | 0x80051f8c / 0x80051cac |
| the game's frame / its end | 0x8002e1fc / 0x8002e164 | 0x8002e528 / 0x8002e490 |
| calls of the frame / of its end written by the skip | 10 / 10 | 9 / 9 |
| the tick count's pointer (`RRA_GAL`) | 0x8017c64c | 0x80173148 |
| the last loop's tick getter call | 0x80033080 | none |
| the last loop's pad read | 0x800330A4 (pad 0x801dcafe) | none |
| `RRA_GAL_DRIVE_TICKS` | 784 | 851 |

The drive's ticks were measured as on the USA disc: a boot with Fast
I/O off, the game's tick count when it stops rising (the title): 849 on
SCUS-94300 (850 in its header), 783 on SCES-00001 (its ticks are the
PAL console's), 850 on SLPS-00001. Each header has one more, the count
the game reaches with Fast I/O.

The Japanese executable is the older build: its start-up load has no
last loop. It returns as the last file is in (0x80032D24), so with the
files in at once the game played while it loads would be over in a few
frames, and there is no question of the loop's to answer. There Fast
I/O takes the call that follows the last file (`jal 0x80015cd4` at
0x80032D1C, `RRA_GAL_WAIT_AFTER`): the entry at +0x18 makes that call
and then `rr_fio_wait`, a loop of the game's frame and its end until the
ticks are the drive's, START is down, or the core does not read. It
plays the game only while the load's last calls of the frame and its
end (0x800329F4, 0x800329FC) are the game's: with Skip Galaxian Minigame
at Start they are the skip's, and there is nothing to wait for. The
skip has no pad to answer on this disc.

Checked on each disc from boot on the Vulkan renderer with the user's
options (the European disc with Skip BIOS: the PAL BIOS in the
workspace does not boot):

- Fast I/O on: the game plays until the ticks are the drive's, as on
  the USA disc: 850 on SCUS-94300, 784 on SCES-00001, 851 on
  SLPS-00001, and the title follows.
- Fast I/O on, skip on: the title straight after the logos.
- Fast I/O off, skip on: the drive's load, the game for its whole
  length, as stock.
- Fast I/O on into a race with every patch on, driven by the bot
  through the course.
- The drive: with Fast I/O on the reads asked of the core are the
  drive's without it, the same sectors in the same order (SCES-00001:
  248, 409, 425, 665, 673, 1015, 1112, 1181, 1235, 1368 and 1586;
  SLPS-00001: 231, 247, 487, 495, 837, 934, 1003, 1057, 1190 and 1408).
- START during the last part of the game did not end it on any of the
  three discs, the USA one included: the pad word the last loop reads
  (0x801D6DE2 there) stays 0 while the load runs, so the game plays to
  the drive's ticks.

### Fast I/O on the bonus disc: RR30 and Turbo Mode

One option (`patch_slus90049_fastio`) of two groups, each in while its
own game is in memory, which is never both: RR30's at 0x80840000 and
Turbo Mode's (RR60) at 0x80848000.

**RR30** has no game played while it loads: its loading routine
(0x8002FFAC) sets the position, calls `CdRead` (0x800428B8, the call at
0x8002FFEC) and waits with `CdReadSync` (0x80042A54, the call at
0x8002FFF8), with no frames between, and the file is in s0 there rather
than s1 (`RRA_FIO_FILE`). Its group writes those two calls
(`rr_slus90049_fio_code.h`); the entry the tick count would use answers
0, nothing calling it (`RRA_GAL` is none), and there is no skip. The
routine's ten callers are the whole start-up load.

**Turbo Mode** (RR60/RIDGE.EXE, `rr_slus90049_rr60.h`) reads from many
places. Its start-up (0x8003FF14) loads one file with a wait, then five
more a step a frame while its game played while it loads runs: each step
of a little machine (sync, Setloc, sync, `CdRead`, `CdReadSync(1)` until
none are left) between the game's frame and its end. Two more loads in
0x8004073C, the loaders 0x80040920 and 0x80040A64, and libcd's read of a
directory sector for `CdSearchFile` (0x800576FC) make eleven calls of
`CdRead` (0x80057EF0) and eleven of `CdReadSync` (0x8005808C), each
routine keeping the position it gave Setloc in a place of its own (an
offset on its stack, or s0 or s2). `rr_fio_sites.S` has an entry for
each call that gives rr_fio.c's read that position (`RRA_FIO_SITES`),
and one entry for every `CdReadSync`, answered once after a read the
core did. Turbo Mode's game played while it loads ends with a loop of
its own to 901 ticks (0x80040B10), which the drive's loads finish inside
(the last at 589), so the game keeps its length and there is nothing of
Fast I/O's to answer there; no skip either.

Checked on Vulkan with the user's options, from the disc's boot through
its menu:

- RR30: with Fast I/O on the game asks the core for the sectors the
  drive reads without it, in the same order (37196, 36956, 37774, 37212,
  37554, 37651, 37720, 36429, 36562, 36428), and the title is up some
  600 frames sooner (from the menu's choice to the title, about 450
  frames against 1050); a race with every patch on from there.
- Turbo Mode: the same sectors in the same order as the drive (16, 18,
  36427, 37196, 36956, 91529, 37782, 38789, 38390, 38679, 37786, 37965,
  37783), its game played while it loads up some 230 frames sooner, its
  901 ticks the same, the title after them; a race from there.
- The menu's own loads of either RIDGE.EXE, and RR30's directory reads,
  still go through the drive.

## The versions

| Serial     | Disc                              | Executable        | Loads at   | Status |
|------------|-----------------------------------|-------------------|------------|--------|
| SCUS-94300 | Ridge Racer (USA)                 | SCUS-943.00       | 0x80010000 | all four patches, Fast I/O, Skip Galaxian; the reference |
| SCES-00001 | Ridge Racer (Europe)              | SCES_000.01       | 0x80010000 | all four patches, Fast I/O, Skip Galaxian |
| SLPS-00001 | Ridge Racer (Japan)               | PSX.EXE           | 0x80010000 | FPS Unlock, Graphics Enhancements, Geometry Correction, Fast I/O, Skip Galaxian |
| SLUS-90049 | Ridge Racer Turbo Mode Bonus Disc | RR30/RIDGE.EXE    | 0x80018000 | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction, Fast I/O |

- **SCUS-94300** is the one the patches were written for. Every address in
  the C and assembly is SCUS-94300's, so the code reads as the game does.
- **SCES-00001** is SCUS-94300 relinked with code of its own: the warning
  screen (a WARNING.TIM and a 100-field wait that also calls VSync()), the
  texts, and race and record times shown in sixtieths (the times are
  multiplied by 60/50). Routine for routine it is SCUS-94300's code: the
  US-to-PAL matching pairs 616 of its 663 routines. Only the code of
  SCUS-94300's 0x80029xxx text routines and of the libraries differs.
- **SLPS-00001** is the older build (November 1994), with the first
  libetc and libgte (see "Japan" below). It has no SYSTEM.CNF: the BIOS
  starts PSX.EXE, and the core finds its serial from the volume's
  identifier ("RIDGERACER") and publisher ("NAMCO LIMITED")
  (`beetle_game_database_volume_serial`, libretro_game_database.c).
- **SLUS-90049** is the bonus disc that came with Ridge Racer Type 4. Its
  boot executable is a menu (MAIN.EXE). It holds two games:
  - **RR30/RIDGE.EXE** is the original Ridge Racer, the Japanese
    version's source rebuilt (its time-up count is JP's, 0xdf). Its data files are byte for byte the JP and PAL discs' except
    TEX0.TMS and TEX3.TMS, and its main loop is the same as SCUS-94300's.
    But it was built with a newer compiler that puts globals in small data
    reached through `$gp` and encodes `li` differently, and linked with a
    newer PsyQ (the later libetc's VSync()). It is linked at 0x80018000,
    so the disc's own boot loader stays resident at 0x80010000. Matching
    its routines takes the call graph (below). It is cut down: the name
    entry and the ending are modes that only return, the game played while
    it loads is a plain picture, a race has two cars, Select+Start goes
    back to the disc's menu (mode 0x28), and the race handler's stack frame
    is 0x28 bytes where the others' is 0x30 (`RRA_PAUSE_FRAME`).
  - **RR60/RIDGE.EXE** is Namco's own 60 fps "Turbo Mode": a game tick
    every field, with data in new formats (MAP.RIM, OBJ.RIO, TEX0.PIM),
    smooth-shaded lit cars and different lighting. It is a much larger
    rewrite than RR30: only 236 of RR30's 586 routines match it exactly.

  A patch for this disc goes in only while RR30's words are in memory:
  the menu and RR60 do not have them, so nothing is written there.

## How the sources serve every version

- `rr_<serial>.h` holds a version's addresses, as plain numbers, so that
  the C code, the assembly and the linker scripts can all include it.
  It lists:
  - the game's routines the patches call, the mode handlers, and the
    routines the handlers call that FPS Unlock leaves out;
  - where the race handler draws a paused race from the course on;
  - every variable the patches read or write;
  - the struct rr_fps state address (`RRA_FPS_STATE`) and the time-up
    text count (`RRA_TIMEUP`);
  - the depth-shift sites the far block culls at (`RRA_CULL_SITES`,
    assembly only).
- `build.sh` builds each listed version: `rr_fps.c` with `rr_stubs.S`,
  `rr_gal.c`, and `rr_gfx.c` with its stubs, each with
  `-include rr_<serial>.h`. The linker scripts are run through the C
  preprocessor first.
  - SCUS-94300's headers keep the names they always had (`rr_fps_code.h`,
    `RR_FPS_CODE`).
  - Every other version's headers are prefixed: `rr_sces00001_fps_code.h`
    with `RR_PAL_FPS_CODE` and `rr_pal_fps_code[]`.
- SCUS-94300's words must stay byte for byte as they were: its code
  lives in the game's own heap at 0x801f8000, where savestates hold it.
  Its output is checked against the tree on every build, and version
  differences go behind preprocessor conditions that leave its code
  untouched.
- The other versions keep FPS Unlock's code and state in patch memory at
  0x808c0000. Their heap past the game's own data is laid out
  differently: SCES-00001's data ends about 0x5cb4 bytes later than
  SCUS-94300's. The game played while it loads (0x80800000), Graphics
  Enhancements (0x80880000) and Geometry Correction (0x80820000) use
  the same patch memory addresses in every version.
- `rr_<serial>_patches.h` holds a version's tables (writes, loops,
  geometry code, the patches), included by patch_manager.c after
  SCUS-94300's. Each table entry is SCUS-94300's entry moved to the
  version's address.
  - Every write's original word is checked to be the word SCUS-94300 has
    at the same place in the same routine. A `jal`'s target must be the
    matched routine.
  - FPS Unlock's VSync() writes are every call of VSync() in the version
    except the main loop's two and Galaxian's, so a version's extra
    calls (the PAL warning screen's) are counted out too.
  - The routines Geometry Correction's branch writes land in were checked
    to be identical to SCUS-94300's, instruction for instruction.

## How the addresses were found

Each version was matched against SCUS-94300 by machine, then every
address the patches use was checked by hand. The tools are not in the
tree, because they need the discs.

1. **Routines.** Each routine starts at a `jal` target, or at a handler
   table's word that points at `addiu sp, sp, -n`. Its signature is its
   instructions with the relocated fields masked out: `jal`/`j` targets,
   `lui` immediates, and the offsets of loads, stores and `addiu` off a
   register other than `$sp`. The two executables' routine lists are
   aligned with a sequence matcher. Runs that differ are paired by
   similarity, keeping their order. That is not enough for RR30, whose
   registers and encodings differ: see 5.
2. **Instructions.** Within each pair of routines, instructions are
   aligned the same way. That maps every code address of SCUS-94300 to
   the version.
3. **Data.** Each absolute address the code forms (`lui` + offset, or
   `$gp` + offset) is recorded. For aligned instructions, SCUS-94300's
   address votes for the version's. An address with few votes was
   checked by hand against its neighbours and the code that uses it. For
   example, the airliner's place is read at three words in a row, and
   the FLY entries all shift with GAME_MODE.
4. **Library routines.** Where a version's library differs (JP), its
   VSync(), ClearOTag(), DrawOTag(), DrawSync(), PutDrawEnv(),
   PutDispEnv(), Sine(), SetRotMatrix() and SetFarColor() are found
   from the mapped call sites in the game's code. The main loop calls
   most of them.
5. **RR30: the call graph.** With a newer compiler and small data the
   instructions do not line up, so its routines were matched through the
   call graph instead: from the mode table (same mode numbers, SCUS-94300's
   at 0x8006e7bc, RR30's at 0x80064604) and the main loop's calls, a matched
   pair's calls are paired in order. It was done from SCUS-94300 and from
   SLPS-00001 (the same source), and where the two disagree (RotateY) the
   offsets between neighbouring routines decided. A hook site is the call
   of the same rank to the matched routine. Its data was found from the
   code (`$gp` 0x8006f40c) and from RAM: the same race run in SCES-00001 and
   RR30 with the same input, RAM kept at every tick, and each address's
   history matched (the player's place, the flyers, the cell list).
6. **Checked in the game.** The patches go in (their first write reads
   back as the patch's `jal`), and a race driven with them on keeps the
   game's speed. At 100 fps, the race's frame count after N fields
   matches the count with the patch off after N/2 fields, give or take
   one tick.

The data does not move by one offset per version. In SCES-00001 the
0x8013xxxx block moves by +0x5534 and the frame buffers by +0x5d2c. The
0x801d6xxx variables move by +0x5d1c, the 0x801dbxxx and 0x801dcxxx ones
by +0x5d04 (a few by +0x5d14), and the 0x8007xxxx tables by +0x4f48.
Check each address on its own.

## What the versions share and where they differ

- Game logic is the same, tick for tick. SCES-00001 and SLPS-00001
  replay the attract demo with the player car at the same place after
  the same number of ticks (logged at ticks 50, 100, 200 and 300).
- **PAL does not compensate for 50 Hz.** A race still ticks every two
  fields, now 25 times a second instead of 30: the game runs about 17%
  slower than NTSC, and only the times shown are converted. So PAL has
  no time step to borrow for a "real" frame-rate unlock.
- The structures (cars of 0x114 bytes, the flyers of 0x34 and 0x38
  bytes, the frame of 0x22bf4 bytes, Galaxian's state) and the mode
  numbers (1 race, 9 title demo, 0xe name entry, 0x1d replay, 0x26
  ending) are the same in the three versions checked. So are the
  thresholds rr_fps.c uses (the credits fade from 0x6af, the replay fade
  0x5a, the demo car from 0x4b, the finish fade 0x1e/0x5a).
- **One difference:** after time is up, SLPS-00001 starts its count at
  0xff and writes the text at 0xdf, where SCUS-94300 starts at 0x10e and
  writes at 0xee (`RRA_TIMEUP`).

## Japan (SLPS-00001)

- **The first libetc's VSync() keeps no count of vertical blanks.** VSync(0)
  masks the vertical blank's interrupt (the BIOS's handler acknowledges it
  otherwise; libetc's pointers to GPUSTAT, I_STAT and I_MASK are at
  0x80077428), clears the blank's bit in I_STAT, polls until it is set
  again (interlaced: until GPUSTAT's field bit changes) and unmasks it.
  VSync(1) only returns the lines since the last wait; VSync(n) for n >= 2
  waits until n * 256 lines have gone by. The library's count of lines at
  its last wait is at 0x80077438.
- **So the patch keeps the count itself** (`rr_oldetc.h`, under
  `RRA_OLD_LIBETC`): one each time it waits for a blank as the library
  does, and between its waits so many as whole fields' lines (263 at most
  each) have gone by on root counter 1 since the blank it last saw. The
  count and that line are the last words of struct rr_fps's page, VSYNC_V
  beside them; every call of VSync() is the patch's. Polling the
  interrupt status without masking it, as a first try did, never sees the
  bit (the handler takes it first): every wait then ran to the patch's
  give-up of 0x2000 lines, some 31 fields, and the game crawled.
- **The libraries are older** (libgpu, libgte), so their routines were
  found from the game's calls and by their words: ClearOTag() is a leaf
  whose `jr $ra` (0x80045b38) has the returned address set in its delay
  slot; the strip routine's four copies are at 0x80044410; the model
  routines' three depth shifts are at 0x8004263c, 0x80042834 and 0x800438f8
  (the third with a `lwc2 $6` between the OTZ read and the shift, which
  the stub's read of OTZ again does not mind); rand() is the BIOS's at
  0x800497c8.
- **No Code Optimizations:** the library's wait reads a device register,
  which the interpreter cannot foretell, so the version does not offer it.
- Checked: the title screen ticks at the game's own rate at 120 fps as
  without the patch, Galaxian and the title demo get a picture every
  frame, and a race driven for 10800 frames at 120 fps on Vulkan with all
  three patches on passed its checkpoint without a validation error.

## Testing

- `tools/patch_manager/run.sh`: the unit and core lanes for every serial
  listed.
- The workflow rebuilds this directory and checks it against the tree.
- **Driving test.** To be checked like play, drive a race with the
  patches on, using the renderer the player uses. The sandbox test was a
  bot that holds accelerate and steers at the line a CPU car leaves:
  - it keeps the last few thousand places of `CARS[0]`;
  - it aims at the place about 700 units past the nearest one;
  - it steers right where that place's heading (atan2 of the x and z
    distances, in 4096ths) is more than 40 ahead of the player's yaw at
    `PLAYER + 0x24`, and left where it is more than 40 behind.

  Started from the race start (mode 1, state 0), it drives the course,
  overtakes and passes checkpoints. With vkhost on lavapipe it drove
  SCES-00001 for 9000 frames at 100 fps with every patch on, without a
  validation error.
- Savestates made with the software renderer load on Vulkan. An
  open-loop list of inputs does not replay the same drive: steer from
  the game's state instead.

## Graphics Enhancements at the race's start, every version

The course's map (RRA_COURSE, which CellZone reads the cells' zones
from) is 0 until the race's tick 300, then 1 for the first three
courses and 2 for the fourth (RRA_COURSE_SEL < 3), set in the race's
handler. Map 0's zones reach less far: with the stock game too, the far
course before the camera at the start (the overpass beside the
signal) shows only once the map changes, some seconds after GO. The
cells further out are now taken from the race's map from the start
(rr_gfx_cells sets the word for its walk and puts the game's back
after); the game's own cells are its own, as ever. The zones' caches
are worked out again when the map changes, the key with its low bit
set so a key kept by an older build in a savestate is not taken.

Ridge Racer Revolution (slus00214/rrr_gfx.c) has it the other way: its
map is 1 from the start in some modes and 0 from a few seconds in
(0x80023c98), and its walk takes 0 throughout. Its word is 0x801f9a7c;
the walk read 0x80209a7c before, so its zones' cache was never worked
out again, and the tunnel past the start showed late.

Checked from two savestates taken at the start, standing still: the far course is there
from the countdown on, with no jump when the game's map changes.

## Graphics Enhancements' primitives in patch memory, every version

What the patch draws more (the extra cells' passes, what stands by
them, and the far block) went into the game's own primitive buffer for
the frame, after the game's, with room kept for what the game draws
after the course. It now goes into a buffer of the patch's own for each
of the game's two frames (rr_gfx_buf, 0x14000 bytes each, at 0x80858000
before struct rr_gfx), and PRIM_NEXT is put back where the game left it:
the game's buffer is used as without the patch.

The core takes none of the console's time for a GPU command the DMA
reads from patch memory (gpu.c, the FIFO's patch bits), so the value no
longer asks for a GPU clock of 2x. Checked on the USA disc in a race
with the bot, with vkhost on Vulkan and the user's options:

- FPS Unlock off, 14,000 frames: the player's and the cars' state every
  200 frames is the same with the clock at 1x and 2x, with the
  primitives in the game's buffer or in the patch's. With Graphics
  Enhancements on, the game waits three fields for one picture in that
  run (at a lap's end), the clock and the buffer making no difference;
  without them it never does. That one is the CPU's, not the GPU's.
- At 59.83, 60, 90, 119.65, 119.88 and 120, 8,000 frames each: the
  same state as before the change, but for one sample at 119.65 where
  a car's drawing word (+0x2c) differs and the next agrees again. FPS
  Unlock's own value asks for 2x or 4x at those rates anyway.
- The pictures differ by a few dozen pixels in some frames, small
  things the game draws or leaves out by the GPU's timing; the same
  happens between 1x and 2x with the old code.
- Run-Ahead (vkhost's model of RetroArch's, one and two frames ahead),
  with the accelerator held from the race's start: every kept frame's
  state is the plain run's, with FPS Unlock off and at 120. With FPS
  Unlock off the state matches the build before the change, which asked
  for 2x, frame for frame.

The code is at 0x808B0000 (the sixth version); 0x808A8000 joins the
earlier versions' places, for every version of the game.

## The cars' farther models in a free section, every version

Graphics Enhancements draws a car's whole model to twice the game's
distance (0x1a00, the game's 0xd00) and its simple model likewise
(0x4a00, the game's 0x2500). Those models were drawn in the game's own
time: with FPS Unlock off, a lap's end with cars near took the game
three fields for one picture where it takes two without the patch (one
frame in 14,000 on the USA disc, gone with either distance put back).

What is drawn past the game's own distances is now drawn in a free
section (the core's FREE word, as the patch's other drawing is):
rr_gfx_cull.S's three stubs take the place of the branch after each
distance test and of the branch where the two models' code meets again.
A model the game draws itself is drawn as before, in its time; one only
the patch draws opens the section, which closes where the two meet.
rr_gfx_lod_open, the last word of struct rr_gfx's room, says the
section is the stubs' own.

Checked on the USA disc in a race with the bot, with vkhost on Vulkan
and the user's options:

- FPS Unlock off, 14,000 frames: every picture takes two fields, as
  without the farther models.
- At 59.83, 60, 90, 119.65, 119.88 and 120, 8,000 frames each: the
  player's and the cars' state every 200 frames is the build before's.
- Run-Ahead one and two frames ahead and a state saved and loaded back
  before every frame, in the managed context RetroArch's Run-Ahead uses
  (vkhost's VKHOST_LIFETIME), with FPS Unlock off: every kept frame's
  state is the plain run's. In the ordinary context one frame differs
  (a car's drawing word, a frame late): an ordinary load starts the
  core's Geometry Correction afresh, and a picture the frame ended in
  the middle of then culls one face by its precise corners the other
  way (NCLIP 7, not -7).

The code is at 0x808B8000 (the seventh version); 0x808B0000 joins the
earlier versions' places, for every version of the game.

## The far drawing left out of the pictures FPS Unlock throws away

With FPS Unlock's Interpolated type (and with Real, on the title
screen's race, replays and the credits), a scene's handler still runs
its course routine each tick, the calls that make the course's
primitives left out (rr_skip), and its picture is thrown away: the
pictures shown are drawn again by FPS Unlock (rr_draw). Graphics
Enhancements drew its extra cells and its far block into that picture
all the same, in a free section.

rr_skip now leaves FPS Unlock's word for Graphics Enhancements, the
frame buffer's address with bit 0 set, 0x28 bytes before the Real type's
phase word (RRA_GFX_SKIP_BACK); rr_dispatch clears it before and after
the handler. rr_gfx_more finds it there for the frame being drawn and
does only the game's call of SetFarColor. Graphics Enhancements reads the
word whether FPS Unlock is in or not; with FPS Unlock out it is left as
it was or never written, and only a word that happened to match the
frame being drawn could leave the far block out.

Checked on the USA disc, the title screen's race run by the game, with
vkhost on Vulkan and the user's options, 6,000 frames, a picture every
50: every picture is the build before's at 60 and 120 Interpolated, at
120 Real and with FPS Unlock off. The player's and the cars' places are
too. Two words of every car (+0x1c, +0x2c, 0x801ece34 on) that the
build before set where the thrown-away picture had its far block now
stay as the game without Graphics Enhancements leaves them. Run-Ahead
one frame ahead and a state saved and loaded back before every frame,
in the managed context, at 120 Interpolated: every kept frame's state is
the plain run's.

The code is at 0x808BA000 (the eighth version); 0x808B8000 joins the
earlier versions' places, for every version of the game.

## RR30's Graphics Enhancements and Geometry Correction

RR30's routines are recompiled, so the words differ where the logic does
not:

- The course passes' two calls are 0x40 and 0x24 bytes before the return
  of the SetFarColor() call rr_gfx_more replaces, not 0x48 and 0x28
  (RRA_GFX_TRACK1_BACK and RRA_GFX_TRACK2_BACK in each header).
- The depth shifts (RRA_CULL_SITES) are 25, not 30: RR30 has no routine
  like SCUS-94300's 0x80035620, whose callers are among the modes it left
  out, so its five sites and its Geometry Correction write go too.
- In Geometry Correction's far branches, the compiler put the second
  count's subtraction after the first's clamp. The branch still goes to
  the clamp of a count with the other count 0 in its delay slot: the
  subtraction that follows subtracts the slt's 0.
- ClearOTag() is libgs's newer one: it ends the table with a terminator
  primitive (0x8007899c) rather than 0xffffff, and returns through
  `jr ra` with the stack's `addiu` in its delay slot, which the jump to
  Geometry Correction's code keeps.
- The block table's pointer is a small-data global, 0x8006f654, not the
  word before the cells' bits as in the other versions. With the wrong
  one the far passes read garbage blocks and the game hangs at the
  race's start.

Checked on Vulkan (lavapipe) and the software renderer: a bot drive of
10800 frames at 120 fps with FPS Unlock, Code Optimizations, Graphics
Enhancements and Geometry Correction (Internal) on, the race going on
lap after lap without a validation error; buildings past the game's edge
drawn, the walls' textures straight.

## Real: every version

FPS Unlock Type = Real, at the settings with a Real (59.83 and 60, and
49.76 and 50 on a PAL console for the Bonus Disc and the European disc),
runs the race a tick every field. The title screen's race, replays and
the credits stay Interpolated. RR30 had it first; the USA disc's is the
same edits found again in its own code, and the European and Japanese
discs' are the USA disc's found again in theirs (see "Real on the USA
disc" and "Real on the European and Japanese discs" below).

How it is put in:

- A Real group of FPS Unlock (`slus90049_fps_groups`): the race's logic
  edited for a tick of half the length, its code in patch memory at
  0x808d0000 (`rr_slus90049_real_code.h`), and a word, 1, at the FPS
  code's state + 0xff8. `rr_dispatch()` sees that word and runs the race
  handler every loop, drawing nothing in between; `rr_wait()` then waits
  one vertical blank. The CD and the sound keep the game's pace: they
  tick before every other race tick.
- The group's words must not be FPS Unlock's own words: a patch counts
  as in only while all of its own words are, and its rate and clocks go
  with that. Redirecting FPS Unlock's dispatch and wait from the group
  left the patch "out", the rate at 59.94 and the CPU at 100%.
- The state + 0xffc word is the race's tick phase, toggled at the race
  handler's entry. `struct rr_fps` must stay under 0xff8 bytes.
- A whole race tick in one field needs the CPU at 240% at least (a long
  drive on the bot never fell behind at 240%, 230% did); Real asks for
  270% (`real_cpu_percent`), Interpolated's 230% stays as it was.
- `real/` makes the header: `gen_real.py` from RR30/RIDGE.EXE of the
  disc, with the edits in `real_edits.py`, routines with words added
  moved by `reloc.py` (jump tables included), helpers assembled by
  `asm.py` (mipsel-linux-gnu binutils).

The method (a council of three decided it, 2 to 1): keep RR30's units,
and change what a tick does, so that two ticks do what one did:

- A step added a tick is halved. Halving rounds by the tick's phase
  (`(d + phase) >> 1`), so two ticks add exactly d where d holds still.
  Where the stock step is itself rounded (a shift with its bias), the
  stock step is worked out first and then halved this way: a shift of
  one more drops a further fraction each field. That is how the push,
  the position's move, the CPU cars' move along their heading and the
  engine's smoothing are halved: a shift of one more had the top speed
  3% low (the push), held a slow car still at the start where >> 8 moved
  it (the position), and stopped the engine's smoothing 15 short of its
  target where stock stops 7 short.
- A decay of k a tick becomes sqrt(k) a tick: 0.996 is 0.998, 0.94 is
  0.97, 143/160 in the air is 151/160. These divide and truncate: stock
  loses half a unit a tick to that on average, two fields a whole one,
  which held the velocity at 134 in the wheelspin where stock's reached
  142. So they add a quarter of the divisor first (250, 25 and 40), and
  lose a quarter a field. The velocity's square root (|velocity + push|,
  >> 6) does the same, + 16 before the shift. A decay whose tail steps by 1
  (x 31/32, x 15/16,
  truncated toward 0) takes half its stock step, rounded by the phase,
  so the tail still takes a step every two ticks (`dec_helper`).
- "Move 1/5 of the gap a tick" becomes 1 - sqrt(0.8) of it
  (x 0x360da3a4 >> 33 in place of x 0x66666667 >> 33), rounded to the
  nearest: toward 0, as stock rounds, the smaller step stops short of a
  gap under 10 (stock's under 5), which held the heading back a field or
  two at the start of every turn. Rounded, a held turn reaches +30 and
  +200 of heading in the same fields as stock's (pressed on either field
  of a stock tick).
- A count of time moves on every other tick only (phase 1): the race's
  count RACE_FRAME, the time left, the lap's and the race's times, the
  timers after the race. They keep 30 Hz units, thresholds and the times
  shown, and an "== N" event (the countdown's sounds) fires once.
- A change since the last tick is half as large since the last field.
  The rpm's first loss (0x80020a68, s0) is the engine against the
  wheels: the change of rpm x the gear's ratio since the last tick,
  outside a dead zone of -12500..100000 (one transmission), / 2048 or /
  366. It is taken whole, not halved with the rest of the rpm's step,
  and its dead zone is halved. Halved, a gear change (all of its change
  in one field) brought the rpm down half as far: the car ran on at the
  higher rpm, with more push, shifted 1 to 3 and was 25% faster at the
  start. The step keeps it at 0x808cfff8 for `speed_step`.
- A choice made once a tick stays once a tick: the automatic gearbox
  (a gear up over 6400 rpm, down under 3500 - 200 x (6 - gear)) sees
  5000 rpm on phase-0 fields, which changes nothing, so it changes gear
  at most once a stock tick.
- An event is not a tick: a hit on the course's side (0x80022d40, after
  the push back of 0x80030474) takes +0xb0 x 0.8 and the velocity x 0.7
  once a hit. A car grazing a wall hits it about as often a second at
  either rate (6 and 7 hits in the same 50-frame grind), so the factors
  stay. Taking their square roots, as an earlier cut did, let a car
  scrape along a wall at nearly twice the stock speed.
- RR60 is a guide, not the target: it keeps some 30 Hz factors at 60 Hz
  (the engine's 1/8 and 1/16 smoothing, the pedal's ramp of 25, gp+40's
  halving), which changes how the game drives. Real keeps the stock
  game's timing.

What was ported (RR30 addresses):

- The car (0x8006f860): +0x82 gear, +0x84 rpm, +0xa0 velocity, +0xa4 the
  engine's push, +0xb4 the drive model's state (0 grip, 1 slide,
  2 recover, 3 wheelspin at the start).
- Physics, 0x80022540: +0xac's steps, yaw += 3 x yaw rate (halved),
  position += velocity >> 8 (>> 9), in the air height / 8 and gravity 12
  (/ 16, 6), the air-time counts (16 to 31, 21 to 41).
- Speed, 0x8002046c (jump table at 0x80018138): the engine's push
  (speed x gear >> 20 or >> 17, now 21 and 18): the velocity is the sum
  of 0.996 of itself and the push (0x800298f4), so the push is added a
  tick. The rpm step, the pedal's ramp, the engine's smoothing, the
  landing boost, the slip the sound reads, gp+40's smoothing, the decays.
  Its two "time left < 30" stay: the time left keeps stock units.
- The four drive-model handlers it calls by +0xb4: 0x80029aa8 (grip),
  0x8002a2a0 (slide: the slide's energy 0x8006f6e4 drains by half of
  each stock step, the yaw rate gp+824's push and decay, heading += yaw
  rate / 512), 0x8002a18c (the slide's angle), 0x8002a9b0 (recover:
  gp+820, gp+832), 0x8002ac68 (wheelspin: its energy 0x8006f6dc).
- The race handler, 0x8001b9a0: its counts as above.
- What flies ticks every field (at first it ran on phase-1 ticks only):
  - the helicopter, 0x80034554 (at 0x801dc280): its step along its path
    (1, 2, 4 or 16 by how far it is) is (step + phase) / 2; its place
    eases to the path's by 1/12 (1/4 near the path's ends) a tick, which
    is 1/23 (1/7) now, the square root's step; its turns go by the step.
  - the airliner, 0x80034dc8 (at 0x801dc118): its place moves by its
    velocity x 200 >> 17 a field (>> 16 stock); its count to 1800 moves
    on phase-1 ticks.
  - the others, 0x80035358 (eight of 0x34 bytes at 0x801dc300): their
    counts move on phase-1 ticks, and a new one is tried for on phase-0
    ticks only, as often a second as stock; their place eases by 1/32 a
    field (1/16 stock). Their step along their path is the stock tick's
    over its two fields: phase 0 adds half and keeps the rest (a word a
    bird, 0x808c0fd8, past rr_fps.c's state, cleared when Real comes
    in), phase 1 adds the rest. A bird that crosses into the next part
    of its path halfway keeps the step it started the tick with, and
    only a phase-1 field ends its path, as stock.
  Checked: the airliner moves 27 units a field where stock moves 54 a
  tick, every field the same; the helicopter 4 to 5 a field. The
  helicopter's path picks its step by the player's distance, so it parts
  from stock as the cars do.
- The random numbers (rand, 0x80039238, its seed at 0x801dc798): in a
  race the wheelspin's shake (0x8002ac68), the birds and the airliner
  draw them; the CPU cars draw none. Every field draws them now, so
  rr_fps.c puts the seed back after the second field of each stock
  tick: the first field starts from the state the stock tick starts
  from, so its draws are the stock tick's. Checked: a minute's race,
  the player standing still from the same state, the game drew 1882
  numbers in both, each on the same field as stock or one later.
- The race's time 0x8006f5aa moves on phase-1 ticks, keeping its 30 Hz
  units. What turns by it (the rotor, the signs, the flags, and the part
  of a thing beside the course that rolls by sixteen a tick, `rr_roll`)
  is drawn half a tick past it on the others (rr.back), so it turns every
  field. What steps by it (a picture changed every four ticks, a light
  that blinks) keeps the stock game's pace. Its readers in a race, counted
  over a whole race on the USA disc: those three turning ones, the roll
  (the USA disc's 0x800167EC, the time there at 0x8007F11C, turned at
  0x80015664, which had been left out: it stepped
  16 a stock tick, now 8 a field in Real and 4 a picture at 120 in
  Interpolated) and four that step (0x800162A4, 0x80016400, 0x80016750,
  0x80016E48).
- The CPU cars (0x800283e8, twelve of 0x114 bytes at 0x800b9918, their
  routines taking the car's +0x58 as s0) tick every field. At first
  they ran on phase-1 ticks only (a council's 2-1 first step); their
  move and speed are ported now:
  - their speed, 0x800263d0: a target and a step are picked from the
    car's tables, and the step is added a tick: half of it, rounded by
    the phase;
  - their move, 0x80027498: along their heading speed x cos/sin >> 16 a
    tick (>> 17), across the road x sin >> 11 (>> 12), the start's step
    +0x100 / 3 (/ 6), in the air the fall's speed +10 a tick (+5) and
    the height + it / 8 (/ 16), the ticks in the air and the landing's
    bounce counted on phase-1 ticks, the bounce's angle added half a
    tick, the wheels' turn + the speed (half). Their velocity words
    (+0x64, +0x6c) hold the half-tick step now.
  - With the player standing still from the same state, the CPU car's
    place along the course stays within 1% of the stock car's for the
    whole race.
- The replay's recording, 0x8002d880: the player's and the leader's
  place and angles go into 1800 entries (0x8002d680), one a tick, which
  the replay plays back one a tick. At a tick a field it would hold half
  the race at double speed; it records on phase-1 ticks only.
- The wheel's turn, 0x800221f0 (called by the physics, which steers by
  it): +0x74 steps 1280 a tick while steering, to a stop at 5120 (it
  steps while under 4096). Real steps 640 while under 4481, to the same
  stop. Let go it halves a tick (181/256 now), in the air quarters (a
  half now); the body's roll gp+692 +-6 a tick (3) and x 7/8 (15/16).
  With 640 and the old limit the wheel stopped at 4480, and a held turn
  turned less.
- The two views (0x8002e21c; triangle switches mode 1 and 3):
  - in-car (mode 1): the car's place and angles each tick, 24 up, the
    roll less twice gp+692 (the body's roll, ported). Nothing of its own
    to port.
  - chase (mode 3): its yaw gp+888 moves 1/4 of the way to the car's a
    tick, now 1 - sqrt(3/4); its pitch is the car's plus 80 less the
    body's offsets (0x8006f6c4, f6cc, f6d0, f6d4); its place is behind
    the car at gp+888 less 1/6 of the gap to the car's heading, made new
    each tick.
  - Checked through a held turn from the same state: the view's place
    against the car's within 1 to 4 and its yaw within 10 of 4096 of
    stock's at every field. Real moves it every field, where stock moves
    it every other field.
  - Then the view's matrices (0x8001f0a0) and the texture streaming's
    place (0x80033b54) are made from it each tick: nothing to port.
- The body on the road, 0x80030a74 (the physics' call): the physics
  rebuilds the body's place, pitch and roll from the road each tick, and
  this adds offsets to them (the wheels' gaps x 4 to the pitch +0x28 and
  the roll +0x20, 0.3 of them and |sin(roll)| / 64 to the height). They
  are offsets, not steps, and stay as they are; an earlier cut halved
  them, which put the chase view 7 lower than stock's. +0xac's share of
  the push is a step, half already as the push is.
- The body's dip, 0x8003092c (a leaf, so its edits are inline): the
  offset 0x8006f6cc added to the roll (whole, the roll being rebuilt
  each tick) ramps +1 a tick (now on phase-1 ticks), -2 (-1) and
  x 3/4 (x 221/256).
- The rev counter's needle, 0x80021478: 1/4 of the way to the rpm a tick,
  now 1 - sqrt(3/4).
- Read and left as they are: the view's matrices (0x8001f0a0, made
  from the view each tick), the sound effects' voices (0x8003898c and
  0x80036ecc set each tick from the cars), the sound's and the CD's
  ticks (0x800366ec, 0x800360f8), which keep the game's pace already.

What was checked:

- The same inputs, frame by frame, from the same mid-race state: the
  heading through a held turn stays within about 10 of 4096 of stock's,
  straight-line speed and top speed match, and a wall grind hits the
  wall as often.
- Accelerating from the start, no steering, stock and Real from the
  same boot: the rpm, the gears (1, 2, 3 at the same ticks), the
  velocity and the distance stay within 1% of stock's (the USA disc
  within 0.1% of the distance, RR30 within 0.3%); the top speed is
  stock's (1165 to 1167).
- A bot drive of a whole race from the same state, stock and Real: the
  distance covered stays within 1.5% of stock. Lap times do not gauge
  the physics: the bot steers by the CPU car's trail every frame, and
  every wall it hits costs seconds. At 60 Hz it is steered every tick
  and hits fewer: on Vulkan, stock 1'03"901, 1'07"700, 1'03"997 (2nd,
  3'15"598), Real 0'58"111, 0'57"592, 0'58"388 (2nd, 2'54"091).
- Pause (and its menu), going back to the race, switching to
  Interpolated and back in a race, and a state saved and loaded in Real
  all keep the race's count at one a two fields.
- Vulkan with the validation layer, 14400 frames: no errors.
- The start: stock's rpm in wheelspin cycles 6610..7160 (the step
  overshoots), Real's 7070..7600; the velocity, the gears and the
  distance follow stock's (above).
- The race ends, its replay plays (Interpolated) as long as stock's
  (about 3100 fields each), the title follows.
- Not yet on hardware.

## Real on the USA disc (SCUS-94300)

The USA disc's code comes from an older compiler: the same logic in the
same order, with other registers, divisions where RR30 multiplies by a
reciprocal, and absolute addresses where RR30 has gp-relative ones. So
none of RR30's words carry over; each edit was found again in its code:

- The routines, by matching the race handler's calls, and theirs, with
  RR30's:
  race 0x800143cc, physics 0x8001bd80, speed 0x800195b0 (its jump table
  at 0x80010108), grip 0x800267a4, slide 0x80027074, slide angle
  0x80026f24, recover 0x800278a4, wheelspin 0x80027be4, steering
  0x8001b9d4, view 0x8002b520, body's dip 0x800334b4, gauges 0x8001a9a4,
  the helicopter 0x80038328, the airliner 0x80038c74, the birds
  0x8003922c, the CPU cars' speed 0x800228a0 and move 0x80023b48 (from
  the CPU update 0x80024b8c), the replay's recording 0x8002a99c.
- Each edit by its place in the routine lined up with RR30's (by
  instruction and constant), then read by hand: "1/5 of
  the gap" is x 20 / 100 or x 2 / 10 by a division here, so its words
  (the division's checks are dead with a constant divisor) take the
  same multiply as RR30's; the push is (speed x gear) >> 8 >> 5 >> 7
  (or >> 4), all stored at 0x8001a0c4, where it is halved by the phase.
- The car is at 0x80080194, the CPU cars at 0x801ece34 (0x114 each), the
  race's count at 0x80176ae4, which its handler compares with 2 before
  it adds (RR30's with 3 after): `rf_tick` hands it the count before,
  or 0xffff on a field it does not move.
- The phase is the last word of the FPS code's state (0x801f8ffc, in the
  game's RAM, as the USA disc's FPS code is), its "Real in" word before
  it, the birds' steps before that.
- Its random numbers come from the BIOS's rand (A(2Fh), the stub at
  0x80040fb0), whose seed rr_fps.c cannot read: with Real in, the stub
  jumps to the same generator in patch memory, its seed at 0x808cfff0
  (RRA_RAND_SEED), which rr_fps.c keeps as on the Bonus Disc.
- `real_scus94300.py` holds the edits; `gen_real.py SCUS-943.00
  real_scus94300` makes `rr_scus94300_real_code.h` from the disc's
  executable.
- Checked as on the Bonus Disc: accelerating from the start (above),
  a bot drive from boot (the same distance as stock's for the first
  1100 fields, within 0.2%; the bot parts from stock's after, as it
  steers every field), from boot into a race at every rate on Vulkan,
  with the other Ridge Racer options on.

## Real on the European and Japanese discs (SCES-00001, SLPS-00001)

- The European disc's code is the USA disc's, each routine moved by an
  offset (0x3c8 to 0x834), and its data elsewhere: `real_sces00001.py`
  runs `real_scus94300.py` with its offsets and addresses (the race's
  count, the gp+40 of RR30, the replay's recording, the at each count's
  store uses). Every edited word is checked against the disc's own by
  `gen_real.py`. Its FPS code's state is in patch memory (0x808c0000).
  Its Real is at 49.76 and 50 on a PAL console (the game ticks 25 a
  second there), at 59.83 and 60 on an NTSC one.
- The Japanese disc's code is the USA disc's logic built again: other
  registers and constants in places ("1/5 of the gap" a division by 5,
  the slide's energy and the CPU cars' sideways move with RR30's shifts).
  `real_slps00001.py` has each edit's address (where its routine lines up
  with the USA disc's) and its own edits where the words differ. Its FPS
  code keeps its own count of blanks in the state page's last two words
  (RRA_OLD_LIBETC), so its phase is the word before them (+ 0xfec).
- Checked as the USA disc: accelerating from the start, stock and Real
  from the same boot. Europe follows stock's rpm, gears and velocity as
  the USA disc does. Japan's Real follows the USA and European discs'
  stock to the unit; its own stock is slower out of the wheelspin (by 10
  to 20 in velocity, then the same). Most likely the random numbers: the
  wheelspin's shake draws them, stock from the BIOS's state (another BIOS
  here), Real from its own seed, the same on every disc, which is why
  the three discs' Real runs agree to the unit. From boot into a race at
  every rate on Vulkan.

## Widescreen, every version, and Ridge Racer Revolution's

`patch_<serial>_widescreen`, "Widescreen (Restart)": OFF, Auto, 16:9,
16:10, 32:9, 21:9 (the core's 64:27), Auto by default. Auto takes the
aspect of the core's Widescreen (Hint) where that is enabled and the
Widescreen Mode Type is Auto, and is off where the hint is. Each value's
param is the horizontal scale, 4:3 over the aspect, in Q16, the word
after the code's state (`PATCH_MANAGER_WIDESCREEN`, as Burning Road's).

`rr_ws.c` and `rr_ws_stubs.S` are one source for Ridge Racer's four
executables and Ridge Racer Revolution's four, and Wipeout's (see
`../wipeout/README.md`, with its culling): each version's header
gives the addresses and `RRA_WS_RACE_MODES` / `RRA_WS_LISTS`. What the
code keeps is at 0x808E0000 (the word the GTE reads, then the scale at
+0x10), its buffers after it to 0x808F8100, the code at 0x808F9000.
Three words of the game's go to it, each a call:

| | the loop's ClearOTag | the loading game's ClearOTag | DrawOTag's `jalr $v0` |
|---|---|---|---|
| SCUS-94300 | 0x80011C00 | 0x8002DEE4 | 0x80041A9C |
| SCES-00001 | 0x80011EFC | 0x8002E274 | 0x8004234C |
| SLPS-00001 | 0x80012450 | 0x8002E5A0 | 0x80045C2C |
| SLUS-90049 (RR30) | 0x8001967C | none | 0x8003B5E0 |
| SLUS-00214 | 0x80019C4C | 0x8002A094 | 0x80057ADC |
| SCES-00242 | 0x80019B70 | 0x8002A17C | 0x80057D24 |
| SLPS-00150 | 0x80019C38 | 0x8002A068 | 0x80057A48 |
| SLPS-00150 (Rev 1) | 0x80019BF8 | 0x8002A028 | 0x80057A08 |

- The loop's clearing of the frame's table sets the GTE's word for the
  mode it then runs: a race (1 here, 17 in Revolution), its demo (9, 19)
  and its replay (29, 32), read from each executable's table of mode
  handlers. The core then scales the screen X of every vertex the GTE
  projects, so the 3D is the wider view. The loading game's clearing
  clears it.
- DrawOTag's call of the GPU's driver hands the code the list. In a race
  the HUD is in the places of the frame's tables nearest the front:
  Ridge Racer's 704-place table (frame +0x70, sent from its start) has it
  in its last two places (the game's own pictures in the one but last,
  FPS Unlock's pictures between ticks in both); Revolution's race table (frame +0xCC, sent
  from +0xBC8) in its first three (texts, the mirror's frame, the
  course's map), and its mirror's table (frame +0xBCC, sent from +0x16C8)
  sets the mirror's drawing area in its last place and puts it back and
  draws the mirror's name in its second. Each place's nodes are copied
  into the frame's buffer, narrowed, and the place linked to the copy;
  the game's own nodes, a part of them data it links in every picture
  (Ridge Racer's labels and tachometer at 0x80153C84), are never written,
  and a list sent again (a pause) is not copied twice.
- What each piece of the HUD is narrowed about is where it sits: 320 for
  what lies from x 232 on, or from 200 on below y 140 (the tachometer,
  the speed, the gear, the lap time, the position in Revolution); 0 for
  the left column and the line of letters along the bottom (the course's
  map, the times, the ranks, the car's or the music's name, which comes
  in letter by letter); 160 for the rest (the time and position in Ridge
  Racer, the mirror, a message, the pause). A drawing area is narrowed
  about 160 unless it is the whole screen; a fade the screen's width is
  left as it is.
- Every other picture (the title, the menus, the game played while the
  disc loads, the record's name, the rankings, the credits) is copied
  whole, narrowed about the middle, and sent with two black tiles over
  the sides after it: 4:3 in the middle.
- Sprites become textured quads of the page the last draw mode set.

Culling: driven at 16:9, 21:9 and 32:9 in both games, with Graphics
Enhancements and FPS Unlock on, nothing at the screen's edges was seen
missing (the course, what stands by it, the cars, the rear-view mirror's
picture), so the game's culling is left as it is. The code agrees, read
for what Wipeout needed (see `../wipeout/README.md`: a test of a thing
against the screen's sides made on the CPU, lists of what is seen by the
way the view faces, sprites sized on the CPU):

- Nothing is put on the screen by the CPU. Every division the game ran
  through a race (traced, the USA discs of both games) is a place along
  the course modulo its length, an angle, or a time shown; none is a
  depth (the projection's distance is 320, `SetGeomScreen`, and no
  product of it is divided by one).
- Ridge Racer's course and scenery (0x800340CC, 0x80036778 on the USA
  disc) leave out a quad whose four corners are all past x 320 or all
  past y 240 where the GTE put them: the narrowed X, so a wider view
  keeps what it shows.
- Ridge Racer Revolution's cells (`RRA_CELLSMAKE`) are kept by their
  depth alone, between the near and the far edge, not by their side.

On the bonus disc the patch goes in only with RR30, as its others do, and
its aspect is the wider one only while it is in
(`PATCH_MANAGER_WIDESCREEN_IN`): the disc's menu and Turbo Mode stay 4:3.

## Still to do

- Nothing known.
