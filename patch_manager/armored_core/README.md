# Armored Core (USA)

SCUS-94182 and SCUS-A4182 share the renderer in each of the three battle
overlays. The resident executable checks an overlay before calling it.
Patch Manager waits for the overlay to assign its first ordering table
and checks the original calls as a group. The initial table address is
specific to the overlay. Waiting for the current frame pointer misses
the first camera call.

## Widescreen

Auto follows Widescreen (Hint) in Auto mode. The other choices are off,
16:9, 16:10, 21:9 (64:27) and 32:9. Restart the game after changing it.

The camera sets the projection word while the game builds a view. The
GTE scales X before the game's own clipping tests. The four corners of
the lock window have already been projected. The rest of the HUD is drawn
in screen coordinates. At submission, wide.c walks the HUD end of the
ordering table and scales around the instrument's edge or center. In
split screen each view has its own origin. The common panels keep their
ends and repeat a column of the texture in the middle.

The game selects a display buffer before drawing into the other one.
The presentation hook remembers which views were built wide in each
buffer. A menu keeps the core's normal aspect. A pause keeps the aspect
of the view underneath. A state loaded partway through a stock draw
finishes that draw at the original width.

## FPS Unlock

The NTSC choices are 59.83, 60, 90, 119.65, 119.88 and 120 fps. The
console clock, simulation, input, sound and mission scripts keep their
own cadence. fps.c schedules intermediate pictures on the stock time
line using the game's scanline wait and the core's presentation phase.
It interpolates the eye, target, actor transforms and shadow height.
The radar and compass read the same transforms as the scene. The energy
gauge and countdown follow the fraction of the tick being displayed.
Ammunition, damage, lock acquisition and input stay on simulation ticks.

Save the previous local joints before the animation decoder overwrites
them. After decoding, blend local positions and angles before the normal
hierarchy walk places the limbs and their attachments. Match projectiles
by slot, owner, kind, descriptor and lifetime. Line shots have two moving
ends. Flying debris has its own rotation. The game still creates and
retires effects and changes their texture frames.

A temporary pass calls the same view builder on the game's stack. It
returns at the first sync, before the swap. The regular pass owns sound
and CD voice starts. Waiting for a CD interrupt in a temporary pass can
stop the mission after the last enemy. Restore console RAM, the GTE and
drawing environment after a temporary pass, including a refused capture.
A discontinuity starts a new camera history.

## Geometry Correction and Code Optimizations

Geometry Correction uses picture matching with fractional projection,
independently of the global PGXP options. CPU and memory tracking stay
off. The same picture mode applies to the 3D models in menus.

The map renderer divides the camera matrix by eight for distant blocks.
The near and distant loops can then project one shared corner onto two
different pixels. geometry.S records the current block and camera at
both direct and deferred draws. Only the marked terrain projections
rotate the whole point in the full camera matrix for the renderer.
The game keeps its own coordinates and ordering depths.

The last corner of a quad arrives in a separate GPU command. When two
points share that screen word and the original store is missing, check
the opposite sums of (x*z, y*z, z) for a parallelogram. Use a unique
match only in the same precise picture mode with valid retained corners.
Otherwise keep the normal projection order.

Code Optimizations recognizes the library's VSync loop by all 25 words.
FPS Unlock shares this wait. The saving is in menus and loading.
Battles wait on a different timer.

## Patch memory and build

| Address | Use |
| --- | --- |
| 0x80810000 | Drawing flag, Q16 scale, pending view, two buffer flags and presented view |
| 0x80812000 | Widescreen program |
| 0x80820000 | FPS setting and history |
| 0x80827000 | Resume pointer |
| Below 0x80830000 | Private stack growing down |
| 0x80830000 | FPS program |
| 0x80838000 | Current map block, camera and geometry setting |
| 0x80839000 | Map projection hooks |
| 0x80840000 | Two banks of four split-screen panel extensions |

Rebuild code.h with `python build.py --cross mipsel-none-elf-`. The prefix
can include the path to the little-endian GNU MIPS tools. A normal core
build uses the checked-in words. Run the Patch Manager unit tests for
both serials.
