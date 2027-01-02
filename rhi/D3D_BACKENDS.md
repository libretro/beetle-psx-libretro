# D3D12 and D3D11 backends: plan and what is known

Status: the core runs on D3D12. `rhi/rhi_lib_d3d12.c` is the D3D12
device layer plus the Vulkan renderer's own glue, included a second time
with the frontend's D3D12 interface behind it; the mingw Windows build
has it (`HAVE_D3D12`), and the Renderer option offers "Hardware
(Direct3D 12)". "Hardware (Auto)" picks it when
the frontend's own video driver is Direct3D 12's, and the renderers below
with theirs.

What has been checked, all under wine on vkd3d-proton over lavapipe
(`tools/d3dhost/core.sh`): test content at 1x, 2x and 4x, every
semi-transparency mode with every mask setting, bilinear filtering,
adaptive smoothing, the composite cable, PGXP and the VRAM view draw the
picture the Vulkan renderer draws, byte for byte; a disc booted on the
built-in OpenBIOS did too, into gameplay. Nothing has run on Windows or
on a GPU.

Known gaps, to close before it is a default:
- pipelines: a session lists the graphics pipelines it drew with and
  stores them, and the compute ones, compiled in the driver's pipeline
  library; both are in one file, `<save>/Beetle PSX HW/
  d3d12_pipelines.bin`, and the next session makes them all before its
  first frame (`rhi_d3d12_cache_*`), on up to four threads of their own
  started as the device opens, while the renderer goes on starting and
  the content loads; the first frame, or a draw that comes sooner, waits
  for them. What the file does not have, on a fresh install all of it,
  is asked for by the renderer as it starts or changes its scale or
  sample count (`renderer_prepare_pipelines`): it sets the state of each
  way it draws a primitive, of its copies inside a multisampled
  framebuffer and of the display quad, and the layer, between
  `commandbuffer_prepare_begin` and `_end`, lists the pipeline of each
  `commandbuffer_prepare_draw`, some fifty, and makes them on the same
  threads. The display stage's are among them, on or off: adaptive
  smoothing's levels, every cable's passes and, in HDR, the post passes.
  A Vulkan pipeline holds the specialization constants as well,
  so there are some hundreds: its threads build them while the game
  starts, nothing waits for them, and only one drawn with goes on the
  list the next session waits for (`commandbuffer_prepare_*` there).
  When the scale, the sample count or, on Vulkan, an option that is such
  a constant (filter, dithering, color depth) changes in play, the same
  is asked for ahead of the change, and what is drawn with goes on until
  all of it is made (`renderer_stage_geometry`, `renderer_stage_policy`,
  `device_warm_idle`). Where a larger frame makes the frontend start its
  video anew, Vulkan waits in that restart for the ones that were drawn
  with (`device_warm_follow`). The compute pipelines, one a program, are
  made by the same threads on D3D12, and a program is made once however
  many renderers ask for it;
- per-frame memory: a frame context starts with 32 MiB of upload memory
  and gets further blocks, kept, when a frame needs more (or a block
  made for one piece larger than that). Descriptors likewise: 8192 per
  frame context, then further heaps, kept. A program's tables take only
  what it reads, and a draw whose tables would be of the same views,
  buffers and constants as the last one's keeps those
  (`rhi_d3d12_run`): most draws of a game. A frame creates no object of
  its own: the upload and readback buffers are made with the renderer
  (`renderer_upload_ring_make`, `renderer_readback_make`). In play that
  leaves a scanout image when the display changes size, and the copy of
  the scaled framebuffer at the first draw that reads what was rendered,
  which is too large at high scales to make for games that never do;
- a feedback draw reads a copy of the attachment: programmable blending
  without input attachments. The renderer tells the layer what the draw
  can cover (`commandbuffer_set_input_attachment_rect`) and only that is
  copied, but it is still a copy and two state changes per such draw.
  The renderer puts feedback triangles in one draw while none can cover
  a pixel another does (the halves of a quad, or triangles whose boxes
  are apart, up to a box no more than twice what they cover): one copy
  for a quad where there were two;
- a draw that textures from what was drawn (the scaled framebuffer it
  is drawing to) reads the renderer's copy of those rectangles, at every
  scale: a render target is not an input on D3D
  (`device_can_sample_render_target`). Vulkan reads the target itself
  where the pass does not write those texels. The copy is kept between
  passes: the renderer tracks, per 8x8 block, what changed in the
  framebuffer since it was copied, and copies only those blocks of what
  a pass reads, or nothing (`tools/rhi_coherence/snapshot_lanes.sh`);
- resource states are tracked as the commands are recorded: right while
  the renderer records one list at a time in submit order, which is what
  it does today;
