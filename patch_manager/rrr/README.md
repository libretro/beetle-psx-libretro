# Ridge Racer Revolution's patches

Everything known about Ridge Racer Revolution in Patch Manager: the
versions, what each patch does and how, where the game keeps what the
patches use, and what is still to do. Ridge Racer's own notes are in
`../rr/README.md`; Revolution's engine is the same in most things, and
where this file says "as Ridge Racer's" the details are there.

## The versions

| Serial | Disc | Boot file | Game | Patches |
|---|---|---|---|---|
| SLUS-00214 | Ridge Racer Revolution (USA) | SLUS_002.14 | RIDGE.EXE | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction, Fast I/O, Skip Galaga '88 Minigame at Start |
| SCES-00242 | Ridge Racer Revolution (Europe) | SCES_002.42 | RIDGE.EXE | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction, Fast I/O, Skip Galaga '88 Minigame at Start |
| SLPS-00150 | Ridge Racer Revolution (Japan) | SLPS_001.50 | RIDGE.EXE | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction, Fast I/O, Skip Galaga '88 Minigame at Start |
| SLPS-00150 | Ridge Racer Revolution (Japan) (Rev 1) | SLPS_001.50 | RIDGE.EXE | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction, Fast I/O, Skip Galaga '88 Minigame at Start |

- The boot file is a loader. It shows the logos and loads RIDGE.EXE,
  the game, at 0x80010000 (0x67800 bytes in every version). The boot
  files of the two Japanese discs are byte for byte the same; their
  RIDGE.EXE differ.
- The games' entry points: SLUS-00214 0x80056014, SCES-00242
  0x8005625c, SLPS-00150 0x80055f80, SLPS-00150 Rev 1 0x80055f40.
- The two Japanese discs share a serial, so the serial alone cannot tell
  them apart. Patch Manager's game entry for SLPS-00150 is the first
  disc's patches (`rrr_slps00150_patches.h`) with the Rev 1 executable's
  as its `other` (`rrr_slps00150r1_patches.h`, `slps00150r1_game`): each
  has an id word, VSync()'s second word (`lw v0, VCOUNT`: 0x8C426C1C at
  0x80063b40 in the first, 0x8C4269EC at 0x80063914 in Rev 1), and each
  frame the executable whose id word is in memory is the one patched.
  The options are the first's: the two lists of patches are in the same
  order with the same settings. Both keep their code at the same patch
  memory addresses, since only one is ever loaded.
- The first Japanese executable calls VSync() twice more than the others
  (31 calls, in the library from 0x80060000): every call is written.
- SCES-00242 is a PAL game. It ticks 25 times a second, in two of the
  PAL console's fields: its timers count to other numbers (the race's
  ten minutes are 14999 ticks, not 17999), and the credits roll at
  their own pace. Its FPS Unlock offers the PAL list, as Ridge Racer's
  SCES-00001: 49.76, 50, 75, 99.52 and 100 fps.

## The sources

One set of sources builds every version:

- `rrr_<serial>.h` holds a version's addresses as plain numbers (`RRA_*`),
  so the C code, the assembly and the linker scripts can all include
  it: the routines the patches call, the mode handlers, the 22 calls
  FPS Unlock takes down, the variables and tables, FPS Unlock's state
  and code addresses, and the depth sites Graphics Enhancements culls
  at (`RRA_CULL_SITES`, assembly only).
- `build.sh` builds each version with `-include rrr_<serial>.h`, the
  linker scripts run through the C preprocessor first. SLUS-00214's
  headers keep the names they always had (`rrr_fps_code.h`,
  `RRR_FPS_CODE`); the others' are prefixed (`rrr_sces00242_fps_code.h`,
  `RRR_PAL_FPS_CODE`, `rrr_pal_fps_code[]`).
- `rrr_<serial>_patches.h` holds a version's tables, included by
  `../patch_manager.c`.
