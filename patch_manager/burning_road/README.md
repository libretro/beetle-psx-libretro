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

- `save_overwrite.c`: the guest code, C for the R3000, kept in Patch
  Manager memory. Every game address in it is a `BR_*` macro that
  `generate.py` passes per version.
- `../rr/rr_ws.c`, `../rr/rr_ws_stubs.S`: Widescreen's guest code, Ridge
  Racer's, Ridge Racer Revolution's and Wipeout's, built per version with
  the addresses `generate.py` writes into a header for it (see
  Widescreen).
- `fastio.S`: Fast I/O's guest code, built per version (see Fast I/O).
- `wait.S`: the race's scanline wait (see Code Optimizations).
- `geometry.S`: Geometry Correction's guest code, the same for every
  version (see Geometry Correction).
- `gfx.S`, `gfx.c`: Graphics Enhancements' guest code, built per version
  (see Graphics Enhancements).
- `camera.h`: FPS Unlock's view between ticks, plain C that `fps.c`
  includes and `tools/patch_manager/br_camera_test.c` checks on the
  host (see "The view without its steps").
- `generate.py`: the per-version address table, and the build. It
  compiles each guest file once per version and writes `burning_road.h`.
- `burning_road.h`: generated, never edited by hand. Per version
  (`us`, `eu`, `jp`): the road writes, the widescreen code, hooks and
  gone sites, the save code and hooks, and `BURNING_ROAD_<V>_READY`.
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
  draw-primitive callers (0x80031d88, 0x80041788), which the patch
  leaves alone. Each draws one black quad over the whole screen (0,0 to
  321,257) and then a link cable message with the game's text routine:
  "LINK CABLE IS / DISCONNECTED / RECONNECT IT" from the menus (routine
  0x80031cec, seven callers) and "CONNECTION LOST / PLEASE CHECK YOUR
  LINK CABLE / ..." from a race (routine 0x800416ec). Both need a link
  session that has dropped; with no second console Link Mode returns to
  the main menu without showing either, so Widescreen has nothing to
  narrow there;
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

Patch Manager -> Widescreen (Restart): OFF, Auto, 16:9, 16:10, 32:9,
21:9, Auto by default, which takes the aspect of Widescreen (Hint). Each
value's `param` is the horizontal scale, 4:3 over the aspect, in Q16:
49152 (3/4), 54613 (5/6), 24576 (3/8), 36864 (9/16); the core writes it
to the code's setting word (`rr_ws.scale`) and shows the picture at the
aspect.

It is Ridge Racer's code (`../rr/rr_ws.c`, as Ridge Racer Revolution's and
Wipeout's), built for each version with the addresses `generate.py`
writes for it (`build_ws`):

- The race loop's `ClearOTagR` (the call after `race_begin`'s) sets the
  word the GTE reads first (`rr_ws.wide`, `patch_manager_widescreen_word`):
  the race's 3D is the wider view while it is set: the race, the
  qualifying lap's start, the race's end and its replay. The game's
  other fifteen calls of it (menus, the results, the screens between)
  clear it. FPS Unlock's pictures between ticks clear their tables
  themselves and keep the race's word.
- `DrawOTag`'s call of the GPU's driver (`jalr v0`, 0x58 into it) hands
  the list to the code. In a race picture the HUD is the table's first
  place (the front, drawn last): its nodes are copied into patch memory,
  narrowed about an anchor by where each sits, and the place is linked to
  the copy; the game's nodes are never written. The anchors: a piece as
  wide as half the screen or more about the middle, else left of x 96 the
  left (the lap, the times), from x 200 the right (the place, the
  traffic's panel and its markers, the tachometer and its needle), the
  rest (the count) about the middle; the scrolling championship message
  and the time to qualify (9 by 17 letters along the bottom) about the
  left, so its letters keep together as they cross the anchors. The
  strip across the top while the car leads ("RACE LEADER", two pieces of
  161 by 39) keeps the screen's width. Narrow the middle 318 columns
  about the centre, leaving out the overlap and the outermost checks.
  Each half spans three repeats of 53 columns. The odd count keeps
  pixel centres off the boundaries between checks. Continue the pattern
  out to either side with 53 columns from the unlettered right margin,
  alternating the first check of each repeat. Add one 2048-pixel
  period to the Y coordinates so the GPU draws at the same position
  but Geometry Correction cannot take a projected vertex for a corner
  of the strip. A whole screen's width (a fade) is left as it is.
- Every other picture (the title, the menus and the car you choose, the
  results, the screens between) is copied whole, narrowed about the
  middle, and sent with two black tiles over the sides: 4:3 in the
  middle of the wider screen.
- The pause draws over the race's picture with `DrawPrim` (its panel and
  its text, and the game's other calls of it): each primitive is copied
  narrowed about the middle and drawn from there.
- Sprites cannot be narrowed: each becomes a textured quad, of the page
  the last draw mode before it set.

Driven at 32:9 and 21:9 from the menu into a race: the track, the walls
and the scenery reach the screen's sides with nothing missing (the
game's tests against the screen are of what the GTE has projected, which
it narrows), so its culling is left as it is.

Guest memory (patch memory): what the code keeps at 0x80800000 (its
first word the GTE's, the setting at +16), the buffer DrawPrim's copies
go in, the HUD's buffer for each of the two tables (0x2000 bytes each)
and the whole lists' two (0xC800 bytes each: the race's end, a whole
list, is about 45 KB), to 0x8081D180; the code at 0x8082A000.
A state using the previous code at 0x8081D200 keeps that code intact
while the game's calls are redirected to the new entries.

The Widescreen of before was code of its own (`widescreen.c`, at
0x80824020, and earlier at 0x80820020 + n * 0x1000, n = 0..3), which
narrowed the game's own primitives in place from hooks on the race's
begin, submit, exit and pause, the leader strip, the car preview and the
seven menus' submits, and widened the menus. A state from an earlier
core has the game's words lead into it: the sites this version writes
lead into its code instead, the others go back to the game's own (its
gone writes, `burning_road_<v>_widescreen_gone`).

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
interpreter passes its turns in the menus.

