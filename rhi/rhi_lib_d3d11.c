/* The D3D11 renderer: the shared renderer of rhi_lib_vulkan.c over a
 * device layer on Direct3D 11 (rhi/D3D_BACKENDS.md). Shaders are the
 * prebuilt DXBC of rhi/shaders_d3d (no HLSL).
 *
 * The shared declarations keep their Vulkan handle fields; this layer
 * stores a pointer to its own object in each: Image.image a
 * rhi_d3d11_image, ImageView.view a rhi_d3d11_view, Buffer.buffer a
 * rhi_d3d11_buffer, BufferView.view a rhi_d3d11_view, CommandBuffer.cmd
 * the deferred context, FenceHolder.fence the submit's number.
 *
 * How it differs from the D3D12 layer:
 * - A command buffer is a deferred context. The renderer records
 *   commands that read memory it fills in afterwards (a VRAM upload is
 *   recorded before its pixels are written), which an immediate context
 *   would run too early. The device's immediate context is used only in
 *   device_submit and to read back, between the frontend's lock and
 *   unlock (libretro_d3d11.h version 2).
 * - D3D11 has no memory mapped for good. Per-draw data (vertices,
 *   indices, constants) is written into dynamic buffers mapped on the
 *   deferred context: no copy of ours. A host buffer is plain memory:
 *   what a command list reads of it is copied to the GPU as that list is
 *   submitted, and what the GPU wrote for the CPU is copied out when the
 *   renderer asks for it. Those two copies are the API's.
 * - No resource states. A texture cannot be an input and an output at
 *   once, so outputs are unbound where a pass or a dispatch ends.
 * - No pipeline objects: shaders are made as the renderer starts, and a
 *   draw's blend, rasterizer, depth and input layout objects are kept in
 *   small tables by state.
 *
 * State of the work: the device layer (tested on its own through
 * tools/d3dhost/dev_test11.c) and the libretro glue. Not yet: blits,
 * multisampling. Windows only. C89. */
#ifdef _WIN32
#define RHI_DEVICE_LAYER_EXTERNAL
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include "rhi_lib_vulkan.c"
#include "rhi_d3d_shaders.h"
#include "shaders_d3d/prebuilt/d3d_shaders.h"
#include "shaders_d3d/prebuilt/dxbc_pack.inc"

#define RHI_D3D11_FRAMES          4   /* frame contexts the renderer keeps rings for */
#define RHI_D3D11_LISTS           8
/* A command list's dynamic vertex and index buffers, made when the
 * device opens. One that a list outgrows is replaced by a larger one,
 * made then and kept. */
#ifndef RHI_D3D11_VERTEX_BYTES
#define RHI_D3D11_VERTEX_BYTES    (1u << 20)
#endif
#ifndef RHI_D3D11_INDEX_BYTES
#define RHI_D3D11_INDEX_BYTES     (256u << 10)
#endif
#define RHI_D3D11_CB_SLOTS        14
#define RHI_D3D11_STATE_SLOTS     256
#define RHI_D3D11_LAYOUT_SLOTS    64
#define RHI_D3D11_READS           16
#define RHI_D3D11_RETIRED         8
#define RHI_D3D11_STAGING         16
#define RHI_D3D11_READBACKS       32
#define RHI_D3D11_PARTS           8

#define RHI_D3D11_BLIT_LEVELS 16

typedef struct rhi_d3d11_image
{
   ID3D11Resource *d3d_resource;
   ID3D11Texture2D *d3d_shadow;     /* copy read as an input attachment */
   ID3D11RenderTargetView *d3d_shadow_rtv;   /* of a multisampled one: it is drawn */
   /* (a level each of an image that is blitted into: rhi_d3d11_level_rtv) */
   ID3D11RenderTargetView *d3d_level_rtv[RHI_D3D11_BLIT_LEVELS];
   DXGI_FORMAT d3d_format;
} rhi_d3d11_image;

typedef struct rhi_d3d11_view
{
   rhi_d3d11_image *d3d_image;      /* NULL: a buffer view */
   ID3D11ShaderResourceView *d3d_srv, *d3d_shadow_srv;
   ID3D11UnorderedAccessView *d3d_uav;
   ID3D11RenderTargetView *d3d_rtv;
   ID3D11DepthStencilView *d3d_dsv;
} rhi_d3d11_view;

typedef struct rhi_d3d11_buffer
{
   ID3D11Buffer *d3d_buffer;        /* what the GPU reads or writes; NULL: memory only */
   ID3D11Buffer *d3d_staging;       /* of a storage buffer the CPU reads */
   ID3D11UnorderedAccessView *d3d_uav;
   uint8_t *d3d_host;               /* a host buffer's memory */
   unsigned d3d_bytes;
} rhi_d3d11_buffer;

typedef struct rhi_d3d11_program
{
   Program base;
   int d3d_vs, d3d_ps, d3d_cs;      /* rhi_d3d_shader_id, -1: none */
   struct rhi_d3d11_program *d3d_next_program;   /* all of them, for the close */
   uint8_t d3d_reads_spec, d3d_reads_push;
   uint16_t d3d_srv_mask;           /* set 0 bindings read as textures */
   uint32_t d3d_spec_defaults[RHI_D3D_SPEC_CB_BYTES / 4];
} rhi_d3d11_program;

/* The fixed-function state of a draw, by the words of PipelineState. */
typedef struct rhi_d3d11_state
{
   uint64_t d3d_key;
   ID3D11BlendState *d3d_blend;
   ID3D11RasterizerState *d3d_raster;
   ID3D11DepthStencilState *d3d_depth;
} rhi_d3d11_state;

typedef struct rhi_d3d11_layout
{
   uint64_t d3d_key;
   ID3D11InputLayout *d3d_layout;
} rhi_d3d11_layout;

/* What those objects are made from, and nothing of the driver: the
 * records of the ones a session drew with are kept on disk and the
 * objects made again from them as the next session's device opens
 * (rhi_d3d11_cache_*). Words only, so that the file is the arrays. An
 * object's key is the hash of its record. */
typedef struct rhi_d3d11_state_recipe
{
   uint32_t d3d_words[4];      /* PipelineState */
   uint32_t d3d_has_depth;
   uint32_t d3d_samples;
} rhi_d3d11_state_recipe;

typedef struct rhi_d3d11_layout_recipe
{
   uint32_t d3d_vs;                                   /* rhi_d3d_shader_infos row */
   uint32_t d3d_instanced;                            /* a bit per attribute */
   uint32_t d3d_attr[VULKAN_NUM_VERTEX_ATTRIBS][3];   /* binding, VkFormat, offset */
} rhi_d3d11_layout_recipe;

/* A texture the CPU can map, for a readback's texels. */
typedef struct rhi_d3d11_staging
{
   ID3D11Texture2D *d3d_tex;
   DXGI_FORMAT d3d_format;
   unsigned d3d_w, d3d_h;
   int d3d_busy;
} rhi_d3d11_staging;

typedef struct rhi_d3d11_readback
{
   rhi_d3d11_staging *d3d_from;
   ID3D11Resource *d3d_source;      /* held until its texels are taken */
   unsigned d3d_level;
   D3D11_BOX d3d_box;
   Buffer *d3d_to;                  /* held until copied out */
   unsigned d3d_offset, d3d_packed, d3d_row_bytes, d3d_rows;
   uint8_t d3d_stage;               /* 1 recorded, 2 its list is in the queue */
   uint8_t d3d_list, d3d_part;
} rhi_d3d11_readback;