- SLUS-00214's FPS Unlock code and state are in the game's own memory
  (below); every other version keeps them in patch memory at 0x808c0000
  (state) and 0x808c2000 (code), where the game's own data lies in those
  versions (SCES-00242's data from 0x801f6000 on is 0x3144 bytes lower).
  Galaxian (0x80800000), Geometry Correction (0x80820000) and Graphics
  Enhancements (0x80880000) use the same patch memory in every version.

What each part is, by SLUS-00214's addresses:

- `rrr_fps.c` with `rrr_stubs.S`: FPS Unlock. Its code at 0x801fdf40,
  what it keeps at 0x801f6000 (0x1800 bytes), in the game's own memory
  that the program clears as it starts (to 0x801fa840) and leaves alone.
  Earlier versions of the code were at 0x801f4000 and 0x801fc800
  (`old_code_addresses`).
- `rrr_gal.c`: the Galaxian played while the game loads, drawn every
  vertical blank. Patch memory at 0x80800000.
- `rrr_gfx.c` with `rrr_gfx_stubs.S` and `rrr_gfx_cull.S`: Graphics
  Enhancements. What it keeps at 0x80880000, its code at 0x808a0000.
  Earlier code was at 0x80888000, 0x80890000 and 0x80898000.
- `rrr_geom_code.h`: Geometry Correction, made by
  `../wipeout/gen_geom.py slus00214` (Wipeout's generator), code at
  0x80830010.
- `rrr_slus00214_patches.h`: the tables (writes, waits, settings, the
  patches), included by `../patch_manager.c`.
- `build.sh` rebuilds `rrr_fps_code.h`, `rrr_gal_code.h` and
  `rrr_gfx_code.h`. It needs a mipsel-linux-gnu GCC and binutils and
  python3; the core's own build needs none of it.
- SLUS-00214's words must stay byte for byte as they are: savestates
  hold the code (the game's memory, and patch memory), and a state from
  an earlier core goes on with the code under it.

## How the addresses were found

As Ridge Racer's versions were (`../rr/README.md`). The tools are not in
the tree, because they need the discs.

1. **Routines.** Each routine starts at a `jal` target. Its signature
   is its instructions with the relocated fields masked out: `jal`/`j`
   targets, branch offsets, `lui` immediates, and the offsets of loads,
   stores, `addiu` and `ori` off a register other than `$sp`. The two
   executables' routine lists are aligned with a sequence matcher; runs
   that differ are paired in order.
2. **Instructions.** Within each pair of routines, instructions are
   aligned the same way. That maps every code address of SLUS-00214 to
   the version. Where a pair is too unlike to align whole (in SCES-00242
   the routine the main loop is in, whose start differs), a word is
   mapped at the offset of its nearest mapped neighbour where the eight
   words around it match there.
3. **Data.** Each absolute address the code forms (`lui` and an offset)
   is recorded; for aligned instructions, SLUS-00214's address votes for
   the version's. Every address the patches use had votes, all for one
   address.
4. **Tables.** Each write is moved to the mapped address and its
   original word checked: the same word, or a `jal` to the matched
   routine. Every call of VSync() in the version is written (29 in
   each). The VSync() wait loop's words are the version's own.
   Geometry Correction is made by `gen_geom.py` from the version's own
   executable (its routines all lie in RIDGE.EXE).
5. **Checked in the game**: booted into a race on Vulkan, the bot
   driving, at every rate. FPS Unlock draws a new picture every field
   where the stock game repeats every other one.

The two Japanese executables against SLUS-00214. The first: the library
moves by -0x94 up to VSync() and +0x158 after it, the data by +0x178 to
+0x18c. Rev 1: the library by -0xd4, the data by -0xa4 throughout.

SCES-00242 against SLUS-00214: the game's code moves by -0xdc to +0x260
from routine to routine, the library (from 0x80052000) by +0x248; the
data at 0x8007xxxx by +0x248, at 0x80194cb0 by +0x248 and from
0x80194f68 by +0x24c, at 0x801dxxxx by +0x24c, and from 0x801f6000 on by
-0x3144. Check each address on its own.

## The game's loop

The main loop clears the two ordering tables (the picture's and the
rear-view mirror's), ticks the CD, the music and the time played, runs
the mode's handler (a tick of the game and its picture), waits for the
frame's end, reads the pad and shows the picture. A race waits two
fields: the game ticks at 30 a second.

The handlers FPS Unlock knows: the race 0x800232c4, the title screen's
race (the demo) 0x800524ec, the replay 0x80026ee0, the credits' drive
0x80030ea8. The mode is GAME_MODE (u16 at 0x801dd0bc).

## FPS Unlock

As Ridge Racer's. While a race, the demo, a replay or the credits' drive
is on, the loop runs once a vertical blank, n of them a tick (2 at 60,
3 at 90, 4 at 120). The first loop of a tick is the game's own: the pad
it read, its CD, music and time ticks, its handler, its work on the
course's data. The handler's calls that draw are taken down as it makes
them (22 of them, `rr_calls`) and made again by each loop of the tick,
with the cars, the things flying over the course and the view k/n of the
way from where the tick before left them to where this one did; the last
loop draws where the handler left them. Nothing the game counts or
decides runs more than once a tick.

- **What moves between ticks** (`rr_objects`): the player (0x8007c438
  +0x10), the twelve cars (0x801f9b18, 0x118 bytes each, +0x10), and
  the three things by and over the course (0x801dd1b4, 0x801dd17c, and
  0x801de028, known by its place alone: its angle words are where it
  goes next). Each is kept as its place, a spare word and its angles.
  The view (0x801de360) last, from its own copy. Anything that moved more
  than 0x300 in a tick was put there and is not drawn in between.
- **The calls taken down**: the view 0x800528bc, the player's car
  0x8001b660 and lit 0x8003b2d8, the gauges 0x8001392c, the fade
  0x80019178, the time-up text 0x8002ec90, the course 0x80043230, what
  stands by it 0x800210e0, the cars 0x8001f35c, the mirror 0x8004a150,
  the flyers 0x800343dc, 0x80034db4 and 0x80035354, the ticker
  0x8003a370, the window 0x8002df78, the logo 0x800475d4, the replay's
  cars 0x8001f3fc and text 0x800482ac, the credits 0x80030bdc and their
  cars 0x8001f444, the board held up at the start 0x8002fda0 and the
  banner 0x8002eb50.
- **What also counts while it draws**: the gauges' revs run in the
  handler, its picture put aside. The board at the start slides in and
  out a step each time it is drawn (0x800301fc; BOARD_SLIDE 0x8007746c,
  BOARD_DROP 0x80077470): it is set back before each of its pictures.
- **Rotations by the tick's count** go through `rr_spin`, `rr_swing` and
  `rr_rotor`, drawn part of a tick on between ticks.
- **VSync()**: every call is pointed at the code (`RRR_VSYNC`; the game's
  word is `jal VSync`, 0x0C018E79). The library's VSync (0x800639e4)
  gives a wait up after 32768 turns of its loop, which a faster CPU goes
  through in part of a field, so the wait is made in the code on the
  count the vertical blank's interrupt keeps (VCOUNT 0x80076a58). The
  library's loop (0x80063b54) is also a wait the interpreter passes the
  turns of (`slus00214_loops`, shared with Code Optimizations).
- **The course's data** (0x80031c20) stops when the lines since the last
  wait reach 470: it runs once a tick after the handler, as the game has
  it.
- **The settings**: 59.83 and 119.65 are the console's own rate and
  twice it; 60, 90, 119.88 and 120 are exact. The CPU runs at no less
  than 230%, 340% or 450%, the GPU's rasterizer at 2x or 4x. FPS Unlock
  Type = Real, at 59.83 and 60 (and 49.76 and 50 on a PAL console for
  SCES-00242): below.
- **Other addresses**: PadRead 0x80040194, CdTick 0x8003ce8c, MusicTick
  0x80024e10, TimeTick 0x8003d8d8, RotateY 0x800527dc, RotateZ
  0x8005276c, Sine 0x8005e5cc; FRAME_WAIT 0x80194cb0, FRAME_BUF
  0x80194f68 (the two ordering tables from +0xcc, 0x2c0 words each),
  RACE_PAUSED 0x801dd838, RACE_STATE 0x801de358, TRACK_MIRROR
  0x801dc9c4, PLAYER_RANK 0x8007c508.

### Real

FPS Unlock Type = Real runs the race a tick every field, at 59.83 and 60
(Interpolated's other settings stay as they are), on every version: the
USA disc's below, the others' after it. The title screen's
race, replays and the credits stay Interpolated. The method is Ridge
Racer's (`../rr/README.md`, "Real: every version"): keep the game's
units and change what a tick does, so that two ticks do what one did.

How it is put in, as Ridge Racer's:

- A Real group of FPS Unlock (`slus00214_fps_groups`): the race's logic
  edited for a tick of half the length, its code in patch memory at
  0x808d0000 (`rrr_slus00214_real_code.h`), and a word, 1, at the FPS
  code's state + 0x17f8 ("Real in"). `rr_dispatch()` sees it and runs
  the race handler every loop, the picture the handler's own;
  `rr_wait()` waits one vertical blank. The state's last word
  (`RRA_REAL_PHASE`, 0x801f77fc) is the tick's phase, toggled at the race
  handler's entry: 1 on the fields where the race's counts move. The
  CD, the music, the time played and the course's data tick on the
  fields before the phase-0 ones, once a tick; the pad is read every
  field. `struct rr_fps` must stay under 0x17f8 bytes.
- The game's random numbers come from the BIOS's rand (the stub at
  0x80056ff0). With Real in, the stub jumps to the same generator in
  patch memory, its seed at 0x808cfff0; the phase-1 field leaves the
  seed as it found it, so the numbers are drawn as often as stock draws
  them.
- The demo's and the credits' calls of the CPU cars' routines and of
  flyer C keep the stock code (`KEEP` of the module): they run a tick a
  frame there.
- Real asks for a CPU of 270% (`real_cpu_percent`), as Ridge Racer.
- `real/real_slus00214.py` has the edits, each with what it does;
  `../rr/real/gen_real.py` makes the header (see the module's
  docstring), `../rr/real/reloc.py` moves the routines with words added.

The edits, each routine from the Ridge Racer build whose code is closer
(RR30 or the USA disc), and what is this game's own:

- **Ridge Racer's, found again** (RR30's: the body 0x80014f6c, the
  steering 0x80014b94, the CPU cars 0x8001d2d4 and 0x8001e710, the
  helicopter 0x80033c34; the USA disc's: the speed 0x80012618, the
  velocity 0x800159fc, the drive models 0x80015bbc, 0x800175d8 and
  0x800165e8, the view 0x8002b3b4 in both of its chase modes, the dip
  0x80017e68, the gauges 0x8001392c, the race handler 0x800232c4): the
  same halving, square roots of the decays, "1/5 of the gap" as 1 -
  sqrt(0.8), the counts on phase-1 ticks, the gearbox once a tick and
  the engine's loss against the wheels taken whole, as there. The air's
  gravity here is 12 (6); the gearbox has a lock of 4 ticks after a
  change (0x801dc95c), counted down on phase-1 ticks.
- **The velocity's decay** (x 996/1000 sliding, x 941/1000 otherwise,
  truncated): the stock tick's loss is worked out on the phase-0 field
  from the velocity the tick starts with (kept at 0x808cffe8), half of
  it taken then and the rest (0x808cffec) on the phase-1 field. A
  decay of a field truncated twice (sqrt(k), or (1 + k) / 2 with half
  the push) held the speed up to 1.5% apart from stock's, as wide as
  the truncation's dead band is.
- **The wheels' spin** 0x801de2fc (the engine's rpm lifts by it):
  its decay 0x10000 a tick is 0x8000.
- **The drift** (0x8001685c, this game's own; 0x80194cf4 picks its
  entry or the drift itself). The entry: the velocity and the rpm less
  / (k + 128 or 80) and / (k + 256 or 160) a tick, now / 2D with D / 2
  added first, so the truncation takes half a unit a tick as stock's.
  The yaw rate's push is the turn since the last call x 16: the turn is
  half a field already, so it stays; the heading + yaw rate / 512. The
  drift: its energy (0x801dc924) less half of each of its six drains a
  field; out of energy, the yaw rate x 15/16 a tick (dec16, as Ridge
  Racer's). Both parts' "1/5 of the gap" as the other handlers'.
- **The drift's score** 0x801dc91c (+10, +1, -8 + a random 0..15, +-10
  a tick, halved and capped at 100 at the race's end): its steps on
  phase-1 ticks.
- **The CPU cars**: their speed steps on the phase-0 field, whole (the
  step toward a target, the target from the car ahead's speed among
  others: each car sees the others' speeds as stock's), and they move
  half of it a field (CPU_MOVE). The cars out of sight ahead and behind
  move in the cars' tick itself (0x8001f8b8): their speed's step on the
  phase-0 field, their move halved by the phase. A half step a field,
  each field deciding, had them a half step apart, each target lower,
  3% under stock.
- **What flies**: the helicopter as RR30's. Flyers B (0x800346a8) and C
  (0x80034fa0), this game's own, go from a segment's ends by their tick
  in it: the segments' lengths read twice as long, the tick counted
  every field, and their place + a vector / 4 a tick halved by the
  phase (a vector / 8 held the slow one still). B's count of ticks to
  450 (or 150) on phase-1 ticks. Ridge Racer's birds (0x80035ad0) are
  in the code but nothing calls them.
- **The race handler's own counts**, besides Ridge Racer's: the race's
  time on its other branch (0x801dc94c), the view's switch held off 10
  ticks (0x80195aac, two places), the ticks over a speed till a voice
  (0x801ddd28), the gauges' shake (0x801ddd94, -2 a tick), the count
  after the race in a delay slot (0x801dd398), 0x801dcaa4 from 165 to 0,
  and the countdown's sounds twice ("== 120 .. 210").
- **The board held up at the start** (0x8002fda0): it slides in 12 a
  tick, drops 10, and back: 6 and 5.

How it was checked (rrhost, the software host, stock against Real by the
race's count; the Vulkan host from boot):

- Accelerating from the start, no steering: the gears change on the
  same counts, the velocity within 1% from the first shift on, the top
  speed 1151 against 1149, the distance 0.7% ahead at the end of the
  straight. In the wheelspin the rpm settles higher and the velocity is
  up to 5% over stock's, as Ridge Racer's.
- A scripted drift (the throttle off 16 ticks, then on, steering left)
  in both parts (0x80194cf4 set for the second): the yaw within 5 units,
  the energy and the velocity within 1 to 2% but for a 2% dip in the
  velocity on the drift's first ticks; it ends on the same tick.
- RAM against stock at counts 120, 250 and 299 of the countdown: the far
  CPU cars' places, speeds and course positions, the flyers, the timers
  and the board as stock's, but for the random numbers (below).
- The CPU cars on the grid follow stock's to the unit until their
  random targets part: the race's set-up draws from the BIOS's
  generator, whose numbers depend on how often it ran while loading,
  so a stock run and a Real run start with other targets (stock runs
  with and without the dynamic recompiler differ the same way).
- A bot's whole race (three laps, Novice): Real 3'35"60 (3rd) against
  stock's 3'40"03 (5th), the bot's line, and the CPU cars' random
  targets, its own in each.
- From boot with the Patch Manager tests' options: 0 validation errors.

### Real on the European and Japanese discs

The USA disc's edits found again in each disc's RIDGE.EXE
(`real/version.py`): each address by the words around it in the USA
disc's code (their immediates and jumps' targets left out, branches
whole), the data the edits use read from the disc's own instructions
(the race's count, the engine's smoothed target, the speed routine's
jump table, the "lui at" each count's store uses, the three counts the
delay-slot helpers load). `real_slps00150.py`, `real_slps00150r1.py`
and `real_sces00242.py` run `real_slus00214.py` with that
(`C_OVERRIDE`); `gen_real.py` makes their headers given the USA disc's
RIDGE.EXE too (`RRR_USA`). Their state is in patch memory (0x808c0000),
so the phase is at 0x808c17fc.

- **The Japanese discs** (both executables): every routine and edit
  where the USA disc has it, at the same offsets within each routine,
  only the data elsewhere. Their Real drives as the USA disc's to the
  unit (accelerating, the drift).
- **The European disc** ticks 25 times a second, and some of its steps
  are the USA disc's x 6/5, worked out where they are added (x 6 x
  0x66666667 >> 33, toward 0): the speed's step, the place's step from
  the velocity, the CPU cars' move along their heading (kept at +0x68,
  +0x70 and added x 6/5). The halving goes after the x 6/5 there
  (`fix` of `real_sces00242.py`), and its gravity is 14 a tick (7).
  The rest is the USA disc's. Its Real is at 49.76 and 50 on a PAL
  console (`rr_real_fps_values_pal`, Ridge Racer's European disc's
  list), and at 59.83 and 60 on an NTSC one. Accelerating from the
  start, its velocity and place stay within 0.1% of stock's; a drift
  within 2 to 3%, ending on the same tick.

### Galaxian while it loads

Galaxian (0x8003c6c8) ticks once a field: its frame (0x8002a014) runs
the logic and then the drawing (0x800273ec) into one of two buffers
(0x801959ec + i x 0x23750), chosen by a count of frames (0x80194fd8)
that nothing else reads; its wait (0x80029f14) shows the buffer. What
moves, in quarter pixels: 128 stars of 12 bytes at 0x801dcabc, ten
enemies of 16 bytes at 0x80072394 (their turn in 4096ths), the ship and
its shots, seven of 8 bytes at 0x80072434. The drawing counts its calls
(0x801dca24) and beats the enemies' wings by that count.

Where a field is two vertical blanks, the first shows the picture half
a tick before the tick's own: everything as the tick before left it and
moved half its way. A shot the tick fired is half a step short of its
first place; an enemy the tick hit is whole until the tick's picture; a
star put back at the top stays where it was. `rrr_gal.c` is the wait's
entry (0x80029fa8) of the code in `rrr_fps.c`; it reads that code's
count of vertical blanks a tick.

### Leaving it out

The start-up load (0x8003C800..0x8003C9A0) loads its files with
0x8003C67C, which draws a frame of the game (0x8002A014) and waits for
its end (0x80029F14) at each step. With the files in it sets
0x801DC934, at which the game's "NOW LOADING" becomes "PRESS START
BUTTON", and goes on with the game's frames until START is down
(0x801DD1E6, bit 0x800) or the game's state (0x801DE314) is 4, sets the
state to 4, and goes on until the game has played its end out and the
state is 5. So with Fast I/O the game is there to be played to its end
from its first seconds, and START leaves it.

**Skip Galaga '88 Minigame at Start** (patch_slus00214_skip, off by
default) leaves the game out while Fast I/O brings the files:
`rrr_skip.S`, at 0x80870000 in patch memory, is called in place of the
load's six calls of the frame and six of the frame's end, and does
nothing while the core reads; the load's first read of the pad says
START is down, and its read of the state says 5. The frame the game's
start draws (0x8002A27C) is left to it, and the call that turns the
screen on with that frame on it (`SetDispMask(1)` at 0x8002A284) is not
made: the screen stays black until the title, which turns it on itself.
Without the frame the screen would show what the logos left in video
memory; with the screen turned on there, the game's stars were up for
seven frames. With Fast I/O off, or a real disc in a drive, every
call is the game's own.

