/* The D3D12 renderer: the shared renderer of rhi_lib_vulkan.c over a
 * device layer on Direct3D 12 (rhi/D3D_BACKENDS.md). Shaders are the
 * prebuilt DXIL of rhi/shaders_d3d (no HLSL).
 *
 * The shared declarations keep their Vulkan handle fields; this layer
 * stores a pointer to its own object in each: Image.image a
 * rhi_d3d12_image, ImageView.view a rhi_d3d12_view, Buffer.buffer a
 * rhi_d3d12_buffer, BufferView.view a rhi_d3d12_view, CommandBuffer.cmd
 * the command list, FenceHolder.fence the fence value.
 *
 * State of the work: resources, command buffers, render targets,
 * programs and pipelines, bindings, draws, dispatches, copies and
 * readback are here and tested through tools/d3dhost/dev_test.c. Not yet:
 * the libretro glue, pipelines built ahead of use, blits, multisampled
 * storage. Windows only. C89. */

#ifdef _WIN32

#define RHI_DEVICE_LAYER_EXTERNAL
/* The frontend's temporal upscaler takes D3D12 images as well as Vulkan ones */
#define RHI_EXTERNAL_UPSCALER
#define COBJMACROS
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include "rhi_lib_vulkan.c"

#include "rhi_d3d_shaders.h"
#include "shaders_d3d/prebuilt/d3d_shaders.h"
#include "shaders_d3d/prebuilt/dxil_pack.inc"

#define RHI_D3D12_FRAMES          4
#define RHI_D3D12_RTV_COUNT       2048
#define RHI_D3D12_DSV_COUNT       128
#define RHI_D3D12_VIEW_COUNT      8192
/* A frame context's shader-visible descriptors, as its upload memory: a
 * part of the one heap to start with, further heaps of that many when a
 * frame needs more, made then and kept. (Spyro the Dragon at its busiest:
 * under a thousand.) */
#ifndef RHI_D3D12_GPU_VIEWS
#define RHI_D3D12_GPU_VIEWS       8192
#endif
#define RHI_D3D12_VIEW_HEAPS      8
#define RHI_D3D12_SAMPLER_TABLES  120
/* A frame context's upload memory: this much is made when the device
 * opens. A frame that needs more gets further blocks of the same size,
 * made then and kept, so that it happens once and not every frame.
 * (tools/d3dhost/core.sh builds with a small block to run that path.) */
#ifndef RHI_D3D12_UPLOAD_BYTES
#define RHI_D3D12_UPLOAD_BYTES    (32u << 20)
#endif
#define RHI_D3D12_UPLOAD_BLOCKS   8
#define RHI_D3D12_GARBAGE         4096
#define RHI_D3D12_LISTS           8
#define RHI_D3D12_PSO_SLOTS       1024
#define RHI_D3D12_SCRATCH_BYTES   (4u << 20)     /* to start with */

/* Root parameters, the same for graphics and compute. */
enum
{
   RHI_D3D12_ROOT_SRV = 0,     /* space 0 t0..t15 */
   RHI_D3D12_ROOT_UAV,         /* space 0 u0..u15 */
   RHI_D3D12_ROOT_CBV,         /* space 0 b0..b15 */
   RHI_D3D12_ROOT_SAMPLER,     /* space 0 s0..s15 */
   RHI_D3D12_ROOT_CBV1,        /* space 1 b0..b1 */
   RHI_D3D12_ROOT_SPEC,        /* space 2 b0 */
   RHI_D3D12_ROOT_PUSH,        /* space 30 b0, root constants */
   RHI_D3D12_ROOT_COUNT
};

#define RHI_D3D12_BLIT_LEVELS 16

typedef struct rhi_d3d12_image
{
   ID3D12Resource *d3d_resource;
   ID3D12Resource *d3d_shadow;      /* copy read as an input attachment */
   D3D12_RESOURCE_STATES d3d_state;
   D3D12_RESOURCE_STATES d3d_shadow_state;
   /* (of a multisampled copy, which is drawn: rhi_d3d12_feedback_draw_copy) */
   D3D12_CPU_DESCRIPTOR_HANDLE d3d_shadow_rtv;
   unsigned d3d_shadow_rtv_index;
   int d3d_shadow_has_rtv;
   /* (a level each of an image that is blitted into: rhi_d3d12_level_rtv) */
   D3D12_CPU_DESCRIPTOR_HANDLE d3d_level_rtv[RHI_D3D12_BLIT_LEVELS];
   unsigned d3d_level_rtv_index[RHI_D3D12_BLIT_LEVELS];
   unsigned d3d_level_rtv_made;     /* a bit per level */
   DXGI_FORMAT d3d_format;
} rhi_d3d12_image;

typedef struct rhi_d3d12_view
{
   rhi_d3d12_image *d3d_image;      /* NULL: a buffer view */
   D3D12_CPU_DESCRIPTOR_HANDLE d3d_srv, d3d_uav, d3d_rtv, d3d_dsv, d3d_shadow_srv;
   unsigned d3d_srv_index, d3d_uav_index, d3d_rtv_index, d3d_dsv_index, d3d_shadow_index;
   unsigned d3d_kinds;              /* 1 srv, 2 uav, 4 rtv, 8 dsv */
} rhi_d3d12_view;

typedef struct rhi_d3d12_buffer
{
   ID3D12Resource *d3d_resource;
   D3D12_RESOURCE_STATES d3d_state;
   D3D12_GPU_VIRTUAL_ADDRESS d3d_va;
   int d3d_fixed_state;             /* upload / readback heaps */
} rhi_d3d12_buffer;

typedef struct rhi_d3d12_program
{
   Program base;
   int d3d_vs, d3d_ps, d3d_cs;      /* rhi_d3d_shader_id, -1: none */
   uint32_t d3d_pair;               /* rhi_d3d_dxil_pairs row (graphics) */
   struct rhi_d3d12_program *d3d_next_program;   /* all of them, for the close */
   /* What its shaders bind, worked out once: descriptors per table (the
    * highest binding read, plus one), whether they read the
    * specialization buffer and push constants, and that buffer's
    * defaults. */
   uint8_t d3d_srv_n, d3d_uav_n, d3d_cbv_n, d3d_cbv1_n;
   uint8_t d3d_reads_spec, d3d_reads_push;
   uint16_t d3d_srv_mask;           /* set 0 bindings read as textures */
   uint32_t d3d_spec_defaults[RHI_D3D_SPEC_CB_BYTES / 4];
   const uint8_t *d3d_code[2];
   size_t d3d_code_size[2];
   ID3D12PipelineState *d3d_compute_pso;   /* NULL until it is made */
   int d3d_compute_failed;
} rhi_d3d12_program;

/* ID3D12PipelineLibrary, declared here: toolchain headers older than
 * the interface (mingw-w64's, for one) do not have it. The methods in
 * the interface's order, after those of IUnknown, ID3D12Object and
 * ID3D12DeviceChild. */
typedef struct rhi_d3d12_library rhi_d3d12_library;
typedef struct rhi_d3d12_library_vtbl
{
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(rhi_d3d12_library *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(rhi_d3d12_library *);
   ULONG (STDMETHODCALLTYPE *Release)(rhi_d3d12_library *);
   HRESULT (STDMETHODCALLTYPE *GetPrivateData)(rhi_d3d12_library *, REFGUID, UINT *, void *);
   HRESULT (STDMETHODCALLTYPE *SetPrivateData)(rhi_d3d12_library *, REFGUID, UINT, const void *);
   HRESULT (STDMETHODCALLTYPE *SetPrivateDataInterface)(rhi_d3d12_library *, REFGUID, const IUnknown *);
   HRESULT (STDMETHODCALLTYPE *SetName)(rhi_d3d12_library *, LPCWSTR);
   HRESULT (STDMETHODCALLTYPE *GetDevice)(rhi_d3d12_library *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *StorePipeline)(rhi_d3d12_library *, LPCWSTR, ID3D12PipelineState *);
   HRESULT (STDMETHODCALLTYPE *LoadGraphicsPipeline)(rhi_d3d12_library *, LPCWSTR,
         const D3D12_GRAPHICS_PIPELINE_STATE_DESC *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *LoadComputePipeline)(rhi_d3d12_library *, LPCWSTR,
         const D3D12_COMPUTE_PIPELINE_STATE_DESC *, REFIID, void **);
   SIZE_T (STDMETHODCALLTYPE *GetSerializedSize)(rhi_d3d12_library *);
   HRESULT (STDMETHODCALLTYPE *Serialize)(rhi_d3d12_library *, void *, SIZE_T);
} rhi_d3d12_library_vtbl;
struct rhi_d3d12_library { const rhi_d3d12_library_vtbl *lpVtbl; };

static const GUID rhi_d3d12_iid_library =
   { 0xc64226a8, 0x9201, 0x46af, { 0xb4, 0xcc, 0x53, 0xfb, 0x9f, 0xf7, 0x41, 0x4f } };
static const GUID rhi_d3d12_iid_device1 =
   { 0x77acce80, 0x638e, 0x4e65, { 0x88, 0x95, 0xc1, 0xf2, 0x33, 0x86, 0x86, 0x3e } };

typedef struct rhi_d3d12_pso
{
   uint64_t d3d_key;
   ID3D12PipelineState *d3d_state;
} rhi_d3d12_pso;

/* What a graphics pipeline is made from, and nothing of the driver: the
 * records of the pipelines a session drew with are kept on disk and the
 * pipelines made again from them before the next session's first frame
 * (rhi_d3d12_cache_*). Words only, so that the file is the array. */
typedef struct rhi_d3d12_recipe
{
   uint32_t d3d_key[2];                               /* its hash, low word first */
   uint32_t d3d_pair;                                 /* rhi_d3d_dxil_pairs row */
   uint32_t d3d_words[4];                             /* PipelineState */
   uint32_t d3d_formats[VULKAN_NUM_ATTACHMENTS + 1];  /* DXGI; the last is depth */
   uint32_t d3d_num_color;
   uint32_t d3d_samples;
   uint32_t d3d_instanced;                            /* a bit per attribute */
   uint32_t d3d_attr[VULKAN_NUM_VERTEX_ATTRIBS][3];   /* binding, VkFormat, offset */
} rhi_d3d12_recipe;

#define RHI_D3D12_WARM_THREADS 4
/* What one renderer can ask for ahead (renderer_prepare_pipelines: some
 * sixty); more than this and the rest is made at its draw. */
#define RHI_D3D12_PREPARE_MAX  128
/* Compute programs one round of the threads makes; one over is made at
 * its dispatch. A renderer has some twenty. */
#define RHI_D3D12_WARM_COMPUTES 64

typedef struct rhi_d3d12_heap
{
   ID3D12DescriptorHeap *d3d_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE d3d_cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE d3d_gpu;
   unsigned d3d_stride, d3d_count, d3d_next;
   unsigned *d3d_free;
   unsigned d3d_num_free;
} rhi_d3d12_heap;

typedef struct rhi_d3d12_frame
{
   /* One per command list: an allocator records for one list at a time,
    * and the renderer holds several lists open at once. */
   ID3D12CommandAllocator *d3d_allocators[RHI_D3D12_LISTS];
   ID3D12Resource *d3d_upload[RHI_D3D12_UPLOAD_BLOCKS];
   uint8_t *d3d_upload_map[RHI_D3D12_UPLOAD_BLOCKS];
   D3D12_GPU_VIRTUAL_ADDRESS d3d_upload_va[RHI_D3D12_UPLOAD_BLOCKS];
   unsigned d3d_upload_size[RHI_D3D12_UPLOAD_BLOCKS];
   unsigned d3d_upload_block;       /* the one being filled */
   unsigned d3d_upload_used;        /* of that block */
   rhi_d3d12_heap d3d_more_views[RHI_D3D12_VIEW_HEAPS - 1];
   unsigned d3d_views_heap;         /* the one being filled; 0: its part of the one heap */
   unsigned d3d_views_used;         /* of that heap */
   UINT64 d3d_fence_value;          /* last submit of the frame */
   IUnknown *d3d_garbage[RHI_D3D12_GARBAGE];
   unsigned d3d_num_garbage;
} rhi_d3d12_frame;

/* The descriptors a list's tables point at, by what each is of: its place
 * in the run and kind, the cookie of the view or buffer (or the address of
 * the constants), and the range of it. What was bound last is bound again
 * for most draws, and is then left as it is. */
#define RHI_D3D12_RUN_MAX (4 * VULKAN_NUM_BINDINGS)
typedef struct rhi_d3d12_run
{
   unsigned d3d_count;
   uint32_t d3d_layout;             /* the tables' lengths; 0: nothing bound */
   uint64_t d3d_of[RHI_D3D12_RUN_MAX][3];
} rhi_d3d12_run;

static struct
{
   ID3D12Device *d3d_device;
   ID3D12CommandQueue *d3d_queue;
   ID3D12Fence *d3d_fence;
   HANDLE d3d_event;
   UINT64 d3d_fence_value;
   ID3D12RootSignature *d3d_root;
   rhi_d3d12_heap d3d_rtv, d3d_dsv, d3d_views, d3d_gpu_views, d3d_samplers;
   rhi_d3d12_frame d3d_frames[RHI_D3D12_FRAMES];
   unsigned d3d_frame;
   ID3D12GraphicsCommandList *d3d_lists[RHI_D3D12_LISTS];
   CommandBuffer d3d_cmds[RHI_D3D12_LISTS];
   uint8_t d3d_list_busy[RHI_D3D12_LISTS];
   rhi_d3d12_pso d3d_psos[RHI_D3D12_PSO_SLOTS];
   rhi_d3d12_recipe d3d_recipes[RHI_D3D12_PSO_SLOTS];   /* of the same slot */
   /* The pipelines' file: the records read from it that are still to be
    * built, the driver's library of compiled pipelines, and the bytes the
    * library was made from (which it reads for as long as it lives). */
   rhi_d3d12_library *d3d_library;
   void *d3d_cache_file;
   const rhi_d3d12_recipe *d3d_cache_recipes;
   unsigned d3d_cache_count;
   int d3d_cache_dirty;
   unsigned d3d_waited_at_draw;
   unsigned d3d_made_at_draw;    /* pipelines no list had: compiled at a draw */
   /* Between commandbuffer_prepare_begin and _end
    * commandbuffer_prepare_draw lists pipelines here, for these formats. */
   rhi_d3d12_recipe d3d_prepare_recipes[RHI_D3D12_PREPARE_MAX];
   unsigned d3d_prepare_count;
   DXGI_FORMAT d3d_prepare_formats[VULKAN_NUM_ATTACHMENTS + 1];   /* the last is depth */
   unsigned d3d_prepare_num_color;
   unsigned d3d_prepare_samples;
   CommandBuffer d3d_prepare_saved;
   uint8_t d3d_prepare_kinds[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   /* The listed pipelines are made on threads of their own from the
    * moment the file is read (rhi_d3d12_cache_load) and taken into the
    * table before the first frame, or the first draw if that is sooner
    * (rhi_d3d12_cache_build). Thread k makes records k, k + n, k + 2n...
    * and writes only its own entries of d3d_warm_built; the render
    * thread reads them once the thread has been joined. */
   struct
   {
      sthread_t *d3d_warm_thread;
      unsigned d3d_warm_first, d3d_warm_step;
      int d3d_warm_stored;      /* it put a compile in the library */
   } d3d_warm[RHI_D3D12_WARM_THREADS];
   /* A multisampled attachment's copy for a feedback draw is drawn with
    * this program and this triangle over the target, inside the scissor
    * (device_set_feedback_copy_program, rhi_d3d12_feedback_draw_copy). */
   Program *d3d_copy_program;
   BufferHandle d3d_copy_vb;
   int d3d_in_copy;
   /* An image blit is drawn too, with this program and that triangle
    * (device_set_blit_program, commandbuffer_blit_image). */
   Program *d3d_blit_program;
   int d3d_blit_warned;
   unsigned d3d_warm_threads;
   /* Shares of the list handed out and made: polled in play */
   unsigned d3d_warm_total;
   retro_atomic_int_t d3d_warm_ended;
   ID3D12PipelineState **d3d_warm_built;   /* per record */
   uint8_t *d3d_warm_skip;                 /* per record: not to be made */
   /* The compute programs without a pipeline yet, which the same threads
    * make before the records */
   struct rhi_d3d12_program *d3d_warm_computes[RHI_D3D12_WARM_COMPUTES];
   ID3D12PipelineState *d3d_warm_computes_built[RHI_D3D12_WARM_COMPUTES];
   unsigned d3d_warm_num_computes;
   struct rhi_d3d12_program *d3d_programs;
   uint64_t d3d_sampler_keys[RHI_D3D12_SAMPLER_TABLES];
   unsigned d3d_num_sampler_tables;
   uint8_t *d3d_dxil;
   int d3d_module_of_offset_ready;
   ID3D12Resource *d3d_scratch;      /* row re-pitching for copies */
   UINT64 d3d_scratch_bytes;
   D3D12_RESOURCE_STATES d3d_scratch_state;
   Device *d3d_owner;
   /* Per command list: what the draw needs beyond the shared state. */
   struct
   {
      D3D12_GPU_VIRTUAL_ADDRESS d3d_cb_va[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
      unsigned d3d_cb_size[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
      const ImageView *d3d_color[VULKAN_NUM_ATTACHMENTS];
      const ImageView *d3d_depth;
      unsigned d3d_num_color;
      unsigned d3d_samples;
      int d3d_in_pass;
      /* What the next feedback draw can cover (width 0: not told). */
      VkRect2D d3d_feedback_rect;
      /* A dispatch that reads the image it writes reads a copy: the view
       * read, and what of it is read (width 0: not told). */
      const ImageView *d3d_self_view;
      VkRect2D d3d_self_rect;
      int d3d_tables_dirty;
      rhi_d3d12_run d3d_run[2];             /* graphics, compute */
      UINT64 d3d_sampler_table[2];
      ID3D12DescriptorHeap *d3d_views_bound;
      /* What the root arguments hold, graphics [0] and compute [1]: set
       * again only when different. */
      uint8_t d3d_spec_set[2], d3d_push_set[2];
      uint32_t d3d_spec_last[2][RHI_D3D_SPEC_CB_BYTES / 4];
      uint8_t d3d_push_last[2][VULKAN_PUSH_CONSTANT_SIZE];
      const ImageView *d3d_feedback_view;   /* the attachment a feedback draw reads */
      unsigned d3d_feedback_slot;           /* its set 0 binding, plus one */
      ID3D12PipelineState *d3d_bound_pso;
      int d3d_feedback_drawn;            /* this draw's copy was drawn */
      /* The graphics pipeline as last looked up: kept until the state,
       * the attributes, the program or the pass change. */
      ID3D12PipelineState *d3d_cur_pso;
      unsigned d3d_bound_topology;
      float d3d_bound_factor[4];
      VkViewport d3d_bound_viewport;
      VkRect2D d3d_bound_scissor;
      uint8_t d3d_factor_set, d3d_scissor_set;
      D3D12_GPU_VIRTUAL_ADDRESS d3d_index_va;
      unsigned d3d_index_bytes;
      D3D12_VERTEX_BUFFER_VIEW d3d_vbv[VULKAN_NUM_VERTEX_BUFFERS];
      uint8_t d3d_slot_kind[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   } d3d_cs[RHI_D3D12_LISTS];
   struct
   {
      unsigned d3d_w, d3d_h, d3d_index, d3d_samples;
      VkFormat d3d_vkformat;
      ImageHandle d3d_handle;
   } d3d_transient[8];
} rhi_d3d12;

#define RHI_D3D12_LIST(cb) ((ID3D12GraphicsCommandList *)(cb)->cmd)
#define RHI_D3D12_CS(cb)   (&rhi_d3d12.d3d_cs[(cb) - rhi_d3d12.d3d_cmds])
#define RHI_D3D12_IMAGE(i) ((rhi_d3d12_image *)(uintptr_t)(i)->image)
#define RHI_D3D12_VIEW(v)  ((rhi_d3d12_view *)(uintptr_t)(v)->view)
#define RHI_D3D12_BUFFER(b) ((rhi_d3d12_buffer *)(uintptr_t)(b)->buffer)

/* ------------------------------------------------------------------ */
/* Formats                                                            */

static DXGI_FORMAT rhi_d3d12_format(VkFormat format)
{
   switch (format)
   {
      case VK_FORMAT_R8_UNORM:                 return DXGI_FORMAT_R8_UNORM;
      case VK_FORMAT_R8G8_UNORM:               return DXGI_FORMAT_R8G8_UNORM;
      case VK_FORMAT_R8G8B8A8_UNORM:           return DXGI_FORMAT_R8G8B8A8_UNORM;
      case VK_FORMAT_R8G8B8A8_SRGB:            return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
      case VK_FORMAT_B8G8R8A8_UNORM:           return DXGI_FORMAT_B8G8R8A8_UNORM;
      case VK_FORMAT_R8G8B8A8_UINT:            return DXGI_FORMAT_R8G8B8A8_UINT;
      case VK_FORMAT_R16_UINT:                 return DXGI_FORMAT_R16_UINT;
      case VK_FORMAT_R16_UNORM:                return DXGI_FORMAT_R16_UNORM;
      case VK_FORMAT_R16_SFLOAT:               return DXGI_FORMAT_R16_FLOAT;
      case VK_FORMAT_R16G16_SFLOAT:            return DXGI_FORMAT_R16G16_FLOAT;
      case VK_FORMAT_R16G16B16A16_SFLOAT:      return DXGI_FORMAT_R16G16B16A16_FLOAT;
      case VK_FORMAT_R16G16B16A16_UINT:        return DXGI_FORMAT_R16G16B16A16_UINT;
      case VK_FORMAT_R16G16B16A16_SINT:        return DXGI_FORMAT_R16G16B16A16_SINT;
      case VK_FORMAT_R16G16B16A16_UNORM:       return DXGI_FORMAT_R16G16B16A16_UNORM;
      case VK_FORMAT_R32_UINT:                 return DXGI_FORMAT_R32_UINT;
      case VK_FORMAT_R32_SINT:                 return DXGI_FORMAT_R32_SINT;
      case VK_FORMAT_R32_SFLOAT:               return DXGI_FORMAT_R32_FLOAT;
      case VK_FORMAT_R32G32_SFLOAT:            return DXGI_FORMAT_R32G32_FLOAT;
      case VK_FORMAT_R32G32_UINT:              return DXGI_FORMAT_R32G32_UINT;
      case VK_FORMAT_R32G32B32_SFLOAT:         return DXGI_FORMAT_R32G32B32_FLOAT;
      case VK_FORMAT_R32G32B32_UINT:           return DXGI_FORMAT_R32G32B32_UINT;
      case VK_FORMAT_R32G32B32_SINT:           return DXGI_FORMAT_R32G32B32_SINT;
      case VK_FORMAT_R32G32B32A32_SFLOAT:      return DXGI_FORMAT_R32G32B32A32_FLOAT;
      case VK_FORMAT_R32G32B32A32_UINT:        return DXGI_FORMAT_R32G32B32A32_UINT;
      case VK_FORMAT_R32G32B32A32_SINT:        return DXGI_FORMAT_R32G32B32A32_SINT;
      case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return DXGI_FORMAT_R10G10B10A2_UNORM;
      case VK_FORMAT_B10G11R11_UFLOAT_PACK32:  return DXGI_FORMAT_R11G11B10_FLOAT;
      case VK_FORMAT_D32_SFLOAT:               return DXGI_FORMAT_D32_FLOAT;
      case VK_FORMAT_D16_UNORM:                return DXGI_FORMAT_D16_UNORM;
      case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:     return DXGI_FORMAT_BC1_UNORM;
      case VK_FORMAT_BC2_UNORM_BLOCK:          return DXGI_FORMAT_BC2_UNORM;
      case VK_FORMAT_BC3_UNORM_BLOCK:          return DXGI_FORMAT_BC3_UNORM;
      case VK_FORMAT_BC7_UNORM_BLOCK:          return DXGI_FORMAT_BC7_UNORM;
      default: break;
   }
   return DXGI_FORMAT_UNKNOWN;
}

static int rhi_d3d12_is_depth(VkFormat format)
{
   return format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D16_UNORM;
}

/* ------------------------------------------------------------------ */
/* Descriptor heaps                                                   */

/* These three methods return a struct, which the COM ABI does through a
 * hidden pointer argument; the C headers of MSVC and of mingw-w64
 * disagree on how to spell the call, so it is made by that ABI here. */
typedef void (STDMETHODCALLTYPE *rhi_d3d12_cpu_start_t)(ID3D12DescriptorHeap *,
      D3D12_CPU_DESCRIPTOR_HANDLE *);
typedef void (STDMETHODCALLTYPE *rhi_d3d12_gpu_start_t)(ID3D12DescriptorHeap *,
      D3D12_GPU_DESCRIPTOR_HANDLE *);
typedef void (STDMETHODCALLTYPE *rhi_d3d12_get_desc_t)(ID3D12Resource *,
      D3D12_RESOURCE_DESC *);

static bool rhi_d3d12_heap_init(rhi_d3d12_heap *h, D3D12_DESCRIPTOR_HEAP_TYPE type,
      unsigned count, int shader_visible, int with_free_list)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;
   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumDescriptors = count;
   desc.Flags = shader_visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE
      : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
   memset(h, 0, sizeof(*h));
   if (FAILED(ID3D12Device_CreateDescriptorHeap(rhi_d3d12.d3d_device, &desc,
               &IID_ID3D12DescriptorHeap, (void **)&h->d3d_heap)))
      return false;
   ((rhi_d3d12_cpu_start_t)(void *)h->d3d_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(
         h->d3d_heap, &h->d3d_cpu);
   if (shader_visible)
      ((rhi_d3d12_gpu_start_t)(void *)h->d3d_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart)(
            h->d3d_heap, &h->d3d_gpu);
   h->d3d_stride = ID3D12Device_GetDescriptorHandleIncrementSize(rhi_d3d12.d3d_device, type);
   h->d3d_count = count;
   if (with_free_list)
      h->d3d_free = (unsigned *)malloc(count * sizeof(unsigned));
   return !with_free_list || h->d3d_free != NULL;
}

static unsigned rhi_d3d12_heap_take(rhi_d3d12_heap *h, D3D12_CPU_DESCRIPTOR_HANDLE *out)
{
   unsigned i;
   if (h->d3d_num_free)
      i = h->d3d_free[--h->d3d_num_free];
   else if (h->d3d_next < h->d3d_count)
      i = h->d3d_next++;
   else
   {
      LOGE("[D3D12] out of descriptors\n");
      i = 0;
   }
   out->ptr = h->d3d_cpu.ptr + (SIZE_T)i * h->d3d_stride;
   return i;
}

static void rhi_d3d12_heap_give(rhi_d3d12_heap *h, unsigned i)
{
   h->d3d_free[h->d3d_num_free++] = i;
}

/* ------------------------------------------------------------------ */
/* Frames, garbage, upload memory                                     */

static rhi_d3d12_frame *rhi_d3d12_cur(void)
{
   return &rhi_d3d12.d3d_frames[rhi_d3d12.d3d_frame];
}

/* Released when the frame context that last could have used it comes
 * round again. */
static void rhi_d3d12_defer_release(IUnknown *obj)
{
   rhi_d3d12_frame *f = rhi_d3d12_cur();
   if (!obj)
      return;
   if (f->d3d_num_garbage < RHI_D3D12_GARBAGE)
      f->d3d_garbage[f->d3d_num_garbage++] = obj;
   else
      LOGE("[D3D12] deferred release list full\n");
}

static void rhi_d3d12_wait(UINT64 value)
{
   if (ID3D12Fence_GetCompletedValue(rhi_d3d12.d3d_fence) >= value)
      return;
   ID3D12Fence_SetEventOnCompletion(rhi_d3d12.d3d_fence, value, rhi_d3d12.d3d_event);
   WaitForSingleObject(rhi_d3d12.d3d_event, INFINITE);
}

static void rhi_d3d12_defer_release(IUnknown *obj);

/* Block @block of a frame context's upload memory, at least @bytes
 * large: the one it has, or a new one (a block too small for a single
 * piece is replaced by one that holds it, and released once the GPU is
 * past what it held). */
static bool rhi_d3d12_upload_block(rhi_d3d12_frame *f, unsigned block, unsigned bytes)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   void *map = NULL;
   if (f->d3d_upload[block] && f->d3d_upload_size[block] >= bytes)
      return true;
   if (bytes < RHI_D3D12_UPLOAD_BYTES)
      bytes = RHI_D3D12_UPLOAD_BYTES;
   bytes = (bytes + 0xffffu) & ~0xffffu;
   rhi_d3d12_defer_release((IUnknown *)f->d3d_upload[block]);
   f->d3d_upload[block] = NULL;
   f->d3d_upload_size[block] = 0;
   memset(&heap, 0, sizeof(heap));
   memset(&desc, 0, sizeof(desc));
   heap.Type = D3D12_HEAP_TYPE_UPLOAD;
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = bytes;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(rhi_d3d12.d3d_device, &heap, D3D12_HEAP_FLAG_NONE,
               &desc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource,
               (void **)&f->d3d_upload[block])) ||
         FAILED(ID3D12Resource_Map(f->d3d_upload[block], 0, NULL, &map)) || !map)
   {
      if (f->d3d_upload[block])
         ID3D12Resource_Release(f->d3d_upload[block]);
      f->d3d_upload[block] = NULL;
      return false;
   }
   f->d3d_upload_map[block] = (uint8_t *)map;
   f->d3d_upload_va[block]  = ID3D12Resource_GetGPUVirtualAddress(f->d3d_upload[block]);
   f->d3d_upload_size[block] = bytes;
   return true;
}

/* Memory of this frame context for the GPU to read: where it is mapped,
 * its address, and the buffer and offset for a copy out of it. What was
 * handed out earlier in the frame is never handed out again: a full
 * block is followed by another, large enough for the piece. Only when
 * that cannot be had (out of memory, or all the blocks used) is the
 * block reused, and the frame then draws from overwritten data. */
static void *rhi_d3d12_upload_at(unsigned size, unsigned align, D3D12_GPU_VIRTUAL_ADDRESS *va,
      ID3D12Resource **resource, UINT64 *offset)
{
   rhi_d3d12_frame *f = rhi_d3d12_cur();
   unsigned at = (f->d3d_upload_used + align - 1) & ~(align - 1);
   unsigned block = f->d3d_upload_block;
   if (at + size > f->d3d_upload_size[block])
   {
      at = 0;
      if (block + 1 < RHI_D3D12_UPLOAD_BLOCKS && rhi_d3d12_upload_block(f, block + 1, size))
         f->d3d_upload_block = ++block;
      else
         LOGE("[D3D12] frame upload memory exhausted (%u bytes asked for)\n", size);
   }
   f->d3d_upload_used = at + size;
   *va = f->d3d_upload_va[block] + at;
   if (resource)
   {
      *resource = f->d3d_upload[block];
      *offset   = at;
   }
   return f->d3d_upload_map[block] + at;
}

static void *rhi_d3d12_upload(unsigned size, unsigned align, D3D12_GPU_VIRTUAL_ADDRESS *va)
{
   return rhi_d3d12_upload_at(size, align, va, NULL, NULL);
}

static void rhi_d3d12_transition(ID3D12GraphicsCommandList *list, ID3D12Resource *res,
      D3D12_RESOURCE_STATES *state, D3D12_RESOURCE_STATES to)
{
   D3D12_RESOURCE_BARRIER b;
   if (*state == to)
   {
      if (to == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
      {
         memset(&b, 0, sizeof(b));
         b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
         b.UAV.pResource = res;
         ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
      }
      return;
   }
   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource = res;
   b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b.Transition.StateBefore = *state;
   b.Transition.StateAfter = to;
   ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
   *state = to;
}

static void rhi_d3d12_image_state(CommandBuffer *cb, const Image *image, D3D12_RESOURCE_STATES to)
{
   rhi_d3d12_image *img = RHI_D3D12_IMAGE(image);
   rhi_d3d12_transition(RHI_D3D12_LIST(cb), img->d3d_resource, &img->d3d_state, to);
}

static void rhi_d3d12_buffer_state(CommandBuffer *cb, const Buffer *buffer, D3D12_RESOURCE_STATES to)
{
   rhi_d3d12_buffer *buf = RHI_D3D12_BUFFER(buffer);
   if (!buf->d3d_fixed_state)
      rhi_d3d12_transition(RHI_D3D12_LIST(cb), buf->d3d_resource, &buf->d3d_state, to);
}

#define RHI_D3D12_SHADER_READ (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | \
      D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)

/* ------------------------------------------------------------------ */
/* The shared objects, filled as the Vulkan layer fills them           */

static void buffer_init(struct Buffer *self, Device *device, VkBuffer buffer,
      const DeviceAllocation *alloc, const BufferCreateInfo *info)
{
   self->device = device;
   self->buffer = buffer;
   self->alloc = *alloc;
   self->info = *info;
   counter_init(&self->reference_count);
   cookie_init(&self->cookie_base, device);
}

static void bufferview_init(struct BufferView *self, Device *device, VkBufferView view,
      const BufferViewCreateInfo *create_info)
{
   self->device = device;
   self->view = view;
   self->info = *create_info;
   counter_init(&self->reference_count);
   cookie_init(&self->cookie_base, device);
}

static void imageview_init(struct ImageView *self, Device *device, VkImageView view,
      const ImageViewCreateInfo *info)
{
   memset(self, 0, sizeof(*self));
   self->device = device;
   self->view = view;
   self->info = *info;
   counter_init(&self->reference_count);
   cookie_init(&self->cookie_base, device);
}

static void image_init(struct Image *self, Device *device, VkImage image,
      VkImageView default_view, const DeviceAllocation *alloc, const ImageCreateInfo *create_info)
{
   (void)default_view;
   self->device = device;
   self->image = image;
   self->alloc = *alloc;
   self->create_info = *create_info;
   self->layout_type = Layout_Optimal;
   self->stage_flags = 0;
   self->access_flags = 0;
   counter_init(&self->reference_count);
   cookie_init(&self->cookie_base, device);
   self->view.data = NULL;
}

/* ------------------------------------------------------------------ */
/* Buffers                                                            */

static BufferHandle device_create_buffer(Device *self, const BufferCreateInfo *create_info,
      const void *initial)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   DeviceAllocation alloc;
   rhi_d3d12_buffer *buf = (rhi_d3d12_buffer *)calloc(1, sizeof(*buf));
   Buffer *b;
   void *map = NULL;
   int host = create_info->domain != BufferDomain_Device;
   if (!buf)
      return bh_make(NULL);
   memset(&heap, 0, sizeof(heap));
   memset(&desc, 0, sizeof(desc));
   memset(&alloc, 0, sizeof(alloc));
   if (host)
   {
      /* CPU memory the GPU copies from and to, cached for reading. */
      heap.Type = D3D12_HEAP_TYPE_CUSTOM;
      heap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
      heap.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   }
   else
      heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = (create_info->size + 255) & ~(VkDeviceSize)255;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   /* (also of a host buffer: the readback a shader packs is one) */
   if (create_info->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
      desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
   buf->d3d_state = D3D12_RESOURCE_STATE_COMMON;
   if (FAILED(ID3D12Device_CreateCommittedResource(rhi_d3d12.d3d_device, &heap,
               D3D12_HEAP_FLAG_NONE, &desc, buf->d3d_state, NULL,
               &IID_ID3D12Resource, (void **)&buf->d3d_resource)))
   {
      free(buf);
      return bh_make(NULL);
   }
   buf->d3d_va = ID3D12Resource_GetGPUVirtualAddress(buf->d3d_resource);
   if (host)
   {
      ID3D12Resource_Map(buf->d3d_resource, 0, NULL, &map);
      alloc.host_base = (uint8_t *)map;
      if (initial && map)
         memcpy(map, initial, (size_t)create_info->size);
   }
   alloc.size = (uint32_t)create_info->size;
   b = (Buffer *)object_pool_raw_allocate(&self->handle_pool.buffers);
   buffer_init(b, self, (VkBuffer)(uintptr_t)buf, &alloc, create_info);
   if (!host && initial)
   {
      /* Through this frame's upload memory. */
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      D3D12_GPU_VIRTUAL_ADDRESS va;
      ID3D12Resource *up_res = NULL;
      UINT64 up_at = 0;
      void *src = rhi_d3d12_upload_at((unsigned)create_info->size, 16, &va, &up_res, &up_at);
      memcpy(src, initial, (size_t)create_info->size);
      rhi_d3d12_buffer_state(cbh_get(&cmd), b, D3D12_RESOURCE_STATE_COPY_DEST);
      ID3D12GraphicsCommandList_CopyBufferRegion(RHI_D3D12_LIST(cbh_get(&cmd)),
            buf->d3d_resource, 0, up_res, up_at, create_info->size);
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return bh_make(b);
}

static void rhi_d3d12_buffer_fini(Buffer *buffer)
{
   rhi_d3d12_buffer *buf = RHI_D3D12_BUFFER(buffer);
   if (buf)
   {
      rhi_d3d12_defer_release((IUnknown *)buf->d3d_resource);
      free(buf);
   }
}

static void buffer_release_reference(struct Buffer *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffers;
      rhi_d3d12_buffer_fini(self);
      object_pool_raw_free(pool, self);
   }
}

static bool device_host_buffer_is_cached(Device *self, const Buffer *buffer)
{
   (void)self;
   return buffer->alloc.host_base != NULL;
}

static void *deviceallocator_map_memory(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, MemoryAccessFlags flags)
{
   (void)self; (void)flags;
   return alloc->host_base;
}

static void deviceallocator_unmap_memory(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, MemoryAccessFlags flags)
{
   (void)self; (void)alloc; (void)flags;
}

static void deviceallocator_flush(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   (void)self; (void)alloc; (void)start; (void)bytes;
}

static bool deviceallocator_invalidate(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   (void)self; (void)alloc; (void)start; (void)bytes;
   return true;
}

/* A texel buffer read by a shader (samplerBuffer). */
static BufferViewHandle device_create_buffer_view(Device *self, const BufferViewCreateInfo *view_info)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   rhi_d3d12_view *v = (rhi_d3d12_view *)calloc(1, sizeof(*v));
   BufferView *bv;
   BufferViewHandle h;
   unsigned texel = tfl_format_block_size(view_info->format);
   h.data = NULL;
   if (!v || !texel)
      return h;
   memset(&srv, 0, sizeof(srv));
   srv.Format = rhi_d3d12_format(view_info->format);
   srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Buffer.FirstElement = view_info->offset / texel;
   srv.Buffer.NumElements = (UINT)(view_info->range / texel);
   v->d3d_srv_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_views, &v->d3d_srv);
   v->d3d_kinds = 1;
   ID3D12Device_CreateShaderResourceView(rhi_d3d12.d3d_device,
         RHI_D3D12_BUFFER(view_info->buffer)->d3d_resource, &srv, v->d3d_srv);
   bv = (BufferView *)object_pool_raw_allocate(&self->handle_pool.buffer_views);
   bufferview_init(bv, self, (VkBufferView)(uintptr_t)v, view_info);
   h.data = bv;
   return h;
}

