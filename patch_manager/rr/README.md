# Ridge Racer's patches, every version

This directory holds the Patch Manager's code for Ridge Racer, for every
version of the original game: FPS Unlock (with the game played while it
loads), Graphics Enhancements and Geometry Correction. Code Optimizations
needs no code of its own. What each patch does, and the rules every patch
follows, are in patch_manager.c and AGENTS.md. This file is what is known
about the versions, how their addresses were found, and what is still
open.

## The versions

| Serial     | Disc                              | Executable        | Loads at   | Status |
|------------|-----------------------------------|-------------------|------------|--------|
| SCUS-94300 | Ridge Racer (USA)                 | SCUS-943.00       | 0x80010000 | all four patches; the reference |
| SCES-00001 | Ridge Racer (Europe)              | SCES_000.01       | 0x80010000 | all four patches |
| SLPS-00001 | Ridge Racer (Japan)               | PSX.EXE           | 0x80010000 | FPS Unlock, Graphics Enhancements, Geometry Correction |
| SLUS-90049 | Ridge Racer Turbo Mode Bonus Disc | RR30/RIDGE.EXE    | 0x80018000 | FPS Unlock, Code Optimizations, Graphics Enhancements, Geometry Correction |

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

## Still to do

- **FPS Unlock Type: Interpolated / Real.** Interpolated is what FPS
  Unlock does now. Real would run the game's tick once a field, with
  every per-tick step halved. PAL does not show how, since it does not
  compensate. RR60 is the reference: Namco's own 60-tick build, compared
  with RR30 (same compiler) to find what Namco halved. Known so far:
  - RR60 ticks once a field: its race's counters move by one every
    field (RR30's every two). The game's own frame wait (RR30's
    FRAME_WAIT, 0x8006f5cc) is read by the main loop alone: nothing in
    RR30 scales by it, so every per-tick step is a constant in code.
  - RR60's player car is at 0x80088880 (RR30's 0x8006f860), the same
    layout with one word gone before +0x5c, so offsets past it are 4
    less (+0x5c to +0x58, +0x54 to +0x50, +0x48 to +0x44).
  - The car's physics: RR30's 0x80022540 (2180 bytes) is RR60's
    0x800249e8 (2640 bytes), 63% the same instruction for instruction.
    Where they differ RR60 halves: a speed halved before it is compared
    with the gear's limit (3500 less the gear times 200), and shifts
    one more (sra 17 to 18, sra 16 to 17); some constants change too
    (0x10000 to 0x30000 beside the first of those shifts), not yet
    understood. 76 places differ in that routine alone.
  - In a race, 76 of RR30's routines write the game's state (78 of
    RR60's), drawing among them: each that is logic is to be paired with
    RR60's and its differences ported, then the result carried to the
    other versions, which share RR30's source.
  - Tools: RR60's race is reached from the bonus disc's menu (Turbo
    Mode, then START): a state with the race started is the reference.
    An interpreter built with a write watch (the store macros of
    cpu_run.h calling a hook with the PC) lists which code writes a
    range, tick by tick; it stays out of the tree.
- **Turbo Mode Enhancements.** An option shown while Graphics
  Enhancements is on: On/Off, default Off. Its content is the parts of
  RR60's look that can be drawn by the original game's own renderer
  from its own data, such as smooth shading and lighting on the original
  car models, with normals worked out when a course loads. RR60's own
  models and textures are on the bonus disc only, so they could serve
  its RR30 alone.