### From the logos to the game

The boot file (SLUS_002.14, at 0x80080000) plays the logos' film and
then loads RIDGE.EXE with one routine (0x80081304): `CdSearchFile`, the
executable's first sector (`CdRead` 0x80086000 at 0x80081370,
`CdReadSync` 0x80085FE0 at 0x80081380), then the rest of it, 207
sectors, to where its header says (0x8008143C, 0x8008144C), and `Exec`.
Through the drive that is about 105 frames with the film's last picture
still up. RIDGE.EXE then starts: `CdInit`, and `InitCARD`, `StartCARD`
and `_bu_init` (0x8003D898), which is the BIOS reading the memory
cards' directories for some 75 frames with the screen black; then the
first file it looks for has libcd read the volume descriptor, the path
table and the directory (0x80062064), 15 frames.

Fast I/O is in both programs, each in memory without the other, so the
patch is two groups with no words of its own: the game's (`rrr_fio.c`
at 0x80860000) and the boot file's (the same source built with
`RRR_FIO_BOOT`, at 0x80868000, `rrr_boot_code.h`), whose `CdlFILE` is at
the same place on its routine's stack. Each group also has its libcd's
read of a directory sector (0x80062064 in the game, 0x80088908 in the
boot file: the same two calls, the position at 0x10 of the stack).

