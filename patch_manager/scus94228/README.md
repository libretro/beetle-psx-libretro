# Spyro the Dragon

The four discs share the same Patch Manager settings. The two Japanese
editions contain the same executable. Addresses below refer to SCUS-94228.
The regional addresses and buffer layouts are in `regions.h`.

| Disc | Serial | Active picture |
| --- | --- | --- |
| USA | SCUS-94228 | 512 × 224 |
| Europe | SCES-01438 | 512 × 256 |
| Japan | SCPS-10083, SCPS-10085 | 512 × 224 |

**Patch Manager → Geometry Correction** is off by default. Turn it on to
keep the distant ground behind the detailed terrain and to stabilize
walls and floors as the camera moves. The patch supplies its own PGXP
settings. It needs neither 8 MiB RAM nor an overclock. Turning it off
returns control to the usual PGXP options and compatibility settings.

Spyro needs CPU tracking to distinguish packed vertices that share
screen coordinates. It has no separate Internal implementation. The
PGXP options remain available with Geometry Correction off.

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

## What Geometry Correction changes

The game draws two different meshes for nearby and distant terrain.
Testing only the distance to each face's center can leave a gap between
their edges. The patch starts the distant mesh two bands earlier in both
the sector and face tests, keeping the draw limit and ordering bias.
The textured ground still draws in front.

Spyro packs screen coordinates with clipping flags, copies them through
CPU registers, and projects some corners more than once. The patch uses
PGXP memory and CPU tracking so vertices on the same pixel can keep
different depths. It requests fractional projection of all three axes.
It uses both the rotation matrix and stored depth scale. A marked RTPS
supplies a new screen position at 16 times the original scale. Its
depth is converted back to the first projection's units.

On a hardware renderer the perspective flag lets the game keep projected
face centers and skip splits that hide affine texture distortion. Close
to a wall, even a partly visible triangle can exceed the GPU's size
limits. Keep the game's split if any triangle edge spans at least 1024
pixels horizontally or 512 vertically. The test uses the native screen
coordinates and the same diagonal the GPU uses for quads. Also keep
the split if a corner reaches the GTE's screen limits (-1024 or 1023).
Clamping a corner can fold an otherwise valid face back onto the screen.

Keep the game's subdivisions for the first draw priority above zero.
The pieces then sort at their own depths. One depth for the whole
face can put a lower tile over a raised platform as the camera rises.
Higher priorities retain the usual size checks to avoid drawing
objects through ledges. The game's no-split flag still wins.

During the in-engine movie draw, the game also uses those splits to
sort the floor around the actors. Keep the splits there so a whole
floor tile cannot cover a dragon's ankle.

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
and logic. Only the 31 drawing sites in scus94228_geometry_writes carry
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
geometry_code.h and widescreen_code.h.
The Patch Manager tests cover the switch, restored mappings, perspective
flag and packet limits. The PGXP tests cover projection and winding.
