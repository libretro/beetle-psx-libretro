# TOCA Championship Racing (USA)

The Patch Manager entry for SLUS-00611 targets the single-player race in
GAME.EXE. FRONTEND.EXE occupies some of the same addresses. The manager
checks the original instruction words together before installing each group.

## Options

- **FPS Unlock** draws extra pictures between the game's updates. The
  59.83 and 60 targets add one view, 90 adds two, and 119.65, 119.88 and
  120 add three. The host still needs time to render each view. A new
  camera, a cut or a missed interval starts a new sample pair.
- **Widescreen (Restart)** changes the race lens, visibility cone and
  instrument layout. Use Auto with Widescreen (Hint), or choose 16:10,
  16:9, 21:9 or 32:9. Leave the ordinary widescreen hack disabled.
  The game raises its race flag during black. On exit the clear colour
  survives the flag until the closing wipe finishes.
- **Geometry Correction** uses the core's per-game vertex and perspective
  correction in Internal mode. PGXP mode follows the global PGXP settings,
  including Disabled.
- **Code Optimizations** shares the counted vertical blank wait at
  0x8008d328 with FPS Unlock. Turn off both for the original wait.
- **Draw Distance** extends selection and fade from 32000 to 64512 in the
  race. Far requests at least 250% emulated CPU speed and 2x GPU speed.
  FPS Unlock requests at least 180% and 2x. Together they use the higher
  minimum. Higher user settings still apply. The floors are active only
  while the corresponding race hooks are installed.

## Drawing a picture

The scene walk has finished before the call at 0x800354e4. The active
camera and car world matrices are available there. The display flip at
0x8007b870 supplies the presentation counter. The table under construction
will be visible two flips later. The extra views use alternate sets of
picture slots so the next update cannot overwrite a pending picture.

Each intermediate draw runs with restorable RAM, scratchpad and GTE state.
It rebuilds the car descendants, draws the scene, instruments and starting
lights, and submits the table without advancing simulation or waiting for
an interrupt. The wrapper then returns the original draw its arguments
and stack. The instrument pass and the extra pictures use the same HUD
copier. It links a private list only after the entire bucket fits.

The door in the original cockpit reaches behind the eye. Perspective
division there clamps the slope of the side window. The wide view cuts
the door beyond the visible area and moves the cut edge along the same
view rays into the GTE's usable depth range. At 21:9 and 32:9 a private
shell also connects the passenger-side dashboard corners to the roof
and door. Both driving positions keep their original dashboard, wheel
and instruments.

The wide view wraps 0x8007877c. The track call inside it reaches
0x80078220. The outermost enhanced pass owns the packet cursor until it
returns. Each of the two ordering tables gets a separate 384 KiB pool.
Far uses a private sector list with a search limit of 128 plus the
camera chain. The three consumers at 0x800783bc, 0x800784ac and 0x800786cc
select the list owned by the running draw, including after a state load.

TOCA projects its track and meshes with RTPT 0x4a280030. Wide and Far
retain the full horizontal coordinate for projection when IR1 saturates.
Far also uses the actual depth for perspective. Beyond 32768 the GTE
stores one sorting step per three depth units. Both object sort paths
undo that mapping on the average before applying the game's half scale.
This trades distant sorting precision for range.

## Road and curb motion

FPS Unlock and Internal geometry share the track matrix call at
0x80078374. The game divides each rotation coefficient by eight before
loading the GTE, but derives the translation from the earlier rotation.
The difference grows with distance from the world origin. On every
single-player draw, use the position of the camera passed to the track
and the rotation the GTE will receive. Round only the final translation.

The ground, road and subdivided triangles at 0x8009bc50, 0x8009aac0 and
0x8009b024 use a tagged RTPT (0x4a2800f0) to identify their matrix. Internal
geometry adds the translation remainder to the fractional vertex products before
perspective division. The game still reads the normal integer registers.
A draw interrupted by a save keeps its remainder until the next view.

### Source transforms

With Internal geometry, 0x800787e4 supplies the camera after the game
builds its inverse. The host composes that basis with the race view
before the two fixed-point multiplies and the GTE load discard bits.
The same camera transforms the track, near cuts, tire marks, starting
lines, and the sky (rotation only). The three object loaders supply
the current world node. Child meshes that reuse its GTE matrix also
reuse the source matrix. Unused RTPT bits select the coordinate space.
Only the projected drawing values change. Visibility tests, sorting,
native coordinates and the simulation still use the game registers.

The car shadow supplies seven positions before the shift by eleven.
Check each against its actual vector. Follow the original packet slots
when the game builds two copies and exchanges their last corners.
Small attached triangles store SXY0..2 directly. The billboard writer
supplies its center and packet after assembling the fourth corner from
two screen words. Recover its X and Y from the corresponding projected
corners. All these writes use the race ports at 0x1f802098..0x1f8020b4.
Install the source hooks as a group only with a matching executable.
The valid words and outstanding packet addresses live in patch memory
so they travel with the draw on a state load.