The memory cards' directories are not read as the game starts either
while the core reads the image: the start-up's `jal _bu_init`
(0x8003D8B0) is kept (`rrr_fio_card_start`), and made at the first
thing the game does with a card (`rrr_fio_card_use`), which is the
first step (0x8003FA78) of one of its two card routines: 0x8003FA24,
which asks what is in a slot, and 0x8003F9B0, which loads a card's
directory. Nothing of the game's reaches either before the records'
LOAD or SAVE screen (OTHERS, RECORDS), so the 75 frames are there, once.
The game's own routines clear and load a card they find new, and a
save made without `_bu_init` ever called was byte for byte the save
made with it; the call is kept all the same, for what else of the
BIOS's it sets up.

From a press during the film to the game played while it loads: 240
frames through the drive, 50 with Fast I/O, none of them the drive's.
Checked: SAVE and then LOAD in the records' screen from a boot with the
call kept, the card's directory the same as from a boot without, the
file's bytes the same but for the time played.

### Fast I/O on the European and Japanese discs

The same sources, built per version: `build.sh` builds the game's group,
the boot file's group and the skip for a version whose header
(`rrr_<serial>.h`) defines `RRRA_CDREAD`, `RRRA_BOOT_CDREAD` and
`RRRA_GAL_FRAME`, into `rrr_<serial>_fio_code.h`, `_boot_code.h` and
`_skip_code.h` (`gen_fio.py` and `gen_skip.py` name what they print
after `RRR_MACRO`). Patch memory is the USA disc's: 0x80860000,
0x80868000 and 0x80870000. Every routine was found by matching the
executables against the USA disc's routine by routine, each site a full
match, and every word replaced was read from that version's executable.
The options are `patch_sces00242_fastio` / `_skip` and
`patch_slps00150_fastio` / `_skip` (both Japanese executables, whose
lists stay in the same order with the same settings).

