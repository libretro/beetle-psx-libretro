# Spyro the Dragon

The four discs share the same Patch Manager settings. The two Japanese
editions contain the same executable. Addresses below refer to SCUS-94228.
The regional addresses and buffer layouts are in `regions.h`.

| Disc | Serial | Active picture | FPS Unlock |
| --- | --- | --- | --- |
| USA | SCUS-94228 | 512 × 224 | 59.83, 60, 119.65, 119.88, 120 |
| Europe | SCES-01438 | 512 × 256 | 49.76, 50, 99.52, 100 |
| Japan | SCPS-10083, SCPS-10085 | 512 × 224 | 59.83, 60, 119.65, 119.88, 120 |

**Patch Manager → Geometry Correction** is off by default. Turn it on to
keep the distant ground behind the detailed terrain and to stabilize
walls and floors as the camera moves. ON (Internal) follows the
vertex arrays and drawing commands without tracking ordinary CPU
arithmetic. It needs neither 8 MiB RAM nor an overclock. Turning
it off returns control to the usual PGXP options and compatibility
settings.

**Patch Manager → Widescreen (Restart)** works independently of Geometry
Correction. Select Core Provided aspect ratio in the frontend. Auto
follows Widescreen (Hint) when Widescreen Mode Type is Auto. With the
hint off, Auto leaves the original picture alone. Choose 16:10, 16:9,
21:9 (64:27) or 32:9 to override the hint for this game.

The camera uses the selected horizontal scale in the first entry of
its rotation matrix. The hook converts Patch Manager's Q16 scale to
the game's Q12 and continues into the original cosine call. It leaves
GTE projection at its usual scale. The core frames the active picture before
applying the selected aspect. NTSC draws lines 8 through 231. PAL
programs a 256-line display window with 15 blank lines above and 17
below in a 288-line frame. Following that window also accounts for
the horizontal offset. Disabling widescreen restores the user's crop.

The sky has a separate visibility test before projection. Scale
positive cutoffs with the camera so sky sectors at the sides survive
the wider view, including during fades and the flight home. Keep
the original test for sectors that already span the horizon.

