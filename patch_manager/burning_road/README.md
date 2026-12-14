# Burning Road (Patch Manager)

Patches for Burning Road (Funsoft/Toka, 1996), every released version:

| Version | Serial     | Executable   | BIOS the core accepts |
|---------|------------|--------------|-----------------------|
| USA     | SLUS-00324 | SLUS_003.24  | scph5501.bin          |
| Europe  | SLES-00345 | SLES_003.45  | scph5502.bin or scph5552.bin (SHA1 F6BC2D1F...) |
| Japan   | SLPS-00518 | SLPS_005.18  | scph5500.bin          |

All three executables load at 0x80010000. Europe and Japan are the USA
code moved about, with the same game logic and the same constants in
everything these patches touch; Japan's memory card save routine was
reworked (see below).

## Files

- `widescreen.c`, `save_overwrite.c`: the guest code, C for the R3000,
  kept in Patch Manager memory. Every game address in them is a `BR_*`
  macro that `generate.py` passes per version.
- `generate.py`: the per-version address table, and the build. It
  compiles each guest file once per version and writes `burning_road.h`.
- `burning_road.h`: generated, never edited by hand. Per version
  (`us`, `eu`, `jp`): the road writes, the widescreen code and hooks, the
  save code and hooks, and `BURNING_ROAD_<V>_READY`.
- `../patch_manager.c`: `BURNING_ROAD_PATCHES(v, V)` makes each version's
  patch list from those arrays; the serials map to them in
  `patch_manager_games`.

## Building

    python3 patch_manager/burning_road/generate.py \
        --exe us=SLUS_003.24 --exe eu=SLES_003.45 --exe jp=SLPS_005.18

Needs `mipsel-linux-gnu-gcc` and binutils (Ubuntu:
`gcc-mipsel-linux-gnu binutils-mipsel-linux-gnu`); `--cross` sets
another prefix. Each `--exe` is optional: with it, every hooked site
must hold a JAL to the original the table names, every road site must
hold the original load, and the ready word must be a JAL, or the build
stops. Without any, the build makes the same header (the CI step
"Burning Road's patch code as the tree has it" rebuilds it and fails on
any difference). The output is trimmed to the end of the last function,
so the linker's section padding, which differs between toolchains,
never reaches the header.

The executables come from the discs' ISO9660 track 1 (MODE2/2352: the
2048 data bytes of a sector start 24 bytes in); SYSTEM.CNF names them.

## How the other versions' addresses were found

Each USA address was matched into the Europe and Japan executables by a
window of 64 instructions around it, with the address-dependent fields
masked (J/JAL targets, LUI immediates, and immediates of loads, stores
and ADDIU/ORI not based on $sp/$fp). Then:

- every hook site was checked to hold a JAL to the matched original
  function, and every function itself matched 64/64;
- the draw-OT and draw-primitive callers were listed in every version:
  Europe has exactly the USA's; Japan has two more direct
  draw-primitive callers (0x80031d88, 0x80041788), its own text, which
  the patch leaves alone;
- data addresses were read back out of the matched LUI/ADDIU pairs.
  Europe's lie 0x240 below the USA's, Japan's 0x1668 above. The second
  ordering table follows the first by 0x1770 entries (0x5dc0 bytes) in
  every version, so `OT_SECOND` is derived from `OT_FIRST`;
- an unmasked diff around every hook showed only those data offsets:
  the ordering table size (0x1770), the road strips' load
  (`lw a0, 0x358(sp)`), the leader sprites (0x96, 0x97) and the rest are
  identical.

The weakest window matches (Europe's qualify/pause/submit sites, Japan's
race and pause sites) were confirmed by the JAL check and by their
spacing: every site in the race routine moves by the same amount within
a version (Europe -0x1fc/-0x1f4, Japan +0xe74).

## Road Texture Correction

The track renderer adds narrow textured quads along subdivided road
faces to cover cracks in native rasterization; the filler repeats the
edge's texture coordinates across its width, which shows as seams,
worse when upscaled. Four `lw a0, 0x358(sp)` loads of the strips' draw
bucket become `li a0, 0x166e`: bucket 0x166e of the 0x1770-entry table
is right in front of the backdrop at 0x176f, so the strips only fill
gaps behind the road.