| | SCES-00242 | SLPS-00150 | SLPS-00150 Rev 1 |
|---|---|---|---|
| CdRead / CdReadSync | 0x8005fbe0 / 0x8005fbc0 | 0x8005f900 / 0x8005f8e0 | 0x8005f8c4 / 0x8005f8a4 |
| the loading game's load / draw | 0x8002dd24 / 0x8004e134 | 0x8002daf4 / 0x8004ddbc | 0x8002dab4 / 0x8004dd7c |
| its count / mode | 0x801e66a0 / 0x801dd308 | 0x801e65cc / 0x801dd234 | 0x801e63b0 / 0x801dd018 |
| Galaxian's frame / its end | 0x8002a0fc / 0x80029ffc | 0x80029fe8 / 0x80029ee8 | 0x80029fa8 / 0x80029ea8 |
| the pad | 0x801dd432 | 0x801dd35e | 0x801dd142 |
| `_bu_init` / the first card step | 0x800572c8 / 0x8003fcd4 | 0x80056fec / 0x8003fa44 | 0x80056fac / 0x8003fa04 |
| `SetDispMask` | 0x80057748 | 0x8005746c | 0x8005742c |
| boot file's CdRead / CdReadSync | 0x800862b4 / 0x80086294 | 0x80086000 / 0x80085fe0 | the same |

