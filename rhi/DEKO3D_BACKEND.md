# deko3d backend (Nintendo Switch homebrew)

Status: nothing of this has run on a Switch. The renderer is complete as
far as can be told without one: every call the shared renderer makes has a
deko3d answer, the core builds for the Switch with devkitPro's toolchain,
and on a PC it draws Vulkan's pictures through a model of deko3d. What
that does and does not show is under "What has been checked".

`rhi/rhi_lib_deko3d.c` is a third device layer under the renderer of
`rhi/rhi_lib_vulkan.c`, after those for D3D12 and D3D11
(`rhi/D3D_BACKENDS.md` explains the seam). Unlike those it is built in the
place of the Vulkan layer, not beside it: there is no Vulkan where deko3d
is. It exports the `rhi_vulkan_*` entry points under their own names, so
nothing is dispatched, and `rhi_type` is `RHI_VULKAN`.

## Building

    make platform=libnx          # DEVKITPRO set: devkitA64, libnx, deko3d

makes `mednafen_psx_hw_libretro_libnx.a` for a frontend to link with, and

    make platform=libounce       # the Switch 2: devkitA64, libounce, drako3d

makes `mednafen_psx_hw_libretro_libounce.nro`, a module it loads, with the
same renderer on drako3d and its own shaders. The core uses the frontend's
copy of the library, by weak references (`rhi/rhi_deko3d_library.h`): in a
frontend without deko3d it links all the same and runs the software
renderer. `HAVE_DEKO3D=1` is on in both and off everywhere else; no other
build changes. The hardware renderer is the only one next to Software
(no OpenGL), Lightrec is off (its code memory needs libnx's jit calls),
and the Renderer option says "Hardware (deko3d)". The frontend has to have
RetroArch's deko3d video driver with version 1 of `libretro_deko3d.h`.
There is no temporal upscaler and no HDR output: that driver has neither.

## How it maps

- **Origin.** The frontend's device has its origin upper left: row 0 of a
  target is clip space's y = 1. Every list turns y over with the viewport
  swizzle, so row 0 is y = -1 as in Vulkan, `gl_FragCoord` counts from it,
  and frames are handed over top row first (`bottom_left_origin` false).
  The Switch 2 (drako3d) has the same origin.
- **Provoking vertex** first, as Vulkan's. deko3d's default is the last,
  which also moves the point interpolation starts from: texels on an edge
  came out as their neighbours.
- **Shaders.** `rhi/shaders_deko3d/prebuilt/` has every module of the
  Vulkan renderer as DKSH, made from its SPIR-V: `spv_lower` (the D3D
  tool: specialization constants from a uniform buffer, input attachments
  as textures), `tools/spirv_deko3d/spv_deko3d` (deko3d's binding slots,
  push constants as a uniform buffer), spirv-cross to GLSL, devkitPro's
  uam. One zstd frame, 0.7 MB of text. Rebuild:
  `sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh`; check that it is
  current: `sh tools/spirv_deko3d/check.sh`. The Switch 2's GPU has another
  instruction set: `drako3d_shaders.h` and `drako3d_pack.inc` are what uam2
  makes of the same GLSL (`UAM2=<path>` for the rebuild). The Vulkan and D3D packs and
  their inputs are untouched.
- **No pipelines.** DKSH is the GPU's own code and state is set by
  commands, so nothing is compiled, cached or warmed up. A list remembers
  what it has set and sets only what differs.
- **Memory.** Images, buffers and readback buffers are pieces of a few
  large blocks (`rhi_deko3d_memory_take`); a piece above half a block gets
  one of its own, given back with it. The memory is allocated here and
  handed to deko3d, whose own allocation ends the program when it fails.
  The CPU and the GPU share it: what a buffer starts with is written in
  place, and a texture made from a buffer is copied by the GPU from there.
- **Descriptors.** One set of 8192 images and the eight samplers, bound
  once a list. A view has its place in it for life; a draw binds handles.
- **Frames.** Three frame contexts, each with 8 MB for vertices,
  constants and command words, more made when a frame needs it and kept.
  What is let go of waits for its context to come round. The CPU waits for
  the GPU there and in a readback, nowhere else.
- **Submits.** Each is flushed on its own with a fence behind it: deko3d
  empties the GPU's caches between flushes, which is what shows the GPU
  what the CPU has written since. The fence is the 3D engine's, which does
  not wait for the copy and 2D engines, so a list that copied anything
  since its last full barrier ends in one.
- **Long lists.** `dkCmdBufClear` loses all but the last kilobyte of the
  memory deko3d keeps a list's pieces in (0.5.0's `dk_cmdbuf.cpp`), and a
  full barrier takes two pieces of the 62 it has room for. A list with more
  goes on in a spare command buffer, and its parts are submitted in turn.