The race has its own wait. The branch back to GetRCnt(1) (USA
`0x80041264`) jumps to `wait.S` at 0x80829010. If the game's test has
already passed, the code continues after the branch. Otherwise it yields
to the next device event through `PATCH_MANAGER_IDLE_PORT` between
reads of the line count. At line 506 it returns to the original call so
the game makes the final test against 507. The game still chooses
whether to wait. The loading screen's wait on the disc is unchanged.

The race wait preserves the game's line target. An interrupt can now
save a return address in the wait code and different temporary registers
than it would in the library loop. States from a test build can have
the race branch pointing to 0x80827010. Redirect that branch while
leaving the old code available to finish. Earlier Fast I/O versions
also used this address.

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

### No frame skipping

A pass of the race loop is one step of the game and one picture,
whatever time it took. Looked for, for FPS Unlock to take out, and not
there:

- nothing reads how long a pass took. Root counter 1 is set back to 0
  after the flip (`0x80030f38`, ResetRCnt and StartRCnt, from USA
  `0x800413d8`) and read only by the wait for 507. The other routines
  that read it (`0x80030ee0`, `0x80030f68`, and `0x80030f98`, which
  draws a bar of the time used) are a developer's meter nothing calls.
  The game asks for the vertical blank count twice, never to pace
  itself: as it starts, keeping the low byte (`0x800140b8`), and to
  seed its random numbers (`0x80042878`);
- every routine the loop calls to move or to draw is called on every
  pass: none is behind a test of time or of a counter's parity;
- a late pass is not made up for. With the CPU at 50% the game makes
  about 22 passes a second in place of 31, and its race time (30 counts
  to its second) goes up one a pass all the same: the game runs slow,
  it does not skip. At 100% with the dynarec it holds 31;
- every car moves on every pass (the eight cars' positions over 50
  passes, taken from the last frame before each pass's count).

The pass counter (USA `0x8005aad0`, up one a pass at `0x800413f8`) does
time things that are meant to come every few passes: text that blinks
on its parity or its low two bits (`0x8003e158`, `0x8003e330`), and
smoke, sparks and sounds started when its low two bits are 0, or equal
a car's turn (`0x8002cacc`, `0x8002d8c4` and the like). Those are the
game's own rhythm, not pictures left out.

The loop leaves out its wait while the word at USA `0x8005aa50` is 0,
which only a linked second console's side of a link race sets: it is
paced by the first console's data.

## FPS Unlock

Interpolated, for all three versions: NTSC 59.83, 60, 119.65, 119.88 and
120; PAL 49.76, 50, 75, 99.52 and 100 (the stock-time list the lane
tests). A PAL list's values are the NTSC list's strings, its rates the
labels ("59.83" is 49.76fps, "60" 50fps, "90" 75fps, "119.65" 99.52fps,
"119.88" and "120" 100fps), as with every game's PAL list: one options
file means the same on every disc (a frontend shows a value that is not
in the list as the option's default and saves that back, so before
this a "120" was OFF on the PAL disc and a "100" chosen there OFF on
the NTSC ones). The PAL strings of before are taken as their
counterparts. The patch has `PATCH_MANAGER_STOCK_TIME`: the game keeps the
console's own time. It has no `PATCH_MANAGER_FPS_TYPE`, so the core
shows no FPS Unlock Type option for this game: there is only
Interpolated (see "Why no Real" below). Code in patch memory: `fps.S` (the
entry) and `fps.c` (the builder), built per version by `generate.py`
(code at 0x80844000, the kept registers at 0x80848000, the state at
0x80830000 with the two ticks' sets 0x1000 after it, the stack below
0x80860000).

### The race's loop (USA addresses; `generate.py` has every version's)

Each pass is one tick:

1. `SetSp(0x1f8003fc)` (the tick runs on a scratchpad stack), the pad,
   and 0x800135d8, the tick's buffers: the buffer index, the draw and
   display environments, the ordering table (0x1770 entries) and the
   primitive cursor 0x8005a848. The game reaches them through `$gp`
   (USA 0x8005a5a0 + 572, 1324, 1332, 972; Europe 0x8005a368 + 564, 1316,
   1324, 964; Japan 0x8005bbb4 + 656, 1416, 1424, 1056: the offsets
   differ between versions). Buffer 0 draws at y 240 and shows y 0, and
   the other way round.
2. `ClearOTagR`, then the tick: logic and drawing mixed (below).
3. The sound tick. Sounds the tick asks for (0x8002e284, 0x8002e300)
   only go into a queue in RAM (0x800b57d0) that the sound tick plays, so
   a redraw in a free section that puts RAM back plays nothing.
   0x80013b3c drives the CD (the music) and is never run again.
4. `DrawSync(0)` (jal at 0x8004121c), then the wait: `GetRCnt(1)` until
   507 lines (0x80041258).
5. `PutDispEnv` (the flip), the qualifying text, the pause,
   `PutDrawEnv`, `DrawOTag` (whose list Widescreen's code looks at when it
   is in),
   and 0x80030f38, which resets root counter 1.

A tick's picture is drawn after its wait and shown from the next tick's
flip. **The game tears**: the flip lands in the middle of a scan, at a
row that drifts by about 16 a field, because a tick is not a whole
number of fields. With FPS Unlock every present is a whole picture, so
the tear is gone.

### What the redraw draws

Each drawing routine was run alone from a tick's own state (in a free
section, RAM put back between them), and the words it changed were
listed. What the redraw calls, in the tick's order:

- **The cars**, without their step. 0x8002ccac runs each car's step
  (0x8002ce70, on a copy of the 0x114-byte record from 0x800cdcac) and
  the step draws the car at its end; the player's car is drawn after
  the loop. The redraw does what those ends do, per car: 0x80030210
  with the record's halfword at +154, the model at +36 through 0x8001a454,
  and 0x800297f4 (model, record + 68, record + 164) when the flag at +88
  of the object at +40 has bit 2. The player's car (the first record,
  while 0x8005a8ec says there is one) comes last.
- **The race's object list** (first node at 0x8005a988; a node's next
  at +4, type at +8, model at +12), without what the handlers move:
  types 1, 4 and 6 (traffic and cars) drawn when 0x80017fec says the
  model is in view, with 0x80030210 of the halfword at +30; type 2 (the
  helicopter) with the one at +34, its two rotors the models at +16 and
  +20, which its handler (0x80024da4) turns 246 a tick and the
  helicopter's drawing draws with it; type 5 (models that turn, such as the windmills)
  through 0x80022560 with the one at +16.
