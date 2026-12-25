# Metal backend (macOS, iOS, tvOS)

Status: nothing of this has run on a Mac, an iPhone or an Apple TV yet.
On Linux it draws Vulkan's pictures on a stand-in for Metal that runs the
same shader bytes in software. What that shows and what it cannot is under
"What has been checked".

`rhi/rhi_lib_metal.c` is a device layer under the renderer of
`rhi/rhi_lib_vulkan.c`, beside those for D3D12, D3D11 and deko3d
(`rhi/D3D_BACKENDS.md` explains the seam). It is C, like the rest: Metal is
reached through the Objective-C runtime (`objc_msgSend` cast to what the
method is), and there is no Objective-C, no Metal source and no `.metal`
file here.

## Building

`HAVE_METAL` is on by default with `HAVE_HW=1` for `platform=osx`,
`ios-arm64` and `tvos-arm64`; `HAVE_METAL=0` leaves it out. The core links
libobjc and not Metal: the device is the frontend's
(`libretro_metal.h`, version 1).

- `HAVE_HW=1`: Vulkan, OpenGL and Metal in one core. The Renderer option
  gains "Hardware (Metal)", and Auto takes it when the frontend says it
  prefers `RETRO_HW_CONTEXT_METAL`. A frontend that refuses the context, or
  a device that fails to open, leaves the Software renderer.
- `HAVE_METAL=1` without `HAVE_HW`: Metal is the only hardware renderer
  (`RHI_METAL_ALONE`).
- Elsewhere nothing of it is built.

`METAL_HEADERS=<dir>` compiles it against other runtime headers; that is
how `tools/mtlhost` builds it on Linux.

## How it maps

- **Shaders.** `rhi/shaders_metal/prebuilt/` has the modules of the Vulkan
  renderer as AIR 1.8 (Metal 1.1, macOS 10.11, iOS 9), made from their
  SPIR-V: `spv_lower` (the D3D tool: specialization constants from a
  uniform buffer, input attachments as textures), then
  `tools/spirv_air/gen_air.py` (LLVM IR, and with LLVM 3.5's `opt` the
  bitcode of that version, which is what Metal reads from everyone). One
  library a function, macOS' and iOS' beside each other, in one zstd frame
  of 0.46 MB. Rebuild: `sh rhi/shaders_metal/rebuild_shaders_metal.sh`;
  check: `sh tools/spirv_air/check.sh`.
- **What is left out.** Twelve compute shaders store to a multisampled image,
  which Metal has not. What they do is drawn, as on D3D11.
- **Arithmetic** is not marked fast: a sum has to come out as it does on
  Vulkan, or a texel at an edge is its neighbour.
- **A discarded pixel goes on** where a later sample needs a derivative
  (`discards_go_on` in gen_air.py): a pixel's mip level comes from its
  neighbours, and one that returned early has no coordinates to give.
- **Origin.** Clip space's y is turned over in the vertex functions; row 0
  is Vulkan's row 0 and frames are handed over top row first.
- **Slots.** Constant buffers 0-15 (specialization 2, push constants 3),
  storage buffers 16-19, texel buffers (plain device buffers) 20-23, vertex
  buffers 26-29; sampled textures 0-15, written ones 16-19, storage images
  that are read 20-23. `rhi/rhi_metal_shaders.h` has them.
- **Passes** are opened by their first draw and closed when work of another
  kind comes. Nothing is loaded that is overwritten, and depth nobody needs
  after the pass is not stored. Part of an attachment is cleared by a draw
  (`fill.frag`), a whole one by the pass.
- **No input that is an output.** Metal 1.1 lets no draw read what it draws
  into and no dispatch read what it writes. A draw that blends in its
  shader reads a copy: the pass is closed, the rectangle the draw can touch
  is copied, the pass goes on. A dispatch reads a copy likewise. VRAM copied
  over itself goes in pieces in the console's order
  (`device_can_load_own_stores`, `renderer_blit_ordered`).
- **No barriers.** Metal orders the passes of a queue by what they read and
  write.
- **Pipeline states** are made on up to four threads when the renderer
  opens, from the list `renderer_prepare` gives. The first draw that needs
  one waits for them, and none is made in play; one that is says so in the
  log.
- **Frames.** Four frame contexts, each with 8 MB of shared memory for
  vertices, indices and constants. A context's memory is written again only
  when the command buffers that read it have completed. The CPU waits there
  (the GPU is four frames behind) and in a readback, nowhere else. There are
  no locks, and all is recorded on the thread of `retro_run`.
- **Handing over.** The frame is rendered on the frontend's queue and
  committed before `video_refresh`; `set_texture` gives its texture as it is.

## Limits

- No temporal upscaler, which needs a Vulkan or D3D12 library.
- Blending in the shader copies. Apple's own GPUs could read the
  attachment instead (framebuffer fetch: every iOS device, and macOS from
  Metal 2.3), which would save the copy and the split pass there.
- MSAA as far as the device says (`supportsTextureSampleCount:`): 8x is
  not on every GPU.

## What has been checked

- `sh tools/mtlhost/core.sh` runs the core on the stand-in
  (`tools/mtlhost/mtlsim.c`; the rules it holds the core to are in it and in
  `mtlsim.h`) and on Vulkan (lavapipe): the same content with the same
  options must give the same picture, or VRAM read back. All lanes are the
  same to the bit but adaptive smoothing (2 of 255), the composite cable (2
  pixels, 1 of 255), and HDR (1 of 1023). It fails too when a rule is broken, an object is not
  given back or a pipeline state is made in play. It runs with the GPU up to
  eight command buffers behind, as macOS 10.11, with the context lost, and
  with run-ahead; `MTLHOST_SAN=1` under ASan and UBSan.
- The stand-in runs the AIR that ships, taken apart from its containers and
  compiled for the PC by `tools/mtlhost/air_native.py`. So the arithmetic is
  checked, and the interface between functions and layer. Whether Apple's
  compiler accepts these bytes, and what it makes of them, is not.
- `sh tools/mtlhost/mac.sh <core.dylib> <dir> [pictures]` asks a Mac, with
  Metal's validation on: `.github/workflows/metal.yml` runs it on a runner
  and lays the frames beside those of the Linux lanes. Until that has
  passed, and until someone has played on it, nothing here is called
  working.
- No game has been run: the content is made by the generators of the other
  lanes.
