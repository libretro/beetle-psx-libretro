# AGENTS.md

Instructions for anyone, human or agent, changing beetle-psx-libretro.
Read the section that covers the code you touch before touching it.

## Ground rules

- **C89 for new code.** A new source file is C89 that MSVC compiles:
  `/* */` comments, declarations at the top of a block.
- **No locks, no sleeps.** Threads hand work over through retro_atomic,
  SPSC rings and eventcount park/wake. No mutex, no spinning, no sleep
  or wall-clock poll: a thread waits on a real event.
- **Zero-copy.** Content is read in place where it already is - a
  mapping, a decoder's buffer - and lent rather than copied. Every copy
  on a data path is one to remove.
- **Nothing allocated during play.** No malloc, realloc or growth of a
  vector, map or pool once content runs: not per frame, not on a rollback
  or savestate, not on the first use of something. Storage is sized and
  made at load, on an option or resolution change, or on a video context
  reset, and reused (cleared, never freed) after that. The frame's thread
  does no file I/O; a save the player made goes to the memory card
  writer, into room reserved for it. `sh tools/allocwatch/run.sh` holds
  every renderer to this.
- **No pipeline built in a frame.** Pipelines, shaders and programs are
  built at the renderer's start or on an option change, never at a
  draw's first use. Vulkan's pipeline list is built before the first
  frame (`sh tools/vkhost/pipeline_warm.sh`); one no list has seen yet is
  the only exception, and goes on the list. OpenGL links none in a frame
  or a savestate (`sh tools/glhost/steady_state.sh`).
- **Nothing ends the process, nothing blocks.** No abort(), exit(),
  printf() or stdout/stderr in the core: a failure goes to log_cb and the
  core carries on (`python3 tools/no_abort/check.py`). retro_run never
  waits long, and SET_SYSTEM_AV_INFO, which can make the frontend
  reinitialise its drivers, is sent only between frames and only for what
  changed (SET_GEOMETRY when that is all).
- **Self-contained build.** The core builds from this tree with no
  system development packages; what it needs is in the tree.
- **Every fix ships with its test**, which fails on the broken code and
  passes on the fix.
- **Both toolchains.** A change is built on Linux and cross-compiled for
  Windows with mingw-w64 before it goes in.

## libretro-common: RetroArch first

`libretro-common/` is a copy of RetroArch's `libretro-common/`
(https://github.com/libretro/RetroArch), file for file. No file there is
ever edited in this core.

- **Upstream first.** Anything the core needs changed in libretro-common
  (a fix, a new function, a new mode of an existing one) is made in
  RetroArch's `libretro-common/` first, as a patch against RetroArch,
  with its test under `libretro-common/samples/`. Once RetroArch has it,
  the core takes it by a resync. A core adaptation that is not a
  libretro-common change goes in the core's own files.
- **A resync is a copy, never a merge.** Every file here that RetroArch
  has is replaced by RetroArch's, so a change made only here is deleted
  by the next resync. Before one, compare the two: anything this copy has
  that RetroArch's lacks goes upstream first.
- **Bring in what the new files need.** A synced file that now needs
  another (a new source, a new header) brings it along, and the new
  source is added to every build that lists its neighbour: the
  Makefiles, the Android and CMake builds, the test scripts.
- **Follow moved declarations.** Where a function moved to another
  header, every call site includes the new one. A clean build of the
  core has no implicit-declaration warning: GCC 14 makes it an error, and
  older compilers cut the returned pointer to an int.

## One renderer, several device layers

`rhi/rhi_lib_vulkan.c` is two things: a device layer (images, buffers,
command buffers, pipelines) and, between `RHI-SHARED-BEGIN` and
`RHI-SHARED-END`, the renderer drawn through it. The D3D12 and D3D11
backends run that same renderer over device layers of their own, so that
a fix or a feature lands in every one of them at once.

- **The shared renderer calls the device layer only.** No `vkXxx()` call
  and no reach into a device object's fields there: what it needs is
  asked of the device layer by a function (`sh tools/rhi_seam/check.sh`).
  Vulkan's enums and plain structs (`VkFormat`, `VkRect2D`, layouts,
  stages) are its vocabulary and stay; each device layer maps them.