The two Japanese boot files are byte for byte the same, and their code
is at the USA boot file's addresses (they differ from it in the header
only); the European boot file's is not.

Checked on each of the three, from boot on the Vulkan renderer with the
user's options (and Skip BIOS on the European disc):

- Fast I/O on, skip on: the logos, then the title, the game never up.
- Fast I/O on, skip off, no press: the game comes up and plays to its
  own end, as on the USA disc; with START it leaves at once.
- Fast I/O off, skip on: the game's own loading, the game up for its
  whole length, as stock.
- Fast I/O on into a Novice race, driven for most of a minute.
- The drive: with Fast I/O on, the reads the game asks the core for
  start where the drive's reads start without it, in the same order,
  as on the USA disc; after the boot file's film no ReadN reaches the
  drive.
- OTHERS, RECORDS: SAVE, then LOAD. On SLPS-00150 the card made with
  Fast I/O on and the one made stock have the same directory; the file
  differs in the time played (two words, each in both of its copies)
  and in seven bytes at 0x478 of its data, which look like a stack
  frame left in the game's buffer (a return address beside them). A
  USA disc's card differs from stock in the same bytes, and two stock
  boots with the presses at other times make the same card.

## Code Optimizations

On by default. Lets the interpreter pass the turns of the library's
VSync() wait (the shared loop above), so a waiting CPU costs nothing:
about 9% of the emulation's work saved in a race, 12% in the loading
game, 20% on the title screen.

