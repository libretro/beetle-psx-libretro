# Colin McRae Rally 2.0

| Disc | Boot serial | Single-player stage |
| --- | --- | --- |
| USA | SLUS-01222 | 512 by 240 |
| Japan, The Rally 02 | SLPS-02878 | 512 by 240 |
| Europe, original and revisions 1 and 2 | SLES-02605 | 512 by 256 |

Each patch checks the original instructions before installing. The
Japanese release shares the US renderer but moves the race overlay.
All three European revisions share the calls and move the scene data.
The offset in the game's scene getter selects the layout at draw time,
including after a state load. The guest skips its extra drawing for
unrecognised offsets.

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

## Patch memory

The view hook runs at 0x8082a000. Each ordering table gets a 16 KiB
HUD copy at 0x80850000 or 0x80854000. The hook gives the game back
its scratchpad stack during the draw.

## Rebuilding

The core includes code.h directly. After editing the guest programs, run
`python patch_manager/cmr2/build.py` with little-endian GNU MIPS tools
on PATH. Pass `--cross` followed by the tool prefix including the trailing
hyphen to override `mipsel-none-elf-`. The included programs were built
with GCC 12.3.0.