static struct
{
   ID3D11Device *d3d_device;
   ID3D11DeviceContext *d3d_immediate;
   /* The frontend's turn-taking for the immediate context (the glue sets
    * them; none where the layer has the context to itself). */
   bool (*d3d_lock)(void *);
   void (*d3d_unlock)(void *);
   void *d3d_lock_handle;
   Device *d3d_owner;
   unsigned d3d_frame;
   UINT64 d3d_submits;
   uint8_t *d3d_dxbc;
   IUnknown *d3d_shaders[RHI_D3D_NUM_SHADERS];
   unsigned d3d_cb_bytes[RHI_D3D11_CB_SLOTS];   /* the largest any shader declares */
   ID3D11SamplerState *d3d_samplers[StockSampler_Count];
   rhi_d3d11_state d3d_states[RHI_D3D11_STATE_SLOTS];
   rhi_d3d11_layout d3d_layouts[RHI_D3D11_LAYOUT_SLOTS];
   /* A multisampled attachment's copy for a feedback draw is drawn with
    * this program and this triangle over the target, inside the scissor
    * (device_set_feedback_copy_program, rhi_d3d11_feedback_draw_copy). */
   Program *d3d_copy_program;
   BufferHandle d3d_copy_vb;
   int d3d_in_copy;
   /* An image blit is drawn too, with this program and that triangle
    * (device_set_blit_program, commandbuffer_blit_image). */
   Program *d3d_blit_program;
   rhi_d3d11_state_recipe d3d_state_recipes[RHI_D3D11_STATE_SLOTS];
   rhi_d3d11_layout_recipe d3d_layout_recipes[RHI_D3D11_LAYOUT_SLOTS];
   int d3d_cache_dirty;        /* an object was made that the file does not list */
   struct rhi_d3d11_program *d3d_programs;
   rhi_d3d11_staging d3d_staging[RHI_D3D11_STAGING];
   rhi_d3d11_readback d3d_readbacks[RHI_D3D11_READBACKS];
   int d3d_blit_warned, d3d_clear_warned;
   CommandBuffer d3d_cmds[RHI_D3D11_LISTS];
   uint8_t d3d_list_busy[RHI_D3D11_LISTS];
   /* What a command list keeps from one recording to the next. */
   struct
   {
      ID3D11DeviceContext *d3d_ctx;
      ID3D11DeviceContext1 *d3d_ctx1;   /* NULL: no ClearView */
      ID3D11Buffer *d3d_cb[RHI_D3D11_CB_SLOTS];
      unsigned d3d_cb_bytes[RHI_D3D11_CB_SLOTS];
      ID3D11Buffer *d3d_vb, *d3d_ib;
      unsigned d3d_vb_bytes, d3d_ib_bytes;
   } d3d_slots[RHI_D3D11_LISTS];
   /* Per recording: what the draw needs beyond the shared state. */
   struct
   {
      uint8_t *d3d_vb_map, *d3d_ib_map;
      unsigned d3d_vb_used, d3d_ib_used;
      int d3d_vb_begun, d3d_ib_begun;    /* mapped once in this list */
      uint16_t d3d_cb_mapped;            /* a bit per slot */
      ID3D11Buffer *d3d_retired[RHI_D3D11_RETIRED];
      unsigned d3d_num_retired;
      struct
      {
         ID3D11Buffer *d3d_vbuf;
         UINT d3d_offset, d3d_stride;
      } d3d_vbv[VULKAN_NUM_VERTEX_BUFFERS];
      unsigned d3d_index_offset;
      const ImageView *d3d_color[VULKAN_NUM_ATTACHMENTS];
      const ImageView *d3d_depth;
      unsigned d3d_num_color;
      unsigned d3d_samples;
      int d3d_in_pass;
      VkRect2D d3d_feedback_rect;        /* width 0: not told */
      /* A dispatch that reads the image it writes reads a copy: the view
       * read, and what of it is read (width 0: not told). */
      const ImageView *d3d_self_view;
      VkRect2D d3d_self_rect;
      const ImageView *d3d_feedback_view;
      unsigned d3d_feedback_slot;        /* its set 0 binding, plus one */
      int d3d_tables_dirty;
      int d3d_feedback_drawn;            /* this draw's copy was drawn */
      uint8_t d3d_spec_set, d3d_push_set;
      uint32_t d3d_spec_last[RHI_D3D_SPEC_CB_BYTES / 4];
      uint8_t d3d_push_last[VULKAN_PUSH_CONSTANT_SIZE];
      const rhi_d3d11_program *d3d_bound_program;
      const rhi_d3d11_state *d3d_bound_state;
      ID3D11InputLayout *d3d_bound_layout;
      /* The objects of the state as last looked up: kept until the
       * state, the attributes or the program change. */
      const rhi_d3d11_state *d3d_cur_state;
      ID3D11InputLayout *d3d_cur_layout;
      ID3D11BlendState *d3d_bound_blend;
      float d3d_bound_factor[4];
      unsigned d3d_bound_topology;
      VkViewport d3d_bound_viewport;
      VkRect2D d3d_bound_scissor;
      uint8_t d3d_slot_kind[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
      /* Inputs and outputs left bound, a bit per register, to unbind. */
      uint32_t d3d_srvs[3];              /* by rhi_d3d_stage */
      uint32_t d3d_uavs;
      /* What each register holds, so that a draw sets those it changes:
       * most are of the views and buffers of the one before. (The context
       * keeps what is bound alive: a pointer is not another object's
       * meanwhile.) */
      ID3D11ShaderResourceView *d3d_srv_set[3][D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT / 4];
      ID3D11SamplerState *d3d_sampler_set[3][D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
      ID3D11Buffer *d3d_cb_set[3][RHI_D3D11_CB_SLOTS];
      /* Host memory this list reads, to copy to the GPU at its submit,
       * and storage buffers it writes for the CPU. */
      struct
      {
         Buffer *d3d_read;
         unsigned d3d_lo, d3d_hi;
      } d3d_reads[RHI_D3D11_READS];
      unsigned d3d_num_reads;
      const Buffer *d3d_told_buffer;     /* its reads are told piece by piece */
      /* The recording so far, cut where commands follow a readback
       * (rhi_d3d11_cut), and whether the part being recorded has one. */
      ID3D11CommandList *d3d_parts[RHI_D3D11_PARTS];
      unsigned d3d_num_parts;
      int d3d_read_back;
   } d3d_cs[RHI_D3D11_LISTS];
   struct
   {
      unsigned d3d_w, d3d_h, d3d_index, d3d_samples;
      VkFormat d3d_vkformat;
      ImageHandle d3d_handle;
   } d3d_transient[8];
} rhi_d3d11;

/* ID3D11DeviceContext1's id, here: not every toolchain's dxguid has it. */
static const GUID rhi_d3d11_iid_context1 =
   { 0xbb2c6faa, 0xb5fb, 0x4082, { 0x8e, 0x6b, 0x38, 0x8b, 0x8c, 0xfa, 0x90, 0xe1 } };

#define RHI_D3D11_CTX(cb)    ((ID3D11DeviceContext *)(cb)->cmd)
#define RHI_D3D11_INDEX(cb)  ((unsigned)((cb) - rhi_d3d11.d3d_cmds))
#define RHI_D3D11_CS(cb)     (&rhi_d3d11.d3d_cs[(cb) - rhi_d3d11.d3d_cmds])
#define RHI_D3D11_SLOT(cb)   (&rhi_d3d11.d3d_slots[(cb) - rhi_d3d11.d3d_cmds])
#define RHI_D3D11_IMAGE(i)   ((rhi_d3d11_image *)(uintptr_t)(i)->image)
#define RHI_D3D11_VIEW(v)    ((rhi_d3d11_view *)(uintptr_t)(v)->view)
#define RHI_D3D11_BUFFER(b)  ((rhi_d3d11_buffer *)(uintptr_t)(b)->buffer)

/* The immediate context is the frontend's too: taken for as long as a
 * submit or a readback needs it, and no longer. */
static void rhi_d3d11_take(void)
{
   if (rhi_d3d11.d3d_lock)
      rhi_d3d11.d3d_lock(rhi_d3d11.d3d_lock_handle);
}

static void rhi_d3d11_give(void)
{
   if (rhi_d3d11.d3d_unlock)
      rhi_d3d11.d3d_unlock(rhi_d3d11.d3d_lock_handle);
}

/* ------------------------------------------------------------------ */
/* Formats                                                            */

static DXGI_FORMAT rhi_d3d11_format(VkFormat format)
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

static int rhi_d3d11_is_depth(VkFormat format)
{
   return format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D16_UNORM;
}

static int rhi_d3d11_is_uint(DXGI_FORMAT f)
{
   return f == DXGI_FORMAT_R32_UINT || f == DXGI_FORMAT_R16_UINT ||
      f == DXGI_FORMAT_R8G8B8A8_UINT || f == DXGI_FORMAT_R16G16B16A16_UINT ||
      f == DXGI_FORMAT_R32G32B32A32_UINT;
}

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

/* A device buffer is a D3D11 buffer. A host buffer is memory, with a
 * D3D11 buffer beside it where the GPU has a use for one: a texel buffer
 * shaders read, a storage buffer they write (and then a staging buffer
 * too, for the way back). Memory a texture is made from, or a texture is
 * read back into, needs none. */
static BufferHandle device_create_buffer(Device *self, const BufferCreateInfo *create_info,
      const void *initial)
{
   D3D11_BUFFER_DESC desc;
   D3D11_SUBRESOURCE_DATA data;
   DeviceAllocation alloc;
   rhi_d3d11_buffer *buf = (rhi_d3d11_buffer *)calloc(1, sizeof(*buf));
   Buffer *b;
   int host = create_info->domain != BufferDomain_Device;
   if (!buf)
      return bh_make(NULL);
   memset(&desc, 0, sizeof(desc));
   memset(&alloc, 0, sizeof(alloc));
   buf->d3d_bytes = (unsigned)create_info->size;
   if (host)
   {
      buf->d3d_host = (uint8_t *)malloc((size_t)create_info->size);
      if (!buf->d3d_host)
         goto fail;
      if (initial)
         memcpy(buf->d3d_host, initial, (size_t)create_info->size);
   }
   desc.ByteWidth = ((UINT)create_info->size + 15) & ~15u;
   desc.Usage = D3D11_USAGE_DEFAULT;
   if (create_info->usage & VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT)
      desc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
   if (create_info->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
   {
      desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
      desc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
   }
   if (create_info->usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)
      desc.BindFlags |= D3D11_BIND_VERTEX_BUFFER;
   if (create_info->usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT)
      desc.BindFlags |= D3D11_BIND_INDEX_BUFFER;
   if (!host && !desc.BindFlags)
      desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   if (desc.BindFlags)
   {
      void *padded = NULL;
      data.pSysMem = initial;
      data.SysMemPitch = data.SysMemSlicePitch = 0;
      if (initial && desc.ByteWidth != create_info->size)
      {
         /* (CreateBuffer reads the whole, rounded, width) */
         padded = calloc(1, desc.ByteWidth);
         if (!padded)
            goto fail;
         memcpy(padded, initial, (size_t)create_info->size);
         data.pSysMem = padded;
      }
      if (FAILED(ID3D11Device_CreateBuffer(rhi_d3d11.d3d_device, &desc,
                  initial ? &data : NULL, &buf->d3d_buffer)))
      {
         free(padded);
         goto fail;
      }
      free(padded);
   }
   if (buf->d3d_buffer && (desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS))
   {
      D3D11_UNORDERED_ACCESS_VIEW_DESC uav;
      memset(&uav, 0, sizeof(uav));
      uav.Format = DXGI_FORMAT_R32_TYPELESS;
      uav.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
      uav.Buffer.NumElements = desc.ByteWidth / 4;
      uav.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
      if (FAILED(ID3D11Device_CreateUnorderedAccessView(rhi_d3d11.d3d_device,
                  (ID3D11Resource *)buf->d3d_buffer, &uav, &buf->d3d_uav)))
         goto fail;
      if (host)
      {
         D3D11_BUFFER_DESC sd = desc;
         sd.Usage = D3D11_USAGE_STAGING;
         sd.BindFlags = 0;
         sd.MiscFlags = 0;
         sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         if (FAILED(ID3D11Device_CreateBuffer(rhi_d3d11.d3d_device, &sd, NULL, &buf->d3d_staging)))
            goto fail;
      }
   }
   alloc.host_base = buf->d3d_host;
   alloc.base = (VkDeviceMemory)(uintptr_t)buf;   /* for deviceallocator_invalidate */
   alloc.size = (uint32_t)create_info->size;
   b = (Buffer *)object_pool_raw_allocate(&self->handle_pool.buffers);
   buffer_init(b, self, (VkBuffer)(uintptr_t)buf, &alloc, create_info);
   return bh_make(b);
fail:
   if (buf->d3d_uav) ID3D11UnorderedAccessView_Release(buf->d3d_uav);
   if (buf->d3d_buffer) ID3D11Buffer_Release(buf->d3d_buffer);
   free(buf->d3d_host);
   free(buf);
   return bh_make(NULL);
}

/* (D3D11 keeps an object alive for as long as a command that names it
 * is to run: nothing has to be held back for a later frame.) */
static void buffer_release_reference(struct Buffer *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffers;
      rhi_d3d11_buffer *buf = RHI_D3D11_BUFFER(self);
      if (buf)
      {
         if (buf->d3d_uav) ID3D11UnorderedAccessView_Release(buf->d3d_uav);
         if (buf->d3d_staging) ID3D11Buffer_Release(buf->d3d_staging);
         if (buf->d3d_buffer) ID3D11Buffer_Release(buf->d3d_buffer);
         free(buf->d3d_host);
         free(buf);
      }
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

/* What the GPU wrote into a storage buffer, into the host's memory: the
 * bytes asked for and no others go to the staging buffer and out of it
 * (the renderer's readback buffer is over a megabyte; a read is a few
 * tiles of it). The map waits for the GPU: this is the readback's wait. */
static bool deviceallocator_invalidate(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   rhi_d3d11_buffer *buf = (rhi_d3d11_buffer *)(uintptr_t)alloc->base;
   D3D11_MAPPED_SUBRESOURCE map;
   D3D11_BOX box;
   bool ok = true;
   (void)self;
   if (!buf || !buf->d3d_staging || !buf->d3d_host)
      return true;
   if (start >= buf->d3d_bytes)
      return true;
   if (bytes > buf->d3d_bytes - start)
      bytes = buf->d3d_bytes - start;
   box.left = (UINT)start;
   box.right = (UINT)(start + bytes);
   box.top = box.front = 0;
   box.bottom = box.back = 1;
   rhi_d3d11_take();
   ID3D11DeviceContext_CopySubresourceRegion(rhi_d3d11.d3d_immediate,
         (ID3D11Resource *)buf->d3d_staging, 0, box.left, 0, 0,
         (ID3D11Resource *)buf->d3d_buffer, 0, &box);
   if (SUCCEEDED(ID3D11DeviceContext_Map(rhi_d3d11.d3d_immediate,
               (ID3D11Resource *)buf->d3d_staging, 0, D3D11_MAP_READ, 0, &map)))
   {
      memcpy(buf->d3d_host + start, (const uint8_t *)map.pData + start, (size_t)bytes);
      ID3D11DeviceContext_Unmap(rhi_d3d11.d3d_immediate, (ID3D11Resource *)buf->d3d_staging, 0);
   }
   else
      ok = false;
   rhi_d3d11_give();
   return ok;
}

static void rhi_d3d11_view_free(rhi_d3d11_view *v)
{
   if (!v)
      return;
   if (v->d3d_srv) ID3D11ShaderResourceView_Release(v->d3d_srv);
   if (v->d3d_shadow_srv) ID3D11ShaderResourceView_Release(v->d3d_shadow_srv);
   if (v->d3d_uav) ID3D11UnorderedAccessView_Release(v->d3d_uav);
   if (v->d3d_rtv) ID3D11RenderTargetView_Release(v->d3d_rtv);
   if (v->d3d_dsv) ID3D11DepthStencilView_Release(v->d3d_dsv);
   free(v);
}

/* A texel buffer read by a shader (samplerBuffer). */
static BufferViewHandle device_create_buffer_view(Device *self, const BufferViewCreateInfo *view_info)
{
   D3D11_SHADER_RESOURCE_VIEW_DESC srv;
   rhi_d3d11_view *v = (rhi_d3d11_view *)calloc(1, sizeof(*v));
   rhi_d3d11_buffer *buf = RHI_D3D11_BUFFER(view_info->buffer);
   BufferView *bv;
   BufferViewHandle h;
   unsigned texel = tfl_format_block_size(view_info->format);
   h.data = NULL;
   if (!v || !texel || !buf->d3d_buffer)
   {
      free(v);
      return h;
   }
   memset(&srv, 0, sizeof(srv));
   srv.Format = rhi_d3d11_format(view_info->format);
   srv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
   srv.Buffer.FirstElement = (UINT)(view_info->offset / texel);
   srv.Buffer.NumElements = (UINT)(view_info->range / texel);
   if (FAILED(ID3D11Device_CreateShaderResourceView(rhi_d3d11.d3d_device,
               (ID3D11Resource *)buf->d3d_buffer, &srv, &v->d3d_srv)))
   {
      free(v);
      return h;
   }
   bv = (BufferView *)object_pool_raw_allocate(&self->handle_pool.buffer_views);
   bufferview_init(bv, self, (VkBufferView)(uintptr_t)v, view_info);
   h.data = bv;
   return h;
}

static void bufferview_release_reference(struct BufferView *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffer_views;
      rhi_d3d11_view_free((rhi_d3d11_view *)(uintptr_t)self->view);
      object_pool_raw_free(pool, self);
   }
}

/* ------------------------------------------------------------------ */
/* Images                                                             */

static rhi_d3d11_view *rhi_d3d11_view_make(const Image *image, VkFormat format,
      unsigned base_level, unsigned levels)
{
   rhi_d3d11_image *img = RHI_D3D11_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   rhi_d3d11_view *v = (rhi_d3d11_view *)calloc(1, sizeof(*v));
   ID3D11Device *dev = rhi_d3d11.d3d_device;
   DXGI_FORMAT fmt = rhi_d3d11_format(format);
   int depth = rhi_d3d11_is_depth(ci->format);
   int ms = ci->samples > 1;
   int vol = ci->type == VK_IMAGE_TYPE_3D;
   if (!v)
      return NULL;
   v->d3d_image = img;
   if ((ci->usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT)) &&
         (!depth || ci->format == VK_FORMAT_D32_SFLOAT))
   {
      D3D11_SHADER_RESOURCE_VIEW_DESC srv;
      memset(&srv, 0, sizeof(srv));
      srv.Format = depth ? DXGI_FORMAT_R32_FLOAT : fmt;
      if (ms)
         srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
      else if (vol)
      {
         srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
         srv.Texture3D.MostDetailedMip = base_level;
         srv.Texture3D.MipLevels = levels;
      }
      else
      {
         srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
         srv.Texture2D.MostDetailedMip = base_level;
         srv.Texture2D.MipLevels = levels;
      }
      if (FAILED(ID3D11Device_CreateShaderResourceView(dev, img->d3d_resource, &srv, &v->d3d_srv)))
         v->d3d_srv = NULL;
   }
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && !ms && !vol)
   {
      D3D11_UNORDERED_ACCESS_VIEW_DESC uav;
      memset(&uav, 0, sizeof(uav));
      uav.Format = fmt;
      uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
      uav.Texture2D.MipSlice = base_level;
      if (FAILED(ID3D11Device_CreateUnorderedAccessView(dev, img->d3d_resource, &uav, &v->d3d_uav)))
         v->d3d_uav = NULL;
   }
   if ((ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && !vol)
   {
      D3D11_RENDER_TARGET_VIEW_DESC rtv;
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = fmt;
      rtv.ViewDimension = ms ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
      if (!ms)
         rtv.Texture2D.MipSlice = base_level;
      if (FAILED(ID3D11Device_CreateRenderTargetView(dev, img->d3d_resource, &rtv, &v->d3d_rtv)))
         v->d3d_rtv = NULL;
   }
   if (ci->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
   {
      D3D11_DEPTH_STENCIL_VIEW_DESC dsv;
      memset(&dsv, 0, sizeof(dsv));
      dsv.Format = fmt;
      dsv.ViewDimension = ms ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
      if (FAILED(ID3D11Device_CreateDepthStencilView(dev, img->d3d_resource, &dsv, &v->d3d_dsv)))
         v->d3d_dsv = NULL;
   }
   return v;
}

/* @init: a level's texels each, all the levels, or NULL. */
static Image *rhi_d3d11_image_make(Device *self, const ImageCreateInfo *ci,
      const D3D11_SUBRESOURCE_DATA *init)
{
   DeviceAllocation alloc;
   rhi_d3d11_image *img = (rhi_d3d11_image *)calloc(1, sizeof(*img));
   rhi_d3d11_view *view;
   Image *image;
   int depth = rhi_d3d11_is_depth(ci->format);
   unsigned samples = ci->samples ? (unsigned)ci->samples : 1;
   UINT bind = 0;
   DXGI_FORMAT fmt;
   HRESULT hr;
   if (!img)
      return NULL;
   memset(&alloc, 0, sizeof(alloc));
   img->d3d_format = rhi_d3d11_format(ci->format);
   /* A depth image that is also sampled is typeless underneath. */
   fmt = (depth && ci->format == VK_FORMAT_D32_SFLOAT) ? DXGI_FORMAT_R32_TYPELESS : img->d3d_format;
   if ((ci->usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT)) &&
         (!depth || ci->format == VK_FORMAT_D32_SFLOAT))
      bind |= D3D11_BIND_SHADER_RESOURCE;
   /* (as D3D12: a multisampled image is a target, even one only copied) */
   if ((ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || (samples > 1 && !depth))
      bind |= D3D11_BIND_RENDER_TARGET;
   if (ci->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      bind |= D3D11_BIND_DEPTH_STENCIL;
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && samples == 1)
      bind |= D3D11_BIND_UNORDERED_ACCESS;
   if (!bind)
      bind = D3D11_BIND_SHADER_RESOURCE;
   if (img->d3d_format == DXGI_FORMAT_UNKNOWN)
      hr = E_FAIL;
   else if (ci->type == VK_IMAGE_TYPE_3D)
   {
      D3D11_TEXTURE3D_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.Width = ci->width;
      desc.Height = ci->height;
      desc.Depth = ci->depth;
      desc.MipLevels = ci->levels;
      desc.Format = fmt;
      desc.BindFlags = bind & ~(UINT)D3D11_BIND_DEPTH_STENCIL;
      hr = ID3D11Device_CreateTexture3D(rhi_d3d11.d3d_device, &desc, init,
            (ID3D11Texture3D **)&img->d3d_resource);
   }
   else
   {
      D3D11_TEXTURE2D_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.Width = ci->width;
      desc.Height = ci->height;
      desc.ArraySize = ci->layers ? ci->layers : 1;
      desc.MipLevels = ci->levels;
      desc.Format = fmt;
      desc.SampleDesc.Count = samples;
      desc.BindFlags = bind;
      hr = ID3D11Device_CreateTexture2D(rhi_d3d11.d3d_device, &desc, init,
            (ID3D11Texture2D **)&img->d3d_resource);
   }
   if (FAILED(hr) || !img->d3d_resource)
   {
      LOGE("[D3D11] image %ux%u format %d failed\n", ci->width, ci->height, (int)ci->format);
      free(img);
      return NULL;
   }
   image = (Image *)object_pool_raw_allocate(&self->handle_pool.images);
   image_init(image, self, (VkImage)(uintptr_t)img, VK_NULL_HANDLE, &alloc, ci);
   view = rhi_d3d11_view_make(image, ci->format, 0, ci->levels);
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

/* The texels of an image the renderer hands over whole go to
 * CreateTexture2D itself, straight out of the caller's memory. */
static ImageHandle device_create_image(Device *self, const ImageCreateInfo *create_info,
      const ImageInitialData *initial)
{
   D3D11_SUBRESOURCE_DATA init[16];
   unsigned texel = tfl_format_block_size(create_info->format), level = 0;
   if (initial && create_info->levels <= 16)
      for (level = 0; level < create_info->levels && initial[level].data; level++)
      {
         unsigned w = create_info->width >> level, h = create_info->height >> level;
         unsigned rl = initial[level].row_length;
         if (!w) w = 1;
         if (!h) h = 1;
         init[level].pSysMem = initial[level].data;
         init[level].SysMemPitch = (rl ? rl : w) * texel;
         /* (read for a 3D texture alone: its slices follow each other) */
         init[level].SysMemSlicePitch = init[level].SysMemPitch * h;
      }
   if (level && level != create_info->levels)
      LOGE("[D3D11] an image came with %u of its %u levels: made empty\n", level, create_info->levels);
   return ih_make(rhi_d3d11_image_make(self, create_info,
            (level && level == create_info->levels) ? init : NULL));
}

static void commandbuffer_release_reference(struct CommandBuffer *self);
static CommandBufferHandle device_request_command_buffer(Device *self, CommandBufferType type);
static void device_submit(Device *self, CommandBufferHandle *cmd, Fence *fence,
      unsigned semaphore_count, Semaphore *semaphores);

static ImageHandle device_create_image_from_staging_buffer(Device *self,
      const ImageCreateInfo *create_info, const InitialImageBuffer *buffer)
{
   D3D11_SUBRESOURCE_DATA init[16];
   const Buffer *src = bh_get(&buffer->buffer);
   unsigned texel = tfl_format_block_size(create_info->format), i;
   int whole = src && src->alloc.host_base && buffer->num_blits == create_info->levels &&
      create_info->levels <= 16;
   Image *image;
   for (i = 0; whole && i < buffer->num_blits; i++)
   {
      const VkBufferImageCopy *c = &buffer->blits[i];
      unsigned w = create_info->width >> i, h = create_info->height >> i;
      unsigned rl = c->bufferRowLength ? c->bufferRowLength : c->imageExtent.width;
      if (!w) w = 1;
      if (!h) h = 1;
      if (c->imageSubresource.mipLevel != i || c->imageOffset.x || c->imageOffset.y ||
            c->imageExtent.width != w || c->imageExtent.height != h)
         whole = 0;
      init[i].pSysMem = src->alloc.host_base + c->bufferOffset;
      init[i].SysMemPitch = rl * texel;
      init[i].SysMemSlicePitch = 0;
   }
   image = rhi_d3d11_image_make(self, create_info, whole ? init : NULL);
   if (image && !whole && src && src->alloc.host_base)
   {
      /* Pieces of levels: copied by a command list of their own (which
       * takes the texels as it is recorded). */
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      for (i = 0; cbh_get(&cmd) && i < buffer->num_blits; i++)
      {
         const VkBufferImageCopy *c = &buffer->blits[i];
         unsigned rl = c->bufferRowLength ? c->bufferRowLength : c->imageExtent.width;
         D3D11_BOX box;
         box.left = (UINT)c->imageOffset.x;
         box.top = (UINT)c->imageOffset.y;
         box.front = 0;
         box.right = box.left + c->imageExtent.width;
         box.bottom = box.top + c->imageExtent.height;
         box.back = 1;
         ID3D11DeviceContext_UpdateSubresource(RHI_D3D11_CTX(cbh_get(&cmd)),
               RHI_D3D11_IMAGE(image)->d3d_resource, c->imageSubresource.mipLevel, &box,
               src->alloc.host_base + c->bufferOffset, rl * texel, 0);
      }
      if (cbh_get(&cmd))
         device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

static ImageViewHandle device_create_image_view(Device *self, const ImageViewCreateInfo *create_info)
{
   ImageViewHandle h;
   rhi_d3d11_view *view = rhi_d3d11_view_make(create_info->image, create_info->format,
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
      rhi_d3d11_view_free(RHI_D3D11_VIEW(self));
      object_pool_raw_free(pool, self);
   }
}

static void image_release_reference(struct Image *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.images;
      rhi_d3d11_image *img = RHI_D3D11_IMAGE(self);
      if (self->view.data)
         imageview_release_reference(self->view.data);
      if (img)
      {
         {
            unsigned level;
            for (level = 0; level < RHI_D3D11_BLIT_LEVELS; level++)
               if (img->d3d_level_rtv[level])
                  ID3D11RenderTargetView_Release(img->d3d_level_rtv[level]);
         }
         if (img->d3d_shadow_rtv) ID3D11RenderTargetView_Release(img->d3d_shadow_rtv);
         if (img->d3d_shadow) ID3D11Texture2D_Release(img->d3d_shadow);
         if (img->d3d_resource) ID3D11Resource_Release(img->d3d_resource);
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
   DXGI_FORMAT f = rhi_d3d11_format(format);
   UINT s = 0;
   (void)self; (void)tiling;
   if (f == DXGI_FORMAT_UNKNOWN ||
         FAILED(ID3D11Device_CheckFormatSupport(rhi_d3d11.d3d_device, f, &s)))
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) && !(s & D3D11_FORMAT_SUPPORT_SHADER_LOAD))
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) &&
         !(s & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) && !(s & D3D11_FORMAT_SUPPORT_RENDER_TARGET))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) &&
         !(s & D3D11_FORMAT_SUPPORT_BLENDABLE))
      return false;
   if ((required & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
         !(s & D3D11_FORMAT_SUPPORT_DEPTH_STENCIL))
      return false;
   if ((required & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) &&
         !(s & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW))
      return false;
   return true;
}

static bool device_get_image_format_properties(Device *self, VkFormat format,
      VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage,
      VkImageCreateFlags flags, VkImageFormatProperties *properties)
{
   unsigned s;
   (void)type; (void)usage; (void)flags;
   if (!device_image_format_is_supported(self, format, 0, tiling))
      return false;
   memset(properties, 0, sizeof(*properties));
   properties->maxExtent.width = properties->maxExtent.height = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   properties->maxExtent.depth = D3D11_REQ_TEXTURE3D_U_V_OR_W_DIMENSION;
   properties->maxMipLevels = 15;
   properties->maxArrayLayers = D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
   properties->sampleCounts = VK_SAMPLE_COUNT_1_BIT;
   for (s = 2; s <= 16; s *= 2)
   {
      UINT levels = 0;
      if (SUCCEEDED(ID3D11Device_CheckMultisampleQualityLevels(rhi_d3d11.d3d_device,
                  rhi_d3d11_format(format), s, &levels)) && levels)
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
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
   RHI_D3D11_CS(self)->d3d_cur_state = NULL;
   RHI_D3D11_CS(self)->d3d_cur_layout = NULL;
}

static CommandBufferHandle device_request_command_buffer(Device *self, CommandBufferType type)
{
   CommandBufferHandle h;
   unsigned i;
   h.data = NULL;
   for (i = 0; i < RHI_D3D11_LISTS; i++)
      if (!rhi_d3d11.d3d_list_busy[i])
         break;
   if (i == RHI_D3D11_LISTS)
   {
      LOGE("[D3D11] out of command lists\n");
      return h;
   }
   rhi_d3d11.d3d_list_busy[i] = 1;
   h.data = &rhi_d3d11.d3d_cmds[i];
   memset(h.data, 0, sizeof(*h.data));
   memset(&rhi_d3d11.d3d_cs[i], 0, sizeof(rhi_d3d11.d3d_cs[i]));
   h.data->device = self;
   h.data->cmd = (VkCommandBuffer)rhi_d3d11.d3d_slots[i].d3d_ctx;
   h.data->type = type;
   counter_init(&h.data->reference_count);
   commandbuffer_begin_context(h.data);
   return h;
}

/* Whatever of the list's dynamic buffers is mapped, unmapped: before a
 * command that reads them, and before the list ends. */
static void rhi_d3d11_unmap(CommandBuffer *cb)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   unsigned i;
   if (RHI_D3D11_CS(cb)->d3d_vb_map)
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)RHI_D3D11_SLOT(cb)->d3d_vb, 0);
   if (RHI_D3D11_CS(cb)->d3d_ib_map)
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)RHI_D3D11_SLOT(cb)->d3d_ib, 0);
   RHI_D3D11_CS(cb)->d3d_vb_map = NULL;
   RHI_D3D11_CS(cb)->d3d_ib_map = NULL;
   for (i = 0; RHI_D3D11_CS(cb)->d3d_cb_mapped; i++)
      if (RHI_D3D11_CS(cb)->d3d_cb_mapped & (1u << i))
      {
         ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)RHI_D3D11_SLOT(cb)->d3d_cb[i], 0);
         RHI_D3D11_CS(cb)->d3d_cb_mapped &= (uint16_t)~(1u << i);
      }
}

/* A readback's texels are taken on the immediate context, once the
 * commands recorded before it have run: a staging texture written by a
 * command list is not something every D3D11 implementation waits for
 * when it is mapped (DXVK 2.7 does not, for a short list). So that the
 * readback still sees the image as it was where it was recorded, the
 * recording is cut there if more commands follow: called before any
 * command that changes an image or a buffer. */