## Graphics Enhancements

As Ridge Racer's (`../rr/rr_gfx.c` says more). The course is a grid of
32 by 32 cells of 2048 units. The routine that draws it (0x80043230, on
a stack in the scratchpad) has the game make a list of 64 cells
(0x80042f7c) from a fan of 64 for the sixteenth of a turn the camera
faces (0x80073898). A cell is drawn when its zone is the camera's or the
next or the one before (0x8002dd6c, 0x8002de84), and it lies between two
depths before the camera, the routine's arguments. A bit for each cell
in a word for each row tells what stands by the course (0x800210e0) what
to draw. The list is drawn by 0x80052db0, the context at 0x1f800000.
Every quad is left out where its depth, shifted down by the context's
shift (+0x2c, 5), comes to 447 places of the ordering table, just short
of what the GTE's depth holds.

The game makes and draws its list as ever. Then, in a free section (none
of the console's time):

- the fan is walked again twice as deep and as wide (22 cells either
  way at most, as far as the game's fan reaches at twice its distance),
  the zones reaching further (the setting: 4 zones either way, fewer
  where rrr_gfx_less says; a cell of none, 'z' in the course's map,
  never passes, as with the game);
- the cells that pass and the game left out are drawn by the same
  routine, to twice the game's far depth, with what stands by them (bits
  of their own, the game's put back after);
- what lies past the game's depth edge (the course, what stands by it
  and the cars, 0x8001f35c) is drawn again with the view at half scale
  into an ordering table of the patch's (`rrr_gfx_cull.S` keeps only that
  part there, through 18 depth sites the writes jump from), which goes
  in the game's after the sky's place and before the course's;
- the cars' models are shown twice as far: the whole one to 0x1a00
  (0xd00 stock), the simple one to 0x4a00 (0x2500), in the race's routine
  and the replays'. A model past the game's own distance is drawn in a
  free section too: `rrr_gfx_cull.S`'s stubs take the place of the
  branch after each distance test and of the branch where the two
  models' code meets again, open the section for a model only the patch
  draws and close it there (rrr_gfx_lod_open, the last word of struct
  rrr_gfx's room, says the section is theirs).

What the patch draws more goes into a buffer of its own for each of the
game's two frames (rrr_gfx_buf, 0x10000 bytes each, at 0x80840000), not
after the game's primitives in the game's buffer: the game's buffer is
used as without the patch, and PRIM_NEXT is put back where the game left
it. The core takes none of the console's time for a GPU command the DMA
reads from patch memory, so the value asks for no GPU clock of 2x.

Checked on the USA disc in a race with the bot, with vkhost on Vulkan
and the user's options (the RAM of the player and the cars every
frame):

- FPS Unlock off, 14,000 frames: the game waits three fields for a
  picture where the stock game does, and one place less (the build
  before waited three at 20 places, and once one); the player's state
  is the stock game's but for its drawing words (+0x1c to +0x1f) until
  the stock game's extra wait.
