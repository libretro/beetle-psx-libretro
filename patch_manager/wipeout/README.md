# Wipeout (USA, SCUS-94301)

What is known of the game, and what each of its patches does with it.
The code and its comments say how in full; this is the map. Every
address is the USA disc's, and all of the code named here is in the
game's main executable, which stays where it is for the whole session
(compared between a boot, the menus and a race).

## Files

| File | What it is |
|------|------------|
| `wo_fps.c`, `wo_stubs.S`, `wo_fps.ld`, `gen.py` | FPS Unlock |
| `wo_gfx.c`, `wo_gfx_stubs.S`, `wo_gfx_scenery.h`, `wo_gfx.ld`, `gen_gfx.py` | Graphics Enhancements |
| `gen_geom.py` | Geometry Correction's writes (also Ridge Racer Revolution's) |
| `wo_ws.h` | Widescreen (Restart): Wipeout's addresses for Ridge Racer's `../rr/rr_ws.c` |
| `wo_xram.c`, `wo_xram_stubs.S`, `wo_xram.ld`, `gen_xram.py` | Fast I/O and Expansion RAM Enhancements |
| `*_code.h` | made by `build.sh`: do not edit |

`sh build.sh` needs a MIPS cross compiler and makes the headers again;
they come out as they are in the tree.

## The options