- The routines that only draw: the track (0x800202d8), 0x8003d2f4, the
  view mode's routines, the HUD (0x8003dcb0), 0x800285e4, 0x80023284,
  0x80031238, 0x8003db14 (when the game calls it) and the qualifying
  text.
- The view car's model, as 0x8002401c draws it (without its counters).

A redraw of a tick with nothing interpolated matched the game's own
pictures, row for row, over a hundred fields with traffic about.

### Between two ticks

At each tick's `DrawSync` the builder keeps the tick's state: the view
(a model at 0x800c54c0: place at +8, angles at +24, matrix at +32) and
every model the redraw draws, by address (place and angles; the model
drawing makes the matrix from the angles). For each present between
the coming flip and the next it sets every model k of the way from the
tick before to this tick (angles the short way round; nothing that
moved further than 0x2000 or turned more than 0x200 in a tick, which is
a reset), and the view's place and matrix the same way (not its
angles: the cameras as the race begins make the matrix another way than
0x800180fc does from them; a matrix entry that moved 0x800 or more in a
tick is a cut to another view), and redraws. Each car's shadow
(0x800297f4, drawn from the model's place and the heights of the car's
four points at record +92, +108, +124 and +140) has those heights set
the same way.

Which tick is "the tick before": the one whose flip was fewer than two
ticks ago, by the presents. Not by a count of the game's. The count
that looks like one (USA `0x8005a7cc`) is the replay's place in its
record: while a race is recorded it goes up once a tick and once more
for every button that changed in that tick (USA `0x80042c5c`), and
while a replay plays it does not go up. Taken for a tick count, every
press and every release of a button made a tick that did not follow
the one before (its pictures between left out, the view's following
begun again), and a replay had no pictures between at all.

The weather's flakes (snow, drawn by USA `0x800235ec` over a stretch of
a course) are 130 records of 40 bytes (USA `0x800b5d6c`, Europe
`0x800b5b2c`, Japan `0x800b73dc`): a place in a box 512 a side that goes
round at its sides and is drawn about the view. The routine that draws
a flake moves it on: down 8, and back by the way the view went (about
50 a tick at speed). The builder keeps each tick's places and sets
them k of the way too, the short way round the box.

The HUD's needle is turned by the view's car's engine speed (the word
at its record +204, read at USA `0x8003e9d4`: 0x5dc less half of it is
the needle's angle), which the tick sets: kept each tick and set k of
the way like the rest.

What else the redraw's routines were searched for (every routine the
redraw calls and what they call, for stores to the game's own memory,
and every 8 by 8 block of the picture for one that changes once in four
presents where the rest change in each):

- Counts that a routine adds one to as it draws (USA `0x8005a808`,
  `0x8005aa98`, `0x8005a8f8`, `0x8005a79c`, `0x8005a7e0`, `0x8005ab34`,
  `0x8005a78c`, `0x8005ab24`): which frame of a blinking text or a
  sign's animation is shown. Whole steps with nothing between them.
- Light that comes up or goes down 8 or 16 a tick (the weather's
  stretch, the red of a crash, USA `0x8005a798`, `0x8005a7a4`,
  `0x8005aa60`): left at the tick's.
- The five models whose angles the race sets each tick from three
  springs (USA `0x8002401c`, the table at `BR_VIEW_MODEL_ARG`) are
  drawn only where the word at USA `0x8005a8a4` is set, and nothing in
  the game sets it: not in any of the three views, nor in a replay.
- A cone that is hit goes up about 6800 (USA, the second course: from
  1403 to -5382 in 28 ticks, back down in as many). That is the game's:
  the same with every patch here off, and with FPS Unlock on or off the
  race's memory is the same word for word at every tick compared (11
  over 36 seconds), the cars, the objects and the view.

When the presents are:

- the coming flip is 507 less root counter 1's count, in the console's
  lines (263 a field, PAL 313), on from where the present shown now is:
  the core says how far its scan is (`PATCH_MANAGER_PICTURE_PHASE_PORT`,
  to the line), as the present's number alone is only to the present;
- the next flip is a tick on, and a tick is the wait and what the race
  does after it before it resets the counter: fewer lines the faster the
  processor runs (the dynarec), so it is measured from one coming flip
  to the next and averaged (525 lines at first);
- a tick's pictures start at the present after the last one the tick
  before drew, so where a flip is reckoned a little off no present is
  drawn twice or left out (one left out shows the console's own picture,
  a jump back);
- the pictures take the 16 slots in turn, so a slot is drawn again 16
  presents on at the soonest (with a tick that gets one present, two
  ticks a slot bank apart would draw over the one being shown).

Geometry Correction (Internal): each picture between ticks starts a
picture for the core (`PATCH_MANAGER_GEOMETRY_PORT`), and after them the
tick is projected once more as it is, the last thing before the race
sends its own picture, so the game's picture is drawn with its own
vertices and not with the last picture's between.

### The view without its steps

What was left uneven at 120 was the game's own view. Measured on the
pictures between ticks (USA, a race from the menu): the game's time
goes on 0.2586 of a tick a present to within 1%, every car moves every
tick and the view's place keeps to its car. Its angles do not move
evenly:

- the view (routines at USA `0x8001d388` to `0x8001d994`, from
  `0x8001e298`) is aimed from a place behind its car (the model at the
  view's +80) at a point ahead of it, both turned with the car's own
  angles, and its angles are taken from that line with a table of 1024
  (`0x8001cd70`), its roll from the car's;
- the car's pitch and roll come from the whole heights under its four
  wheels over a short wheelbase. On a slope the pitch holds for three
  or four ticks and then moves 3 to 5 of 4096 in one, and the view's
  pitch, its place behind the car (its height by 4 to 6) and, in a
  turn, its yaw move with it: 0, 12, 6, 11, 6, 16 of 4096 in six ticks
  of one turn. One of 4096 is 0.26 of a pixel at the game's own size
  (its screen is 170 away, `SetGeomScreen`).

`camera.h` takes the steps out of the pictures between ticks. At each
tick it follows the view's three angles and its place from its car at
the speed each has had over the last four ticks, an eighth of the way
back to the game's own number each tick, and never further from the
game's than 4 of 4096 for an angle or 8 for the place: what holds
still stays still, what moves in steps moves evenly, and what truly
turns is followed no later than that band is wide. Nothing is shown
later for it. The pictures take what follows k of the way from the
tick before to this one, the place about the car's own place between
the ticks, and the matrix is made from those angles in 256ths
(`br_camera_matrix`: about Z by the roll, times about X by the pitch,
times about Y by the yaw, as `0x8001d590` makes it from whole ones).

The band narrows as a number moves faster, to nothing at 16 a tick
(the speed over the same four ticks): there a tick moves it by many
whole numbers, there is no step to take out, and the pictures show the
game's own. With the band as wide in a turn, the yaw ran 4 of 4096
behind the game's while the car turned (about 25 a tick) and 4 past it
when the turn ended. Steering for ten seconds, the ticks where the
yaw moved 8 or more: on average 3.6 from the game's before, 0.4 now;
the place 5 and 6 before, 1.3 and 0.6 now. Driving straight it is as
before (the pitch's jerk from 2.39 to 0.68).

It is used where the view is made that way: the model at +80 is one,
and the game's matrix is `br_camera_matrix`'s for the game's angles to
16 of 4096 (it is within 9 in a race; the game's sines differ a
little). Elsewhere, and across a tick where an angle moved more than
0x100 or the place more than 0x200, the view goes as before, place and
matrix k of the way.

All three tracks scroll their backdrops by a whole pixel for every
four units of pitch or yaw. At higher resolutions those steps stand
out against the smoother view. FPS Unlock uses the same fractional
angles as the camera to position the backdrop between steps. A pair
of drawing offsets selects a picture layer for the backdrop alone,
including both strips on Advanced and Expert. At native resolution
the layer keeps the game's whole pixels.

Each car's own pitch and roll (its model's angles 0 and 2), where the
steps come from, are followed the same way (`br_camera_tilt_step`) and
set to the nearest whole angle, which is what a model is drawn from:
a car tilts one of 4096 at a time between ticks, not 3 to 5 at once.

Europe's and Japan's views are made the same way: in a race of each
from the menu every tick was taken this way (1356 and 1073 ticks,
with 5 and 4 beginnings). The view from further back that the pad
chooses was driven too (USA) and draws as it should; whether it is
taken this way or as before was not read out.

Measured the same way with and without it (4000 pictures of the same
race at 120): how much the view's turning changes from one picture to
the next, as a root mean square in thousandths of a radian, went from
0.34 to 0.16 for the pitch, 0.31 to 0.25 for the yaw and 0.28 to 0.17
for the roll. On the slope above the pitch went from four pictures at
-2.0 and four at +0.2 to every picture near -0.6. Main RAM is the same
with and without it.

### Checked

- The game is the same: RAM after the same number of fields from a race
  state is byte for byte the RAM without the patch, the hook's word
  apart (USA at 60 and 119.65, Europe at 99.52).
- Driven with the GL renderer, two laps to the results, the replay and
  the next race: USA at 60 with Widescreen 16:9, Japan at 120 with 21:9,
  Europe at 100. At 120 every present is a new picture.
- With the dynarec, 8 MiB, Geometry Correction (Internal), Code
  Optimizations and Widescreen 16:9 (USA, a race state from a player's
  options, GL): a lap and a half at 120, and stretches at 60 and 119.65
  (software renderer, with and without the dynarec); Europe at 50, 75
  and 100 with the dynarec. Checked frame by frame: no present out of
  its place (one that differs from both its neighbours more than they
  differ from each other), none twice; RAM as without the patch. The
  race's opening cameras between ticks match the game's own pictures.
- The helicopter's rotors turn in the pictures between ticks too (their
  models are kept and set k of the way like the others).
- The countdown (3, 2, 1, GO): the race's call of the digit's routine
  (USA 0x8003d43c, calling 0x8003d1d4 with the stage and its count; Europe
  0x8003d25c, Japan 0x8003de88) is pointed at FPS Unlock's code, which
  runs the routine as the call would and keeps the stage and count. A
  picture between ticks draws the digit itself, with the routines the
  routine draws it with, at a count part of the way from the tick
  before's: from 12 the digit comes in from 25 * (25 - count) + 300 away
  to 300, turning (24 - count) * 256, so it now comes in smoothly.
- RAM with the countdown's call through the patch: as without the patch
  but for the two hooked words and the registers the kernel keeps for an
  interrupt that came in the race's wait a few cycles apart (the call
  costs a few cycles a tick, which the wait takes back).