The [database correction](https://github.com/libretro/libretro-database/pull/1802)
also changes the 120% ending's allocation. The wider camera can overflow
the smaller drawing buffers and stall the scene. The patch reserves
the full size per buffer, 112 KiB instead of 76 KiB in the US, 112
instead of 80 in Europe and 110 instead of 72 in Japan. When loading a state with the smaller buffers already in use,
the camera and picture stay at 4:3 until the game replaces them.

## Menus and HUD

The animated world stays wide behind the title and save slots. At the
start of the ordering table join, Spyro still has a separate list of
foreground packets. The patch adjusts their X coordinates about the
centre, or about the left and right edges for the top HUD. Flight
targets share the left edge. Inventory remains a single centred panel.

Only the current frame's foreground packets are changed, before they
are linked to the world and sent to the GPU. The four strips that
replay the scene in pause, inventory and flight results stay wide,
as do full-width fills and the projected fan. The patch recognizes
the strips by their texture pages and size, even while leaving the
flight results screen. Rounding X down keeps the one-pixel overlap of the mirrored
save panels. At wide aspects the game's integer coordinates leave
fewer horizontal samples for small text.

The in-engine movies stage actors just outside a 4:3 frame. In movie
mode only, the last foreground packet covers the sides with black
rectangles. Their width follows the active aspect ratio. The display
size stays fixed as the game returns to a wide view.

## FPS Unlock

**Patch Manager → FPS Unlock** is off by default. Select one or two
pictures per field. The fractional console rates follow the original
field timing (59.83 or 119.65 on NTSC, 49.76 or 99.52 on PAL). Fixed
60 and 120 settings map to 50 and 100 on PAL. The NTSC 119.88 setting
also maps to 100 on PAL so a saved option works across regions.
Japan starts the second buffer at line 232, the US at 240 and Europe
at 256. The extra draws follow those offsets. The patch sets a minimum emulated
CPU speed of 180% for all rates. At 32:9, Gnasty's Loot can take a
third field to draw at 150%. Twilight Harbor can still repeat a picture
at 170% with the 120 FPS setting. Higher user settings are preserved.
Turning FPS Unlock off restores the user's clock. The patch works with
2 MiB of RAM and the native GPU clock.

At the higher clock, the game's VSync timeout can expire before one
field has elapsed. Retrying across a vertical blank skips that field
and repeats a picture. FPS Unlock raises the single-field timeout from
32,768 to 524,288 turns. Even at 1000% CPU speed, one field takes about
5.7 million cycles and each turn costs at least 14. The wait still ends
on the next vertical blank and still times out if interrupts stop.
Code Optimizations alone leaves the timeout unchanged.

This is an interpolated unlock. Input, physics, collisions and timers
run at the game's pace. Extra pictures cost host processing time and
do not increase the input sampling rate. During a rescue or a visit
to the save fairy, the gameplay counter can stop while the scene
continues to animate. Follow the alternating draw buffers across
those updates. Both routines have their own wait and display flip.
Only the extra passes skip the wait. The regular draw still submits
the frame and handles the flip. Pause, movies and the dragon counter
retain their original timing. A cut, a missed update or an unavailable
picture slot can repeat a frame.

The patch uses Patch Manager's stock time and picture slots. Before the
ordinary draw it interpolates the camera, Spyro and matching objects,
including compatible animation frames. It calls the game's own draw
routines on the next buffer and exits before the normal synchronization
wait. On entry to a menu, discard unscheduled pictures but keep the
displayed batch until the next flip. A restored extra draw retains its
return hook until it finishes, even when FPS Unlock is switched off.
Each pass restores RAM, scratchpad, geometry registers and VRAM.
The patch saves game state only when it has an extra picture to draw.
At 120 FPS it restores the same starting pose between draws. Closing
the section handles the final restore, including after a failed capture.
The live drawing buffer stays available to DMA. The actual display flip
schedules the saved pictures between the game's own frames. Waiting
for the flip avoids stepping backwards when a tick takes a third field.

Spyro blends two animation frames in sixteenths. Level objects use
sixty-fourths. Each keeps its own scale, including across a shared
keyframe at the end of a loop. Objects with unchanged position, rotation
and animation need no writes during the extra draw.

## Code Optimizations

This option is on by default. FPS Unlock also enables the same
optimization. The interpreter recognizes the 25 instructions of the
game's VSync wait at 0x8005dd34. When successive turns match, it
advances the countdown up to the next event using Patch Manager's
polling loop support. Lightrec in Max Performance mode can also pass
complete turns of this library wait between events. The last turn and
either exit still run normally.

## What Geometry Correction changes

The game draws two different meshes for nearby and distant terrain.
Testing only the distance to each face's center can leave a gap between
their edges. The patch starts the distant mesh two bands earlier in both
the sector and face tests, keeping the draw limit and ordering bias.
The textured ground still draws in front.

Spyro packs screen coordinates with clipping flags, copies them through
CPU registers, and projects some corners more than once. The patch uses
the source array entry to identify each corner for both winding and
drawing. Vertices on the same pixel can keep different depths. Only
the drawing routines for the active executable need these transfers.
The patch requests fractional projection of all three axes.

The game drops two bits of camera position for the detailed mesh
and four for the distant mesh. Packing a negative horizontal component
can also borrow one unit from the vertical component. At the marked
terrain projections, rotate the lost translation back into the PGXP
coordinates. The integer screen positions and clipping tests stay intact.
The close terrain loops mark scaled inputs and convert their depth
back to the original units. Internal normalizes depth at projection,
including the close pass where the game shifts depth on the CPU.

On hardware renderers, keep the projected face centers and the game's
nearby terrain subdivisions. Each piece can have its own 32 × 32 texture.
Drawing one larger polygon instead reduces detail on floors and walls.
On tapered quads, the midpoint of the coarse triangles' shared
diagonal differs from the average of all four corners. Blend between
them in 3D over the game's original detail transition. This keeps the
texture in place at the switch and leaves the near clipping mesh alone.
Keep the game's clipping and no-split tests.

For splits needed only for texture detail, reserve the original face's
place in the ordering table with an empty DMA tag. Link the pieces and
their edge triangles just before that tag. Using only the same depth
bucket can reverse the order of a wall and a stair that share it.
The temporary links occupy the gap between the two drawing buffers.
They are indexed by the game's face status byte and used only during
the current terrain pass.

Keep local depths for the first draw priority above zero so a lower
tile cannot cover a raised platform. The floor itself can use the
next priority. Preserve its local depths when a far piece would
move by a full priority step at the face's average depth.

A nearby wall can change from four texture tiles to sixteen. Splitting
a 32-texel interval at 15 and 16 instead of 15.5 makes the texture
jump. For joined walls at the two lowest priorities, use the finer
grid throughout both gameplay detail passes. The uprights can taper
or lean. Both must rise in the same direction, span a depth bucket
per row and move no more than half the shorter rise on either axis.
This leaves low ledges and exposed stair edges on their existing
draw order.

At the switch to a single 32 × 32 texture, keep the finer grid on
these walls while an edge spans more than 32 screen rows and its
neighbour spans more than 16 columns. This avoids magnifying the
coarse texture as Spyro approaches. Leave small and edge-on faces
alone. Use the original distant pass for fog and whenever a corner
exceeds the close pass's 12-bit depth field. Otherwise the high
depth bits would be read as clipping flags.

Other walls with equal vertical edges can use four tiles until a corner
needs clipping or reaches the GTE divide limit.

The close list has 128 words before the ordinary one. Keep it in
place, including draws already underway when loading a state. If a
sector and face would run into the last two words, move the live
entries to the page after the second packet arena. Both passes then
use that page. The next draw starts on the original list again.

Keep local depths when a corner reaches the GTE screen limits (-1024 or 1023) or a triangle edge spans
at least 1024 pixels horizontally or 512 vertically. These faces already
needed subdivision to prevent folding or GPU rejection.

On a split quad at the first priority, an open step edge can sort
behind the next riser or the adjoining wall. Use the pieces' own
depths there, without the whole face's four-bucket offset. Check the
first open edge. A vertical edge identifies a riser. For a tread,
require a level face, a lower vertex at one end and a higher one at the other in
the same sector. Keep the offset on treads at or below Spyro's ground
height so the floor cannot cover his shadow when he jumps.

The same offset can put the foot of a joined ramp behind its
surrounding ground. Use local depths for a level base and crest
separated by at least 32 packed height units, with a run at least
as long as the rise on each side. Move both the ramp pieces and
their edge triangles one bucket nearer to break ties with the
ground. Leave bucket zero unused. Keep the original offset for
walls, slight changes of grade and flat ground.

Rescue platforms are separate models. A large ground face can sort
in front of part of a platform as the camera turns. In both model
lists, give the platform the crystal dragon's usual ordering offset
of four. Sort the crystal one step ahead so its feet stay visible.
A larger platform offset can hide Spyro's feet. Only the unblended
draw records change. The objects themselves stay untouched.

During in-engine movies, sort the floor pieces individually around
the actors so a whole tile cannot cover a dragon's ankle.

The solid sky behind a portal fills a convex opening. Clipping two
screen triangles against each rounded edge moves the silhouette as
the camera approaches. Draw a fan from the projected corners using
the original colour, depth bucket and triangle emitter. Let the GPU
clip at the screen border while the fan fits its size limits.

At close range the game also clips the detailed sky against the
opening. Both that pass and the fallback for oversized or near-plane
openings use the same intersection routine. Compute the interpolation
weight at full GTE precision (12 fractional bits) and round both
coordinates once per intersection. Divide from the nearer endpoint
and complement that weight when traversing the edge backwards. This
keeps halfway cases on the same pixel. Use the same weight for colour.

At close range the sky and the inside of the arch can exchange
draw order as their depths round to the same bucket. Move both sky
passes back three buckets, just short of a terrain priority step.
The game keeps its visibility checks and distant portal ordering.

The detailed sky normally extends two pixels beyond the opening.
When a side of the arch lies behind that margin, the extra width
covers the stone instead. Keep the original horizontal coordinates
of that edge. Compare its midpoint against the mean depth before
rounding either to a bucket. This keeps the edge stable during
movement without exposing the back of the opposite pillar.

Near-plane clipping stays in place. Both paths pack signed coordinates
the same way at the boundary between the close and main passes.

## Recovering thin faces

NCLIP tests which way a face points. The game also uses it for clipping
and logic. Only the 31 drawing sites in each region's geometry table carry
the marker for corrected winding. They use the wrapped screen positions
the GPU sees and require three distinct projections. A correction keeps
the native magnitude, using one for a triangle that rounded to zero.

Both recovered faces and a wider camera need room for GPU commands.
Either option enables the same frame hook to select one of two 384 KiB
buffers in patch memory. Widescreen alone leaves PGXP and winding
unchanged. An older state can be partway through a draw in the original
buffer. That draw finishes there, even if it runs out of room. The next
frame uses the larger buffer.

Packets grow upwards and sprites downwards. An overflow, less than
16 KiB between the cursors, or an exhausted budget of 4,096 corrections
stops recovery for that frame.
The budget is part of emulated memory. Changing the option leaves the
current frame and any outstanding DMA using their existing buffers.

## Maintenance

The serial table in patch_manager.c owns the original instructions,
replacement words and addresses of earlier hooks. Keep previous hooks
available when moving the code so a saved instruction stream can finish.
The assembly and linker script own the buffer layout and entry points.

Run `python build.py <tool-directory>` with GNU MIPS GCC and binutils.
The tool prefix defaults to `mipsel-none-elf-` and can be set with
`--prefix`. The core builds from the checked-in
geometry_code.h, widescreen_code.h and fps_code.h.
The Patch Manager tests cover the switch, restored mappings, perspective
flag and packet limits. The PGXP tests cover projection and winding.