- **A new device-layer function is added to every device layer.**
  `tools/rhi_seam/device_api.txt` lists what one must define;
  `sh tools/rhi_seam/api.sh` compiles the file the way another backend
  includes it (`RHI_DEVICE_LAYER_EXTERNAL`) and fails when the list moved.
  There are five: Vulkan's in that file, `rhi/rhi_lib_d3d12.c`,
  `rhi/rhi_lib_d3d11.c`, `rhi/rhi_lib_metal.c` (`rhi/METAL_BACKEND.md`) and,
  for the Nintendo Switch,
  `rhi/rhi_lib_deko3d.c` (`rhi/DEKO3D_BACKEND.md`), which is built in the
  place of Vulkan's and has its entry points' names. `api.sh` checks that
  one by its text; `DEKO3D_INCLUDE=<dir of deko3d.h>` has it compiled.
- **The glue is shared too.** The libretro glue at the end of that file
  (options, geometry, frames) is compiled again by `rhi/rhi_lib_d3d12.c`,
  `rhi/rhi_lib_d3d11.c` and `rhi/rhi_lib_metal.c`
  (`RHI_GLUE_PASS`) with its entry points renamed. A place in it that is
  Vulkan's own gets a guard and a hook the other backend defines
  (`rhi_external_*`), not a second copy of the glue. A new
  `rhi_vulkan_*` entry point: `python3 tools/rhi_seam/dispatch.py`
  regenerates `rhi/rhi_intf_d3d.h` and `rhi/rhi_intf_metal.h`, and
  `rhi/rhi_lib_d3d12.h`, `rhi/rhi_lib_d3d11.h` and `rhi/rhi_lib_metal.h`
  follow `rhi_lib_vulkan.h` (`api.sh` checks them).
- **A renderer change is run on both.** `sh tools/d3dhost/core.sh` builds
  the Windows core and compares its D3D12 and D3D11 frames with the Vulkan
  renderer's under wine; a new option or path the renderer gains gets a
  lane there. Wine on lavapipe is not Windows: nothing about D3D12 or D3D11 is
  called working until it has run on Windows hardware. `sh
  tools/dkhost/core.sh` does the same for deko3d on a model of it, and
  nothing about that is called working until it has run on a Switch. `sh
  tools/mtlhost/core.sh` does it for Metal on a stand-in, and nothing about
  that is called working until it has run on a Mac.

## D3D shaders: no HLSL

The D3D11 and D3D12 renderers run the Vulkan renderer's shaders. There is
no HLSL in this tree and no shader compiler in the core.