static void rhi_d3d11_cut(CommandBuffer *cb)
{
   unsigned n = RHI_D3D11_CS(cb)->d3d_num_parts;
   if (!RHI_D3D11_CS(cb)->d3d_read_back || n == RHI_D3D11_PARTS)
      return;
   rhi_d3d11_unmap(cb);
   if (FAILED(ID3D11DeviceContext_FinishCommandList(RHI_D3D11_CTX(cb), TRUE,
               &RHI_D3D11_CS(cb)->d3d_parts[n])))
      return;
   RHI_D3D11_CS(cb)->d3d_num_parts = n + 1;
   RHI_D3D11_CS(cb)->d3d_read_back = 0;
   /* (a new command list: its first map of a buffer renames it) */
   RHI_D3D11_CS(cb)->d3d_vb_begun = 0;
   RHI_D3D11_CS(cb)->d3d_ib_begun = 0;
}

/* The end of a recording, submitted or not: what it held. */
static void rhi_d3d11_list_done(CommandBuffer *cb)
{
   unsigned i;
   for (i = 0; i < RHI_D3D11_CS(cb)->d3d_num_retired; i++)
      ID3D11Buffer_Release(RHI_D3D11_CS(cb)->d3d_retired[i]);
   for (i = 0; i < RHI_D3D11_CS(cb)->d3d_num_reads; i++)
      buffer_release_reference(RHI_D3D11_CS(cb)->d3d_reads[i].d3d_read);
   for (i = 0; i < RHI_D3D11_CS(cb)->d3d_num_parts; i++)
      ID3D11CommandList_Release(RHI_D3D11_CS(cb)->d3d_parts[i]);
   RHI_D3D11_CS(cb)->d3d_num_parts = 0;
   RHI_D3D11_CS(cb)->d3d_num_retired = 0;
   RHI_D3D11_CS(cb)->d3d_num_reads = 0;
   rhi_d3d11.d3d_list_busy[RHI_D3D11_INDEX(cb)] = 0;
}

static void commandbuffer_release_reference(struct CommandBuffer *self)
{
   if (counter_release(&self->reference_count))
   {
      /* Dropped without a submit: its commands are thrown away. */
      unsigned i = RHI_D3D11_INDEX(self), r;
      if (rhi_d3d11.d3d_list_busy[i])
      {
         ID3D11CommandList *list = NULL;
         rhi_d3d11_unmap(self);
         if (SUCCEEDED(ID3D11DeviceContext_FinishCommandList(RHI_D3D11_CTX(self), FALSE, &list)) && list)
            ID3D11CommandList_Release(list);
         for (r = 0; r < RHI_D3D11_READBACKS; r++)
            if (rhi_d3d11.d3d_readbacks[r].d3d_stage == 1 && rhi_d3d11.d3d_readbacks[r].d3d_list == i)
            {
               rhi_d3d11.d3d_readbacks[r].d3d_stage = 0;
               rhi_d3d11.d3d_readbacks[r].d3d_from->d3d_busy = 0;
               ID3D11Resource_Release(rhi_d3d11.d3d_readbacks[r].d3d_source);
               buffer_release_reference(rhi_d3d11.d3d_readbacks[r].d3d_to);
            }
         rhi_d3d11_list_done(self);
      }
   }
}

/* The list goes to the immediate context. Before it runs, the host
 * memory it reads is copied to the GPU (the renderer has filled it in
 * by now), and a readback recorded in it is taken once it has run. */
static void device_submit(Device *self, CommandBufferHandle *cmd, Fence *fence,
      unsigned semaphore_count, Semaphore *semaphores)
{
   CommandBuffer *cb = cbh_get(cmd);
   ID3D11DeviceContext *imm = rhi_d3d11.d3d_immediate;
   ID3D11CommandList *list = NULL;
   unsigned i, r;
   (void)semaphore_count; (void)semaphores;
   if (!cb)
      return;
   i = RHI_D3D11_INDEX(cb);
   rhi_d3d11_unmap(cb);
   if (FAILED(ID3D11DeviceContext_FinishCommandList(RHI_D3D11_CTX(cb), FALSE, &list)) || !list)
      self->submission_failed = true;
   else
   {
      const unsigned parts = RHI_D3D11_CS(cb)->d3d_num_parts;
      unsigned part;
      rhi_d3d11_take();
      for (r = 0; r < RHI_D3D11_CS(cb)->d3d_num_reads; r++)
      {
         const Buffer *b = RHI_D3D11_CS(cb)->d3d_reads[r].d3d_read;
         rhi_d3d11_buffer *buf = RHI_D3D11_BUFFER(b);
         D3D11_BOX box;
         box.left = RHI_D3D11_CS(cb)->d3d_reads[r].d3d_lo;
         box.right = RHI_D3D11_CS(cb)->d3d_reads[r].d3d_hi;
         box.top = box.front = 0;
         box.bottom = box.back = 1;
         ID3D11DeviceContext_UpdateSubresource(imm, (ID3D11Resource *)buf->d3d_buffer, 0, &box,
               buf->d3d_host + box.left, 0, 0);
      }
      for (part = 0; part <= parts; part++)
      {
         ID3D11DeviceContext_ExecuteCommandList(imm,
               part < parts ? RHI_D3D11_CS(cb)->d3d_parts[part] : list, FALSE);
         for (r = 0; r < RHI_D3D11_READBACKS; r++)
         {
            rhi_d3d11_readback *rb = &rhi_d3d11.d3d_readbacks[r];
            if (rb->d3d_stage != 1 || rb->d3d_list != i || rb->d3d_part != part)
               continue;
            ID3D11DeviceContext_CopySubresourceRegion(imm, (ID3D11Resource *)rb->d3d_from->d3d_tex,
                  0, 0, 0, 0, rb->d3d_source, rb->d3d_level, &rb->d3d_box);
            ID3D11Resource_Release(rb->d3d_source);
            rb->d3d_source = NULL;
            rb->d3d_stage = 2;
         }
      }
      rhi_d3d11_give();
      ID3D11CommandList_Release(list);
      rhi_d3d11.d3d_submits++;
   }
   /* (a list that could not be finished: its readbacks are dropped) */
   for (r = 0; r < RHI_D3D11_READBACKS; r++)
      if (rhi_d3d11.d3d_readbacks[r].d3d_stage == 1 && rhi_d3d11.d3d_readbacks[r].d3d_list == i)
      {
         rhi_d3d11.d3d_readbacks[r].d3d_stage = 0;
         rhi_d3d11.d3d_readbacks[r].d3d_from->d3d_busy = 0;
         ID3D11Resource_Release(rhi_d3d11.d3d_readbacks[r].d3d_source);
         buffer_release_reference(rhi_d3d11.d3d_readbacks[r].d3d_to);
      }
   rhi_d3d11_list_done(cb);
   cmd->data = NULL;
   if (fence)
   {
      FenceHolder *holder = (FenceHolder *)object_pool_raw_allocate(&self->handle_pool.fences);
      holder->device = self;
      holder->fence = (VkFence)(uintptr_t)rhi_d3d11.d3d_submits;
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

/* The texels read back by lists already in the queue, into the host
 * buffers they were read for. Mapping a staging texture waits until the
 * GPU has filled it: the one place the CPU waits for the GPU. */
static void rhi_d3d11_readbacks(void)
{
   unsigned r, row;
   int taken = 0;
   for (r = 0; r < RHI_D3D11_READBACKS; r++)
   {
      rhi_d3d11_readback *rb = &rhi_d3d11.d3d_readbacks[r];
      D3D11_MAPPED_SUBRESOURCE map;
      if (rb->d3d_stage != 2)
         continue;
      if (!taken)
         rhi_d3d11_take();
      taken = 1;
      if (SUCCEEDED(ID3D11DeviceContext_Map(rhi_d3d11.d3d_immediate,
                  (ID3D11Resource *)rb->d3d_from->d3d_tex, 0, D3D11_MAP_READ, 0, &map)))
      {
         uint8_t *dst = rb->d3d_to->alloc.host_base + rb->d3d_offset;
         for (row = 0; row < rb->d3d_rows; row++)
            memcpy(dst + (size_t)row * rb->d3d_packed,
                  (const uint8_t *)map.pData + (size_t)row * map.RowPitch, rb->d3d_row_bytes);
         ID3D11DeviceContext_Unmap(rhi_d3d11.d3d_immediate, (ID3D11Resource *)rb->d3d_from->d3d_tex, 0);
      }
      rb->d3d_stage = 0;
      rb->d3d_from->d3d_busy = 0;
      buffer_release_reference(rb->d3d_to);
   }
   if (taken)
      rhi_d3d11_give();
}

/* Nothing of this layer's waits for the GPU to be idle: D3D11 keeps
 * what queued commands use. What was read back is fetched. */
static void device_wait_idle_nolock(Device *self)
{
   (void)self;
   rhi_d3d11_readbacks();
}

static bool fence_wait(Fence *fence)
{
   if (!fence_get(fence))
      return false;
   rhi_d3d11_readbacks();
   return true;
}

static void fenceholder_release_reference(struct FenceHolder *self)
{
   if (counter_release(&self->reference_count))
      object_pool_raw_free(&self->device->handle_pool.fences, self);
}

static void rhi_d3d11_next_frame(void)
{
   rhi_d3d11.d3d_frame = (rhi_d3d11.d3d_frame + 1) % RHI_D3D11_FRAMES;
   if (rhi_d3d11.d3d_owner)
      rhi_d3d11.d3d_owner->frame_context_index = rhi_d3d11.d3d_frame;
}

/* ------------------------------------------------------------------ */
/* Programs                                                           */

/* The shared renderer names a module by its SPIR-V (VK_SPIRV(name), an
 * offset into the unpacked pack); the D3D shader of that name is found
 * through the file modules.h gives for it. */
static int rhi_d3d11_module(const uint32_t *code)
{
   static const struct { unsigned d3d_off; const char *d3d_file; } mods[] = {
#define VK_SPIRV_MODULE(name, file) { VK_SPIRV_OFF_##name, file },
#include "shaders_vulkan/prebuilt/modules.h"
#undef VK_SPIRV_MODULE
      { 0, NULL }
   };
   unsigned off = (unsigned)(code - vk_spirv_words), i, j;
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

/* A module's shader object: made once, when the first program that has
 * it is asked for (the renderer asks for its programs as it starts). */
static IUnknown *rhi_d3d11_shader(int id)
{
   const uint8_t *code;
   size_t size;
   HRESULT hr;
   if (id < 0 || !rhi_d3d_dxbc_blobs[id][1])
      return NULL;
   if (rhi_d3d11.d3d_shaders[id])
      return rhi_d3d11.d3d_shaders[id];
   code = rhi_d3d11.d3d_dxbc + rhi_d3d_dxbc_blobs[id][0];
   size = rhi_d3d_dxbc_blobs[id][1];
   switch (rhi_d3d_shader_infos[id].stage)
   {
      case RHI_D3D_STAGE_VS:
         hr = ID3D11Device_CreateVertexShader(rhi_d3d11.d3d_device, code, size, NULL,
               (ID3D11VertexShader **)&rhi_d3d11.d3d_shaders[id]);
         break;
      case RHI_D3D_STAGE_PS:
         hr = ID3D11Device_CreatePixelShader(rhi_d3d11.d3d_device, code, size, NULL,
               (ID3D11PixelShader **)&rhi_d3d11.d3d_shaders[id]);
         break;
      default:
         hr = ID3D11Device_CreateComputeShader(rhi_d3d11.d3d_device, code, size, NULL,
               (ID3D11ComputeShader **)&rhi_d3d11.d3d_shaders[id]);
         break;
   }
   if (FAILED(hr))
      rhi_d3d11.d3d_shaders[id] = NULL;
   return rhi_d3d11.d3d_shaders[id];
}

static void rhi_d3d11_program_layout(rhi_d3d11_program *p)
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
         if (b->kind == RHI_D3D_BIND_SPEC)
            p->d3d_reads_spec = 1;
         else if (b->kind == RHI_D3D_BIND_PUSH)
            p->d3d_reads_push = 1;
         else if (b->set == 0 && (b->kind == RHI_D3D_BIND_TEX || b->kind == RHI_D3D_BIND_SUBPASS))
            p->d3d_srv_mask |= (uint16_t)(1u << b->binding);
      }
   }
}

/* (once: the renderer that follows a change of scale asks for them again) */
static Program *rhi_d3d11_program_make(Device *self, int vs, int ps, int cs)
{
   rhi_d3d11_program *p;
   for (p = rhi_d3d11.d3d_programs; p; p = p->d3d_next_program)
      if (p->d3d_vs == vs && p->d3d_ps == ps && p->d3d_cs == cs)
         return &p->base;
   if (!(p = (rhi_d3d11_program *)calloc(1, sizeof(*p))))
      return NULL;
   p->base.device = self;
   p->d3d_vs = vs;
   p->d3d_ps = ps;
   p->d3d_cs = cs;
   if ((cs >= 0 && !rhi_d3d11_shader(cs)) ||
         (cs < 0 && (!rhi_d3d11_shader(vs) || !rhi_d3d11_shader(ps))))
   {
      LOGE("[D3D11] no shader for the program of modules %d, %d, %d\n", vs, ps, cs);
      free(p);
      return NULL;
   }
   rhi_d3d11_program_layout(p);
   p->d3d_next_program = rhi_d3d11.d3d_programs;
   rhi_d3d11.d3d_programs = p;
   return &p->base;
}

static Program *device_request_program_graphics_code(Device *self,
      const uint32_t *vertex_data, size_t vertex_size, const ShaderModuleInfo *vertex_info,
      const uint32_t *fragment_data, size_t fragment_size, const ShaderModuleInfo *fragment_info)
{
   (void)vertex_size; (void)vertex_info; (void)fragment_size; (void)fragment_info;
   return rhi_d3d11_program_make(self, rhi_d3d11_module(vertex_data),
         rhi_d3d11_module(fragment_data), -1);
}

static Program *device_request_program_compute_code(Device *self,
      const uint32_t *compute_data, size_t compute_size, const ShaderModuleInfo *compute_info)
{
   (void)compute_size; (void)compute_info;
   return rhi_d3d11_program_make(self, -1, -1, rhi_d3d11_module(compute_data));
}

static void commandbuffer_set_program(struct CommandBuffer *self, Program *program)
{
   if (self->current_program == program)
      return;
   self->current_program = program;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_PIPELINE_BIT |
         COMMAND_BUFFER_DIRTY_PUSH_CONSTANTS_BIT | COMMAND_BUFFER_DYNAMIC_BITS);
   self->dirty_sets = ~0u;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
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
   RHI_D3D11_CS(self)->d3d_slot_kind[set][binding] = 1;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
}

static void commandbuffer_set_storage_texture(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->image.fp.imageView = (VkImageView)(uintptr_t)view;
   b->image.fp.sampler = VK_NULL_HANDLE;
   RHI_D3D11_CS(self)->d3d_slot_kind[set][binding] = 3;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
   RHI_D3D11_CS(self)->d3d_self_rect.extent.width = 0;
}

static void commandbuffer_set_buffer_view(struct CommandBuffer *self, unsigned set,
      unsigned binding, const BufferView *view)
{
   self->bindings.bindings[set][binding].buffer_view = (VkBufferView)(uintptr_t)view;
   RHI_D3D11_CS(self)->d3d_slot_kind[set][binding] = 2;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
}

static void commandbuffer_set_storage_buffer(struct CommandBuffer *self, unsigned set,
      unsigned binding, const Buffer *buffer, VkDeviceSize offset, VkDeviceSize range)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->buffer.buffer = (VkBuffer)(uintptr_t)buffer;
   b->buffer.offset = offset;
   b->buffer.range = range;
   RHI_D3D11_CS(self)->d3d_slot_kind[set][binding] = 4;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
}

/* Input attachments are read from a copy of the attachment made before
 * the draw (a render target cannot be read while it is drawn to). */
static void commandbuffer_set_input_attachments(struct CommandBuffer *self, unsigned set,
      unsigned start_binding)
{
   ResourceBinding *b = &self->bindings.bindings[set][start_binding];
   b->image.fp.imageView = (VkImageView)(uintptr_t)RHI_D3D11_CS(self)->d3d_color[0];
   b->image.fp.sampler = VK_NULL_HANDLE;
   RHI_D3D11_CS(self)->d3d_slot_kind[set][start_binding] = 5;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
   RHI_D3D11_CS(self)->d3d_feedback_rect.extent.width = 0;
   RHI_D3D11_CS(self)->d3d_feedback_view = RHI_D3D11_CS(self)->d3d_color[0];
   RHI_D3D11_CS(self)->d3d_feedback_slot = set == 0 ? start_binding + 1 : 0;
}

static bool device_input_attachment_is_copy(void) { return true; }
/* A render target is not an input on D3D11: the renderer's draws that
 * texture from what was drawn read its copy of those texels. */
static bool device_can_sample_render_target(void) { return false; }
static unsigned device_frame_context_count(const Device *self) { (void)self; return RHI_D3D11_FRAMES; }
static bool device_can_store_multisampled(void) { return false; }
static bool device_can_load_own_stores(void) { return true; }
/* One triangle over a viewport, for the draws the layer makes itself:
 * corners (0,0), (2,0), (0,2), each followed by three zeros (msaa_rect.vert
 * reads five floats a vertex, blit.vert the first two). */
static void rhi_d3d11_layer_triangle(Device *self)
{
   static const float triangle[15] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
      2.0f, 0.0f, 0.0f, 0.0f, 0.0f,   0.0f, 2.0f, 0.0f, 0.0f, 0.0f };
   if (!bh_is_valid(&rhi_d3d11.d3d_copy_vb))
   {
      BufferCreateInfo info;
      info.domain = BufferDomain_Device;
      info.size   = sizeof(triangle);
      info.usage  = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
      rhi_d3d11.d3d_copy_vb = device_create_buffer(self, &info, triangle);
   }
}

static void device_set_feedback_copy_program(Device *self, Program *program)
{
   rhi_d3d11.d3d_copy_program = program;
   if (program)
      rhi_d3d11_layer_triangle(self);
}

static bool device_can_blit_images(void) { return false; }
/* (D3D11 has no pipelines: its states are listed as they are met,
 * rhi_d3d11_states_*, and its shaders made with their programs) */