- `commandbuffer_blit_image` is a draw on both layers: D3D has no scaled
  copy between textures, so one triangle over the destination rectangle
  samples the source level with the filter asked for (`blit.vert`,
  `blit.frag`; the renderer hands the layer the program,
  `device_set_blit_program`, and makes what it blits into a colour
  attachment where `device_can_blit_images` is false). The texture
  replacement pages are filled with it (`vk_tt_page_blit`);
- MSAA: both layers offer the sample counts the device takes for the
  framebuffer's formats. D3D copies a multisampled texture only whole,
  so the copy a feedback draw reads is drawn there: the copy becomes the
  target and one triangle inside the scissor runs the renderer's copy
  program on the attachment, sample for sample, over what the draw can
  cover (`device_set_feedback_copy_program`,
  `rhi_d3d1x_feedback_draw_copy`). That is a change of target and back
  per feedback draw;
- the frontend's temporal upscaler (`RETRO_ENVIRONMENT_GET_HW_RENDER_
  UPSCALER_INTERFACE`) works on D3D12: the shared renderer draws its
  motion vectors, depth and mask, and the layer names the resources and
  leaves them readable (`rhi_external_upscaler_image`). The pass's two
  shaders are at the end of the DXIL pack and not in Vulkan's or the DXBC
  one. It has been held to what the Vulkan renderer hands over
  (`tools/d3dhost/core.sh`, the `upscaler*` lanes), and has not run with a
  real DLSS, FSR or XeSS. D3D11 has none: the interface has no D3D11
  images;
- HDR: the 10-bit frame both layers hand over is Vulkan's to within one
  step of 1023 on a few texels (`tools/d3dhost/core.sh`, the `hdr*`
  lanes, `tools/d3dhost/raw10_near.c`). Whether a D3D frontend shows it
  as HDR is the frontend's side and untested;
- the front-face winding with culling on is untested (the renderer
  draws with culling off);
- MSVC builds do not set `HAVE_D3D12` yet (CI builds Windows with
  mingw-w64, x64 and i686; the layers compile for both, and only x64 has
  been run).

## What is in the tree

- **Shaders.** `rhi/shaders_d3d/prebuilt/`: DXBC (D3D11) and DXIL (D3D12)
  made from the Vulkan renderer's SPIR-V with no HLSL
  (`rhi/shaders_d3d/rebuild_shaders_d3d.sh`, `rhi/rhi_d3d_shaders.h`).
  `tools/d3dhost/` runs them under wine: creation on both APIs, and a
  compute test of the DXBC translator against Vulkan.
- **The seam.** `rhi/rhi_lib_vulkan.c`, included with
  `RHI_DEVICE_LAYER_EXTERNAL` defined, gives its declarations, the format
  and atlas code and the shared renderer, and nothing of Vulkan's device
  layer or libretro glue. `tools/rhi_seam/device_api.txt` lists the 88
  static functions the including file has to define;
  `tools/rhi_seam/probe.c` is the smallest such file.
- **Frontend interface.** `libretro_d3d12.h` and `libretro_d3d11.h`
  (RetroArch's). D3D12 version 2 has get_sync_index / wait_sync_index /
  set_texture_fenced: one present texture per sync index, no copy, as the
  Vulkan path does with set_image.
  A frontend hands version 2 out only to a core that asked for it with the
  negotiation interface. D3D11 goes on with version 1 where there is no
  other; D3D12 cannot, and asks for no context then, so that another
  renderer can still be opened. `D3D12HOST_VERSION=1` makes the test host
  such a frontend.
- **Run-ahead.** `D3DHOST_RUNAHEAD=<n>` runs the first n frames of either
  test host with a frame of run-ahead and managed states (lanes
  ahead-plain, ahead-msaa). D3D12 makes a multisampled image only as a
  render or a depth target, so the copy such a state keeps is one too.

## The D3D12 backend: `rhi/rhi_lib_d3d12.c`

    #define RHI_DEVICE_LAYER_EXTERNAL
    #include "rhi_lib_vulkan.c"
    /* the device layer on D3D12, then the libretro glue */

### Objects

The shared declarations keep their Vulkan handle fields (`Image.image`,
`ImageView.view`, `Buffer.buffer`, `CommandBuffer.cmd`, ...). A handle is
pointer sized on every Windows target, so the D3D12 layer stores a pointer
to its own object in each (the resource and its tracked state for an
image; the SRV/UAV/RTV/DSV descriptors for a view; the command list for a
command buffer) and the structs need no second set of fields. `Device`
and `PerFrame` are Vulkan through and through (queues, command pools,
managers): the D3D12 layer keeps its device state in a struct of its own
and uses of `Device` only the fields the shared code reads
(`submission_failed`, `frame_context_index`).

### The 88 functions, by kind

- **Drawing (about 40):** `commandbuffer_*`. The state setters that are
  inline in the shared declarations already fill `static_state` and the
  dirty bits; the layer turns that into a pipeline state object and
  bindings at `commandbuffer_draw*` / `commandbuffer_dispatch`.
  - Barriers: `commandbuffer_image_barrier` gives old and new layout; map
    layouts to `D3D12_RESOURCE_STATES` (GENERAL means UNORDERED_ACCESS for
    a storage image, else the state last set) and keep the state on the
    image object. `barrier_simple`, `memory_barrier`, `full_barrier` and
    `pixel_barrier` become a UAV barrier or nothing.
  - Render passes: `begin_render_pass` is OMSetRenderTargets plus the
    clears `RenderPassInfo` asks for (DISCARD where it loads nothing);
    `next_subpass` moves the feedback attachment to a shader resource
    (input attachments are plain textures in the D3D shaders);
    `clear_depth_rects` is ClearDepthStencilView with rectangles.
  - `blit_image` (one use, linear scale) needs a small draw; `resolve_image`
    is ResolveSubresource.
- **Resources (about 15):** `device_create_image/_view/_buffer/_buffer_view`,
  `device_create_image_from_staging_buffer`, format queries
  (CheckFeatureSupport), `device_host_buffer_is_cached` (true: upload
  heaps are write-combined, readback heaps cached; see what the HD upload
  path wants), the `*_release_reference` deleters (deferred to the frame
  context that last used the object, as the Vulkan layer does).
- **Programs (about 8):** `device_request_program_*_code` is handed
  `VK_SPIRV(name)`, a pointer into the unpacked SPIR-V. The D3D layer
  needs the module instead: `VK_SPIRV_OFF_<name>` is unique per module, so
  a table from that offset to the `rhi_d3d_shader_id` does it. The names
  in `shaders_vulkan/prebuilt/modules.h` are not always the file name with
  dots replaced (20 of 92 differ, e.g. `resolve_to_scaled` is
  `resolve.scaled.comp`): `d3d_pack` has to write that table from
  modules.h. A graphics program is one of `rhi_d3d_dxil_pairs`.
- **Frames (about 8):** `device_request_command_buffer`, `device_submit`,
  `device_flush_frame_nolock`, `device_wait_idle_nolock`, `fence_wait`,
  the vertex/uniform block requests. One ID3D12Fence, a value per submit;
  `fence_wait` is the readback's only wait.
- **Vulkan plumbing with nothing behind it on D3D12 (about 17):** the
  memory allocator hooks, descriptor set allocators, pipeline layouts,
  render pass and framebuffer objects, semaphores. They exist because
  inline code in the shared declarations names them; most are empty.

The glue adds more once it is included too (`device_init`,
`device_deinit`, `device_next_frame_context`, `device_set_context`,
`device_map_host_buffer`, the `context_*` set, `device_warm_*`).

### Bindings

Mesa's DXIL keeps set and binding as register space and register, each
kind (t, s, u, b) numbered by binding; a combined image sampler is tN and
sN. Push constants are a constant buffer at space 30 b0; the
specialization constants and dispatch size (spv_lower) a constant buffer
at space 2 b0. One root signature for graphics and one for compute covers
every shader: a table per kind for space 0 (16 each), constant buffers of
space 1, a root CBV for space 2 and root constants for space 30. That
layout already builds every pipeline in `tools/d3dhost/shader_create.c`.
The register mapping is read off Mesa's defaults and that test, not yet
off a frame: check it with the first draw.

Specialization constants no longer make pipeline variants: the pipeline
key is the state alone, and the constants go in the buffer per draw. The
Vulkan pipeline list (`pipeline_warm`) has its D3D12 twin in
`rhi_d3d12_cache_*` (ID3D12PipelineLibrary, one file).

### Multisampling

Ten compute modules write multisampled storage images. D3D11 cannot
(no DXBC exists for them); D3D12 can only where the device reports
writable MSAA textures. So the renderer asks the layer
(`device_can_store_multisampled`) and, where it cannot, draws what those
modules store, as rectangles over the multisampled framebuffer
(`renderer_msaa_*`, `msaa_rect.vert`):
- the fill from native VRAM (`msaa_fill.frag`): one invocation a pixel
  writes all its samples;
- the VRAM to VRAM copy (`msaa_blit.frag`, per sample): a pass cannot
  sample its own target, so what the copies read is first drawn, sample
  for sample, into a second multisampled image the renderer keeps, and
  the destinations are drawn from that. No whole-image copy is made;
- the overlapping copy, which the compute shader makes row by row, 128
  pixels at a time, each piece reading what earlier ones wrote: the
  pieces that read nothing an earlier piece of the batch wrote are drawn
  together (d rows at a time when the destination is d rows below the
  source; runs of pieces when it is in the same rows; all at once
  otherwise), so the result is the compute shader's. A copy one row down
  costs two passes a row.
`BEETLE_RHI_NO_MSAA_STORE` makes the Vulkan layer answer as the D3D
layers do: `tools/rhi_coherence/msaa_draw_lanes.sh`,
`tools/glhost/copy_lanes.sh` and `tools/vkhost/sync_lanes.sh` run the
draws there. The D3D layers take that path: with MSAA on they draw the
same pictures as Vulkan and leave the same VRAM
(`tools/d3dhost/core.sh`, the `msaa*` lanes and `copies`).

### Glue

The Vulkan glue (`rhi_vulkan_*` and what serves it, 2,300 lines) is
options, geometry and frame pacing; it is not written twice.
`rhi_lib_vulkan.c` compiles in two passes for another backend: first
everything but the glue (`RHI_DEVICE_LAYER_EXTERNAL`), then, after that
backend's device layer, the glue alone (`RHI_GLUE_PASS`), with its
`rhi_vulkan_*` entry points renamed (`rhi/rhi_lib_d3d12.h`). The few
places where the glue is Vulkan's own are guarded there:
- the frontend's interface: the other backend gives the glue an object
  of the Vulkan interface's shape (`rhi_external_get_interface`): D3D12's
  version 2 interface has the same sync index, wait and frame hand-over;
- the context request (`rhi_external_set_hw_render`) in place of
  Vulkan's negotiation and device creation;
- the hand-over: the glue names the frame before it submits the commands
  that draw it; `rhi_external_frame_submitted()` is called once they are
  in the queue. The D3D12 layer ends that last submit with the texture's
  move to the frontend's `required_state` and passes the fence value of
  it to `set_texture_fenced`.

`rhi_intf.c` keeps `RHI_VULKAN` as the renderer's type for D3D12 (it is
the same renderer to the rest of the core) and reaches the open layer's
entry points through `rhi/rhi_intf_d3d.h`, generated from
`rhi_lib_vulkan.h` by `tools/rhi_seam/dispatch.py`.

Input attachments: D3D has none. `tools/spirv_d3d/spv_lower` turns a
subpass input into a texture fetched at the fragment's position, and the
device layer binds a copy of the attachment there
(`commandbuffer_set_input_attachments`).

## D3D11: `rhi/rhi_lib_d3d11.c`

State: the core runs on it. The mingw Windows build has it
(`HAVE_D3D11`) and the Renderer option offers "Hardware (Direct3D 11)". The glue is the Vulkan renderer's,
included again as for D3D12, over `libretro_d3d11.h`: version 2 where
the frontend negotiates it (the immediate context taken with
`lock_context` only for a submit or a readback, the frame by
`set_texture`, one present texture per sync index), version 1 otherwise
(one frame, left as the view at pixel shader register 0).

Checked under wine on DXVK over lavapipe (`tools/d3dhost/core.sh`,
through `tools/d3dhost/d3d11host.c`): the test content at 1x, 2x and 4x,
the semi-transparency modes, adaptive smoothing, PGXP and the VRAM view
draw Vulkan's picture byte for byte, on both interface versions. Two
lanes come close: bilinear filtering (4 of 76800 pixels, by at most 2 of
255) and the composite cable (one pixel, by 1). Both filters add
products of colours and weights that the shader does not declare
precise, so a driver may fuse a product and a sum into one rounding;
lavapipe does that differently for the SPIR-V DXVK makes of the DXBC and
for the Vulkan renderer's own module, and where a colour sits on a
rounding boundary it lands on the other side. `core.sh` holds those two
lanes to a bound. (What was a translation fault there is gone: spirv-opt
rewrote float arithmetic on the way to the D3D shaders, a division by a
constant into a multiplication and `a*c + b*c` into `(a + b)*c`;
`spv_lower` now marks the arithmetic so that it is left alone, and
unmarks it after. That alone took the bilinear lane from 373 pixels by
up to 9 to these 4.) Nothing has run on
Windows.

Same shared renderer, a device layer that differs from D3D12's where the
API does:

- **A command buffer is a deferred context.** The renderer records
  commands that read memory it fills in afterwards (a VRAM upload is
  recorded, then its pixels are written), which the immediate context
  would run too early. The immediate context is used only at a submit
  (ExecuteCommandList) and to read back, which is also what version 2 of
  the frontend interface wants: it is the frontend's context too, taken
  with `lock_context` for as long as that takes.
- **No memory stays mapped.** Vertices, indices and constant blocks are
  written into dynamic buffers mapped on the deferred context, with no
  copy of ours (a list's first map renames the buffer, the next ones go
  on behind). A host buffer is plain memory. What a list reads of one (a
  texel buffer) is copied to a GPU buffer as the list is submitted; a
  texture made from one is given the memory at creation; what the GPU
  writes for the CPU goes through a staging buffer or texture and is
  copied out when the renderer waits for it. Those copies are D3D11's.
- **Readbacks are taken on the immediate context**, after the commands
  recorded before them have run; if the recording goes on after a
  readback it is cut in two there (`rhi_d3d11_cut`). A staging texture
  written from inside a command list is not waited for by DXVK 2.7.1 when
  the list is short (its chunk numbering is off by one for a list's first
  chunk), which reads back zeros.
- **No resource states**, but a texture cannot be an input and an output
  at once: render targets come off at the end of a pass, a dispatch's
  outputs and inputs after it. A VRAM to VRAM blit reads and writes one
  image in one dispatch: it reads the image's copy, into which the
  rectangle the renderer says the blits read is copied first
  (`commandbuffer_set_self_read_rect`). The D3D12 layer does the same:
  there the image cannot be in a state to be read and one to be written
  at once.
- **No pipeline objects.** Shader objects are made as the renderer asks
  for its programs, at start. Blend, rasterizer, depth and input layout
  objects are kept in tables; D3D11 compiles nothing for those. A session
  lists the ones it drew with in `<save>/Beetle PSX HW/d3d11_states.bin`
  (`rhi_d3d11_cache_*`) and the next makes them as its device opens, so
  only a state no session has drawn with is made at a draw. A draw asks
  the tables only when the state, the attributes, the program or the
  pass changed since the last one; the D3D12 layer does the same with
  its pipeline table.
- **Registers are set when they change.** The layer remembers what each
  holds, and most draws are of the views and buffers of the one before.
  An output is never bound while one of its views is an input
  (`rhi_d3d11_unbind`), which the runtime would undo behind its back.
- **Registers.** Each binding's register is in `rhi_d3d_shader_infos`.
  The constant buffers a list has are made when the device opens, each as
  large as the largest block any shader declares at its register.

Open:
- what a list reads of a texel buffer is copied to the GPU at its
  submit: the bytes the renderer names (`commandbuffer_host_buffer_reads`,
  for its upload ring, one 4 MiB view of which an upload is a small
  part), the whole view otherwise. A readback through the storage buffer
  copies out only the bytes the renderer then asks for;
- clearing part of an image is ClearView (D3D11.1); without it the
  whole image is cleared and that is logged;
- one compute shader reads a storage image that is not R32: Direct3D 11.0
  hardware loads only R32 typed UAVs. To be checked on Windows;
- no blit, as on D3D12.

## Direct3D 9: `rhi/rhi_lib_d3d9.c`

Direct3D 9 is shader model 3: no integer types or bit operations, no
texel fetch, no compute shaders, no storage images. The Vulkan renderer
keeps VRAM in integer textures, works on it with compute shaders and
shifts bits in every fragment shader, so the device-layer route D3D12 and
D3D11 take is closed. Direct3D 9 gets a renderer of its own, after the
OpenGL renderer's design (`rhi/rhi_lib_gl.c`, `rhi/shaders_gl`), which
already draws with fixed-function blending, a stencil for the mask bit
and one render target.

How the OpenGL renderer's shader work is done in floats:

- a texel fetch is `tex2Dlod` at `(x + 0.5) / size` with point sampling;
  the vertex shader moves positions half a pixel, `gl_FragCoord` is `VPOS`;
- a 4 or 8 bpp texel: the copy of VRAM that is sampled holds a word as two
  bytes, and `floor`, `fmod` and a division pick the byte and the nibble.
  Everything stays below 2^16, which a float holds exactly;
- the texture window's `(u & mask) | or` is five bit tests an axis;
- the mask bit, semi-transparency and the minimum/maximum passes are
  already device state: D24S8, `D3DRS_BLENDFACTOR`, `D3DBLENDOP_REVSUBTRACT`,
  `MIN`, `MAX`;
- dithering is a 4x4 texture indexed by `VPOS`;
- there are no flat varyings: the same value goes on all three vertices.

What Direct3D 9 does not have: the native fixed-point interpolation (its
accumulators need more than a float's 24 bits), the exact programmable
blend, HDR, the cable chain, the temporal upscaler.

Shaders are written in shader model 3 assembly (`rhi/shaders_d3d9/*.asm`,
`vs_3_0` and `ps_3_0`) and assembled into a table of bytecode in the tree,
`rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc`, by an assembler in the tree
(`tools/d3d9_asm`, C89). As on D3D12 and D3D11 there is no HLSL, and here
there is no shader compiler at all, at build time or in play: the device
takes the words as they are. (parallel-dc's Direct3D 9 renderer compiles
HLSL with Microsoft's `d3dcompiler_47.dll` before release; that file
cannot be in a tree or fetched by a script, and wine's own does not
compile a pixel shader with an `if` or an integer in it.) A shader that
comes in several kinds is one file listed under several names, each with
its defines, which `.if` lines in the file go by.
`sh tools/d3d9_asm/check.sh` says whether the table is the sources', and
`tools/d3dhost/shader9_test.c` has wine's `D3DAssemble` make the same
words from the same text and a device make a shader of every one.

The order of work:

1. **The frame's way out** (done): the context, a frame texture for each
   sync index, the device taken and given back around every use, the
   device lost and reset. The software rasterizer still draws, so
   `rhi_type` stays `RHI_SOFTWARE`. `hardware_d3d9` is one of the
   Renderer option's values since step 10. It needs RetroArch's `d3d9_hlsl` video driver.
2. **The shader table** (done): the assembler, the first shaders, the
   checks.
3. **VRAM on the device and the frame made from it** (done): the software
   rasterizer still draws every primitive, at native resolution whatever
   the Internal GPU Resolution option says, and its VRAM is the truth.
   The device has that VRAM twice: as a 1024x512 texture of the words
   themselves (A1R5G5B5, which is the word with red and blue changed
   round), and as the picture, a render target as many times larger as
   the internal resolution. The emulated GPU notes which rows a command
   wrote (`GPU_WatchRows`, `GPU_TakeWrittenRows` in `mednafen/psx/gpu.c`;
   a CPU-to-VRAM transfer's rows stay noted until it has ended), and
   before a frame only those rows are brought over, by `UpdateTexture`,
   and drawn into the picture. The frame is the display's part of the
   picture, laid out as the OpenGL renderer lays it out
   (`rhi/rhi_display_rect.h` is the arithmetic of both); a 24 bit display
   is read by a shader out of the words. The software renderer no longer
   makes a frame of its own here.
4. **Flat and shaded polygons and fills drawn by the device** (done):
   the emulated GPU shows the renderer every command that writes VRAM
   before it runs (`GPU_WatchCommands`), and the renderer keeps a list, in
   the commands' order, of what the picture is to have of each: triangles
   the device draws, at the internal resolution, or rows brought over from
   the software rasterizer's VRAM. The rasterizer still runs every
   command, so its VRAM stays the truth and any command can be left to it:
   what the points below say. At 480 lines the GPU draws on those of one
   field alone and VRAM has half of each picture; the device draws on all
   lines, as the other renderers do, and what is brought over then has the
   other field's lines as they were. The list is gone
   through before a frame; a full one is dropped and all of VRAM brought
   over.
   What is left is brought over as the rectangle the command writes in,
   as it is at the frame's end: a block of 1x pixels, over what the device
   drew there before.
   Rectangles a later one covers are not brought over at all.
5. **Opaque textured polygons and sprites by the device** (done), and
   dithering and the texture window: 4, 8 and 15 bits a texel out of the
   VRAM texture (`draw.ps.asm`), raw and modulated. A window whose mask is
   not a power of two's is left to the rasterizer.
   The VRAM texture is as VRAM is at the frame's end. The blocks a texture
   and its CLUT are in are noted when it is drawn from. If a later command
   writes in one, as a game does that loads what its next picture is of,
   and nothing had since the last frame, the VRAM texture still has what was
   drawn from: that block is sent to it at this point of the list
   (`OP_LATE`), not before. If something had (written, drawn from, written
   again), what was drawn from textures so far is brought over from the
   rasterizer's VRAM, as is a primitive drawn on its own texture. A loaded
   state is a write of its own; once a game was seen to need it, the words
   a load puts in VRAM are kept for this (Run-Ahead).
   The GPU takes a pixel's texture coordinate at its top left corner and
   rounds it. Above 1x it is taken half a native pixel up and to the left
   of the middle of a picture's pixel, so that a native pixel's worth
   shares the texel the GPU gives it when texels and pixels are one to
   one, flipped or not. (The OpenGL renderer takes it in the middle and
   does not round.)
6. **Semi-transparency, the mask bit, lines** (done), with the device's
   blending and no copy of what is there. The picture keeps a channel's
   five bits in the top of a byte (`show.ps.asm` widens them for the
   frame). Added and subtracted that is exact; an average is what is there
   times 127/255 and half of what is drawn, which leaves something below
   the five bits and, for every value there can be, the GPU's five bits
   above it. A quarter is cut to five bits in the shader first.
   Supersampling averages what is displayed to native pixels, as light, in
   two passes by way of a half float picture (`average.ps.asm`), made when it
   is first shown. Adaptive Smoothing halves it down to native size
   (`smooth.ps.asm`), a texture for each size, since Direct3D 9 does not read
   one level of a texture while it draws another.
   With MSAA a multisampled surface is drawn on in the picture's stead, and
   what is read of it is put together first: a copy, a page that is a
   texture, what is displayed, a state. Shader model 3 reads no samples, so
   the device averages them, and as they are stored, not as light: a bright
   edge over black is darker than the other renderers'. Native resolution
   has its pixels' middles tested then, as more has. The surface has a margin
   on the left and on top, where a rectangle along a target's edge would lose
   half of the first pixel's samples.
   MDEC YUV Chroma Filter unpacks a display in 24 bits into a texture at its
   own size (`scan24.ps.asm`) and reads that between its pixels
   (`movie.ps.asm`), five times a pixel of the frame, where a pixel's words
   taken out of VRAM for each would be 34.
   Textures are followed, dumped and replaced by `rhi_tt.c`, as on the other
   renderers: here is what it has the device do, and what it is told of
   uploads, fills, copies and states. An entry of the list keeps which
   replacement it is of, which stays good until the list is run, and
   `draw.ps.asm` has a variant for it (HD) that reads the texture where
   the replacement has nothing: with SABR, xBR and JINC2, unfiltered there.
   What is left to the rasterizer is dumped, and drawn without replacement.
   With Internal Color Depth at 32 bpp the picture has all eight bits of
   what is drawn, as the other renderers' has, and is shown as it is; what
   is brought over from VRAM is widened, and what was drawn is cut to five
   bits again where a texture is made of it. The shaders are the same: which
   levels a colour is cut to are constants (`rhi_d3d9_draw_pass`). What is
   left to the rasterizer has the console's levels then too.
   Alpha is the mask bit, blended apart from the colour. A pixel that has
   it stays, in a draw that tests it, by factors of the destination's
   alpha: no stencil buffer. An average that is tested has no factors for
   it and is left to the rasterizer.
   Of a texture only the texels with the mask bit are blended. Added ones
   take one pass, the others two, and then primitives that lie on each
   other are not in one draw.
   What is brought over from the rasterizer's VRAM has on it already all
   that the frame still draws there, so nothing is blended on it or tested
   against it by the device: the blocks brought over are noted, and what
   depends on them is brought over in turn. A fill makes them the device's
   again.
   A line above 1x is a strip one native pixel thick; at 1x it is left to
   the rasterizer, but for 32 bpp. So are the thin triangles the line hack
   (`gpu_polygon_sub.c`) makes lines of.
7. **Uploads and copies by the device** (done). The words of an upload are
   also kept as they come (`GPU_KeepUploads`). When nothing is drawn on it
   in the same frame, which is most of them, what it wrote is brought over
   from the VRAM texture as before and the kept words are not sent to the
   device; otherwise they are, in a texture of their own, and it is an
   entry in the list that what comes after can be blended on. One that
   does not have all its words when a command or the end of the frame
   comes is brought over as far as it has got.
   A copy is made from the picture, at the internal resolution, 256 by 256
   native pixels at a time by way of a texture of that size, and also onto
   itself where all is read before it is written on: up and to the left.
   Left to the rasterizer are the other ones onto themselves, those of
   something that is brought over, and transfers past the last column or
   row. What was made from an upload is brought over when another upload
   goes to the same place in the frame, each such thing by itself.
8. **Sampling what was drawn, at the internal resolution** (done), for 15
   bit textures. If the device drew something in a texture, the part of
   the page that is sampled is put aside (`OP_SNAPSHOT`) in the texture
   copies go by, and `draw.ps.asm` with PICTURE samples that. One snapshot
   does for all that is drawn from it until something is written there.
   A primitive on its own texture is drawn so when it reads each texel
   before it writes there: a sprite moved up or to the left, or anything
   drawn onto itself in place. Left at 1x are 4 and 8 bit textures made of
   what was drawn, a texture past the last column, and one with something
   brought over in it. The software rasterizer stays: the game's reads of
   VRAM and all other textures are its VRAM.
9. **PGXP** (done): a polygon's vertices as the software rasterizer is
   given them (`gpu_polygon_watch`), between pixels above 1x and cut to
   whole ones at 1x as the rasterizer cuts them. With perspective correct
   texturing the coordinates over the depth and one over the depth go
   evenly across the triangle and are divided in the shader; the colour
   goes evenly across it, as on the console. With PGXP Depth Buffer opaque
   textured triangles whose vertices all have a depth are tested against
   those next to them in the list (`rhi_pgxp_depth.h`'s rules, a depth
   group), over the depth that goes evenly across the screen, as the
   other renderers' does. The buffer is made with the other textures when
   the option is on, and cleared for a group where the group is. What is
   brought over from the rasterizer's VRAM was drawn in order. PGXP's
   precise colour is for brighter than white and finer than five bits,
   neither of which the picture has.
10. **Texture filtering** (done), bilinear and 3-point, with the two options that
   leave sprites, and polygons that look like them, out of it. The texels
   are fetched one by one in the shader, each within the primitive's own
   and the texture window; a word of nought has no part in the colour, and
   where less than half is drawn nothing is. The three points are those of
   the half of the square between four texels that the place is in; the
   OpenGL and Vulkan shaders go from the nearest texel, never take their
   second triangle, and jump half way between texels.
   **SABR, xBR and JINC2** (done) are the other renderers', in the same
   shader file. SABR is what is left of it there: only its lines at 45
   degrees, which take 5 texels. JINC2's weight is a power series in the
   square of the distance, xBR's corners one macro turned four ways. xBR
   and JINC2 are longer (1200 and 700 instructions with a 4 bit texture)
   than the 512 shader model 3 is sure to take; where a device refuses a
   filter's shaders textures are drawn unfiltered with it, and the log says
   so. `tools/rhi_coherence/filter_model.c` works all of them out anew.
11. **Savestates, run-ahead and the device reset** (done). VRAM is the
   software rasterizer's, and all of it is brought over when the device is
   made again. After a load the picture stays wherever the load left VRAM
   as it was (`GPU_LoadedVRAM`), and the rest is at 1x until it is drawn
   again. For a state the frontend manages (RetroArch's Run-Ahead and
   Preemptive Frames: `RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME`) the
   picture is also kept on the device, and the frame shown is to the pixel
   the one that would be next without run-ahead. Only blocks drawn on
   since are copied. The first one of these states makes its texture; at
   most eight are kept, and past the first no more than fit in 256 MB.

The reference picture is the software renderer's while it is the
software rasterizer that draws - the same pixels, each as many times
larger as the internal resolution, five bits spread over the eight - and
the OpenGL renderer's (`tools/glhost`, which runs headless) for where the
display lies in the frame and, from step 4 on, for what the device draws: byte
for byte where the float arithmetic allows and within a bound where it
does not. A frame the software renderer builds line by line as the beam
passes and one made at the end of the frame differ when VRAM is written
in mid-frame, so the contents that are compared write it right after the
vertical blank.

The rules of `libretro_d3d9.h` the glue keeps, which
`tools/d3dhost/d3d9host.c` counts breaches of:

- the device is used only between `lock_context` and `unlock_context`,
  and is not held across `video_refresh` or the return from `retro_run`;
  `lock_context` returning true means every state is the frontend's;
- `wait_sync_index` before a frame's texture is written, never with the
  device held; one frame texture for each index of the mask;
- `context_destroy` hands over no texture and leaves nothing on the
  device, so that the frontend can reset it.

The frame textures are the largest frame's size and a frame shows its own
part of one, so RetroArch does not rebuild its shader chain when the game
changes resolution; they are made at `context_reset` and again only for a
frame larger than any before.

## Testing

- `tools/d3dhost/core.sh`: the Windows core under wine through
  `tools/d3dhost/d3d12host.c` (a headless D3D12 libretro frontend that
  also counts breaches of the interface's contract) against the Vulkan
  renderer through `tools/vkhost`, picture for picture; two lanes with the
  Vulkan validation layer under vkd3d-proton, which shows a D3D12
  resource used in the wrong state as an image in the wrong layout.
- the same script runs `tools/d3dhost/d3d9host.c` on DXVK's Direct3D 9:
  the core with the device against the software renderer (the same
  pixels at 1x, 2x and 4x, with the device reset and the resolution
  changed in mid-run, a 24 bit display) and against the OpenGL renderer
  (the same frame under the crop options);
- `tools/d3dhost/ops.sh`: shader arithmetic, as DXBC on D3D11 and as DXIL
  on D3D12, against the SPIR-V on Vulkan.
- `tools/d3dhost/run.sh`: every shader is accepted by both APIs; each
  device layer alone uploads, draws and reads back (`dev_test.c` for
  D3D12, `dev_test11.c` for D3D11).
- Wine proves little about Windows: Microsoft's runtime validates the
  DXIL container hash (computed in `tools/spirv_d3d/dxbc_hash.h`, so far
  accepted only by vkd3d's parser for DXBC) and the debug layer checks
  resource states. The first run on real Windows is the real test.
- Seen on the way, for whoever debugs this next: vkd3d-proton on lavapipe
  gives zeros to the vertex inputs a newly bound pipeline reads and the
  previous one did not, unless the vertex buffers are set again (the
  layer does that on a pipeline change); and Mesa's standalone spirv2dxil
  at the pinned commit leaves subpass loads unlowered (why `spv_lower`
  does it).