static void rhi_d3d12_view_free(rhi_d3d12_view *v)
{
   if (!v)
      return;
   if (v->d3d_kinds & 1) rhi_d3d12_heap_give(&rhi_d3d12.d3d_views, v->d3d_srv_index);
   if (v->d3d_kinds & 2) rhi_d3d12_heap_give(&rhi_d3d12.d3d_views, v->d3d_uav_index);
   if (v->d3d_kinds & 4) rhi_d3d12_heap_give(&rhi_d3d12.d3d_rtv, v->d3d_rtv_index);
   if (v->d3d_kinds & 8) rhi_d3d12_heap_give(&rhi_d3d12.d3d_dsv, v->d3d_dsv_index);
   if (v->d3d_kinds & 16) rhi_d3d12_heap_give(&rhi_d3d12.d3d_views, v->d3d_shadow_index);
   free(v);
}

static void bufferview_release_reference(struct BufferView *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffer_views;
      rhi_d3d12_view_free((rhi_d3d12_view *)(uintptr_t)self->view);
      object_pool_raw_free(pool, self);
   }
}

/* ------------------------------------------------------------------ */
/* Images                                                             */

static rhi_d3d12_view *rhi_d3d12_view_make(const Image *image, VkFormat format,
      unsigned base_level, unsigned levels)
{
   rhi_d3d12_image *img = RHI_D3D12_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   rhi_d3d12_view *v = (rhi_d3d12_view *)calloc(1, sizeof(*v));
   DXGI_FORMAT fmt = rhi_d3d12_format(format);
   int depth = rhi_d3d12_is_depth(ci->format);
   int ms = ci->samples > 1;
   int vol = ci->type == VK_IMAGE_TYPE_3D;
   if (!v)
      return NULL;
   v->d3d_image = img;
   if (ci->usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT))
   {
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      memset(&srv, 0, sizeof(srv));
      srv.Format = depth ? DXGI_FORMAT_R32_FLOAT : fmt;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      if (ms)
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
      else if (vol)
      {
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
         srv.Texture3D.MostDetailedMip = base_level;
         srv.Texture3D.MipLevels = levels;
      }
      else
      {
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Texture2D.MostDetailedMip = base_level;
         srv.Texture2D.MipLevels = levels;
      }
      if (!depth || ci->format == VK_FORMAT_D32_SFLOAT)
      {
         v->d3d_srv_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_views, &v->d3d_srv);
         v->d3d_kinds |= 1;
         ID3D12Device_CreateShaderResourceView(rhi_d3d12.d3d_device, img->d3d_resource,
               &srv, v->d3d_srv);
      }
   }
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && !ms)
   {
      D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
      memset(&uav, 0, sizeof(uav));
      uav.Format = fmt;
      uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
      uav.Texture2D.MipSlice = base_level;
      v->d3d_uav_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_views, &v->d3d_uav);
      v->d3d_kinds |= 2;
      ID3D12Device_CreateUnorderedAccessView(rhi_d3d12.d3d_device, img->d3d_resource,
            NULL, &uav, v->d3d_uav);
   }
   if (ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
   {
      D3D12_RENDER_TARGET_VIEW_DESC rtv;
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = fmt;
      rtv.ViewDimension = ms ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
      if (!ms)
         rtv.Texture2D.MipSlice = base_level;
      v->d3d_rtv_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_rtv, &v->d3d_rtv);
      v->d3d_kinds |= 4;
      ID3D12Device_CreateRenderTargetView(rhi_d3d12.d3d_device, img->d3d_resource,
            &rtv, v->d3d_rtv);
   }
   if (ci->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
   {
      D3D12_DEPTH_STENCIL_VIEW_DESC dsv;
      memset(&dsv, 0, sizeof(dsv));
      dsv.Format = fmt;
      dsv.ViewDimension = ms ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
      v->d3d_dsv_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_dsv, &v->d3d_dsv);
      v->d3d_kinds |= 8;
      ID3D12Device_CreateDepthStencilView(rhi_d3d12.d3d_device, img->d3d_resource,
            &dsv, v->d3d_dsv);
   }
   return v;
}

static Image *rhi_d3d12_image_make(Device *self, const ImageCreateInfo *ci)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   D3D12_CLEAR_VALUE clear, *pclear = NULL;
   DeviceAllocation alloc;
   rhi_d3d12_image *img = (rhi_d3d12_image *)calloc(1, sizeof(*img));
   rhi_d3d12_view *view;
   Image *image;
   int depth = rhi_d3d12_is_depth(ci->format);
   if (!img)
      return NULL;
   memset(&heap, 0, sizeof(heap));
   memset(&desc, 0, sizeof(desc));
   memset(&alloc, 0, sizeof(alloc));
   memset(&clear, 0, sizeof(clear));
   heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   img->d3d_format = rhi_d3d12_format(ci->format);
   desc.Dimension = ci->type == VK_IMAGE_TYPE_3D ? D3D12_RESOURCE_DIMENSION_TEXTURE3D
      : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = ci->width;
   desc.Height = ci->height;
   desc.DepthOrArraySize = (UINT16)(ci->type == VK_IMAGE_TYPE_3D ? ci->depth : ci->layers);
   desc.MipLevels = (UINT16)ci->levels;
   /* A depth image that is also sampled is typeless underneath. */
   desc.Format = (depth && ci->format == VK_FORMAT_D32_SFLOAT) ? DXGI_FORMAT_R32_TYPELESS
      : img->d3d_format;
   desc.SampleDesc.Count = ci->samples ? (UINT)ci->samples : 1;
   /* (a multisampled image has to be one or the other, even one that is
    * only copied, as a savestate's is) */
   if ((ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || (desc.SampleDesc.Count > 1 && !depth))
      desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
   if (ci->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && desc.SampleDesc.Count == 1)
      desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
   if (depth)
   {
      clear.Format = img->d3d_format;
      clear.DepthStencil.Depth = 1.0f;
      pclear = &clear;
   }
   img->d3d_state = D3D12_RESOURCE_STATE_COMMON;
   if (img->d3d_format == DXGI_FORMAT_UNKNOWN ||
         FAILED(ID3D12Device_CreateCommittedResource(rhi_d3d12.d3d_device, &heap,
               D3D12_HEAP_FLAG_NONE, &desc, img->d3d_state, pclear,
               &IID_ID3D12Resource, (void **)&img->d3d_resource)))
   {
      LOGE("[D3D12] image %ux%u format %d failed\n", ci->width, ci->height, (int)ci->format);
      free(img);
      return NULL;
   }
   image = (Image *)object_pool_raw_allocate(&self->handle_pool.images);
   image_init(image, self, (VkImage)(uintptr_t)img, VK_NULL_HANDLE, &alloc, ci);
   view = rhi_d3d12_view_make(image, ci->format, 0, ci->levels);
   if (view)
   {
      ImageViewCreateInfo info;
      ImageView *iv = (ImageView *)object_pool_raw_allocate(&self->handle_pool.image_views);
      image_view_create_info_defaults(&info);
      info.image = image;
      info.format = ci->format;
      info.base_level = 0;
      info.levels = ci->levels;
      info.base_layer = 0;
      info.layers = ci->layers;
      imageview_init(iv, self, (VkImageView)(uintptr_t)view, &info);
      image->view = iv_make(iv);
   }
   return image;
}

/* Rows of texels into a subresource, through this frame's upload memory
 * at the row pitch D3D12 wants; those of a 3D texture slice after slice. */
static void rhi_d3d12_upload_level(CommandBuffer *cb, const Image *image, unsigned level,
      const uint8_t *src, unsigned src_pitch, unsigned x, unsigned y,
      unsigned width, unsigned height, unsigned depth)
{
   rhi_d3d12_image *img = RHI_D3D12_IMAGE(image);
   unsigned texel = tfl_format_block_size(image->create_info.format);
   unsigned bytes = width * texel, pitch = (bytes + 255) & ~255u, row;
   D3D12_GPU_VIRTUAL_ADDRESS va;
   ID3D12Resource *up_res = NULL;
   UINT64 up_at = 0;
   uint8_t *dst = (uint8_t *)rhi_d3d12_upload_at(pitch * height * depth, 512, &va, &up_res, &up_at);
   D3D12_TEXTURE_COPY_LOCATION to, from;
   for (row = 0; row < height * depth; row++)
      memcpy(dst + row * pitch, src + row * src_pitch, bytes);
   memset(&to, 0, sizeof(to));
   memset(&from, 0, sizeof(from));
   to.pResource = img->d3d_resource;
   to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   to.SubresourceIndex = level;
   from.pResource = up_res;
   from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   from.PlacedFootprint.Offset = up_at;
   from.PlacedFootprint.Footprint.Format = img->d3d_format;
   from.PlacedFootprint.Footprint.Width = width;
   from.PlacedFootprint.Footprint.Height = height;
   from.PlacedFootprint.Footprint.Depth = depth;
   from.PlacedFootprint.Footprint.RowPitch = pitch;
   rhi_d3d12_image_state(cb, image, D3D12_RESOURCE_STATE_COPY_DEST);
   ID3D12GraphicsCommandList_CopyTextureRegion(RHI_D3D12_LIST(cb), &to, x, y, 0, &from, NULL);
}

static ImageHandle device_create_image(Device *self, const ImageCreateInfo *create_info,
      const ImageInitialData *initial)
{
   Image *image = rhi_d3d12_image_make(self, create_info);
   if (image && initial && initial[0].data)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned texel = tfl_format_block_size(create_info->format), level;
      for (level = 0; level < create_info->levels && initial[level].data; level++)
      {
         unsigned w = create_info->width >> level, h = create_info->height >> level;
         unsigned rl = initial[level].row_length;
         unsigned d = create_info->type == VK_IMAGE_TYPE_3D ? create_info->depth >> level : 1;
         if (!w) w = 1;
         if (!h) h = 1;
         if (!d) d = 1;
         rhi_d3d12_upload_level(cbh_get(&cmd), image, level,
               (const uint8_t *)initial[level].data, (rl ? rl : w) * texel, 0, 0, w, h, d);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

static ImageHandle device_create_image_from_staging_buffer(Device *self,
      const ImageCreateInfo *create_info, const InitialImageBuffer *buffer)
{
   Image *image = rhi_d3d12_image_make(self, create_info);
   const Buffer *src = bh_get(&buffer->buffer);
   if (image && src && src->alloc.host_base)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned texel = tfl_format_block_size(create_info->format), i;
      for (i = 0; i < buffer->num_blits; i++)
      {
         const VkBufferImageCopy *c = &buffer->blits[i];
         unsigned rl = c->bufferRowLength ? c->bufferRowLength : c->imageExtent.width;
         rhi_d3d12_upload_level(cbh_get(&cmd), image, c->imageSubresource.mipLevel,
               src->alloc.host_base + c->bufferOffset, rl * texel,
               (unsigned)c->imageOffset.x, (unsigned)c->imageOffset.y,
               c->imageExtent.width, c->imageExtent.height,
               c->imageExtent.depth ? c->imageExtent.depth : 1);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

static ImageViewHandle device_create_image_view(Device *self, const ImageViewCreateInfo *create_info)
{
   ImageViewHandle h;
   rhi_d3d12_view *view = rhi_d3d12_view_make(create_info->image, create_info->format,
         create_info->base_level, create_info->levels);
   h.data = NULL;
   if (view)
   {
      ImageView *iv = (ImageView *)object_pool_raw_allocate(&self->handle_pool.image_views);
      imageview_init(iv, self, (VkImageView)(uintptr_t)view, create_info);
      h.data = iv;
   }
   return h;
}

static void imageview_release_reference(struct ImageView *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.image_views;
      rhi_d3d12_view_free(RHI_D3D12_VIEW(self));
      object_pool_raw_free(pool, self);
   }
}

static void image_release_reference(struct Image *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.images;
      rhi_d3d12_image *img = RHI_D3D12_IMAGE(self);
      {
         unsigned level;
         for (level = 0; level < RHI_D3D12_BLIT_LEVELS; level++)
            if (img->d3d_level_rtv_made & (1u << level))
               rhi_d3d12_heap_give(&rhi_d3d12.d3d_rtv, img->d3d_level_rtv_index[level]);
      }
      if (self->view.data)
         imageview_release_reference(self->view.data);
      if (img)
      {
         rhi_d3d12_defer_release((IUnknown *)img->d3d_resource);
      {
         if (img->d3d_shadow_has_rtv)
            rhi_d3d12_heap_give(&rhi_d3d12.d3d_rtv, img->d3d_shadow_rtv_index);
         rhi_d3d12_defer_release((IUnknown *)img->d3d_shadow);
      }
         free(img);
      }
      object_pool_raw_free(pool, self);
   }
}

static VkFormat device_get_default_depth_format(Device *self)
{
   (void)self;
   return VK_FORMAT_D32_SFLOAT;
}

static bool device_image_format_is_supported(Device *self, VkFormat format,
      VkFormatFeatureFlags required, VkImageTiling tiling)
{
   D3D12_FEATURE_DATA_FORMAT_SUPPORT fs;
   (void)self; (void)tiling;
   memset(&fs, 0, sizeof(fs));
   fs.Format = rhi_d3d12_format(format);
   if (fs.Format == DXGI_FORMAT_UNKNOWN ||
         FAILED(ID3D12Device_CheckFeatureSupport(rhi_d3d12.d3d_device,
               D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))))
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD))
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_BLENDABLE))
      return false;
   if ((required & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL))
      return false;
   if ((required & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) &&
         !(fs.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW))
      return false;
   return true;
}