static void device_prepared_in_use(Device *self) { (void)self; }
static unsigned device_prepares_pipelines(Device *self)
{
   (void)self;
   return DEVICE_PREPARES_NOTHING;
}
static void commandbuffer_prepare_begin(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_target(struct CommandBuffer *self, const PrepareTarget *target)
{
   (void)self; (void)target;
}
static void commandbuffer_prepare_draw(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_dispatch(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_end(struct CommandBuffer *self) { (void)self; }
static void device_set_blit_program(Device *self, Program *program)
{
   rhi_d3d11.d3d_blit_program = program;
   if (program)
      rhi_d3d11_layer_triangle(self);
}

static void commandbuffer_set_self_read_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   RHI_D3D11_CS(self)->d3d_self_rect = *rect;
}

static void rhi_d3d11_reads(CommandBuffer *cb, const Buffer *buffer, unsigned lo, unsigned hi);

/* The renderer says which bytes of a host buffer the list reads: those
 * are copied at the submit, and not the whole of the view bound. */
static void commandbuffer_host_buffer_reads(struct CommandBuffer *self,
      const Buffer *buffer, VkDeviceSize offset, VkDeviceSize size)
{
   RHI_D3D11_CS(self)->d3d_told_buffer = buffer;
   rhi_d3d11_reads(self, buffer, (unsigned)offset, (unsigned)(offset + size));
}

static void rhi_d3d11_shadow_make(rhi_d3d11_image *img);

static void device_prepare_input_attachment(Device *self, const Image *image)
{
   (void)self;
   rhi_d3d11_shadow_make(RHI_D3D11_IMAGE(image));
}

static void commandbuffer_set_input_attachment_rect(struct CommandBuffer *self,
      const VkRect2D *rect)
{
   RHI_D3D11_CS(self)->d3d_feedback_rect = *rect;
}

static ID3D11Buffer *rhi_d3d11_dynamic(unsigned bytes, UINT bind)
{
   D3D11_BUFFER_DESC desc;
   ID3D11Buffer *b = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.ByteWidth = (bytes + 15) & ~15u;
   desc.Usage = D3D11_USAGE_DYNAMIC;
   desc.BindFlags = bind;
   desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   if (FAILED(ID3D11Device_CreateBuffer(rhi_d3d11.d3d_device, &desc, NULL, &b)))
      return NULL;
   return b;
}

/* Where a map failed: somewhere to write that is not the GPU's. */
static void *rhi_d3d11_nowhere(unsigned bytes)
{
   static void *spill;
   static unsigned spill_bytes;
   if (bytes > spill_bytes)
   {
      free(spill);
      spill = malloc(bytes);
      spill_bytes = spill ? bytes : 0;
   }
   return spill;
}

/* A constant block: the list's dynamic buffer of that register, mapped
 * until the draw. Each block renames the buffer, so the draws recorded
 * with the one before keep theirs. */
static void *rhi_d3d11_constants(CommandBuffer *cb, unsigned slot, unsigned bytes)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   ID3D11Buffer **b = &RHI_D3D11_SLOT(cb)->d3d_cb[slot];
   D3D11_MAPPED_SUBRESOURCE map;
   if (RHI_D3D11_CS(cb)->d3d_cb_mapped & (1u << slot))
   {
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)*b, 0);
      RHI_D3D11_CS(cb)->d3d_cb_mapped &= (uint16_t)~(1u << slot);
   }
   if (!*b || bytes > RHI_D3D11_SLOT(cb)->d3d_cb_bytes[slot])
   {
      /* (a block larger than any shader declares there: a buffer made to
       * fit, kept; the draws recorded with the old one still hold it) */
      ID3D11Buffer *larger = rhi_d3d11_dynamic(bytes, D3D11_BIND_CONSTANT_BUFFER);
      if (!larger)
         return rhi_d3d11_nowhere(bytes);
      if (*b)
         ID3D11Buffer_Release(*b);
      *b = larger;
      RHI_D3D11_SLOT(cb)->d3d_cb_bytes[slot] = (bytes + 15) & ~15u;
      RHI_D3D11_CS(cb)->d3d_tables_dirty = 1;
   }
   if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)*b, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
      return rhi_d3d11_nowhere(bytes);
   RHI_D3D11_CS(cb)->d3d_cb_mapped |= (uint16_t)(1u << slot);
   return map.pData;
}

static void *commandbuffer_allocate_constant_data(struct CommandBuffer *self, unsigned set,
      unsigned binding, VkDeviceSize size)
{
   unsigned slot = set ? 10 + binding : binding;
   if (slot >= RHI_D3D_SPEC_CB_SLOT)
      return rhi_d3d11_nowhere((unsigned)size);
   return rhi_d3d11_constants(self, slot, (unsigned)size);
}

/* Room in one of the list's two dynamic buffers. The first map of a
 * recording renames the buffer (the lists before keep what they drew
 * from); the next ones go on behind what the recording has written.
 * A recording that fills its buffer gets a larger one, kept. */
static void *rhi_d3d11_stream(CommandBuffer *cb, int index, unsigned size, unsigned align,
      unsigned *offset)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   ID3D11Buffer **b = index ? &RHI_D3D11_SLOT(cb)->d3d_ib : &RHI_D3D11_SLOT(cb)->d3d_vb;
   unsigned *cap = index ? &RHI_D3D11_SLOT(cb)->d3d_ib_bytes : &RHI_D3D11_SLOT(cb)->d3d_vb_bytes;
   uint8_t **mapped = index ? &RHI_D3D11_CS(cb)->d3d_ib_map : &RHI_D3D11_CS(cb)->d3d_vb_map;
   unsigned *used = index ? &RHI_D3D11_CS(cb)->d3d_ib_used : &RHI_D3D11_CS(cb)->d3d_vb_used;
   int *begun = index ? &RHI_D3D11_CS(cb)->d3d_ib_begun : &RHI_D3D11_CS(cb)->d3d_vb_begun;
   unsigned at = (*used + align - 1) & ~(align - 1);
   D3D11_MAPPED_SUBRESOURCE map;
   if (at + size > *cap)
   {
      unsigned bytes = *cap * 2;
      ID3D11Buffer *larger;
      while (bytes < size)
         bytes *= 2;
      larger = rhi_d3d11_dynamic(bytes, index ? D3D11_BIND_INDEX_BUFFER : D3D11_BIND_VERTEX_BUFFER);
      if (!larger || RHI_D3D11_CS(cb)->d3d_num_retired == RHI_D3D11_RETIRED)
      {
         if (larger)
            ID3D11Buffer_Release(larger);
         LOGE("[D3D11] no room for %u bytes of a draw's data\n", size);
         return NULL;
      }
      if (*mapped)
         ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)*b, 0);
      /* (draws recorded, or about to be, still name the old one) */
      RHI_D3D11_CS(cb)->d3d_retired[RHI_D3D11_CS(cb)->d3d_num_retired++] = *b;
      *b = larger;
      *cap = bytes;
      *mapped = NULL;
      *begun = 0;
      at = 0;
   }
   if (!*mapped)
   {
      if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)*b, 0,
                  *begun ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &map)))
         return NULL;
      *mapped = (uint8_t *)map.pData;
      *begun = 1;
   }
   *used = at + size;
   *offset = at;
   return *mapped + at;
}

static void *commandbuffer_allocate_vertex_data(struct CommandBuffer *self, unsigned binding,
      VkDeviceSize size, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   unsigned at = 0;
   void *p = rhi_d3d11_stream(self, 0, (unsigned)size, 16, &at);
   if (!p)
      return NULL;
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_vbuf = RHI_D3D11_SLOT(self)->d3d_vb;
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_offset = at;
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_stride = (UINT)stride;
   if (self->vbo.strides[binding] != stride || self->vbo.input_rates[binding] != step_rate)
      commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   self->vbo.strides[binding] = stride;
   self->vbo.input_rates[binding] = step_rate;
   self->dirty_vbos |= 1u << binding;
   return p;
}

static uint32_t *commandbuffer_allocate_index_data(struct CommandBuffer *self, uint32_t count)
{
   unsigned at = 0;
   void *p = rhi_d3d11_stream(self, 1, count * 4, 16, &at);
   RHI_D3D11_CS(self)->d3d_index_offset = at;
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
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_vbuf = RHI_D3D11_BUFFER(buffer)->d3d_buffer;
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_offset = (UINT)offset;
   RHI_D3D11_CS(self)->d3d_vbv[binding].d3d_stride = (UINT)stride;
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
/* The fixed-function state of a draw                                 */

static D3D11_BLEND rhi_d3d11_blend(unsigned f, int alpha)
{
   switch (f)
   {
      case VK_BLEND_FACTOR_ZERO:                     return D3D11_BLEND_ZERO;
      case VK_BLEND_FACTOR_ONE:                      return D3D11_BLEND_ONE;
      case VK_BLEND_FACTOR_SRC_COLOR:                return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:      return alpha ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_INV_SRC_COLOR;
      case VK_BLEND_FACTOR_DST_COLOR:                return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR:      return alpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_INV_DEST_COLOR;
      case VK_BLEND_FACTOR_SRC_ALPHA:                return D3D11_BLEND_SRC_ALPHA;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:      return D3D11_BLEND_INV_SRC_ALPHA;
      case VK_BLEND_FACTOR_DST_ALPHA:                return D3D11_BLEND_DEST_ALPHA;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:      return D3D11_BLEND_INV_DEST_ALPHA;
      /* The blend factor's RGB is set to the constant alpha at the draw
       * when a colour factor asks for it (rhi_d3d11_flush_graphics). */
      case VK_BLEND_FACTOR_CONSTANT_COLOR:
      case VK_BLEND_FACTOR_CONSTANT_ALPHA:           return D3D11_BLEND_BLEND_FACTOR;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return D3D11_BLEND_INV_BLEND_FACTOR;
      case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE:       return D3D11_BLEND_SRC_ALPHA_SAT;
      default: break;
   }
   return D3D11_BLEND_ONE;
}

static D3D11_BLEND_OP rhi_d3d11_blend_op(unsigned op)
{
   switch (op)
   {
      /* (as Vulkan's: SUBTRACT is source minus destination in both) */
      case VK_BLEND_OP_SUBTRACT:         return D3D11_BLEND_OP_SUBTRACT;
      case VK_BLEND_OP_REVERSE_SUBTRACT: return D3D11_BLEND_OP_REV_SUBTRACT;
      case VK_BLEND_OP_MIN:              return D3D11_BLEND_OP_MIN;
      case VK_BLEND_OP_MAX:              return D3D11_BLEND_OP_MAX;
      default: break;
   }
   return D3D11_BLEND_OP_ADD;
}

static uint64_t rhi_d3d11_hash(uint64_t h, const void *data, size_t n)
{
   const uint8_t *p = (const uint8_t *)data;
   size_t i;
   for (i = 0; i < n; i++)
      h = (h ^ p[i]) * 0x100000001b3ull;
   return h;
}

static rhi_d3d11_state *rhi_d3d11_state_slot(uint64_t key)
{
   unsigned slot = (unsigned)(key % RHI_D3D11_STATE_SLOTS), i;
   for (i = 0; i < RHI_D3D11_STATE_SLOTS; i++)
   {
      rhi_d3d11_state *e = &rhi_d3d11.d3d_states[(slot + i) % RHI_D3D11_STATE_SLOTS];
      if (e->d3d_key == key || !e->d3d_key)
         return e;
   }
   return NULL;
}

static rhi_d3d11_layout *rhi_d3d11_layout_slot(uint64_t key)
{
   unsigned slot = (unsigned)(key % RHI_D3D11_LAYOUT_SLOTS), i;
   for (i = 0; i < RHI_D3D11_LAYOUT_SLOTS; i++)
   {
      rhi_d3d11_layout *e = &rhi_d3d11.d3d_layouts[(slot + i) % RHI_D3D11_LAYOUT_SLOTS];
      if (e->d3d_key == key || !e->d3d_key)
         return e;
   }
   return NULL;
}

static uint64_t rhi_d3d11_recipe_key(const void *recipe, size_t n)
{
   uint64_t key = rhi_d3d11_hash(0xcbf29ce484222325ull, recipe, n);
   return key ? key : 1;
}

/* The blend, rasterizer and depth objects of a record, into an empty
 * slot (D3D11 compiles nothing for them). */
static bool rhi_d3d11_state_build(const rhi_d3d11_state_recipe *r, rhi_d3d11_state *e, uint64_t key)
{
   ID3D11Device *dev = rhi_d3d11.d3d_device;
   union PipelineState ps;
   const State *st = &ps.state;
   D3D11_BLEND_DESC bd;
   D3D11_RASTERIZER_DESC rd;
   D3D11_DEPTH_STENCIL_DESC dd;
   memcpy(ps.words, r->d3d_words, sizeof(ps.words));
   memset(&bd, 0, sizeof(bd));
   memset(&rd, 0, sizeof(rd));
   memset(&dd, 0, sizeof(dd));
   bd.AlphaToCoverageEnable = st->alpha_to_coverage;
   bd.RenderTarget[0].BlendEnable = st->blend_enable;
   bd.RenderTarget[0].SrcBlend = rhi_d3d11_blend(st->src_color_blend, 0);
   bd.RenderTarget[0].DestBlend = rhi_d3d11_blend(st->dst_color_blend, 0);
   bd.RenderTarget[0].BlendOp = rhi_d3d11_blend_op(st->color_blend_op);
   bd.RenderTarget[0].SrcBlendAlpha = rhi_d3d11_blend(st->src_alpha_blend, 1);
   bd.RenderTarget[0].DestBlendAlpha = rhi_d3d11_blend(st->dst_alpha_blend, 1);
   bd.RenderTarget[0].BlendOpAlpha = rhi_d3d11_blend_op(st->alpha_blend_op);
   bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = st->cull_mode == VK_CULL_MODE_BACK_BIT ? D3D11_CULL_BACK
      : st->cull_mode == VK_CULL_MODE_FRONT_BIT ? D3D11_CULL_FRONT : D3D11_CULL_NONE;
   rd.FrontCounterClockwise = TRUE;
   rd.DepthClipEnable = TRUE;
   rd.ScissorEnable = TRUE;
   rd.MultisampleEnable = r->d3d_samples > 1;
   if (r->d3d_has_depth)
   {
      dd.DepthEnable = st->depth_test || st->depth_write;
      dd.DepthWriteMask = st->depth_write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
      dd.DepthFunc = st->depth_test ? (D3D11_COMPARISON_FUNC)(st->depth_compare + 1)
         : D3D11_COMPARISON_ALWAYS;
   }
   else
      dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
   if (FAILED(ID3D11Device_CreateBlendState(dev, &bd, &e->d3d_blend)) ||
         FAILED(ID3D11Device_CreateRasterizerState(dev, &rd, &e->d3d_raster)) ||
         FAILED(ID3D11Device_CreateDepthStencilState(dev, &dd, &e->d3d_depth)))
   {
      if (e->d3d_blend) ID3D11BlendState_Release(e->d3d_blend);
      if (e->d3d_raster) ID3D11RasterizerState_Release(e->d3d_raster);
      e->d3d_blend = NULL;
      e->d3d_raster = NULL;
      e->d3d_depth = NULL;
      LOGE("[D3D11] a draw's state objects failed\n");
      return false;
   }
   rhi_d3d11.d3d_state_recipes[e - rhi_d3d11.d3d_states] = *r;
   e->d3d_key = key;
   return true;
}

/* The draw's state objects: out of the table, where the last session's
 * were put as the device opened, or made at the first draw with a state
 * no session has drawn with. */
static const rhi_d3d11_state *rhi_d3d11_state_of(CommandBuffer *cb)
{
   rhi_d3d11_state_recipe r;
   rhi_d3d11_state *e;
   uint64_t key;
   memcpy(r.d3d_words, cb->static_state.words, sizeof(r.d3d_words));
   r.d3d_has_depth = RHI_D3D11_CS(cb)->d3d_depth ? 1u : 0u;
   r.d3d_samples   = RHI_D3D11_CS(cb)->d3d_samples;
   key = rhi_d3d11_recipe_key(&r, sizeof(r));
   e = rhi_d3d11_state_slot(key);
   if (!e)
      return NULL;
   if (e->d3d_key == key)
      return e;
   if (!rhi_d3d11_state_build(&r, e, key))
      return NULL;
   rhi_d3d11.d3d_cache_dirty = 1;
   return e;
}

/* A record's input layout, into an empty slot; none for a shader with
 * no inputs, which draws without one. */
static void rhi_d3d11_layout_build(const rhi_d3d11_layout_recipe *r, rhi_d3d11_layout *e, uint64_t key)
{
   const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[r->d3d_vs];
   D3D11_INPUT_ELEMENT_DESC el[VULKAN_NUM_VERTEX_ATTRIBS];
   unsigned i, n = 0;
   rhi_d3d11.d3d_layout_recipes[e - rhi_d3d11.d3d_layouts] = *r;
   e->d3d_key = key;
   e->d3d_layout = NULL;
   if (!vi->input_mask)
      return;
   memset(el, 0, sizeof(el));
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (vi->input_mask & (1u << i))
      {
         el[n].SemanticName = "TEXCOORD";
         el[n].SemanticIndex = i;
         el[n].Format = rhi_d3d11_format((VkFormat)r->d3d_attr[i][1]);
         el[n].InputSlot = r->d3d_attr[i][0];
         el[n].AlignedByteOffset = r->d3d_attr[i][2];
         if (r->d3d_instanced & (1u << i))
         {
            el[n].InputSlotClass = D3D11_INPUT_PER_INSTANCE_DATA;
            el[n].InstanceDataStepRate = 1;
         }
         n++;
      }
   if (FAILED(ID3D11Device_CreateInputLayout(rhi_d3d11.d3d_device, el, n,
               rhi_d3d11.d3d_dxbc + rhi_d3d_dxbc_blobs[r->d3d_vs][0],
               rhi_d3d_dxbc_blobs[r->d3d_vs][1], &e->d3d_layout)))
   {
      LOGE("[D3D11] input layout failed (module %u)\n", (unsigned)r->d3d_vs);
      e->d3d_layout = NULL;
   }
}

static ID3D11InputLayout *rhi_d3d11_layout_of(CommandBuffer *cb)
{
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)cb->current_program;
   const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[p->d3d_vs];
   rhi_d3d11_layout_recipe r;
   rhi_d3d11_layout *e;
   uint64_t key;
   unsigned i;
   memset(&r, 0, sizeof(r));
   r.d3d_vs = (uint32_t)p->d3d_vs;
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (vi->input_mask & (1u << i))
      {
         r.d3d_attr[i][0] = cb->attribs[i].binding;
         r.d3d_attr[i][1] = (uint32_t)cb->attribs[i].format;
         r.d3d_attr[i][2] = cb->attribs[i].offset;
         if (cb->vbo.input_rates[cb->attribs[i].binding] == VK_VERTEX_INPUT_RATE_INSTANCE)
            r.d3d_instanced |= 1u << i;
      }
   key = rhi_d3d11_recipe_key(&r, sizeof(r));
   e = rhi_d3d11_layout_slot(key);
   if (!e)
      return NULL;
   if (e->d3d_key != key)
   {
      rhi_d3d11_layout_build(&r, e, key);
      rhi_d3d11.d3d_cache_dirty = 1;
   }
   return e->d3d_layout;
}

/* The objects' file: <save>/Beetle PSX HW/d3d11_states.bin, one file. A
 * header and the records of every state and input layout drawn with. It
 * is read as the device opens, and the objects made there, where it is
 * a longer load and not work in a frame; it is written as the device
 * closes, if an object was made that it does not list. A change of the
 * shaders drops it. */
#define RHI_D3D11_CACHE_MAGIC   "BPSXD3S1"
#define RHI_D3D11_CACHE_HEADER  32u

#ifndef RHI_D3D11_DEVICE_ONLY
static char *rhi_d3d11_cache_path(bool create)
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
   fill_pathname_join_special(path, dir, "d3d11_states.bin", PATH_MAX_LENGTH);
   memmove(dir, path, strlen(path) + 1);
   return dir;
}

static uint32_t rhi_d3d11_rd32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void rhi_d3d11_wr32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void rhi_d3d11_cache_load(void)
{
   char *path = rhi_d3d11_cache_path(false);
   void *buf = NULL;
   int64_t len = 0;
   if (path && filestream_read_file(path, &buf, &len) && buf && len >= (int64_t)RHI_D3D11_CACHE_HEADER)
   {
      const uint8_t *h = (const uint8_t *)buf;
      uint32_t states = rhi_d3d11_rd32(h + 24), layouts = rhi_d3d11_rd32(h + 28), i;
      if (!memcmp(h, RHI_D3D11_CACHE_MAGIC, 8) &&
            rhi_d3d11_rd32(h + 8) == (uint32_t)sizeof(rhi_d3d11_state_recipe) &&
            rhi_d3d11_rd32(h + 12) == (uint32_t)sizeof(rhi_d3d11_layout_recipe) &&
            rhi_d3d11_rd32(h + 16) == (uint32_t)RHI_D3D_NUM_SHADERS &&
            rhi_d3d11_rd32(h + 20) == (uint32_t)RHI_D3D_DXBC_PACK_BYTES &&
            states <= RHI_D3D11_STATE_SLOTS / 2 && layouts <= RHI_D3D11_LAYOUT_SLOTS / 2 &&
            (uint64_t)len == (uint64_t)RHI_D3D11_CACHE_HEADER +
               (uint64_t)states * sizeof(rhi_d3d11_state_recipe) +
               (uint64_t)layouts * sizeof(rhi_d3d11_layout_recipe))
      {
         const uint8_t *at = h + RHI_D3D11_CACHE_HEADER;
         for (i = 0; i < states; i++, at += sizeof(rhi_d3d11_state_recipe))
         {
            rhi_d3d11_state_recipe r;
            rhi_d3d11_state *e;
            uint64_t key;
            memcpy(&r, at, sizeof(r));
            key = rhi_d3d11_recipe_key(&r, sizeof(r));
            e = rhi_d3d11_state_slot(key);
            if (e && e->d3d_key != key)
               rhi_d3d11_state_build(&r, e, key);
         }
         for (i = 0; i < layouts; i++, at += sizeof(rhi_d3d11_layout_recipe))
         {
            rhi_d3d11_layout_recipe r;
            rhi_d3d11_layout *e;
            uint64_t key;
            memcpy(&r, at, sizeof(r));
            if (r.d3d_vs >= (uint32_t)RHI_D3D_NUM_SHADERS)
               continue;
            key = rhi_d3d11_recipe_key(&r, sizeof(r));
            e = rhi_d3d11_layout_slot(key);
            if (e && e->d3d_key != key)
               rhi_d3d11_layout_build(&r, e, key);
         }
      }
   }
   free(buf);
   free(path);
}