- The race time's hundredths: the HUD shows the tick count (USA
  0x8005ab20, Europe 0x8005a8e0, Japan 0x8005c190) as minutes, seconds
  and three hundredths for each of a second's thirty ticks, so they went
  up three at a time. Its two calls of the digit sprite's routine for
  them (USA 0x8003e74c and 0x8003e764, calling 0x80015b48) go through FPS
  Unlock's code: a tick draws what the game does, and a picture between
  two ticks the count went up one in draws the tick before's hundredths
  and what part of the three has gone by. A second's first tick is left
  as the game shows it (its hundredths before are the second before's).

### Why no Real

Real would run the race's logic at the presented rate. The game has no
timestep to change: the European version ticks the same 30 times a
second with the same constants (a few timers apart), so there is
nothing in it to copy. Every per-tick step would have to be halved by
hand, and that cannot keep the game the same:

- A car moves as one body: one speed (record +232), a heading (+238,
  with +236 and the yaw rate at +234), and a step of half the speed
  turned by the heading (0x80029760) added to the model's place
  (0x800297b4). The four points are made from the place afterwards
  (0x8002a014, 0x80029f6c), the heights from the ground (0x8003056c).
- About twenty-five places step that state once a tick, most of them
  integer decays by shifts (`x -= x >> 4`, `>> 19`) and steps of a
  shifted speed. Two half steps in integers are not one full step, and
  a decay has no exact half.
- The car step draws from a table of 256 random numbers (0x800119c8,
  0x800119f4) several times a tick, so twice the ticks would change
  every opponent's and every car of the traffic's driving.

So the race would not finish as the game's does. The stock game reads
the pad just before its step, so a step on every other field (as Final
Fantasy VII's Real does) would answer no sooner either. Interpolated
shows nothing later than the game: a present between two flips shows
the picture the game shows there or one part of the way to the next.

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

## Fast I/O

The disc has two files beside the executable: `ENTRY.DAT` (4096 bytes,
a table of sizes, read once at the start into `0x800cf734`) and
`FILE.DAT` (8.8 MB, everything else). The game reads `FILE.DAT` as one
stream, 64 KiB (32 sectors) at a time into a buffer of its own, and
copies out of the buffer what each loader asks for (USA `0x800417e0`,
the copy a byte at a time at `0x80041500`).

Every one of those reads, and the two of `ENTRY.DAT`, goes through one
routine, `read_sectors(place, to, sectors)` (USA `0x8004154c`, Europe
`0x80041358`, Japan `0x800423c4`): it sets the drive's mode to double
speed, starts a read at the place (minute, second and sector in BCD),
takes each sector as the drive has it ready, pauses the drive, and
answers 1, or 0 where a sector did not come and its caller asks again.
Nothing is called back and nothing else runs meanwhile: the game waits
in it. That makes it the whole of Fast I/O for this game (`fastio.S`,
in patch memory at `0x80828030`, its requests and the word that says
`br_fastio_track`'s section is open at `0x80828000`):

A savestate made with an earlier Fast I/O has that version's words and
code in it: the first versions' code at `0x80827010`, then `0x80827020`
and `0x80827030`, each moved over the last as a request word was added.
They are the patch's old code addresses, so the words that lead into
any of them are led into this version as the state loads and the rest
of its words put in. Before this was listed a state of the first
version stayed that version for good: none of the later parts went in
(the sounds by DMA, the music's pause waited for, no free unscrambling).
The code is clear of all three now, as every new version's must be.

- the routine's first two words (`addiu sp, sp, -40`, `sw s0, 24(sp)`)
  become a jump to the code and a nop;
- where the core would bring the sectors itself (a read of
  `PATCH_MANAGER_READ_PORT` gives 1: the disc is an image and the
  option is on) the code works the sector out from the place, fills in
  the request and writes its address to the port. The sectors are in
  the game's memory when that write ends, and the routine answers 1;
- where it would not (a real disc in a drive, the tray open) or did
  not, the code makes the two words it lies over and the routine goes
  on from its third as ever.

The drive is left as it was. The game sets the drive's mode itself
before everything it asks of it, here and where it starts its music,
and the music plays after a load made this way as after the drive's.

Six more things take out what was left:

- **Past the buffer.** Where the stream's reader (USA `0x800417e0`,
  Europe `0x800415ec`, Japan `0x80042658`) finds its buffer used up it
  stands at a whole sector, and begins a fill (0x64 into it: `lui s1`,
  `lw s1` of the buffer's size). Those two words become a jump to
  `br_fastio_stream`: with the bytes still wanted in `$s2` and where
  they go in `$s3`, the whole sectors among them are brought straight
  to where they go, and the reader's counts moved on as its own copy
  moves them (the sector it stands at, the bytes left of the file, the
  stream's place). The buffer stays used up, so the reader fills it
  itself for what is left over, less than a sector. Where there is no
  whole sector, where they go is not a whole word's address (the port
  takes none), or the core would not, the two words are made in the
  code and the fill goes on as ever.
- **The copy.** What still comes through the buffer is copied out by
  `copy(from, to, bytes)`, 0x4c before the read routine, a byte at a
  time: a third of the instructions run from the press into the
  race's first ticks, with the read alone. Its first two
  words become a jump to `br_fastio_copy`, which moves the same bytes
  upwards sixteen and four at a time where both ends are whole words'
  addresses. It needs no disc image: with the core refusing every
  request the drive's own load is 40 frames shorter for it.

- **The loading screen.** Before a load begins the game brings its
  "NOW LOADING" picture up out of black (USA `0x80031578`): 0xfe of
  darkness less 16 at each vertical blank, a picture drawn and waited
  for each time: 30 frames of the core's 120 in USA and Japan, 14 of
  Europe's 49.76 (the first tick of the race, with the call and
  without), a quarter of a second in each. The instruction
  that sets the 0xfe (`ori v0, zero, 0xfe` at USA `0x800315b0`, Europe
  `0x80031544`, Japan `0x800316a4`) becomes a call to `br_fastio_fade`:
  where the core brings the sectors itself the darkness begins at 1,
  so the routine draws its picture once and the load begins; where it
  does not (a real disc) at 0xfe, and the screen comes up and stays
  for the drive's load as ever. That one picture goes to the buffer
  that is not shown, and nothing draws again until the race does: the
  screen stays black for the half second the load now takes, and the
  picture is not seen. Reading it and drawing it once cost nothing
  that can be measured, so that is left to the game.
- **The music's pause.** The game stops the menu's music with a
  CdlPause through libcd's CdControlB, which waits for the drive's
  second answer, the one that says it has stopped: 20 frames of the
  core's 120 with nothing done meanwhile. Its one call of it (USA
  `0x80013bc8`, Europe `0x80013cd8`, Japan `0x80013b14`, in the routine
  every pause of the music goes through) becomes a call to
  `br_fastio_pause`: where the core brings the sectors itself the pause
  goes through CdControl (0x284 before CdControlB in each version),
  which waits for the first answer only; on a real disc through
  CdControlB as ever. The next command sent to the drive waits for the
  pause to end first, as both begin with libcd's wait for the command
  before; in a race's load that is the race's music, long after.
- **The race's sounds.** Each bank of the race's sounds is read from
  the disc (through `br_fastio_read`) and put in the SPU's RAM sound by
  sound (USA `0x8002dfac`): libspu's SpuWrite by DMA, 47 of the
  processor's cycles a word, and a wait for the transfer to end after
  each, 30 frames of the core's 120 for a race. The call of SpuWrite
  (USA `0x8002e0c0`, Europe `0x8002e0a4`, Japan `0x8002e1b4`) becomes a
  call to `br_fastio_spu`: where the core brings the sectors itself the
  same bytes go to the same place through the core's
  `PATCH_MANAGER_SPU_PORT`, which writes the transfer address register
  and the halfwords as the SPU's DMA does, in no time. The address is
  the one libspu keeps from the SpuSetTransferStartAddr before (USA
  `0x80059c44`, Europe `0x80059a0c`, Japan `0x8005b258`); by its transfer
  mode (USA `0x80059c60`, Europe `0x80059a28`, Japan `0x8005b274`, 0 for
  DMA) the bytes are those the DMA takes (from the word the sound
  starts in, whole blocks of 64) or those asked for (the data port).
  The code then answers as SpuWrite does and goes on past the wait. On
  a real disc, or where the core refuses, SpuWrite as ever. The SPU's
  RAM at the race is the same as with the DMA but for its first 2 KiB,
  where the CD's sound and two voices are written as they play; the
  eight cars are at the same places through 285 ticks compared. The two
  words libspu keeps of its last DMA (its source and blocks) are left
  as they were.
- **The game's own work on what it loaded, made free.** Two parts of it
  take none of the console's time where the core brings the sectors
  itself; on a real disc both are the game's as ever. Each 4-bit
  texture page (32 KiB) the game unscrambles, every word xor
  0x12345678, in a loop of its own (USA `0x80012a58`, Europe
  `0x800129f0`, Japan `0x80012994`, called at `0x80012c7c`,
  `0x80012c14`, `0x80012bb8`): `br_fastio_xor` runs the same loop in
  the patch's code, which is free. The track is set up by one routine
  (USA `0x8001fae0`, Europe `0x8001fbfc`, Japan `0x8001fad8`, a call in
  each course's set-up): it reads its parts through the stream and works
  out what the race needs with the GTE, nothing drawn, sent to the SPU
  or waited for. `br_fastio_track` runs it in a free section
  (`PATCH_MANAGER_FREE_PORT`), the console's clock standing still;
  should a read in it go to the drive after all, `br_fastio_read`
  closes the section first (a word in patch memory says it is open).
  The two were nearly half of what was left: the race's memory is the same
  as without them, the eight cars at the same places through 295 ticks
  compared.

Measured from where the race's load begins (its call of the routine
that pauses the menu's music, the first thing the load does) to the
race's first tick, in the console's own time (its processor's cycles;
the interpreter; "CD Loading Speed" at its native 2x):

| Version | Drive | Now |
|---------|-------|-----|
| USA | 12.2 s | 0.19 s |
| Europe | 12.0 s | 0.18 s |
| Japan | 12.0 s | 0.18 s |

What each part above took off is in its paragraph. A table here before
measured from the menu's last press of the pad, in the core's frames:
that is no measure to compare the versions by. Between the press and
the load each version shows its own animation of the choice made
(Europe's runs about a second longer), and Europe's frames were not
the length the table took them to be: a Burning Road FPS Unlock of
"120" was not one of the choices on a PAL console then (its values were
49.76, 50, 75, 99.52 and 100), and the core ran Europe at its own
49.76.

From power on, with a frame looked at every 400, the USA menu is there
at frame 2000 where the drive's has it at 2800 (the read alone). What
is left in USA, by where the CPU was (the interpreter), is the game's
own work on what it loaded and the race's setting up.

The loads bring what the drive brings:

- with the read alone, main RAM at the race's first tick is the same
  after either, all 2 MiB of it, but for 19 bytes (the two words
  written and a few of the CD library's own);
- past the buffer, the buffer itself no longer holds what the drive's
  load leaves in it, and neither do a few words the game never writes
  in what it later puts where a buffer was (one in each of the seven
  other cars' blocks). The race does not show it: left alone from the
  menu, the eight cars are at the same places after either load in every one
  of the 74 ticks compared, 480 to 555 ticks into the race.

All three were booted to the menu and into a race with all of it, and
Europe, with the read alone, through its demo race and back. With the core made to refuse
every request (as it does for a real disc), the option on and its
words in, the same race loads from the drive in the drive's own time,
less the copy's 40 frames, and with its loading screen.

## Graphics Enhancements

ON draws the track twice as far, and the cars, the traffic and the
other models twice as far, on every version. It also keeps the
driver's tyres from showing through the bodywork.

How the game draws its track (USA addresses; `generate.py` has every
version's under `gfx`):

- The track is a set of blocks: a record of faces each, its place at +12
  and +16 and its radius at +20, found through the block table
  (`0x8005aa44`) and its base (`0x8005a85c`).
- The ground is cut into cells (about 10,816 by 7,088 units). Each cell
  lists the blocks seen from it (`0x8005aaac`, `0x8005a934`), out to about
  48,000 units.
- `0x800202d8` draws the camera's cell's list, a block at a time, with
  `0x80020464`. That routine leaves out a block whose centre, less its
  radius, is more than 48,000 units ahead (`0x80020170` takes the depth
  with the level heading's matrix, `0x800b849c`). It also leaves out a
  face past bucket 5,743 of the 0x1770-entry ordering table, an average
  depth of about 46,000: the GTE's depth is 16 bits, and the table ends
  there.

What the patch does. The race's loop calls `0x8003f1bc` right after the
track (USA `0x80041104`); that jal leads into the code. FPS Unlock's
pictures between ticks call the same code after the track, while the
site holds that jal. In a free section:

- a copy of `0x80020464` in patch memory draws the distant blocks.
  The camera can move across a whole cell without the list changing.
  A block missing from that list can have faces well short of bucket
  5,743. Starting the copy there left holes in the road and scenery.
  Allow 320 far buckets (20,480 units, a cell diagonal with room for
  pitch) behind the game's drawing. Half that allowance goes into
  the block test, the rest lets the copy keep the nearer faces of a
  block that passes. The test uses the middle of the vertices' box and
  their farthest distance from it, worked out once per track, against
  the view's depth row. The game's drawing still goes on top;
- a turn can put long rows of scenery far to the side. The GTE limits
  X and Y to signed 16 bits *before* projection. Reducing just depth
  and H kept the road in range but pinned those rows to the same X.
  Scale all three rows of the view matrix (`0x800c54e0`) by a quarter
  for the copy. H stays as it is. This preserves X/Z and Y/Z and
  extends the lateral range from 32,767 to 131,068 units. The separate
  level heading used to test the block's distance is at half scale.
  Match the depth tests and bucket shifts to the new units. The GTE
  uses H/Z for the depth cue as well as for projection. With Z at
  quarter scale, divide its coefficient DQA by four for the copy
  so a face keeps its shading as it passes into the game's view;
- when the patch knows the screen scale and centre, test the block's
  full extent against the sides before calling the drawer. Even its
  closest horizontal point at its farthest depth must miss the screen
  by four pixels, allowing 512 more units for rounding. Otherwise
  leave the test to the game's drawer;
- the faces go into a table of the code's own, 1,343 buckets of 8 of
  the game's each, after the tag the table is linked out from. The
  first 320 cover the overlap. The remaining 1,023 keep the previous
  depth order and far limit. Only those 1,343 are linked. The table is
  linked in first in the entry after the backdrop's (0x176e), so it is
  drawn after the backdrop, whatever puts that in, and before every
  other entry. Their primitives go into an area of the code's own. The
  race's two ordering tables each have a table and an area of their own
  (the game draws a tick's table at the next tick's flip, after FPS
  Unlock's pictures and while the other is built), and FPS Unlock's
  pictures between ticks have a third (each is drawn as it is made). FPS
  Unlock puts the tick's RAM back for each of its pictures, the race's
  link with it: that link is taken out before the picture's own goes in;
- the console's RAM the copy and its calls write (the block's place and
  its rotation, the cull vector, the two translations, two words of the
  drawer's), the GTE's registers and the two matrices are put back as
  the game left them. The only word of the game's that changes is the
  link of entry 0x176e.

The copy is made from the game's drawer as the other patches have it,
since Geometry Correction and Road Texture Correction write words in it.
It is made again when one of those words changes. In the copy:

- the game's jumps within it lead within the copy;
- its primitive cursor is the code's;
- each of the six depth sites' `sra` (1 for a triangle's AVSZ3, 5 for a
  quad's sum of SZ) is a jal of `br_gfx_map3`/`br_gfx_map4`, which give
  the far table's bucket;
- each test of the bucket against 5,743 lets any bucket but 0 through.
- For the common type 7 quads, `br_gfx_quad` projects the same corners
  in the same order and stores their screen positions directly in the
  primitive. After RTPT and RTPS all four depths are in SZ0 through SZ3.
  Summing those registers avoids the drawer's stack round trip. Skip
  the lighting and linking of a quad with all four corners beyond the
  same side of the screen. Keep the edge column for subpixel placement.
  When loading a state, rebuild the copy if its jump still points at
  a previous build's quad routine.

The beginner course's windmill towers are track blocks. The blades are
turning models (object type 5) drawn separately by `0x80022560`. Their
textured quads used to drop out when the GTE's signed IR3 saturated
at 32,767, even with a valid projection depth. Test SZ saturation
instead at `0x80023100`. Leave the game's bucket alone on its own pass.

For blades beyond the game's last bucket, `draw_windmills` runs the
same drawer on a copy of the rotating model after the distant blocks.
It uses their scaled view, primitive area and ordering table so nearer
scenery still covers the blades. If the game drew the model, allow
only a small overlap at the last bucket for rounding. If the whole
model missed the game's side test, use the track's overlap instead.
`br_gfx_turn_depth` reads that cutoff after the copy and maps the face
depth into the distant table. Restore the game's primitive cursor,
table pointer, lighting and rotation before leaving the pass.

The models (the cars, the traffic and the race's other objects) are
drawn out to a depth less their radius of 24,000, half the track's
distance. Seven routines test that (`slti v0, v0, 24000`, USA
`0x80018074`, `0x80018418`, `0x80018ee8`, `0x80019844`, `0x8001a60c`,
`0x8001b3a4`, `0x8001c0e4`), each after a test of the model behind the
camera and its `bnez` past the model. That `bnez` becomes a jal of a stub
(`generate.py`'s `gfx_model_stubs`, built per version from the list
under `gfx`, `models`), and its delay slot runs as before:

- behind the camera: on to where the `bnez` led;
- in front: the depth less the radius is halved for the game's test, so
  a model is drawn to 48,000. A model drawer that draws a model the game
  would not draw does the rest of its call in a free section: the
  routine's saved `$ra` is pointed at a stub that closes it and goes on
  to the caller (once in a call, for a routine that draws more than
  one);
- the scenery's test (`0x80017fec`, which returns 0 or 1 and draws
  nothing; the routine it leads to is one of the seven) returns before
  its `subu` with the depth moved so the `subu` gives the half.

The car drawer (`0x8001a454`) walks a chain of parts. The body panels
cover several wheel faces, whose average depths change as the wheels
turn. In the existing hook at `0x8001a604`, reload the game's ordering
table for every part. For the four wheels of the player's car (pointers
at +52 through +64 of the first car record), when it is the view car
and the part depth is below 4,096, offset that base by 34 buckets
(272 units, about one large tyre diameter). This draws the wheels
behind the panels without changing their projection, steering or
internal face order. The depth guard leaves room in the table.

The other faces go into the game's table at their depth, which it
holds to its end (a depth of about 48,000); the GTE's depth holds
48,000 at full scale. A race goes as
it goes with the track alone: the pass counter and the cars are the
same; the time a model drawer's call takes past such a model is not
counted, so a tick can end sooner, never later.

Guest memory: state at 0x80860000 (256 words, zeroed as the patch goes
in, param at +4), the entries' kept registers at 0x80860400, the copy at
0x80861000, the far tables (8 KiB each) at 0x80864000, the stack below
0x80870000, the code at 0x80874000, the three areas (277 KiB each) from
0x80880000 and the block bounds at 0x80950000. The model stubs keep
each routine's `$ra` at 0x80860500. The former 149 KiB areas could run
out of room for the next block even without the overlap. A state from
that layout has its bounds rebuilt at the new address. FPS Unlock calls
this drawer between ticks, so both sets of entry points move together.
The previous code at 0x80840000 and 0x80870000 stays intact in states
that still have a call in progress.

The far table and the far primitives are in patch memory, and take none
of the console's time: the DMA reads a list there at no time (`dma.c`),
and a GPU command that comes from one is drawn at no time (`gpu.c`, a
bit for each of the FIFO's places tells which words came from patch
memory), as a patch's code runs at no time. With the GPU's time charged,
a tick could end late at the GPU's own clock and the race went otherwise
from there on; with it not, a race goes as it goes without the patch at
the GPU's own clock, so the value asks for no GPU overclock.

What is not shown is not drawn. With FPS Unlock making the pictures
between ticks, every present shows one of them, and the tick's own
picture (which the race still sends after its wait) is shown in none:
FPS Unlock counts the ticks it made pictures for (`BR_GFX_COVER`), and
while that count goes on the race's own pass leaves the far track out.
FPS Unlock's projection of the tick again, which is for the tick's own
picture alone (Geometry Correction's vertices for it), leaves it out too
(`BR_GFX_SKIP`). That is two passes of the six a tick has at 120.

While the copy draws, Geometry Correction (Internal) is told the depths
are at quarter scale (`PATCH_MANAGER_GEOMETRY_SCALE_PORT`, 4, and 1
after).

The entries open the free section with their first word and close it
with their last: free code outside a section still waits while the DMA
has the bus (`cpu.h`).

The CPU takes four free ranges. With FPS Unlock, Widescreen, Geometry
Correction, Code Optimizations, Fast I/O and this patch, six routines
use patch memory. `patch_manager_free_ranges` gives them one range.

Checks before the overlap and larger areas (USA, from the menu,
Championship, a car, a race):

- the RAM every 400 frames over 6,000 at 59.83 and 12,000 at 120, from
  the menu into a race with the throttle held, with the patch on and off
  at the GPU's own clock: the pass counter and the cars the same;
- a whole race at 120 from the menu: FPS Unlock made 7,741 pictures in
  2,000 ticks, none refused and none shown late, so the tick's own
  picture was never shown;
- the host's time (the software renderer, a race at 120, 1,200 frames):
  the patch's own about 40% less than before the two passes were left
  out; the far faces projected and not kept about 10% fewer with the
  blocks' bounds, which also keep about 3% more of the faces the old
  test (the level heading's depth, 40,000) left out;
- the far track's primitives: at most 3.3 KiB a block and 69 KiB a
  picture on the first course;
- pictures on Vulkan (lavapipe), all three versions: the road and the
  hills go on past where the backdrop showed, in the race's pictures and
  in those between ticks.

## Geometry Correction

Values ON (Internal) and ON (PGXP), as Ridge Racer's. Internal sets
PGXP's own options aside and turns on the core's per-game correction
(`PATCH_MANAGER_GEOMETRY_INTERNAL`: `PGXP_MODE_PATCH`, texture
correction, NCLIP); PGXP leaves it to PGXP's options. Either value's
writes make the copies of a split face's corners through the GTE, and
draw a near face whole where textures are in perspective (below).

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
  halfword copies (`lhu`/`sh` from the primitive, `$t3`, into
  `0x8005ab5c`), and the leaves copy every corner into their primitive
  with `lw`/`sw` (`0x80047a54` and the other leaf routines). A corner
  copied so is no longer known for the vertex it is, and is found by its
  value.

59 of the writes (`geometry_rows` in `generate.py`) make
both copies through the GTE, in place and in as many instructions:

- at the track's five calls of a divider (USA `0x80020c20`, `0x80021114`,
  `0x8002158c`, `0x80021b34`, `0x800220d4`), a corner's `sh x, d(base)`
  becomes `lwc2 12, source($t3)` and its `sh y, d+2(base)` becomes
  `swc2 12, d(base)`. The `lhu` that fed them stay: the last call also
  keeps the halves in `$gp` words. Two of the `swc2` are in the call's
  delay slot;
- the three leaves' `lw`/`sw` of the corners become `lwc2`/`swc2` of
  SXY0..2 (USA `0x80047a8c`, `0x80047f04`, `0x80048428`). The two with
  four corners send the fourth through SXY0 once the first is stored;
  no store follows its load by less than two instructions.

SXY0..2 are free there: after a call the track routine loads the next
face's vertices and projects them before it reads a screen position,
and a divider projects its midpoints after its own loads. The midpoints
were stored with SWC2 already, so every corner of a split face is now
followed. Main RAM after a race is the same with and without the writes
but for the written words (USA, Japan: menu, Championship, 5000 frames
at 120), and of 19 pictures compared along a Vulkan run 17 are the
same and 2 differ in a few pixels. Of the corners sent in a Vulkan run
from the menu into a race, those found by their value went from 5.3
million to 0.58 million (17.6 million followed).

Driven on all three versions with Internal (USA and Europe at 4:3,
Japan at 16:9): the track's and the cliffs' textures are in
perspective, and nothing tears or spikes over two laps.

### Whole faces

The split hides the warp of a texture drawn without perspective. A
hardware renderer with the vertices' depths draws the texture in
perspective, and a near face is then drawn whole (`geometry.S`, the
same code for every version, in patch memory at `0x80826010`).

Each of the track's five routines makes two tests on a near face's
screen box, `slti v0, v0, 48` on its width and then on its height, each
with a `beqz` to the split (USA `0x80020a30`, `0x80020ed8`, `0x80021358`,
`0x800218c0`, `0x80021e48`). The first test becomes a `jal` into the
code and its `beqz` a nop; the code returns to the second test's `beqz`
with the answer in `$v0`. `$ra` is free there: the routines keep
nothing in it between their own calls.

The core says whether textures are in perspective in the patch's param
word (`0x80826000`, bit 30, `PATCH_MANAGER_PARAM_PERSPECTIVE`): a
hardware renderer and PGXP's texture correction, which Internal has on.
It is brought up to date every frame, so a change of renderer or a
savestate from another one is followed. Without it the code makes the
game's own two tests, and the game draws as it always did: with the
software renderer the picture and main RAM are the same as without the
code, but for the ten written words (USA, 5000 frames at 120).

With it, a face is still split where it could not be drawn whole:

- its box is 1024 or more wide or 512 or more high, past what the GPU
  draws;
- its rightmost X is 1023, the GTE's limit, so the corner is further
  out than its screen position says. The other three limits cannot be
  met here: the routine has already left out a face wholly off the
  screen, and the box is under the GPU's size;
- a corner's SZ is not over H / 2, nearer than the GTE projects: the
  divider leaves out the pieces behind the camera. SZ1..3 are a
  triangle's corners and SZ0..3 a quad's (RTPT, and RTPS for the
  fourth), still in the GTE at the tests.

Compared on Vulkan with the split (USA at 60, every tenth frame of a
run from the menu into a race, 440 pictures): the game is at the same
place and time in both, and the pictures differ in the texels of noisy
textures, where a whole face's coordinates are not rounded at each
midpoint as the pieces' are, and along the lines where a split wall's
pieces meet.