static bool device_get_image_format_properties(Device *self, VkFormat format,
      VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage,
      VkImageCreateFlags flags, VkImageFormatProperties *properties)
{
   D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS ms;
   unsigned s;
   (void)type; (void)usage; (void)flags;
   if (!device_image_format_is_supported(self, format, 0, tiling))
      return false;
   memset(properties, 0, sizeof(*properties));
   properties->maxExtent.width = properties->maxExtent.height = 16384;
   properties->maxExtent.depth = 2048;
   properties->maxMipLevels = 15;
   properties->maxArrayLayers = 2048;
   properties->sampleCounts = VK_SAMPLE_COUNT_1_BIT;
   for (s = 2; s <= 16; s *= 2)
   {
      memset(&ms, 0, sizeof(ms));
      ms.Format = rhi_d3d12_format(format);
      ms.SampleCount = s;
      if (SUCCEEDED(ID3D12Device_CheckFeatureSupport(rhi_d3d12.d3d_device,
                  D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &ms, sizeof(ms))) &&
            ms.NumQualityLevels)
         properties->sampleCounts |= s;
   }
   return true;
}

/* ------------------------------------------------------------------ */
/* Command buffers, submission, fences                                */

static void commandbuffer_begin_context(struct CommandBuffer *self)
{
   self->dirty = ~0u;
   self->dirty_sets = ~0u;
   self->dirty_vbos = ~0u;
   self->current_pipeline = VK_NULL_HANDLE;
   self->current_pipeline_layout = VK_NULL_HANDLE;
   self->current_layout = NULL;
   self->current_program = NULL;
   memset(self->bindings.cookies, 0, sizeof(self->bindings.cookies));
   memset(self->bindings.secondary_cookies, 0, sizeof(self->bindings.secondary_cookies));
   memset(self->vbo.buffers, 0, sizeof(self->vbo.buffers));
   RHI_D3D12_CS(self)->d3d_bound_pso = NULL;
   RHI_D3D12_CS(self)->d3d_cur_pso = NULL;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

static rhi_d3d12_heap *rhi_d3d12_views_heap(rhi_d3d12_frame *f)
{
   return f->d3d_views_heap ? &f->d3d_more_views[f->d3d_views_heap - 1] : &rhi_d3d12.d3d_gpu_views;
}

/* The heap the next tables are in. The ones set before are no longer. */
static void rhi_d3d12_bind_heaps(CommandBuffer *cb, const rhi_d3d12_heap *views)
{
   ID3D12DescriptorHeap *heaps[2];
   unsigned i;
   if (RHI_D3D12_CS(cb)->d3d_views_bound == views->d3d_heap)
      return;
   heaps[0] = views->d3d_heap;
   heaps[1] = rhi_d3d12.d3d_samplers.d3d_heap;
   ID3D12GraphicsCommandList_SetDescriptorHeaps(RHI_D3D12_LIST(cb), 2, heaps);
   RHI_D3D12_CS(cb)->d3d_views_bound = views->d3d_heap;
   for (i = 0; i < 2; i++)
   {
      RHI_D3D12_CS(cb)->d3d_run[i].d3d_layout = 0;
      RHI_D3D12_CS(cb)->d3d_sampler_table[i]  = 0;
   }
   RHI_D3D12_CS(cb)->d3d_tables_dirty = 1;
}

static CommandBufferHandle device_request_command_buffer(Device *self, CommandBufferType type)
{
   CommandBufferHandle h;
   unsigned i;
   h.data = NULL;
   for (i = 0; i < RHI_D3D12_LISTS; i++)
      if (!rhi_d3d12.d3d_list_busy[i])
         break;
   if (i == RHI_D3D12_LISTS)
   {
      LOGE("[D3D12] out of command lists\n");
      return h;
   }
   if (FAILED(ID3D12GraphicsCommandList_Reset(rhi_d3d12.d3d_lists[i],
               rhi_d3d12_cur()->d3d_allocators[i], NULL)))
   {
      self->submission_failed = true;
      return h;
   }
   rhi_d3d12.d3d_list_busy[i] = 1;
   h.data = &rhi_d3d12.d3d_cmds[i];
   memset(h.data, 0, sizeof(*h.data));
   memset(&rhi_d3d12.d3d_cs[i], 0, sizeof(rhi_d3d12.d3d_cs[i]));
   h.data->device = self;
   h.data->cmd = (VkCommandBuffer)rhi_d3d12.d3d_lists[i];
   h.data->type = type;
   counter_init(&h.data->reference_count);
   rhi_d3d12_bind_heaps(h.data, rhi_d3d12_views_heap(rhi_d3d12_cur()));
   ID3D12GraphicsCommandList_SetGraphicsRootSignature(rhi_d3d12.d3d_lists[i], rhi_d3d12.d3d_root);
   ID3D12GraphicsCommandList_SetComputeRootSignature(rhi_d3d12.d3d_lists[i], rhi_d3d12.d3d_root);
   commandbuffer_begin_context(h.data);
   return h;
}

static void commandbuffer_release_reference(struct CommandBuffer *self)
{
   if (counter_release(&self->reference_count))
   {
      /* Dropped without a submit: close it so that it can be reset. */
      unsigned i = (unsigned)(self - rhi_d3d12.d3d_cmds);
      if (rhi_d3d12.d3d_list_busy[i])
      {
         ID3D12GraphicsCommandList_Close(RHI_D3D12_LIST(self));
         rhi_d3d12.d3d_list_busy[i] = 0;
      }
   }
}

/* The frame's image, from when the glue names it until it is handed to
 * the frontend, and the state the frontend wants it in. The commands
 * that draw it are still being recorded when it is named: the next
 * submit ends with its move to that state, so the hand-over costs no
 * command list of its own. */
static rhi_d3d12_image *rhi_d3d12_frame_image;
static D3D12_RESOURCE_STATES rhi_d3d12_frame_state;
static int rhi_d3d12_frame_moved;

static void device_submit(Device *self, CommandBufferHandle *cmd, Fence *fence,
      unsigned semaphore_count, Semaphore *semaphores)
{
   CommandBuffer *cb = cbh_get(cmd);
   ID3D12CommandList *list;
   unsigned i;
   (void)semaphore_count; (void)semaphores;
   if (!cb)
      return;
   i = (unsigned)(cb - rhi_d3d12.d3d_cmds);
   list = (ID3D12CommandList *)RHI_D3D12_LIST(cb);
   if (rhi_d3d12_frame_image && !rhi_d3d12_frame_moved)
   {
      rhi_d3d12_transition(RHI_D3D12_LIST(cb), rhi_d3d12_frame_image->d3d_resource,
            &rhi_d3d12_frame_image->d3d_state, rhi_d3d12_frame_state);
      rhi_d3d12_frame_moved = 1;
   }
   if (FAILED(ID3D12GraphicsCommandList_Close(RHI_D3D12_LIST(cb))))
      self->submission_failed = true;
   else
   {
      ID3D12CommandQueue_ExecuteCommandLists(rhi_d3d12.d3d_queue, 1, &list);
      rhi_d3d12.d3d_fence_value++;
      ID3D12CommandQueue_Signal(rhi_d3d12.d3d_queue, rhi_d3d12.d3d_fence,
            rhi_d3d12.d3d_fence_value);
      rhi_d3d12_cur()->d3d_fence_value = rhi_d3d12.d3d_fence_value;
   }
   rhi_d3d12.d3d_list_busy[i] = 0;
   cmd->data = NULL;
   if (fence)
   {
      FenceHolder *holder = (FenceHolder *)object_pool_raw_allocate(&self->handle_pool.fences);
      holder->device = self;
      holder->fence = (VkFence)(uintptr_t)rhi_d3d12.d3d_fence_value;
      counter_init(&holder->reference_count);
      fence->data = holder;
   }
}

static void device_submit_queue(Device *self, CommandBufferType type, VkFence *fence,
      unsigned semaphore_count, Semaphore *semaphores)
{
   (void)self; (void)type; (void)fence; (void)semaphore_count; (void)semaphores;
}

static void device_flush_frame_nolock(Device *self) { (void)self; }
static void device_sync_buffer_blocks(Device *self) { (void)self; }

static void device_wait_idle_nolock(Device *self)
{
   (void)self;
   rhi_d3d12_wait(rhi_d3d12.d3d_fence_value);
}

/* The readback's wait: the one place the CPU waits for the GPU. */
static bool fence_wait(Fence *fence)
{
   FenceHolder *holder = fence_get(fence);
   if (!holder)
      return false;
   rhi_d3d12_wait((UINT64)(uintptr_t)holder->fence);
   return true;
}

static void fenceholder_release_reference(struct FenceHolder *self)
{
   if (counter_release(&self->reference_count))
      object_pool_raw_free(&self->device->handle_pool.fences, self);
}

/* The next frame context: wait for its last use, release what it held. */
static void rhi_d3d12_next_frame(void)
{
   rhi_d3d12_frame *f;
   unsigned i;
   rhi_d3d12.d3d_frame = (rhi_d3d12.d3d_frame + 1) % RHI_D3D12_FRAMES;
   f = rhi_d3d12_cur();
   rhi_d3d12_wait(f->d3d_fence_value);
   for (i = 0; i < f->d3d_num_garbage; i++)
      IUnknown_Release(f->d3d_garbage[i]);
   f->d3d_num_garbage = 0;
   f->d3d_upload_used = 0;
   f->d3d_upload_block = 0;
   f->d3d_views_heap = 0;
   f->d3d_views_used = 0;
   for (i = 0; i < RHI_D3D12_LISTS; i++)
      ID3D12CommandAllocator_Reset(f->d3d_allocators[i]);
   if (rhi_d3d12.d3d_owner)
      rhi_d3d12.d3d_owner->frame_context_index = rhi_d3d12.d3d_frame;
}

/* ------------------------------------------------------------------ */
/* Programs                                                           */

/* The shared renderer names a module by its SPIR-V (VK_SPIRV(name), an
 * offset into the unpacked pack); the D3D shader of that name is found
 * through the file modules.h gives for it. */
static int rhi_d3d12_module(const uint32_t *code)
{
   static const struct { unsigned d3d_off; const char *d3d_file; } mods[] = {
#define VK_SPIRV_MODULE(name, file) { VK_SPIRV_OFF_##name, file },
#include "shaders_vulkan/prebuilt/modules.h"
#undef VK_SPIRV_MODULE
      { 0, NULL }
   };
   unsigned off, i, j;
   if (code == upscaler_texels_vert)
      return RHI_D3D_SHADER_upscaler_texels_vert;
   if (code == upscaler_texels_frag)
      return RHI_D3D_SHADER_upscaler_texels_frag;
   off = (unsigned)(code - vk_spirv_words);
   for (i = 0; mods[i].d3d_file; i++)
      if (mods[i].d3d_off == off)
      {
         size_t n = strlen(mods[i].d3d_file) - 4;   /* less ".inc" */
         for (j = 0; j < RHI_D3D_NUM_SHADERS; j++)
            if (strlen(rhi_d3d_shader_names[j]) == n &&
                  !memcmp(rhi_d3d_shader_names[j], mods[i].d3d_file, n))
               return (int)j;
      }
   return -1;
}

static void rhi_d3d12_program_layout(rhi_d3d12_program *p)
{
   int ids[2];
   unsigned n = 0, s, i;
   if (p->d3d_cs >= 0)
      ids[n++] = p->d3d_cs;
   else
   {
      ids[n++] = p->d3d_vs;
      ids[n++] = p->d3d_ps;
   }
   for (s = 0; s < n; s++)
   {
      const struct rhi_d3d_shader_specs *sp = &rhi_d3d_shader_specs[ids[s]];
      const struct rhi_d3d_shader_info *info = &rhi_d3d_shader_infos[ids[s]];
      for (i = 0; i < sp->num; i++)
         p->d3d_spec_defaults[sp->defaults[i].id] = sp->defaults[i].value;
      for (i = 0; i < info->num_bindings; i++)
      {
         const struct rhi_d3d_binding *b = &info->bindings[i];
         uint8_t top = (uint8_t)(b->binding + 1);
         if (b->kind == RHI_D3D_BIND_SPEC)
            p->d3d_reads_spec = 1;
         else if (b->kind == RHI_D3D_BIND_PUSH)
            p->d3d_reads_push = 1;
         else if (b->set == 1 && b->kind == RHI_D3D_BIND_CB)
         {
            if (top > p->d3d_cbv1_n) p->d3d_cbv1_n = top;
         }
         else if (b->set != 0)
            continue;
         else if (b->kind == RHI_D3D_BIND_TEX || b->kind == RHI_D3D_BIND_SUBPASS)
         {
            if (top > p->d3d_srv_n) p->d3d_srv_n = top;
            p->d3d_srv_mask |= (uint16_t)(1u << b->binding);
         }
         else if (b->kind == RHI_D3D_BIND_UAV)
         {
            if (top > p->d3d_uav_n) p->d3d_uav_n = top;
         }
         else if (b->kind == RHI_D3D_BIND_CB)
         {
            if (top > p->d3d_cbv_n) p->d3d_cbv_n = top;
         }
      }
   }
}

/* A renderer asks for all its programs, and so does the next one after a
 * change of scale: a program is made once. */
static rhi_d3d12_program *rhi_d3d12_program_find(int vs, int ps, int cs)
{
   rhi_d3d12_program *p;
   for (p = rhi_d3d12.d3d_programs; p; p = p->d3d_next_program)
      if (p->d3d_vs == vs && p->d3d_ps == ps && p->d3d_cs == cs)
         return p;
   return NULL;
}

static Program *device_request_program_graphics_code(Device *self,
      const uint32_t *vertex_data, size_t vertex_size, const ShaderModuleInfo *vertex_info,
      const uint32_t *fragment_data, size_t fragment_size, const ShaderModuleInfo *fragment_info)
{
   const int vs = rhi_d3d12_module(vertex_data);
   const int ps = rhi_d3d12_module(fragment_data);
   rhi_d3d12_program *p = rhi_d3d12_program_find(vs, ps, -1);
   unsigned i;
   (void)vertex_size; (void)vertex_info; (void)fragment_size; (void)fragment_info;
   if (p)
      return &p->base;
   if (!(p = (rhi_d3d12_program *)calloc(1, sizeof(*p))))
      return NULL;
   p->base.device = self;
   p->d3d_cs = -1;
   p->d3d_vs = vs;
   p->d3d_ps = ps;
   for (i = 0; i < RHI_D3D_NUM_PAIRS; i++)
      if ((int)rhi_d3d_dxil_pairs[i][0] == p->d3d_vs && (int)rhi_d3d_dxil_pairs[i][1] == p->d3d_ps)
      {
         p->d3d_pair = i;
         p->d3d_code[0] = rhi_d3d12.d3d_dxil + rhi_d3d_dxil_pairs[i][2];
         p->d3d_code_size[0] = rhi_d3d_dxil_pairs[i][3];
         p->d3d_code[1] = rhi_d3d12.d3d_dxil + rhi_d3d_dxil_pairs[i][4];
         p->d3d_code_size[1] = rhi_d3d_dxil_pairs[i][5];
         rhi_d3d12_program_layout(p);
         p->d3d_next_program = rhi_d3d12.d3d_programs;
         rhi_d3d12.d3d_programs = p;
         return &p->base;
      }
   LOGE("[D3D12] no DXIL for the program of modules %d and %d\n", p->d3d_vs, p->d3d_ps);
   free(p);
   return NULL;
}

static Program *device_request_program_compute_code(Device *self,
      const uint32_t *compute_data, size_t compute_size, const ShaderModuleInfo *compute_info)
{
   const int cs = rhi_d3d12_module(compute_data);
   rhi_d3d12_program *p = rhi_d3d12_program_find(-1, -1, cs);
   (void)compute_size; (void)compute_info;
   if (p)
      return &p->base;
   if (!(p = (rhi_d3d12_program *)calloc(1, sizeof(*p))))
      return NULL;
   p->base.device = self;
   p->d3d_vs = p->d3d_ps = -1;
   p->d3d_cs = cs;
   if (p->d3d_cs < 0 || !rhi_d3d_dxil_blobs[p->d3d_cs][1])
   {
      LOGE("[D3D12] no DXIL for compute module %d\n", p->d3d_cs);
      free(p);
      return NULL;
   }
   p->d3d_code[0] = rhi_d3d12.d3d_dxil + rhi_d3d_dxil_blobs[p->d3d_cs][0];
   p->d3d_code_size[0] = rhi_d3d_dxil_blobs[p->d3d_cs][1];
   /* (its pipeline: rhi_d3d12_warm_start, or the dispatch before that) */
   rhi_d3d12_program_layout(p);
   p->d3d_next_program = rhi_d3d12.d3d_programs;
   rhi_d3d12.d3d_programs = p;
   return &p->base;
}

static void commandbuffer_set_program(struct CommandBuffer *self, Program *program)
{
   if (self->current_program == program)
      return;
   self->current_program = program;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_PIPELINE_BIT |
         COMMAND_BUFFER_DIRTY_PUSH_CONSTANTS_BIT | COMMAND_BUFFER_DYNAMIC_BITS);
   self->dirty_sets = ~0u;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Bindings                                                           */

static void commandbuffer_set_texture_view_stock(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view, StockSampler stock)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->image.fp.imageView = (VkImageView)(uintptr_t)view;
   b->image.fp.sampler = (VkSampler)(uintptr_t)((unsigned)stock + 1);
   b->image.integer = b->image.fp;
   RHI_D3D12_CS(self)->d3d_slot_kind[set][binding] = 1;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

static void commandbuffer_set_storage_texture(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->image.fp.imageView = (VkImageView)(uintptr_t)view;
   b->image.fp.sampler = VK_NULL_HANDLE;
   RHI_D3D12_CS(self)->d3d_slot_kind[set][binding] = 3;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   RHI_D3D12_CS(self)->d3d_self_rect.extent.width = 0;
}

static void commandbuffer_set_buffer_view(struct CommandBuffer *self, unsigned set,
      unsigned binding, const BufferView *view)
{
   self->bindings.bindings[set][binding].buffer_view = (VkBufferView)(uintptr_t)view;
   RHI_D3D12_CS(self)->d3d_slot_kind[set][binding] = 2;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

static void commandbuffer_set_storage_buffer(struct CommandBuffer *self, unsigned set,
      unsigned binding, const Buffer *buffer, VkDeviceSize offset, VkDeviceSize range)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->buffer.buffer = (VkBuffer)(uintptr_t)buffer;
   b->buffer.offset = offset;
   b->buffer.range = range;
   RHI_D3D12_CS(self)->d3d_slot_kind[set][binding] = 4;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

/* Input attachments are read from a copy of the attachment made before
 * the draw (a render target cannot be read while it is drawn to). */
static void commandbuffer_set_input_attachments(struct CommandBuffer *self, unsigned set,
      unsigned start_binding)
{
   ResourceBinding *b = &self->bindings.bindings[set][start_binding];
   b->image.fp.imageView = (VkImageView)(uintptr_t)RHI_D3D12_CS(self)->d3d_color[0];
   b->image.fp.sampler = VK_NULL_HANDLE;
   RHI_D3D12_CS(self)->d3d_slot_kind[set][start_binding] = 5;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   RHI_D3D12_CS(self)->d3d_feedback_rect.extent.width = 0;
   RHI_D3D12_CS(self)->d3d_feedback_view = RHI_D3D12_CS(self)->d3d_color[0];
   RHI_D3D12_CS(self)->d3d_feedback_slot = set == 0 ? start_binding + 1 : 0;
}

static bool device_input_attachment_is_copy(void) { return true; }
/* A render target is not an input on D3D12: the renderer's draws that
 * texture from what was drawn read its copy of those texels. */
static bool device_can_sample_render_target(void) { return false; }
static unsigned device_frame_context_count(const Device *self) { (void)self; return RHI_D3D12_FRAMES; }
static bool device_can_store_multisampled(void) { return false; }
static bool device_can_load_own_stores(void) { return true; }
/* One triangle over a viewport, for the draws the layer makes itself:
 * corners (0,0), (2,0), (0,2), each followed by three zeros (msaa_rect.vert
 * reads five floats a vertex, blit.vert the first two). */
static void rhi_d3d12_layer_triangle(Device *self)
{
   static const float triangle[15] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
      2.0f, 0.0f, 0.0f, 0.0f, 0.0f,   0.0f, 2.0f, 0.0f, 0.0f, 0.0f };
   if (!bh_is_valid(&rhi_d3d12.d3d_copy_vb))
   {
      BufferCreateInfo info;
      info.domain = BufferDomain_Device;
      info.size   = sizeof(triangle);
      info.usage  = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
      rhi_d3d12.d3d_copy_vb = device_create_buffer(self, &info, triangle);
   }
}

static void device_set_feedback_copy_program(Device *self, Program *program)
{
   rhi_d3d12.d3d_copy_program = program;
   if (program)
      rhi_d3d12_layer_triangle(self);
}

static bool device_can_blit_images(void) { return false; }
static void device_set_blit_program(Device *self, Program *program)
{
   rhi_d3d12.d3d_blit_program = program;
   if (program)
      rhi_d3d12_layer_triangle(self);
}
static void commandbuffer_set_self_read_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   RHI_D3D12_CS(self)->d3d_self_rect = *rect;
}

/* (host buffers are memory the GPU reads where it is) */
static void commandbuffer_host_buffer_reads(struct CommandBuffer *self,
      const Buffer *buffer, VkDeviceSize offset, VkDeviceSize size)
{
   (void)self; (void)buffer; (void)offset; (void)size;
}

static void rhi_d3d12_shadow_make(rhi_d3d12_image *img);

static void device_prepare_input_attachment(Device *self, const Image *image)
{
   (void)self;
   rhi_d3d12_shadow_make(RHI_D3D12_IMAGE(image));
}

static void commandbuffer_set_input_attachment_rect(struct CommandBuffer *self,
      const VkRect2D *rect)
{
   RHI_D3D12_CS(self)->d3d_feedback_rect = *rect;
}

static void *commandbuffer_allocate_constant_data(struct CommandBuffer *self, unsigned set,
      unsigned binding, VkDeviceSize size)
{
   unsigned bytes = ((unsigned)size + 255) & ~255u;
   D3D12_GPU_VIRTUAL_ADDRESS va;
   void *p = rhi_d3d12_upload(bytes, 256, &va);
   RHI_D3D12_CS(self)->d3d_cb_va[set][binding] = va;
   RHI_D3D12_CS(self)->d3d_cb_size[set][binding] = bytes;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   return p;
}

static void *commandbuffer_allocate_vertex_data(struct CommandBuffer *self, unsigned binding,
      VkDeviceSize size, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   D3D12_GPU_VIRTUAL_ADDRESS va;
   void *p = rhi_d3d12_upload((unsigned)size, 16, &va);
   D3D12_VERTEX_BUFFER_VIEW *v = &RHI_D3D12_CS(self)->d3d_vbv[binding];
   v->BufferLocation = va;
   v->SizeInBytes = (UINT)size;
   v->StrideInBytes = (UINT)stride;
   if (self->vbo.strides[binding] != stride || self->vbo.input_rates[binding] != step_rate)
      commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   self->vbo.strides[binding] = stride;
   self->vbo.input_rates[binding] = step_rate;
   self->dirty_vbos |= 1u << binding;
   return p;
}

static uint32_t *commandbuffer_allocate_index_data(struct CommandBuffer *self, uint32_t count)
{
   D3D12_GPU_VIRTUAL_ADDRESS va;
   void *p = rhi_d3d12_upload(count * 4, 16, &va);
   RHI_D3D12_CS(self)->d3d_index_va = va;
   RHI_D3D12_CS(self)->d3d_index_bytes = count * 4;
   return (uint32_t *)p;
}

static void commandbuffer_set_vertex_attrib(struct CommandBuffer *self, uint32_t attrib,
      uint32_t binding, VkFormat format, VkDeviceSize offset)
{
   VertexAttribState *attr = &self->attribs[attrib];
   if (attr->binding != binding || attr->format != format || attr->offset != offset)
      commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   attr->binding = binding;
   attr->format = format;
   attr->offset = (uint32_t)offset;
}

static void commandbuffer_set_vertex_binding(struct CommandBuffer *self, uint32_t binding,
      const Buffer *buffer, VkDeviceSize offset, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   D3D12_VERTEX_BUFFER_VIEW *v = &RHI_D3D12_CS(self)->d3d_vbv[binding];
   v->BufferLocation = RHI_D3D12_BUFFER(buffer)->d3d_va + offset;
   v->SizeInBytes = (UINT)(buffer->info.size - offset);
   v->StrideInBytes = (UINT)stride;
   if (self->vbo.strides[binding] != stride || self->vbo.input_rates[binding] != step_rate)
      commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   self->vbo.strides[binding] = stride;
   self->vbo.input_rates[binding] = step_rate;
   self->dirty_vbos |= 1u << binding;
}

static void commandbuffer_set_opaque_state(struct CommandBuffer *self)
{
   State *state = &self->static_state.state;
   memset(state, 0, sizeof(*state));
   state->cull_mode = VK_CULL_MODE_BACK_BIT;
   state->depth_test = true;
   state->depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
   state->depth_write = true;
   state->topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT);
}