- **One source.** A shader is GLSL under `rhi/shaders_vulkan/`, prebuilt
  to SPIR-V. `sh rhi/shaders_d3d/rebuild_shaders_d3d.sh` makes the D3D
  ones from that SPIR-V: DXBC Shader Model 5.0 for D3D11
  (`tools/spirv_d3d/spirv_dxbc`, this tree's own translator) and DXIL for
  D3D12 (Mesa's `spirv2dxil`, a build tool only), packed into
  `rhi/shaders_d3d/prebuilt/`. Rebuild them whenever a Vulkan shader, or
  a program's vertex/fragment pairing in the renderer, changes;
  `sh tools/spirv_d3d/check.sh` fails on a stale pack. The deko3d ones
  come from it too: `sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh`,
  `sh tools/spirv_deko3d/check.sh`.
- **One register table.** A module's DXBC and DXIL bind by the same
  table (`rhi_d3d_shader_infos`): a storage image is a UAV in both, also
  one declared `readonly` (Mesa would make that a texture; its patch
  turns that off).
- **The same arithmetic.** The optimiser on the way to the D3D shaders
  must not rewrite float arithmetic (it would round differently from the
  Vulkan module): `spv_lower` marks it NoContraction before `spirv-opt`
  and `--loosen` unmarks it after. A sum of products that has to come
  out the same on every driver is declared `precise` in the GLSL;
  otherwise a driver may fuse it either way.
- **No specialization.** D3D has none: `spv_lower` turns every
  specialization constant, and NumWorkgroups, into a read of a constant
  buffer the renderer fills (`rhi/rhi_d3d_shaders.h`). A specialization
  constant may not size an array or a workgroup.
- **What D3D11 cannot say.** A shader that writes a multisampled storage
  image has no DXBC (the pack lists none for it); D3D12 has it only where
  the device supports writable MSAA textures. The renderers draw those
  passes another way.
- **A translator bug is fixed in the translator**, with the shader that
  showed it kept passing `sh tools/d3dhost/run.sh`; a shader is not
  rewritten around it.

## Metal

The Metal renderer (`rhi/METAL_BACKEND.md`) is C like the rest.

- **No Metal source.** No `.metal`, no `.m` or `.mm`, nothing given to
  Metal as text. A shader is the Vulkan renderer's GLSL; `sh
  rhi/shaders_metal/rebuild_shaders_metal.sh` makes the AIR from its SPIR-V
  whenever a Vulkan shader or `tools/spirv_air` changes, and `sh
  tools/spirv_air/check.sh` fails on a stale pack. AIR stays at the lowest
  version that says what is needed (1.8, Metal 1.1).
- **Messages are cast.** `objc_msgSend` is called as the function the
  method is, never as declared, and no message that returns a struct is
  sent. A selector newer than macOS 10.11 or iOS 9 is asked for first
  (`respondsToSelector:`). Every entry from the core has an autorelease
  pool around it.
- **No waiting.** No locks, sleeps or clocks. The CPU waits for the GPU in
  a readback and when the GPU is as many frames behind as there are frame
  contexts, nowhere else. Memory the CPU writes is used again when the
  command buffers that read it have completed.
- **Nothing made in play.** Pipeline states, textures and buffers are made
  when the renderer opens or an option changes. A new way to draw is added
  to what `renderer_prepare` lists; the lanes fail on one made at a draw.
- **Tile GPUs.** A pass loads and stores only what is needed, and is not
  split without need.
- **The stand-in follows Metal, not the core.** When a lane fails on one of
  `tools/mtlhost/mtlsim.c`'s rules, the core is wrong unless Metal's
  documentation says otherwise. A message the layer newly sends gets a
  method there, with what Metal asks of it.

## Patch Manager

`patch_manager/` holds built-in enhancement patches for single games.
Each is a core option in the Patch Manager category, which is among the
options only while a disc that has patches is loaded.

- **Nothing kept outside the emulated machine.** A patch is words in the
  game's memory. Every frame `patch_manager_frame()` reads that memory and
  brings it to the option: a reset, a savestate from another setting and
  the option changed mid-game are one case.
- **Single words.** A write replaces one word of the game's code and
  stands alone, whatever the processor is doing; it is made only while
  every word the patch replaces is the game's own. Code of a patch's own
  is written before the words that lead into it, and stays there when
  the patch goes off.
- **Patch memory for a patch's code and state.** While a disc with
  patches is loaded the core maps 1 MiB of its own at physical
  `0x00800000` (`PATCH_MANAGER_MEM_BASE`/`_SIZE`; `0x80800000` cached,
  `0xA0800000` uncached), just past the mirrors of the console's 2 MiB.
  No game writes there, so nothing the game does can touch what is
  there. A few of the game's loads do land there (FF7's kernel loads the
  byte at `0x00807568`). A console answers those with 0 at no cost. The
  core charges them no time, but they read what is there, so **a patch
  keeps every byte the game is known to load there at 0**:
  `PATCH_MANAGER_MEM_GAME_LOAD` lists them, the lane checks every patch's
  code against the list, and a patch's gate checks what its code writes
  at run time. With a new game, trace its loads into the window over
  its scenes and add any address the trace finds. It is read, written and executed like RAM (interpreter and
  lightrec, code there invalidated when written), GPU and
  ordering-table DMA reach it, and savestates keep it (optional
  sections; a state from before it loads with it cleared, and the core
  writes the code again at the next frame). Without such a disc it is
  not there and the bus is as on a console. New patches put their code,
  their state and every pool or buffer of theirs here, and patch the
  game's memory only at the words in `writes`: a `jal` from the game's
  code at `0x800xxxxx` reaches `0x808xxxxx` in one word. Patches written
  before it keep their code in game memory the game never uses: never
  means from power on, outside what the executable clears as it starts
  (its header and start-up code say how far); the core writes code that
  was cleared again, but only at the next frame.
- **Code added to a patch from before patch memory goes there too.** The
  patch's first code stays where it lies, with what it keeps, and the
  new code is its second stretch (`code2`) in patch memory, with state
  of its own beside it: a word of the game's that led into the first is
  led into the second, also in a savestate from the version before,
  and what the processor was doing in the first is left to finish.
- **A new version of a patch's code gets a new address.** A savestate is
  nearly always taken with the processor inside that code, waiting for
  the vertical blank, so code is never changed where it lies. Change the
  code, move it (its linker script), and add the address it had to the
  patch's `old_code_addresses`: the words that led into the old code are
  pointed at the new, and the old is left to finish. Entry points keep
  their order; new ones go at the end.
- **What more than one patch wants: shared sets.** A set
  (`patch_manager_shared_t`) listed by several patches of a game is there
  once while any of them is on, and gone when none is. Each game's waits
  are one, listed by "Code Optimizations" (on by default:
  `default_value`) and by FPS Unlock.
- **Waits are passed by the interpreter, not patched.** A loop of the
  game's that only waits (reads a word of memory until an interrupt
  changes it, counting its turns down to a give-up) is listed as a
  `patch_manager_loop_t`: where a turn begins and the code from there,
  nothing else. No word of the game is written for it and no code is
  added to it: a call or a jump put into such a loop changes how long a
  turn takes, so the loop sees what it waits for at another moment than
  it would have, and the sound and everything after it shift. The
  interpreter (`cpu.c`, "Polling loops") watches a listed loop run,
  works out from two turns what a turn does, and passes the turns that
  follow, events included, leaving every word of the console's state as
  running them would: with the patch on, pictures, sound, memory and
  savestates are those of the patch off, byte for byte, and the lane's
  `wait` test holds it to that. A loop it cannot foretell (one that reads
  a device's register, multiplies, or changes its path or its time from
  turn to turn) it leaves running as ever, so listing one does no harm;
  loops that read the GPU or a timer were tried and cost more to watch
  than passing them up to the next event saves. Nothing is gained under
  the dynarec, which does not use the list. Its hooks are in the run loop
  for discs with patches alone (`cpu_run.h`, `CPU_RUN_FREE`).
- **The game's own pace.** A patch that shows more pictures runs the
  console's vertical blank faster (`fields`) and has the game draw at
  each one; what the game counts, decides and reads from the pad happens
  as often as it did. A rate is a multiple of the console's own (59.83
  and 119.65 for a progressive picture), which keeps the game's speed,
  or with `millihertz` an exact one (60, 119.88, 120) for a display that
  runs at it, the game a few tenths of a percent faster; the core
  reports the rate it runs, and makes an exact one again when the
  console's own changes with interlacing. The clocks such a patch needs
  are floors under the user's own options (`cpu_percent`, `gpu_shift`).
  The rate and the floors count only while the patch is in the game's
  memory: until then, the BIOS's start and the game's loader among it,
  the console runs as its own.
- **The console's own time.** A patch with `PATCH_MANAGER_STOCK_TIME`
  leaves the game its console: the vertical blank's interrupt, the root
  counters' blanks and dot clock and GPUSTAT's line and field bits come
  from a second count of lines and fields on the console's GPU clock
  (gpu.c "The console's own time"; `gpu_update.h` is the GPU's update,
  made twice so the console's own has none of it), every device runs at
  the console's
  speed, and only the GPU's scan, whose vertical blank ends a
  `retro_run`, runs at the setting's rate. The scan's line ends are
  events the console does not have, so nothing a program can see moves
  at them: the console's lines, the drawing time and the commands
  waiting for it are brought on only at the console's own events
  (`gpu_stock.left`), and a dynarec does not look for interrupts where
  it stopped for the scan alone (`PSX_ScanStop`). What asks the GPU
  to be up to date between them (the DMA) gets the console's side too.
  A run of the console ends at its own frame's end, with every device
  brought to the processor's time: with the console's time kept that
  moment is found on the console's own lines and done from the
  processor's loop (`PSX_StockFrameEnd`), and the end of a `retro_run`,
  which is the scan's, leaves the DMA's channels where they were
  (`DMA_UpdateLanes`). The scan's rate is
  a whole ratio of pictures to the console's fields (`presents`,
  `present_fields`; 3 in 2 for 90). The
  frontend is told the setting's rate and the sample rate that plays the
  console's time at it (`rhi_common_get_sample_rate`). New patches take
  this flag; without it the setting's rate is the game's vertical blank,
  which the earlier patches' code is written for. A PAL console has its
  own settings (`values_pal`: 50, 75, 100). The lane's `stock` mode holds
  the core to it with a patch of no game (the serials `SLUS-Z000Z` and
  `SLES-Z000Z`, which no disc has), on both CPU cores.
- **Pictures of a patch's own, presented by the core.** A patch that
  keeps the console's time shows more pictures than the game draws by
  having the game's own routines draw them in a free section and the
  core show them (`PATCH_MANAGER_PICTURE_PORT`, gpu.c "Pictures a patch
  has the core present"): SAVE keeps a rectangle of VRAM aside, the free
  lane draws there through the normal path, SHOW copies it into a slot at
  the renderer's resolution, puts VRAM back and schedules the slot for a
  present. Whatever else the free lane writes meanwhile is kept aside and
  put back too, so VRAM, the GPU's state and the game's drawing time are
  those of a run without the pictures. The scan takes a line from the
  slot scheduled for the present it is scanning out, the slot's first
  pixel at the display's, and such a present is a new picture for a
  frontend that repeats frames. The slots are in savestates (`PMPIC`, and
  `PMPICD` with their pixels at the console's resolution where another
  run of the core may load the state); a picture a load cannot bring back
  shows the one shown last. Only a state the frontend keeps for this
  instance (run-ahead's, the managed ones) carries the pool's numbers,
  which are this run's own; any other carries none, and a load in the
  same run finds its pictures again by the slots' places (`pm_pic_kept`).
  A netplay state carries no pixels either, so `PMPIC` is the console's
  alone and the same bytes on every peer, whatever its renderer. The copies are records of the GPU thread's
  ring: the emulation thread waits for none. With the software renderer
  the picture is drawn in an overlay instead (gpu_raster.h, "The picture
  overlay": the same drawing with ov_view set, VRAM's tiles taken into the
  overlay on first write unless a fill covers them, reads seeing the
  overlay where it was written): VRAM is never written, nothing is put
  back, and SHOW takes the rectangle into its slot once. The drawing
  checks ov_view once per texture cache line, CLUT load or row, never per
  pixel; there is no second compilation of the rasterizer. The hardware
  renderers keep
  the pictures themselves (`rhi_intf_slot_*`): what the drawing writes is
  kept aside and put back by GPU copies, in the renderer's VRAM and, with
  the Software Framebuffer, in the core's too; OpenGL keeps a picture as
  a texture the output pass samples, Vulkan as the image its own scan-out
  makes of it, which the frame hands to the frontend. A picture may have
  fewer rows than the display: the rest are VRAM's as they are at the
  present, on every renderer. Their savestates
  have the slots without pixels. `tools/patch_manager/run.sh` (`picture`)
  holds the core to all of it, `tools/patch_manager/picture_hw.sh` the
  hardware renderers through glhost and vkhost.
- **A patch's hooks replace only the game's control transfers.** A write
  that leads into a patch's code puts its jump where the game has a `jal`,
  `j` or `jr`: the game's word runs in the console's time either way, and
  the patch's code, which takes none, does what follows. An ordinary
  instruction replaced by a jump is one the console no longer runs, and its
  time is lost from the game's. An interrupt taken at a hook's word sees
  the game's own word there (`patch_manager_game_word`), and none is taken
  in the patch's code before time passes in it: it is taken at the game's
  instruction after it, on both CPU cores.
- **A patch's own work takes none of the console's time.** Its code is a
  free range of the CPU (`patch_manager_free_ranges`, `CPU_SetFreeRanges`:
  run on the interpreter and on lightrec with no cycles, its fetches not
  through the cache, the pipeline put back), and work it does by calling
  the game's routines goes in a free section: a write of 1 to
  `PATCH_MANAGER_FREE_PORT` opens one, 0 closes it, 2 opens one that at
  its close puts the console's RAM, the scratchpad and the GTE back as
  they were (the interpreter keeps a page as the section first writes
  it; recompiled code writes unseen, so there all of the RAM is kept and
  compared). In a
  section the clock stands still, no interrupt is taken (one that comes
  is taken at the close), and the GPU and DMA channels 2 and 6 do its
  work at once on a lane of their own (gpu.c "Free GPU work", dma.c "Free
  DMA"), so the game's drawing, transfers and interrupts go on as if it
  had not been done; free code sees them idle. What free code reads of
  a device it reads at its own time, which stands still: so much before
  it as the bus adds on the way to the device (`PSX_ReadCost`, which
  follows `PSX_MemRead8` to `32`), so that no device is brought past the
  time the processor goes on from. Nothing in a section may
  wait for an interrupt. All of it exists only with a disc that has
  patches, and is chosen once as such a disc is loaded
  (`CPU_SetKeepRAM`): the run loops (`cpu_run.h` and `cpu_lightrec.h`,
  each made twice), the entries the bus and the events reach the GPU and
  the DMA by (pointers: `GPU_SetFreeCapable`, `DMA_SetFreeCapable`) and
  lightrec's block entry and interpreter (`lightrec_set_free_ranges`).
  Without one the console's own paths run with no test for any of it, and
  the core is upstream's bit for bit, its states too: a new check for free
  code goes in the paths chosen, never in the console's own.
  `tools/patch_manager/run.sh` (`free`) holds the core to this on both
  CPU cores, a state saved in an open section and loaded by the other
  among it.
- **Guest code is built into a header.** A patch's code is C and assembly
  under `patch_manager/<serial>/`, built for the R3000 by its `build.sh`
  into a header kept in the tree; the core's build needs no cross
  compiler. A game with several versions keeps them in one directory
  named for the game (Ridge Racer's in `patch_manager/rr/`).

## Tests

- `sh tools/chd/run.sh` - the CHD reader against every codec. Needs
  `chdman` and `python3`.
- `sh tools/readahead/run.sh` - the mapped read-ahead.
- `sh tools/vcd/build.sh cdstream_map_test -fsanitize=address,undefined`,
  then `/tmp/cdstream_map_test <file>` - a mapped cdstream's borrowed
  buffer, built with the mapping on.
- `sh tools/ttio/run.sh` and `sh tools/tt_replace/run.sh` - texture
  replacement I/O.
- `sh tools/d3d9_asm/check.sh` - the Direct3D 9 shader table is what its
  assembly sources assemble to (after a change to `rhi/shaders_d3d9`: `sh
  tools/d3d9_asm/build.sh`).
- `sh tools/rhi_coherence/snapshot_lanes.sh` - the kept copy a pass
  samples rendered textures from, on Vulkan made to use it
  (`BEETLE_RHI_NO_TARGET_SAMPLE`) against Vulkan sampling the framebuffer.
  Needs a built core.
- `sh tools/rhi_coherence/rollback_lanes.sh` - no stale VRAM in a state,
  on Vulkan and OpenGL without the Software Framebuffer: one a frame with
  rollback, and ones kept as rewind keeps them, whose VRAM is asked for at
  the end of the frame before. Needs a built core.
- `sh tools/rhi_coherence/keep_lanes.sh` - the picture a frame presents
  is kept while VRAM is written outside the display area and made again
  when it is written inside, by each way of writing it, on Vulkan. Needs
  a built core.
- `sh tools/rhi_coherence/texel_edge_lanes.sh` - the VRAM words a draw
  is taken to sample are the ones it samples: a texture ending in VRAM's
  last column does not end the pass drawing column 0, and a column drawn
  to and sampled in one frame does. Needs a built core.
- `sh tools/rhi_coherence/msaa_draw_lanes.sh` - the multisampled
  framebuffer's fills and copies drawn (`BEETLE_RHI_NO_MSAA_STORE`)
  against dispatched, on Vulkan. Needs a built core.
- `sh tools/lightrec/random.sh [core] [first seed] [seeds]` - random
  programs give the same sum in lightrec's interpreter and its compiled
  code as in Beetle's interpreter, on the console and with a disc that has
  patches (patch memory, free sections). After a change to `deps/lightrec`, give
  it a few hundred seeds no one has used. Needs a built core.
- `sh tools/lightrec/model.sh [core] [first seed] [last seed]` - random
  opcodes against a model of the processor in the generator, in all three
  CPU modes, with registers read right after a load to them. Needs a built
  core.
- `sh tools/lightrec/events.sh` - interrupts come at their own time though
  the processor does not stop for the events before them; the sums are
  pinned. Needs a built core.
- `sh tools/lightrec/irq.sh [core]` - an interrupt that waits for a DMA to
  let the processor go on, one at a frame's end, and one a register write
  has put before the processor's next stop are each taken at once.
- `sh tools/lightrec/link.sh` - code written over is not run once more by
  a block that jumps there directly, and stores beside code leave it; the
  sum is pinned. Needs a built core.
- `sh tools/lightrec/elsewhere.sh` - jumps to where there is no memory, and
  what is no instruction, are the same exceptions on every processor, and the
  dynarec goes on after them.
- `sh tools/lightrec/traps.sh` - a jump to an address between two words, and
  an instruction in a delay slot that traps, are the same exceptions on every
  processor, and the handler finds every register as the program left it.
- `sh tools/lightrec/timers.sh` - random use of the root counters, every mode
  and targets near and far, reads the same as with each counted a little at a
  time, at two CPU clocks.
- `sh tools/lightrec/upload.sh` - pictures and commands DMA sends to the GPU
  and words to and from the MDEC take the time, and leave what, they do word
  by word, and a block with more branches than the compiler takes in one
  still runs; and code a DMA reads out of VRAM over other code is the code run.
- `sh tools/lightrec/table.sh` - ordering tables DMA clears and lists of
  mostly empty packets it sends take the time, and leave what, they do word
  by word; the sums are pinned. Needs a built core.
- `sh tools/lightrec/slot.sh [core]` - a load, or a move from the GTE, in a
  branch's delay slot, and every pair of opcodes after it: the same in
  lightrec as in Beetle's interpreter. Needs a built core.
- `sh tools/lightrec/wait.sh` - a loop that only waits ends at the very
  turn it would have, though compiled code passes most of its turns; the
  sums are pinned. Needs a built core.
- `sh tools/spu_rows/run.sh [core] [first seed] [seeds]` - random use of
  the SPU sounds the same with its samples run some at a time and voice by
  voice as with each run when it is due. Needs a built core.
- `sh tools/lightrec/lines.sh` - the display's lines, and the GPU's
  interrupt, are seen at their own time though the processor does not stop
  where a line ends that it sees nothing of, by a program that looks for
  interrupts and by one that takes them; the sums are pinned. Needs a
  built core.
- `sh tools/lightrec/giveup.sh` - lightrec gives up in the middle of a
  frame, and the interpreter ends it. Needs a built core.
- `sh tools/pgxp_color/run.sh` - PGXP colour transport, GTE projection
  and FIFO order, managed savestates, and the game database checks.
- `sh tools/glhost/ring_lanes.sh` - OpenGL's vertices, indices and
  uploads, in buffers mapped once: nothing the GPU may still read is
  written over, and the pictures are those of a map for each draw. No
  draw has its target bound to a unit its program samples. Needs a built core.
- `sh tools/glhost/lifetime_lanes.sh` and
  `sh tools/glhost/pgxp_rollback_lanes.sh` - managed rollback on OpenGL,
  Software and (with PGXP) Vulkan against uninterrupted play. Need a built
  core.
- `sh tools/pgxp_depth/lanes.sh` - the PGXP Depth Buffer on OpenGL and
  Vulkan: depth tested against painter order, Vulkan's depth group
  carried across a feedback split with no validation message, the GPU
  thread and rollback drawing the same. Needs a built core.
- `sh tools/glhost/sw_vram_verify.sh` - the Software renderer's VRAM
  captures against VRAM on every page they skip; a new path that writes
  `GPU.vram` must mark its rows (`sw_vram_note` in gpu.c) or this fails.
- `sh tools/gte_state/run.sh` - the GTE data registers across state loads,
  resets, CPU mode switches and reloads. Needs a built core.
- `sh tools/gpu_span/run.sh` - the software rasterizer's textured spans against
  VRAM and frame hashes pinned from the scalar renderer, at 1x to 16x and
  interlaced, with the same emulated GPU timing at each, and triangles
  through the GTE, affine and with PGXP's perspective-correct texturing,
  sprites with the time they take, lists of commands of every kind, and one
  of copies, uploads and lines, with DMA reads of VRAM (`moves`), and one of
  quads a texel a pixel (`along`). Needs
  a built core; runs an ARM build under qemu too, and an x86 one as on a
  processor without AVX2 (`RUN="qemu-x86_64 -cpu Nehalem"`).
- `sh tools/glhost/timing_lanes.sh` - the emulated GPU's time is the same on
  every renderer, and with a savestate loaded at every frame. Needs a
  `HAVE_HW=1` core.
- `sh tools/gpu_texel_time/run.sh` - the texture cache's timing along a
  triangle's rows against a look at every texel. Needs no core.
- `sh tools/gpu_thread/run.sh` - the GPU thread against the inline
  renderer: VRAM, pictures, GPUREAD and emulated GPU timing with the thread
  off, on and switched mid-run, at 1x, 2x and 4x, with PGXP and the "Off"
  deinterlacer. Needs a built core; build the core and the host with
  `-fsanitize=thread` (`CC="cc -fsanitize=thread"`) to check the drains.
- `sh tools/spu_silent/run.sh` - the SPU with the silent-voice skip on
  and off under reverb and a state load, against pinned sound hashes.
  Needs a built core.
- `sh tools/gpu_thread/merge_lanes.sh` - the band lanes' texture cache
  merge against the GPU thread off, with bottom-up triangle halves and
  stale cache lines, also across savestates and managed rollback. Needs a
  HAVE_HW=1 build.
- `sh tools/gpu_thread/wakes.sh` - how often the emulation thread wakes
  the GPU thread (a system call each). Needs a built core and strace.
- `sh tools/memcard_rollback/run.sh` - under Run-Ahead and Preemptive
  Frames a card the game writes reaches its file during play, two seconds
  of kept frames after the write, and is not written again unchanged.
  Needs a built core.
- `sh tools/state_size/run.sh` - the size a frontend is given for savestates
  holds every state of the game, whatever is switched on later, and little
  more. What a state may have now and then has to count while `sm->sizing`.
  Needs a built core.
- `sh tools/hidden_frames/run.sh` - with Frame Duping on, a change to the
  display made in a frame the frontend hides (Run-Ahead, Preemptive
  Frames) still reaches the screen. Needs a built core.
- `sh tools/vkhost/runahead_lanes.sh` - Run-Ahead on the Vulkan renderer:
  frames run with video off draw no picture, and the frames shown are
  those of a frontend that reports video on throughout. Needs a HAVE_HW=1
  build and a Vulkan device (lavapipe works).
- `sh tools/vkhost/war_lanes.sh` - write-after-read on the scaled
  framebuffer: no sprite reads a block drawn after it, at 1x and 4x; at
  4x a read the pass leaves alone copies no image, and a sprite over its
  own texels reads a snapshot. Needs a HAVE_HW=1 build and a Vulkan
  device (lavapipe works).
- `sh tools/vkhost/sync_lanes.sh` - the Vulkan renderer under the
  layer's synchronization validation: every semi-transparency mode and
  mask setting, with MSAA, supersampling, HDR and the PGXP depth buffer.
  Needs a HAVE_HW=1 build and a Vulkan device (lavapipe works).
- `sh tools/allocwatch/run.sh` - nothing allocated during play: every
  renderer, the dynarec and its threads, the GPU thread, PGXP and a
  rollback every frame, under an allocation shim. Needs a
  `make HAVE_HW=1 EXTRA_FLAGS=-g` build and a Vulkan device (lavapipe
  works); Linux only.
- `sh tools/mcasync/run.sh` - the memory card writer under TSan and ASan,
  including that a save allocates nothing.
- `sh tools/vkhost/lifetime_lanes.sh` - managed savestates on the Vulkan
  renderer: a rollback every frame with the frontend's lifetime callbacks
  gives the frames of a run without one, at 1x to 4x, with the Software
  Framebuffer, adaptive smoothing and HDR; managed saves read no VRAM back
  with the Software Framebuffer off, and a state released before its load
  is refused when it needs its snapshot. Needs a HAVE_HW=1 build and a
  Vulkan device (lavapipe works).
- `sh tools/patch_manager/run.sh` - the Patch Manager: `patch_manager.c`
  against a console's memory made in the test, and the built core with a
  generated disc of each serial that has patches - its options, the frame
  rate and sound of each setting, the words going in and out as the
  option changes; and patch memory with the interpreter and lightrec
  (`pmem_test.S`): there only with such a disc, called into from RAM
  and back, written and changed by guest code, reached by DMA, kept by
  savestates; and the CPU clock option (`clock`): above 100% a frame
  holds the console's sound (the devices keep the console's time) and an
  overclocked run goes on from a savestate as it went on. Needs a built
  core.