static void rhi_d3d11_cache_save(void)
{
   unsigned i, states = 0, layouts = 0;
   size_t bytes;
   uint8_t *buf, *w;
   char *path;
   if (!rhi_d3d11.d3d_cache_dirty)
      return;
   for (i = 0; i < RHI_D3D11_STATE_SLOTS; i++)
      if (rhi_d3d11.d3d_states[i].d3d_key)
         states++;
   for (i = 0; i < RHI_D3D11_LAYOUT_SLOTS; i++)
      if (rhi_d3d11.d3d_layouts[i].d3d_key)
         layouts++;
   if (states > RHI_D3D11_STATE_SLOTS / 2 || layouts > RHI_D3D11_LAYOUT_SLOTS / 2)
      return;
   bytes = RHI_D3D11_CACHE_HEADER + states * sizeof(rhi_d3d11_state_recipe) +
      layouts * sizeof(rhi_d3d11_layout_recipe);
   buf = (uint8_t *)malloc(bytes);
   if (!buf)
      return;
   w = buf + RHI_D3D11_CACHE_HEADER;
   for (i = 0; i < RHI_D3D11_STATE_SLOTS; i++)
      if (rhi_d3d11.d3d_states[i].d3d_key)
      {
         memcpy(w, &rhi_d3d11.d3d_state_recipes[i], sizeof(rhi_d3d11_state_recipe));
         w += sizeof(rhi_d3d11_state_recipe);
      }
   for (i = 0; i < RHI_D3D11_LAYOUT_SLOTS; i++)
      if (rhi_d3d11.d3d_layouts[i].d3d_key)
      {
         memcpy(w, &rhi_d3d11.d3d_layout_recipes[i], sizeof(rhi_d3d11_layout_recipe));
         w += sizeof(rhi_d3d11_layout_recipe);
      }
   memset(buf, 0, RHI_D3D11_CACHE_HEADER);
   memcpy(buf, RHI_D3D11_CACHE_MAGIC, 8);
   rhi_d3d11_wr32(buf + 8, (uint32_t)sizeof(rhi_d3d11_state_recipe));
   rhi_d3d11_wr32(buf + 12, (uint32_t)sizeof(rhi_d3d11_layout_recipe));
   rhi_d3d11_wr32(buf + 16, (uint32_t)RHI_D3D_NUM_SHADERS);
   rhi_d3d11_wr32(buf + 20, (uint32_t)RHI_D3D_DXBC_PACK_BYTES);
   rhi_d3d11_wr32(buf + 24, states);
   rhi_d3d11_wr32(buf + 28, layouts);
   path = rhi_d3d11_cache_path(true);
   if (path)
   {
      if (filestream_write_file_atomic(path, buf, (int64_t)bytes))
         LOGI("[D3D11 states] %u states and %u input layouts listed in %s\n", states, layouts, path);
      else
         LOGE("[D3D11] could not write %s\n", path);
      free(path);
   }
   free(buf);
   rhi_d3d11.d3d_cache_dirty = 0;
}
#else
static void rhi_d3d11_cache_load(void) { }
static void rhi_d3d11_cache_save(void) { }
#endif

/* ------------------------------------------------------------------ */
/* Draw-time binding                                                  */

static void rhi_d3d11_sampler_desc(unsigned stock, D3D11_SAMPLER_DESC *s)
{
   int wrap = stock == StockSampler_NearestWrap || stock == StockSampler_LinearWrap ||
      stock == StockSampler_TrilinearWrap;
   memset(s, 0, sizeof(*s));
   s->AddressU = s->AddressV = s->AddressW = wrap ? D3D11_TEXTURE_ADDRESS_WRAP
      : D3D11_TEXTURE_ADDRESS_CLAMP;
   s->MaxLOD = D3D11_FLOAT32_MAX;
   s->MaxAnisotropy = 1;
   s->ComparisonFunc = D3D11_COMPARISON_NEVER;
   switch (stock)
   {
      case StockSampler_LinearClamp: case StockSampler_LinearWrap:
         s->Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; break;
      case StockSampler_TrilinearClamp: case StockSampler_TrilinearWrap:
         s->Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; break;
      case StockSampler_NearestShadow:
         s->Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
         s->ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; break;
      case StockSampler_LinearShadow:
         s->Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
         s->ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; break;
      default:
         s->Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; break;
   }
}

/* The copy of an attachment that a feedback draw reads. */
static void rhi_d3d11_shadow_make(rhi_d3d11_image *img)
{
   D3D11_TEXTURE2D_DESC desc;
   if (img->d3d_shadow)
      return;
   ID3D11Texture2D_GetDesc((ID3D11Texture2D *)img->d3d_resource, &desc);
   desc.MipLevels = 1;   /* (the level drawn to is the one read) */
   desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   /* (a multisampled one is filled by a draw: rhi_d3d11_feedback_draw_copy) */
   if (desc.SampleDesc.Count > 1)
      desc.BindFlags |= D3D11_BIND_RENDER_TARGET;
   if (FAILED(ID3D11Device_CreateTexture2D(rhi_d3d11.d3d_device, &desc, NULL, &img->d3d_shadow)))
      img->d3d_shadow = NULL;
   else if (desc.SampleDesc.Count > 1 &&
         FAILED(ID3D11Device_CreateRenderTargetView(rhi_d3d11.d3d_device,
               (ID3D11Resource *)img->d3d_shadow, NULL, &img->d3d_shadow_rtv)))
      img->d3d_shadow_rtv = NULL;
}

/* The copy's texture is made when the renderer says which image its
 * feedback draws will read, as it starts; here only for an image it did
 * not name. */
static ID3D11ShaderResourceView *rhi_d3d11_shadow(const ImageView *view)
{
   rhi_d3d11_view *v = RHI_D3D11_VIEW(view);
   rhi_d3d11_image *img = v->d3d_image;
   rhi_d3d11_shadow_make(img);
   if (!img->d3d_shadow)
      return NULL;
   if (!v->d3d_shadow_srv && FAILED(ID3D11Device_CreateShaderResourceView(rhi_d3d11.d3d_device,
               (ID3D11Resource *)img->d3d_shadow, NULL, &v->d3d_shadow_srv)))
      v->d3d_shadow_srv = NULL;
   return v->d3d_shadow_srv;
}

/* An image a dispatch both writes and reads (a VRAM to VRAM blit): what
 * it reads, into the image's copy, which is what the shader is given to
 * read. All of the level when the renderer did not say what is read. */
static void rhi_d3d11_self_copy(CommandBuffer *cb, const ImageView *view)
{
   rhi_d3d11_view *v = RHI_D3D11_VIEW(view);
   rhi_d3d11_image *img = v->d3d_image;
   const VkRect2D *sr = &RHI_D3D11_CS(cb)->d3d_self_rect;
   const ImageCreateInfo *ci = &view->info.image->create_info;
   D3D11_BOX box;
   if (!img->d3d_shadow || !v->d3d_shadow_srv)
      return;
   box.left = (UINT)sr->offset.x;
   box.top = (UINT)sr->offset.y;
   box.right = box.left + sr->extent.width;
   box.bottom = box.top + sr->extent.height;
   box.front = 0;
   box.back = 1;
   if (!sr->extent.width || !sr->extent.height || sr->offset.x < 0 || sr->offset.y < 0 ||
         box.right > ci->width || box.bottom > ci->height || (unsigned)ci->samples > 1)
   {
      ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(cb), (ID3D11Resource *)img->d3d_shadow,
            0, 0, 0, 0, img->d3d_resource, view->info.base_level, NULL);
      return;
   }
   ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(cb), (ID3D11Resource *)img->d3d_shadow,
         0, box.left, box.top, 0, img->d3d_resource, view->info.base_level, &box);
}

/* The attachment's texels, as they are now, into its copy: only what
 * the draw can cover, inside the scissor (the shader reads the texel
 * under its own fragment); all of it when not told. */
static void rhi_d3d11_shadow_copy(CommandBuffer *cb, const ImageView *view)
{
   rhi_d3d11_view *v = RHI_D3D11_VIEW(view);
   rhi_d3d11_image *img = v->d3d_image;
   const VkRect2D *fr = &RHI_D3D11_CS(cb)->d3d_feedback_rect;
   const ImageCreateInfo *ci = &view->info.image->create_info;
   D3D11_BOX box;
   int whole = !fr->extent.width || !fr->extent.height || (unsigned)ci->samples > 1;
   LONG l = cb->scissor.offset.x, t = cb->scissor.offset.y;
   LONG r = l + (LONG)cb->scissor.extent.width, b = t + (LONG)cb->scissor.extent.height;
   if (!img->d3d_shadow || !v->d3d_shadow_srv)
      return;
   if (whole)
   {
      ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(cb), (ID3D11Resource *)img->d3d_shadow,
            0, 0, 0, 0, img->d3d_resource, view->info.base_level, NULL);
      return;
   }
   if (fr->offset.x > l) l = fr->offset.x;
   if (fr->offset.y > t) t = fr->offset.y;
   if (fr->offset.x + (LONG)fr->extent.width < r) r = fr->offset.x + (LONG)fr->extent.width;
   if (fr->offset.y + (LONG)fr->extent.height < b) b = fr->offset.y + (LONG)fr->extent.height;
   if (l < 0) l = 0;
   if (t < 0) t = 0;
   if (r > (LONG)ci->width) r = (LONG)ci->width;
   if (b > (LONG)ci->height) b = (LONG)ci->height;
   if (r <= l || b <= t)
      return;   /* (nothing can be drawn) */
   box.left = (UINT)l; box.top = (UINT)t; box.right = (UINT)r; box.bottom = (UINT)b;
   box.front = 0; box.back = 1;
   ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(cb), (ID3D11Resource *)img->d3d_shadow,
         0, box.left, box.top, 0, img->d3d_resource, view->info.base_level, &box);
}

static void rhi_d3d11_set_srv(CommandBuffer *cb, unsigned stage, unsigned slot,
      ID3D11ShaderResourceView *srv)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   ID3D11ShaderResourceView **set = &RHI_D3D11_CS(cb)->d3d_srv_set[stage][slot];
   if (*set == srv)
      return;
   *set = srv;
   if (stage == RHI_D3D_STAGE_VS)
      ID3D11DeviceContext_VSSetShaderResources(ctx, slot, 1, &srv);
   else if (stage == RHI_D3D_STAGE_PS)
      ID3D11DeviceContext_PSSetShaderResources(ctx, slot, 1, &srv);
   else
      ID3D11DeviceContext_CSSetShaderResources(ctx, slot, 1, &srv);
}

static void rhi_d3d11_set_sampler(CommandBuffer *cb, unsigned stage, unsigned slot,
      ID3D11SamplerState *s)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   ID3D11SamplerState **set = &RHI_D3D11_CS(cb)->d3d_sampler_set[stage][slot];
   if (*set == s)
      return;
   *set = s;
   if (stage == RHI_D3D_STAGE_VS)
      ID3D11DeviceContext_VSSetSamplers(ctx, slot, 1, &s);
   else if (stage == RHI_D3D_STAGE_PS)
      ID3D11DeviceContext_PSSetSamplers(ctx, slot, 1, &s);
   else
      ID3D11DeviceContext_CSSetSamplers(ctx, slot, 1, &s);
}

static void rhi_d3d11_set_cb(CommandBuffer *cb, unsigned stage, unsigned slot,
      ID3D11Buffer *b)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   ID3D11Buffer **set = &RHI_D3D11_CS(cb)->d3d_cb_set[stage][slot];
   if (*set == b)
      return;
   *set = b;
   if (stage == RHI_D3D_STAGE_VS)
      ID3D11DeviceContext_VSSetConstantBuffers(ctx, slot, 1, &b);
   else if (stage == RHI_D3D_STAGE_PS)
      ID3D11DeviceContext_PSSetConstantBuffers(ctx, slot, 1, &b);
   else
      ID3D11DeviceContext_CSSetConstantBuffers(ctx, slot, 1, &b);
}

/* A host buffer's bytes [lo, hi) are read by this list: copied to the
 * GPU at its submit. The buffer is held until then (the renderer lets
 * go of a one-off upload's buffer as soon as it has recorded it). */
static void rhi_d3d11_reads(CommandBuffer *cb, const Buffer *buffer, unsigned lo, unsigned hi)
{
   rhi_d3d11_buffer *buf = RHI_D3D11_BUFFER(buffer);
   unsigned i, n = RHI_D3D11_CS(cb)->d3d_num_reads;
   if (!buf->d3d_host || !buf->d3d_buffer || buf->d3d_staging)
      return;
   if (hi > buf->d3d_bytes)
      hi = buf->d3d_bytes;
   if (lo >= hi)
      return;
   for (i = 0; i < n; i++)
      if (RHI_D3D11_CS(cb)->d3d_reads[i].d3d_read == buffer)
      {
         if (lo < RHI_D3D11_CS(cb)->d3d_reads[i].d3d_lo) RHI_D3D11_CS(cb)->d3d_reads[i].d3d_lo = lo;
         if (hi > RHI_D3D11_CS(cb)->d3d_reads[i].d3d_hi) RHI_D3D11_CS(cb)->d3d_reads[i].d3d_hi = hi;
         return;
      }
   if (n == RHI_D3D11_READS)
   {
      LOGE("[D3D11] a command list reads more host buffers than it can list\n");
      return;
   }
   buffer_add_reference((Buffer *)buffer);
   RHI_D3D11_CS(cb)->d3d_reads[n].d3d_read = (Buffer *)buffer;
   RHI_D3D11_CS(cb)->d3d_reads[n].d3d_lo = lo;
   RHI_D3D11_CS(cb)->d3d_reads[n].d3d_hi = hi;
   RHI_D3D11_CS(cb)->d3d_num_reads = n + 1;
}

/* What the shaders of the current program read, by the register each
 * binding has in rhi_d3d_shader_infos. */
static void rhi_d3d11_bind_tables(CommandBuffer *cb, int compute)
{
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)cb->current_program;
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   const rhi_d3d11_image *written[VULKAN_NUM_BINDINGS];
   unsigned num_written = 0;
   int ids[2];
   unsigned n = 0, s, i;
   RHI_D3D11_CS(cb)->d3d_self_view = NULL;
   if (compute)
   {
      /* The images this dispatch writes: one it also reads is read from
       * its copy. */
      const struct rhi_d3d_shader_info *info = &rhi_d3d_shader_infos[p->d3d_cs];
      for (i = 0; i < info->num_bindings; i++)
      {
         const struct rhi_d3d_binding *b = &info->bindings[i];
         const unsigned kind = b->set ? 0 : RHI_D3D11_CS(cb)->d3d_slot_kind[0][b->binding];
         const ImageView *view;
         if (b->kind != RHI_D3D_BIND_UAV || (kind != 3 && kind != 1))
            continue;
         view = (const ImageView *)(uintptr_t)cb->bindings.bindings[0][b->binding].image.fp.imageView;
         if (view)
            written[num_written++] = RHI_D3D11_VIEW(view)->d3d_image;
      }
      ids[n++] = p->d3d_cs;
   }
   else
   {
      ids[n++] = p->d3d_vs;
      ids[n++] = p->d3d_ps;
   }
   for (s = 0; s < n; s++)
   {
      const struct rhi_d3d_shader_info *info = &rhi_d3d_shader_infos[ids[s]];
      const unsigned stage = info->stage;
      for (i = 0; i < info->num_bindings; i++)
      {
         const struct rhi_d3d_binding *b = &info->bindings[i];
         const ResourceBinding *rb;
         unsigned kind;
         if (b->kind == RHI_D3D_BIND_CB || b->kind == RHI_D3D_BIND_PUSH || b->kind == RHI_D3D_BIND_SPEC)
         {
            if (b->slot < RHI_D3D11_CB_SLOTS)
               rhi_d3d11_set_cb(cb, stage, b->slot, RHI_D3D11_SLOT(cb)->d3d_cb[b->slot]);
            continue;
         }
         if (b->set != 0)
            continue;
         rb = &cb->bindings.bindings[0][b->binding];
         kind = RHI_D3D11_CS(cb)->d3d_slot_kind[0][b->binding];
         if (b->kind == RHI_D3D_BIND_SAMPLER)
         {
            unsigned stock = (unsigned)(uintptr_t)rb->image.fp.sampler;
            if (kind != 1 || !stock || stock > StockSampler_Count)
               stock = 1;
            rhi_d3d11_set_sampler(cb, stage, b->slot, rhi_d3d11.d3d_samplers[stock - 1]);
         }
         else if (b->kind == RHI_D3D_BIND_TEX || b->kind == RHI_D3D_BIND_SUBPASS)
         {
            ID3D11ShaderResourceView *srv = NULL;
            if (kind == 2)
            {
               const BufferView *bv = (const BufferView *)(uintptr_t)rb->buffer_view;
               if (bv)
               {
                  srv = ((rhi_d3d11_view *)(uintptr_t)bv->view)->d3d_srv;
                  if (bv->info.buffer != RHI_D3D11_CS(cb)->d3d_told_buffer)
                     rhi_d3d11_reads(cb, bv->info.buffer, (unsigned)bv->info.offset,
                           (unsigned)(bv->info.offset + bv->info.range));
               }
            }
            else if (kind == 1 || kind == 3 || kind == 5)
            {
               const ImageView *view = (const ImageView *)(uintptr_t)rb->image.fp.imageView;
               unsigned w;
               if (view)
                  srv = kind == 5 ? rhi_d3d11_shadow(view) : RHI_D3D11_VIEW(view)->d3d_srv;
               for (w = 0; view && kind != 5 && w < num_written; w++)
                  if (written[w] == RHI_D3D11_VIEW(view)->d3d_image)
                  {
                     srv = rhi_d3d11_shadow(view);
                     RHI_D3D11_CS(cb)->d3d_self_view = view;
                  }
            }
            rhi_d3d11_set_srv(cb, stage, b->slot, srv);
            RHI_D3D11_CS(cb)->d3d_srvs[stage] |= 1u << b->slot;
         }
         else if (b->kind == RHI_D3D_BIND_UAV && stage == RHI_D3D_STAGE_CS)
         {
            ID3D11UnorderedAccessView *uav = NULL;
            if (kind == 4)
            {
               const Buffer *buffer = (const Buffer *)(uintptr_t)rb->buffer.buffer;
               if (buffer)
               {
                  uav = RHI_D3D11_BUFFER(buffer)->d3d_uav;
               }
            }
            else if (kind == 3 || kind == 1)
            {
               const ImageView *view = (const ImageView *)(uintptr_t)rb->image.fp.imageView;
               if (view)
                  uav = RHI_D3D11_VIEW(view)->d3d_uav;
            }
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, b->slot, 1, &uav, NULL);
            RHI_D3D11_CS(cb)->d3d_uavs |= 1u << b->slot;
         }
      }
   }
}

/* Inputs (and a dispatch's outputs) taken off the registers they were
 * left on: a texture still bound as an input cannot become an output,
 * and the other way round. */
