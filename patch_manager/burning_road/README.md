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

Not done yet. Ridge Racer's (scus94300) shows what one needs: remove
the game's depth-based face subdivision where it only hides affine
texture warp (keeping the split a near face needs to be drawn at all),
make the corner copies of projected vertices go through the GTE
(lwc2/swc2) so the core and PGXP keep track of them
(`scus94301/gen_geom.py` finds and rewrites such copies), and tell the
core where a picture begins (`PATCH_MANAGER_GEOMETRY_PORT`). Burning
Road's road is subdivided too (the road strips above are drawn along
those faces), so Road Texture Correction has to be checked against it.