static void commandbuffer_set_quad_state(struct CommandBuffer *self)
{
   State *state = &self->static_state.state;
   memset(state, 0, sizeof(*state));
   state->cull_mode = VK_CULL_MODE_NONE;
   state->topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT);
}

static void commandbuffer_set_scissor(struct CommandBuffer *self, const VkRect2D *rect)
{
   self->scissor = *rect;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_SCISSOR_BIT);
}

static void commandbuffer_push_constants(struct CommandBuffer *self, const void *data,
      VkDeviceSize offset, VkDeviceSize range)
{
   memcpy(self->bindings.push_constant_data + offset, data, (size_t)range);
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_PUSH_CONSTANTS_BIT);
}

/* ------------------------------------------------------------------ */
/* Pipelines                                                          */

static D3D12_BLEND rhi_d3d12_blend(unsigned f, int alpha)
{
   switch (f)
   {
      case VK_BLEND_FACTOR_ZERO:                     return D3D12_BLEND_ZERO;
      case VK_BLEND_FACTOR_ONE:                      return D3D12_BLEND_ONE;
      case VK_BLEND_FACTOR_SRC_COLOR:                return alpha ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_SRC_COLOR;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:      return alpha ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_INV_SRC_COLOR;
      case VK_BLEND_FACTOR_DST_COLOR:                return alpha ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_DEST_COLOR;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR:      return alpha ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_INV_DEST_COLOR;
      case VK_BLEND_FACTOR_SRC_ALPHA:                return D3D12_BLEND_SRC_ALPHA;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:      return D3D12_BLEND_INV_SRC_ALPHA;
      case VK_BLEND_FACTOR_DST_ALPHA:                return D3D12_BLEND_DEST_ALPHA;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:      return D3D12_BLEND_INV_DEST_ALPHA;
      /* The blend factor's RGB is set to the constant alpha at the draw
       * when a colour factor asks for it (rhi_d3d12_flush_graphics). */
      case VK_BLEND_FACTOR_CONSTANT_COLOR:
      case VK_BLEND_FACTOR_CONSTANT_ALPHA:           return D3D12_BLEND_BLEND_FACTOR;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return D3D12_BLEND_INV_BLEND_FACTOR;
      case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE:       return D3D12_BLEND_SRC_ALPHA_SAT;
      default: break;
   }
   return D3D12_BLEND_ONE;
}

static D3D12_BLEND_OP rhi_d3d12_blend_op(unsigned op)
{
   switch (op)
   {
      /* (as Vulkan's: SUBTRACT is source minus destination in both) */
      case VK_BLEND_OP_SUBTRACT:         return D3D12_BLEND_OP_SUBTRACT;
      case VK_BLEND_OP_REVERSE_SUBTRACT: return D3D12_BLEND_OP_REV_SUBTRACT;
      case VK_BLEND_OP_MIN:              return D3D12_BLEND_OP_MIN;
      case VK_BLEND_OP_MAX:              return D3D12_BLEND_OP_MAX;
      default: break;
   }
   return D3D12_BLEND_OP_ADD;
}

static uint64_t rhi_d3d12_hash(uint64_t h, const void *data, size_t n)
{
   const uint8_t *p = (const uint8_t *)data;
   size_t i;
   for (i = 0; i < n; i++)
      h = (h ^ p[i]) * 0x100000001b3ull;
   return h;
}

/* A pipeline's name in the driver's library: its key in hex, or 'c' and
 * the module for a compute one. */
static void rhi_d3d12_pso_name(WCHAR *name, WCHAR lead, uint64_t key)
{
   static const char hex[] = "0123456789abcdef";
   unsigned i;
   name[0] = lead;
   for (i = 0; i < 16; i++)
      name[1 + i] = (WCHAR)hex[(unsigned)(key >> (60 - 4 * i)) & 15];
   name[17] = 0;
}

static void rhi_d3d12_cache_build(void);

/* The pipeline of a record: out of the library when the driver has it
 * compiled there, compiled and put there otherwise (@stored is then
 * set). NULL when the driver refuses it. Touches nothing of the layer's
 * that changes after the device has opened: any thread may call it, for
 * different records. */
static ID3D12PipelineState *rhi_d3d12_build_pso(const rhi_d3d12_recipe *r, int *stored)
{
   const uint32_t *pair = rhi_d3d_dxil_pairs[r->d3d_pair];
   const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[pair[0]];
   D3D12_GRAPHICS_PIPELINE_STATE_DESC d;
   D3D12_INPUT_ELEMENT_DESC el[VULKAN_NUM_VERTEX_ATTRIBS];
   ID3D12PipelineState *pso = NULL;
   PipelineState ps;
   const State *st = &ps.state;
   WCHAR name[18];
   unsigned i, n = 0, topo;

   memset(&ps, 0, sizeof(ps));
   memcpy(ps.words, r->d3d_words, sizeof(r->d3d_words));
   memset(&d, 0, sizeof(d));
   memset(el, 0, sizeof(el));
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (vi->input_mask & (1u << i))
      {
         el[n].SemanticName = "TEXCOORD";
         el[n].SemanticIndex = i;
         el[n].Format = rhi_d3d12_format((VkFormat)r->d3d_attr[i][1]);
         el[n].InputSlot = r->d3d_attr[i][0];
         el[n].AlignedByteOffset = r->d3d_attr[i][2];
         if (r->d3d_instanced & (1u << i))
         {
            el[n].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
            el[n].InstanceDataStepRate = 1;
         }
         n++;
      }
   d.pRootSignature = rhi_d3d12.d3d_root;
   d.VS.pShaderBytecode = rhi_d3d12.d3d_dxil + pair[2];
   d.VS.BytecodeLength = pair[3];
   d.PS.pShaderBytecode = rhi_d3d12.d3d_dxil + pair[4];
   d.PS.BytecodeLength = pair[5];
   d.InputLayout.pInputElementDescs = el;
   d.InputLayout.NumElements = n;
   d.SampleMask = 0xffffffffu;
   d.BlendState.AlphaToCoverageEnable = st->alpha_to_coverage;
   for (i = 0; i < VULKAN_NUM_ATTACHMENTS; i++)
   {
      D3D12_RENDER_TARGET_BLEND_DESC *b = &d.BlendState.RenderTarget[i];
      b->BlendEnable = st->blend_enable;
      b->SrcBlend = rhi_d3d12_blend(st->src_color_blend, 0);
      b->DestBlend = rhi_d3d12_blend(st->dst_color_blend, 0);
      b->BlendOp = rhi_d3d12_blend_op(st->color_blend_op);
      b->SrcBlendAlpha = rhi_d3d12_blend(st->src_alpha_blend, 1);
      b->DestBlendAlpha = rhi_d3d12_blend(st->dst_alpha_blend, 1);
      b->BlendOpAlpha = rhi_d3d12_blend_op(st->alpha_blend_op);
      b->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
   }
   d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
   d.RasterizerState.CullMode = st->cull_mode == VK_CULL_MODE_BACK_BIT ? D3D12_CULL_MODE_BACK
      : st->cull_mode == VK_CULL_MODE_FRONT_BIT ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_NONE;
   d.RasterizerState.FrontCounterClockwise = TRUE;
   d.RasterizerState.DepthClipEnable = TRUE;
   d.RasterizerState.MultisampleEnable = r->d3d_samples > 1;
   if (r->d3d_formats[VULKAN_NUM_ATTACHMENTS])
   {
      d.DepthStencilState.DepthEnable = st->depth_test || st->depth_write;
      d.DepthStencilState.DepthWriteMask = st->depth_write ? D3D12_DEPTH_WRITE_MASK_ALL
         : D3D12_DEPTH_WRITE_MASK_ZERO;
      d.DepthStencilState.DepthFunc = st->depth_test
         ? (D3D12_COMPARISON_FUNC)(st->depth_compare + 1) : D3D12_COMPARISON_FUNC_ALWAYS;
      d.DSVFormat = (DXGI_FORMAT)r->d3d_formats[VULKAN_NUM_ATTACHMENTS];
   }
   topo = st->topology;
   d.PrimitiveTopologyType = topo == VK_PRIMITIVE_TOPOLOGY_POINT_LIST
      ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT
      : (topo == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || topo == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP)
      ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   d.NumRenderTargets = r->d3d_num_color;
   for (i = 0; i < d.NumRenderTargets; i++)
      d.RTVFormats[i] = (DXGI_FORMAT)r->d3d_formats[i];
   d.SampleDesc.Count = r->d3d_samples ? r->d3d_samples : 1;

   rhi_d3d12_pso_name(name, 'g', ((uint64_t)r->d3d_key[1] << 32) | r->d3d_key[0]);
   if (rhi_d3d12.d3d_library && SUCCEEDED(rhi_d3d12.d3d_library->lpVtbl->LoadGraphicsPipeline(
               rhi_d3d12.d3d_library, name, &d, &IID_ID3D12PipelineState, (void **)&pso)) && pso)
      return pso;
   pso = NULL;
   if (FAILED(ID3D12Device_CreateGraphicsPipelineState(rhi_d3d12.d3d_device, &d,
               &IID_ID3D12PipelineState, (void **)&pso)) || !pso)
      return NULL;
   if (rhi_d3d12.d3d_library && SUCCEEDED(rhi_d3d12.d3d_library->lpVtbl->StorePipeline(
               rhi_d3d12.d3d_library, name, pso)))
      *stored = 1;
   return pso;
}

/* The table's slot for a key: the one that has it, or the free one it
 * goes in; NULL when the table is full. */
static rhi_d3d12_pso *rhi_d3d12_pso_slot(uint64_t key)
{
   unsigned slot = (unsigned)(key % RHI_D3D12_PSO_SLOTS), i;
   for (i = 0; i < RHI_D3D12_PSO_SLOTS; i++)
   {
      rhi_d3d12_pso *e = &rhi_d3d12.d3d_psos[(slot + i) % RHI_D3D12_PSO_SLOTS];
      if (e->d3d_key == key || !e->d3d_key)
         return e;
   }
   return NULL;
}

/* The state a pipeline is made from. Which specialization constants are
 * set is not of it: here they are a constant buffer's contents. */
static PipelineState rhi_d3d12_pso_state(const CommandBuffer *cb)
{
   PipelineState ps = cb->static_state;
   ps.state.spec_constant_mask = 0;
   return ps;
}

static uint64_t rhi_d3d12_pso_key(CommandBuffer *cb, const DXGI_FORMAT *formats, unsigned samples)
{
   const rhi_d3d12_program *p = (const rhi_d3d12_program *)cb->current_program;
   const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[p->d3d_vs];
   const PipelineState ps = rhi_d3d12_pso_state(cb);
   uint64_t key = 0xcbf29ce484222325ull;
   unsigned i;
   /* (of what a record holds, so that a key means the same next session) */
   key = rhi_d3d12_hash(key, &p->d3d_pair, sizeof(p->d3d_pair));
   key = rhi_d3d12_hash(key, ps.words, sizeof(ps.words));
   key = rhi_d3d12_hash(key, formats, (VULKAN_NUM_ATTACHMENTS + 1) * sizeof(*formats));
   key = rhi_d3d12_hash(key, &samples, sizeof(samples));
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (vi->input_mask & (1u << i))
      {
         key = rhi_d3d12_hash(key, &cb->attribs[i], sizeof(cb->attribs[i]));
         key = rhi_d3d12_hash(key, &cb->vbo.input_rates[cb->attribs[i].binding], sizeof(VkVertexInputRate));
      }
   return key ? key : 1;
}

static void rhi_d3d12_fill_recipe(CommandBuffer *cb, rhi_d3d12_recipe *r, uint64_t key,
      const DXGI_FORMAT *formats, unsigned num_color, unsigned samples)
{
   const rhi_d3d12_program *p = (const rhi_d3d12_program *)cb->current_program;
   const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[p->d3d_vs];
   const PipelineState ps = rhi_d3d12_pso_state(cb);
   unsigned i;
   memset(r, 0, sizeof(*r));
   r->d3d_key[0] = (uint32_t)key;
   r->d3d_key[1] = (uint32_t)(key >> 32);
   r->d3d_pair = p->d3d_pair;
   memcpy(r->d3d_words, ps.words, sizeof(r->d3d_words));
   for (i = 0; i <= VULKAN_NUM_ATTACHMENTS; i++)
      r->d3d_formats[i] = (uint32_t)formats[i];
   r->d3d_num_color = num_color;
   r->d3d_samples = samples;
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (vi->input_mask & (1u << i))
      {
         r->d3d_attr[i][0] = cb->attribs[i].binding;
         r->d3d_attr[i][1] = (uint32_t)cb->attribs[i].format;
         r->d3d_attr[i][2] = cb->attribs[i].offset;
         if (cb->vbo.input_rates[cb->attribs[i].binding] == VK_VERTEX_INPUT_RATE_INSTANCE)
            r->d3d_instanced |= 1u << i;
      }
}

static bool device_warm_idle(Device *self);

/* Whether it is on the list the threads are at. */
static bool rhi_d3d12_pso_listed(uint64_t key)
{
   unsigned i;
   for (i = 0; i < rhi_d3d12.d3d_cache_count; i++)
      if (rhi_d3d12.d3d_cache_recipes[i].d3d_key[0] == (uint32_t)key &&
            rhi_d3d12.d3d_cache_recipes[i].d3d_key[1] == (uint32_t)(key >> 32))
         return true;
   return false;
}

static ID3D12PipelineState *rhi_d3d12_graphics_pso(CommandBuffer *cb)
{
   DXGI_FORMAT formats[VULKAN_NUM_ATTACHMENTS + 1];
   rhi_d3d12_recipe *r;
   rhi_d3d12_pso *e;
   uint64_t key;
   const unsigned num_color = RHI_D3D12_CS(cb)->d3d_num_color;
   const unsigned samples   = RHI_D3D12_CS(cb)->d3d_samples;
   unsigned i;
   int stored = 0;

   memset(formats, 0, sizeof(formats));
   for (i = 0; i < num_color; i++)
      formats[i] = rhi_d3d12_format(RHI_D3D12_CS(cb)->d3d_color[i]->info.format);
   if (RHI_D3D12_CS(cb)->d3d_depth)
      formats[VULKAN_NUM_ATTACHMENTS] = rhi_d3d12_format(RHI_D3D12_CS(cb)->d3d_depth->info.format);
   key = rhi_d3d12_pso_key(cb, formats, samples);
   e = rhi_d3d12_pso_slot(key);
   if (!e)
      return NULL;
   if (e->d3d_key == key)
      return e->d3d_state;
   /* (one that is being made: before the first frame, whose draws come
    * sooner than the threads are done. What is asked for in play is not
    * drawn with until they are.) */
   if (rhi_d3d12_pso_listed(key))
   {
      if (!device_warm_idle(NULL))
      {
         rhi_d3d12.d3d_waited_at_draw++;
         rhi_d3d12_cache_build();
      }
      e = rhi_d3d12_pso_slot(key);
      if (e && e->d3d_key == key)
         return e->d3d_state;
      if (!e)
         return NULL;
   }

   /* Neither in the file nor asked for ahead: its record, and the
    * pipeline made here, at the draw that needs it. */
   r = &rhi_d3d12.d3d_recipes[e - rhi_d3d12.d3d_psos];
   rhi_d3d12_fill_recipe(cb, r, key, formats, num_color, samples);
   e->d3d_key = key;
   e->d3d_state = rhi_d3d12_build_pso(r, &stored);
   if (!e->d3d_state)
      LOGE("[D3D12] graphics pipeline failed (pair %u)\n", (unsigned)r->d3d_pair);
   rhi_d3d12.d3d_cache_dirty = 1;
   rhi_d3d12.d3d_made_at_draw++;
   return e->d3d_state;
}

/* A compute program has one pipeline. Any thread. */
static ID3D12PipelineState *rhi_d3d12_build_compute_pso(const rhi_d3d12_program *p, int *stored)
{
   D3D12_COMPUTE_PIPELINE_STATE_DESC d;
   ID3D12PipelineState *pso = NULL;
   WCHAR name[18];
   memset(&d, 0, sizeof(d));
   d.pRootSignature = rhi_d3d12.d3d_root;
   d.CS.pShaderBytecode = p->d3d_code[0];
   d.CS.BytecodeLength = p->d3d_code_size[0];
   rhi_d3d12_pso_name(name, 'c', (uint64_t)(unsigned)p->d3d_cs);
   if (rhi_d3d12.d3d_library && SUCCEEDED(rhi_d3d12.d3d_library->lpVtbl->LoadComputePipeline(
               rhi_d3d12.d3d_library, name, &d, &IID_ID3D12PipelineState,
               (void **)&pso)) && pso)
      return pso;
   pso = NULL;
   if (FAILED(ID3D12Device_CreateComputePipelineState(rhi_d3d12.d3d_device, &d,
               &IID_ID3D12PipelineState, (void **)&pso)) || !pso)
      return NULL;
   if (rhi_d3d12.d3d_library && SUCCEEDED(rhi_d3d12.d3d_library->lpVtbl->StorePipeline(
               rhi_d3d12.d3d_library, name, pso)))
      *stored = 1;
   return pso;
}

static void rhi_d3d12_compute_made(rhi_d3d12_program *p, ID3D12PipelineState *pso)
{
   p->d3d_compute_pso = pso;
   if (pso)
      return;
   p->d3d_compute_failed = 1;
   LOGE("[D3D12] compute pipeline failed (module %d)\n", p->d3d_cs);
}

/* ------------------------------------------------------------------ */
/* The pipelines' file: <save>/Beetle PSX HW/d3d12_pipelines.bin, one
 * file. A header, the records of every graphics pipeline drawn with, and
 * the driver's serialized library of them and of the compute ones. The
 * records say nothing of the driver, so a driver update costs the
 * compiles again but not the list; a change of the shaders (the pack's
 * hash) drops both. It is read when the device opens and written when it
 * closes, if a pipeline was added. */
#define RHI_D3D12_CACHE_MAGIC   "BPSXD3P2"
#define RHI_D3D12_CACHE_HEADER  40u

#ifndef RHI_D3D12_DEVICE_ONLY
static char *rhi_d3d12_cache_path(bool create)
{
   char *dir, *path;
   if (retro_save_directory[0] == '\0')
      return NULL;
   dir = (char *)malloc(2 * PATH_MAX_LENGTH);
   if (!dir)
      return NULL;
   path = dir + PATH_MAX_LENGTH;
   fill_pathname_join_special(dir, retro_save_directory, "Beetle PSX HW", PATH_MAX_LENGTH);
   if (create && !path_mkdir(dir))
   {
      free(dir);
      return NULL;
   }
   fill_pathname_join_special(path, dir, "d3d12_pipelines.bin", PATH_MAX_LENGTH);
   memmove(dir, path, strlen(path) + 1);
   return dir;
}

static uint32_t rhi_d3d12_rd32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void rhi_d3d12_wr32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void rhi_d3d12_warm_thread(void *data)
{
   const unsigned k = (unsigned)((uint8_t *)data - (uint8_t *)rhi_d3d12.d3d_warm) /
      (unsigned)sizeof(rhi_d3d12.d3d_warm[0]);
   const unsigned computes = rhi_d3d12.d3d_warm_num_computes;
   int *stored = &rhi_d3d12.d3d_warm[k].d3d_warm_stored;
   unsigned i;
   for (i = rhi_d3d12.d3d_warm[k].d3d_warm_first; i < computes + rhi_d3d12.d3d_cache_count;
         i += rhi_d3d12.d3d_warm[k].d3d_warm_step)
      if (i < computes)
         rhi_d3d12.d3d_warm_computes_built[i] = rhi_d3d12_build_compute_pso(
               rhi_d3d12.d3d_warm_computes[i], stored);
      else if (!rhi_d3d12.d3d_warm_skip[i - computes])
         rhi_d3d12.d3d_warm_built[i - computes] = rhi_d3d12_build_pso(
               &rhi_d3d12.d3d_cache_recipes[i - computes], stored);
   retro_atomic_fetch_add_int(&rhi_d3d12.d3d_warm_ended, 1);
}

/* Starts the listed pipelines being made, and those of the compute
 * programs that have none yet, a thread per core up to
 * RHI_D3D12_WARM_THREADS, while the renderer goes on starting and the
 * content loads. A record that cannot be a pipeline, or names one an
 * earlier record names (no two threads may ask the library for one
 * pipeline), is left out. With no thread to be had they are made by
 * rhi_d3d12_cache_build, as they were. */
static void rhi_d3d12_warm_start(void)
{
   const unsigned count = rhi_d3d12.d3d_cache_count;
   unsigned i, k, want = cpu_features_get_core_amount();
   rhi_d3d12_program *p;
   rhi_d3d12.d3d_warm_num_computes = 0;
   for (p = rhi_d3d12.d3d_programs; p; p = p->d3d_next_program)
      if (p->d3d_cs >= 0 && !p->d3d_compute_pso && !p->d3d_compute_failed
            && rhi_d3d12.d3d_warm_num_computes < RHI_D3D12_WARM_COMPUTES)
      {
         rhi_d3d12.d3d_warm_computes_built[rhi_d3d12.d3d_warm_num_computes] = NULL;
         rhi_d3d12.d3d_warm_computes[rhi_d3d12.d3d_warm_num_computes++]     = p;
      }
   if (!count && !rhi_d3d12.d3d_warm_num_computes)
      return;
   rhi_d3d12.d3d_warm_built = (ID3D12PipelineState **)calloc(count + 1, sizeof(ID3D12PipelineState *));
   rhi_d3d12.d3d_warm_skip  = (uint8_t *)calloc(count + 1, 1);
   if (!rhi_d3d12.d3d_warm_built || !rhi_d3d12.d3d_warm_skip)
   {
      free(rhi_d3d12.d3d_warm_built);
      free(rhi_d3d12.d3d_warm_skip);
      rhi_d3d12.d3d_warm_built = NULL;
      rhi_d3d12.d3d_warm_skip  = NULL;
      rhi_d3d12.d3d_warm_num_computes = 0;   /* (each at its dispatch) */
      return;
   }
   for (i = 0; i < count; i++)
   {
      const rhi_d3d12_recipe *r = &rhi_d3d12.d3d_cache_recipes[i];
      if ((!r->d3d_key[0] && !r->d3d_key[1]) || r->d3d_pair >= RHI_D3D_NUM_PAIRS ||
            r->d3d_num_color > VULKAN_NUM_ATTACHMENTS)
         rhi_d3d12.d3d_warm_skip[i] = 1;
      else
         for (k = 0; k < i; k++)
            if (rhi_d3d12.d3d_cache_recipes[k].d3d_key[0] == r->d3d_key[0] &&
                  rhi_d3d12.d3d_cache_recipes[k].d3d_key[1] == r->d3d_key[1])
            {
               rhi_d3d12.d3d_warm_skip[i] = 1;
               break;
            }
   }
   if (want > RHI_D3D12_WARM_THREADS)
      want = RHI_D3D12_WARM_THREADS;
   if (want > count + rhi_d3d12.d3d_warm_num_computes)
      want = count + rhi_d3d12.d3d_warm_num_computes;
   if (want < 1)
      want = 1;
   rhi_d3d12.d3d_warm_total = want;
   retro_atomic_int_init(&rhi_d3d12.d3d_warm_ended, 0);
   for (k = 0; k < want; k++)
   {
      rhi_d3d12.d3d_warm[k].d3d_warm_first  = k;
      rhi_d3d12.d3d_warm[k].d3d_warm_step   = want;
      rhi_d3d12.d3d_warm[k].d3d_warm_stored = 0;
   }
   for (k = 0; k < want; k++)
   {
      rhi_d3d12.d3d_warm[k].d3d_warm_thread = sthread_create(rhi_d3d12_warm_thread, &rhi_d3d12.d3d_warm[k]);
      if (rhi_d3d12.d3d_warm[k].d3d_warm_thread)
         rhi_d3d12.d3d_warm_threads++;
      else   /* (no thread: its share here) */
         rhi_d3d12_warm_thread(&rhi_d3d12.d3d_warm[k]);
   }
}

/* The library, from the file's blob when the driver takes it (it refuses
 * one from another driver or adapter), empty otherwise; none when the
 * system has no pipeline libraries, and pipelines are then compiled each
 * session, from the list all the same. */
static void rhi_d3d12_cache_load(void)
{
   ID3D12Device1 *dev1 = NULL;
   char *path = rhi_d3d12_cache_path(false);
   void *buf = NULL;
   int64_t len = 0;
   const uint8_t *blob = NULL;
   size_t blob_size = 0;

   if (path && filestream_read_file(path, &buf, &len) && buf && len >= (int64_t)RHI_D3D12_CACHE_HEADER)
   {
      const uint8_t *h = (const uint8_t *)buf;
      uint32_t count = rhi_d3d12_rd32(h + 24), lib = rhi_d3d12_rd32(h + 32);
      if (!memcmp(h, RHI_D3D12_CACHE_MAGIC, 8) &&
            rhi_d3d12_rd32(h + 8) == (uint32_t)sizeof(rhi_d3d12_recipe) &&
            rhi_d3d12_rd32(h + 12) == (uint32_t)RHI_D3D_NUM_PAIRS &&
            rhi_d3d12_rd32(h + 16) == (uint32_t)(RHI_D3D_DXIL_PACK_HASH) &&
            rhi_d3d12_rd32(h + 20) == (uint32_t)(RHI_D3D_DXIL_PACK_HASH >> 32) &&
            count <= RHI_D3D12_PSO_SLOTS / 2 &&
            (uint64_t)len == (uint64_t)RHI_D3D12_CACHE_HEADER +
               (uint64_t)count * sizeof(rhi_d3d12_recipe) + lib)
      {
         rhi_d3d12.d3d_cache_file    = buf;
         rhi_d3d12.d3d_cache_recipes = (const rhi_d3d12_recipe *)(h + RHI_D3D12_CACHE_HEADER);
         rhi_d3d12.d3d_cache_count   = count;
         blob      = h + RHI_D3D12_CACHE_HEADER + (size_t)count * sizeof(rhi_d3d12_recipe);
         blob_size = lib;
         buf       = NULL;
      }
   }
   free(buf);
   free(path);

   if (FAILED(ID3D12Device_QueryInterface(rhi_d3d12.d3d_device, &rhi_d3d12_iid_device1, (void **)&dev1)) || !dev1)
      return;
   if (!blob_size || FAILED(ID3D12Device1_CreatePipelineLibrary(dev1, blob, blob_size,
               &rhi_d3d12_iid_library, (void **)&rhi_d3d12.d3d_library)))
   {
      rhi_d3d12.d3d_library = NULL;
      if (FAILED(ID3D12Device1_CreatePipelineLibrary(dev1, NULL, 0,
                  &rhi_d3d12_iid_library, (void **)&rhi_d3d12.d3d_library)))
         rhi_d3d12.d3d_library = NULL;
      /* (the compiles are to be stored again) */
      if (rhi_d3d12.d3d_cache_count)
         rhi_d3d12.d3d_cache_dirty = 1;
   }
   ID3D12Device1_Release(dev1);
   rhi_d3d12_warm_start();
}