static void rhi_d3d11_unbind(CommandBuffer *cb, int compute)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   unsigned first = compute ? RHI_D3D_STAGE_CS : RHI_D3D_STAGE_VS;
   unsigned last = compute ? RHI_D3D_STAGE_CS : RHI_D3D_STAGE_PS;
   unsigned stage, i;
   for (stage = first; stage <= last; stage++)
   {
      uint32_t m = RHI_D3D11_CS(cb)->d3d_srvs[stage];
      for (i = 0; m; i++, m >>= 1)
         if (m & 1)
            rhi_d3d11_set_srv(cb, stage, i, NULL);
      RHI_D3D11_CS(cb)->d3d_srvs[stage] = 0;
   }
   if (compute)
   {
      uint32_t m = RHI_D3D11_CS(cb)->d3d_uavs;
      ID3D11UnorderedAccessView *none = NULL;
      for (i = 0; m; i++, m >>= 1)
         if (m & 1)
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, i, 1, &none, NULL);
      RHI_D3D11_CS(cb)->d3d_uavs = 0;
   }
   RHI_D3D11_CS(cb)->d3d_tables_dirty = 1;
}

/* The constants and bindings of the current program's shaders. */
static void rhi_d3d11_bind(CommandBuffer *cb, int compute, const uint32_t *groups)
{
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)cb->current_program;
   unsigned i;
   const unsigned fslot = RHI_D3D11_CS(cb)->d3d_feedback_slot;
   const int subpass = !compute && fslot && RHI_D3D11_CS(cb)->d3d_feedback_view &&
      RHI_D3D11_CS(cb)->d3d_slot_kind[0][fslot - 1] == 5 &&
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
      /* (written per distinct set of values, not per draw) */
      if (!RHI_D3D11_CS(cb)->d3d_spec_set ||
            memcmp(spec, RHI_D3D11_CS(cb)->d3d_spec_last, sizeof(spec)))
      {
         memcpy(rhi_d3d11_constants(cb, RHI_D3D_SPEC_CB_SLOT, sizeof(spec)), spec, sizeof(spec));
         memcpy(RHI_D3D11_CS(cb)->d3d_spec_last, spec, sizeof(spec));
         RHI_D3D11_CS(cb)->d3d_spec_set = 1;
      }
   }
   if (p->d3d_reads_push && (!RHI_D3D11_CS(cb)->d3d_push_set ||
            memcmp(cb->bindings.push_constant_data, RHI_D3D11_CS(cb)->d3d_push_last,
               VULKAN_PUSH_CONSTANT_SIZE)))
   {
      memcpy(rhi_d3d11_constants(cb, RHI_D3D_PUSH_CB_SLOT, VULKAN_PUSH_CONSTANT_SIZE),
            cb->bindings.push_constant_data, VULKAN_PUSH_CONSTANT_SIZE);
      memcpy(RHI_D3D11_CS(cb)->d3d_push_last, cb->bindings.push_constant_data,
            VULKAN_PUSH_CONSTANT_SIZE);
      RHI_D3D11_CS(cb)->d3d_push_set = 1;
   }
   rhi_d3d11_unmap(cb);
   if (RHI_D3D11_CS(cb)->d3d_tables_dirty)
   {
      RHI_D3D11_CS(cb)->d3d_tables_dirty = 0;
      rhi_d3d11_bind_tables(cb, compute);
   }
   /* A feedback draw reads the attachment as it is before that draw: the
    * copy is made again each time. So is that of an image a dispatch
    * reads and writes. */
   if (subpass && !RHI_D3D11_CS(cb)->d3d_feedback_drawn)
      rhi_d3d11_shadow_copy(cb, RHI_D3D11_CS(cb)->d3d_feedback_view);
   if (compute && RHI_D3D11_CS(cb)->d3d_self_view)
      rhi_d3d11_self_copy(cb, RHI_D3D11_CS(cb)->d3d_self_view);
}

/* Whether the current program's draw reads the attachment it draws to. */
static int rhi_d3d11_feedback_reads(const CommandBuffer *cb)
{
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)cb->current_program;
   const unsigned fslot = RHI_D3D11_CS(cb)->d3d_feedback_slot;
   return p && fslot && RHI_D3D11_CS(cb)->d3d_feedback_view &&
      RHI_D3D11_CS(cb)->d3d_slot_kind[0][fslot - 1] == 5 &&
      ((p->d3d_srv_mask >> (fslot - 1)) & 1);
}

/* A multisampled attachment's copy for the feedback draw about to be
 * made. D3D11 copies a multisampled texture only whole; so the part the
 * draw can cover is drawn into the copy instead, sample for sample: the
 * copy becomes the target, one triangle over it inside the scissor runs
 * the renderer's copy program on the attachment, and the pass's targets
 * come back. The draw goes through the layer's own entry points, so what
 * the context has set stays what the layer believes it has set; the
 * renderer's state is put back as it was and marked to be looked at
 * again. False when it cannot be drawn: the whole image is then copied. */
static bool rhi_d3d11_feedback_draw_copy(CommandBuffer *cb)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   const ImageView *view = RHI_D3D11_CS(cb)->d3d_feedback_view;
   rhi_d3d11_image *img = RHI_D3D11_VIEW(view)->d3d_image;
   const ImageCreateInfo *ci = &view->info.image->create_info;
   const VkRect2D *fr = &RHI_D3D11_CS(cb)->d3d_feedback_rect;
   const ImageView *depth = RHI_D3D11_CS(cb)->d3d_depth;
   const unsigned num_color = RHI_D3D11_CS(cb)->d3d_num_color;
   ID3D11RenderTargetView *rtv[VULKAN_NUM_ATTACHMENTS];
   uint8_t kinds[sizeof(RHI_D3D11_CS(cb)->d3d_slot_kind)];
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
   ID3D11Buffer *vb_buffer = RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_vbuf;
   const UINT vb_offset = RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_offset;
   const UINT vb_stride = RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_stride;
   unsigned i;

   if (!rhi_d3d11.d3d_copy_program || !bh_get(&rhi_d3d11.d3d_copy_vb) ||
         !img->d3d_shadow || !img->d3d_shadow_rtv)
      return false;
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
   memcpy(kinds, RHI_D3D11_CS(cb)->d3d_slot_kind, sizeof(kinds));
   rhi_d3d11.d3d_in_copy = 1;
   rhi_d3d11_unbind(cb, 0);
   ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &img->d3d_shadow_rtv, NULL);
   RHI_D3D11_CS(cb)->d3d_depth = NULL;
   RHI_D3D11_CS(cb)->d3d_num_color = 1;
   RHI_D3D11_CS(cb)->d3d_cur_state = NULL;

   commandbuffer_set_program(cb, rhi_d3d11.d3d_copy_program);
   commandbuffer_set_quad_state(cb);
   commandbuffer_set_primitive_topology(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_texture_view_stock(cb, 0, 1, view, StockSampler_NearestClamp);
   push.inv_size[0] = push.inv_size[1] = 1.0f;
   push.size[0] = (int32_t)ci->width;
   push.size[1] = (int32_t)ci->height;
   commandbuffer_push_constants(cb, &push, 0, sizeof(push));
   commandbuffer_set_vertex_attrib(cb, 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0);
   commandbuffer_set_vertex_attrib(cb, 1, 0, VK_FORMAT_R32_SFLOAT, 16);
   commandbuffer_set_vertex_binding(cb, 0, bh_get(&rhi_d3d11.d3d_copy_vb), 0, 20,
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

   /* The attachment is a target again, and the renderer's state its own. */
   rhi_d3d11_unbind(cb, 0);
   for (i = 0; i < num_color; i++)
      rtv[i] = RHI_D3D11_VIEW(RHI_D3D11_CS(cb)->d3d_color[i])->d3d_rtv;
   ID3D11DeviceContext_OMSetRenderTargets(ctx, num_color, rtv,
         depth ? RHI_D3D11_VIEW(depth)->d3d_dsv : NULL);
   *cb = saved;
   RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_vbuf   = vb_buffer;
   RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_offset = vb_offset;
   RHI_D3D11_CS(cb)->d3d_vbv[0].d3d_stride = vb_stride;
   memcpy(RHI_D3D11_CS(cb)->d3d_slot_kind, kinds, sizeof(kinds));
   RHI_D3D11_CS(cb)->d3d_depth = depth;
   RHI_D3D11_CS(cb)->d3d_num_color = num_color;
   RHI_D3D11_CS(cb)->d3d_cur_state = NULL;
   RHI_D3D11_CS(cb)->d3d_cur_layout = NULL;
   RHI_D3D11_CS(cb)->d3d_tables_dirty = 1;
   cb->dirty = ~0u;
   cb->dirty_sets = ~0u;
   cb->dirty_vbos = ~0u;
   rhi_d3d11.d3d_in_copy = 0;
   return true;
}

static bool rhi_d3d11_flush_graphics(CommandBuffer *cb)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(cb);
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)cb->current_program;
   const State *st = &cb->static_state.state;
   const rhi_d3d11_state *state;
   ID3D11InputLayout *layout;
   unsigned i;
   if (!p || p->d3d_vs < 0)
      return false;
   rhi_d3d11_cut(cb);
   /* (before anything of this draw's is set: it sets its own) */
   RHI_D3D11_CS(cb)->d3d_feedback_drawn = !rhi_d3d11.d3d_in_copy && rhi_d3d11_feedback_reads(cb) &&
      (unsigned)RHI_D3D11_CS(cb)->d3d_feedback_view->info.image->create_info.samples > 1 &&
      rhi_d3d11_feedback_draw_copy(cb);
   /* (the tables are asked only when what they are keyed by changed) */
   state = RHI_D3D11_CS(cb)->d3d_cur_state;
   if (!state || (cb->dirty & COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT))
   {
      state = rhi_d3d11_state_of(cb);
      RHI_D3D11_CS(cb)->d3d_cur_state = state;
      if (!state)
         return false;
   }
   if (p != RHI_D3D11_CS(cb)->d3d_bound_program)
   {
      ID3D11DeviceContext_VSSetShader(ctx, (ID3D11VertexShader *)rhi_d3d11.d3d_shaders[p->d3d_vs], NULL, 0);
      ID3D11DeviceContext_PSSetShader(ctx, (ID3D11PixelShader *)rhi_d3d11.d3d_shaders[p->d3d_ps], NULL, 0);
      RHI_D3D11_CS(cb)->d3d_bound_program = p;
   }
   layout = RHI_D3D11_CS(cb)->d3d_cur_layout;
   if (cb->dirty & (COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT | COMMAND_BUFFER_DIRTY_PIPELINE_BIT))
   {
      layout = rhi_d3d11_layout_of(cb);
      RHI_D3D11_CS(cb)->d3d_cur_layout = layout;
   }
   if (layout != RHI_D3D11_CS(cb)->d3d_bound_layout)
   {
      ID3D11DeviceContext_IASetInputLayout(ctx, layout);
      RHI_D3D11_CS(cb)->d3d_bound_layout = layout;
   }
   {
      /* A colour factor of the constant alpha: D3D11's blend factor has
       * no such thing, so its RGB carries the alpha then. */
      float f[4];
      int ca = st->src_color_blend == VK_BLEND_FACTOR_CONSTANT_ALPHA ||
         st->src_color_blend == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA ||
         st->dst_color_blend == VK_BLEND_FACTOR_CONSTANT_ALPHA ||
         st->dst_color_blend == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
      memcpy(f, cb->potential_static_state.blend_constants, sizeof(f));
      if (ca)
         f[0] = f[1] = f[2] = f[3];
      if (state->d3d_blend != RHI_D3D11_CS(cb)->d3d_bound_blend ||
            memcmp(f, RHI_D3D11_CS(cb)->d3d_bound_factor, sizeof(f)))
      {
         ID3D11DeviceContext_OMSetBlendState(ctx, state->d3d_blend, f, 0xffffffffu);
         RHI_D3D11_CS(cb)->d3d_bound_blend = state->d3d_blend;
         memcpy(RHI_D3D11_CS(cb)->d3d_bound_factor, f, sizeof(f));
      }
   }
   if (state != RHI_D3D11_CS(cb)->d3d_bound_state)
   {
      ID3D11DeviceContext_RSSetState(ctx, state->d3d_raster);
      ID3D11DeviceContext_OMSetDepthStencilState(ctx, state->d3d_depth, 0);
      RHI_D3D11_CS(cb)->d3d_bound_state = state;
   }
   {
      /* Topology, viewport and scissor: set when they change. Most of a
       * frame's draws come one after another with the same ones. */
      D3D11_PRIMITIVE_TOPOLOGY topo;
      switch (st->topology)
      {
         case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:     topo = D3D11_PRIMITIVE_TOPOLOGY_POINTLIST; break;
         case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:      topo = D3D11_PRIMITIVE_TOPOLOGY_LINELIST; break;
         case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:     topo = D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP; break;
         case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; break;
         default:                                   topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST; break;
      }
      if ((unsigned)topo != RHI_D3D11_CS(cb)->d3d_bound_topology)
      {
         ID3D11DeviceContext_IASetPrimitiveTopology(ctx, topo);
         RHI_D3D11_CS(cb)->d3d_bound_topology = (unsigned)topo;
      }
      if (memcmp(&cb->viewport, &RHI_D3D11_CS(cb)->d3d_bound_viewport, sizeof(cb->viewport)))
      {
         D3D11_VIEWPORT vp;
         vp.TopLeftX = cb->viewport.x;
         vp.TopLeftY = cb->viewport.y;
         vp.Width = cb->viewport.width;
         vp.Height = cb->viewport.height;
         vp.MinDepth = cb->viewport.minDepth;
         vp.MaxDepth = cb->viewport.maxDepth;
         ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
         RHI_D3D11_CS(cb)->d3d_bound_viewport = cb->viewport;
      }
      if (memcmp(&cb->scissor, &RHI_D3D11_CS(cb)->d3d_bound_scissor, sizeof(cb->scissor)))
      {
         D3D11_RECT sc;
         sc.left = cb->scissor.offset.x;
         sc.top = cb->scissor.offset.y;
         sc.right = sc.left + (LONG)cb->scissor.extent.width;
         sc.bottom = sc.top + (LONG)cb->scissor.extent.height;
         ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &sc);
         RHI_D3D11_CS(cb)->d3d_bound_scissor = cb->scissor;
      }
   }
   /* (unmaps the vertex data: before the buffers are named) */
   rhi_d3d11_bind(cb, 0, NULL);
   for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
      if ((cb->dirty_vbos & (1u << i)) && RHI_D3D11_CS(cb)->d3d_vbv[i].d3d_vbuf)
         ID3D11DeviceContext_IASetVertexBuffers(ctx, i, 1, &RHI_D3D11_CS(cb)->d3d_vbv[i].d3d_vbuf,
               &RHI_D3D11_CS(cb)->d3d_vbv[i].d3d_stride, &RHI_D3D11_CS(cb)->d3d_vbv[i].d3d_offset);
   cb->dirty_vbos = 0;
   cb->dirty = 0;
   return true;
}

static void commandbuffer_draw(struct CommandBuffer *self, uint32_t vertex_count,
      uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance)
{
   if (!rhi_d3d11_flush_graphics(self))
      return;
   if (instance_count == 1 && !first_instance)
      ID3D11DeviceContext_Draw(RHI_D3D11_CTX(self), vertex_count, first_vertex);
   else
      ID3D11DeviceContext_DrawInstanced(RHI_D3D11_CTX(self), vertex_count, instance_count,
            first_vertex, first_instance);
}

static void commandbuffer_draw_indexed(struct CommandBuffer *self, uint32_t index_count,
      uint32_t first_index)
{
   if (!rhi_d3d11_flush_graphics(self))
      return;
   ID3D11DeviceContext_IASetIndexBuffer(RHI_D3D11_CTX(self), RHI_D3D11_SLOT(self)->d3d_ib,
         DXGI_FORMAT_R32_UINT, RHI_D3D11_CS(self)->d3d_index_offset);
   ID3D11DeviceContext_DrawIndexed(RHI_D3D11_CTX(self), index_count, first_index, 0);
}

static void commandbuffer_dispatch(struct CommandBuffer *self, uint32_t groups_x,
      uint32_t groups_y, uint32_t groups_z)
{
   const rhi_d3d11_program *p = (const rhi_d3d11_program *)self->current_program;
   uint32_t groups[3];
   if (!p || p->d3d_cs < 0)
      return;
   groups[0] = groups_x; groups[1] = groups_y; groups[2] = groups_z;
   rhi_d3d11_cut(self);
   ID3D11DeviceContext_CSSetShader(RHI_D3D11_CTX(self),
         (ID3D11ComputeShader *)rhi_d3d11.d3d_shaders[p->d3d_cs], NULL, 0);
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
   rhi_d3d11_bind(self, 1, groups);
   ID3D11DeviceContext_Dispatch(RHI_D3D11_CTX(self), groups_x, groups_y, groups_z);
   rhi_d3d11_unbind(self, 1);
}

/* ------------------------------------------------------------------ */
/* Render targets                                                     */

/* Part of a view cleared: ClearView (D3D11.1). Where the system has
 * none, the whole view is cleared and that is logged, once. */
static void rhi_d3d11_clear_rects(CommandBuffer *cb, ID3D11View *view, const float *color,
      const D3D11_RECT *rects, unsigned count)
{
   if (RHI_D3D11_SLOT(cb)->d3d_ctx1)
   {
      ID3D11DeviceContext1_ClearView(RHI_D3D11_SLOT(cb)->d3d_ctx1, view, color, rects, count);
      return;
   }
   if (!rhi_d3d11.d3d_clear_warned)
      LOGE("[D3D11] no ClearView on this system: a clear of part of an image clears all of it\n");
   rhi_d3d11.d3d_clear_warned = 1;
}

static void commandbuffer_begin_render_pass(struct CommandBuffer *self,
      const RenderPassInfo *info, VkSubpassContents contents)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(self);
   ID3D11RenderTargetView *rtv[VULKAN_NUM_ATTACHMENTS];
   ID3D11DepthStencilView *dsv = NULL;
   D3D11_RECT clear;
   VkRect2D area;
   unsigned i, w = 0, h = 0;
   int whole;
   (void)contents;
   rhi_d3d11_cut(self);
   RHI_D3D11_CS(self)->d3d_num_color = info->num_color_attachments;
   RHI_D3D11_CS(self)->d3d_depth = info->depth_stencil;
   RHI_D3D11_CS(self)->d3d_samples = 1;
   RHI_D3D11_CS(self)->d3d_cur_state = NULL;   /* (keyed by these two as well) */
   for (i = 0; i < info->num_color_attachments; i++)
   {
      const ImageView *v = info->color_attachments[i];
      const ImageCreateInfo *ci = &v->info.image->create_info;
      RHI_D3D11_CS(self)->d3d_color[i] = v;
      rtv[i] = RHI_D3D11_VIEW(v)->d3d_rtv;
      w = ci->width >> v->info.base_level;
      h = ci->height >> v->info.base_level;
      RHI_D3D11_CS(self)->d3d_samples = ci->samples ? (unsigned)ci->samples : 1;
   }
   if (info->depth_stencil)
   {
      const ImageCreateInfo *ci = &info->depth_stencil->info.image->create_info;
      dsv = RHI_D3D11_VIEW(info->depth_stencil)->d3d_dsv;
      if (!w)
      {
         w = ci->width;
         h = ci->height;
         RHI_D3D11_CS(self)->d3d_samples = ci->samples ? (unsigned)ci->samples : 1;
      }
   }
   ID3D11DeviceContext_OMSetRenderTargets(ctx, info->num_color_attachments, rtv, dsv);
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
   whole = !area.offset.x && !area.offset.y && area.extent.width == w && area.extent.height == h;
   if (area.extent.width && area.extent.height)
   {
      for (i = 0; i < info->num_color_attachments; i++)
         if (info->clear_attachments & (1u << i))
         {
            if (whole)
               ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[i], info->clear_color[i].float32);
            else
               rhi_d3d11_clear_rects(self, (ID3D11View *)rtv[i], info->clear_color[i].float32, &clear, 1);
         }
      if (dsv && (info->op_flags & RENDER_PASS_OP_CLEAR_DEPTH_STENCIL_BIT))
      {
         float depth[4];
         depth[0] = info->clear_depth_stencil.depth;
         depth[1] = depth[2] = depth[3] = 0.0f;
         if (whole)
            ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, depth[0], 0);
         else
            rhi_d3d11_clear_rects(self, (ID3D11View *)dsv, depth, &clear, 1);
      }
   }
   self->viewport.x = 0.0f;
   self->viewport.y = 0.0f;
   self->viewport.width = (float)w;
   self->viewport.height = (float)h;
   self->viewport.minDepth = 0.0f;
   self->viewport.maxDepth = 1.0f;
   self->scissor = area;
   self->current_subpass = 0;
   RHI_D3D11_CS(self)->d3d_in_pass = 1;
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
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
}

