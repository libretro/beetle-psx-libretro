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
| SLPS-00001 | Ridge Racer (Japan)               | PSX.EXE           | 0x80010000 | in progress, not in the tree yet |
| SLUS-90049 | Ridge Racer Turbo Mode Bonus Disc | RR30/RIDGE.EXE    | 0x80018000 | not started |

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
  starts PSX.EXE, so the core has to find its serial some other way:
  from the volume's identifier ("RIDGERACER") and publisher ("NAMCO
  LIMITED"), which goes in with its patches.
- **SLUS-90049** is the bonus disc that came with Ridge Racer Type 4. Its
  boot executable is a menu (MAIN.EXE). It holds two games:
  - **RR30/RIDGE.EXE** is the original Ridge Racer, the same source
    rebuilt. Its data files are byte for byte the JP and PAL discs' except
    TEX0.TMS and TEX3.TMS, and its main loop is the same as SCUS-94300's.
    But it was built with a newer compiler that puts globals in small data
    reached through `$gp` and encodes `li` differently, and linked with a
    newer PsyQ (the later libetc's VSync()). It is linked at 0x80018000,
    so the disc's own boot loader stays resident at 0x80010000. Matching
    its routines takes the coarse (opcode-only) mode described below.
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
   similarity, keeping their order. For RR30 only the opcode classes are
   compared, because its registers and encodings differ.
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
5. **Checked in the game.** The patches go in (their first write reads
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

Not in the tree yet: this is what the work on it has found so far.


- **The first libetc's VSync() keeps no count of vertical blanks.**
  VSync(0) clears the vertical blank's bit in the interrupt status
  (0x1f801070) and polls until it is set again. Interlaced, it waits for
  GPUSTAT's field bit to change instead. VSync(1) only returns the lines
  since the last wait. VSync(n) for n ≥ 2 waits until n × 256 lines have
  gone by.
- **How the patch copes (to be `rr_oldetc.h`, under `RRA_OLD_LIBETC`).** The
  patch counts the blanks itself, in the last words of struct rr_fps's
  page. It counts one blank each time it finds the bit set (and clears
  it, as the library does) or the field changed. Every call of VSync()
  is the patch's, so the blanks the library waits for and the blanks
  counted are the same. The library's own count of lines
  (`RRA_VSYNC_H`, 0x80077438) stays the library's, so VSync(1) answers
  as before.
- **Code Optimizations does nothing on JP.** Its wait loop reads a device
  register, which the interpreter cannot foretell, so the version does
  not offer that option.
- **Open:** Graphics Enhancements' three cull sites in the library's
  model routines (SCUS-94300's 0x80046c1c, 0x80046e14 and 0x80047598)
  have no match in JP's older libgte. They have to be found by hand in
  the routines that draw the cars and the flyers.
- **Open:** Galaxian's routine differs from SCUS-94300's in branch
  offsets. Check the game played while it loads in the running game.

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

## Still to do

- **SLPS-00001:** finish (the cull sites above), its tables, and a
  driving test.
- **SLUS-90049 RR30:**
  - match it in the coarse mode;
  - read its globals through `$gp` (gp 0x8006f40c);
  - check its later libetc VSync() and its own wait loop;
  - gate every patch on RR30's words.
- **FPS Unlock Type: Interpolated / Real.** Interpolated is what FPS
  Unlock does now. Real would run the game's tick once a field, with
  every per-tick step halved. PAL does not show how, since it does not
  compensate. RR60 is the reference: Namco's own 60-tick build, to be
  compared with RR30 (same compiler) to find what Namco halved.
- **Turbo Mode Enhancements.** An option shown while Graphics
  Enhancements is on: On/Off, default Off. Its content is the parts of
  RR60's look that can be drawn by the original game's own renderer
  from its own data, such as smooth shading and lighting on the original
  car models, with normals worked out when a course loads. RR60's own
  models and textures are on the bonus disc only, so they could serve
  its RR30 alone.