/* The listed pipelines, into the table: before the first frame, or at a
 * draw that comes sooner. Waits for the threads making them to end,
 * where a wait is a longer load and not a stutter in play; one no thread
 * made (none could be started) is made here. */
static void rhi_d3d12_cache_build(void)
{
   const unsigned threads = rhi_d3d12.d3d_warm_threads;
   unsigned i, made = 0, refused = 0;
   int stored = 0;
   for (i = 0; i < RHI_D3D12_WARM_THREADS; i++)
   {
      if (rhi_d3d12.d3d_warm[i].d3d_warm_thread)
         sthread_join(rhi_d3d12.d3d_warm[i].d3d_warm_thread);
      rhi_d3d12.d3d_warm[i].d3d_warm_thread = NULL;
      stored |= rhi_d3d12.d3d_warm[i].d3d_warm_stored;
      rhi_d3d12.d3d_warm[i].d3d_warm_stored = 0;
   }
   rhi_d3d12.d3d_warm_threads = 0;
   for (i = 0; i < rhi_d3d12.d3d_warm_num_computes; i++)
      rhi_d3d12_compute_made(rhi_d3d12.d3d_warm_computes[i], rhi_d3d12.d3d_warm_computes_built[i]);
   if (rhi_d3d12.d3d_warm_num_computes)
      LOGI("[D3D12 warm] %u compute pipelines made on %u threads\n",
            rhi_d3d12.d3d_warm_num_computes, threads);
   rhi_d3d12.d3d_warm_num_computes = 0;
   for (i = 0; i < rhi_d3d12.d3d_cache_count; i++)
   {
      const rhi_d3d12_recipe *r = &rhi_d3d12.d3d_cache_recipes[i];
      uint64_t key = ((uint64_t)r->d3d_key[1] << 32) | r->d3d_key[0];
      ID3D12PipelineState *pso = rhi_d3d12.d3d_warm_built ? rhi_d3d12.d3d_warm_built[i] : NULL;
      rhi_d3d12_pso *e;
      if (!key || r->d3d_pair >= RHI_D3D_NUM_PAIRS || r->d3d_num_color > VULKAN_NUM_ATTACHMENTS ||
            !(e = rhi_d3d12_pso_slot(key)) || e->d3d_key == key)
      {
         if (pso)
            ID3D12PipelineState_Release(pso);
         continue;
      }
      if (!pso && !rhi_d3d12.d3d_warm_built)
         pso = rhi_d3d12_build_pso(r, &stored);
      rhi_d3d12.d3d_recipes[e - rhi_d3d12.d3d_psos] = *r;
      e->d3d_key   = key;
      e->d3d_state = pso;
      if (pso)
         made++;
      else
         refused++;
   }
   if (stored)
      rhi_d3d12.d3d_cache_dirty = 1;
   if (rhi_d3d12.d3d_cache_count)
      LOGI("[D3D12 warm] %u listed pipelines made on %u threads, %u refused\n", made, threads, refused);
   free(rhi_d3d12.d3d_warm_built);
   free(rhi_d3d12.d3d_warm_skip);
   rhi_d3d12.d3d_warm_built  = NULL;
   rhi_d3d12.d3d_warm_skip   = NULL;
   rhi_d3d12.d3d_cache_count = 0;
}

static void rhi_d3d12_cache_save(void)
{
   SIZE_T lib = rhi_d3d12.d3d_library
      ? rhi_d3d12.d3d_library->lpVtbl->GetSerializedSize(rhi_d3d12.d3d_library) : 0;
   unsigned i, count = 0;
   uint8_t *buf, *w;
   char *path;
   if (!rhi_d3d12.d3d_cache_dirty)
      return;
   for (i = 0; i < RHI_D3D12_PSO_SLOTS; i++)
      if (rhi_d3d12.d3d_psos[i].d3d_state)
         count++;
   if (count > RHI_D3D12_PSO_SLOTS / 2)
      return;
   buf = (uint8_t *)malloc(RHI_D3D12_CACHE_HEADER + (size_t)count * sizeof(rhi_d3d12_recipe) + lib);
   if (!buf)
      return;
   w = buf + RHI_D3D12_CACHE_HEADER;
   for (i = 0; i < RHI_D3D12_PSO_SLOTS; i++)
      if (rhi_d3d12.d3d_psos[i].d3d_state)
      {
         memcpy(w, &rhi_d3d12.d3d_recipes[i], sizeof(rhi_d3d12_recipe));
         w += sizeof(rhi_d3d12_recipe);
      }
   if (lib && FAILED(rhi_d3d12.d3d_library->lpVtbl->Serialize(rhi_d3d12.d3d_library, w, lib)))
      lib = 0;
   memset(buf, 0, RHI_D3D12_CACHE_HEADER);
   memcpy(buf, RHI_D3D12_CACHE_MAGIC, 8);
   rhi_d3d12_wr32(buf + 8, (uint32_t)sizeof(rhi_d3d12_recipe));
   rhi_d3d12_wr32(buf + 12, (uint32_t)RHI_D3D_NUM_PAIRS);
   rhi_d3d12_wr32(buf + 16, (uint32_t)(RHI_D3D_DXIL_PACK_HASH));
   rhi_d3d12_wr32(buf + 20, (uint32_t)(RHI_D3D_DXIL_PACK_HASH >> 32));
   rhi_d3d12_wr32(buf + 24, count);
   rhi_d3d12_wr32(buf + 32, (uint32_t)lib);
   path = rhi_d3d12_cache_path(true);
   if (path)
   {
      if (filestream_write_file_atomic(path, buf,
               (int64_t)(RHI_D3D12_CACHE_HEADER + (size_t)count * sizeof(rhi_d3d12_recipe) + lib)))
         LOGI("[D3D12 pipelines] %u listed, %u bytes of them compiled, %u made at a draw, %u waited for, in %s\n",
               count, (unsigned)lib, rhi_d3d12.d3d_made_at_draw,
               rhi_d3d12.d3d_waited_at_draw, path);
      else
         LOGE("[D3D12] could not write %s\n", path);
      free(path);
   }
   free(buf);
   rhi_d3d12.d3d_cache_dirty = 0;
}
#else
static void rhi_d3d12_cache_load(void) { }
static void rhi_d3d12_cache_build(void) { }
static void rhi_d3d12_cache_save(void) { }
#endif

static ID3D12PipelineState *rhi_d3d12_compute_pso(CommandBuffer *cb)
{
   rhi_d3d12_program *p = (rhi_d3d12_program *)cb->current_program;
   int stored = 0;
   if (p->d3d_compute_pso || p->d3d_compute_failed)
      return p->d3d_compute_pso;
   /* (as rhi_d3d12_graphics_pso: one that is being made is waited for) */
   if (rhi_d3d12.d3d_warm_num_computes)
   {
      if (!device_warm_idle(NULL))
      {
         rhi_d3d12.d3d_waited_at_draw++;
         rhi_d3d12_cache_build();
      }
      if (p->d3d_compute_pso || p->d3d_compute_failed)
         return p->d3d_compute_pso;
   }
   rhi_d3d12_compute_made(p, rhi_d3d12_build_compute_pso(p, &stored));
   if (stored)
      rhi_d3d12.d3d_cache_dirty = 1;
   rhi_d3d12.d3d_made_at_draw++;
   return p->d3d_compute_pso;
}

/* ------------------------------------------------------------------ */
/* Draw-time binding                                                  */

/* A run of descriptors in the heap the list has, or is given here. */
static D3D12_GPU_DESCRIPTOR_HANDLE rhi_d3d12_gpu_views(CommandBuffer *cb, unsigned count,
      D3D12_CPU_DESCRIPTOR_HANDLE *cpu)
{
   rhi_d3d12_frame *f = rhi_d3d12_cur();
   rhi_d3d12_heap *h;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   unsigned at;
   if (f->d3d_views_used + count > RHI_D3D12_GPU_VIEWS)
   {
      const unsigned next = f->d3d_views_heap + 1;
      if (next < RHI_D3D12_VIEW_HEAPS && (f->d3d_more_views[next - 1].d3d_heap ||
               rhi_d3d12_heap_init(&f->d3d_more_views[next - 1],
                  D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, RHI_D3D12_GPU_VIEWS, 1, 0)))
         f->d3d_views_heap = next;
      else
         LOGE("[D3D12] frame descriptor space exhausted\n");
      f->d3d_views_used = 0;
   }
   h  = rhi_d3d12_views_heap(f);
   at = f->d3d_views_used + (f->d3d_views_heap ? 0 : rhi_d3d12.d3d_frame * RHI_D3D12_GPU_VIEWS);
   f->d3d_views_used += count;
   rhi_d3d12_bind_heaps(cb, h);
   cpu->ptr = h->d3d_cpu.ptr + (SIZE_T)at * h->d3d_stride;
   gpu.ptr = h->d3d_gpu.ptr + (UINT64)at * h->d3d_stride;
   return gpu;
}

static void rhi_d3d12_sampler_desc(unsigned stock, D3D12_SAMPLER_DESC *s)
{
   int wrap = stock == StockSampler_NearestWrap || stock == StockSampler_LinearWrap ||
      stock == StockSampler_TrilinearWrap;
   memset(s, 0, sizeof(*s));
   s->AddressU = s->AddressV = s->AddressW = wrap ? D3D12_TEXTURE_ADDRESS_MODE_WRAP
      : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   s->MaxLOD = D3D12_FLOAT32_MAX;
   s->MaxAnisotropy = 1;
   s->ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   switch (stock)
   {
      case StockSampler_LinearClamp: case StockSampler_LinearWrap:
         s->Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; break;
      case StockSampler_TrilinearClamp: case StockSampler_TrilinearWrap:
         s->Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; break;
      case StockSampler_NearestShadow:
         s->Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
         s->ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; break;
      case StockSampler_LinearShadow:
         s->Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
         s->ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; break;
      default:
         s->Filter = D3D12_FILTER_MIN_MAG_MIP_POINT; break;
   }
}

/* A table of 16 samplers for the stock samplers bound to set 0. */
static D3D12_GPU_DESCRIPTOR_HANDLE rhi_d3d12_sampler_table(const CommandBuffer *cb)
{
   rhi_d3d12_heap *h = &rhi_d3d12.d3d_samplers;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   uint64_t key = 0;
   unsigned i, t;
   for (i = 0; i < VULKAN_NUM_BINDINGS; i++)
   {
      unsigned s = (unsigned)(uintptr_t)cb->bindings.bindings[0][i].image.fp.sampler;
      if (RHI_D3D12_CS(cb)->d3d_slot_kind[0][i] != 1 || !s || s > StockSampler_Count)
         s = 1;
      key |= (uint64_t)(s & 15) << (4 * i);
   }
   for (t = 0; t < rhi_d3d12.d3d_num_sampler_tables; t++)
      if (rhi_d3d12.d3d_sampler_keys[t] == key)
         break;
   if (t == rhi_d3d12.d3d_num_sampler_tables)
   {
      if (t == RHI_D3D12_SAMPLER_TABLES)
      {
         LOGE("[D3D12] sampler tables exhausted\n");
         t = 0;
      }
      else
         rhi_d3d12.d3d_num_sampler_tables++;
      rhi_d3d12.d3d_sampler_keys[t] = key;
      for (i = 0; i < VULKAN_NUM_BINDINGS; i++)
      {
         D3D12_SAMPLER_DESC s;
         D3D12_CPU_DESCRIPTOR_HANDLE cpu;
         rhi_d3d12_sampler_desc((unsigned)((key >> (4 * i)) & 15) - 1, &s);
         cpu.ptr = h->d3d_cpu.ptr + (SIZE_T)(t * VULKAN_NUM_BINDINGS + i) * h->d3d_stride;
         ID3D12Device_CreateSampler(rhi_d3d12.d3d_device, &s, cpu);
      }
   }
   gpu.ptr = h->d3d_gpu.ptr + (UINT64)(t * VULKAN_NUM_BINDINGS) * h->d3d_stride;
   return gpu;
}

/* The copy of an attachment that a feedback draw reads: its view. */
static void rhi_d3d12_shadow_make(rhi_d3d12_image *img)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   if (img->d3d_shadow)
      return;
   memset(&heap, 0, sizeof(heap));
   heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   ((rhi_d3d12_get_desc_t)(void *)img->d3d_resource->lpVtbl->GetDesc)(img->d3d_resource, &desc);
   desc.MipLevels = 1;   /* (the level drawn to is the one read) */
   img->d3d_shadow_state = D3D12_RESOURCE_STATE_COPY_DEST;
   if (FAILED(ID3D12Device_CreateCommittedResource(rhi_d3d12.d3d_device, &heap, D3D12_HEAP_FLAG_NONE,
               &desc, img->d3d_shadow_state, NULL, &IID_ID3D12Resource, (void **)&img->d3d_shadow)))
      img->d3d_shadow = NULL;
}

/* The copy's texture is made when the renderer says which image its
 * feedback draws will read, as it starts; here only for an image it
 * did not name. */
static D3D12_CPU_DESCRIPTOR_HANDLE rhi_d3d12_shadow(const ImageView *view)
{
   rhi_d3d12_view *v = RHI_D3D12_VIEW(view);
   rhi_d3d12_image *img = v->d3d_image;
   rhi_d3d12_shadow_make(img);
   if (!img->d3d_shadow)
      return v->d3d_srv;
   if (!(v->d3d_kinds & 16))
   {
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      memset(&srv, 0, sizeof(srv));
      srv.Format = img->d3d_format;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      if ((unsigned)view->info.image->create_info.samples > 1)
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
      else
      {
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Texture2D.MipLevels = 1;
      }
      v->d3d_shadow_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_views, &v->d3d_shadow_srv);
      v->d3d_kinds |= 16;
      ID3D12Device_CreateShaderResourceView(rhi_d3d12.d3d_device, img->d3d_shadow, &srv,
            v->d3d_shadow_srv);
   }
   return v->d3d_shadow_srv;
}

/* The attachment's texels, as they are now, into its copy. */
static void rhi_d3d12_shadow_copy(CommandBuffer *cb, const ImageView *view)
{
   rhi_d3d12_view *v = RHI_D3D12_VIEW(view);
   rhi_d3d12_image *img = v->d3d_image;
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   if (!img->d3d_shadow || !(v->d3d_kinds & 16))
      return;
   {
      /* Only what the draw can cover, inside the scissor: the shader reads
       * the texel under its own fragment. All of it when not told, or
       * multisampled (D3D12 copies those whole). */
      const VkRect2D *fr = &RHI_D3D12_CS(cb)->d3d_feedback_rect;
      D3D12_TEXTURE_COPY_LOCATION from, to;
      D3D12_BOX box;
      int whole = !fr->extent.width || !fr->extent.height || (unsigned)view->info.image->create_info.samples > 1;
      LONG l = cb->scissor.offset.x, t = cb->scissor.offset.y;
      LONG r = l + (LONG)cb->scissor.extent.width, b = t + (LONG)cb->scissor.extent.height;
      if (!whole)
      {
         if (fr->offset.x > l) l = fr->offset.x;
         if (fr->offset.y > t) t = fr->offset.y;
         if (fr->offset.x + (LONG)fr->extent.width < r) r = fr->offset.x + (LONG)fr->extent.width;
         if (fr->offset.y + (LONG)fr->extent.height < b) b = fr->offset.y + (LONG)fr->extent.height;
         if (l < 0) l = 0;
         if (t < 0) t = 0;
         if (r > (LONG)view->info.image->create_info.width) r = (LONG)view->info.image->create_info.width;
         if (b > (LONG)view->info.image->create_info.height) b = (LONG)view->info.image->create_info.height;
         if (r <= l || b <= t)
            return;   /* (nothing can be drawn) */
      }
      memset(&from, 0, sizeof(from));
      memset(&to, 0, sizeof(to));
      from.pResource = img->d3d_resource;
      from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      to.pResource = img->d3d_shadow;
      to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      box.left = (UINT)l; box.top = (UINT)t; box.right = (UINT)r; box.bottom = (UINT)b;
      box.front = 0; box.back = 1;
      rhi_d3d12_transition(list, img->d3d_resource, &img->d3d_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
      rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, D3D12_RESOURCE_STATE_COPY_DEST);
      ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, whole ? 0 : box.left, whole ? 0 : box.top, 0,
            &from, whole ? NULL : &box);
   }
   rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, RHI_D3D12_SHADER_READ);
   rhi_d3d12_transition(list, img->d3d_resource, &img->d3d_state, D3D12_RESOURCE_STATE_RENDER_TARGET);
}

/* An image a dispatch both writes and reads (a VRAM to VRAM blit): a
 * resource is not in a state to be read and one to be written at once,
 * so the shader is given the image's copy to read, and what it reads
 * is copied there first. All of the level when the renderer did not
 * say what is read. The image is left in the state the dispatch writes
 * it in. */
static void rhi_d3d12_self_copy(CommandBuffer *cb, const ImageView *view)
{
   rhi_d3d12_view *v = RHI_D3D12_VIEW(view);
   rhi_d3d12_image *img = v->d3d_image;
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   const VkRect2D *sr = &RHI_D3D12_CS(cb)->d3d_self_rect;
   const ImageCreateInfo *ci = &view->info.image->create_info;
   D3D12_TEXTURE_COPY_LOCATION from, to;
   D3D12_BOX box;
   int whole;
   if (!img->d3d_shadow || !(v->d3d_kinds & 16))
      return;
   box.left = (UINT)sr->offset.x;
   box.top = (UINT)sr->offset.y;
   box.right = box.left + sr->extent.width;
   box.bottom = box.top + sr->extent.height;
   box.front = 0;
   box.back = 1;
   whole = !sr->extent.width || !sr->extent.height || sr->offset.x < 0 || sr->offset.y < 0 ||
      box.right > ci->width || box.bottom > ci->height || (unsigned)ci->samples > 1;
   memset(&from, 0, sizeof(from));
   memset(&to, 0, sizeof(to));
   from.pResource = img->d3d_resource;
   from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   from.SubresourceIndex = view->info.base_level;
   to.pResource = img->d3d_shadow;
   to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   rhi_d3d12_transition(list, img->d3d_resource, &img->d3d_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
   rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, D3D12_RESOURCE_STATE_COPY_DEST);
   ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, whole ? 0 : box.left, whole ? 0 : box.top, 0,
         &from, whole ? NULL : &box);
   rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, RHI_D3D12_SHADER_READ);
   rhi_d3d12_transition(list, img->d3d_resource, &img->d3d_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

/* The descriptor tables of the current program's shaders. */
static void rhi_d3d12_bind_tables(CommandBuffer *cb, int compute)
{
   rhi_d3d12_program *p = (rhi_d3d12_program *)cb->current_program;
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   ID3D12Device *dev = rhi_d3d12.d3d_device;
   const struct rhi_d3d_shader_info *infos[2];
   unsigned n = 0, s, i;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   unsigned stride = rhi_d3d12.d3d_gpu_views.d3d_stride;
   unsigned at_uav, at_cbv, at_cbv1, total;
   const rhi_d3d12_image *written[VULKAN_NUM_BINDINGS];
   unsigned num_written = 0;
   /* What the run is of, and where each descriptor of it comes from */
   rhi_d3d12_run *last = &RHI_D3D12_CS(cb)->d3d_run[compute ? 1 : 0];
   uint64_t of[RHI_D3D12_RUN_MAX][3];
   D3D12_CPU_DESCRIPTOR_HANDLE from[RHI_D3D12_RUN_MAX];
   const uint32_t layout = 0x80000000u | (uint32_t)p->d3d_srv_n | ((uint32_t)p->d3d_uav_n << 8) |
      ((uint32_t)p->d3d_cbv_n << 16) | ((uint32_t)p->d3d_cbv1_n << 24);
   unsigned num = 0;

   total = (unsigned)p->d3d_srv_n + p->d3d_uav_n + p->d3d_cbv_n + p->d3d_cbv1_n;
   RHI_D3D12_CS(cb)->d3d_self_view = NULL;
   if (compute)
   {
      /* The images this dispatch writes: one it also reads is read from
       * its copy. */
      const struct rhi_d3d_shader_info *info = &rhi_d3d_shader_infos[p->d3d_cs];
      for (i = 0; i < info->num_bindings; i++)
      {
         const struct rhi_d3d_binding *b = &info->bindings[i];
         const unsigned kind = b->set ? 0 : RHI_D3D12_CS(cb)->d3d_slot_kind[0][b->binding];
         const ImageView *view;
         if (b->kind != RHI_D3D_BIND_UAV || (kind != 3 && kind != 1))
            continue;
         view = (const ImageView *)(uintptr_t)cb->bindings.bindings[0][b->binding].image.fp.imageView;
         if (view)
            written[num_written++] = RHI_D3D12_VIEW(view)->d3d_image;
      }
      infos[n++] = &rhi_d3d_shader_infos[p->d3d_cs];
   }
   else
   {
      infos[n++] = &rhi_d3d_shader_infos[p->d3d_vs];
      infos[n++] = &rhi_d3d_shader_infos[p->d3d_ps];
   }

   /* One run of descriptors: the SRVs, then the UAVs, the CBVs and those
    * of set 1, each table as long as the program reads into it. */
   at_uav  = p->d3d_srv_n;
   at_cbv  = at_uav + p->d3d_uav_n;
   at_cbv1 = at_cbv + p->d3d_cbv_n;
/* A descriptor of the run: at place @at, of kind @kind (0 a copy of @src,
 * 1 constants, 2 a buffer written). */
#define RHI_D3D12_RUN_ADD(at, kind, what, range, src) do { if (num < RHI_D3D12_RUN_MAX) { \
      of[num][0] = ((uint64_t)(at) << 8) | (kind); \
      of[num][1] = (what); \
      of[num][2] = (range); \
      from[num++].ptr = (src); } } while (0)
   for (s = 0; s < n; s++)
      for (i = 0; i < infos[s]->num_bindings; i++)
      {
         const struct rhi_d3d_binding *b = &infos[s]->bindings[i];
         const ResourceBinding *rb;
         unsigned kind;
         if (b->set == 255 || b->set > 1)
            continue;
         rb = &cb->bindings.bindings[b->set][b->binding];
         kind = RHI_D3D12_CS(cb)->d3d_slot_kind[b->set][b->binding];
         if (b->kind == RHI_D3D_BIND_CB)
         {
            const unsigned size = RHI_D3D12_CS(cb)->d3d_cb_size[b->set][b->binding];
            if (size)
               RHI_D3D12_RUN_ADD((b->set ? at_cbv1 : at_cbv) + b->binding, 1,
                     RHI_D3D12_CS(cb)->d3d_cb_va[b->set][b->binding], size, 0);
            continue;
         }
         if (b->set)
            continue;
         if (b->kind == RHI_D3D_BIND_TEX || b->kind == RHI_D3D_BIND_SUBPASS)
         {
            D3D12_CPU_DESCRIPTOR_HANDLE src;
            uint64_t cookie;
            if (kind == 2)
            {
               const BufferView *view = (const BufferView *)(uintptr_t)rb->buffer_view;
               src = ((rhi_d3d12_view *)(uintptr_t)view->view)->d3d_srv;
               cookie = view->cookie_base.cookie;
            }
            else if (kind == 1 || kind == 3 || kind == 5)
            {
               const ImageView *view = (const ImageView *)(uintptr_t)rb->image.fp.imageView;
               unsigned w, self = 0;
               if (!view)
                  continue;
               cookie = view->cookie_base.cookie;
               for (w = 0; kind != 5 && w < num_written; w++)
                  if (written[w] == RHI_D3D12_VIEW(view)->d3d_image)
                     self = 1;
               if (kind == 5)
                  src = rhi_d3d12_shadow(view);
               else if (self)
               {
                  src = rhi_d3d12_shadow(view);
                  RHI_D3D12_CS(cb)->d3d_self_view = view;
               }
               else
               {
                  rhi_d3d12_image_state(cb, view->info.image, RHI_D3D12_SHADER_READ);
                  src = RHI_D3D12_VIEW(view)->d3d_srv;
               }
            }
            else
               continue;
            /* (a view has a descriptor of its own and one of its copy) */
            RHI_D3D12_RUN_ADD(b->binding, 0, cookie, src.ptr, src.ptr);
         }
         else if (b->kind == RHI_D3D_BIND_UAV)
         {
            if (kind == 4)
            {
               const Buffer *buffer = (const Buffer *)(uintptr_t)rb->buffer.buffer;
               rhi_d3d12_buffer_state(cb, buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
               RHI_D3D12_RUN_ADD(at_uav + b->binding, 2, buffer->cookie_base.cookie,
                     ((uint64_t)(rb->buffer.offset / 4) << 32) | (uint32_t)(rb->buffer.range / 4),
                     (SIZE_T)(uintptr_t)RHI_D3D12_BUFFER(buffer)->d3d_resource);
            }
            else if (kind == 3 || kind == 1)
            {
               const ImageView *view = (const ImageView *)(uintptr_t)rb->image.fp.imageView;
               if (!view || !(RHI_D3D12_VIEW(view)->d3d_kinds & 2))
                  continue;
               rhi_d3d12_image_state(cb, view->info.image, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
               RHI_D3D12_RUN_ADD(at_uav + b->binding, 0, view->cookie_base.cookie,
                     RHI_D3D12_VIEW(view)->d3d_uav.ptr, RHI_D3D12_VIEW(view)->d3d_uav.ptr);
            }
         }
      }
#undef RHI_D3D12_RUN_ADD
   if (total && (last->d3d_layout != layout || last->d3d_count != num ||
            memcmp(last->d3d_of, of, num * sizeof(of[0]))))
   {
      static const unsigned roots[4] = { RHI_D3D12_ROOT_SRV, RHI_D3D12_ROOT_UAV,
         RHI_D3D12_ROOT_CBV, RHI_D3D12_ROOT_CBV1 };
      unsigned at[4], len[4];
      gpu = rhi_d3d12_gpu_views(cb, total, &cpu);
      last->d3d_layout = layout;
      last->d3d_count  = num;
      memcpy(last->d3d_of, of, num * sizeof(of[0]));
      for (i = 0; i < num; i++)
      {
         D3D12_CPU_DESCRIPTOR_HANDLE dst;
         dst.ptr = cpu.ptr + (SIZE_T)(of[i][0] >> 8) * stride;
         if ((of[i][0] & 0xff) == 1)
         {
            D3D12_CONSTANT_BUFFER_VIEW_DESC cbv;
            cbv.BufferLocation = of[i][1];
            cbv.SizeInBytes    = (UINT)of[i][2];
            ID3D12Device_CreateConstantBufferView(dev, &cbv, dst);
         }
         else if ((of[i][0] & 0xff) == 2)
         {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
            memset(&uav, 0, sizeof(uav));
            uav.Format = DXGI_FORMAT_R32_TYPELESS;
            uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uav.Buffer.FirstElement = of[i][2] >> 32;
            uav.Buffer.NumElements = (UINT)of[i][2];
            uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            ID3D12Device_CreateUnorderedAccessView(dev, (ID3D12Resource *)(uintptr_t)from[i].ptr,
                  NULL, &uav, dst);
         }
         else
            ID3D12Device_CopyDescriptorsSimple(dev, 1, dst, from[i],
                  D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      }
      at[0] = 0;       len[0] = p->d3d_srv_n;
      at[1] = at_uav;  len[1] = p->d3d_uav_n;
      at[2] = at_cbv;  len[2] = p->d3d_cbv_n;
      at[3] = at_cbv1; len[3] = p->d3d_cbv1_n;
      for (i = 0; i < 4; i++)
      {
         D3D12_GPU_DESCRIPTOR_HANDLE t;
         if (!len[i])
            continue;
         t.ptr = gpu.ptr + (UINT64)at[i] * stride;
         if (compute)
            ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, roots[i], t);
         else
            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, roots[i], t);
      }
   }
   if (p->d3d_srv_n)
   {
      const D3D12_GPU_DESCRIPTOR_HANDLE samp = rhi_d3d12_sampler_table(cb);
      UINT64 *set = &RHI_D3D12_CS(cb)->d3d_sampler_table[compute ? 1 : 0];
      if (*set != samp.ptr)
      {
         *set = samp.ptr;
         if (compute)
            ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, RHI_D3D12_ROOT_SAMPLER, samp);
         else
            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, RHI_D3D12_ROOT_SAMPLER, samp);
      }
   }
}