| Key | Label | What it does |
|-----|-------|--------------|
| `patch_scus94301_fps` | FPS Unlock | the console's vertical blank at the rate, the game's own pace kept |
| `patch_scus94301_opt` | Code Optimizations | the waits the interpreter passes the turns of (libetc's `VSync` at 0x8006C378) |
| `patch_scus94301_geometry` | Geometry Correction | a polygon's corners copied so that the core knows which vertex each is |
| `patch_scus94301_gfx` | Graphics Enhancements | the track, the scenery and the other ships three times as far |
| `patch_scus94301_fastio` | Fast I/O | the game's reads from the disc image at once, and no loading screens |
| `patch_scus94301_xram` | Expansion RAM Enhancements | with 8 MiB, what was read is kept past the console's 2 MiB |
| `patch_scus94301_widescreen` | Widescreen (Restart) | the race and its demo at the aspect chosen, the HUD kept to the sides and the middle |

## Memory

| Where | Whose |
|-------|-------|
| 0x801F7800, 0x500 bytes | FPS Unlock's state, in the game's own RAM |
| 0x80800000 | Fast I/O: the setting's word, the code from 0x80800010, a request to the core after it; all below 0x80807568 |
| 0x80840000, 0x80000 bytes | Graphics Enhancements' state |
| 0x80200000..0x80600000 | Expansion RAM Enhancements' cache of sectors (with 8 MiB) |
| 0x80600000..0x80800000 | Graphics Enhancements' pools (with 8 MiB) |
| 0x808E0000..0x808F8100, code from 0x808F9000 | Widescreen (Restart)'s state, buffers and code |

`tools/patch_manager/patch_manager_test.c` checks that no two patches of
a game are given the same patch memory.

## The frame

The game waits for its frame's end in one routine, 0x8001A3C8: after the
GPU is done it waits a field, and a second one if the root counter says
fewer than two fields' lines have passed, which holds a tick at two
fields, or three when drawing took longer. `VSync` is 0x8006C208, its
count of vertical blanks at 0x8007D04C. `ClearOTag` is 0x80068090,
`AddPrim` 0x8006A650.

`DrawSync` and the library's queue of drawing wait in loops that look at
`VSync(-1)` each turn (0x8006A2C8, the call at 0x8006A2D4) for when to
give up, the limit set by the one at 0x8006A29C. With FPS Unlock the call
in the loop is `wo_gpuwait`: the count alone, and the time to the
console's next event passed through `PATCH_MANAGER_IDLE_PORT`, so a turn
of the wait is run once an event.

The race's drawing: the HUD 0x80035380, the mirror 0x80037A04, the sky
0x80045258, the track from inside the ship 0x8001F774 and from behind it
0x8001FF54, the haze 0x80044710, the other ships 0x80021D7C, the scenery
0x80020368, objects 0x80014280.

## The track

The track is a chain of sections, a 0x9C-byte record each, the track's
header at `*0x8007E458`: +8 the sections, +0xC the vertices, +0x10 the
faces, +0x14 the first section. A section keeps lists of the sections
seen from it, runs of (first, count): for the view inside the ship one
set for each way it may face (0x800202A0 says which), for the view
behind it one set, each in three bands. The near band (about 4 sections)
is drawn subdivided 4 by 4 (0x80010E5C), the middle band (4 more) 2 by 2
(0x80010434), the far band (about 20 more, some 41,000 units) as plain
quads (0x80010000). A face is left out where a corner is more than
32,767 units from the camera on any axis. A section also lists the
scenery seen from it (+0x1C, +0x20). Another ship is drawn up to 16,000
units away, its simple model past 12,800 in the view inside the ship.

The track is subdivided for its textures, a tile a quad, not for
perspective, so Geometry Correction draws it as it is either way. The
renderer (0x80010000..0x80015000) projects a vertex into a list of its
own and copies it into each polygon through a CPU register, which loses
which vertex it is; `gen_geom.py` rewrites each of those copies to go
through the GTE, which the core follows.

With FPS Unlock at 60 and Graphics Enhancements on, a GPU clock of 2x
falls so far behind that the game runs at a quarter of its speed; at 4x
it keeps up, and 8x leaves room for the larger pools of 8 MiB.

## The disc

The game reads the disc in one way only, its `iso9660.c`:

- 0x80046E40 turns a sector into the position the drive is given
  (`a0` the sector, `a1` where the position goes);
- 0x80071A44 is `CdControl` (0x15, a seek, before every read), and the
  seek is waited for by an event (0x8006C67C);
- 0x80071D68 is `CdRead`, 0x80071D48 `CdReadSync`;
- a file's read is at 0x80047C00, the directory search's first and next
  reads at 0x800474C0 and 0x80047648, four sectors each into 0x800E53E8;
- the open files are 16 bytes each from 0x800BDF6C, the next sector
  at +12.

Each file the game opens has its directory read again, and every race
loads the same shared files as the one before.

The game's files are LZSS (0x80046B9C, its one caller 0x8003D5F4): a
flag bit, then a literal of 8 bits or a 13-bit window position (0 ends)
and a 4-bit length, the window 8 KiB on the caller's stack, its position
starting at 1.

### The CD start-up

0x80046F14 starts the CD system, and the game runs it again whenever it
comes back from a race, after shutting the CD down (0x800471BC): the
race plays CD audio and the menus read data. Its callers are 0x80019B14
and 0x80019DF8 in the main loop, 0x8001DF84, and 0x8005BF84 at boot. It:

1. asks the drive for the table of contents (0x80074644, the SDK's
   `CdGetToc`, into 0x800CB6E4: four bytes for the disc's end, then four
   for each track), which the drive answers at once;
2. reads the volume descriptor, sector 16, to its stack, with a seek
   before it (the position's call at 0x80047024);
3. allocates the path table's buffer (kept at 0x8007E67C, its size at
   0x8007E64C) and reads the path table into it, with a seek before it
   (the position's call at 0x80047100);
4. clears the open files.

It cannot be left out, as it allocates the path table afresh each time.
Its cost is the first seek: from the race's music, most of the disc
away, back to sector 16, which is the second and more that "LOADING" is
up after a race.

## The screens the game puts up while it loads

Each is there for something to look at while the drive works, and each
is put up before the loading it covers begins.

| Screen | Where | What holds it |
|--------|-------|---------------|
| "LOADING" on the title, after START | 0x80019A7C, in the main loop: two frames of the title with the text (`jal 0x800375FC`, the text at 0x8007DEB0) | the menus' files |
| "LOADING" over the race, after Quit | 0x8003CAC0, the same shape (the text at 0x8007DFB0) | the CD start-up's seek, then the menus' files |
| The venue ("Data Loading, Hold Tight!") before a race | 0x80019CA4 (`jal 0x8004C318`, the picture's name and 1) and 0x80019CAC (`jal 0x8005C1E0`, the picture's name): each of the two puts the picture up, a 320 by 240 picture of 153,600 bytes loaded in two halves | the track's files, their LZSS and what is built from them |

The menus (0x80047D30, called from 0x80019AFC) end with ten frames of
the music fading (0x80070E48) and a `CdControlB` of 8.

## Fast I/O

`wo_xram.c` says how. The position's call is where a read is decided:
where the core will bring the sectors from the disc image
(`PATCH_MANAGER_READ_PORT`) they are in before the call returns, and the
game is led on past its seek, its read and its wait for the read. Where
the core will not (a real disc, the tray open, the setting off), the
position is the game's own and the drive reads as ever.

It does that at the file's read and the directory's two, and at the CD
start-up's two (the volume descriptor and the path table), so that the
drive is not asked to seek at all.

The three screens above are not put up while the core reads the image:
the two drawings of "LOADING" and the two calls that put the venue's
picture up are each called through a few words of code that ask the read
port, and are the game's own where the core will not read.

Measured at 120 frames a second, software renderer, every other patch
on, from the press to what follows it:

| | Before | Now |
|--|--|--|
| START on the title | two frames of the title with "LOADING", then the menus' files | no "LOADING"; the menu 34 frames after the press |
| Quit in a race | with Fast I/O reading files only, "LOADING" up for about 160 frames, all of it the start-up's seek | no "LOADING"; the menu 40 frames after the press |
| The last menu press before a race | with Fast I/O reading files only, the venue screen up for about 20 frames | no venue screen; the race about 40 frames after the press |

No read reaches the drive after the boot.

## Expansion RAM Enhancements

With the console's 8 MiB, the sectors Fast I/O or the drive brought are
kept in the RAM past 2 MiB (an index from a sector below 0x8000 to its
slot, the slots filled in turn, the oldest given up first), and a read
of sectors kept there is copied from it. The game's LZSS is done by
`wo_xram_expand`, which writes what the game's routine writes, the
window included, in patch memory's free time.

## Widescreen (Restart)

OFF, Auto, 16:9, 16:10, 32:9, 21:9, Auto by default, as Ridge Racer's
(see `../rr/README.md`, "Widescreen"): the same `rr_ws.c`, built with
`wo_ws.h`. Its writes:

| Where | Was | Now |
|---|---|---|
| 0x8003A6F0 | the race loop's `jal ClearOTag` (0x80068090) | the word the GTE reads set: the race's picture is the wider view |
| the other twelve `jal ClearOTag` (0x80019578 .. 0x8005C3E8) | the same | the word cleared: menus and other screens 4:3 in the middle |
| 0x800681C4 | DrawOTag's `jalr $v0` | the list handed to the code: the HUD narrowed about its side, every other picture whole about the middle with black sides |
| 0x8001F7B0 | the track's `jal 0x800202A0`, the quarter the view faces | while the track is drawn, the quarter's far list is the section's list of all four quarters |
| 0x8002056C, 0x80020570 | the scenery's `addiu $v1,$s0,160; negu` | the screen's half width the wider view's |
| 0x80013084, 0x800132D8, 0x80013E54, 0x800140A8 (and the `nop` after each) | the object drawer's `lw $v0,0($t0)` | the sprite's offsets across narrowed, the load in the call's delay slot |
| 0x8004C4A0, 0x8005C374 | the first of two `jal LoadImage` (0x80067E78) of a whole-screen picture | a 320 by 240 picture narrowed to 4:3 in the middle first |

- The HUD is entirely in the table's front place (place 0, the table
  sent from +0x7FFC), drawn from the pool at 0x800DE95C. The list sent
  is not always the table 0x8007E624 names, so both tables
  (0x8007E4DC) are tried. Narrowed about 0: the lap, "1 of 3", the lap
  record and the time; about 320: the position and the speed's bar;
  about 160: what lies between y 75 and 185 (the count before the
  start, messages), and what the top line has between x 70 and 225 (the
  weapon, the demo's line).
- The culling a wider view needs: the track from inside the ship draws,
  for its far band, only the sections its section lists for the quarter
  the view faces (four quarters of 90 degrees); the list of all four
  (the one the view from behind uses, +92 / count +124) is taken
  instead, and the quarter's two words put back before anything else
  runs (at the next call or ClearOTag). The scenery's objects are kept
  only within 160 of the middle at a depth of 160, which the wider view
  is not: its half width is 160 over the scale. Graphics Enhancements'
  own tests of what the view holds (`wo_gfx_seen`, `wo_gfx_object`) read
  the same state (0x808E0000, the scale at +0x10) and widen too. The
  game's tests on the GTE's flags (a face left out where a corner's
  screen X is past 1023) see the narrowed X and need nothing.
- A sprite (the trees, the flares) is drawn by the object drawer about
  its projected middle with offsets the CPU works out from its size
  over the depth; the GTE narrows the middle, not the offsets, so they
  are narrowed by the scale too.
- The venue's picture before a race (see "The screens the game puts up
  while it loads") is put straight into VRAM, not through a table, by
  0x8004C318 and then 0x8005C1E0, each loading it into both buffers.
  Before the first of each pair of loads, each row of a 320 by 240
  picture is narrowed about the middle in place (each pixel the average
  of those it covers), black at the sides; the second load takes the
  same data.

## Checked, and not

- `tools/patch_manager/wo_xram_test.c`, `wo_gfx_test.c` and
  `geom_writes_test.c` run the plain-C parts on the host;
  `tools/patch_manager/run.sh` runs them with the Patch Manager's lanes.
- Run from a cold boot: the title, the menus, a race, Quit, the menus
  and a second race, with Fast I/O on, on the software renderer.
- Not run on real hardware or a real disc, nor on the hardware
  renderers.
- Only the USA disc's addresses are known.
