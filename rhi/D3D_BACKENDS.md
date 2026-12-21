# D3D12 and D3D11 backends: plan and what is known

Status: the shaders and the seam are in, and so is a first D3D12 device
layer, `rhi/rhi_lib_d3d12.c`: it defines the whole device API and is
tested on its own (`tools/d3dhost/dev_test.c`: a VRAM upload by compute
and a draw, with the renderer's shaders, read back) under wine. It is
not built into the core yet: the libretro glue is the next piece.

Known gaps of that layer, to close before it ships:
- pipelines are built at a draw's first use (AGENTS.md wants them built
  ahead; a pipeline library file is the plan);
- per-frame upload memory and descriptor space are fixed sizes that log
  and wrap when exhausted, and objects are malloc'ed as the renderer asks
  for them (check with `tools/allocwatch` once the glue runs);
- a feedback draw copies the whole attachment before it reads it;
- `commandbuffer_blit_image` is not implemented; no MSAA storage;
- the front-face winding with culling on is untested (the renderer
  draws with culling off).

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
Vulkan pipeline list (`pipeline_warm`) has no D3D twin yet; AGENTS.md's
"no pipeline built in a frame" needs one (ID3D12PipelineLibrary, one
file).

### Multisampling

Ten compute modules write multisampled storage images. D3D11 cannot
(no DXBC exists for them); D3D12 can only where the device reports
writable MSAA textures. Plan: with MSAA on, the passes those modules do
(VRAM blit and resolve into the MSAA framebuffer) are drawn instead of
dispatched, per sample (SV_SampleIndex), on both APIs. Until that exists
the D3D renderers offer no MSAA.

### Glue

The Vulkan glue (`rhi_vulkan_*` and what serves it, 2,300 lines) is options, geometry
and frame pacing with the frontend in about 40 places: the hw render
interface (`vulkan->...`: handle, queue, lock/unlock, sync index,
set_image), the context negotiation and device creation, and the
upscaler's Vulkan handles. Share it the same way (guards at those
places, entry points renamed per backend) rather than write it twice.
`rhi_intf.c` picks the backend from `RETRO_HW_CONTEXT_D3D12` /
`_D3D11`; the Makefile builds the D3D files on Windows only.

## D3D11

Same shared renderer, a second device layer: immediate context, no
barriers (but a texture cannot be bound as input and output at once:
unbind on the transitions the Vulkan barriers mark), slots instead of
spaces (the slot of every binding is in `rhi_d3d_shader_info`), DXBC.
After D3D12 runs.

## Testing

- `tools/d3dhost/` grows a host like `tools/vkhost/vkhost.c`: a Windows
  program that loads the core, implements the D3D12 (then D3D11) hw
  render interface, runs content and writes frames; under wine with
  vkd3d-proton / DXVK on lavapipe. The same content through vkhost on
  Vulkan gives the frames to compare with, starting with
  `tools/rhi_coherence/gen_frame_exe.py`'s content, then a disc on the
  built-in OpenBIOS.
- Wine proves little about Windows: Microsoft's runtime validates the
  DXIL container hash (computed in `tools/spirv_d3d/dxbc_hash.h`, so far
  accepted only by vkd3d's parser for DXBC) and the debug layer checks
  resource states. The first run on real Windows is the real test.