- **Barriers.** Vulkan's are translated by their stages: drawing to
  drawing is `DkBarrier_Fragments`, compute `DkBarrier_Primitives`, copies
  `DkBarrier_Full`, each with the image cache. One is left out when no work
  was recorded since the last like it. What Vulkan's render passes do by
  themselves, the layer does from what last wrote and read each image.
- **Feedback.** A draw that blends in its shader reads the target itself,
  behind a fragment barrier: no copy, where the D3D layers make one a
  draw. So does a draw that textures from what was drawn.
- **Multisampling.** 2 and 4 samples. The passes that store to a
  multisampled image are drawn, as on D3D, though the hardware can store:
  those draws are the tested path. deko3d's image copy takes no account of
  samples, so a multisampled image is copied through a second `DkImage` of
  the same memory with a texel for each sample. 8 samples are not offered:
  the 2D engine, which resolves, averages four of them.
- **A fault of deko3d's.** `dkCmdBufBindBlendStates` gives the GPU the
  colour's destination factor for the alpha too (0.5.0's
  `gpu_3d_state.cpp`; devkitPro's released library does not read that field
  either). The renderer keeps the mask bit in the alpha and blends it
  apart, so the layer writes that one register again with
  `dkCmdBufReplayCmds`. drako3d has it right, and is left to it.

## What has been checked

- The layer compiles without a warning with devkitA64 15.2 against
  devkitPro's libnx and deko3d headers, as does all of `platform=libnx`;
  every deko3d function it calls is in the released library.
- Every shader compiles with uam. `tools/spirv_deko3d/build_uam.sh`
  corrects one line of it: uam (devkitPro's 1.1.0 too) reads memory it
  never set when it picks the stall count of a block's last instruction,
  so the same shader could come out with one cycle less than uam's own
  rule asks for. Otherwise devkitPro's binary makes the same code.
- `sh tools/dkhost/core.sh`: the core on a model of deko3d that draws with
  OpenGL (`tools/dkhost/dk_model.c`), against the Vulkan renderer: the
  same pictures at 1x, 2x and 4x, every way to blend and mask, the
  filters, the composite cable, PGXP and its depth buffer, 4x MSAA,
  replaced textures, run-ahead, a context lost in mid-run, and the same
  VRAM read back (one lane is let off a single pixel by 1 of 255). The
  model runs the GPU's work as late as the API allows, and counts missing
  barriers, memory, descriptors and command memory changed too early, and
  breaches of the frontend's interface. It runs the GLSL uam was given,
  not uam's code.
- `sh tools/dkhost/nullgpu.sh`: the core on the real deko3d library, its
  debug build, over a stand-in for libnx with no GPU: none of deko3d's own
  checks objects, and every address in the command words is mapped memory.

## Not known, or not done

- Anything a Tegra X1 does: the pictures, the speed, whether the barriers
  are enough or too many. The first run on a Switch is the real test.
- uam makes integer divisions by a number not known at compile time in
  floating point. The renderer's divide by the internal scale, a power of
  two, which is exact; the cable shaders' only bound a loop that has a tap
  to spare on both sides; a replaced texture's size over the size it
  replaces is exact when it is a power of two.
- 2x MSAA and uploads of block-compressed textures: only deko3d's checks
  have seen the first, only the compiler the second.
- Culling: the renderer draws with it off, so the winding is untested.
- Images are made without `DkImageFlags_HwCompression`, which could save
  bandwidth, and the tiled cache is left as deko3d sets it.
- Neither console's build has been linked with its SDK or run there.