| Version | Sites |
|---------|-------|
| USA     | 0x800221a8 0x800222b0 0x800223b8 0x800224c0 |
| Europe  | 0x800222c4 0x800223cc 0x800224d4 0x800225dc |
| Japan   | 0x8002219c 0x800222a4 0x800223ac 0x800224b4 |

## Widescreen

Values 16:10, 16:9, 21:9 and 32:9, the core's Widescreen Hack aspects
(the core's 21:9 is 64:27). Each value's `param` is the horizontal
scale, 4:3 over the aspect, in Q16: 54613 (5/6), 49152 (3/4), 36864
(9/16), 24576 (3/8). The core writes it to the patch's param word
(`0x80820010`, `WIDE_SCALE` in the guest code).

What it does:

- the frontend aspect follows the selection
  (`patch_manager_widescreen_aspect`, exact for the four values), from
  before the game is ready, so the picture does not change shape mid-boot;
- the GTE scales screen X by the selected scale only while the patch
  marks a draw as the wide scene: `DRAW_WIDE` (`0x80820000`), set from the
  start of a race to the race's submit, and around the car preview in
  the menus. The core lends the GTE that word straight out of patch
  memory (`patch_manager_widescreen_word`, NULL while the patch is not in
  and ready), one load per vertex and no call. Menus and 2D keep the
  game's projection;
- the guest code narrows the 2D the game draws at 4:3 by the same scale
  about an anchor: race HUD sprites by where they sit (left 0, centre
  160, right 320; the scrolling championship text keeps one anchor),
  the traffic markers and the tachometer needle about 320, menu sprites
  and tiles about 160, the pause panel and its text about 160. Sprites
  become textured quads so they can be narrowed (only single-page,
  unwrapped ones). The leader strip's two sprites carry lettering and
  the full strip; their outer margins are filled from the unlettered
  edge of the texture;
- `scale_x(x, a) = a + round((x - a) * scale)`, rounding shared by both
  ends of adjoining pieces. At 16:9 it is identical to the original
  `(3x + a + 2) >> 2` for every x.

Hooks (each the JAL of the original): the car preview draw (2), the
leader piece (4), race begin, qualify text, race submit, race exit,
race pause, the pause panel (2), the pause text, and the 7 menu submits.
The ready word is the game's `SetGeomOffset` call
(USA 0x80013874, Europe 0x80013948, Japan 0x800137b0, mask 0x04000000):
it is there once the executable is loaded. Europe's call passes a PAL Y
centre; the projection only changes X.

Guest memory: code at 0x80824020, state at 0x80820000
(`DRAW_WIDE` [0], `PAUSE_WIDE` [3], the scale [4], the qualify text's
first and end primitive [5], [6]). Earlier builds of the code sat at
0x80820020 + n * 0x1000 (n = 0..3); they are its old code.

## Memory Card Save Overwrite

USA and Europe: saving over an existing save fails. The save routine
opens the file to create it (mode 0x10200), closes it, opens it again
for writing (mode 2) and writes 0x2000 bytes; creating a file that
exists fails. `open_save_file` asks the game's own directory scan
(the same one the overwrite prompt uses) and opens an existing save for
writing in place. `write_save_block` closes the descriptor after a short
write, which the game leaves open before its retry opens the file again.

Japan's routine takes a flag (its caller passes 1) and skips the create
and reopen when it is set, so only the `write_save_block` hook applies
there; its patch has one write.

| Version | open hook  | write hook | open       | write      | close      | save exists |
|---------|------------|------------|------------|------------|------------|-------------|
| USA     | 0x8004419c | 0x800441d8 | 0x80045cd8 | 0x80045cf8 | 0x80045d08 | 0x8004461c  |
| Europe  | 0x80043f94 | 0x80043fd0 | 0x80045abc | 0x80045adc | 0x80045aec | 0x80044400  |
| Japan   | -          | 0x80045784 | 0x80047328 | 0x80047348 | 0x80047358 | 0x80045be0  |

Code at 0x80825020, state/param word 0x80825018.

## Code Optimizations

On by default, as the other games'. libetc's VSync() waits for its count
of vertical blanks in a 25-word loop that reads the count in RAM and
counts its turns down to a give-up (USA 0x80045064, Europe 0x80044e48,
Japan 0x800466b4; the words are in `generate.py`, checked against each
executable). It is listed as a `patch_manager_loop_t`, and the
interpreter passes its turns; nothing is written into the game.

- Where it helps: wherever the game waits in VSync(), which is the menus
  (measured on the interpreter, minimum of five runs of 600 frames from
  a state: about 20% less host time on the race selection screen).
- Where it does not: the race paces itself by polling root counter 1
  until 507 lines have passed (below), a device register the interpreter
  cannot foretell; and the race's loading screen waits on the disc.
- Exact: RAM and the picture after 600 frames from a menu state and from
  a race state are byte for byte the same with it on and off, and the
  lane's `wait` test passes for all three serials on both CPU cores.

## How the game paces itself

Every version's race loop waits after drawing until root counter 1
(horizontal lines) reads 507 (`GetRCnt(0xf2000001)` in a loop; USA at
0x80041258), then flips buffers and draws the ordering table. It never
waits for a vertical blank there. On NTSC that is about two fields, 30
ticks a second. On PAL, 507 lines is about 1.6 fields, so Europe ticks
three times in every five fields: still 30 a second, measured in the
running game. Nothing else compensates for 50 Hz: the matched routines'
constants are the same as the USA's apart from screen positions, sprite
numbers and a few timers.

## FPS Unlock: what is known (not built yet)

FPS Unlock is to work as Ridge Racer's and Final Fantasy VII's minigames
do: the game keeps the console's own time (`PATCH_MANAGER_STOCK_TIME`),
so its 507-line tick, its pad reads and everything it counts stay as
they are, and the patch draws pictures between two ticks in free
sections with the game's own routines, the view and the cars
interpolated, which the core presents (`PATCH_MANAGER_PICTURE_PORT`).
An option FPS Unlock Type, Interpolated (the default) or Real, is to
choose this or a real 60-tick game. USA addresses below; `$gp` is
0x8005a5a0 (Europe 0x8005a368, Japan 0x8005bbb4), and the game reads
many globals through it.

### The race's loop (0x80040f90 .. 0x80041450)

Each pass is one tick:

1. `SetSp(0x1f8003fc)`: the tick runs on a stack in the scratchpad.
2. The pad (0x80011a20), then 0x800135d8, the tick's buffers (the one
   at `$gp+572`, 0x8005a7dc, flipped at the pass's end): the draw
   environment (`$gp+1324`), the display environment (`$gp+1332`), the
   ordering table (`$gp+972`, 0x800b9948 + buffer x 0x5dc0, 0x1770
   entries) and the primitive cursor (`$gp+680`, 0x8005a848). Buffer 0
   draws at y 240 and shows y 0; buffer 1 the other way round (draw
   environments 0x800cd72c and 0x800cd788, display environments
   0x800cd7e4 and 0x800cd7f8, 320 x 240 each).
3. `ClearOTagR(ot, 0x1770)`, then the tick: logic and drawing mixed.
   Calls that only reach logic (no primitive, no projection):
   0x80026af0, 0x8002ea64, 0x8002ecec, 0x8003068c, 0x800289f0 (some
   modes), 0x80030d9c, 0x8003f1bc, 0x800404d4, 0x8003da70. Calls that
   draw: 0x8002ccac (calls the car model drawing 0x8001a454), 0x80026758,
   0x800202d8 (the track, 0x80020464), 0x8003d2f4, the view mode's
   (0x8003f2d8; 0x8003efb4 and 0x8003f6fc; 0x8003f068 and 0x8003fe34),
   0x8003dcb0 (the HUD), 0x8002401c, 0x800285e4, 0x80023284, 0x80031238
   and 0x8003db14. Whether each drawing routine also moves anything is
   still to be checked, by redrawing a tick and comparing.
4. The sound tick (0x8002e3e0) and 0x8002f0bc. Sounds the tick asks for
   (0x8002e284, 0x8002e300) only go into a queue in RAM (0x800b57d0, 24
   entries) that the sound tick plays, so a redraw in a free section
   that puts RAM back plays nothing.
5. `DrawSync(0)` (jal at 0x8004121c), then the wait: `GetRCnt(1)` until
   it reads 507 lines (0x80041258).
6. `PutDispEnv` of the display environment the tick before drew into
   (0x800492ec; the flip), the qualifying text, the pause, `PutDrawEnv`
   (0x800491f0) and `DrawOTag` of this tick's table (0x8004917c), then
   0x80030f38, which resets root counter 1.

So a tick's picture is drawn after its wait and shown from the next
tick's flip, about 507 lines later; the tick period is the 507 lines
plus the few after the wait. At tick t's `DrawSync` the states of ticks
t-1 and t are both known, and the presents between flip t and flip t+1
are the ones between them, as with the snowboard.

### First redraws (local build, not in the tree)

A first build of the hook and builder (the jal at 0x8004121c pointed at
code in patch memory that runs the game's `DrawSync` as called, then a
free section) redraws a tick into picture slots at 60 fps. What it
showed:

- **The game tears.** With FPS Unlock off, every field the core shows
  differs from the one before, by a band of rows that drifts by about 16
  rows a field (0..134, 119..239, 0..118, 103..239, ...): the flip
  (`PutDispEnv` after the 507-line wait) lands in the middle of a scan,
  and a tick (the wait and the lines after it) is not a whole number of
  fields. Pictures in slots cover whole presents, so with FPS Unlock on
  the tear is gone: at 60 the two presents of a tick were both slots.
- **The slots work.** The hook, the game's `DrawSync` run as at the site,
  the free section, `SAVE`/`SHOW` over the display area the coming flip
  shows (drawn with the other buffer's draw environment), and the
  presents worked out from root counter 1 (507 less its count, at the
  console's lines a field) all held: every present had a picture.
- **0x8002ccac is not drawing alone.** For each car (the count at
  0x8005a964; records of 0x114 bytes from 0x800cdcac, each with four
  points at +0x58 that move with the car) it copies the record to the
  scratchpad, runs 0x8002ce70 on it (the car's step: one of the routines
  whose constants PAL changes) and copies it back, then 0x80028840; only
  after the loop does it draw the player's car (0x8001a454 with the car
  at 0x800cdcd0, 0x800297f4 for its extra part). A redraw that calls it
  runs a car step again, so its pictures show the tick after: the first
  redraw matched the game's own pictures of a later tick, row for row,
  apart from the lap time (rows 68 to 76).
- The CD calls 0x80013b3c makes (CdControl: the music) are left out of
  any redraw.

So the redraw has to call the cars' drawing without their step: the
player's car through 0x8001a454 as 0x8002ccac calls it, and the other
cars wherever the tick draws them (one of 0x80026758, 0x8002401c or
0x800285e4, all of which reach the model renderers). Each of the other
"drawing" routines is to be checked the same way, by its writes to the
records.

### The plan

- A hook on the `jal DrawSync` at 0x8004121c: the game's `DrawSync(0)`
  as called, then, in a free section that puts RAM, scratchpad and GTE
  back, for each present k between the coming flip and the next: the
  view and the cars set k/P of the way from tick t-1 to tick t, the
  tick's table cleared, the tick's drawing routines run again into it,
  and the table drawn into a picture slot over the area the coming flip
  shows, scheduled k presents after the flip.
- The flip's present from the counter: the presents now (the picture
  port's read) plus the lines still to wait (507 less root counter 1)
  at the console's lines a field (263 NTSC, 313 PAL) and the setting's
  presents a field.
- First step: redraw tick t unchanged and compare it with the game's own
  picture of tick t. That shows the drawing routines are all there and
  move nothing. Then the view, then the cars, from RAM diffs between
  ticks.
- Real (FPS Unlock Type): the tick every half period, every per-tick
  step halved. PAL does not show how (see above); the per-tick
  quantities have to be found.

## Testing

Unit lane (all three serials, C89, ASan/UBSan):

    sh tools/patch_manager/run.sh

The patch memory test (losing and regaining the mapping keeps the
settings and takes the hooks out and back) and the widescreen checks
(every aspect sets its scale, the param word and the frontend aspect)
run for every version.

Play test with the headless GL host (`tools/glhost`, llvmpipe), a real
disc and the BIOS above in `GLHOST_SYSTEM_DIR`:

    GLHOST_SYSTEM_DIR=sys \
    GLHOST_VARS="beetle_psx_hw_renderer=hardware;beetle_psx_hw_patch_burning_road_widescreen=16:9;beetle_psx_hw_patch_burning_road_road=enabled" \
    GLHOST_INPUT="<frames>:<button>,..." \
    tools/glhost/glhost mednafen_psx_hw_libretro.so "Burning Road (USA).cue" - 8400 out

Frames are dumped every 30; scale them to the selected aspect to judge.
Buttons (RETRO_DEVICE_ID_JOYPAD): Start (3) and Cross (0) go through the
menus; Square (1) accelerates; Left/Right (6/7) steer. Pressing Start in
a race pauses it. Pressing Start/Cross every 90 frames from frame 200 to
2800, then holding Square, reaches the race (GO at about frame 3960 on
the USA disc) and drives into lap 2 by frame 8400 on every version.

## Geometry Correction

Values ON (Internal) and ON (PGXP), as Ridge Racer's. Internal sets
PGXP's own options aside and turns on the core's per-game correction
(`PATCH_MANAGER_GEOMETRY_INTERNAL`: `PGXP_MODE_PATCH`, texture
correction, NCLIP); PGXP leaves it to PGXP's options. The patch writes
nothing into the game yet.

What the core follows: a screen position stored from the GTE (SWC2 of
SXY0..2) carries its precise vertex to memory, and the GPU finds it
there when that word is sent as a corner. A word that reaches its
polygon another way is looked up by its value in the picture's table,
which is exact unless two vertices land on the same pixel.

How Burning Road draws its track (USA addresses):

- `0x80020464` draws the track (a 904-byte frame), `0x80022568` a second
  pass. Faces come in runs by type (the halfword at a group's start):
  type 0 flat triangles, 1 flat quads (POLY_F4, 24 bytes), 2 and 3
  skipped here, 4 textured triangles (POLY_FT3), and more after.
- A face is projected with RTPT (and RTPS for a quad's fourth corner),
  culled with NCLIP, and its corners stored into the primitive with SWC2,
  so a whole face is followed exactly.
- A face nearer than depth 512 (the average of its corners' SZ over 8)
  whose screen box is 48 pixels or more wide or high is split instead,
  2 levels deep, 3 nearer than 200, by the library's recursive dividers
  `0x80047ad8`, `0x800476d8` and `0x80047f58`. Those project every
  midpoint with RTPT and store it with SWC2.
- The split's outer corners reach the divider's work area through CPU
  halfword copies (`lhu`/`sh` from the primitive into `0x8005ab5c`), and
  the leaves copy every corner into their primitive with `lw`/`sw`
  (`0x80047a54` and the other leaf routines). Those corners are found by
  their value.

Driven on all three versions with Internal (USA and Europe at 4:3,
Japan at 16:9): the track's and the cliffs' textures are in
perspective, and nothing tears or spikes over two laps.

Still to do, as Ridge Racer's has them:

- the leaves' and the split's corner copies through the GTE
  (`lwc2`/`swc2` through SXY0), so that every corner is followed and none
  is matched by its pixel;
- fewer polygons: a face the game splits only to hide the texture warp
  drawn whole, keeping the split where a face reaches behind the camera
  or past the GPU's size limit;
- the picture-begins port (`PATCH_MANAGER_GEOMETRY_PORT`), once FPS
  Unlock draws pictures between ticks.