/* Root arguments and tables for the shaders of the current program. */
static void rhi_d3d12_bind(CommandBuffer *cb, int compute, const uint32_t *groups)
{
   rhi_d3d12_program *p = (rhi_d3d12_program *)cb->current_program;
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   unsigned i;
   const int which = compute ? 1 : 0;
   const unsigned fslot = RHI_D3D12_CS(cb)->d3d_feedback_slot;
   const int subpass = !compute && fslot && RHI_D3D12_CS(cb)->d3d_feedback_view &&
      RHI_D3D12_CS(cb)->d3d_slot_kind[0][fslot - 1] == 5 &&
      ((p->d3d_srv_mask >> (fslot - 1)) & 1);

   if (p->d3d_reads_spec)
   {
      uint32_t spec[RHI_D3D_SPEC_CB_BYTES / 4];
      const uint32_t mask = cb->static_state.state.spec_constant_mask;
      memcpy(spec, p->d3d_spec_defaults, sizeof(spec));
      for (i = 0; i < VULKAN_NUM_SPEC_CONSTANTS; i++)
         if (mask & (1u << i))
            spec[i] = cb->potential_static_state.spec_constants[i];
      if (groups)
      {
         spec[32] = groups[0];
         spec[33] = groups[1];
         spec[34] = groups[2];
      }
      /* (a buffer per distinct set of values, not per draw) */
      if (!RHI_D3D12_CS(cb)->d3d_spec_set[which] ||
            memcmp(spec, RHI_D3D12_CS(cb)->d3d_spec_last[which], sizeof(spec)))
      {
         D3D12_GPU_VIRTUAL_ADDRESS va;
         memcpy(rhi_d3d12_upload(256, 256, &va), spec, sizeof(spec));
         memcpy(RHI_D3D12_CS(cb)->d3d_spec_last[which], spec, sizeof(spec));
         RHI_D3D12_CS(cb)->d3d_spec_set[which] = 1;
         if (compute)
            ID3D12GraphicsCommandList_SetComputeRootConstantBufferView(list, RHI_D3D12_ROOT_SPEC, va);
         else
            ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list, RHI_D3D12_ROOT_SPEC, va);
      }
   }
   if (p->d3d_reads_push && (!RHI_D3D12_CS(cb)->d3d_push_set[which] ||
            memcmp(cb->bindings.push_constant_data, RHI_D3D12_CS(cb)->d3d_push_last[which],
               VULKAN_PUSH_CONSTANT_SIZE)))
   {
      memcpy(RHI_D3D12_CS(cb)->d3d_push_last[which], cb->bindings.push_constant_data,
            VULKAN_PUSH_CONSTANT_SIZE);
      RHI_D3D12_CS(cb)->d3d_push_set[which] = 1;
      if (compute)
         ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(list, RHI_D3D12_ROOT_PUSH,
               VULKAN_PUSH_CONSTANT_SIZE / 4, cb->bindings.push_constant_data, 0);
      else
         ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(list, RHI_D3D12_ROOT_PUSH,
               VULKAN_PUSH_CONSTANT_SIZE / 4, cb->bindings.push_constant_data, 0);
   }
   if (RHI_D3D12_CS(cb)->d3d_tables_dirty)
   {
      rhi_d3d12_bind_tables(cb, compute);
      RHI_D3D12_CS(cb)->d3d_tables_dirty = 0;
   }
   /* A feedback draw reads the attachment as it is before that draw: the
    * copy is made again each time, its descriptor stays the one it was. */
   if (subpass && !RHI_D3D12_CS(cb)->d3d_feedback_drawn)
      rhi_d3d12_shadow_copy(cb, RHI_D3D12_CS(cb)->d3d_feedback_view);
   if (compute && RHI_D3D12_CS(cb)->d3d_self_view)
      rhi_d3d12_self_copy(cb, RHI_D3D12_CS(cb)->d3d_self_view);
}

/* Whether the current program's draw reads the attachment it draws to. */
static int rhi_d3d12_feedback_reads(const CommandBuffer *cb)
{
   const rhi_d3d12_program *p = (const rhi_d3d12_program *)cb->current_program;
   const unsigned fslot = RHI_D3D12_CS(cb)->d3d_feedback_slot;
   return p && fslot && RHI_D3D12_CS(cb)->d3d_feedback_view &&
      RHI_D3D12_CS(cb)->d3d_slot_kind[0][fslot - 1] == 5 &&
      ((p->d3d_srv_mask >> (fslot - 1)) & 1);
}

/* A multisampled attachment's copy for the feedback draw about to be
 * made. D3D12 copies a multisampled texture only whole; so the part the
 * draw can cover is drawn into the copy instead, sample for sample: the
 * copy becomes the target, one triangle over it inside the scissor runs
 * the renderer's copy program on the attachment, and the pass's targets
 * come back. The draw goes through the layer's own entry points, so what
 * the list has set stays what the layer believes it has set; the
 * renderer's state is put back as it was and marked to be looked at
 * again. False when it cannot be drawn: the whole image is then copied. */
static bool rhi_d3d12_feedback_draw_copy(CommandBuffer *cb)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   const ImageView *view = RHI_D3D12_CS(cb)->d3d_feedback_view;
   rhi_d3d12_image *img = RHI_D3D12_VIEW(view)->d3d_image;
   const ImageCreateInfo *ci = &view->info.image->create_info;
   const VkRect2D *fr = &RHI_D3D12_CS(cb)->d3d_feedback_rect;
   const ImageView *depth = RHI_D3D12_CS(cb)->d3d_depth;
   const unsigned num_color = RHI_D3D12_CS(cb)->d3d_num_color;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv[VULKAN_NUM_ATTACHMENTS], dsv;
   uint8_t kinds[sizeof(RHI_D3D12_CS(cb)->d3d_slot_kind)];
   const D3D12_VERTEX_BUFFER_VIEW vb_view = RHI_D3D12_CS(cb)->d3d_vbv[0];
   CommandBuffer saved;
   struct
   {
      float inv_size[2];
      int32_t size[2];
   } push;
   VkViewport vp;
   VkRect2D sc;
   LONG l = cb->scissor.offset.x, t = cb->scissor.offset.y;
   LONG r = l + (LONG)cb->scissor.extent.width, b = t + (LONG)cb->scissor.extent.height;
   unsigned i;

   if (!rhi_d3d12.d3d_copy_program || !bh_get(&rhi_d3d12.d3d_copy_vb) || !img->d3d_shadow)
      return false;
   if (!img->d3d_shadow_has_rtv)
   {
      D3D12_RENDER_TARGET_VIEW_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.Format = img->d3d_format;
      desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
      img->d3d_shadow_rtv_index = rhi_d3d12_heap_take(&rhi_d3d12.d3d_rtv, &img->d3d_shadow_rtv);
      img->d3d_shadow_has_rtv = 1;
      ID3D12Device_CreateRenderTargetView(rhi_d3d12.d3d_device, img->d3d_shadow, &desc,
            img->d3d_shadow_rtv);
   }
   if (fr->extent.width && fr->extent.height)
   {
      if (fr->offset.x > l) l = fr->offset.x;
      if (fr->offset.y > t) t = fr->offset.y;
      if (fr->offset.x + (LONG)fr->extent.width < r) r = fr->offset.x + (LONG)fr->extent.width;
      if (fr->offset.y + (LONG)fr->extent.height < b) b = fr->offset.y + (LONG)fr->extent.height;
   }
   if (l < 0) l = 0;
   if (t < 0) t = 0;
   if (r > (LONG)ci->width) r = (LONG)ci->width;
   if (b > (LONG)ci->height) b = (LONG)ci->height;
   if (r <= l || b <= t)
      return true;   /* (nothing can be drawn) */

   saved = *cb;
   memcpy(kinds, RHI_D3D12_CS(cb)->d3d_slot_kind, sizeof(kinds));
   rhi_d3d12.d3d_in_copy = 1;
   rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, D3D12_RESOURCE_STATE_RENDER_TARGET);
   ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &img->d3d_shadow_rtv, FALSE, NULL);
   RHI_D3D12_CS(cb)->d3d_depth = NULL;
   RHI_D3D12_CS(cb)->d3d_num_color = 1;
   RHI_D3D12_CS(cb)->d3d_cur_pso = NULL;

   commandbuffer_set_program(cb, rhi_d3d12.d3d_copy_program);
   commandbuffer_set_quad_state(cb);
   commandbuffer_set_primitive_topology(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   /* (binding it puts the attachment in a state to be read) */
   commandbuffer_set_texture_view_stock(cb, 0, 1, view, StockSampler_NearestClamp);
   push.inv_size[0] = push.inv_size[1] = 1.0f;
   push.size[0] = (int32_t)ci->width;
   push.size[1] = (int32_t)ci->height;
   commandbuffer_push_constants(cb, &push, 0, sizeof(push));
   commandbuffer_set_vertex_attrib(cb, 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0);
   commandbuffer_set_vertex_attrib(cb, 1, 0, VK_FORMAT_R32_SFLOAT, 16);
   commandbuffer_set_vertex_binding(cb, 0, bh_get(&rhi_d3d12.d3d_copy_vb), 0, 20,
         VK_VERTEX_INPUT_RATE_VERTEX);
   vp.x = 0.0f;
   vp.y = 0.0f;
   vp.width = (float)ci->width;
   vp.height = (float)ci->height;
   vp.minDepth = 0.0f;
   vp.maxDepth = 1.0f;
   commandbuffer_set_viewport(cb, &vp);
   sc.offset.x = (int32_t)l;
   sc.offset.y = (int32_t)t;
   sc.extent.width = (uint32_t)(r - l);
   sc.extent.height = (uint32_t)(b - t);
   commandbuffer_set_scissor(cb, &sc);
   commandbuffer_draw(cb, 3, 1, 0, 0);

   /* The attachment is a target again, the copy to be read, and the
    * renderer's state its own. */
   rhi_d3d12_transition(list, img->d3d_shadow, &img->d3d_shadow_state, RHI_D3D12_SHADER_READ);
   rhi_d3d12_transition(list, img->d3d_resource, &img->d3d_state, D3D12_RESOURCE_STATE_RENDER_TARGET);
   for (i = 0; i < num_color; i++)
      rtv[i] = RHI_D3D12_VIEW(RHI_D3D12_CS(cb)->d3d_color[i])->d3d_rtv;
   if (depth)
      dsv = RHI_D3D12_VIEW(depth)->d3d_dsv;
   ID3D12GraphicsCommandList_OMSetRenderTargets(list, num_color, rtv, FALSE, depth ? &dsv : NULL);
   *cb = saved;
   RHI_D3D12_CS(cb)->d3d_vbv[0] = vb_view;
   memcpy(RHI_D3D12_CS(cb)->d3d_slot_kind, kinds, sizeof(kinds));
   RHI_D3D12_CS(cb)->d3d_depth = depth;
   RHI_D3D12_CS(cb)->d3d_num_color = num_color;
   RHI_D3D12_CS(cb)->d3d_cur_pso = NULL;
   RHI_D3D12_CS(cb)->d3d_tables_dirty = 1;
   cb->dirty = ~0u;
   cb->dirty_sets = ~0u;
   cb->dirty_vbos = ~0u;
   rhi_d3d12.d3d_in_copy = 0;
   return true;
}

static bool rhi_d3d12_flush_graphics(CommandBuffer *cb)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(cb);
   ID3D12PipelineState *pso;
   const State *st = &cb->static_state.state;
   unsigned i;
   if (!cb->current_program)
      return false;
   /* (before anything of this draw's is set: it sets its own) */
   RHI_D3D12_CS(cb)->d3d_feedback_drawn = !rhi_d3d12.d3d_in_copy && rhi_d3d12_feedback_reads(cb) &&
      (unsigned)RHI_D3D12_CS(cb)->d3d_feedback_view->info.image->create_info.samples > 1 &&
      rhi_d3d12_feedback_draw_copy(cb);
   /* (the table is asked only when what it is keyed by changed) */
   pso = RHI_D3D12_CS(cb)->d3d_cur_pso;
   if (!pso || (cb->dirty & (COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT |
               COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT | COMMAND_BUFFER_DIRTY_PIPELINE_BIT)))
   {
      pso = rhi_d3d12_graphics_pso(cb);
      RHI_D3D12_CS(cb)->d3d_cur_pso = pso;
      if (!pso)
         return false;
   }
   if (pso != RHI_D3D12_CS(cb)->d3d_bound_pso)
   {
      ID3D12GraphicsCommandList_SetPipelineState(list, pso);
      RHI_D3D12_CS(cb)->d3d_bound_pso = pso;
      /* The vertex buffers again with a new pipeline. D3D12 keeps them
       * bound; vkd3d-proton on lavapipe (what tools/d3dhost runs on) gives
       * zeros to the inputs the new pipeline reads and the old did not. */
      cb->dirty_vbos = ~0u;
   }
   {
      /* Topology, blend factor, viewport and scissor: set when they
       * change. Most of a frame's draws come one after another with the
       * same ones. */
      D3D_PRIMITIVE_TOPOLOGY topo;
      float f[4];
      /* A colour factor of the constant alpha: D3D12's blend factor has
       * no such thing, so its RGB carries the alpha then. */
      int ca = st->src_color_blend == VK_BLEND_FACTOR_CONSTANT_ALPHA ||
         st->src_color_blend == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA ||
         st->dst_color_blend == VK_BLEND_FACTOR_CONSTANT_ALPHA ||
         st->dst_color_blend == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
      switch (st->topology)
      {
         case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:     topo = D3D_PRIMITIVE_TOPOLOGY_POINTLIST; break;
         case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:      topo = D3D_PRIMITIVE_TOPOLOGY_LINELIST; break;
         case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:     topo = D3D_PRIMITIVE_TOPOLOGY_LINESTRIP; break;
         case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: topo = D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; break;
         default:                                   topo = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST; break;
      }
      if ((unsigned)topo != RHI_D3D12_CS(cb)->d3d_bound_topology)
      {
         ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, topo);
         RHI_D3D12_CS(cb)->d3d_bound_topology = (unsigned)topo;
      }
      memcpy(f, cb->potential_static_state.blend_constants, sizeof(f));
      if (ca)
         f[0] = f[1] = f[2] = f[3];
      if (!RHI_D3D12_CS(cb)->d3d_factor_set || memcmp(f, RHI_D3D12_CS(cb)->d3d_bound_factor, sizeof(f)))
      {
         ID3D12GraphicsCommandList_OMSetBlendFactor(list, f);
         memcpy(RHI_D3D12_CS(cb)->d3d_bound_factor, f, sizeof(f));
         RHI_D3D12_CS(cb)->d3d_factor_set = 1;
      }
      if (memcmp(&cb->viewport, &RHI_D3D12_CS(cb)->d3d_bound_viewport, sizeof(cb->viewport)))
      {
         D3D12_VIEWPORT vp;
         vp.TopLeftX = cb->viewport.x;
         vp.TopLeftY = cb->viewport.y;
         vp.Width = cb->viewport.width;
         vp.Height = cb->viewport.height;
         vp.MinDepth = cb->viewport.minDepth;
         vp.MaxDepth = cb->viewport.maxDepth;
         ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp);
         RHI_D3D12_CS(cb)->d3d_bound_viewport = cb->viewport;
      }
      if (!RHI_D3D12_CS(cb)->d3d_scissor_set ||
            memcmp(&cb->scissor, &RHI_D3D12_CS(cb)->d3d_bound_scissor, sizeof(cb->scissor)))
      {
         D3D12_RECT sc;
         sc.left = cb->scissor.offset.x;
         sc.top = cb->scissor.offset.y;
         sc.right = sc.left + (LONG)cb->scissor.extent.width;
         sc.bottom = sc.top + (LONG)cb->scissor.extent.height;
         ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sc);
         RHI_D3D12_CS(cb)->d3d_bound_scissor = cb->scissor;
         RHI_D3D12_CS(cb)->d3d_scissor_set = 1;
      }
   }
   for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
      if ((cb->dirty_vbos & (1u << i)) && RHI_D3D12_CS(cb)->d3d_vbv[i].BufferLocation)
         ID3D12GraphicsCommandList_IASetVertexBuffers(list, i, 1, &RHI_D3D12_CS(cb)->d3d_vbv[i]);
   cb->dirty_vbos = 0;
   rhi_d3d12_bind(cb, 0, NULL);
   cb->dirty = 0;
   return true;
}

static void commandbuffer_draw(struct CommandBuffer *self, uint32_t vertex_count,
      uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance)
{
   if (rhi_d3d12_flush_graphics(self))
      ID3D12GraphicsCommandList_DrawInstanced(RHI_D3D12_LIST(self), vertex_count,
            instance_count, first_vertex, first_instance);
}

static void commandbuffer_draw_indexed(struct CommandBuffer *self, uint32_t index_count,
      uint32_t first_index)
{
   D3D12_INDEX_BUFFER_VIEW ibv;
   if (!rhi_d3d12_flush_graphics(self))
      return;
   ibv.BufferLocation = RHI_D3D12_CS(self)->d3d_index_va;
   ibv.SizeInBytes = RHI_D3D12_CS(self)->d3d_index_bytes;
   ibv.Format = DXGI_FORMAT_R32_UINT;
   ID3D12GraphicsCommandList_IASetIndexBuffer(RHI_D3D12_LIST(self), &ibv);
   ID3D12GraphicsCommandList_DrawIndexedInstanced(RHI_D3D12_LIST(self), index_count, 1,
         first_index, 0, 0);
}

static void rhi_d3d12_blit_state(CommandBuffer *cb)
{
   commandbuffer_set_program(cb, rhi_d3d12.d3d_blit_program);
   commandbuffer_set_quad_state(cb);
   commandbuffer_set_primitive_topology(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_vertex_attrib(cb, 0, 0, VK_FORMAT_R32G32_SFLOAT, 0);
}

#ifndef RHI_D3D12_DEVICE_ONLY
static void device_prepared_in_use(Device *self) { (void)self; }
static unsigned device_prepares_pipelines(Device *self)
{
   (void)self;
   return DEVICE_PREPARES_STATES;
}

/* The state set and the bindings made until the end are the list's own:
 * the command buffer comes back as it was, with nothing recorded. */
static void commandbuffer_prepare_begin(struct CommandBuffer *self)
{
   /* (what the file listed first: it is not to be listed again) */
   rhi_d3d12_cache_build();
   rhi_d3d12.d3d_prepare_saved = *self;
   memcpy(rhi_d3d12.d3d_prepare_kinds, RHI_D3D12_CS(self)->d3d_slot_kind,
         sizeof(rhi_d3d12.d3d_prepare_kinds));
   rhi_d3d12.d3d_prepare_count = 0;
   memset(self->vbo.input_rates, 0, sizeof(self->vbo.input_rates));
   self->framebuffer = (const Framebuffer *)(uintptr_t)1;
}

static void commandbuffer_prepare_target(struct CommandBuffer *self, const PrepareTarget *target)
{
   unsigned i;
   (void)self;
   memset(rhi_d3d12.d3d_prepare_formats, 0, sizeof(rhi_d3d12.d3d_prepare_formats));
   rhi_d3d12.d3d_prepare_formats[0] = rhi_d3d12_format(target->color);
   rhi_d3d12.d3d_prepare_num_color  = 1;
   for (i = 0; i < 2 && target->also[i] != VK_FORMAT_UNDEFINED; i++)
      rhi_d3d12.d3d_prepare_formats[rhi_d3d12.d3d_prepare_num_color++] = rhi_d3d12_format(target->also[i]);
   rhi_d3d12.d3d_prepare_formats[VULKAN_NUM_ATTACHMENTS] = target->depth ? rhi_d3d12_format(target->depth) : DXGI_FORMAT_UNKNOWN;
   rhi_d3d12.d3d_prepare_samples = target->samples ? target->samples : 1;
}

/* (a compute program has the one pipeline it was made with) */
static void commandbuffer_prepare_dispatch(struct CommandBuffer *self) { (void)self; }

static void commandbuffer_prepare_draw(struct CommandBuffer *self)
{
   const unsigned samples = rhi_d3d12.d3d_prepare_samples;
   const DXGI_FORMAT *formats = rhi_d3d12.d3d_prepare_formats;
   const rhi_d3d12_pso *e;
   unsigned i;
   uint64_t key;
   if (!self->current_program || rhi_d3d12.d3d_prepare_count == RHI_D3D12_PREPARE_MAX)
      return;
   key = rhi_d3d12_pso_key(self, formats, samples);
   e = rhi_d3d12_pso_slot(key);
   if (!e || e->d3d_key == key)
      return;
   for (i = 0; i < rhi_d3d12.d3d_prepare_count; i++)
      if (rhi_d3d12.d3d_prepare_recipes[i].d3d_key[0] == (uint32_t)key &&
            rhi_d3d12.d3d_prepare_recipes[i].d3d_key[1] == (uint32_t)(key >> 32))
         return;
   rhi_d3d12_fill_recipe(self, &rhi_d3d12.d3d_prepare_recipes[rhi_d3d12.d3d_prepare_count++],
         key, formats, rhi_d3d12.d3d_prepare_num_color, samples);
}

static void commandbuffer_prepare_end(struct CommandBuffer *self)
{
   /* The layer's own draw, a replacement page's levels: with the first
    * replaced texture otherwise, in play. */
   if (rhi_d3d12.d3d_blit_program)
   {
      PrepareTarget page;
      memset(&page, 0, sizeof(page));
      page.color   = VK_FORMAT_R8G8B8A8_UNORM;
      page.samples = 1;
      commandbuffer_prepare_target(self, &page);
      rhi_d3d12_blit_state(self);
      commandbuffer_prepare_draw(self);
   }
   *self = rhi_d3d12.d3d_prepare_saved;
   memcpy(RHI_D3D12_CS(self)->d3d_slot_kind, rhi_d3d12.d3d_prepare_kinds,
         sizeof(rhi_d3d12.d3d_prepare_kinds));
   RHI_D3D12_CS(self)->d3d_cur_pso      = NULL;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   self->dirty      = ~0u;
   self->dirty_sets = ~0u;
   self->dirty_vbos = ~0u;
   rhi_d3d12.d3d_cache_recipes = rhi_d3d12.d3d_prepare_recipes;
   rhi_d3d12.d3d_cache_count   = rhi_d3d12.d3d_prepare_count;
   if (rhi_d3d12.d3d_prepare_count)
      rhi_d3d12.d3d_cache_dirty = 1;
   rhi_d3d12_warm_start();
}
#endif

static void commandbuffer_dispatch(struct CommandBuffer *self, uint32_t groups_x,
      uint32_t groups_y, uint32_t groups_z)
{
   ID3D12PipelineState *pso;
   uint32_t groups[3];
   if (!self->current_program)
      return;
   pso = rhi_d3d12_compute_pso(self);
   if (!pso)
      return;
   groups[0] = groups_x; groups[1] = groups_y; groups[2] = groups_z;
   ID3D12GraphicsCommandList_SetPipelineState(RHI_D3D12_LIST(self), pso);
   RHI_D3D12_CS(self)->d3d_bound_pso = pso;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   rhi_d3d12_bind(self, 1, groups);
   ID3D12GraphicsCommandList_Dispatch(RHI_D3D12_LIST(self), groups_x, groups_y, groups_z);
}

/* ------------------------------------------------------------------ */
/* Render targets                                                     */

static void commandbuffer_begin_render_pass(struct CommandBuffer *self,
      const RenderPassInfo *info, VkSubpassContents contents)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(self);
   D3D12_CPU_DESCRIPTOR_HANDLE rtv[VULKAN_NUM_ATTACHMENTS], dsv;
   D3D12_RECT clear;
   VkRect2D area;
   unsigned i, w = 0, h = 0;
   (void)contents;
   RHI_D3D12_CS(self)->d3d_num_color = info->num_color_attachments;
   RHI_D3D12_CS(self)->d3d_depth = info->depth_stencil;
   RHI_D3D12_CS(self)->d3d_samples = 1;
   RHI_D3D12_CS(self)->d3d_cur_pso = NULL;   /* (keyed by the pass's formats as well) */
   for (i = 0; i < info->num_color_attachments; i++)
   {
      const ImageView *v = info->color_attachments[i];
      const ImageCreateInfo *ci = &v->info.image->create_info;
      RHI_D3D12_CS(self)->d3d_color[i] = v;
      rhi_d3d12_image_state(self, v->info.image, D3D12_RESOURCE_STATE_RENDER_TARGET);
      rtv[i] = RHI_D3D12_VIEW(v)->d3d_rtv;
      w = ci->width >> v->info.base_level;
      h = ci->height >> v->info.base_level;
      RHI_D3D12_CS(self)->d3d_samples = ci->samples ? (unsigned)ci->samples : 1;
   }
   if (info->depth_stencil)
   {
      const ImageCreateInfo *ci = &info->depth_stencil->info.image->create_info;
      rhi_d3d12_image_state(self, info->depth_stencil->info.image, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      dsv = RHI_D3D12_VIEW(info->depth_stencil)->d3d_dsv;
      if (!w)
      {
         w = ci->width;
         h = ci->height;
         RHI_D3D12_CS(self)->d3d_samples = ci->samples ? (unsigned)ci->samples : 1;
      }
   }
   ID3D12GraphicsCommandList_OMSetRenderTargets(list, info->num_color_attachments, rtv, FALSE,
         info->depth_stencil ? &dsv : NULL);
   /* As Vulkan's render area: the pass clears and draws inside it only,
    * with the viewport the whole attachment (the shaders take the
    * fragment position as VRAM coordinates). */
   area = info->render_area;
   if ((uint32_t)area.offset.x > w) area.offset.x = (int32_t)w;
   if ((uint32_t)area.offset.y > h) area.offset.y = (int32_t)h;
   if (w - (uint32_t)area.offset.x < area.extent.width)  area.extent.width  = w - (uint32_t)area.offset.x;
   if (h - (uint32_t)area.offset.y < area.extent.height) area.extent.height = h - (uint32_t)area.offset.y;
   clear.left   = area.offset.x;
   clear.top    = area.offset.y;
   clear.right  = area.offset.x + (LONG)area.extent.width;
   clear.bottom = area.offset.y + (LONG)area.extent.height;
   if (area.extent.width && area.extent.height)
   {
      for (i = 0; i < info->num_color_attachments; i++)
         if (info->clear_attachments & (1u << i))
            ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv[i],
                  info->clear_color[i].float32, 1, &clear);
      if (info->depth_stencil && (info->op_flags & RENDER_PASS_OP_CLEAR_DEPTH_STENCIL_BIT))
         ID3D12GraphicsCommandList_ClearDepthStencilView(list, dsv, D3D12_CLEAR_FLAG_DEPTH,
               info->clear_depth_stencil.depth, 0, 1, &clear);
   }
   self->viewport.x = 0.0f;
   self->viewport.y = 0.0f;
   self->viewport.width = (float)w;
   self->viewport.height = (float)h;
   self->viewport.minDepth = 0.0f;
   self->viewport.maxDepth = 1.0f;
   self->scissor = area;
   self->current_subpass = 0;
   RHI_D3D12_CS(self)->d3d_in_pass = 1;
   /* The shared code asks "is there a framebuffer" of these. */
   self->framebuffer = (const Framebuffer *)(uintptr_t)1;
   self->actual_render_pass = (const RenderPass *)(uintptr_t)1;
   commandbuffer_begin_graphics(self);
}

