# TOCA 2 - Touring Car Challenge (Patch Manager)

The USA disc (SLUS-00996) has five options. The race hooks target
the single-player 512 by 240 view. Other releases need their own
addresses and instruction checks.

## FPS Unlock

The game normally updates once in two fields. At 59.83 or 60 fps the
patch draws one extra picture per update, at 90 two, and at 119.65,
119.88 or 120 three. The clock and physics still advance in the game.
These are presentation targets. Slow draws, cuts and the first pictures
after loading can repeat.

The hook after VSync records the presentation count at the display
flip. The view hook uses that count to schedule pictures for the
buffer being built. It samples the camera, its parent and the scene
root's children. A continuous pair of samples gives the transforms
for intermediate pictures. A cut, a change of view or an unexpected
interval breaks the sequence. The core's extra-draw machinery restores
the game's state before its own draw.

Both the extra pictures and the game's own picture use the current
camera position with the track's rounded rotation. Recomputing the
translation from that same rotation keeps the road and curbs steady
as the camera turns far from the course origin.

The CPU clock has a floor of 350% and the GPU drawing clock a floor of
2x while FPS Unlock is active. These are emulated clocks. Drawing up
to four views per update also costs more host time.

## Widescreen (Restart)

Auto follows Widescreen (Hint). The manual choices are 16:9, 16:10,
21:9 and 32:9. The race hook widens the sector test with the view,
then restores the old slope. Widescreen requests at least 300% CPU
for the extra scenery. It copies the instruments with the
packet conversion in ../rr/rr_ws.c. The pause tint and letterbox
bars still occupy the width of the picture. The lens flare uses the
projected center and a narrower horizontal radius for all four pieces.
Menus outside the race do not go through this hook.

In the cockpit, the window net and the upper sleeves can extend
behind the driver. The GTE limits the projection scale there, so the
shoulder can fold onto the screen at full lock. The race hook scales
private copies about the eye to move that limit closer. The front
post sits just behind the side mirror and carries all five straps.
The sleeves use twice the scale of the original model through 16:9
and three times in wider views. Both use the same sorting depth so
the net stays behind the elbow. The game keeps its original meshes
and the hook restores the projection registers after each draw.

At the edges of the wider view a triangle's transformed X can exceed
the signed 16-bit range before division by depth. For the race's RTPT
instruction during a wide or extended draw, the GTE uses the full X for
both the screen coordinates and PGXP. It preserves IR1 saturation.
Patch memory holds the active scale and track flag until the
corresponding draw returns, including across a savestate.

## Extended Draw Distance

The sector and object tests cover 32672 units when enabled. The
stock cutoff is 12000. The sector test uses half-scale coordinates and
radii to stay inside its signed inputs.
A list in patch memory holds up to 160 sectors from the search,
plus the camera chain. Both passes finish using that list before
switching back to the game's 64-sector search.

The track wrapper writes 1 to 0x1f802094 on entry and 0 on return.
The core checks and switches the five list references and both limits
together, refreshing the CPU caches. This lets a stock draw finish
after enabling the patch and a longer draw finish after disabling it.
A changed instruction prevents the switch.

The GTE projects the race triangles at their actual depth. For
sorting, the first 32768 depth units stay unchanged and the next
three ranges of that size share the upper half of the 16-bit range.
The triangle cutoff of 65408 therefore corresponds to 32672 units
in the sector test. The last buckets stay clear. The patch restores
the fade and cutoff on return. Extended Draw Distance requests at
least 250% CPU and 2x GPU drawing speed.

Widescreen and Extended Draw Distance can each exhaust the game's
drawing space. Both use the same pair of 384 KiB packet buffers in
the core's existing patch memory, one per ordering table. The nested
track draw continues in the outer view's buffer. The original allocator
is restored after the draw.

## Geometry Correction

ON (Internal) uses the core's game-specific vertex and texture
correction. ON (PGXP) follows the user's PGXP options, including
whether PGXP is enabled.

## Code Optimizations

ON by default. The interpreter and Lightrec recognize the game's
VSync wait at 0x800bad80. They can pass turns of the loop while
preserving the counter and timeout. FPS Unlock shares this wait.

While any of the three clock requests is active the game uses a
longer VSync timeout, as in Spyro. Only the loop budget changes.
The wait still targets the next field. The highest requested clock
wins, including a higher clock selected in the core options.

## Rebuilding the guest code

Run `python patch_manager/toca2/build.py` from the source root with
mipsel-none-elf-gcc, ld, nm and objcopy available. Use `--cross` to give
a different tool prefix including its trailing dash. The core builds
from the checked-in code.h. The program sources and hooks.S are for
the R3000. Each wrapper gives the game its scratchpad stack back
before calling the original routine.
