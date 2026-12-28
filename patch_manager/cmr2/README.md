# Colin McRae Rally 2.0

| Disc | Boot serial | Single-player stage | FPS Unlock labels |
| --- | --- | --- | --- |
| USA | SLUS-01222 | 512 by 240 | 59.83, 60, 90, 119.65, 119.88, 120 |
| Japan, The Rally 02 | SLPS-02878 | 512 by 240 | Same as USA |
| Europe, original and revisions 1 and 2 | SLES-02605 | 512 by 256 | 49.76, 50, 75, 99.52, 100 (119.88), 100 |

Each patch checks the original instructions before installing. The
Japanese release shares the US renderer but moves the race overlay.
All three European revisions share the calls and move the scene data.
The offset in the game's scene getter selects the layout at draw time,
including after a state load. The guest skips its extra drawing for
unrecognised offsets.

The PAL list keeps the NTSC option keys like the other racers. The
native and double-native rates follow Core-Reported FPS Timing. Both
fixed 100 fps entries preserve existing frontend choices.

* **Widescreen (Restart)** uses the common aspect presets. The default, Auto,
  follows Widescreen (Hint). The menu keeps its original aspect until
  the game blanks the screen to switch to the stage display mode.
  The stage draw widens the visibility test
  alongside the projection. The HUD uses the shared sprite conversion
  code in ../rr/rr_ws.c. The leaderboard and split time keep the
  left anchor of their backgrounds for the whole row. The tachometer
  projects its lit and unlit pieces onto one fixed scale and clips
  them at the moving fill boundary. Each white split marker keeps
  its one-pixel width even when its ends round to the same X.
* **FPS Unlock** draws one, two or three intermediate views from the
  camera and car transforms on consecutive ticks. The core rolls back
  each extra draw and presents its picture separately. The game still
  updates at its own rate. Discontinuities skip interpolation.
* **Extended Draw Distance** defaults to OFF. ON extends the shared
  list of track sectors from 16 to its capacity of 32 and raises the
  face depth limit for ground and scenery to 16352 camera depth units,
  compared with 8400 on the first stage in Finland. Sectors with neither
  ground nor objects keep their visibility bits.
  The jump after the game's list write gives their slot back. The
  camera pass can append a sector only if a slot remains.
  Switching it off blocks new draws and lets the current
  one finish with its list bounds and projection intact.
  At these depths the horizontal position can exceed the PlayStation's
  signed 16-bit IR1 register. Only the two marked triangle routines
  during an extended draw use the wider accumulator for screen X.
  PGXP uses the same X. The setting moves the fade past the new limit,
  so fog can change.
  Track layout, sector boundaries and the game's other visibility tests
  still limit the view.
* **Geometry Correction** offers the shared Internal and PGXP modes.
  Internal follows projected vertices and their screen-coordinate
  stores without general CPU or memory tracking. It overrides the
  global PGXP settings for this game. PGXP uses those settings.
* **Code Optimizations** skips repeated turns of the game's VSync wait
  loop until the next event. This is enabled by default.

## Patch memory

The view hook runs at 0x8082a000. Each ordering table gets a 16 KiB
HUD copy at 0x80850000 or 0x80854000. The hook gives the game back
its scratchpad stack during the draw.

FPS Unlock runs at 0x8083a000. Its samples and picture requests live
at 0x8082c000 and survive the rollback of each intermediate view.

Extended Draw Distance runs at 0x8081a000. Each buffer gets 384 KiB at
0x80860000 or 0x808c0000 so the terrain and object passes have room
for the extra sectors. The hook restores the game's allocation pointers
and visibility settings after drawing. Earlier programs keep their own
addresses so saves taken inside a draw can resume.

## Rebuilding

The core includes code.h directly. After editing the guest programs, run
`python patch_manager/cmr2/build.py` with little-endian GNU MIPS tools
on PATH. Pass `--cross` followed by the tool prefix including the trailing
hyphen to override `mipsel-none-elf-`. The included programs were built
with GCC 12.3.0.