### Near faces

At 0x8009ad30 and 0x8009bed4 the game has linked a textured triangle.
It normally divides nearby faces to limit affine texture distortion.
Rounding the new points opens shared edges. Several of the ordinary
CPU stores also lose the identity of a corner when another polygon
projects into the same screen pixel.

Internal geometry already corrects texture perspective. Keep the
original triangle with its three projected stores where it fits.
The original average depth test can reject a visible triangle with
two corners behind the eye. At 0x8009ab64 and 0x8009bd08 keep these
faces in the first permitted sorting bucket for clipping. A zero
depth or missing track matrix retains the near rejection.

Both split calls send the packet cursor to 0x1f802094. The host uses
the original three positions,
the current matrix and the fractional camera offset. It clips before
division, carries texture coordinates through the cuts, and binds each
new projected position and depth to its packet address. A clipped fan
retains the original link and draw order. If the host declines the
request, the game runs its original splitter. The other geometry modes
keep the original calls.

The skid pass runs before the track. At 0x800540ac it takes the
camera saved by the view and uses the same matrix calculation as the
track. Its single and triple projections at 0x8009c560 and 0x8009c5ac
use their own translation residual. The original depth and packet
words still drive sorting. A clipped track triangle retains the packed
GTE coordinates of the corners shared with ordinary triangles unless
the perspective divide was clamped. The three packed X tests admit a
two-pixel margin at both sides of the view. Otherwise a face can be
discarded before a shared fractional corner reaches the renderer.
The draw area still clips the final picture.

The starting grid uses the skid matrix too. Only its calls at
0x80079274 and 0x8007928c take a tagged RTPS. The four instructions
after the road program return to the shared routine at its screen
coordinate store. The hardware renderer uses the two fractional
positions together when both arrived with their own words from the
same pair of projections. Other lines, software drawing and sorting
keep the game's integer coordinates. At higher resolutions, flat opaque
bars running across the road use half coverage within a quarter of
a render pixel of each edge. The normal draw covers the interior.
This uses the active renderer scale and carries no previous frame.

The tachometer uses overlapping textured strips. When widescreen
rounding would discard a one-column overlap between adjoining strips,
the copied list retains it. The original list stays in game memory.

## Restoring a race

Hardware savestates include native VRAM and pose history. The hardware
picture pool and packet precision are transient. With Internal geometry
and two presentations per update, a user load at the race flip wait
can redraw up to four missing displays. The core checks both wait
targets, the loop, scratchpad stack and saved call site. The patch
preserves the pending packet and HUD lists around the same isolated
GPU submissions as FPS Unlock. The game clears its two line counts
after drawing but keeps the entries through the wait. Each redraw
uses the counts saved before the draw, including the starting grid.
It resumes the interrupted wait after restoring game RAM, scratchpad,
GTE and registers. If the first half step predates both saved poses,
it uses the older pose. Other load sites keep the native fallback.

## Patch memory and regeneration

| Address | Use |
| --- | --- |
| 0x8080c000 | Far setting, active track flag, then the shared widescreen state |
| 0x8080c030 | Track translation remainders in Q12 and their valid word |
| 0x8080c040 | Track vertex base, packed indices and returned packet cursor |
| 0x8080c04c | Skid translation correction in Q12 and its valid word |
| 0x8080c080 | Source view and object transforms, shadow points and packet addresses |
| 0x80810000 | Track program, stack below 0x80820000 |
| 0x80828000 | Wide program, stack below 0x80830000 |
| 0x8082c000 | Camera, car and picture history |
| 0x80834000 | Track matrix and near face programs, stack below 0x80860000 |
| 0x80836000 | Extra draw program, stack below 0x80840000 |
| 0x8083ff00 | Saved wait registers and restore stack below |
| 0x80840738 | Private sector indices |
| 0x80848000 | Temporary cockpit mesh, stack below 0x80850000 |
| 0x80850000 | Two 16 KiB instrument lists |
| 0x80860000 and 0x808c0000 | Packet pools ending at 0x80920000 |
| 0x80920000 | Backup of the borrowed packet and instrument lists, ending before 0x80984000 |

Regenerate `code.h` with `python patch_manager/toca/build.py --cross mipsel-none-elf-`
from the repository root. The prefix can include the toolchain directory.
The generator uses GNU MIPS GCC, ld and objcopy for little-endian R3000
code. Each linker entry must match its hook address. The linker rejects
BSS and programs larger than 8 KiB. The core build uses the checked-in
header directly.