/* The targets come off the output, and the pass's inputs off their
 * registers: what was drawn can be read, what was read can be drawn to. */
static void commandbuffer_end_render_pass(struct CommandBuffer *self)
{
   ID3D11DeviceContext_OMSetRenderTargets(RHI_D3D11_CTX(self), 0, NULL, NULL);
   rhi_d3d11_unbind(self, 0);
   RHI_D3D11_CS(self)->d3d_in_pass = 0;
   RHI_D3D11_CS(self)->d3d_num_color = 0;
   RHI_D3D11_CS(self)->d3d_depth = NULL;
   self->framebuffer = NULL;
   self->actual_render_pass = NULL;
   commandbuffer_begin_compute(self);
}

/* (the device layer's ClearView is asked for as it opens) */
static bool device_can_clear_depth_rects(void)
{
   return rhi_d3d11.d3d_slots[0].d3d_ctx1 != NULL;
}

static void commandbuffer_clear_depth_rects(struct CommandBuffer *self, VkFormat format,
      float depth, unsigned count, const VkRect2D *rects)
{
   D3D11_RECT r[8];
   float value[4];
   unsigned i;
   (void)format;
   if (!RHI_D3D11_CS(self)->d3d_depth || !RHI_D3D11_SLOT(self)->d3d_ctx1)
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
   value[0] = depth;
   value[1] = value[2] = value[3] = 0.0f;
   rhi_d3d11_cut(self);
   ID3D11DeviceContext1_ClearView(RHI_D3D11_SLOT(self)->d3d_ctx1,
         (ID3D11View *)RHI_D3D11_VIEW(RHI_D3D11_CS(self)->d3d_depth)->d3d_dsv, value, r, count);
}

/* ------------------------------------------------------------------ */
/* Barriers: D3D11 has no resource states. What Vulkan's barriers stand
 * for here (an output must come off before it is read) is done where a
 * pass or a dispatch ends. */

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
   rhi_d3d11_buffer *d = RHI_D3D11_BUFFER(dst), *s = RHI_D3D11_BUFFER(src);
   D3D11_BOX box;
   if (!d->d3d_buffer || !s->d3d_buffer)
   {
      /* (the shared renderer copies no buffer that is memory only) */
      LOGE("[D3D11] copy between buffers the GPU has no part in\n");
      return;
   }
   rhi_d3d11_cut(self);
   rhi_d3d11_reads(self, src, (unsigned)src_offset, (unsigned)(src_offset + size));
   box.left = (UINT)src_offset;
   box.right = (UINT)(src_offset + size);
   box.top = box.front = 0;
   box.bottom = box.back = 1;
   ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(self), (ID3D11Resource *)d->d3d_buffer,
         0, (UINT)dst_offset, 0, 0, (ID3D11Resource *)s->d3d_buffer, 0, &box);
}

static void commandbuffer_copy_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   D3D11_BOX box;
   box.left = (UINT)src_offset->x;
   box.top = (UINT)src_offset->y;
   box.front = (UINT)src_offset->z;
   box.right = box.left + extent->width;
   box.bottom = box.top + extent->height;
   box.back = box.front + extent->depth;
   rhi_d3d11_cut(self);
   ID3D11DeviceContext_CopySubresourceRegion(RHI_D3D11_CTX(self), RHI_D3D11_IMAGE(dst)->d3d_resource,
         0, (UINT)dst_offset->x, (UINT)dst_offset->y, (UINT)dst_offset->z,
         RHI_D3D11_IMAGE(src)->d3d_resource, 0, &box);
}

/* A staging texture for a readback of that many texels: one no pending
 * readback uses, or a new one, kept. */
static rhi_d3d11_staging *rhi_d3d11_staging_for(DXGI_FORMAT format, unsigned w, unsigned h)
{
   D3D11_TEXTURE2D_DESC desc;
   rhi_d3d11_staging *best = NULL, *spare = NULL;
   unsigned i;
   for (i = 0; i < RHI_D3D11_STAGING; i++)
   {
      rhi_d3d11_staging *s = &rhi_d3d11.d3d_staging[i];
      if (s->d3d_busy)
         continue;
      if (!s->d3d_tex)
      {
         if (!spare)
            spare = s;
         continue;
      }
      if (s->d3d_format == format && s->d3d_w >= w && s->d3d_h >= h &&
            (!best || s->d3d_w * s->d3d_h < best->d3d_w * best->d3d_h))
         best = s;
   }
   if (best)
      return best;
   if (!spare)
   {
      /* (all sixteen are other sizes: the first idle one makes way) */
      for (i = 0; i < RHI_D3D11_STAGING && !spare; i++)
         if (!rhi_d3d11.d3d_staging[i].d3d_busy)
            spare = &rhi_d3d11.d3d_staging[i];
      if (!spare)
         return NULL;
      ID3D11Texture2D_Release(spare->d3d_tex);
      spare->d3d_tex = NULL;
   }
   memset(&desc, 0, sizeof(desc));
   desc.Width = (w + 255) & ~255u;
   desc.Height = (h + 255) & ~255u;
   desc.MipLevels = desc.ArraySize = 1;
   desc.Format = format;
   desc.SampleDesc.Count = 1;
   desc.Usage = D3D11_USAGE_STAGING;
   desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   if (FAILED(ID3D11Device_CreateTexture2D(rhi_d3d11.d3d_device, &desc, NULL, &spare->d3d_tex)))
   {
      spare->d3d_tex = NULL;
      return NULL;
   }
   spare->d3d_format = format;
   spare->d3d_w = desc.Width;
   spare->d3d_h = desc.Height;
   return spare;
}

/* D3D11 copies a texture only to a texture: the texels go to a staging
 * texture at the submit, once the commands recorded up to here have run
 * (rhi_d3d11_cut), and from it into the host buffer, rows packed as
 * Vulkan packs them, when the renderer waits for the readback
 * (fence_wait). */
static void commandbuffer_copy_image_to_buffer(struct CommandBuffer *self, const Buffer *dst,
      const Image *src, VkDeviceSize buffer_offset, const VkOffset3D *offset,
      const VkExtent3D *extent, unsigned row_length, unsigned slice_height,
      const VkImageSubresourceLayers *subresource)
{
   rhi_d3d11_image *img = RHI_D3D11_IMAGE(src);
   unsigned texel = tfl_format_block_size(src->create_info.format);
   DXGI_FORMAT format = img->d3d_format;
   rhi_d3d11_staging *s;
   rhi_d3d11_readback *rb = NULL;
   D3D11_BOX box;
   unsigned i;
   (void)slice_height;
   if (!dst->alloc.host_base)
      return;
   if (format == DXGI_FORMAT_D32_FLOAT)
      format = DXGI_FORMAT_R32_TYPELESS;
   for (i = 0; i < RHI_D3D11_READBACKS && !rb; i++)
      if (!rhi_d3d11.d3d_readbacks[i].d3d_stage)
         rb = &rhi_d3d11.d3d_readbacks[i];
   s = rb ? rhi_d3d11_staging_for(format, extent->width, extent->height) : NULL;
   if (!s)
   {
      LOGE("[D3D11] no room for a readback\n");
      return;
   }
   box.left = (UINT)offset->x;
   box.top = (UINT)offset->y;
   box.front = 0;
   box.right = box.left + extent->width;
   box.bottom = box.top + extent->height;
   box.back = 1;
   s->d3d_busy = 1;
   buffer_add_reference((Buffer *)dst);
   ID3D11Resource_AddRef(img->d3d_resource);
   rb->d3d_from = s;
   rb->d3d_source = img->d3d_resource;
   rb->d3d_level = subresource ? subresource->mipLevel : 0;
   rb->d3d_box = box;
   rb->d3d_part = (uint8_t)RHI_D3D11_CS(self)->d3d_num_parts;
   RHI_D3D11_CS(self)->d3d_read_back = 1;
   rb->d3d_to = (Buffer *)dst;
   rb->d3d_offset = (unsigned)buffer_offset;
   rb->d3d_packed = (row_length ? row_length : extent->width) * texel;
   rb->d3d_row_bytes = extent->width * texel;
   rb->d3d_rows = extent->height;
   rb->d3d_list = (uint8_t)RHI_D3D11_INDEX(self);
   rb->d3d_stage = 1;
}

/* A render target view of one level of a single-sampled colour
 * attachment image, made at its first use and kept with the image. */
static ID3D11RenderTargetView *rhi_d3d11_level_rtv(const Image *image, unsigned level)
{
   rhi_d3d11_image *img = RHI_D3D11_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   if (level >= RHI_D3D11_BLIT_LEVELS || level >= ci->levels || (unsigned)ci->samples > 1 ||
         !(ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || ci->type == VK_IMAGE_TYPE_3D)
      return NULL;
   if (!img->d3d_level_rtv[level])
   {
      D3D11_RENDER_TARGET_VIEW_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.Format = img->d3d_format;
      desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
      desc.Texture2D.MipSlice = level;
      if (FAILED(ID3D11Device_CreateRenderTargetView(rhi_d3d11.d3d_device, img->d3d_resource,
                  &desc, &img->d3d_level_rtv[level])))
         img->d3d_level_rtv[level] = NULL;
   }
   return img->d3d_level_rtv[level];
}

static void commandbuffer_clear_image(struct CommandBuffer *self, const Image *image,
      const VkClearValue *value)
{
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(self);
   rhi_d3d11_view *v = RHI_D3D11_VIEW(image->view.data);
   rhi_d3d11_cut(self);
   if (v->d3d_rtv)
   {
      const unsigned levels = image->create_info.levels;
      unsigned level;
      ID3D11DeviceContext_ClearRenderTargetView(ctx, v->d3d_rtv, value->color.float32);
      /* (every level, as Vulkan's clear) */
      for (level = 1; level < levels && level < RHI_D3D11_BLIT_LEVELS; level++)
      {
         ID3D11RenderTargetView *rtv = rhi_d3d11_level_rtv(image, level);
         if (rtv)
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, value->color.float32);
      }
   }
   else if (v->d3d_dsv)
      ID3D11DeviceContext_ClearDepthStencilView(ctx, v->d3d_dsv, D3D11_CLEAR_DEPTH,
            value->depthStencil.depth, 0);
   else if (v->d3d_uav)
   {
      if (rhi_d3d11_is_uint(RHI_D3D11_IMAGE(image)->d3d_format))
         ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, v->d3d_uav, value->color.uint32);
      else
         ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, v->d3d_uav, value->color.float32);
   }
}

static void commandbuffer_resolve_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   (void)dst_offset; (void)src_offset; (void)extent;
   rhi_d3d11_cut(self);
   ID3D11DeviceContext_ResolveSubresource(RHI_D3D11_CTX(self), RHI_D3D11_IMAGE(dst)->d3d_resource,
         0, RHI_D3D11_IMAGE(src)->d3d_resource, 0, RHI_D3D11_IMAGE(dst)->d3d_format);
}

/* D3D11 has no scaled copy between textures: one triangle is drawn over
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
   ID3D11DeviceContext *ctx = RHI_D3D11_CTX(self);
   const ImageCreateInfo *sci = &src->create_info;
   const float src_w = (float)(sci->width >> src_level ? sci->width >> src_level : 1);
   const float src_h = (float)(sci->height >> src_level ? sci->height >> src_level : 1);
   const ImageView *color0 = RHI_D3D11_CS(self)->d3d_color[0];
   const ImageView *depth = RHI_D3D11_CS(self)->d3d_depth;
   const unsigned num_color = RHI_D3D11_CS(self)->d3d_num_color;
   const unsigned samples = RHI_D3D11_CS(self)->d3d_samples;
   ID3D11Buffer *vb_buffer = RHI_D3D11_CS(self)->d3d_vbv[0].d3d_vbuf;
   const UINT vb_offset = RHI_D3D11_CS(self)->d3d_vbv[0].d3d_offset;
   const UINT vb_stride = RHI_D3D11_CS(self)->d3d_vbv[0].d3d_stride;
   uint8_t kinds[sizeof(RHI_D3D11_CS(self)->d3d_slot_kind)];
   ID3D11RenderTargetView *rtv;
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

   if (!rhi_d3d11.d3d_blit_program || !bh_get(&rhi_d3d11.d3d_copy_vb) ||
         RHI_D3D11_CS(self)->d3d_in_pass || !dst->view.data ||
         !(rtv = rhi_d3d11_level_rtv(dst, dst_level)))
   {
      if (!rhi_d3d11.d3d_blit_warned)
         LOGE("[D3D11] an image blit could not be drawn\n");
      rhi_d3d11.d3d_blit_warned = 1;
      return;
   }
   if (dst_extent->x <= 0 || dst_extent->y <= 0)
      return;

   saved = *self;
   memcpy(kinds, RHI_D3D11_CS(self)->d3d_slot_kind, sizeof(kinds));
   rhi_d3d11.d3d_in_copy = 1;
   rhi_d3d11_cut(self);
   rhi_d3d11_unbind(self, 0);
   ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
   RHI_D3D11_CS(self)->d3d_color[0]  = dst->view.data;
   RHI_D3D11_CS(self)->d3d_num_color = 1;
   RHI_D3D11_CS(self)->d3d_depth     = NULL;
   RHI_D3D11_CS(self)->d3d_samples   = 1;
   RHI_D3D11_CS(self)->d3d_cur_state = NULL;

   commandbuffer_set_program(self, rhi_d3d11.d3d_blit_program);
   commandbuffer_set_quad_state(self);
   commandbuffer_set_primitive_topology(self, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_texture_view_stock(self, 0, 0, src->view.data,
         filter == VK_FILTER_LINEAR ? StockSampler_LinearClamp : StockSampler_NearestClamp);
   push.offset[0] = (float)src_offset0->x / src_w;
   push.offset[1] = (float)src_offset0->y / src_h;
   push.extent[0] = (float)src_extent->x / src_w;
   push.extent[1] = (float)src_extent->y / src_h;
   push.lod       = (float)src_level;
   commandbuffer_push_constants(self, &push, 0, sizeof(push));
   commandbuffer_set_vertex_attrib(self, 0, 0, VK_FORMAT_R32G32_SFLOAT, 0);
   commandbuffer_set_vertex_binding(self, 0, bh_get(&rhi_d3d11.d3d_copy_vb), 0, 20,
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

   /* (nothing is a target between passes, and the source no input) */
   rhi_d3d11_unbind(self, 0);
   ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
   *self = saved;
   RHI_D3D11_CS(self)->d3d_vbv[0].d3d_vbuf   = vb_buffer;
   RHI_D3D11_CS(self)->d3d_vbv[0].d3d_offset = vb_offset;
   RHI_D3D11_CS(self)->d3d_vbv[0].d3d_stride = vb_stride;
   memcpy(RHI_D3D11_CS(self)->d3d_slot_kind, kinds, sizeof(kinds));
   RHI_D3D11_CS(self)->d3d_color[0]  = color0;
   RHI_D3D11_CS(self)->d3d_num_color = num_color;
   RHI_D3D11_CS(self)->d3d_depth     = depth;
   RHI_D3D11_CS(self)->d3d_samples   = samples;
   RHI_D3D11_CS(self)->d3d_cur_state  = NULL;
   RHI_D3D11_CS(self)->d3d_cur_layout = NULL;
   RHI_D3D11_CS(self)->d3d_tables_dirty = 1;
   self->dirty = ~0u;
   self->dirty_sets = ~0u;
   self->dirty_vbos = ~0u;
   rhi_d3d11.d3d_in_copy = 0;
}

/* ------------------------------------------------------------------ */
/* What the shared declarations name of Vulkan's own plumbing (memory
 * allocator, descriptor set allocators, pipeline layouts, render pass
 * and framebuffer objects, semaphores): nothing stands behind these on
 * D3D11. */

static bool alloc_allocate(struct Allocator *self, uint32_t size, uint32_t alignment, AllocationTiling tiling, struct DeviceAllocation *alloc)
{
   (void)self; (void)size; (void)alignment; (void)tiling; (void)alloc;
   return false;
}
static void alloc_fini(struct Allocator *self) { (void)self; }
static void da_heap_garbage_collect(struct DeviceAllocatorHeap *self, VkDevice device)
{
   (void)self; (void)device;
}
static void descriptor_set_allocator_fini(struct DescriptorSetAllocator *self) { (void)self; }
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
static void deviceallocation_free_immediate(struct DeviceAllocation *self) { (void)self; }
static struct Framebuffer *framebuffer_allocator_request_framebuffer(struct FramebufferAllocator *self, const RenderPassInfo *info)
{
   (void)self; (void)info;
   return NULL;
}
static void framebuffer_fini(struct Framebuffer *self) { (void)self; }
static void framebuffer_init(struct Framebuffer *self, Device *device, const RenderPass *rp, const RenderPassInfo *info)
{
   (void)self; (void)device; (void)rp; (void)info;
}
static void per_frame_fini(struct PerFrame *self) { (void)self; }
static void pipeline_layout_fini(struct PipelineLayout *self) { (void)self; }
static void pipeline_layout_init(struct PipelineLayout *self, Hash hash, Device *device, const CombinedResourceLayout *layout)
{
   (void)self; (void)hash; (void)device; (void)layout;
}
static void program_fini(struct Program *self) { (void)self; }
static void program_init_compute(struct Program *self, Device *device, Shader *compute)
{
   (void)self; (void)device; (void)compute;
}
static void program_init_graphics(struct Program *self, Device *device, Shader *vertex, Shader *fragment)
{
   (void)self; (void)device; (void)vertex; (void)fragment;
}
static void render_pass_fini(struct RenderPass *self) { (void)self; }
static void render_pass_init(struct RenderPass *self, Hash hash, Device *device, const RenderPassInfo *info)
{
   (void)self; (void)hash; (void)device; (void)info;
}
static void sampler_release_reference(struct Sampler *self) { (void)self; }
static void semaphoreholder_release_reference(struct SemaphoreHolder *self) { (void)self; }
static void semaphoremanager_recycle(struct SemaphoreManager *self, VkSemaphore semaphore)
{
   (void)self; (void)semaphore;
}
static void shader_fini(struct Shader *self) { (void)self; }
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
      if (ih_get(&rhi_d3d11.d3d_transient[i].d3d_handle) &&
            rhi_d3d11.d3d_transient[i].d3d_w == width &&
            rhi_d3d11.d3d_transient[i].d3d_h == height &&
            rhi_d3d11.d3d_transient[i].d3d_vkformat == format &&
            rhi_d3d11.d3d_transient[i].d3d_index == index &&
            rhi_d3d11.d3d_transient[i].d3d_samples == samples)
         return image_get_view(ih_get(&rhi_d3d11.d3d_transient[i].d3d_handle));
      if (slot == 8 && !ih_get(&rhi_d3d11.d3d_transient[i].d3d_handle))
         slot = i;
   }
   if (slot == 8)
   {
      slot = index & 7;
      ih_reset(&rhi_d3d11.d3d_transient[slot].d3d_handle);
   }
   info = image_create_info_render_target(width, height, format);
   info.domain = ImageDomain_Transient;
   info.samples = (VkSampleCountFlagBits)samples;
   rhi_d3d11.d3d_transient[slot].d3d_handle = device_create_image(self->device, &info, NULL);
   rhi_d3d11.d3d_transient[slot].d3d_w = width;
   rhi_d3d11.d3d_transient[slot].d3d_h = height;
   rhi_d3d11.d3d_transient[slot].d3d_vkformat = format;
   rhi_d3d11.d3d_transient[slot].d3d_index = index;
   rhi_d3d11.d3d_transient[slot].d3d_samples = samples;
   if (!ih_get(&rhi_d3d11.d3d_transient[slot].d3d_handle))
      return NULL;
   return image_get_view(ih_get(&rhi_d3d11.d3d_transient[slot].d3d_handle));
}

/* ------------------------------------------------------------------ */
/* The device                                                         */

static void rhi_d3d11_device_close(Device *self);

