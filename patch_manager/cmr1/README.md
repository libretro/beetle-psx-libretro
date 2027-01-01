# Colin McRae Rally

The US release (SCUS-94474) uses a different executable and scene
layout from Colin McRae Rally 2.0. The patches target single-player
stages. The game files stay unchanged.

* **FPS Unlock** adds views between the normal 30 Hz updates, at
  59.83, 60, 90, 119.65, 119.88 or 120 fps. The stage clock and car
  simulation keep their original timing. The camera and car transforms
  are sampled before the view call. The extra draws run in the core's
  rollback section. A camera cut skips interpolation.
* **Widescreen (Restart)** offers Auto, 16:9, 16:10, 32:9 and 21:9.
  Auto follows Widescreen (Hint). While active, the patch uses the
  selected aspect in place of the game's own widescreen correction.
  With the patch off or Auto without a hint, the game's Widescreen
  setting works as usual. The visibility test widens with the
  projection. The clock and instruments use copies of the game's HUD
  packets. A full-screen fade keeps its original coverage.
  The loading map and the stage both use 512 by 240. The view marks
  the buffer it draws. At PutDispEnv, the previous submission becomes
  the displayed picture and the new drawing becomes the submission.
  Only the displayed picture changes the frontend aspect.
* **Extended Draw Distance** raises the stage and face depth limits
  to 16352 and moves the fade beyond them. Fog can change. The game
  already walks up to 32 sectors. Empty sectors keep their visibility
  bits without occupying a slot, and the camera pass respects the
  same bound. Two 384 KiB areas of patch memory hold the additional
  packets until the corresponding tables are reused.
* **Geometry Correction** offers Internal and PGXP. Internal follows
  projected vertices independently of the global PGXP settings.
  PGXP uses those settings. Both modes check the original 3D facing
  of nearby triangles that the game would discard after a saturated
  projection. This lets the game subdivide the visible part of the
  road even when one corner passes behind the camera.
* **Code Optimizations** skips repeated turns of the verified VSync
  wait until the next event. This option defaults to ON.

FPS Unlock sets a minimum emulated CPU clock of 200%. Extended Draw
Distance raises the minimum to 250%, including when used on its own.
Both require at least twice the native GPU drawing clock. Higher user
settings take precedence. Turning both options off restores the user's
clocks. These settings do not change the speed of the stage clock.

The two games share their frame interpolation, packet allocation and
scratchpad wrappers. To regenerate this game's code.h, run
`python patch_manager/cmr2/build.py --cmr1` with little-endian GNU
MIPS tools on PATH, or pass `--cross` with the tool prefix ending in
a hyphen. Omitting `--cmr1` builds the sequel's header.