- At 59.83, 60, 90, 119.65, 119.88 and 120, 8,000 frames each: the
  player's and the cars' state is the build before's, but for the cars'
  drawing words (+0x2c) over 400 frames at 59.83 and 60.
- The patch's buffer took at most 0x8fe8 bytes of its 0x10000 in 10,000
  frames.
- A state saved and loaded back before every frame, and Run-Ahead one
  frame ahead, with FPS Unlock off and at 120: the plain run's state,
  but for the three frames where the build before differs too, at the
  bot's presses.

The code is at 0x808A8000; 0x808A0000 joins the earlier versions'
places, for every version of the game.

What the walk finds depends only on the camera's cell, the sixteenth it
faces and its zone: it is worked out again only when one of those
changes, and each picture only the game's own cells are taken out and
the rest turned before the camera.

The game's addresses it uses: CAM_X/Y/Z 0x801de360/4/8, CAM_YAW
0x801de374, the view 0x801f9a5c, the course table 0x801dd79c, BLOCKS
0x801de23c, ROWS (pointer) 0x801de2c0, the list (pointer) 0x801dd870.

### The second course's far trackside

The fan, walked twice as deep and as wide, was cut at 14 cells either
way (a word of bits a row) where the game's own fan at twice its
distance reaches 22 (its furthest cell is 10.6 out): it reaches 22 now
(two words a row). It and the lists of what is drawn no longer fit
struct rrr_gfx: they are in struct rrr_gfx_wide at 0x80831000, after
Geometry Correction's code, and struct rrr_gfx's own are left where they
were for an earlier version's savestates (rrr_gfx.made is 2 once the fan
is made there).

For a version every zone of the course's passed. What that added on
the Intermediate course was the course further on with nothing under
it: the tops of the cliffs over the hotel, and, out of the open side of
the gallery before the tunnel (zone 'g'), the road after the tunnel and
its buildings hanging in the sky. The course has no ground but the
cells the road runs through. The setting is 4 zones either way again,
and rrr_gfx_less keeps the cells further out to the game's own zone
where the open side looks out on the course ahead: the gallery, until
the camera is in the tunnel's zone. A course is known there by its
map's count of zones (Novice 19, Intermediate 24, Expert 25).

Checked on the USA disc, a lap of the Intermediate course with the bot
(13,000 frames, a picture every 20) and the user's state 24 in the
gallery: the road over nothing is gone from the gallery, and every
other picture of the lap is the one before the fan reached 22 cells
but in three, by at most 113 pixels (cells inside the 4 zones the
wider fan finds). The Expert course's lap does not pass the gallery.

The code is at 0x808B8000; 0x808B0000 joins the earlier versions'
places, for every version of the game.

### The course's map

The cells' zones come from the course's map: the word at 0x801f9a7c
picks it (`COURSES + map x 4 + 0x30`). It is 1 from the race's start in
some modes (0x800216b0) and 0 from a few seconds in (0x80023c98) and
for the rest of the race; map 1's zones reach less far, so with the
stock game the far course (the tunnel past the start) shows only once
it changes. The walk uses map 0 throughout, setting the word for its
walk and putting the game's back after. Before that fix the walk read
the word at 0x80209a7c, so its zones' cache was never worked out again.
The zones' caches are worked out again when the map changes; the key
has its low bit set, so a key kept by an older build in a savestate is
never taken. Ridge Racer has it the other way (map 0 at the start).

## Geometry Correction

As Wipeout's and Ridge Racer's: the routines the game copies a polygon's
corners with (0x80052000 to 0x80057000, primitive kinds 6 and 7) keep
them known for the vertices they are, so the core can place them exactly
(Internal) or PGXP can (PGXP). `../wipeout/gen_geom.py` says how and
makes the code and the writes; the core's test
`tools/patch_manager/geom_writes_test.c` checks them.

## Widescreen

Ridge Racer's code, `../rr/rr_ws.c`, built for each version with its
`RRA_WS_*` (this game's race modes and its two race lists, the race's
and the mirror's); `../rr/README.md` says how it works and lists the
words it takes.

## Testing

- `tools/patch_manager/run.sh`: the Patch Manager tests, among them the
  core's own lane for SLUS-00214 (the game's words replaced within a
  frame, off and on again).
- Play: the Vulkan host's bot drives Revolution too, given the player's
  and the cars' addresses and the cars' size (0x118): in SCES-00242 the
  player at 0x8007c680, the cars at 0x801f69d4. From boot (Skip BIOS),
  START every 200 fields from field 600 to 2000 gets through the
  warning, the title and the race's menu into a Novice race.

## Still to do

- Nothing known.