/* Everything the layer keeps is made here, on the frontend's device:
 * the command lists and their dynamic buffers, the samplers. The
 * constant buffers are as large as the largest block any shader
 * declares at their register. */
static bool rhi_d3d11_device_open(Device *self, ID3D11Device *device, ID3D11DeviceContext *immediate)
{
   static uint32_t rhi_d3d11_spirv_base[1];
   unsigned i, j;
   memset(&rhi_d3d11, 0, sizeof(rhi_d3d11));
   memset(self, 0, sizeof(*self));
   rhi_d3d11.d3d_device = device;
   rhi_d3d11.d3d_immediate = immediate;
   rhi_d3d11.d3d_owner = self;
   vk_spirv_words = rhi_d3d11_spirv_base;
   object_pool_raw_init(&self->handle_pool.buffers, sizeof(Buffer));
   object_pool_raw_init(&self->handle_pool.images, sizeof(Image));
   object_pool_raw_init(&self->handle_pool.image_views, sizeof(ImageView));
   object_pool_raw_init(&self->handle_pool.buffer_views, sizeof(BufferView));
   object_pool_raw_init(&self->handle_pool.fences, sizeof(FenceHolder));
   self->transient_allocator.device = self;
   /* What the shared renderer sizes itself by. One sample per pixel: the
    * shaders that resolve multisampled VRAM have no D3D form yet. */
   self->gpu_props.limits.maxFramebufferWidth          = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxFramebufferHeight         = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[0]     = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[1]     = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxImageDimension2D          = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
   self->gpu_props.limits.maxTexelBufferElements       = 1u << 27;
   /* (what a format takes is asked per format: device_get_image_format_properties) */
   self->gpu_props.limits.framebufferColorSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
   self->gpu_props.limits.framebufferDepthSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
   self->ext.enabled_features.sampleRateShading        = VK_TRUE;
   self->ext.enabled_features.independentBlend         = VK_TRUE;
   self->ext.enabled_features.fragmentStoresAndAtomics = VK_TRUE;
   rhi_d3d11.d3d_dxbc = (uint8_t *)malloc(RHI_D3D_DXBC_PACK_BYTES);
   if (!rhi_d3d11.d3d_dxbc || rzstd_decode(rhi_d3d11.d3d_dxbc, RHI_D3D_DXBC_PACK_BYTES,
            rhi_d3d_dxbc_pack, sizeof(rhi_d3d_dxbc_pack), NULL) != (int)RZSTD_PROCESS_END)
      goto fail;
   for (i = 0; i < RHI_D3D_NUM_SHADERS; i++)
      for (j = 0; j < RHI_D3D11_CB_SLOTS; j++)
         if ((unsigned)rhi_d3d_shader_infos[i].cb_rows[j] * 16 > rhi_d3d11.d3d_cb_bytes[j])
            rhi_d3d11.d3d_cb_bytes[j] = (unsigned)rhi_d3d_shader_infos[i].cb_rows[j] * 16;
   if (rhi_d3d11.d3d_cb_bytes[RHI_D3D_SPEC_CB_SLOT] < RHI_D3D_SPEC_CB_BYTES)
      rhi_d3d11.d3d_cb_bytes[RHI_D3D_SPEC_CB_SLOT] = RHI_D3D_SPEC_CB_BYTES;
   if (rhi_d3d11.d3d_cb_bytes[RHI_D3D_PUSH_CB_SLOT] < VULKAN_PUSH_CONSTANT_SIZE)
      rhi_d3d11.d3d_cb_bytes[RHI_D3D_PUSH_CB_SLOT] = VULKAN_PUSH_CONSTANT_SIZE;
   for (i = 0; i < StockSampler_Count; i++)
   {
      D3D11_SAMPLER_DESC s;
      rhi_d3d11_sampler_desc(i, &s);
      if (FAILED(ID3D11Device_CreateSamplerState(device, &s, &rhi_d3d11.d3d_samplers[i])))
         goto fail;
   }
   for (i = 0; i < RHI_D3D11_LISTS; i++)
   {
      if (FAILED(ID3D11Device_CreateDeferredContext(device, 0, &rhi_d3d11.d3d_slots[i].d3d_ctx)))
         goto fail;
      if (FAILED(ID3D11DeviceContext_QueryInterface(rhi_d3d11.d3d_slots[i].d3d_ctx,
                  &rhi_d3d11_iid_context1, (void **)&rhi_d3d11.d3d_slots[i].d3d_ctx1)))
         rhi_d3d11.d3d_slots[i].d3d_ctx1 = NULL;
      for (j = 0; j < RHI_D3D11_CB_SLOTS; j++)
      {
         if (!rhi_d3d11.d3d_cb_bytes[j])
            continue;
         rhi_d3d11.d3d_slots[i].d3d_cb[j] =
            rhi_d3d11_dynamic(rhi_d3d11.d3d_cb_bytes[j], D3D11_BIND_CONSTANT_BUFFER);
         rhi_d3d11.d3d_slots[i].d3d_cb_bytes[j] = rhi_d3d11.d3d_cb_bytes[j];
         if (!rhi_d3d11.d3d_slots[i].d3d_cb[j])
            goto fail;
      }
      rhi_d3d11.d3d_slots[i].d3d_vb = rhi_d3d11_dynamic(RHI_D3D11_VERTEX_BYTES, D3D11_BIND_VERTEX_BUFFER);
      rhi_d3d11.d3d_slots[i].d3d_ib = rhi_d3d11_dynamic(RHI_D3D11_INDEX_BYTES, D3D11_BIND_INDEX_BUFFER);
      rhi_d3d11.d3d_slots[i].d3d_vb_bytes = RHI_D3D11_VERTEX_BYTES;
      rhi_d3d11.d3d_slots[i].d3d_ib_bytes = RHI_D3D11_INDEX_BYTES;
      if (!rhi_d3d11.d3d_slots[i].d3d_vb || !rhi_d3d11.d3d_slots[i].d3d_ib)
         goto fail;
   }
   rhi_d3d11_cache_load();
   return true;
fail:
   LOGE("[D3D11] device layer failed to start\n");
   rhi_d3d11_device_close(self);
   return false;
}

static void rhi_d3d11_device_close(Device *self)
{
   unsigned i, j;
   (void)self;
   for (i = 0; i < RHI_D3D11_READBACKS; i++)
      if (rhi_d3d11.d3d_readbacks[i].d3d_stage)
      {
         if (rhi_d3d11.d3d_readbacks[i].d3d_source)
            ID3D11Resource_Release(rhi_d3d11.d3d_readbacks[i].d3d_source);
         buffer_release_reference(rhi_d3d11.d3d_readbacks[i].d3d_to);
      }
   for (i = 0; i < 8; i++)
      ih_reset(&rhi_d3d11.d3d_transient[i].d3d_handle);
   bh_reset(&rhi_d3d11.d3d_copy_vb);
   rhi_d3d11.d3d_copy_program = NULL;
   rhi_d3d11.d3d_blit_program = NULL;
   while (rhi_d3d11.d3d_programs)
   {
      rhi_d3d11_program *p = rhi_d3d11.d3d_programs;
      rhi_d3d11.d3d_programs = p->d3d_next_program;
      free(p);
   }
   for (i = 0; i < RHI_D3D_NUM_SHADERS; i++)
      if (rhi_d3d11.d3d_shaders[i])
         IUnknown_Release(rhi_d3d11.d3d_shaders[i]);
   if (rhi_d3d11.d3d_device)
      rhi_d3d11_cache_save();
   for (i = 0; i < RHI_D3D11_STATE_SLOTS; i++)
      if (rhi_d3d11.d3d_states[i].d3d_key)
      {
         ID3D11BlendState_Release(rhi_d3d11.d3d_states[i].d3d_blend);
         ID3D11RasterizerState_Release(rhi_d3d11.d3d_states[i].d3d_raster);
         ID3D11DepthStencilState_Release(rhi_d3d11.d3d_states[i].d3d_depth);
      }
   for (i = 0; i < RHI_D3D11_LAYOUT_SLOTS; i++)
      if (rhi_d3d11.d3d_layouts[i].d3d_layout)
         ID3D11InputLayout_Release(rhi_d3d11.d3d_layouts[i].d3d_layout);
   for (i = 0; i < RHI_D3D11_STAGING; i++)
      if (rhi_d3d11.d3d_staging[i].d3d_tex)
         ID3D11Texture2D_Release(rhi_d3d11.d3d_staging[i].d3d_tex);
   for (i = 0; i < StockSampler_Count; i++)
      if (rhi_d3d11.d3d_samplers[i])
         ID3D11SamplerState_Release(rhi_d3d11.d3d_samplers[i]);
   for (i = 0; i < RHI_D3D11_LISTS; i++)
   {
      for (j = 0; j < RHI_D3D11_CB_SLOTS; j++)
         if (rhi_d3d11.d3d_slots[i].d3d_cb[j])
            ID3D11Buffer_Release(rhi_d3d11.d3d_slots[i].d3d_cb[j]);
      if (rhi_d3d11.d3d_slots[i].d3d_vb) ID3D11Buffer_Release(rhi_d3d11.d3d_slots[i].d3d_vb);
      if (rhi_d3d11.d3d_slots[i].d3d_ib) ID3D11Buffer_Release(rhi_d3d11.d3d_slots[i].d3d_ib);
      if (rhi_d3d11.d3d_slots[i].d3d_ctx1) ID3D11DeviceContext1_Release(rhi_d3d11.d3d_slots[i].d3d_ctx1);
      if (rhi_d3d11.d3d_slots[i].d3d_ctx) ID3D11DeviceContext_Release(rhi_d3d11.d3d_slots[i].d3d_ctx);
   }
   free(rhi_d3d11.d3d_dxbc);
   memset(&rhi_d3d11, 0, sizeof(rhi_d3d11));
}

/* ------------------------------------------------------------------ */
/* The libretro glue                                                  */

/* (tools/d3dhost/dev_test11.c takes the device layer alone) */
#ifndef RHI_D3D11_DEVICE_ONLY

/* The glue of rhi_lib_vulkan.c talks to the frontend through Vulkan's
 * hw render interface: the sync index, the wait for it, the frame's
 * image. Version 2 of D3D11's interface has the same three, so the glue
 * is given them under the names it uses. Version 1 has one frame and no
 * turn-taking: the core then has the immediate context for as long as
 * the frontend runs it on its own thread, and the frame is the view left
 * at pixel shader register 0. */
#include <libretro_d3d11.h>

static const struct retro_hw_render_interface_d3d11 *rhi_d3d11_frontend;
static int rhi_d3d11_frontend_v2;
static struct retro_hw_render_interface_vulkan rhi_d3d11_shim;
static const rhi_d3d11_image *rhi_d3d11_frame_image;
static const rhi_d3d11_view *rhi_d3d11_frame_view;

static void rhi_d3d11_shim_nop(void *handle) { (void)handle; }
static unsigned rhi_d3d11_shim_index(void *handle) { (void)handle; return 0; }
static unsigned rhi_d3d11_shim_mask(void *handle) { (void)handle; return 1; }

/* The frame is named before the commands that draw it are submitted
 * (Vulkan's set_image only names an image): it is handed over in
 * rhi_external_frame_submitted(), once they are in the queue. */
static void rhi_d3d11_shim_set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
   (void)handle; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
   rhi_d3d11_frame_image = (const rhi_d3d11_image *)(uintptr_t)image->create_info.image;
   rhi_d3d11_frame_view  = (const rhi_d3d11_view *)(uintptr_t)image->image_view;
}

/* D3D11 has one context and runs what it is given in order: the frame's
 * commands are ahead of whatever the frontend issues to read it. No
 * fence, no state to leave the texture in. */
static void rhi_external_frame_submitted(void)
{
   const rhi_d3d11_image *img = rhi_d3d11_frame_image;
   if (!img)
      return;
   rhi_d3d11_frame_image = NULL;
   rhi_d3d11_take();
   if (rhi_d3d11_frontend_v2)
      rhi_d3d11_frontend->set_texture(rhi_d3d11_frontend->handle,
            (ID3D11Texture2D *)img->d3d_resource);
   else
   {
      ID3D11ShaderResourceView *srv = rhi_d3d11_frame_view ? rhi_d3d11_frame_view->d3d_srv : NULL;
      ID3D11DeviceContext_PSSetShaderResources(rhi_d3d11.d3d_immediate, 0, 1, &srv);
   }
   rhi_d3d11_give();
}

static bool rhi_d3d11_get_interface(retro_environment_t cb,
      const struct retro_hw_render_interface_vulkan **out)
{
   const struct retro_hw_render_interface_d3d11 *d3d = NULL;
   *out = NULL;
   if (!cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&d3d) || !d3d)
      return false;
   if (d3d->interface_type != RETRO_HW_RENDER_INTERFACE_D3D11 || !d3d->device || !d3d->context)
      return false;
   if (ID3D11Device_GetFeatureLevel(d3d->device) < D3D_FEATURE_LEVEL_11_0)
   {
      LOGE("[D3D11] the device is below feature level 11_0 (compute shaders are needed)\n");
      return false;
   }
   rhi_d3d11_frontend    = d3d;
   rhi_d3d11_frontend_v2 = d3d->interface_version >= RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2;
   memset(&rhi_d3d11_shim, 0, sizeof(rhi_d3d11_shim));
   rhi_d3d11_shim.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
   rhi_d3d11_shim.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   rhi_d3d11_shim.handle = d3d->handle;
   rhi_d3d11_shim.lock_queue = rhi_d3d11_shim_nop;
   rhi_d3d11_shim.unlock_queue = rhi_d3d11_shim_nop;
   rhi_d3d11_shim.set_image = rhi_d3d11_shim_set_image;
   if (rhi_d3d11_frontend_v2)
   {
      rhi_d3d11_shim.get_sync_index = d3d->get_sync_index;
      rhi_d3d11_shim.get_sync_index_mask = d3d->get_sync_index_mask;
      rhi_d3d11_shim.wait_sync_index = d3d->wait_sync_index;
   }
   else
   {
      rhi_d3d11_shim.get_sync_index = rhi_d3d11_shim_index;
      rhi_d3d11_shim.get_sync_index_mask = rhi_d3d11_shim_mask;
      rhi_d3d11_shim.wait_sync_index = rhi_d3d11_shim_nop;
   }
   *out = &rhi_d3d11_shim;
   return true;
}

/* The context this backend asks the frontend for: D3D11, feature level
 * 11_0, and version 2 of the interface where the frontend has it. The
 * frontend makes the device. */
static bool rhi_external_set_hw_render(retro_environment_t cb,
      struct retro_hw_render_callback *hw)
{
   static const struct retro_hw_render_context_negotiation_interface_d3d11 rhi_d3d11_negotiation = {
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11,
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11_VERSION,
      RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2
   };
   hw->context_type  = RETRO_HW_CONTEXT_D3D11;
   hw->version_major = 11;
   hw->version_minor = 0;
   if (!cb(RETRO_ENVIRONMENT_SET_HW_RENDER, hw))
      return false;
   /* (a frontend that does not know the negotiation gives version 1) */
   cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&rhi_d3d11_negotiation);
   return true;
}

#define rhi_external_get_interface rhi_d3d11_get_interface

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
   if (!rhi_d3d11_frontend)
      return;
   if (!rhi_d3d11_device_open(self, rhi_d3d11_frontend->device, rhi_d3d11_frontend->context))
   {
      self->submission_failed = true;
      return;
   }
   if (rhi_d3d11_frontend_v2)
   {
      rhi_d3d11.d3d_lock        = rhi_d3d11_frontend->lock_context;
      rhi_d3d11.d3d_unlock      = rhi_d3d11_frontend->unlock_context;
      rhi_d3d11.d3d_lock_handle = rhi_d3d11_frontend->handle;
   }
}

/* The frontend may still hold the last frame: it is told to let go
 * before the textures are released. */
static void device_deinit(Device *self)
{
   if (rhi_d3d11.d3d_device && rhi_d3d11_frontend && rhi_d3d11_frontend_v2)
   {
      rhi_d3d11_take();
      rhi_d3d11_frontend->set_texture(rhi_d3d11_frontend->handle, NULL);
      rhi_d3d11_give();
   }
   rhi_d3d11_frame_image = NULL;
   rhi_d3d11_device_close(self);
}

static void device_next_frame_context(Device *self) { (void)self; rhi_d3d11_next_frame(); }
static void device_warm_settle(Device *self) { (void)self; }
static void device_warm_follow(Device *self, unsigned constant) { (void)self; (void)constant; }
static void device_warm_settle_drawn(Device *self) { (void)self; }
static bool device_warm_idle(Device *self) { (void)self; return true; }
static void context_deinit(Context *self) { (void)self; }

/* The glue's entry points, under this backend's names. */
#define rhi_vulkan_apply_pending_geometry rhi_d3d11_apply_pending_geometry
#define rhi_vulkan_begin_pgxp_depth_group rhi_d3d11_begin_pgxp_depth_group
#define rhi_vulkan_context_ready rhi_d3d11_context_ready
#define rhi_vulkan_copy_rect rhi_d3d11_copy_rect
#define rhi_vulkan_fill_rect rhi_d3d11_fill_rect
#define rhi_vulkan_finalize_frame rhi_d3d11_finalize_frame
#define rhi_vulkan_get_system_av_info rhi_d3d11_get_system_av_info
#define rhi_vulkan_has_software_renderer rhi_d3d11_has_software_renderer
#define rhi_vulkan_invalidate_clut_cache rhi_d3d11_invalidate_clut_cache
#define rhi_vulkan_read_clut_cache rhi_d3d11_read_clut_cache
#define rhi_vulkan_select_clut_cache rhi_d3d11_select_clut_cache
#define rhi_vulkan_load_image rhi_d3d11_load_image
#define rhi_vulkan_open rhi_d3d11_open
#define rhi_vulkan_prepare_frame rhi_d3d11_prepare_frame
#define rhi_vulkan_push_line rhi_d3d11_push_line
#define rhi_vulkan_push_quad rhi_d3d11_push_quad
#define rhi_vulkan_push_triangle rhi_d3d11_push_triangle
#define rhi_vulkan_read_vram_rects rhi_d3d11_read_vram_rects
#define rhi_vulkan_read_ahead rhi_d3d11_read_ahead
#define rhi_vulkan_read_ahead_end rhi_d3d11_read_ahead_end
#define rhi_vulkan_refresh_variables rhi_d3d11_refresh_variables
#define rhi_vulkan_set_blend_mode rhi_d3d11_set_blend_mode
#define rhi_vulkan_set_display_mode rhi_d3d11_set_display_mode
#define rhi_vulkan_set_draw_area rhi_d3d11_set_draw_area
#define rhi_vulkan_set_environment rhi_d3d11_set_environment
#define rhi_vulkan_set_horizontal_display_range rhi_d3d11_set_horizontal_display_range
#define rhi_vulkan_set_tex_window rhi_d3d11_set_tex_window
#define rhi_vulkan_set_vertical_display_range rhi_d3d11_set_vertical_display_range
#define rhi_vulkan_set_video_refresh rhi_d3d11_set_video_refresh
#define rhi_vulkan_set_vram_framebuffer_coords rhi_d3d11_set_vram_framebuffer_coords
#define rhi_vulkan_slot_begin rhi_d3d11_slot_begin
#define rhi_vulkan_slot_capture rhi_d3d11_slot_capture
#define rhi_vulkan_slot_end rhi_d3d11_slot_end
#define rhi_vulkan_slot_show rhi_d3d11_slot_show
#define rhi_vulkan_history_restart rhi_d3d11_history_restart
#define rhi_vulkan_slot_stash rhi_d3d11_slot_stash
#define rhi_vulkan_snapshot_release rhi_d3d11_snapshot_release
#define rhi_vulkan_snapshot_restore rhi_d3d11_snapshot_restore
#define rhi_vulkan_snapshot_save rhi_d3d11_snapshot_save
#define rhi_vulkan_snapshot_valid rhi_d3d11_snapshot_valid
#define rhi_vulkan_toggle_display rhi_d3d11_toggle_display

#include "rhi_lib_d3d11.h"
#define RHI_GLUE_PASS
#include "rhi_lib_vulkan.c"

#endif /* RHI_D3D11_DEVICE_ONLY */

#endif /* _WIN32 */