static void commandbuffer_next_subpass(struct CommandBuffer *self)
{
   self->current_subpass++;
   self->dirty = ~0u;
   self->dirty_sets = ~0u;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
}

static void commandbuffer_end_render_pass(struct CommandBuffer *self)
{
   RHI_D3D12_CS(self)->d3d_in_pass = 0;
   RHI_D3D12_CS(self)->d3d_num_color = 0;
   RHI_D3D12_CS(self)->d3d_depth = NULL;
   self->framebuffer = NULL;
   self->actual_render_pass = NULL;
   commandbuffer_begin_compute(self);
}

static bool device_can_clear_depth_rects(void) { return true; }

static void commandbuffer_clear_depth_rects(struct CommandBuffer *self, VkFormat format,
      float depth, unsigned count, const VkRect2D *rects)
{
   D3D12_RECT r[8];
   unsigned i;
   (void)format;
   if (!RHI_D3D12_CS(self)->d3d_depth)
      return;
   if (count > 8)
      count = 8;
   for (i = 0; i < count; i++)
   {
      r[i].left = rects[i].offset.x;
      r[i].top = rects[i].offset.y;
      r[i].right = r[i].left + (LONG)rects[i].extent.width;
      r[i].bottom = r[i].top + (LONG)rects[i].extent.height;
   }
   ID3D12GraphicsCommandList_ClearDepthStencilView(RHI_D3D12_LIST(self),
         RHI_D3D12_VIEW(RHI_D3D12_CS(self)->d3d_depth)->d3d_dsv, D3D12_CLEAR_FLAG_DEPTH,
         depth, 0, count, r);
}

/* ------------------------------------------------------------------ */
/* Barriers: resource states are tracked per object and moved where an
 * object is used, so Vulkan's layouts and barriers need nothing here. */

static void commandbuffer_image_barrier(struct CommandBuffer *self, const Image *image,
      VkImageLayout old_layout, VkImageLayout new_layout, VkPipelineStageFlags src_stage,
      VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)self; (void)image; (void)old_layout; (void)new_layout; (void)src_stage;
   (void)src_access; (void)dst_stage; (void)dst_access;
}

static void commandbuffer_barrier_simple(struct CommandBuffer *self,
      VkPipelineStageFlags src_stage, VkAccessFlags src_access,
      VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)self; (void)src_stage; (void)src_access; (void)dst_stage; (void)dst_access;
}

static void commandbuffer_memory_barrier(struct CommandBuffer *self,
      VkPipelineStageFlags src_stage, VkAccessFlags src_access,
      VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)self; (void)src_stage; (void)src_access; (void)dst_stage; (void)dst_access;
}

static void commandbuffer_full_barrier(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_pixel_barrier(struct CommandBuffer *self) { (void)self; }

/* ------------------------------------------------------------------ */
/* Copies and clears                                                  */

static void commandbuffer_copy_buffer(struct CommandBuffer *self, const Buffer *dst,
      VkDeviceSize dst_offset, const Buffer *src, VkDeviceSize src_offset, VkDeviceSize size)
{
   rhi_d3d12_buffer_state(self, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
   rhi_d3d12_buffer_state(self, dst, D3D12_RESOURCE_STATE_COPY_DEST);
   ID3D12GraphicsCommandList_CopyBufferRegion(RHI_D3D12_LIST(self),
         RHI_D3D12_BUFFER(dst)->d3d_resource, dst_offset,
         RHI_D3D12_BUFFER(src)->d3d_resource, src_offset, size);
}

static void commandbuffer_copy_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   D3D12_TEXTURE_COPY_LOCATION to, from;
   D3D12_BOX box;
   memset(&to, 0, sizeof(to));
   memset(&from, 0, sizeof(from));
   to.pResource = RHI_D3D12_IMAGE(dst)->d3d_resource;
   from.pResource = RHI_D3D12_IMAGE(src)->d3d_resource;
   box.left = (UINT)src_offset->x;
   box.top = (UINT)src_offset->y;
   box.front = (UINT)src_offset->z;
   box.right = box.left + extent->width;
   box.bottom = box.top + extent->height;
   box.back = box.front + extent->depth;
   rhi_d3d12_image_state(self, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
   rhi_d3d12_image_state(self, dst, D3D12_RESOURCE_STATE_COPY_DEST);
   ID3D12GraphicsCommandList_CopyTextureRegion(RHI_D3D12_LIST(self), &to,
         (UINT)dst_offset->x, (UINT)dst_offset->y, (UINT)dst_offset->z, &from, &box);
}

/* The scratch buffer, at least @bytes large. It starts small: only a
 * readback whose rows D3D12 cannot lay out as Vulkan packs them goes
 * through it, and one larger than it has seen makes a larger one (the
 * old one is released once the GPU is past it). */
static bool rhi_d3d12_scratch(UINT64 bytes)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *res = NULL;
   if (rhi_d3d12.d3d_scratch && rhi_d3d12.d3d_scratch_bytes >= bytes)
      return true;
   bytes = (bytes + 0xfffffu) & ~(UINT64)0xfffffu;
   memset(&heap, 0, sizeof(heap));
   memset(&desc, 0, sizeof(desc));
   heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = bytes;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(rhi_d3d12.d3d_device, &heap, D3D12_HEAP_FLAG_NONE,
               &desc, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&res)) || !res)
      return false;
   rhi_d3d12_defer_release((IUnknown *)rhi_d3d12.d3d_scratch);
   rhi_d3d12.d3d_scratch       = res;
   rhi_d3d12.d3d_scratch_bytes = bytes;
   rhi_d3d12.d3d_scratch_state = D3D12_RESOURCE_STATE_COPY_DEST;
   return true;
}

/* Vulkan packs the rows; D3D12 wants each on a 256 byte pitch and the
 * first at a multiple of 512. Where the packed layout is not that, the
 * texels go through a scratch buffer and are packed row by row on the
 * GPU. */
static void commandbuffer_copy_image_to_buffer(struct CommandBuffer *self, const Buffer *dst,
      const Image *src, VkDeviceSize buffer_offset, const VkOffset3D *offset,
      const VkExtent3D *extent, unsigned row_length, unsigned slice_height,
      const VkImageSubresourceLayers *subresource)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(self);
   rhi_d3d12_image *img = RHI_D3D12_IMAGE(src);
   unsigned texel = tfl_format_block_size(src->create_info.format);
   unsigned packed = (row_length ? row_length : extent->width) * texel;
   unsigned bytes = extent->width * texel;
   unsigned pitch = (bytes + 255) & ~255u, row;
   int direct = packed == pitch && !(buffer_offset & 511);
   D3D12_TEXTURE_COPY_LOCATION to, from;
   D3D12_BOX box;
   (void)slice_height;
   memset(&to, 0, sizeof(to));
   memset(&from, 0, sizeof(from));
   from.pResource = img->d3d_resource;
   from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   from.SubresourceIndex = subresource ? subresource->mipLevel : 0;
   to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   to.PlacedFootprint.Footprint.Format = img->d3d_format;
   to.PlacedFootprint.Footprint.Width = extent->width;
   to.PlacedFootprint.Footprint.Height = extent->height;
   to.PlacedFootprint.Footprint.Depth = 1;
   to.PlacedFootprint.Footprint.RowPitch = pitch;
   box.left = (UINT)offset->x;
   box.top = (UINT)offset->y;
   box.front = 0;
   box.right = box.left + extent->width;
   box.bottom = box.top + extent->height;
   box.back = 1;
   rhi_d3d12_image_state(self, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
   if (direct)
   {
      to.pResource = RHI_D3D12_BUFFER(dst)->d3d_resource;
      to.PlacedFootprint.Offset = buffer_offset;
      rhi_d3d12_buffer_state(self, dst, D3D12_RESOURCE_STATE_COPY_DEST);
      ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, &box);
      return;
   }
   if (!rhi_d3d12_scratch((UINT64)pitch * extent->height))
   {
      LOGE("[D3D12] no memory for a readback's scratch buffer\n");
      return;
   }
   to.pResource = rhi_d3d12.d3d_scratch;
   rhi_d3d12_transition(list, rhi_d3d12.d3d_scratch, &rhi_d3d12.d3d_scratch_state,
         D3D12_RESOURCE_STATE_COPY_DEST);
   ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, &box);
   rhi_d3d12_transition(list, rhi_d3d12.d3d_scratch, &rhi_d3d12.d3d_scratch_state,
         D3D12_RESOURCE_STATE_COPY_SOURCE);
   rhi_d3d12_buffer_state(self, dst, D3D12_RESOURCE_STATE_COPY_DEST);
   for (row = 0; row < extent->height; row++)
      ID3D12GraphicsCommandList_CopyBufferRegion(list, RHI_D3D12_BUFFER(dst)->d3d_resource,
            buffer_offset + (UINT64)row * packed, rhi_d3d12.d3d_scratch, (UINT64)row * pitch, bytes);
}

/* A render target view of one level of a single-sampled colour
 * attachment image, made at its first use and kept with the image. */
static bool rhi_d3d12_level_rtv(const Image *image, unsigned level, D3D12_CPU_DESCRIPTOR_HANDLE *out)
{
   rhi_d3d12_image *img = RHI_D3D12_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   if (level >= RHI_D3D12_BLIT_LEVELS || level >= ci->levels || (unsigned)ci->samples > 1 ||
         !(ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || ci->type == VK_IMAGE_TYPE_3D)
      return false;
   if (!(img->d3d_level_rtv_made & (1u << level)))
   {
      D3D12_RENDER_TARGET_VIEW_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.Format = img->d3d_format;
      desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
      desc.Texture2D.MipSlice = level;
      img->d3d_level_rtv_index[level] = rhi_d3d12_heap_take(&rhi_d3d12.d3d_rtv, &img->d3d_level_rtv[level]);
      img->d3d_level_rtv_made |= 1u << level;
      ID3D12Device_CreateRenderTargetView(rhi_d3d12.d3d_device, img->d3d_resource, &desc,
            img->d3d_level_rtv[level]);
   }
   *out = img->d3d_level_rtv[level];
   return true;
}

static void commandbuffer_clear_image(struct CommandBuffer *self, const Image *image,
      const VkClearValue *value)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(self);
   rhi_d3d12_view *v = RHI_D3D12_VIEW(image->view.data);
   if (v->d3d_kinds & 4)
   {
      const unsigned levels = image->create_info.levels;
      unsigned level;
      rhi_d3d12_image_state(self, image, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ID3D12GraphicsCommandList_ClearRenderTargetView(list, v->d3d_rtv, value->color.float32, 0, NULL);
      /* (every level, as Vulkan's clear) */
      for (level = 1; level < levels && level < RHI_D3D12_BLIT_LEVELS; level++)
      {
         D3D12_CPU_DESCRIPTOR_HANDLE rtv;
         if (rhi_d3d12_level_rtv(image, level, &rtv))
            ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, value->color.float32, 0, NULL);
      }
   }
   else if (v->d3d_kinds & 8)
   {
      rhi_d3d12_image_state(self, image, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      ID3D12GraphicsCommandList_ClearDepthStencilView(list, v->d3d_dsv, D3D12_CLEAR_FLAG_DEPTH,
            value->depthStencil.depth, 0, 0, NULL);
   }
   else if (v->d3d_kinds & 2)
   {
      D3D12_CPU_DESCRIPTOR_HANDLE cpu;
      D3D12_GPU_DESCRIPTOR_HANDLE gpu = rhi_d3d12_gpu_views(self, 1, &cpu);
      DXGI_FORMAT f = RHI_D3D12_IMAGE(image)->d3d_format;
      ID3D12Device_CopyDescriptorsSimple(rhi_d3d12.d3d_device, 1, cpu, v->d3d_uav,
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      rhi_d3d12_image_state(self, image, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      if (f == DXGI_FORMAT_R32_UINT || f == DXGI_FORMAT_R16_UINT || f == DXGI_FORMAT_R8G8B8A8_UINT ||
            f == DXGI_FORMAT_R16G16B16A16_UINT || f == DXGI_FORMAT_R32G32B32A32_UINT)
         ID3D12GraphicsCommandList_ClearUnorderedAccessViewUint(list, gpu, v->d3d_uav,
               RHI_D3D12_IMAGE(image)->d3d_resource, value->color.uint32, 0, NULL);
      else
         ID3D12GraphicsCommandList_ClearUnorderedAccessViewFloat(list, gpu, v->d3d_uav,
               RHI_D3D12_IMAGE(image)->d3d_resource, value->color.float32, 0, NULL);
   }
}

static void commandbuffer_resolve_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   (void)dst_offset; (void)src_offset; (void)extent;
   rhi_d3d12_image_state(self, src, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
   rhi_d3d12_image_state(self, dst, D3D12_RESOURCE_STATE_RESOLVE_DEST);
   ID3D12GraphicsCommandList_ResolveSubresource(RHI_D3D12_LIST(self),
         RHI_D3D12_IMAGE(dst)->d3d_resource, 0, RHI_D3D12_IMAGE(src)->d3d_resource, 0,
         RHI_D3D12_IMAGE(dst)->d3d_format);
}

/* D3D12 has no scaled copy between textures: one triangle is drawn over
 * the destination rectangle of the destination level, sampling the source
 * level with the filter asked for (blit.vert, blit.frag, from the
 * renderer). The destination must have been made a colour attachment and
 * no pass may be open. As with the copy a multisampled feedback draw
 * reads, the draw goes through the layer's own entry points and the
 * renderer's state is put back and marked to be looked at again. */
static void commandbuffer_blit_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset0, const VkOffset3D *dst_extent,
      const VkOffset3D *src_offset0, const VkOffset3D *src_extent, unsigned dst_level,
      unsigned src_level, unsigned dst_base_layer, uint32_t src_base_layer,
      unsigned num_layers, VkFilter filter)
{
   ID3D12GraphicsCommandList *list = RHI_D3D12_LIST(self);
   const ImageCreateInfo *sci = &src->create_info;
   const float src_w = (float)(sci->width >> src_level ? sci->width >> src_level : 1);
   const float src_h = (float)(sci->height >> src_level ? sci->height >> src_level : 1);
   const ImageView *color0 = RHI_D3D12_CS(self)->d3d_color[0];
   const ImageView *depth = RHI_D3D12_CS(self)->d3d_depth;
   const unsigned num_color = RHI_D3D12_CS(self)->d3d_num_color;
   const unsigned samples = RHI_D3D12_CS(self)->d3d_samples;
   const D3D12_VERTEX_BUFFER_VIEW vb_view = RHI_D3D12_CS(self)->d3d_vbv[0];
   uint8_t kinds[sizeof(RHI_D3D12_CS(self)->d3d_slot_kind)];
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   CommandBuffer saved;
   struct
   {
      float offset[2];
      float extent[2];
      float lod;
   } push;
   VkViewport vp;
   VkRect2D sc;
   (void)dst_base_layer; (void)src_base_layer; (void)num_layers;

   if (!rhi_d3d12.d3d_blit_program || !bh_get(&rhi_d3d12.d3d_copy_vb) ||
         RHI_D3D12_CS(self)->d3d_in_pass || !dst->view.data ||
         !rhi_d3d12_level_rtv(dst, dst_level, &rtv))
   {
      if (!rhi_d3d12.d3d_blit_warned)
         LOGE("[D3D12] an image blit could not be drawn\n");
      rhi_d3d12.d3d_blit_warned = 1;
      return;
   }
   if (dst_extent->x <= 0 || dst_extent->y <= 0)
      return;

   saved = *self;
   memcpy(kinds, RHI_D3D12_CS(self)->d3d_slot_kind, sizeof(kinds));
   rhi_d3d12.d3d_in_copy = 1;
   rhi_d3d12_image_state(self, dst, D3D12_RESOURCE_STATE_RENDER_TARGET);
   ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv, FALSE, NULL);
   RHI_D3D12_CS(self)->d3d_color[0]  = dst->view.data;
   RHI_D3D12_CS(self)->d3d_num_color = 1;
   RHI_D3D12_CS(self)->d3d_depth     = NULL;
   RHI_D3D12_CS(self)->d3d_samples   = 1;
   RHI_D3D12_CS(self)->d3d_cur_pso   = NULL;

   rhi_d3d12_blit_state(self);
   /* (binding it puts the source in a state to be read) */
   commandbuffer_set_texture_view_stock(self, 0, 0, src->view.data,
         filter == VK_FILTER_LINEAR ? StockSampler_LinearClamp : StockSampler_NearestClamp);
   push.offset[0] = (float)src_offset0->x / src_w;
   push.offset[1] = (float)src_offset0->y / src_h;
   push.extent[0] = (float)src_extent->x / src_w;
   push.extent[1] = (float)src_extent->y / src_h;
   push.lod       = (float)src_level;
   commandbuffer_push_constants(self, &push, 0, sizeof(push));
   commandbuffer_set_vertex_binding(self, 0, bh_get(&rhi_d3d12.d3d_copy_vb), 0, 20,
         VK_VERTEX_INPUT_RATE_VERTEX);
   vp.x = (float)dst_offset0->x;
   vp.y = (float)dst_offset0->y;
   vp.width = (float)dst_extent->x;
   vp.height = (float)dst_extent->y;
   vp.minDepth = 0.0f;
   vp.maxDepth = 1.0f;
   commandbuffer_set_viewport(self, &vp);
   sc.offset.x = dst_offset0->x;
   sc.offset.y = dst_offset0->y;
   sc.extent.width = (uint32_t)dst_extent->x;
   sc.extent.height = (uint32_t)dst_extent->y;
   commandbuffer_set_scissor(self, &sc);
   commandbuffer_draw(self, 3, 1, 0, 0);

   *self = saved;
   RHI_D3D12_CS(self)->d3d_vbv[0] = vb_view;
   memcpy(RHI_D3D12_CS(self)->d3d_slot_kind, kinds, sizeof(kinds));
   RHI_D3D12_CS(self)->d3d_color[0]  = color0;
   RHI_D3D12_CS(self)->d3d_num_color = num_color;
   RHI_D3D12_CS(self)->d3d_depth     = depth;
   RHI_D3D12_CS(self)->d3d_samples   = samples;
   RHI_D3D12_CS(self)->d3d_cur_pso   = NULL;
   RHI_D3D12_CS(self)->d3d_tables_dirty = 1;
   self->dirty = ~0u;
   self->dirty_sets = ~0u;
   self->dirty_vbos = ~0u;
   rhi_d3d12.d3d_in_copy = 0;
}

/* ------------------------------------------------------------------ */
/* What the shared declarations name of Vulkan's own plumbing (memory
 * allocator, descriptor set allocators, pipeline layouts, render pass
 * and framebuffer objects, semaphores): nothing stands behind these on
 * D3D12. */

static bool alloc_allocate(struct Allocator *self, uint32_t size, uint32_t alignment, AllocationTiling tiling, struct DeviceAllocation *alloc)
{
   (void)self; (void)size; (void)alignment; (void)tiling; (void)alloc;
   return false;
}

static void alloc_fini(struct Allocator *self)
{
   (void)self;
}

static void da_heap_garbage_collect(struct DeviceAllocatorHeap *self, VkDevice device)
{
   (void)self; (void)device;
}

static void descriptor_set_allocator_fini(struct DescriptorSetAllocator *self)
{
   (void)self;
}

static void descriptor_set_allocator_init(struct DescriptorSetAllocator *self, Hash hash, Device *device, const DescriptorSetLayout *layout, const uint32_t *stages_for_bindings)
{
   (void)self; (void)hash; (void)device; (void)layout; (void)stages_for_bindings;
}

static void device_request_uniform_block_nolock(Device *self, BufferBlock *block, VkDeviceSize size)
{
   (void)self; (void)block; (void)size;
}

static void device_request_vertex_block_nolock(Device *self, BufferBlock *block, VkDeviceSize size)
{
   (void)self; (void)block; (void)size;
}

static void deviceallocation_free_immediate(struct DeviceAllocation *self)
{
   (void)self;
}

static struct Framebuffer *framebuffer_allocator_request_framebuffer(struct FramebufferAllocator *self, const RenderPassInfo *info)
{
   (void)self; (void)info;
   return NULL;
}

static void framebuffer_fini(struct Framebuffer *self)
{
   (void)self;
}

static void framebuffer_init(struct Framebuffer *self, Device *device, const RenderPass *rp, const RenderPassInfo *info)
{
   (void)self; (void)device; (void)rp; (void)info;
}

static void per_frame_fini(struct PerFrame *self)
{
   (void)self;
}

static void pipeline_layout_fini(struct PipelineLayout *self)
{
   (void)self;
}

static void pipeline_layout_init(struct PipelineLayout *self, Hash hash, Device *device, const CombinedResourceLayout *layout)
{
   (void)self; (void)hash; (void)device; (void)layout;
}

static void program_fini(struct Program *self)
{
   (void)self;
}

static void program_init_compute(struct Program *self, Device *device, Shader *compute)
{
   (void)self; (void)device; (void)compute;
}

static void program_init_graphics(struct Program *self, Device *device, Shader *vertex, Shader *fragment)
{
   (void)self; (void)device; (void)vertex; (void)fragment;
}

static void render_pass_fini(struct RenderPass *self)
{
   (void)self;
}

static void render_pass_init(struct RenderPass *self, Hash hash, Device *device, const RenderPassInfo *info)
{
   (void)self; (void)hash; (void)device; (void)info;
}

static void sampler_release_reference(struct Sampler *self)
{
   (void)self;
}

static void semaphoreholder_release_reference(struct SemaphoreHolder *self)
{
   (void)self;
}

static void semaphoremanager_recycle(struct SemaphoreManager *self, VkSemaphore semaphore)
{
   (void)self; (void)semaphore;
}

static void shader_fini(struct Shader *self)
{
   (void)self;
}

static void shader_init(struct Shader *self, Hash hash, Device *device, const uint32_t *data, size_t size, const ResourceLayout *layout)
{
   (void)self; (void)hash; (void)device; (void)data; (void)size; (void)layout;
}

/* Transient attachments (multisampled colour, resolved at the pass's
 * end): a few images kept by size, format and index. */
static ImageView *attachment_allocator_request_attachment(struct AttachmentAllocator *self,
      unsigned width, unsigned height, VkFormat format, unsigned index, unsigned samples,
      unsigned layers)
{
   unsigned i, slot = 8;
   ImageCreateInfo info;
   (void)layers;
   for (i = 0; i < 8; i++)
   {
      if (ih_get(&rhi_d3d12.d3d_transient[i].d3d_handle) &&
            rhi_d3d12.d3d_transient[i].d3d_w == width &&
            rhi_d3d12.d3d_transient[i].d3d_h == height &&
            rhi_d3d12.d3d_transient[i].d3d_vkformat == format &&
            rhi_d3d12.d3d_transient[i].d3d_index == index &&
            rhi_d3d12.d3d_transient[i].d3d_samples == samples)
         return image_get_view(ih_get(&rhi_d3d12.d3d_transient[i].d3d_handle));
      if (slot == 8 && !ih_get(&rhi_d3d12.d3d_transient[i].d3d_handle))
         slot = i;
   }
   if (slot == 8)
   {
      slot = index & 7;
      ih_reset(&rhi_d3d12.d3d_transient[slot].d3d_handle);
   }
   info = image_create_info_render_target(width, height, format);
   info.domain = ImageDomain_Transient;
   info.samples = (VkSampleCountFlagBits)samples;
   rhi_d3d12.d3d_transient[slot].d3d_handle = device_create_image(self->device, &info, NULL);
   rhi_d3d12.d3d_transient[slot].d3d_w = width;
   rhi_d3d12.d3d_transient[slot].d3d_h = height;
   rhi_d3d12.d3d_transient[slot].d3d_vkformat = format;
   rhi_d3d12.d3d_transient[slot].d3d_index = index;
   rhi_d3d12.d3d_transient[slot].d3d_samples = samples;
   if (!ih_get(&rhi_d3d12.d3d_transient[slot].d3d_handle))
      return NULL;
   return image_get_view(ih_get(&rhi_d3d12.d3d_transient[slot].d3d_handle));
}

/* ------------------------------------------------------------------ */
/* The device                                                         */

typedef HRESULT (WINAPI *rhi_d3d12_serialize_t)(const D3D12_ROOT_SIGNATURE_DESC *,
      D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);

static bool rhi_d3d12_make_root(void)
{
   D3D12_DESCRIPTOR_RANGE ranges[5];
   D3D12_ROOT_PARAMETER params[RHI_D3D12_ROOT_COUNT];
   D3D12_ROOT_SIGNATURE_DESC desc;
   ID3DBlob *blob = NULL, *err = NULL;
   rhi_d3d12_serialize_t serialize = (rhi_d3d12_serialize_t)(void *)GetProcAddress(
         GetModuleHandleA("d3d12.dll"), "D3D12SerializeRootSignature");
   static const D3D12_DESCRIPTOR_RANGE_TYPE types[5] = {
      D3D12_DESCRIPTOR_RANGE_TYPE_SRV, D3D12_DESCRIPTOR_RANGE_TYPE_UAV,
      D3D12_DESCRIPTOR_RANGE_TYPE_CBV, D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,
      D3D12_DESCRIPTOR_RANGE_TYPE_CBV };
   unsigned i;
   bool ok;
   if (!serialize)
      return false;
   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   for (i = 0; i < 5; i++)
   {
      ranges[i].RangeType = types[i];
      ranges[i].NumDescriptors = i == 4 ? 2 : VULKAN_NUM_BINDINGS;
      ranges[i].RegisterSpace = i == 4 ? 1 : 0;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
   }
   params[RHI_D3D12_ROOT_SPEC].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[RHI_D3D12_ROOT_SPEC].Descriptor.RegisterSpace = 2;
   params[RHI_D3D12_ROOT_PUSH].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[RHI_D3D12_ROOT_PUSH].Constants.RegisterSpace = 30;
   params[RHI_D3D12_ROOT_PUSH].Constants.Num32BitValues = VULKAN_PUSH_CONSTANT_SIZE / 4;
   memset(&desc, 0, sizeof(desc));
   desc.NumParameters = RHI_D3D12_ROOT_COUNT;
   desc.pParameters = params;
   desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
   if (FAILED(serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err)))
      return false;
   ok = SUCCEEDED(ID3D12Device_CreateRootSignature(rhi_d3d12.d3d_device, 0,
            ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
            &IID_ID3D12RootSignature, (void **)&rhi_d3d12.d3d_root));
   ID3D10Blob_Release(blob);
   return ok;
}

static void rhi_d3d12_device_close(Device *self);

/* Everything the layer keeps is made here, on the frontend's device and
 * queue; nothing is allocated after it but the objects the renderer
 * asks for. */
static bool rhi_d3d12_device_open(Device *self, ID3D12Device *device, ID3D12CommandQueue *queue)
{
   D3D12_HEAP_PROPERTIES heap;
   D3D12_RESOURCE_DESC desc;
   static uint32_t rhi_d3d12_spirv_base[1];
   unsigned i;
   memset(&rhi_d3d12, 0, sizeof(rhi_d3d12));
   memset(self, 0, sizeof(*self));
   rhi_d3d12.d3d_device = device;
   rhi_d3d12.d3d_queue = queue;
   rhi_d3d12.d3d_owner = self;
   rhi_d3d12_frame_image = NULL;
   rhi_d3d12_frame_moved = 0;
   vk_spirv_words = rhi_d3d12_spirv_base;
   object_pool_raw_init(&self->handle_pool.buffers, sizeof(Buffer));
   object_pool_raw_init(&self->handle_pool.images, sizeof(Image));
   object_pool_raw_init(&self->handle_pool.image_views, sizeof(ImageView));
   object_pool_raw_init(&self->handle_pool.buffer_views, sizeof(BufferView));
   object_pool_raw_init(&self->handle_pool.fences, sizeof(FenceHolder));
   self->transient_allocator.device = self;

   /* What the shared renderer sizes itself by. One sample per pixel: the
    * shaders that resolve multisampled VRAM have no D3D form yet. */
   self->gpu_props.limits.maxFramebufferWidth          = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxFramebufferHeight         = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[0]     = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[1]     = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxImageDimension2D          = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxTexelBufferElements       = 1u << 27;
   /* (what a format takes is asked per format: device_get_image_format_properties) */
   self->gpu_props.limits.framebufferColorSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
   self->gpu_props.limits.framebufferDepthSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
   self->ext.enabled_features.sampleRateShading        = VK_TRUE;
   self->ext.enabled_features.independentBlend         = VK_TRUE;
   self->ext.enabled_features.fragmentStoresAndAtomics = VK_TRUE;

   rhi_d3d12.d3d_dxil = (uint8_t *)malloc(RHI_D3D_DXIL_PACK_BYTES);
   if (!rhi_d3d12.d3d_dxil || rzstd_decode(rhi_d3d12.d3d_dxil, RHI_D3D_DXIL_PACK_BYTES,
            rhi_d3d_dxil_pack, sizeof(rhi_d3d_dxil_pack), NULL) != (int)RZSTD_PROCESS_END)
      goto fail;
   if (FAILED(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
               (void **)&rhi_d3d12.d3d_fence)))
      goto fail;
   rhi_d3d12.d3d_event = CreateEventA(NULL, FALSE, FALSE, NULL);
   if (!rhi_d3d12.d3d_event || !rhi_d3d12_make_root())
      goto fail;
   if (!rhi_d3d12_heap_init(&rhi_d3d12.d3d_rtv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RHI_D3D12_RTV_COUNT, 0, 1) ||
       !rhi_d3d12_heap_init(&rhi_d3d12.d3d_dsv, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, RHI_D3D12_DSV_COUNT, 0, 1) ||
       !rhi_d3d12_heap_init(&rhi_d3d12.d3d_views, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, RHI_D3D12_VIEW_COUNT, 0, 1) ||
       !rhi_d3d12_heap_init(&rhi_d3d12.d3d_gpu_views, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
          RHI_D3D12_GPU_VIEWS * RHI_D3D12_FRAMES, 1, 0) ||
       !rhi_d3d12_heap_init(&rhi_d3d12.d3d_samplers, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,
          RHI_D3D12_SAMPLER_TABLES * VULKAN_NUM_BINDINGS, 1, 0))
      goto fail;
   memset(&heap, 0, sizeof(heap));
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   for (i = 0; i < RHI_D3D12_FRAMES; i++)
   {
      rhi_d3d12_frame *f = &rhi_d3d12.d3d_frames[i];
      unsigned j;
      for (j = 0; j < RHI_D3D12_LISTS; j++)
         if (FAILED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                     &IID_ID3D12CommandAllocator, (void **)&f->d3d_allocators[j])))
            goto fail;
      if (!rhi_d3d12_upload_block(f, 0, RHI_D3D12_UPLOAD_BYTES))
         goto fail;
   }
   if (!rhi_d3d12_scratch(RHI_D3D12_SCRATCH_BYTES))
      goto fail;
   for (i = 0; i < RHI_D3D12_LISTS; i++)
   {
      if (FAILED(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                  rhi_d3d12.d3d_frames[0].d3d_allocators[i], NULL,
                  &IID_ID3D12GraphicsCommandList, (void **)&rhi_d3d12.d3d_lists[i])))
         goto fail;
      ID3D12GraphicsCommandList_Close(rhi_d3d12.d3d_lists[i]);
   }
   rhi_d3d12_cache_load();
   return true;
fail:
   LOGE("[D3D12] device layer failed to start\n");
   rhi_d3d12_device_close(self);
   return false;
}

static void rhi_d3d12_device_close(Device *self)
{
   unsigned i, j;
   (void)self;
   if (rhi_d3d12.d3d_fence && rhi_d3d12.d3d_event)
      rhi_d3d12_wait(rhi_d3d12.d3d_fence_value);
   for (i = 0; i < 8; i++)
      ih_reset(&rhi_d3d12.d3d_transient[i].d3d_handle);
   bh_reset(&rhi_d3d12.d3d_copy_vb);
   rhi_d3d12.d3d_copy_program = NULL;
   rhi_d3d12.d3d_blit_program = NULL;
   /* (threads still making pipelines end first; what they made is listed) */
   if (rhi_d3d12.d3d_cache_count || rhi_d3d12.d3d_warm_num_computes)
      rhi_d3d12_cache_build();
   rhi_d3d12_cache_save();
   for (i = 0; i < RHI_D3D12_PSO_SLOTS; i++)
      if (rhi_d3d12.d3d_psos[i].d3d_state)
         ID3D12PipelineState_Release(rhi_d3d12.d3d_psos[i].d3d_state);
   while (rhi_d3d12.d3d_programs)
   {
      rhi_d3d12_program *p = rhi_d3d12.d3d_programs;
      rhi_d3d12.d3d_programs = p->d3d_next_program;
      if (p->d3d_compute_pso)
         ID3D12PipelineState_Release(p->d3d_compute_pso);
      free(p);
   }
   if (rhi_d3d12.d3d_library)
      rhi_d3d12.d3d_library->lpVtbl->Release(rhi_d3d12.d3d_library);
   free(rhi_d3d12.d3d_cache_file);
   rhi_d3d12.d3d_library = NULL;
   rhi_d3d12.d3d_cache_file = NULL;
   for (i = 0; i < RHI_D3D12_LISTS; i++)
      if (rhi_d3d12.d3d_lists[i])
         ID3D12GraphicsCommandList_Release(rhi_d3d12.d3d_lists[i]);
   for (i = 0; i < RHI_D3D12_FRAMES; i++)
   {
      rhi_d3d12_frame *f = &rhi_d3d12.d3d_frames[i];
      for (j = 0; j < f->d3d_num_garbage; j++)
         IUnknown_Release(f->d3d_garbage[j]);
      { unsigned k;
        for (k = 0; k < RHI_D3D12_UPLOAD_BLOCKS; k++)
           if (f->d3d_upload[k]) ID3D12Resource_Release(f->d3d_upload[k]); }
      { unsigned j;
        for (j = 0; j < RHI_D3D12_LISTS; j++)
           if (f->d3d_allocators[j]) ID3D12CommandAllocator_Release(f->d3d_allocators[j]); }
   }
   if (rhi_d3d12.d3d_scratch) ID3D12Resource_Release(rhi_d3d12.d3d_scratch);
   if (rhi_d3d12.d3d_rtv.d3d_heap) ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_rtv.d3d_heap);
   if (rhi_d3d12.d3d_dsv.d3d_heap) ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_dsv.d3d_heap);
   if (rhi_d3d12.d3d_views.d3d_heap) ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_views.d3d_heap);
   if (rhi_d3d12.d3d_gpu_views.d3d_heap) ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_gpu_views.d3d_heap);
   for (i = 0; i < RHI_D3D12_FRAMES; i++)
      for (j = 0; j < RHI_D3D12_VIEW_HEAPS - 1; j++)
         if (rhi_d3d12.d3d_frames[i].d3d_more_views[j].d3d_heap)
            ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_frames[i].d3d_more_views[j].d3d_heap);
   if (rhi_d3d12.d3d_samplers.d3d_heap) ID3D12DescriptorHeap_Release(rhi_d3d12.d3d_samplers.d3d_heap);
   free(rhi_d3d12.d3d_rtv.d3d_free);
   free(rhi_d3d12.d3d_dsv.d3d_free);
   free(rhi_d3d12.d3d_views.d3d_free);
   if (rhi_d3d12.d3d_root) ID3D12RootSignature_Release(rhi_d3d12.d3d_root);
   if (rhi_d3d12.d3d_fence) ID3D12Fence_Release(rhi_d3d12.d3d_fence);
   if (rhi_d3d12.d3d_event) CloseHandle(rhi_d3d12.d3d_event);
   free(rhi_d3d12.d3d_dxil);
   memset(&rhi_d3d12, 0, sizeof(rhi_d3d12));
}

/* (once every share is made the threads have nothing left but to end) */
static bool device_warm_idle(Device *self)
{
   (void)self;
#ifdef HAVE_THREADS
   if (rhi_d3d12.d3d_cache_count || rhi_d3d12.d3d_warm_num_computes)
   {
      if (rhi_d3d12.d3d_warm_built &&
            (unsigned)retro_atomic_load_acquire_int(&rhi_d3d12.d3d_warm_ended) != rhi_d3d12.d3d_warm_total)
         return false;
      rhi_d3d12_cache_build();
   }
#endif
   return true;
}

/* ------------------------------------------------------------------ */
/* The libretro glue                                                  */

/* (tools/d3dhost/dev_test.c takes the device layer alone) */
#ifndef RHI_D3D12_DEVICE_ONLY

/* The glue of rhi_lib_vulkan.c talks to the frontend through Vulkan's
 * hw render interface: the sync index, the wait for it, the frame's
 * image. D3D12's interface (version 2) has the same three, so the glue
 * is given them under the names it uses. */
#include <libretro_d3d12.h>

static const struct retro_hw_render_interface_d3d12 *rhi_d3d12_frontend;
static struct retro_hw_render_interface_vulkan rhi_d3d12_shim;

static void rhi_d3d12_shim_nop(void *handle) { (void)handle; }

/* The frame. The glue names it before it submits the commands that draw
 * it (Vulkan's set_image only names an image): device_submit moves it to
 * the frontend's state at the end of those commands, and
 * rhi_external_frame_submitted(), called once they are in the queue,
 * hands it over with the fence of that submit. */
static void rhi_d3d12_shim_set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
   (void)handle; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
   rhi_d3d12_frame_image = (rhi_d3d12_image *)(uintptr_t)image->create_info.image;
   rhi_d3d12_frame_state = rhi_d3d12_frontend->required_state;
   rhi_d3d12_frame_moved = 0;
}

static void rhi_external_frame_submitted(void)
{
   rhi_d3d12_image *img = rhi_d3d12_frame_image;
   if (!img)
      return;
   if (!rhi_d3d12_frame_moved && img->d3d_state != rhi_d3d12_frame_state)
   {
      /* (nothing was submitted since: a frame drawn by earlier commands) */
      CommandBufferHandle cmd = device_request_command_buffer(rhi_d3d12.d3d_owner, Type_Generic);
      if (cbh_get(&cmd))
         device_submit(rhi_d3d12.d3d_owner, &cmd, NULL, 0, NULL);
   }
   rhi_d3d12_frame_image = NULL;
   rhi_d3d12_frontend->set_texture_fenced(rhi_d3d12_frontend->handle, img->d3d_resource,
         img->d3d_format, rhi_d3d12.d3d_fence, rhi_d3d12.d3d_fence_value);
}

/* An image the frontend's temporal upscaler reads beside the frame, as the
 * upscaler interface names a D3D12 one. The frame's commands, still being
 * recorded, leave it in the state named. */
static void rhi_external_upscaler_image(CommandBuffer *cb,
      struct retro_hw_upscaler_image *out, const Image *image)
{
   const rhi_d3d12_image *img = RHI_D3D12_IMAGE(image);
   rhi_d3d12_image_state(cb, image, RHI_D3D12_SHADER_READ);
   out->image  = (uint64_t)(uintptr_t)img->d3d_resource;
   out->view   = 0;
   out->format = (unsigned)img->d3d_format;
   out->state  = (unsigned)img->d3d_state;
   out->width  = image_get_width(image, 0);
   out->height = image_get_height(image, 0);
}

/* The frontend's interface, as the glue's `vulkan`. Version 2 of the
 * D3D12 interface is required: version 1 has no frame ownership. */
static bool rhi_d3d12_get_interface(retro_environment_t cb,
      const struct retro_hw_render_interface_vulkan **out)
{
   const struct retro_hw_render_interface_d3d12 *d3d = NULL;
   *out = NULL;
   if (!cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&d3d) || !d3d)
      return false;
   if (d3d->interface_type != RETRO_HW_RENDER_INTERFACE_D3D12 ||
         d3d->interface_version < RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2)
   {
      LOGE("[D3D12] the frontend's D3D12 interface is too old (version 2 is needed)\n");
      return false;
   }
   rhi_d3d12_frontend = d3d;
   memset(&rhi_d3d12_shim, 0, sizeof(rhi_d3d12_shim));
   rhi_d3d12_shim.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
   rhi_d3d12_shim.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   rhi_d3d12_shim.handle = d3d->handle;
   rhi_d3d12_shim.lock_queue = rhi_d3d12_shim_nop;
   rhi_d3d12_shim.unlock_queue = rhi_d3d12_shim_nop;
   rhi_d3d12_shim.get_sync_index = d3d->get_sync_index;
   rhi_d3d12_shim.get_sync_index_mask = d3d->get_sync_index_mask;
   rhi_d3d12_shim.wait_sync_index = d3d->wait_sync_index;
   rhi_d3d12_shim.set_image = rhi_d3d12_shim_set_image;
   *out = &rhi_d3d12_shim;
   return true;
}

/* The context this backend asks the frontend for: D3D12, feature level
 * 11_0 (the shaders need nothing past it), and version 2 of the interface,
 * which a frontend hands out only when asked. One that has no version 2 is
 * asked for no context at all: by the time its interface could be read it
 * would be too late to open another renderer. The frontend makes the device. */
static bool rhi_external_set_hw_render(retro_environment_t cb,
      struct retro_hw_render_callback *hw)
{
   static const struct retro_hw_render_context_negotiation_interface_d3d12 rhi_d3d12_negotiation = {
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12,
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION,
      RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2
   };
   struct retro_hw_render_context_negotiation_interface support;
   support.interface_type    = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12;
   support.interface_version = 0;
   if (!cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &support) ||
         support.interface_version < RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION)
   {
      LOGE("[D3D12] the frontend has no version 2 of the D3D12 interface\n");
      return false;
   }

   /* (the shader pack is unpacked when the device opens) */
   hw->context_type  = RETRO_HW_CONTEXT_D3D12;
   hw->version_major = 11;
   hw->version_minor = 0;
   if (!cb(RETRO_ENVIRONMENT_SET_HW_RENDER, hw) ||
         !cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&rhi_d3d12_negotiation))
      return false;

   /* Asked for here so the frontend makes the context for its temporal
    * upscaler; the interface comes after context_reset */
   {
      const struct retro_hw_render_upscaler_interface *upscaler = NULL;
      cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, &upscaler);
   }
   return true;
}
#define rhi_external_get_interface rhi_d3d12_get_interface

/* The device, by the names the glue starts and stops it with. */
static void device_init(Device *self) { memset(self, 0, sizeof(*self)); }

static void device_set_frontend_queue(Device *self, VkQueue queue, void (*lock)(void *),
      void (*unlock)(void *), void *handle)
{
   (void)self; (void)queue; (void)lock; (void)unlock; (void)handle;
}

static void device_set_context(Device *self, const Context *context)
{
   (void)context;
   if (rhi_d3d12_frontend && !rhi_d3d12_device_open(self, rhi_d3d12_frontend->device,
            rhi_d3d12_frontend->queue))
      self->submission_failed = true;
}

static void device_deinit(Device *self) { rhi_d3d12_device_close(self); }
static void device_next_frame_context(Device *self) { (void)self; rhi_d3d12_next_frame(); }
static void device_warm_settle(Device *self) { (void)self; rhi_d3d12_cache_build(); }
static void device_warm_follow(Device *self, unsigned constant) { (void)self; (void)constant; }
static void device_warm_settle_drawn(Device *self) { (void)self; }
static void context_deinit(Context *self) { (void)self; }

/* The glue's entry points, under this backend's names. */
#define rhi_vulkan_apply_pending_geometry rhi_d3d12_apply_pending_geometry
#define rhi_vulkan_begin_pgxp_depth_group rhi_d3d12_begin_pgxp_depth_group
#define rhi_vulkan_context_ready rhi_d3d12_context_ready
#define rhi_vulkan_copy_rect rhi_d3d12_copy_rect
#define rhi_vulkan_fill_rect rhi_d3d12_fill_rect
#define rhi_vulkan_finalize_frame rhi_d3d12_finalize_frame
#define rhi_vulkan_get_system_av_info rhi_d3d12_get_system_av_info
#define rhi_vulkan_has_software_renderer rhi_d3d12_has_software_renderer
#define rhi_vulkan_invalidate_clut_cache rhi_d3d12_invalidate_clut_cache
#define rhi_vulkan_read_clut_cache rhi_d3d12_read_clut_cache
#define rhi_vulkan_select_clut_cache rhi_d3d12_select_clut_cache
#define rhi_vulkan_load_image rhi_d3d12_load_image
#define rhi_vulkan_open rhi_d3d12_open
#define rhi_vulkan_prepare_frame rhi_d3d12_prepare_frame
#define rhi_vulkan_push_line rhi_d3d12_push_line
#define rhi_vulkan_push_quad rhi_d3d12_push_quad
#define rhi_vulkan_push_triangle rhi_d3d12_push_triangle
#define rhi_vulkan_read_vram_rects rhi_d3d12_read_vram_rects
#define rhi_vulkan_read_ahead rhi_d3d12_read_ahead
#define rhi_vulkan_read_ahead_end rhi_d3d12_read_ahead_end
#define rhi_vulkan_refresh_variables rhi_d3d12_refresh_variables
#define rhi_vulkan_set_blend_mode rhi_d3d12_set_blend_mode
#define rhi_vulkan_set_display_mode rhi_d3d12_set_display_mode
#define rhi_vulkan_set_draw_area rhi_d3d12_set_draw_area
#define rhi_vulkan_set_environment rhi_d3d12_set_environment
#define rhi_vulkan_set_horizontal_display_range rhi_d3d12_set_horizontal_display_range
#define rhi_vulkan_set_tex_window rhi_d3d12_set_tex_window
#define rhi_vulkan_set_vertical_display_range rhi_d3d12_set_vertical_display_range
#define rhi_vulkan_set_video_refresh rhi_d3d12_set_video_refresh
#define rhi_vulkan_set_vram_framebuffer_coords rhi_d3d12_set_vram_framebuffer_coords
#define rhi_vulkan_slot_begin rhi_d3d12_slot_begin
#define rhi_vulkan_slot_capture rhi_d3d12_slot_capture
#define rhi_vulkan_slot_end rhi_d3d12_slot_end
#define rhi_vulkan_slot_show rhi_d3d12_slot_show
#define rhi_vulkan_history_restart rhi_d3d12_history_restart
#define rhi_vulkan_slot_stash rhi_d3d12_slot_stash
#define rhi_vulkan_snapshot_release rhi_d3d12_snapshot_release
#define rhi_vulkan_snapshot_restore rhi_d3d12_snapshot_restore
#define rhi_vulkan_snapshot_save rhi_d3d12_snapshot_save
#define rhi_vulkan_snapshot_valid rhi_d3d12_snapshot_valid
#define rhi_vulkan_toggle_display rhi_d3d12_toggle_display

#include "rhi_lib_d3d12.h"

#define RHI_GLUE_PASS
#include "rhi_lib_vulkan.c"
#endif /* RHI_D3D12_DEVICE_ONLY */

#endif /* _WIN32 */
