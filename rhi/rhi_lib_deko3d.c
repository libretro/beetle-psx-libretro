/* The deko3d renderer (Nintendo Switch homebrew): the shared renderer of
 * rhi_lib_vulkan.c over a device layer on devkitPro's deko3d
 * (rhi/DEKO3D_BACKEND.md). Shaders are the prebuilt DKSH files of
 * rhi/shaders_deko3d.
 *
 * It is built in the place of the Vulkan device layer, not beside it, and
 * exports the entry points of rhi_lib_vulkan.h under their own names:
 * there is no Vulkan where deko3d is.
 *
 * The shared declarations keep their Vulkan handle fields; this layer
 * stores a pointer to its own object in each: Image.image a
 * rhi_deko3d_image, ImageView.view a rhi_deko3d_view, Buffer.buffer a
 * rhi_deko3d_buffer, BufferView.view a rhi_deko3d_view. FenceHolder.fence
 * is the number of a submission.
 *
 * Nothing here has run on a Switch yet. What has been checked, and how, is
 * in rhi/DEKO3D_BACKEND.md. C89 but for what deko3d.h itself needs. */

#define RHI_DEVICE_LAYER_EXTERNAL
#define RHI_NO_PART_RESOLVE
#include "rhi_lib_vulkan.c"

#include <memalign.h>
#include "rhi_deko3d_library.h"

#include "rhi_deko3d_shaders.h"
/* The Switch 2's drako3d: its GPU runs other code. (Defined by hand for
 * tools/dkhost, where the rest of the core is not to take it for one.) */
#if defined(__SWITCH2__) && !defined(RHI_DRAKO3D)
#define RHI_DRAKO3D
#endif
#ifdef RHI_DRAKO3D
#include "shaders_deko3d/prebuilt/drako3d_shaders.h"
#include "shaders_deko3d/prebuilt/drako3d_pack.inc"
#else
#include "shaders_deko3d/prebuilt/deko3d_shaders.h"
#include "shaders_deko3d/prebuilt/deko3d_pack.inc"
#endif

#define RHI_DEKO3D_FRAMES         3
#define RHI_DEKO3D_LISTS          8
/* Submissions whose fence is kept; an older one is done when the oldest
 * kept is. */
#define RHI_DEKO3D_FENCES         32
/* Image descriptors, in one set bound for good: a view has its place in
 * it from when it is made until the GPU is past it. */
#define RHI_DEKO3D_DESCRIPTORS    8192
/* A frame context's memory for vertices, constants and commands: this
 * much is made when the device opens. A frame that needs more gets
 * further blocks of the same size, made then and kept. */
#ifndef RHI_DEKO3D_UPLOAD_BYTES
#define RHI_DEKO3D_UPLOAD_BYTES   (8u << 20)
#endif
#define RHI_DEKO3D_UPLOAD_BLOCKS  16
/* Command memory: what each list of a frame context has of its own, and
 * what it takes at a time of the frame's memory after that. */
#define RHI_DEKO3D_LIST_BYTES     (32u << 10)
#define RHI_DEKO3D_LIST_MORE      (64u << 10)
/* deko3d keeps a list's pieces, 16 bytes each, in memory of its own that it
 * takes by the kilobyte, room for 62. dkCmdBufClear puts the last kilobyte
 * back into use and loses the others until the program ends (0.5.0's
 * dk_cmdbuf.cpp). So a command buffer gets no more than fit in one, and a
 * list that needs more goes on in another command buffer: spare ones of the
 * frame context, made when first needed and kept. */
#define RHI_DEKO3D_LIST_PIECES    56
#define RHI_DEKO3D_SPARE_CMDBUFS  32
/* Memory blocks the images and buffers are cut from, and the pieces. */
#define RHI_DEKO3D_BLOCKS         256
#define RHI_DEKO3D_PIECES         4096
#define RHI_DEKO3D_IMAGE_BLOCK    (32u << 20)
#define RHI_DEKO3D_BUFFER_BLOCK   (4u << 20)
#define RHI_DEKO3D_READBACK_BLOCK (2u << 20)
#define RHI_DEKO3D_MAX_DIMENSION  16384

/* ------------------------------------------------------------------ */
/* The layer's objects                                                */

enum rhi_deko3d_memory_kind
{
   RHI_DEKO3D_MEMORY_IMAGE = 0,    /* images; the CPU does not touch it */
   RHI_DEKO3D_MEMORY_BUFFER,       /* buffers, written by the CPU uncached */
   RHI_DEKO3D_MEMORY_READBACK,     /* buffers the CPU reads, cached */
   RHI_DEKO3D_MEMORY_KINDS
};

struct rhi_deko3d_block;

/* A piece of a block, used or free. The free ones of a block are linked
 * in the order they lie in. */
typedef struct rhi_deko3d_piece
{
   struct rhi_deko3d_block *dk_block;
   struct rhi_deko3d_piece *dk_next_free;
   uint32_t dk_offset, dk_size;
} rhi_deko3d_piece;

typedef struct rhi_deko3d_block
{
   DkMemBlock dk_mem;
   void *dk_storage;
   uint8_t *dk_cpu;
   DkGpuAddr dk_gpu;
   uint32_t dk_size;
   unsigned dk_kind;
   int dk_kept;                    /* stays when nothing of it is used */
   rhi_deko3d_piece *dk_free;
} rhi_deko3d_block;

/* What is let go of waits in the frame context that last could have used
 * it: the object itself is the link, so that a list has no length to run
 * out of. */
enum rhi_deko3d_garbage_kind
{
   RHI_DEKO3D_GARBAGE_IMAGE = 0,
   RHI_DEKO3D_GARBAGE_BUFFER,
   RHI_DEKO3D_GARBAGE_VIEW
};

typedef struct rhi_deko3d_garbage
{
   struct rhi_deko3d_garbage *dk_next_garbage;
   unsigned dk_garbage_kind;
} rhi_deko3d_garbage;

/* How the GPU wrote to an image, or is about to use one. */
enum rhi_deko3d_use
{
   RHI_DEKO3D_USE_NONE = 0,
   RHI_DEKO3D_USE_SAMPLE,
   RHI_DEKO3D_USE_TARGET,
   RHI_DEKO3D_USE_STORAGE,
   RHI_DEKO3D_USE_COPY_FROM,
   RHI_DEKO3D_USE_COPY_TO
};

typedef struct rhi_deko3d_image
{
   rhi_deko3d_garbage dk_garbage;
   DkImage dk_image;
   DkImage dk_samples;              /* multisampled: the same memory, a texel a sample */
   rhi_deko3d_piece *dk_piece;
   DkImageFormat dk_format;
   uint32_t dk_caps;                /* RHI_DEKO3D_CAN_* */
   unsigned dk_width, dk_height;
   unsigned dk_samples_x, dk_samples_y;
   unsigned dk_written_by;          /* enum rhi_deko3d_use */
   uint64_t dk_write_serial;        /* of the last work that wrote it */
   uint64_t dk_read_serial;         /* and of the last that read it */
   int dk_read_by_copy;
} rhi_deko3d_image;

typedef struct rhi_deko3d_view
{
   rhi_deko3d_garbage dk_garbage;
   rhi_deko3d_image *dk_owner;      /* NULL: a view of a buffer */
   DkImageView dk_view;
   DkImage dk_texels;               /* what a buffer's view is of */
   int dk_texture, dk_storage;      /* descriptors, -1: none */
} rhi_deko3d_view;

typedef struct rhi_deko3d_buffer
{
   rhi_deko3d_garbage dk_garbage;
   rhi_deko3d_piece *dk_piece;
   DkGpuAddr dk_gpu;
} rhi_deko3d_buffer;

typedef struct rhi_deko3d_program
{
   Program base;
   struct rhi_deko3d_program *dk_next_program;
   int dk_vertex, dk_fragment, dk_compute;   /* places in the table, -1: none */
   uint8_t dk_reads_spec;                    /* a bit per stage */
   uint8_t dk_reads_push;
   uint32_t dk_spec_defaults[RHI_DEKO3D_SPEC_WORDS];
} rhi_deko3d_program;

typedef struct rhi_deko3d_frame
{
   DkCmdBuf dk_cmdbufs[RHI_DEKO3D_LISTS];
   DkCmdBuf dk_spare_cmdbufs[RHI_DEKO3D_SPARE_CMDBUFS];
   unsigned dk_spares_used;
   DkCmdBuf dk_now[RHI_DEKO3D_LISTS];         /* what each list records to */
   unsigned dk_list_pieces[RHI_DEKO3D_LISTS]; /* in that one, since its clear */
   rhi_deko3d_block *dk_upload[RHI_DEKO3D_UPLOAD_BLOCKS];
   unsigned dk_upload_block;       /* the one being filled */
   uint32_t dk_upload_used;        /* of that block */
   uint64_t dk_submission;         /* the frame's last */
   rhi_deko3d_garbage *dk_garbage;
} rhi_deko3d_frame;

/* What a slot was given (cs->dk_slot_kind) */
enum rhi_deko3d_slot_kind
{
   RHI_DEKO3D_SLOT_EMPTY = 0,
   RHI_DEKO3D_SLOT_TEXTURE,
   RHI_DEKO3D_SLOT_BUFFER_VIEW,
   RHI_DEKO3D_SLOT_STORAGE_IMAGE,
   RHI_DEKO3D_SLOT_STORAGE_BUFFER
};

/* A command list being recorded: what the shared CommandBuffer has no
 * field for, and what the list has set so far, so that a draw sets only
 * what differs. A list starts with nothing known. */
typedef struct rhi_deko3d_list
{
   DkCmdBuf dk_cmdbuf;
   DkCmdList dk_parts[RHI_DEKO3D_SPARE_CMDBUFS];       /* recorded before what is in it */
   unsigned dk_num_parts;
   DkGpuAddr dk_constants[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   uint32_t dk_constant_bytes[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   uint8_t dk_slot_kind[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   uint8_t dk_slot_sampler[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   DkBufExtents dk_vertices[VULKAN_NUM_VERTEX_BUFFERS];
   DkGpuAddr dk_indices, dk_indices_bound;
   int dk_bindings_dirty;

   const ImageView *dk_color[VULKAN_NUM_ATTACHMENTS];
   const ImageView *dk_depth;
   unsigned dk_num_color;
   unsigned dk_samples;
   int dk_in_pass;

   /* The last work a barrier in this list orders before what follows:
    * drawing only; drawing and compute; all, copies included. */
   uint64_t dk_drawing_done, dk_shading_done, dk_all_done;
   int dk_copied;                                      /* since the last full barrier */

   const rhi_deko3d_program *dk_program_bound[2];      /* graphics, compute */
   DkResHandle dk_textures[RHI_DEKO3D_NUM_STAGES][VULKAN_NUM_BINDINGS];
   DkResHandle dk_images[RHI_DEKO3D_NUM_STAGES][DK_NUM_IMAGE_BINDINGS];
   DkBufExtents dk_uniforms[RHI_DEKO3D_NUM_STAGES][DK_NUM_UNIFORM_BUFS];
   DkBufExtents dk_storages[RHI_DEKO3D_NUM_STAGES][DK_NUM_STORAGE_BUFS];
   uint32_t dk_spec[RHI_DEKO3D_SPEC_WORDS];
   DkGpuAddr dk_spec_at;
   uint8_t dk_push[VULKAN_PUSH_CONSTANT_SIZE];
   DkGpuAddr dk_push_at;

   uint32_t dk_state_words[4];                         /* PipelineState bound */
   uint8_t dk_state_set, dk_state_samples, dk_state_depth;
   DkPrimitive dk_primitive;
   DkVtxAttribState dk_attribs[VULKAN_NUM_VERTEX_ATTRIBS];
   DkVtxBufferState dk_strides[VULKAN_NUM_VERTEX_BUFFERS];
   uint8_t dk_layout_set;
   float dk_blend_constant[4];
   uint8_t dk_blend_constant_set, dk_viewport_set, dk_scissor_set;
   VkViewport dk_viewport;
   VkRect2D dk_scissor;
} rhi_deko3d_list;

static struct
{
   DkDevice dk_device;
   DkQueue dk_queue;
   Device *dk_owner;
   rhi_deko3d_block dk_blocks[RHI_DEKO3D_BLOCKS];
   rhi_deko3d_piece dk_pieces[RHI_DEKO3D_PIECES];
   rhi_deko3d_piece *dk_spare_pieces;
   rhi_deko3d_block *dk_code, *dk_list_memory, *dk_descriptor_memory;
   DkImageDescriptor *dk_descriptors;
   int dk_free_descriptors[RHI_DEKO3D_DESCRIPTORS];
   unsigned dk_num_free_descriptors;
   DkShader dk_shaders[RHI_DEKO3D_NUM_SHADERS];
   rhi_deko3d_program *dk_programs;
   rhi_deko3d_frame dk_frames[RHI_DEKO3D_FRAMES];
   unsigned dk_frame;
   CommandBuffer dk_cmds[RHI_DEKO3D_LISTS];
   rhi_deko3d_list dk_lists[RHI_DEKO3D_LISTS];
   uint8_t dk_list_busy[RHI_DEKO3D_LISTS];
   uint64_t dk_serial;                      /* work recorded so far */
   uint64_t dk_submission;                  /* lists submitted so far */
   DkFence dk_fences[RHI_DEKO3D_FENCES];    /* submission n: n % count */
   int dk_blit_warned;
   struct
   {
      unsigned dk_w, dk_h, dk_index, dk_samples;
      VkFormat dk_vkformat;
      ImageHandle dk_handle;
   } dk_transient[8];
} rhi_deko3d;

#define RHI_DEKO3D_LIST(cb)   (&rhi_deko3d.dk_lists[(cb) - rhi_deko3d.dk_cmds])
#define RHI_DEKO3D_IMAGE(i)   ((rhi_deko3d_image *)(uintptr_t)(i)->image)
#define RHI_DEKO3D_VIEW(v)    ((rhi_deko3d_view *)(uintptr_t)(v)->view)
#define RHI_DEKO3D_BUFFER(b)  ((rhi_deko3d_buffer *)(uintptr_t)(b)->buffer)

/* ------------------------------------------------------------------ */
/* Formats                                                            */

/* What deko3d's own table (source/maxwell/format_traits.inc) says of a
 * format. Written out here as the released library has no call for it. */
#define RHI_DEKO3D_CAN_RENDER   (1u << 0)
#define RHI_DEKO3D_CAN_STORE    (1u << 1)
#define RHI_DEKO3D_CAN_2D       (1u << 2)
#define RHI_DEKO3D_CAN_BLEND    (1u << 3)
#define RHI_DEKO3D_CAN_FILTER   (1u << 4)
#define RHI_DEKO3D_CAN_ALL      0x1fu

static DkImageFormat rhi_deko3d_format(VkFormat format, uint32_t *caps)
{
   const uint32_t integer = RHI_DEKO3D_CAN_RENDER | RHI_DEKO3D_CAN_STORE | RHI_DEKO3D_CAN_2D;
   uint32_t unused;
   if (!caps)
      caps = &unused;
   *caps = RHI_DEKO3D_CAN_ALL;
   switch (format)
   {
      case VK_FORMAT_R8_UNORM:                 return DkImageFormat_R8_Unorm;
      case VK_FORMAT_R8G8_UNORM:               return DkImageFormat_RG8_Unorm;
      case VK_FORMAT_R8G8B8A8_UNORM:           return DkImageFormat_RGBA8_Unorm;
      case VK_FORMAT_R16_UNORM:                return DkImageFormat_R16_Unorm;
      case VK_FORMAT_R16_SFLOAT:               return DkImageFormat_R16_Float;
      case VK_FORMAT_R16G16_SFLOAT:            return DkImageFormat_RG16_Float;
      case VK_FORMAT_R16G16B16A16_SFLOAT:      return DkImageFormat_RGBA16_Float;
      case VK_FORMAT_R16G16B16A16_UNORM:       return DkImageFormat_RGBA16_Unorm;
      case VK_FORMAT_R32_SFLOAT:               return DkImageFormat_R32_Float;
      case VK_FORMAT_R32G32_SFLOAT:            return DkImageFormat_RG32_Float;
      case VK_FORMAT_R32G32B32A32_SFLOAT:      return DkImageFormat_RGBA32_Float;
      case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return DkImageFormat_RGB10A2_Unorm;
      case VK_FORMAT_B10G11R11_UFLOAT_PACK32:  return DkImageFormat_RG11B10_Float;
      default: break;
   }
   *caps = RHI_DEKO3D_CAN_ALL & ~RHI_DEKO3D_CAN_STORE;
   switch (format)
   {
      case VK_FORMAT_R8G8B8A8_SRGB:            return DkImageFormat_RGBA8_Unorm_sRGB;
      case VK_FORMAT_B8G8R8A8_UNORM:           return DkImageFormat_BGRA8_Unorm;
      default: break;
   }
   *caps = integer;
   switch (format)
   {
      case VK_FORMAT_R8G8B8A8_UINT:            return DkImageFormat_RGBA8_Uint;
      case VK_FORMAT_R16_UINT:                 return DkImageFormat_R16_Uint;
      case VK_FORMAT_R16G16B16A16_UINT:        return DkImageFormat_RGBA16_Uint;
      case VK_FORMAT_R16G16B16A16_SINT:        return DkImageFormat_RGBA16_Sint;
      case VK_FORMAT_R32_UINT:                 return DkImageFormat_R32_Uint;
      case VK_FORMAT_R32_SINT:                 return DkImageFormat_R32_Sint;
      case VK_FORMAT_R32G32_UINT:              return DkImageFormat_RG32_Uint;
      case VK_FORMAT_R32G32B32A32_UINT:        return DkImageFormat_RGBA32_Uint;
      case VK_FORMAT_R32G32B32A32_SINT:        return DkImageFormat_RGBA32_Sint;
      default: break;
   }
   *caps = RHI_DEKO3D_CAN_RENDER | RHI_DEKO3D_CAN_FILTER;
   switch (format)
   {
      case VK_FORMAT_D32_SFLOAT:               return DkImageFormat_ZF32;
      case VK_FORMAT_D16_UNORM:                return DkImageFormat_Z16;
      default: break;
   }
   *caps = RHI_DEKO3D_CAN_FILTER;
   switch (format)
   {
      case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:     return DkImageFormat_RGBA_BC1;
      case VK_FORMAT_BC2_UNORM_BLOCK:          return DkImageFormat_RGBA_BC2;
      case VK_FORMAT_BC3_UNORM_BLOCK:          return DkImageFormat_RGBA_BC3;
      case VK_FORMAT_BC7_UNORM_BLOCK:          return DkImageFormat_RGBA_BC7_Unorm;
      default: break;
   }
   *caps = 0;
   return DkImageFormat_None;
}

static int rhi_deko3d_is_depth(VkFormat format)
{
   return format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D16_UNORM;
}

/* ------------------------------------------------------------------ */
/* Memory. deko3d gives out page-aligned blocks, each a mapping of its
 * own; images and buffers are pieces of a few large ones.             */

static rhi_deko3d_frame *rhi_deko3d_cur(void)
{
   return &rhi_deko3d.dk_frames[rhi_deko3d.dk_frame];
}

/* A block of at least @bytes. Its memory is allocated here and handed to
 * deko3d, which ends the program when its own allocation fails. NULL when
 * there is none. */
static rhi_deko3d_block *rhi_deko3d_block_make(uint32_t flags, uint64_t bytes)
{
   DkMemBlockMaker maker;
   rhi_deko3d_block *block = NULL;
   unsigned i;
   bytes = (bytes + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1);
   if (bytes > 0x7ffff000u)
      return NULL;
   for (i = 0; i < RHI_DEKO3D_BLOCKS && !block; i++)
      if (!rhi_deko3d.dk_blocks[i].dk_mem)
         block = &rhi_deko3d.dk_blocks[i];
   if (!block)
      return NULL;
   memset(block, 0, sizeof(*block));
   if (!(block->dk_storage = memalign_alloc(DK_MEMBLOCK_ALIGNMENT, (size_t)bytes)))
      return NULL;
   dkMemBlockMakerDefaults(&maker, rhi_deko3d.dk_device, (uint32_t)bytes);
   maker.flags   = flags;
   maker.storage = block->dk_storage;
   if (!(block->dk_mem = dkMemBlockCreate(&maker)))
   {
      memalign_free(block->dk_storage);
      block->dk_storage = NULL;
      return NULL;
   }
   block->dk_size = (uint32_t)bytes;
   block->dk_gpu  = dkMemBlockGetGpuAddr(block->dk_mem);
   if (flags & DkMemBlockFlags_CpuAccessMask)
      block->dk_cpu = (uint8_t *)dkMemBlockGetCpuAddr(block->dk_mem);
   return block;
}

static void rhi_deko3d_piece_drop(rhi_deko3d_piece *piece)
{
   piece->dk_block     = NULL;
   piece->dk_next_free = rhi_deko3d.dk_spare_pieces;
   rhi_deko3d.dk_spare_pieces = piece;
}

static rhi_deko3d_piece *rhi_deko3d_piece_new(rhi_deko3d_block *block, uint32_t offset, uint32_t size)
{
   rhi_deko3d_piece *piece = rhi_deko3d.dk_spare_pieces;
   if (!piece)
      return NULL;
   rhi_deko3d.dk_spare_pieces = piece->dk_next_free;
   piece->dk_block     = block;
   piece->dk_next_free = NULL;
   piece->dk_offset    = offset;
   piece->dk_size      = size;
   return piece;
}

static void rhi_deko3d_block_end(rhi_deko3d_block *block)
{
   if (!block || !block->dk_mem)
      return;
   while (block->dk_free)
   {
      rhi_deko3d_piece *piece = block->dk_free;
      block->dk_free = piece->dk_next_free;
      rhi_deko3d_piece_drop(piece);
   }
   dkMemBlockDestroy(block->dk_mem);
   memalign_free(block->dk_storage);
   memset(block, 0, sizeof(*block));
}

/* The first free piece of the block that @size fits in, cut to it. */
static rhi_deko3d_piece *rhi_deko3d_block_take(rhi_deko3d_block *block, uint32_t size, uint32_t align)
{
   rhi_deko3d_piece **link = &block->dk_free;
   for (; *link; link = &(*link)->dk_next_free)
   {
      rhi_deko3d_piece *piece = *link, *rest;
      const uint32_t at = (piece->dk_offset + align - 1) & ~(align - 1);
      const uint32_t before = at - piece->dk_offset;
      if (piece->dk_size < before || piece->dk_size - before < size)
         continue;
      if (piece->dk_size - before > size)
      {
         if (!(rest = rhi_deko3d_piece_new(block, at + size, piece->dk_size - before - size)))
            return NULL;
         rest->dk_next_free  = piece->dk_next_free;
         piece->dk_next_free = rest;
         piece->dk_size      = before + size;
      }
      if (before)
      {
         if (!(rest = rhi_deko3d_piece_new(block, at, size)))
            return NULL;
         rest->dk_next_free = NULL;
         piece->dk_size     = before;
         return rest;
      }
      *link = piece->dk_next_free;
      piece->dk_next_free = NULL;
      return piece;
   }
   return NULL;
}

static uint32_t rhi_deko3d_memory_flags(unsigned kind)
{
   switch (kind)
   {
      case RHI_DEKO3D_MEMORY_IMAGE:
         return DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
      case RHI_DEKO3D_MEMORY_READBACK:
         return DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
      default:
         break;
   }
   return DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
}

static rhi_deko3d_piece *rhi_deko3d_memory_take(unsigned kind, uint64_t bytes, uint32_t align)
{
   static const uint32_t rhi_deko3d_block_bytes[RHI_DEKO3D_MEMORY_KINDS] = {
      RHI_DEKO3D_IMAGE_BLOCK, RHI_DEKO3D_BUFFER_BLOCK, RHI_DEKO3D_READBACK_BLOCK };
   const uint32_t usual = rhi_deko3d_block_bytes[kind];
   rhi_deko3d_block *block;
   rhi_deko3d_piece *piece;
   uint32_t size;
   unsigned i;
   if (!bytes || bytes > 0x7ff00000u)
      return NULL;
   /* (what a piece holds starts and ends on a cache line of the CPU's and
    * the GPU's: flushing one does not touch its neighbours) */
   size = ((uint32_t)bytes + 255u) & ~255u;
   if (align < 256)
      align = 256;
   if (size <= usual / 2)
      for (i = 0; i < RHI_DEKO3D_BLOCKS; i++)
      {
         block = &rhi_deko3d.dk_blocks[i];
         if (block->dk_mem && block->dk_kept && block->dk_kind == kind &&
               (piece = rhi_deko3d_block_take(block, size, align)) != NULL)
            return piece;
      }
   /* A new block: one to share, or for a large piece one of its own, which
    * goes when the piece does. */
   if (!(block = rhi_deko3d_block_make(rhi_deko3d_memory_flags(kind), size <= usual / 2 ? usual : size)))
      return NULL;
   block->dk_kind = kind;
   block->dk_kept = size <= usual / 2;
   if (kind == RHI_DEKO3D_MEMORY_READBACK)
      dkMemBlockFlushCpuCache(block->dk_mem, 0, block->dk_size);
   if (!(block->dk_free = rhi_deko3d_piece_new(block, 0, block->dk_size)))
   {
      rhi_deko3d_block_end(block);
      return NULL;
   }
   return rhi_deko3d_block_take(block, size, align);
}

/* Back to its block, joined with the free ones next to it. */
static void rhi_deko3d_memory_give(rhi_deko3d_piece *piece)
{
   rhi_deko3d_block *block;
   rhi_deko3d_piece *before = NULL, *after;
   if (!piece)
      return;
   block = piece->dk_block;
   for (after = block->dk_free; after && after->dk_offset < piece->dk_offset; after = after->dk_next_free)
      before = after;
   piece->dk_next_free = after;
   if (before)
      before->dk_next_free = piece;
   else
      block->dk_free = piece;
   if (after && piece->dk_offset + piece->dk_size == after->dk_offset)
   {
      piece->dk_size     += after->dk_size;
      piece->dk_next_free = after->dk_next_free;
      rhi_deko3d_piece_drop(after);
   }
   if (before && before->dk_offset + before->dk_size == piece->dk_offset)
   {
      before->dk_size     += piece->dk_size;
      before->dk_next_free = piece->dk_next_free;
      rhi_deko3d_piece_drop(piece);
   }
   if (!block->dk_kept && block->dk_free->dk_size == block->dk_size)
      rhi_deko3d_block_end(block);
}

/* ------------------------------------------------------------------ */
/* Descriptors                                                        */

static int rhi_deko3d_descriptor_make(const DkImageView *view, bool storage)
{
   int at;
   if (!rhi_deko3d.dk_num_free_descriptors)
   {
      LOGE("[deko3d] out of image descriptors\n");
      return -1;
   }
   at = rhi_deko3d.dk_free_descriptors[--rhi_deko3d.dk_num_free_descriptors];
   /* (the GPU's copies of descriptors go at the start of every submission) */
   dkImageDescriptorInitialize(&rhi_deko3d.dk_descriptors[at], view, storage, false);
   return at;
}

static void rhi_deko3d_descriptor_give(int at)
{
   if (at >= 0)
      rhi_deko3d.dk_free_descriptors[rhi_deko3d.dk_num_free_descriptors++] = at;
}

/* ------------------------------------------------------------------ */
/* Frames, garbage, upload memory                                     */

static void rhi_deko3d_defer(rhi_deko3d_garbage *garbage, unsigned kind)
{
   rhi_deko3d_frame *f = rhi_deko3d_cur();
   garbage->dk_garbage_kind = kind;
   garbage->dk_next_garbage = f->dk_garbage;
   f->dk_garbage = garbage;
}

static void rhi_deko3d_collect(rhi_deko3d_frame *f)
{
   while (f->dk_garbage)
   {
      rhi_deko3d_garbage *garbage = f->dk_garbage;
      f->dk_garbage = garbage->dk_next_garbage;
      switch (garbage->dk_garbage_kind)
      {
         case RHI_DEKO3D_GARBAGE_IMAGE:
            rhi_deko3d_memory_give(((rhi_deko3d_image *)garbage)->dk_piece);
            break;
         case RHI_DEKO3D_GARBAGE_BUFFER:
            rhi_deko3d_memory_give(((rhi_deko3d_buffer *)garbage)->dk_piece);
            break;
         default:
            rhi_deko3d_descriptor_give(((rhi_deko3d_view *)garbage)->dk_texture);
            rhi_deko3d_descriptor_give(((rhi_deko3d_view *)garbage)->dk_storage);
            break;
      }
      free(garbage);
   }
}

/* Waits until the GPU is past submission @number. */
static bool rhi_deko3d_wait(uint64_t number)
{
   if (!number)
      return true;
   /* (submissions end in their order: an older one with the oldest kept) */
   if (rhi_deko3d.dk_submission >= RHI_DEKO3D_FENCES &&
         number <= rhi_deko3d.dk_submission - RHI_DEKO3D_FENCES)
      number = rhi_deko3d.dk_submission - RHI_DEKO3D_FENCES + 1;
   return dkFenceWait(&rhi_deko3d.dk_fences[number % RHI_DEKO3D_FENCES], -1) == DkResult_Success;
}

/* Block @block of a frame context's memory, at least @bytes large: the one
 * it has, or a new one. One too small for a single piece is passed over. */
static bool rhi_deko3d_upload_block(rhi_deko3d_frame *f, unsigned block, uint32_t bytes)
{
   if (f->dk_upload[block])
      return f->dk_upload[block]->dk_size >= bytes;
   if (bytes < RHI_DEKO3D_UPLOAD_BYTES)
      bytes = RHI_DEKO3D_UPLOAD_BYTES;
   f->dk_upload[block] = rhi_deko3d_block_make(
         DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, bytes);
   return f->dk_upload[block] != NULL;
}

/* Memory of this frame context for the GPU to read: where the CPU writes
 * it, its address, and the block and offset it is at. Never handed out
 * twice in a frame; only when there is no more to be had is the block
 * started over, and the frame then draws from overwritten data. */
static void *rhi_deko3d_upload_at(uint32_t size, uint32_t align, DkGpuAddr *address,
      rhi_deko3d_block **from, uint32_t *offset)
{
   rhi_deko3d_frame *f = rhi_deko3d_cur();
   uint32_t at = (f->dk_upload_used + align - 1) & ~(align - 1);
   if (at > f->dk_upload[f->dk_upload_block]->dk_size ||
         size > f->dk_upload[f->dk_upload_block]->dk_size - at)
   {
      unsigned block = f->dk_upload_block + 1;
      while (block < RHI_DEKO3D_UPLOAD_BLOCKS && !rhi_deko3d_upload_block(f, block, size) &&
            f->dk_upload[block])
         block++;
      if (block < RHI_DEKO3D_UPLOAD_BLOCKS && f->dk_upload[block])
         f->dk_upload_block = block;
      else
      {
         LOGE("[deko3d] a frame's memory is used up (%u bytes asked for)\n", (unsigned)size);
         if (size > f->dk_upload[f->dk_upload_block]->dk_size)
            return NULL;
      }
      at = 0;
   }
   f->dk_upload_used = at + size;
   *address = f->dk_upload[f->dk_upload_block]->dk_gpu + at;
   if (from)
   {
      *from   = f->dk_upload[f->dk_upload_block];
      *offset = at;
   }
   return f->dk_upload[f->dk_upload_block]->dk_cpu + at;
}

static void *rhi_deko3d_upload(uint32_t size, uint32_t align, DkGpuAddr *address)
{
   return rhi_deko3d_upload_at(size, align, address, NULL, NULL);
}

/* deko3d asks for more command memory. */
static void rhi_deko3d_add_commands(void *user, DkCmdBuf cmdbuf, size_t least)
{
   uint32_t bytes = RHI_DEKO3D_LIST_MORE, offset = 0;
   rhi_deko3d_block *from = NULL;
   DkGpuAddr address;
   unsigned i;
   (void)user;
   for (i = 0; i < RHI_DEKO3D_LISTS; i++)
      if (rhi_deko3d_cur()->dk_now[i] == cmdbuf)
         rhi_deko3d_cur()->dk_list_pieces[i]++;
   if (least > bytes)
      bytes = ((uint32_t)least + 0xfffu) & ~0xfffu;
   if (rhi_deko3d_upload_at(bytes, 256, &address, &from, &offset))
      dkCmdBufAddMemory(cmdbuf, from->dk_mem, offset, bytes);
}

static DkCmdBuf rhi_deko3d_make_cmdbuf(void)
{
   DkCmdBufMaker maker;
   dkCmdBufMakerDefaults(&maker, rhi_deko3d.dk_device);
   maker.cbAddMem = rhi_deko3d_add_commands;
   return dkCmdBufCreate(&maker);
}

/* Room for so many more pieces in the list's command buffer, or another
 * one. What the list has set stays set: the GPU runs the parts in turn. */
static void rhi_deko3d_list_room(rhi_deko3d_list *cs, unsigned pieces)
{
   rhi_deko3d_frame *f = rhi_deko3d_cur();
   const unsigned i = (unsigned)(cs - rhi_deko3d.dk_lists);
   f->dk_list_pieces[i] += pieces;
   if (f->dk_list_pieces[i] > RHI_DEKO3D_LIST_PIECES && f->dk_spares_used < RHI_DEKO3D_SPARE_CMDBUFS)
   {
      rhi_deko3d_block *from = NULL;
      uint32_t offset = 0;
      DkGpuAddr address;
      DkCmdList part;
      DkCmdBuf *spare = &f->dk_spare_cmdbufs[f->dk_spares_used];
      if ((!*spare && !(*spare = rhi_deko3d_make_cmdbuf())) ||
            !rhi_deko3d_upload_at(RHI_DEKO3D_LIST_MORE, 256, &address, &from, &offset))
         return;
      f->dk_spares_used++;
      dkCmdBufAddMemory(*spare, from->dk_mem, offset, RHI_DEKO3D_LIST_MORE);
      if ((part = dkCmdBufFinishList(cs->dk_cmdbuf)))
         cs->dk_parts[cs->dk_num_parts++] = part;
      cs->dk_cmdbuf        = f->dk_now[i] = *spare;
      /* (and the list's first and last) */
      f->dk_list_pieces[i] = pieces + 3;
   }
}

/* ------------------------------------------------------------------ */
/* Barriers                                                           */

/* Work is numbered as it is recorded; a list remembers up to which number
 * its barriers have ordered what. The numbers of work in other lists are
 * higher than what a new list has seen (nothing), so its first use of
 * what they wrote waits for them. */
enum rhi_deko3d_order
{
   RHI_DEKO3D_ORDER_DRAWING = 0,   /* fragments before fragments */
   RHI_DEKO3D_ORDER_SHADING,       /* all drawing and compute */
   RHI_DEKO3D_ORDER_ALL            /* and what the copy and 2D engines do */
};

static void rhi_deko3d_barrier(rhi_deko3d_list *cs, unsigned order, uint32_t invalidate)
{
   switch (order)
   {
      case RHI_DEKO3D_ORDER_DRAWING:
         dkCmdBufBarrier(cs->dk_cmdbuf, DkBarrier_Fragments, invalidate);
         break;
      case RHI_DEKO3D_ORDER_SHADING:
         dkCmdBufBarrier(cs->dk_cmdbuf, DkBarrier_Primitives, invalidate);
         break;
      default:
         rhi_deko3d_list_room(cs, 2);
         dkCmdBufBarrier(cs->dk_cmdbuf, DkBarrier_Full, invalidate);
         cs->dk_all_done = rhi_deko3d.dk_serial;
         cs->dk_copied   = 0;
         break;
   }
   if (order != RHI_DEKO3D_ORDER_DRAWING)
      cs->dk_shading_done = rhi_deko3d.dk_serial;
   cs->dk_drawing_done = rhi_deko3d.dk_serial;
}

/* An image is about to be used: what wrote it, and before it is written
 * again what read it, has to be done. The renderer's own barriers (made
 * for Vulkan) have ordered most of it already, compute passes among
 * themselves entirely. */
static void rhi_deko3d_image_use(CommandBuffer *cb, rhi_deko3d_image *img, unsigned use, int compute)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(cb);
   const int writes = use == RHI_DEKO3D_USE_TARGET || use == RHI_DEKO3D_USE_STORAGE ||
      use == RHI_DEKO3D_USE_COPY_TO;
   const int copies = use == RHI_DEKO3D_USE_COPY_FROM || use == RHI_DEKO3D_USE_COPY_TO;
   int order = -1;
   const uint64_t wrote = img->dk_write_serial;
   /* (numbers past dk_serial are of the work these uses are for: a
    * dispatch may read the image it writes, and its uses to write come
    * first) */
   if (img->dk_written_by && img->dk_written_by != use && wrote <= rhi_deko3d.dk_serial)
   {
      if (img->dk_written_by == RHI_DEKO3D_USE_COPY_TO || copies)
      {
         if (wrote > cs->dk_all_done)
            order = RHI_DEKO3D_ORDER_ALL;
      }
      else if (img->dk_written_by == RHI_DEKO3D_USE_TARGET && use == RHI_DEKO3D_USE_SAMPLE && !compute)
      {
         if (wrote > cs->dk_drawing_done)
            order = RHI_DEKO3D_ORDER_DRAWING;
      }
      else if (wrote > cs->dk_shading_done)
         order = RHI_DEKO3D_ORDER_SHADING;
   }
   else if (use == RHI_DEKO3D_USE_COPY_TO && img->dk_written_by == use && wrote > cs->dk_all_done)
      order = RHI_DEKO3D_ORDER_ALL;
   if (writes && img->dk_read_serial > wrote && img->dk_read_serial <= rhi_deko3d.dk_serial)
   {
      if (copies || img->dk_read_by_copy)
      {
         if (img->dk_read_serial > cs->dk_all_done)
            order = RHI_DEKO3D_ORDER_ALL;
      }
      else if (order < RHI_DEKO3D_ORDER_SHADING && img->dk_read_serial > cs->dk_shading_done)
         order = RHI_DEKO3D_ORDER_SHADING;
   }
   if (order >= 0)
      rhi_deko3d_barrier(cs, (unsigned)order, DkInvalidateFlags_Image);
   if (copies)
      cs->dk_copied = 1;
   /* (numbered with the work about to be recorded) */
   if (writes)
   {
      img->dk_written_by   = use;
      img->dk_write_serial = rhi_deko3d.dk_serial + 1;
   }
   else
   {
      img->dk_read_serial  = rhi_deko3d.dk_serial + 1;
      img->dk_read_by_copy = copies;
   }
}

/* A barrier of the renderer's, by Vulkan's stages. */
static void rhi_deko3d_stage_barrier(CommandBuffer *cb, VkPipelineStageFlags src_stage,
      VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   const VkPipelineStageFlags drawing = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
      VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
   const VkPipelineStageFlags nothing = VK_PIPELINE_STAGE_HOST_BIT |
      VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
   const VkPipelineStageFlags copying = VK_PIPELINE_STAGE_TRANSFER_BIT |
      VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(cb);
   uint32_t invalidate = DkInvalidateFlags_Image;
   /* (what the CPU wrote is seen by the submission after it, and it reads
    * after a fence) */
   if (!(src_stage & ~nothing) || !(dst_stage & ~nothing))
      return;
   if ((dst_access & (VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_MEMORY_READ_BIT)) ||
         ((dst_access & VK_ACCESS_SHADER_READ_BIT) && (dst_stage & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT)))
      invalidate |= DkInvalidateFlags_Shader;
   if ((src_stage | dst_stage) & copying)
   {
      if (cs->dk_all_done < rhi_deko3d.dk_serial)
         rhi_deko3d_barrier(cs, RHI_DEKO3D_ORDER_ALL, invalidate);
   }
   else if ((src_stage & ~(drawing | nothing | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT)) ||
         (dst_stage & ~(drawing | nothing)))
   {
      if (cs->dk_shading_done < rhi_deko3d.dk_serial)
         rhi_deko3d_barrier(cs, RHI_DEKO3D_ORDER_SHADING, invalidate);
   }
   else if (cs->dk_drawing_done < rhi_deko3d.dk_serial)
      rhi_deko3d_barrier(cs, RHI_DEKO3D_ORDER_DRAWING, invalidate);
}

static void commandbuffer_image_barrier(struct CommandBuffer *self, const Image *image,
      VkImageLayout old_layout, VkImageLayout new_layout, VkPipelineStageFlags src_stage,
      VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)image; (void)old_layout; (void)new_layout; (void)src_access;
   rhi_deko3d_stage_barrier(self, src_stage, dst_stage, dst_access);
}

static void commandbuffer_barrier_simple(struct CommandBuffer *self,
      VkPipelineStageFlags src_stage, VkAccessFlags src_access,
      VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)src_access;
   rhi_deko3d_stage_barrier(self, src_stage, dst_stage, dst_access);
}

static void commandbuffer_memory_barrier(struct CommandBuffer *self,
      VkPipelineStageFlags src_stage, VkAccessFlags src_access,
      VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)src_access;
   rhi_deko3d_stage_barrier(self, src_stage, dst_stage, dst_access);
}

static void commandbuffer_full_barrier(struct CommandBuffer *self)
{
   rhi_deko3d_barrier(RHI_DEKO3D_LIST(self), RHI_DEKO3D_ORDER_ALL,
         DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
}

/* The next draw reads the pixels it draws to, as earlier ones left them:
 * a render target can be an input here, once what was drawn is out of the
 * way and the texture cache has let go of it (OpenGL's texture barrier). */
static void commandbuffer_pixel_barrier(struct CommandBuffer *self)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   if (cs->dk_drawing_done < rhi_deko3d.dk_serial)
      rhi_deko3d_barrier(cs, RHI_DEKO3D_ORDER_DRAWING, DkInvalidateFlags_Image);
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
/* Buffers. The CPU and the GPU share their memory: every buffer is where
 * both reach it, and what one starts with is written there directly.   */

static BufferHandle device_create_buffer(Device *self, const BufferCreateInfo *create_info,
      const void *initial)
{
   DeviceAllocation alloc;
   rhi_deko3d_buffer *buf = (rhi_deko3d_buffer *)calloc(1, sizeof(*buf));
   const unsigned kind = create_info->domain == BufferDomain_CachedHost
      ? RHI_DEKO3D_MEMORY_READBACK : RHI_DEKO3D_MEMORY_BUFFER;
   uint8_t *cpu;
   Buffer *b;
   if (!buf)
      return bh_make(NULL);
   if (!(buf->dk_piece = rhi_deko3d_memory_take(kind, create_info->size, 256)))
   {
      LOGE("[deko3d] no memory for a buffer of %u bytes\n", (unsigned)create_info->size);
      free(buf);
      return bh_make(NULL);
   }
   buf->dk_gpu = buf->dk_piece->dk_block->dk_gpu + buf->dk_piece->dk_offset;
   cpu = buf->dk_piece->dk_block->dk_cpu + buf->dk_piece->dk_offset;
   if (initial)
   {
      memcpy(cpu, initial, (size_t)create_info->size);
      if (kind == RHI_DEKO3D_MEMORY_READBACK)
         dkMemBlockFlushCpuCache(buf->dk_piece->dk_block->dk_mem, buf->dk_piece->dk_offset,
               buf->dk_piece->dk_size);
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.size = (uint32_t)create_info->size;
   if (create_info->domain != BufferDomain_Device)
   {
      alloc.host_base = cpu;
      /* (which memory it is, for the flushes: the cached one's block) */
      alloc.memory_type = kind;
   }
   b = (Buffer *)object_pool_raw_allocate(&self->handle_pool.buffers);
   buffer_init(b, self, (VkBuffer)(uintptr_t)buf, &alloc, create_info);
   return bh_make(b);
}

static void buffer_release_reference(struct Buffer *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffers;
      if (RHI_DEKO3D_BUFFER(self))
         rhi_deko3d_defer(&RHI_DEKO3D_BUFFER(self)->dk_garbage, RHI_DEKO3D_GARBAGE_BUFFER);
      object_pool_raw_free(pool, self);
   }
}

static bool device_host_buffer_is_cached(Device *self, const Buffer *buffer)
{
   (void)self;
   return buffer->alloc.host_base && buffer->alloc.memory_type == RHI_DEKO3D_MEMORY_READBACK;
}

/* Writes back and drops what the CPU's cache has of an allocation. The
 * same instruction serves both directions: memory the GPU writes is never
 * written by the CPU, so there is nothing to write back over it. */
static void rhi_deko3d_flush(const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   const uint8_t *at = alloc->host_base + start;
   unsigned i;
   if (!alloc->host_base || alloc->memory_type != RHI_DEKO3D_MEMORY_READBACK || start >= alloc->size)
      return;
   if (bytes > alloc->size - start)
      bytes = alloc->size - start;
   for (i = 0; bytes && i < RHI_DEKO3D_BLOCKS; i++)
   {
      const rhi_deko3d_block *block = &rhi_deko3d.dk_blocks[i];
      if (block->dk_mem && block->dk_cpu && at >= block->dk_cpu && at < block->dk_cpu + block->dk_size)
      {
         dkMemBlockFlushCpuCache(block->dk_mem, (uint32_t)(at - block->dk_cpu), (uint32_t)bytes);
         return;
      }
   }
}

static void *deviceallocator_map_memory(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, MemoryAccessFlags flags)
{
   (void)self;
   if (flags & MEMORY_ACCESS_READ_BIT)
      rhi_deko3d_flush(alloc, 0, alloc->size);
   return alloc->host_base;
}

static void deviceallocator_unmap_memory(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, MemoryAccessFlags flags)
{
   (void)self;
   if (flags & MEMORY_ACCESS_WRITE_BIT)
      rhi_deko3d_flush(alloc, 0, alloc->size);
}

static void deviceallocator_flush(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   (void)self;
   rhi_deko3d_flush(alloc, start, bytes);
}

static bool deviceallocator_invalidate(struct DeviceAllocator *self,
      const struct DeviceAllocation *alloc, VkDeviceSize start, VkDeviceSize bytes)
{
   (void)self;
   rhi_deko3d_flush(alloc, start, bytes);
   return true;
}

/* A texel buffer read by a shader (samplerBuffer): an image of one row in
 * the buffer's own memory. */
static BufferViewHandle device_create_buffer_view(Device *self, const BufferViewCreateInfo *view_info)
{
   const rhi_deko3d_piece *piece = RHI_DEKO3D_BUFFER(view_info->buffer)->dk_piece;
   const unsigned texel = tfl_format_block_size(view_info->format);
   const DkImageFormat format = rhi_deko3d_format(view_info->format, NULL);
   DkImageLayoutMaker maker;
   DkImageLayout layout;
   rhi_deko3d_view *v;
   BufferView *bv;
   BufferViewHandle h;
   h.data = NULL;
   if (!texel || format == DkImageFormat_None || view_info->range < texel ||
         !(v = (rhi_deko3d_view *)calloc(1, sizeof(*v))))
      return h;
   dkImageLayoutMakerDefaults(&maker, rhi_deko3d.dk_device);
   maker.type   = DkImageType_Buffer;
   maker.format = format;
   maker.dimensions[0] = (uint32_t)(view_info->range / texel);
   dkImageLayoutInitialize(&layout, &maker);
   dkImageInitialize(&v->dk_texels, &layout, piece->dk_block->dk_mem,
         piece->dk_offset + (uint32_t)view_info->offset);
   dkImageViewDefaults(&v->dk_view, &v->dk_texels);
   v->dk_texture = rhi_deko3d_descriptor_make(&v->dk_view, false);
   v->dk_storage = -1;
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
      if (RHI_DEKO3D_VIEW(self))
         rhi_deko3d_defer(&RHI_DEKO3D_VIEW(self)->dk_garbage, RHI_DEKO3D_GARBAGE_VIEW);
      object_pool_raw_free(pool, self);
   }
}

/* ------------------------------------------------------------------ */
/* Images                                                             */

static DkMsMode rhi_deko3d_samples(unsigned samples)
{
   return samples >= 8 ? DkMsMode_8x : samples >= 4 ? DkMsMode_4x
      : samples >= 2 ? DkMsMode_2x : DkMsMode_1x;
}

static rhi_deko3d_view *rhi_deko3d_view_make(const Image *image, VkFormat format,
      unsigned base_level, unsigned levels, unsigned base_layer, unsigned layers)
{
   rhi_deko3d_image *img = RHI_DEKO3D_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   const unsigned samples = ci->samples ? (unsigned)ci->samples : 1;
   rhi_deko3d_view *v = (rhi_deko3d_view *)calloc(1, sizeof(*v));
   if (!v)
      return NULL;
   if (levels == VK_REMAINING_MIP_LEVELS || base_level + levels > ci->levels)
      levels = ci->levels - base_level;
   v->dk_owner   = img;
   v->dk_texture = v->dk_storage = -1;
   dkImageViewDefaults(&v->dk_view, &img->dk_image);
   if (format != VK_FORMAT_UNDEFINED && format != ci->format)
      v->dk_view.format = rhi_deko3d_format(format, NULL);
   v->dk_view.mipLevelOffset = (uint8_t)base_level;
   v->dk_view.mipLevelCount  = (uint8_t)levels;
   if (ci->type != VK_IMAGE_TYPE_3D && ci->layers > 1)
   {
      v->dk_view.layerOffset = (uint16_t)base_layer;
      v->dk_view.layerCount  = (uint16_t)(layers == VK_REMAINING_ARRAY_LAYERS
            ? ci->layers - base_layer : layers);
   }
   if (ci->usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT))
      v->dk_texture = rhi_deko3d_descriptor_make(&v->dk_view, false);
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && samples == 1 &&
         (img->dk_caps & RHI_DEKO3D_CAN_STORE))
      v->dk_storage = rhi_deko3d_descriptor_make(&v->dk_view, true);
   return v;
}

static void rhi_deko3d_view_give(rhi_deko3d_view *v)
{
   if (v)
      rhi_deko3d_defer(&v->dk_garbage, RHI_DEKO3D_GARBAGE_VIEW);
}

static Image *rhi_deko3d_image_make(Device *self, const ImageCreateInfo *ci)
{
   const unsigned samples = ci->samples ? (unsigned)ci->samples : 1;
   const int volume = ci->type == VK_IMAGE_TYPE_3D;
   DkImageLayoutMaker maker;
   DkImageLayout layout;
   DeviceAllocation alloc;
   rhi_deko3d_image *img = (rhi_deko3d_image *)calloc(1, sizeof(*img));
   rhi_deko3d_view *view;
   Image *image;
   if (!img)
      return NULL;
   img->dk_format = rhi_deko3d_format(ci->format, &img->dk_caps);
   if (img->dk_format == DkImageFormat_None || !ci->width || !ci->height ||
         ci->width > RHI_DEKO3D_MAX_DIMENSION || ci->height > RHI_DEKO3D_MAX_DIMENSION)
      goto fail;
   dkImageLayoutMakerDefaults(&maker, rhi_deko3d.dk_device);
   maker.type   = volume ? DkImageType_3D : samples > 1 ? DkImageType_2DMS
      : ci->layers > 1 ? DkImageType_2DArray : DkImageType_2D;
   maker.format = img->dk_format;
   maker.msMode = rhi_deko3d_samples(samples);
   maker.dimensions[0] = ci->width;
   maker.dimensions[1] = ci->height;
   maker.dimensions[2] = volume ? ci->depth : ci->layers;
   maker.mipLevels     = ci->levels;
   /* (cleared as a target, copied by the 2D engine: whatever the format
    * can do, which changes nothing of the layout) */
   if (img->dk_caps & RHI_DEKO3D_CAN_RENDER)
      maker.flags |= DkImageFlags_UsageRender;
   if ((img->dk_caps & RHI_DEKO3D_CAN_STORE) && (ci->usage & VK_IMAGE_USAGE_STORAGE_BIT))
      maker.flags |= DkImageFlags_UsageLoadStore;
   if ((img->dk_caps & RHI_DEKO3D_CAN_2D) && !volume)
      maker.flags |= DkImageFlags_Usage2DEngine;
   dkImageLayoutInitialize(&layout, &maker);
   if (!(img->dk_piece = rhi_deko3d_memory_take(RHI_DEKO3D_MEMORY_IMAGE,
               dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout))))
      goto fail;
   dkImageInitialize(&img->dk_image, &layout, img->dk_piece->dk_block->dk_mem, img->dk_piece->dk_offset);
   img->dk_width  = ci->width;
   img->dk_height = ci->height;
   img->dk_samples_x = samples >= 8 ? 4 : samples >= 2 ? 2 : 1;
   img->dk_samples_y = samples >= 4 ? 2 : 1;
   if (samples > 1 && !rhi_deko3d_is_depth(ci->format))
   {
      /* deko3d's copy does not count samples. The memory is laid out as
       * that of an image with a texel for every sample, so it is copied
       * as one. */
      maker.type   = DkImageType_2D;
      maker.msMode = DkMsMode_1x;
      maker.dimensions[0] = ci->width * img->dk_samples_x;
      maker.dimensions[1] = ci->height * img->dk_samples_y;
      maker.dimensions[2] = 1;
      dkImageLayoutInitialize(&layout, &maker);
      dkImageInitialize(&img->dk_samples, &layout, img->dk_piece->dk_block->dk_mem,
            img->dk_piece->dk_offset);
   }
   memset(&alloc, 0, sizeof(alloc));
   image = (Image *)object_pool_raw_allocate(&self->handle_pool.images);
   image_init(image, self, (VkImage)(uintptr_t)img, VK_NULL_HANDLE, &alloc, ci);
   view = rhi_deko3d_view_make(image, ci->format, 0, ci->levels, 0, ci->layers);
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
fail:
   LOGE("[deko3d] image %ux%u format %d failed\n", ci->width, ci->height, (int)ci->format);
   free(img);
   return NULL;
}

/* Texels at @from into a level of an image. */
static void rhi_deko3d_copy_in(CommandBuffer *cb, const Image *image, const VkImageSubresourceLayers *to,
      DkGpuAddr from, uint32_t row_bytes, const DkImageRect *rect)
{
   rhi_deko3d_image *img = RHI_DEKO3D_IMAGE(image);
   DkImageView view;
   DkCopyBuf src;
   dkImageViewDefaults(&view, &img->dk_image);
   view.mipLevelOffset = (uint8_t)to->mipLevel;
   view.mipLevelCount  = 1;
   src.addr        = from;
   src.rowLength   = row_bytes;
   src.imageHeight = 0;
   rhi_deko3d_image_use(cb, img, RHI_DEKO3D_USE_COPY_TO, 0);
   dkCmdBufCopyBufferToImage(RHI_DEKO3D_LIST(cb)->dk_cmdbuf, &src, &view, rect, 0);
   rhi_deko3d.dk_serial++;
}

/* Bytes in a row of @width texels, and rows of blocks in @height. */
static uint32_t rhi_deko3d_row_bytes(VkFormat format, uint32_t width, uint32_t height, uint32_t *rows)
{
   uint32_t block_w = 1, block_h = 1;
   tfl_format_block_dim(format, &block_w, &block_h);
   *rows = (height + block_h - 1) / block_h;
   return (width + block_w - 1) / block_w * tfl_format_block_size(format);
}

static ImageHandle device_create_image(Device *self, const ImageCreateInfo *create_info,
      const ImageInitialData *initial)
{
   Image *image = rhi_deko3d_image_make(self, create_info);
   if (image && initial && initial[0].data)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned level, row, slice;
      for (level = 0; cbh_get(&cmd) && level < create_info->levels && initial[level].data; level++)
      {
         const uint8_t *data = (const uint8_t *)initial[level].data;
         VkImageSubresourceLayers to;
         DkImageRect rect;
         DkGpuAddr address = 0;
         uint32_t rows, bytes, stride, tall;
         uint8_t *up;
         memset(&to, 0, sizeof(to));
         memset(&rect, 0, sizeof(rect));
         to.mipLevel = level;
         rect.width  = create_info->width >> level ? create_info->width >> level : 1;
         rect.height = create_info->height >> level ? create_info->height >> level : 1;
         rect.depth  = 1;
         if (create_info->type == VK_IMAGE_TYPE_3D && create_info->depth >> level)
            rect.depth = create_info->depth >> level;
         bytes  = rhi_deko3d_row_bytes(create_info->format, rect.width, rect.height, &rows);
         stride = initial[level].row_length ? rhi_deko3d_row_bytes(create_info->format,
               initial[level].row_length, rect.height, &tall) : bytes;
         tall   = rows;
         if (initial[level].image_height)
            rhi_deko3d_row_bytes(create_info->format, rect.width, initial[level].image_height, &tall);
         if (!(up = (uint8_t *)rhi_deko3d_upload(bytes * rows * rect.depth, 256, &address)))
            break;
         for (slice = 0; slice < rect.depth; slice++)
            for (row = 0; row < rows; row++)
               memcpy(up + (slice * rows + row) * bytes, data + (slice * tall + row) * stride, bytes);
         rhi_deko3d_copy_in(cbh_get(&cmd), image, &to, address, bytes, &rect);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

/* (the GPU reads the texels where they are; the buffer waits for it as
 * any other that is let go of) */
static ImageHandle device_create_image_from_staging_buffer(Device *self,
      const ImageCreateInfo *create_info, const InitialImageBuffer *buffer)
{
   Image *image = rhi_deko3d_image_make(self, create_info);
   const Buffer *src = bh_get(&buffer->buffer);
   if (image && src)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned i;
      for (i = 0; cbh_get(&cmd) && i < buffer->num_blits; i++)
      {
         const VkBufferImageCopy *c = &buffer->blits[i];
         DkImageRect rect;
         uint32_t rows;
         rect.x = (uint32_t)c->imageOffset.x;
         rect.y = (uint32_t)c->imageOffset.y;
         rect.z = 0;
         rect.width  = c->imageExtent.width;
         rect.height = c->imageExtent.height;
         rect.depth  = 1;
         rhi_deko3d_copy_in(cbh_get(&cmd), image, &c->imageSubresource,
               RHI_DEKO3D_BUFFER(src)->dk_gpu + c->bufferOffset,
               rhi_deko3d_row_bytes(create_info->format,
                  c->bufferRowLength ? c->bufferRowLength : c->imageExtent.width,
                  c->imageExtent.height, &rows), &rect);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

static ImageViewHandle device_create_image_view(Device *self, const ImageViewCreateInfo *create_info)
{
   ImageViewHandle h;
   rhi_deko3d_view *view = rhi_deko3d_view_make(create_info->image, create_info->format,
         create_info->base_level, create_info->levels, create_info->base_layer, create_info->layers);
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
      rhi_deko3d_view_give(RHI_DEKO3D_VIEW(self));
      object_pool_raw_free(pool, self);
   }
}

static void image_release_reference(struct Image *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.images;
      if (self->view.data)
         imageview_release_reference(self->view.data);
      if (RHI_DEKO3D_IMAGE(self))
         rhi_deko3d_defer(&RHI_DEKO3D_IMAGE(self)->dk_garbage, RHI_DEKO3D_GARBAGE_IMAGE);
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
   uint32_t caps = 0;
   (void)self; (void)tiling;
   if (rhi_deko3d_format(format, &caps) == DkImageFormat_None)
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) && !(caps & RHI_DEKO3D_CAN_FILTER))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) &&
         (!(caps & RHI_DEKO3D_CAN_RENDER) || rhi_deko3d_is_depth(format)))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) && !(caps & RHI_DEKO3D_CAN_BLEND))
      return false;
   if ((required & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) && !rhi_deko3d_is_depth(format))
      return false;
   if ((required & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && !(caps & RHI_DEKO3D_CAN_STORE))
      return false;
   if ((required & (VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT)) &&
         !(caps & RHI_DEKO3D_CAN_2D))
      return false;
   return true;
}

static bool device_get_image_format_properties(Device *self, VkFormat format,
      VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage,
      VkImageCreateFlags flags, VkImageFormatProperties *properties)
{
   uint32_t caps = 0;
   (void)self; (void)type; (void)tiling; (void)usage; (void)flags;
   if (rhi_deko3d_format(format, &caps) == DkImageFormat_None)
      return false;
   memset(properties, 0, sizeof(*properties));
   properties->maxExtent.width = properties->maxExtent.height = RHI_DEKO3D_MAX_DIMENSION;
   properties->maxExtent.depth = 2048;
   properties->maxMipLevels = 15;
   properties->maxArrayLayers = 2048;
   properties->sampleCounts = VK_SAMPLE_COUNT_1_BIT;
   /* Not 8: the 2D engine, which resolves, averages four samples of them
    * (commandbuffer_resolve_image). */
   if (caps & RHI_DEKO3D_CAN_RENDER)
      properties->sampleCounts |= VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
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
   RHI_DEKO3D_LIST(self)->dk_bindings_dirty = 1;
}

/* A list may run after any other: it sets everything it draws with. */
static CommandBufferHandle device_request_command_buffer(Device *self, CommandBufferType type)
{
   CommandBufferHandle h;
   rhi_deko3d_list *cs;
   DkColorWriteState writes;
   DkViewportSwizzle down;
   unsigned i, j;
   h.data = NULL;
   for (i = 0; i < RHI_DEKO3D_LISTS; i++)
      if (!rhi_deko3d.dk_list_busy[i])
         break;
   if (i == RHI_DEKO3D_LISTS)
   {
      LOGE("[deko3d] out of command lists\n");
      return h;
   }
   rhi_deko3d.dk_list_busy[i] = 1;
   h.data = &rhi_deko3d.dk_cmds[i];
   cs     = &rhi_deko3d.dk_lists[i];
   memset(h.data, 0, sizeof(*h.data));
   memset(cs, 0, sizeof(*cs));
   cs->dk_cmdbuf = rhi_deko3d_cur()->dk_now[i];
   rhi_deko3d_list_room(cs, 3);
   for (i = 0; i < RHI_DEKO3D_NUM_STAGES; i++)
   {
      for (j = 0; j < VULKAN_NUM_BINDINGS; j++)
         cs->dk_textures[i][j] = ~(DkResHandle)0;
      for (j = 0; j < DK_NUM_IMAGE_BINDINGS; j++)
         cs->dk_images[i][j] = ~(DkResHandle)0;
   }
   h.data->device = self;
   h.data->cmd = (VkCommandBuffer)cs->dk_cmdbuf;
   h.data->type = type;
   counter_init(&h.data->reference_count);

   dkCmdBufBindImageDescriptorSet(cs->dk_cmdbuf, rhi_deko3d.dk_descriptor_memory->dk_gpu,
         RHI_DEKO3D_DESCRIPTORS);
   dkCmdBufBindSamplerDescriptorSet(cs->dk_cmdbuf, rhi_deko3d.dk_descriptor_memory->dk_gpu +
         RHI_DEKO3D_DESCRIPTORS * sizeof(DkImageDescriptor), StockSampler_Count);
   dkColorWriteStateDefaults(&writes);
   dkCmdBufBindColorWriteState(cs->dk_cmdbuf, &writes);
   /* The device's origin is the upper left, with clip space's y up: turned
    * over, y is down and row 0 at -1, as Vulkan has it. */
   down.x = DkSwizzle_PositiveX;
   down.y = DkSwizzle_NegativeY;
   down.z = DkSwizzle_PositiveZ;
   down.w = DkSwizzle_PositiveW;
   dkCmdBufSetViewportSwizzles(cs->dk_cmdbuf, 0, &down, 1);
   commandbuffer_begin_context(h.data);
   return h;
}

static void commandbuffer_release_reference(struct CommandBuffer *self)
{
   if (counter_release(&self->reference_count))
   {
      /* Dropped without a submit: what it holds is not run. */
      const unsigned i = (unsigned)(self - rhi_deko3d.dk_cmds);
      if (rhi_deko3d.dk_list_busy[i])
      {
         dkCmdBufFinishList(rhi_deko3d.dk_lists[i].dk_cmdbuf);
         rhi_deko3d.dk_list_busy[i] = 0;
      }
   }
}

static void device_submit(Device *self, CommandBufferHandle *cmd, Fence *fence,
      unsigned semaphore_count, Semaphore *semaphores)
{
   CommandBuffer *cb = cbh_get(cmd);
   unsigned i;
   (void)semaphore_count; (void)semaphores;
   if (!cb)
      return;
   /* The fence is the 3D engine's to signal, which does not wait for the copy
    * and 2D engines by itself. */
   if (RHI_DEKO3D_LIST(cb)->dk_copied)
      rhi_deko3d_barrier(RHI_DEKO3D_LIST(cb), RHI_DEKO3D_ORDER_ALL,
            DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
   for (i = 0; i < RHI_DEKO3D_LIST(cb)->dk_num_parts; i++)
      dkQueueSubmitCommands(rhi_deko3d.dk_queue, RHI_DEKO3D_LIST(cb)->dk_parts[i]);
   dkQueueSubmitCommands(rhi_deko3d.dk_queue, dkCmdBufFinishList(RHI_DEKO3D_LIST(cb)->dk_cmdbuf));
   rhi_deko3d.dk_submission++;
   /* (the GPU's cache is written back with it: the CPU may read what the
    * list wrote, and the frontend's queue the frame) */
   dkQueueSignalFence(rhi_deko3d.dk_queue,
         &rhi_deko3d.dk_fences[rhi_deko3d.dk_submission % RHI_DEKO3D_FENCES], true);
   /* Handed to the GPU here, each on its own: the GPU's caches are emptied
    * between flushes, which is what shows it what the CPU has written. */
   dkQueueFlush(rhi_deko3d.dk_queue);
   if (dkQueueIsInErrorState(rhi_deko3d.dk_queue))
      self->submission_failed = true;
   rhi_deko3d_cur()->dk_submission = rhi_deko3d.dk_submission;
   rhi_deko3d.dk_list_busy[cb - rhi_deko3d.dk_cmds] = 0;
   cmd->data = NULL;
   if (fence)
   {
      FenceHolder *holder = (FenceHolder *)object_pool_raw_allocate(&self->handle_pool.fences);
      holder->device = self;
      holder->fence = (VkFence)(uintptr_t)rhi_deko3d.dk_submission;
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
   if (!rhi_deko3d_wait(rhi_deko3d.dk_submission))
      self->submission_failed = true;
}

/* The readback's wait. */
static bool fence_wait(Fence *fence)
{
   FenceHolder *holder = fence_get(fence);
   return holder && rhi_deko3d_wait((uint64_t)(uintptr_t)holder->fence);
}

static void fenceholder_release_reference(struct FenceHolder *self)
{
   if (counter_release(&self->reference_count))
      object_pool_raw_free(&self->device->handle_pool.fences, self);
}

/* A frame context's lists, empty again and each with its own memory. */
static void rhi_deko3d_lists_reset(unsigned frame)
{
   rhi_deko3d_frame *f = &rhi_deko3d.dk_frames[frame];
   unsigned i;
   /* (these get memory of the frame's when they are used again) */
   for (i = 0; i < f->dk_spares_used; i++)
      dkCmdBufClear(f->dk_spare_cmdbufs[i]);
   f->dk_spares_used = 0;
   for (i = 0; i < RHI_DEKO3D_LISTS; i++)
   {
      DkCmdBuf cmdbuf = f->dk_now[i] = f->dk_cmdbufs[i];
      f->dk_list_pieces[i] = 0;
      dkCmdBufClear(cmdbuf);
      dkCmdBufAddMemory(cmdbuf, rhi_deko3d.dk_list_memory->dk_mem,
            (frame * RHI_DEKO3D_LISTS + i) * RHI_DEKO3D_LIST_BYTES, RHI_DEKO3D_LIST_BYTES);
   }
}

/* The next frame context: wait for its last use, take back what it held. */
static void rhi_deko3d_next_frame(void)
{
   rhi_deko3d_frame *f;
   rhi_deko3d.dk_frame = (rhi_deko3d.dk_frame + 1) % RHI_DEKO3D_FRAMES;
   f = rhi_deko3d_cur();
   if (!rhi_deko3d_wait(f->dk_submission) && rhi_deko3d.dk_owner)
      rhi_deko3d.dk_owner->submission_failed = true;
   rhi_deko3d_collect(f);
   f->dk_upload_used  = 0;
   f->dk_upload_block = 0;
   rhi_deko3d_lists_reset(rhi_deko3d.dk_frame);
   if (rhi_deko3d.dk_owner)
      rhi_deko3d.dk_owner->frame_context_index = rhi_deko3d.dk_frame;
}

/* ------------------------------------------------------------------ */
/* Programs                                                           */

/* The shared renderer names a module by its SPIR-V (VK_SPIRV(name), an
 * offset into Vulkan's pack); the table here has the modules in the order
 * modules.h has them. */
static int rhi_deko3d_module(const uint32_t *code)
{
   static const unsigned rhi_deko3d_modules[] = {
#define VK_SPIRV_MODULE(name, file) VK_SPIRV_OFF_##name,
#include "shaders_vulkan/prebuilt/modules.h"
#undef VK_SPIRV_MODULE
   };
   typedef char rhi_deko3d_modules_are_the_table[
      sizeof(rhi_deko3d_modules) / sizeof(rhi_deko3d_modules[0]) == RHI_DEKO3D_NUM_SHADERS ? 1 : -1];
   const unsigned offset = (unsigned)(code - vk_spirv_words);
   unsigned i;
   (void)sizeof(rhi_deko3d_modules_are_the_table);
   for (i = 0; i < RHI_DEKO3D_NUM_SHADERS; i++)
      if (rhi_deko3d_modules[i] == offset)
         return rhi_deko3d_shader_infos[i].size ? (int)i : -1;
   return -1;
}

/* A program is made once however many renderers ask for it. */
static Program *rhi_deko3d_request_program(Device *self, int vertex, int fragment, int compute)
{
   rhi_deko3d_program *p;
   int places[RHI_DEKO3D_NUM_STAGES];
   unsigned stage, i;
   for (p = rhi_deko3d.dk_programs; p; p = p->dk_next_program)
      if (p->dk_vertex == vertex && p->dk_fragment == fragment && p->dk_compute == compute)
         return &p->base;
   if ((compute < 0 && (vertex < 0 || fragment < 0)) ||
         !(p = (rhi_deko3d_program *)calloc(1, sizeof(*p))))
   {
      LOGE("[deko3d] no shader for a program (%d, %d, %d)\n", vertex, fragment, compute);
      return NULL;
   }
   p->base.device = self;
   places[RHI_DEKO3D_STAGE_VERTEX]   = p->dk_vertex   = vertex;
   places[RHI_DEKO3D_STAGE_FRAGMENT] = p->dk_fragment = fragment;
   places[RHI_DEKO3D_STAGE_COMPUTE]  = p->dk_compute  = compute;
   for (stage = 0; stage < RHI_DEKO3D_NUM_STAGES; stage++)
   {
      const struct rhi_deko3d_shader_info *info;
      if (places[stage] < 0)
         continue;
      info = &rhi_deko3d_shader_infos[places[stage]];
      for (i = 0; i < info->num_specs; i++)
         p->dk_spec_defaults[info->specs[i].id] = info->specs[i].value;
      for (i = 0; i < info->num_bindings; i++)
         if (info->bindings[i].kind == RHI_DEKO3D_BIND_SPEC)
            p->dk_reads_spec |= (uint8_t)(1u << stage);
         else if (info->bindings[i].kind == RHI_DEKO3D_BIND_PUSH)
            p->dk_reads_push |= (uint8_t)(1u << stage);
   }
   p->dk_next_program = rhi_deko3d.dk_programs;
   rhi_deko3d.dk_programs = p;
   return &p->base;
}

static Program *device_request_program_graphics_code(Device *self,
      const uint32_t *vertex_data, size_t vertex_size, const ShaderModuleInfo *vertex_info,
      const uint32_t *fragment_data, size_t fragment_size, const ShaderModuleInfo *fragment_info)
{
   (void)vertex_size; (void)vertex_info; (void)fragment_size; (void)fragment_info;
   return rhi_deko3d_request_program(self, rhi_deko3d_module(vertex_data), rhi_deko3d_module(fragment_data), -1);
}

static Program *device_request_program_compute_code(Device *self,
      const uint32_t *compute_data, size_t compute_size, const ShaderModuleInfo *compute_info)
{
   (void)compute_size; (void)compute_info;
   return rhi_deko3d_request_program(self, -1, -1, rhi_deko3d_module(compute_data));
}

static void commandbuffer_set_program(struct CommandBuffer *self, Program *program)
{
   if (self->current_program == program)
      return;
   self->current_program = program;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_PIPELINE_BIT |
         COMMAND_BUFFER_DIRTY_PUSH_CONSTANTS_BIT | COMMAND_BUFFER_DYNAMIC_BITS);
   self->dirty_sets = ~0u;
   RHI_DEKO3D_LIST(self)->dk_bindings_dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Bindings                                                           */

static void rhi_deko3d_set_image(CommandBuffer *cb, unsigned set, unsigned binding,
      const ImageView *view, unsigned kind, StockSampler sampler)
{
   ResourceBinding *b = &cb->bindings.bindings[set][binding];
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(cb);
   b->image.fp.imageView = (VkImageView)(uintptr_t)view;
   b->image.fp.sampler = VK_NULL_HANDLE;
   cs->dk_slot_kind[set][binding]    = (uint8_t)kind;
   cs->dk_slot_sampler[set][binding] = (uint8_t)sampler;
   cs->dk_bindings_dirty = 1;
}

static void commandbuffer_set_texture_view_stock(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view, StockSampler stock)
{
   rhi_deko3d_set_image(self, set, binding, view, RHI_DEKO3D_SLOT_TEXTURE, stock);
}

static void commandbuffer_set_storage_texture(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view)
{
   rhi_deko3d_set_image(self, set, binding, view, RHI_DEKO3D_SLOT_STORAGE_IMAGE, StockSampler_NearestClamp);
}

static void commandbuffer_set_buffer_view(struct CommandBuffer *self, unsigned set,
      unsigned binding, const BufferView *view)
{
   self->bindings.bindings[set][binding].buffer_view = (VkBufferView)(uintptr_t)view;
   RHI_DEKO3D_LIST(self)->dk_slot_kind[set][binding] = RHI_DEKO3D_SLOT_BUFFER_VIEW;
   RHI_DEKO3D_LIST(self)->dk_bindings_dirty = 1;
}

static void commandbuffer_set_storage_buffer(struct CommandBuffer *self, unsigned set,
      unsigned binding, const Buffer *buffer, VkDeviceSize offset, VkDeviceSize range)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->buffer.buffer = (VkBuffer)(uintptr_t)buffer;
   b->buffer.offset = offset;
   b->buffer.range = range;
   RHI_DEKO3D_LIST(self)->dk_slot_kind[set][binding] = RHI_DEKO3D_SLOT_STORAGE_BUFFER;
   RHI_DEKO3D_LIST(self)->dk_bindings_dirty = 1;
}

/* The attachment itself (commandbuffer_pixel_barrier). */
static void commandbuffer_set_input_attachments(struct CommandBuffer *self, unsigned set,
      unsigned start_binding)
{
   rhi_deko3d_set_image(self, set, start_binding, RHI_DEKO3D_LIST(self)->dk_color[0],
         RHI_DEKO3D_SLOT_TEXTURE, StockSampler_NearestClamp);
}

static bool device_input_attachment_is_copy(void) { return false; }
static bool device_can_sample_render_target(void) { return true; }
static unsigned device_frame_context_count(const Device *self) { (void)self; return RHI_DEKO3D_FRAMES; }
/* The hardware can; the renderer draws those texels instead, as it does on
 * D3D, until the compute passes can be tried on it. */
static bool device_can_store_multisampled(void) { return false; }
static bool device_can_load_own_stores(void) { return true; }
static bool device_can_blit_images(void) { return true; }
static void device_set_blit_program(Device *self, Program *program) { (void)self; (void)program; }
static void device_set_feedback_copy_program(Device *self, Program *program) { (void)self; (void)program; }
static void device_prepare_input_attachment(Device *self, const Image *image) { (void)self; (void)image; }

static void commandbuffer_set_input_attachment_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   (void)self; (void)rect;
}

static void commandbuffer_set_self_read_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   (void)self; (void)rect;
}

static void commandbuffer_host_buffer_reads(struct CommandBuffer *self,
      const Buffer *buffer, VkDeviceSize offset, VkDeviceSize size)
{
   (void)self; (void)buffer; (void)offset; (void)size;
}

/* DKSH shaders are the GPU's own code and state is set by commands: there
 * is nothing to be made ahead of a draw. */
static unsigned device_prepares_pipelines(Device *self) { (void)self; return DEVICE_PREPARES_NOTHING; }
static void device_prepared_in_use(Device *self) { (void)self; }
static void commandbuffer_prepare_begin(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_target(struct CommandBuffer *self, const PrepareTarget *target)
{
   (void)self; (void)target;
}
static void commandbuffer_prepare_draw(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_dispatch(struct CommandBuffer *self) { (void)self; }
static void commandbuffer_prepare_end(struct CommandBuffer *self) { (void)self; }

static void *commandbuffer_allocate_constant_data(struct CommandBuffer *self, unsigned set,
      unsigned binding, VkDeviceSize size)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   const uint32_t bytes = ((uint32_t)size + DK_UNIFORM_BUF_ALIGNMENT - 1) &
      ~(uint32_t)(DK_UNIFORM_BUF_ALIGNMENT - 1);
   void *p = rhi_deko3d_upload(bytes, DK_UNIFORM_BUF_ALIGNMENT, &cs->dk_constants[set][binding]);
   cs->dk_constant_bytes[set][binding] = p ? bytes : 0;
   cs->dk_bindings_dirty = 1;
   return p;
}

static void rhi_deko3d_set_vertices(CommandBuffer *cb, uint32_t binding, DkGpuAddr address,
      uint32_t bytes, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   DkBufExtents *v = &RHI_DEKO3D_LIST(cb)->dk_vertices[binding];
   v->addr = address;
   v->size = bytes;
   if (cb->vbo.strides[binding] != stride || cb->vbo.input_rates[binding] != step_rate)
      commandbuffer_set_dirty(cb, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   cb->vbo.strides[binding] = stride;
   cb->vbo.input_rates[binding] = step_rate;
   cb->dirty_vbos |= 1u << binding;
}

static void *commandbuffer_allocate_vertex_data(struct CommandBuffer *self, unsigned binding,
      VkDeviceSize size, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   DkGpuAddr address = 0;
   void *p = rhi_deko3d_upload((uint32_t)size, 16, &address);
   if (p)
      rhi_deko3d_set_vertices(self, binding, address, (uint32_t)size, stride, step_rate);
   return p;
}

static uint32_t *commandbuffer_allocate_index_data(struct CommandBuffer *self, uint32_t count)
{
   return (uint32_t *)rhi_deko3d_upload(count * 4, 16, &RHI_DEKO3D_LIST(self)->dk_indices);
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
   rhi_deko3d_set_vertices(self, binding, RHI_DEKO3D_BUFFER(buffer)->dk_gpu + offset,
         (uint32_t)(buffer->info.size - offset), stride, step_rate);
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
/* State                                                              */

static DkBlendFactor rhi_deko3d_blend_factor(unsigned factor)
{
   switch (factor)
   {
      case VK_BLEND_FACTOR_ZERO:                     return DkBlendFactor_Zero;
      case VK_BLEND_FACTOR_SRC_COLOR:                return DkBlendFactor_SrcColor;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:      return DkBlendFactor_InvSrcColor;
      case VK_BLEND_FACTOR_DST_COLOR:                return DkBlendFactor_DstColor;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR:      return DkBlendFactor_InvDstColor;
      case VK_BLEND_FACTOR_SRC_ALPHA:                return DkBlendFactor_SrcAlpha;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:      return DkBlendFactor_InvSrcAlpha;
      case VK_BLEND_FACTOR_DST_ALPHA:                return DkBlendFactor_DstAlpha;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:      return DkBlendFactor_InvDstAlpha;
      case VK_BLEND_FACTOR_CONSTANT_COLOR:           return DkBlendFactor_ConstColor;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: return DkBlendFactor_InvConstColor;
      case VK_BLEND_FACTOR_CONSTANT_ALPHA:           return DkBlendFactor_ConstAlpha;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return DkBlendFactor_InvConstAlpha;
      case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE:       return DkBlendFactor_SrcAlphaSaturate;
      default: break;
   }
   return DkBlendFactor_One;
}

static DkBlendOp rhi_deko3d_blend_op(unsigned op)
{
   switch (op)
   {
      case VK_BLEND_OP_SUBTRACT:         return DkBlendOp_Sub;
      case VK_BLEND_OP_REVERSE_SUBTRACT: return DkBlendOp_RevSub;
      case VK_BLEND_OP_MIN:              return DkBlendOp_Min;
      case VK_BLEND_OP_MAX:              return DkBlendOp_Max;
      default: break;
   }
   return DkBlendOp_Add;
}

#ifndef RHI_DRAKO3D
/* deko3d (0.5.0 and before) gives the GPU the colour's destination factor
 * for the alpha's as well (dkCmdBufBindBlendStates, gpu_3d_state.cpp). The
 * renderer keeps the mask bit in the alpha and blends it apart from the
 * colour, so where the two differ the register is written again here: the
 * 3D engine's IndependentBlend[target].FuncAlphaDst. A deko3d that has it
 * right is given what it wrote already. */
static void rhi_deko3d_fix_alpha_factor(DkCmdBuf cmdbuf, unsigned target, DkBlendFactor factor)
{
   uint32_t words[2];
   words[0] = (1u << 29) | (1u << 16) | (0x780u + 8u * target + 6u);
   words[1] = ((uint32_t)factor & 0x1fu) | (((uint32_t)factor & 0x20u) ? 0xc000u : 0u);
   dkCmdBufReplayCmds(cmdbuf, words, 2);
}
#endif

/* The state Vulkan makes a pipeline of. */
static void rhi_deko3d_bind_state(CommandBuffer *cb, rhi_deko3d_list *cs)
{
   PipelineState now = cb->static_state, last;
   const State *st = &now.state, *was = &last.state;
   const uint8_t depth = cs->dk_depth != NULL;
   const int all = !cs->dk_state_set;
   memcpy(last.words, cs->dk_state_words, sizeof(cs->dk_state_words));
   if (all || st->cull_mode != was->cull_mode)
   {
      DkRasterizerState raster;
      dkRasterizerStateDefaults(&raster);
      raster.cullMode = st->cull_mode == VK_CULL_MODE_BACK_BIT ? DkFace_Back
         : st->cull_mode == VK_CULL_MODE_FRONT_BIT ? DkFace_Front : DkFace_None;
      /* (as seen with row 0 at the top, which is Vulkan's too) */
      raster.frontFace = DkFrontFace_CCW;
      raster.provokingVertex = DkProvokingVertex_First;
      dkCmdBufBindRasterizerState(cs->dk_cmdbuf, &raster);
   }
   if (all || cs->dk_state_depth != depth || st->depth_test != was->depth_test ||
         st->depth_write != was->depth_write || st->depth_compare != was->depth_compare)
   {
      DkDepthStencilState ds;
      dkDepthStencilStateDefaults(&ds);
      ds.depthTestEnable  = depth && (st->depth_test || st->depth_write);
      ds.depthWriteEnable = depth && st->depth_write;
      ds.depthCompareOp   = st->depth_test ? (DkCompareOp)(st->depth_compare + 1) : DkCompareOp_Always;
      dkCmdBufBindDepthStencilState(cs->dk_cmdbuf, &ds);
   }
   if (all || cs->dk_state_samples != cs->dk_samples || st->alpha_to_coverage != was->alpha_to_coverage)
   {
      DkMultisampleState ms;
      dkMultisampleStateDefaults(&ms);
      ms.mode = ms.rasterizerMode = rhi_deko3d_samples(cs->dk_samples);
      ms.alphaToCoverageEnable = st->alpha_to_coverage;
      dkMultisampleStateSetLocations(&ms, NULL, 0);
      dkCmdBufBindMultisampleState(cs->dk_cmdbuf, &ms);
   }
   if (all || st->blend_enable != was->blend_enable)
   {
      DkColorState color;
      dkColorStateDefaults(&color);
      color.blendEnableMask = st->blend_enable ? 0xff : 0;
      dkCmdBufBindColorState(cs->dk_cmdbuf, &color);
   }
   /* (factors are set only for a draw that blends, and are then this
    * list's until another sets its own) */
   if (st->blend_enable && (all || !was->blend_enable ||
            st->src_color_blend != was->src_color_blend || st->dst_color_blend != was->dst_color_blend ||
            st->src_alpha_blend != was->src_alpha_blend || st->dst_alpha_blend != was->dst_alpha_blend ||
            st->color_blend_op != was->color_blend_op || st->alpha_blend_op != was->alpha_blend_op))
   {
      DkBlendState blend[VULKAN_NUM_ATTACHMENTS];
      const unsigned num = cs->dk_num_color ? cs->dk_num_color : 1;
      unsigned i;
      dkBlendStateDefaults(&blend[0]);
      dkBlendStateSetOps(&blend[0], rhi_deko3d_blend_op(st->color_blend_op),
            rhi_deko3d_blend_op(st->alpha_blend_op));
      dkBlendStateSetFactors(&blend[0], rhi_deko3d_blend_factor(st->src_color_blend),
            rhi_deko3d_blend_factor(st->dst_color_blend), rhi_deko3d_blend_factor(st->src_alpha_blend),
            rhi_deko3d_blend_factor(st->dst_alpha_blend));
      for (i = 1; i < num; i++)
         blend[i] = blend[0];
      dkCmdBufBindBlendStates(cs->dk_cmdbuf, 0, blend, num);
#ifndef RHI_DRAKO3D
      if (st->dst_alpha_blend != st->dst_color_blend)
         for (i = 0; i < num; i++)
            rhi_deko3d_fix_alpha_factor(cs->dk_cmdbuf, i, blend[0].dstAlphaBlendFactor);
#endif
   }
   switch (st->topology)
   {
      case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:     cs->dk_primitive = DkPrimitive_Points; break;
      case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:      cs->dk_primitive = DkPrimitive_Lines; break;
      case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:     cs->dk_primitive = DkPrimitive_LineStrip; break;
      case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: cs->dk_primitive = DkPrimitive_TriangleStrip; break;
      default:                                   cs->dk_primitive = DkPrimitive_Triangles; break;
   }
   memcpy(cs->dk_state_words, now.words, sizeof(cs->dk_state_words));
   cs->dk_state_set     = 1;
   cs->dk_state_depth   = depth;
   cs->dk_state_samples = (uint8_t)cs->dk_samples;
}

static bool rhi_deko3d_vertex_format(VkFormat format, DkVtxAttribState *out)
{
   switch (format)
   {
#define RHI_DEKO3D_ATTRIB(vk, bits, kind) \
      case VK_FORMAT_##vk: out->size = DkVtxAttribSize_##bits; out->type = DkVtxAttribType_##kind; return true
      RHI_DEKO3D_ATTRIB(R32_SFLOAT, 1x32, Float);
      RHI_DEKO3D_ATTRIB(R32G32_SFLOAT, 2x32, Float);
      RHI_DEKO3D_ATTRIB(R32G32B32_SFLOAT, 3x32, Float);
      RHI_DEKO3D_ATTRIB(R32G32B32A32_SFLOAT, 4x32, Float);
      RHI_DEKO3D_ATTRIB(R32_UINT, 1x32, Uint);
      RHI_DEKO3D_ATTRIB(R32G32_UINT, 2x32, Uint);
      RHI_DEKO3D_ATTRIB(R32G32B32_UINT, 3x32, Uint);
      RHI_DEKO3D_ATTRIB(R32G32B32A32_UINT, 4x32, Uint);
      RHI_DEKO3D_ATTRIB(R32_SINT, 1x32, Sint);
      RHI_DEKO3D_ATTRIB(R32G32B32_SINT, 3x32, Sint);
      RHI_DEKO3D_ATTRIB(R32G32B32A32_SINT, 4x32, Sint);
      RHI_DEKO3D_ATTRIB(R16_UINT, 1x16, Uint);
      RHI_DEKO3D_ATTRIB(R16G16_SFLOAT, 2x16, Float);
      RHI_DEKO3D_ATTRIB(R16G16B16A16_UINT, 4x16, Uint);
      RHI_DEKO3D_ATTRIB(R16G16B16A16_SINT, 4x16, Sint);
      RHI_DEKO3D_ATTRIB(R16G16B16A16_SFLOAT, 4x16, Float);
      RHI_DEKO3D_ATTRIB(R16G16B16A16_UNORM, 4x16, Unorm);
      RHI_DEKO3D_ATTRIB(R8G8B8A8_UINT, 4x8, Uint);
      RHI_DEKO3D_ATTRIB(R8G8B8A8_UNORM, 4x8, Unorm);
#undef RHI_DEKO3D_ATTRIB
      default: break;
   }
   return false;
}

/* The attributes the vertex shader reads and the strides. An attribute
 * nobody gives is a constant. */
static bool rhi_deko3d_bind_layout(CommandBuffer *cb, rhi_deko3d_list *cs, uint32_t reads)
{
   DkVtxAttribState attribs[VULKAN_NUM_VERTEX_ATTRIBS];
   DkVtxBufferState strides[VULKAN_NUM_VERTEX_BUFFERS];
   unsigned i;
   memset(attribs, 0, sizeof(attribs));
   memset(strides, 0, sizeof(strides));
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
   {
      const VertexAttribState *attr = &cb->attribs[i];
      if (!(reads & (1u << i)))
      {
         attribs[i].isFixed = 1;
         attribs[i].size    = DkVtxAttribSize_1x32;
         attribs[i].type    = DkVtxAttribType_Float;
         continue;
      }
      if (!rhi_deko3d_vertex_format(attr->format, &attribs[i]))
      {
         LOGE("[deko3d] vertex format %d is not known\n", (int)attr->format);
         return false;
      }
      attribs[i].bufferId = attr->binding;
      attribs[i].offset   = attr->offset;
   }
   for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
   {
      strides[i].stride  = (uint32_t)cb->vbo.strides[i];
      strides[i].divisor = cb->vbo.input_rates[i] == VK_VERTEX_INPUT_RATE_INSTANCE;
   }
   if (!cs->dk_layout_set || memcmp(attribs, cs->dk_attribs, sizeof(attribs)))
   {
      dkCmdBufBindVtxAttribState(cs->dk_cmdbuf, attribs, VULKAN_NUM_VERTEX_ATTRIBS);
      memcpy(cs->dk_attribs, attribs, sizeof(attribs));
   }
   if (!cs->dk_layout_set || memcmp(strides, cs->dk_strides, sizeof(strides)))
   {
      dkCmdBufBindVtxBufferState(cs->dk_cmdbuf, strides, VULKAN_NUM_VERTEX_BUFFERS);
      memcpy(cs->dk_strides, strides, sizeof(strides));
   }
   cs->dk_layout_set = 1;
   return true;
}

/* ------------------------------------------------------------------ */
/* Draw-time binding                                                  */

static const DkStage rhi_deko3d_stages[RHI_DEKO3D_NUM_STAGES] = {
   DkStage_Vertex, DkStage_Fragment, DkStage_Compute };

static void rhi_deko3d_bind_uniform(rhi_deko3d_list *cs, unsigned stage, unsigned slot,
      DkGpuAddr address, uint32_t bytes)
{
   DkBufExtents *is = &cs->dk_uniforms[stage][slot];
   if (is->addr == address && is->size == bytes)
      return;
   is->addr = address;
   is->size = bytes;
   dkCmdBufBindUniformBuffers(cs->dk_cmdbuf, rhi_deko3d_stages[stage], slot, is, 1);
}

/* Waits for what this work reads and writes, then binds what differs from
 * what the list has bound. */
static void rhi_deko3d_bind_stage(CommandBuffer *cb, rhi_deko3d_list *cs, unsigned stage, int place)
{
   const struct rhi_deko3d_shader_info *info = &rhi_deko3d_shader_infos[place];
   const int compute = stage == RHI_DEKO3D_STAGE_COMPUTE;
   unsigned i;
   /* (what is written first: rhi_deko3d_image_use) */
   for (i = 0; i < info->num_bindings; i++)
   {
      const struct rhi_deko3d_binding *b = &info->bindings[i];
      const ImageView *view;
      DkResHandle handle;
      if (b->kind != RHI_DEKO3D_BIND_IMAGE ||
            cs->dk_slot_kind[b->set][b->binding] != RHI_DEKO3D_SLOT_STORAGE_IMAGE)
         continue;
      view = (const ImageView *)(uintptr_t)cb->bindings.bindings[b->set][b->binding].image.fp.imageView;
      if (!view || RHI_DEKO3D_VIEW(view)->dk_storage < 0)
         continue;
      rhi_deko3d_image_use(cb, RHI_DEKO3D_VIEW(view)->dk_owner, RHI_DEKO3D_USE_STORAGE, compute);
      handle = dkMakeImageHandle((uint32_t)RHI_DEKO3D_VIEW(view)->dk_storage);
      if (handle != cs->dk_images[stage][b->slot])
      {
         cs->dk_images[stage][b->slot] = handle;
         dkCmdBufBindImages(cs->dk_cmdbuf, rhi_deko3d_stages[stage], b->slot, &handle, 1);
      }
   }
   for (i = 0; i < info->num_bindings; i++)
   {
      const struct rhi_deko3d_binding *b = &info->bindings[i];
      if (b->kind == RHI_DEKO3D_BIND_TEXTURE)
      {
         const ResourceBinding *rb = &cb->bindings.bindings[b->set][b->binding];
         const unsigned kind = cs->dk_slot_kind[b->set][b->binding];
         DkResHandle handle;
         int descriptor = -1;
         if (kind == RHI_DEKO3D_SLOT_BUFFER_VIEW)
         {
            const BufferView *view = (const BufferView *)(uintptr_t)rb->buffer_view;
            if (view)
               descriptor = RHI_DEKO3D_VIEW(view)->dk_texture;
         }
         else if (kind == RHI_DEKO3D_SLOT_TEXTURE || kind == RHI_DEKO3D_SLOT_STORAGE_IMAGE)
         {
            const ImageView *view = (const ImageView *)(uintptr_t)rb->image.fp.imageView;
            if (view)
            {
               rhi_deko3d_image_use(cb, RHI_DEKO3D_VIEW(view)->dk_owner, RHI_DEKO3D_USE_SAMPLE, compute);
               descriptor = RHI_DEKO3D_VIEW(view)->dk_texture;
            }
         }
         if (descriptor < 0)
            continue;
         handle = dkMakeTextureHandle((uint32_t)descriptor, cs->dk_slot_sampler[b->set][b->binding]);
         if (handle != cs->dk_textures[stage][b->slot])
         {
            cs->dk_textures[stage][b->slot] = handle;
            dkCmdBufBindTextures(cs->dk_cmdbuf, rhi_deko3d_stages[stage], b->slot, &handle, 1);
         }
      }
      else if (b->kind == RHI_DEKO3D_BIND_UBO)
      {
         if (cs->dk_constant_bytes[b->set][b->binding])
            rhi_deko3d_bind_uniform(cs, stage, b->slot, cs->dk_constants[b->set][b->binding],
                  cs->dk_constant_bytes[b->set][b->binding]);
      }
      else if (b->kind == RHI_DEKO3D_BIND_SSBO)
      {
         const ResourceBinding *rb = &cb->bindings.bindings[b->set][b->binding];
         const Buffer *buffer = (const Buffer *)(uintptr_t)rb->buffer.buffer;
         DkBufExtents want;
         if (cs->dk_slot_kind[b->set][b->binding] != RHI_DEKO3D_SLOT_STORAGE_BUFFER || !buffer)
            continue;
         memset(&want, 0, sizeof(want));
         want.addr = RHI_DEKO3D_BUFFER(buffer)->dk_gpu + rb->buffer.offset;
         want.size = (uint32_t)(rb->buffer.range == VK_WHOLE_SIZE
               ? buffer->info.size - rb->buffer.offset : rb->buffer.range);
         if (want.addr != cs->dk_storages[stage][b->slot].addr ||
               want.size != cs->dk_storages[stage][b->slot].size)
         {
            cs->dk_storages[stage][b->slot] = want;
            dkCmdBufBindStorageBuffers(cs->dk_cmdbuf, rhi_deko3d_stages[stage], b->slot, &want, 1);
         }
      }
   }
}

/* The specialization constants and push constants: a uniform buffer for
 * each set of values, not for each draw. */
static void rhi_deko3d_bind_values(CommandBuffer *cb, rhi_deko3d_list *cs,
      const rhi_deko3d_program *p, const uint32_t *groups)
{
   unsigned stage;
   if (p->dk_reads_spec)
   {
      uint32_t spec[RHI_DEKO3D_SPEC_WORDS];
      const uint32_t mask = cb->static_state.state.spec_constant_mask;
      memcpy(spec, p->dk_spec_defaults, sizeof(spec));
      for (stage = 0; stage < VULKAN_NUM_SPEC_CONSTANTS; stage++)
         if (mask & (1u << stage))
            spec[stage] = cb->potential_static_state.spec_constants[stage];
      if (groups)
         memcpy(spec + 32, groups, 3 * sizeof(*groups));
      if (!cs->dk_spec_at || memcmp(spec, cs->dk_spec, sizeof(spec)))
      {
         void *to = rhi_deko3d_upload(DK_UNIFORM_BUF_ALIGNMENT, DK_UNIFORM_BUF_ALIGNMENT, &cs->dk_spec_at);
         memcpy(to, spec, sizeof(spec));
         memcpy(cs->dk_spec, spec, sizeof(spec));
      }
      for (stage = 0; stage < RHI_DEKO3D_NUM_STAGES; stage++)
         if (p->dk_reads_spec & (1u << stage))
            rhi_deko3d_bind_uniform(cs, stage, 2, cs->dk_spec_at, DK_UNIFORM_BUF_ALIGNMENT);
   }
   if (p->dk_reads_push)
   {
      if (!cs->dk_push_at || memcmp(cb->bindings.push_constant_data, cs->dk_push, sizeof(cs->dk_push)))
      {
         void *to = rhi_deko3d_upload(DK_UNIFORM_BUF_ALIGNMENT, DK_UNIFORM_BUF_ALIGNMENT, &cs->dk_push_at);
         memcpy(to, cb->bindings.push_constant_data, sizeof(cs->dk_push));
         memcpy(cs->dk_push, cb->bindings.push_constant_data, sizeof(cs->dk_push));
      }
      for (stage = 0; stage < RHI_DEKO3D_NUM_STAGES; stage++)
         if (p->dk_reads_push & (1u << stage))
            rhi_deko3d_bind_uniform(cs, stage, 3, cs->dk_push_at, DK_UNIFORM_BUF_ALIGNMENT);
   }
}

static void rhi_deko3d_bind_scissor(rhi_deko3d_list *cs, const VkRect2D *rect)
{
   DkScissor scissor;
   int32_t l = rect->offset.x, t = rect->offset.y;
   int32_t r, b;
   if (cs->dk_scissor_set && !memcmp(rect, &cs->dk_scissor, sizeof(*rect)))
      return;
   r = l + (int32_t)rect->extent.width;
   b = t + (int32_t)rect->extent.height;
   if (l < 0) l = 0;
   if (t < 0) t = 0;
   if (r > RHI_DEKO3D_MAX_DIMENSION) r = RHI_DEKO3D_MAX_DIMENSION;
   if (b > RHI_DEKO3D_MAX_DIMENSION) b = RHI_DEKO3D_MAX_DIMENSION;
   if (r < l) r = l;
   if (b < t) b = t;
   scissor.x      = (uint32_t)l;
   scissor.y      = (uint32_t)t;
   scissor.width  = (uint32_t)(r - l);
   scissor.height = (uint32_t)(b - t);
   dkCmdBufSetScissors(cs->dk_cmdbuf, 0, &scissor, 1);
   cs->dk_scissor     = *rect;
   cs->dk_scissor_set = 1;
}

static bool rhi_deko3d_flush_graphics(CommandBuffer *cb)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(cb);
   const rhi_deko3d_program *p = (const rhi_deko3d_program *)cb->current_program;
   unsigned i;
   if (!p || p->dk_compute >= 0)
      return false;
   if (p != cs->dk_program_bound[0])
   {
      const DkShader *shaders[2];
      shaders[0] = &rhi_deko3d.dk_shaders[p->dk_vertex];
      shaders[1] = &rhi_deko3d.dk_shaders[p->dk_fragment];
      dkCmdBufBindShaders(cs->dk_cmdbuf, DkStageFlag_GraphicsMask, shaders, 2);
      cs->dk_program_bound[0] = p;
   }
   if (cb->dirty & (COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT | COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT |
            COMMAND_BUFFER_DIRTY_PIPELINE_BIT))
   {
      rhi_deko3d_bind_state(cb, cs);
      if (!rhi_deko3d_bind_layout(cb, cs, rhi_deko3d_shader_infos[p->dk_vertex].input_mask))
         return false;
   }
   if (!cs->dk_blend_constant_set || memcmp(cs->dk_blend_constant,
            cb->potential_static_state.blend_constants, sizeof(cs->dk_blend_constant)))
   {
      memcpy(cs->dk_blend_constant, cb->potential_static_state.blend_constants, sizeof(cs->dk_blend_constant));
      dkCmdBufSetBlendConst(cs->dk_cmdbuf, cs->dk_blend_constant[0], cs->dk_blend_constant[1],
            cs->dk_blend_constant[2], cs->dk_blend_constant[3]);
      cs->dk_blend_constant_set = 1;
   }
   if (!cs->dk_viewport_set || memcmp(&cb->viewport, &cs->dk_viewport, sizeof(cb->viewport)))
   {
      /* (Y is turned over by the list's viewport swizzle: row 0 of a target
       * is clip space's y = -1, and gl_FragCoord counts from it) */
      DkViewport vp;
      vp.x      = cb->viewport.x;
      vp.y      = cb->viewport.y;
      vp.width  = cb->viewport.width;
      vp.height = cb->viewport.height;
      vp.near   = cb->viewport.minDepth;
      vp.far    = cb->viewport.maxDepth;
      dkCmdBufSetViewports(cs->dk_cmdbuf, 0, &vp, 1);
      cs->dk_viewport     = cb->viewport;
      cs->dk_viewport_set = 1;
   }
   rhi_deko3d_bind_scissor(cs, &cb->scissor);
   for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
      if ((cb->dirty_vbos & (1u << i)) && cs->dk_vertices[i].addr)
         dkCmdBufBindVtxBuffers(cs->dk_cmdbuf, i, &cs->dk_vertices[i], 1);
   cb->dirty_vbos = 0;
   if (cs->dk_bindings_dirty)
   {
      rhi_deko3d_bind_stage(cb, cs, RHI_DEKO3D_STAGE_VERTEX, p->dk_vertex);
      rhi_deko3d_bind_stage(cb, cs, RHI_DEKO3D_STAGE_FRAGMENT, p->dk_fragment);
      cs->dk_bindings_dirty = 0;
   }
   rhi_deko3d_bind_values(cb, cs, p, NULL);
   cb->dirty = 0;
   return true;
}

static void commandbuffer_draw(struct CommandBuffer *self, uint32_t vertex_count,
      uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance)
{
   if (rhi_deko3d_flush_graphics(self))
   {
      dkCmdBufDraw(RHI_DEKO3D_LIST(self)->dk_cmdbuf, RHI_DEKO3D_LIST(self)->dk_primitive,
            vertex_count, instance_count, first_vertex, first_instance);
      rhi_deko3d.dk_serial++;
   }
}

static void commandbuffer_draw_indexed(struct CommandBuffer *self, uint32_t index_count,
      uint32_t first_index)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   if (!cs->dk_indices || !rhi_deko3d_flush_graphics(self))
      return;
   if (cs->dk_indices != cs->dk_indices_bound)
   {
      dkCmdBufBindIdxBuffer(cs->dk_cmdbuf, DkIdxFormat_Uint32, cs->dk_indices);
      cs->dk_indices_bound = cs->dk_indices;
   }
   dkCmdBufDrawIndexed(cs->dk_cmdbuf, cs->dk_primitive, index_count, 1, first_index, 0, 0);
   rhi_deko3d.dk_serial++;
}

static void commandbuffer_dispatch(struct CommandBuffer *self, uint32_t groups_x,
      uint32_t groups_y, uint32_t groups_z)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   const rhi_deko3d_program *p = (const rhi_deko3d_program *)self->current_program;
   uint32_t groups[3];
   if (!p || p->dk_compute < 0)
      return;
   if (p != cs->dk_program_bound[1])
   {
      const DkShader *shader = &rhi_deko3d.dk_shaders[p->dk_compute];
      dkCmdBufBindShaders(cs->dk_cmdbuf, DkStageFlag_Compute, &shader, 1);
      cs->dk_program_bound[1] = p;
   }
   groups[0] = groups_x;
   groups[1] = groups_y;
   groups[2] = groups_z;
   /* (each dispatch: its images are looked at again for what wrote them) */
   rhi_deko3d_bind_stage(self, cs, RHI_DEKO3D_STAGE_COMPUTE, p->dk_compute);
   rhi_deko3d_bind_values(self, cs, p, groups);
   dkCmdBufDispatchCompute(cs->dk_cmdbuf, groups_x, groups_y, groups_z);
   rhi_deko3d.dk_serial++;
}

/* ------------------------------------------------------------------ */
/* Render targets                                                     */

/* A clear is cut to the scissor: the rectangle to be cleared is that. */
static void rhi_deko3d_clear_depth(rhi_deko3d_list *cs, float depth, const VkRect2D *rect)
{
   rhi_deko3d_bind_scissor(cs, rect);
   dkCmdBufClearDepthStencil(cs->dk_cmdbuf, true, depth, 0, 0);
   rhi_deko3d.dk_serial++;
}

static void commandbuffer_begin_render_pass(struct CommandBuffer *self,
      const RenderPassInfo *info, VkSubpassContents contents)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   const DkImageView *targets[VULKAN_NUM_ATTACHMENTS];
   VkRect2D area;
   unsigned i, w = 0, h = 0;
   (void)contents;
   cs->dk_num_color = info->num_color_attachments;
   cs->dk_depth = info->depth_stencil;
   cs->dk_samples = 1;
   for (i = 0; i < info->num_color_attachments; i++)
   {
      const ImageView *v = info->color_attachments[i];
      const ImageCreateInfo *ci = &v->info.image->create_info;
      cs->dk_color[i] = v;
      rhi_deko3d_image_use(self, RHI_DEKO3D_VIEW(v)->dk_owner, RHI_DEKO3D_USE_TARGET, 0);
      targets[i] = &RHI_DEKO3D_VIEW(v)->dk_view;
      w = ci->width >> v->info.base_level;
      h = ci->height >> v->info.base_level;
      cs->dk_samples = ci->samples ? (unsigned)ci->samples : 1;
   }
   if (info->depth_stencil)
   {
      const ImageCreateInfo *ci = &info->depth_stencil->info.image->create_info;
      rhi_deko3d_image_use(self, RHI_DEKO3D_VIEW(info->depth_stencil)->dk_owner, RHI_DEKO3D_USE_TARGET, 0);
      if (!w)
      {
         w = ci->width;
         h = ci->height;
         cs->dk_samples = ci->samples ? (unsigned)ci->samples : 1;
      }
   }
   dkCmdBufBindRenderTargets(cs->dk_cmdbuf, targets, info->num_color_attachments,
         info->depth_stencil ? &RHI_DEKO3D_VIEW(info->depth_stencil)->dk_view : NULL);
   /* As Vulkan's render area: the pass clears and draws inside it only,
    * with the viewport the whole attachment (the shaders take the
    * fragment position as VRAM coordinates). */
   area = info->render_area;
   if ((uint32_t)area.offset.x > w) area.offset.x = (int32_t)w;
   if ((uint32_t)area.offset.y > h) area.offset.y = (int32_t)h;
   if (w - (uint32_t)area.offset.x < area.extent.width)  area.extent.width  = w - (uint32_t)area.offset.x;
   if (h - (uint32_t)area.offset.y < area.extent.height) area.extent.height = h - (uint32_t)area.offset.y;
   if (area.extent.width && area.extent.height)
   {
      rhi_deko3d_bind_scissor(cs, &area);
      for (i = 0; i < info->num_color_attachments; i++)
         if (info->clear_attachments & (1u << i))
         {
            dkCmdBufClearColor(cs->dk_cmdbuf, i, DkColorMask_RGBA, info->clear_color[i].float32);
            rhi_deko3d.dk_serial++;
         }
      if (info->depth_stencil && (info->op_flags & RENDER_PASS_OP_CLEAR_DEPTH_STENCIL_BIT))
         rhi_deko3d_clear_depth(cs, info->clear_depth_stencil.depth, &area);
   }
   self->viewport.x = 0.0f;
   self->viewport.y = 0.0f;
   self->viewport.width = (float)w;
   self->viewport.height = (float)h;
   self->viewport.minDepth = 0.0f;
   self->viewport.maxDepth = 1.0f;
   self->scissor = area;
   self->current_subpass = 0;
   cs->dk_in_pass = 1;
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
   RHI_DEKO3D_LIST(self)->dk_bindings_dirty = 1;
}

static void commandbuffer_end_render_pass(struct CommandBuffer *self)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   unsigned i;
   /* (written up to here; a transient depth buffer is nobody's after it) */
   rhi_deko3d.dk_serial++;
   for (i = 0; i < cs->dk_num_color; i++)
      RHI_DEKO3D_VIEW(cs->dk_color[i])->dk_owner->dk_write_serial = rhi_deko3d.dk_serial;
   if (cs->dk_depth)
   {
      RHI_DEKO3D_VIEW(cs->dk_depth)->dk_owner->dk_write_serial = rhi_deko3d.dk_serial;
      if (cs->dk_depth->info.image->create_info.domain == ImageDomain_Transient)
         dkCmdBufDiscardDepthStencil(cs->dk_cmdbuf);
   }
   cs->dk_in_pass = 0;
   cs->dk_num_color = 0;
   cs->dk_depth = NULL;
   self->framebuffer = NULL;
   self->actual_render_pass = NULL;
   commandbuffer_begin_compute(self);
}

static bool device_can_clear_depth_rects(void) { return true; }

static void commandbuffer_clear_depth_rects(struct CommandBuffer *self, VkFormat format,
      float depth, unsigned count, const VkRect2D *rects)
{
   unsigned i;
   (void)format;
   if (!RHI_DEKO3D_LIST(self)->dk_depth)
      return;
   for (i = 0; i < count; i++)
      rhi_deko3d_clear_depth(RHI_DEKO3D_LIST(self), depth, &rects[i]);
}

/* ------------------------------------------------------------------ */
/* Copies and clears                                                  */

static void commandbuffer_copy_buffer(struct CommandBuffer *self, const Buffer *dst,
      VkDeviceSize dst_offset, const Buffer *src, VkDeviceSize src_offset, VkDeviceSize size)
{
   RHI_DEKO3D_LIST(self)->dk_copied = 1;
   dkCmdBufCopyBuffer(RHI_DEKO3D_LIST(self)->dk_cmdbuf, RHI_DEKO3D_BUFFER(src)->dk_gpu + src_offset,
         RHI_DEKO3D_BUFFER(dst)->dk_gpu + dst_offset, (uint32_t)size);
   rhi_deko3d.dk_serial++;
}

static void rhi_deko3d_rect(DkImageRect *rect, const VkOffset3D *offset, uint32_t width,
      uint32_t height, uint32_t depth)
{
   rect->x      = (uint32_t)offset->x;
   rect->y      = (uint32_t)offset->y;
   rect->z      = (uint32_t)offset->z;
   rect->width  = width;
   rect->height = height;
   rect->depth  = depth;
}

static void commandbuffer_copy_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   rhi_deko3d_image *to = RHI_DEKO3D_IMAGE(dst), *from = RHI_DEKO3D_IMAGE(src);
   const int samples = to->dk_samples_x * to->dk_samples_y > 1;
   DkImageView to_view, from_view;
   DkImageRect to_rect, from_rect;
   if (!extent->width || !extent->height)
      return;
   dkImageViewDefaults(&to_view, samples ? &to->dk_samples : &to->dk_image);
   dkImageViewDefaults(&from_view, samples ? &from->dk_samples : &from->dk_image);
   rhi_deko3d_rect(&to_rect, dst_offset, extent->width, extent->height, extent->depth);
   rhi_deko3d_rect(&from_rect, src_offset, extent->width, extent->height, extent->depth);
   if (samples)
   {
      to_rect.x      *= to->dk_samples_x;
      to_rect.y      *= to->dk_samples_y;
      to_rect.width  *= to->dk_samples_x;
      to_rect.height *= to->dk_samples_y;
      from_rect.x     *= to->dk_samples_x;
      from_rect.y     *= to->dk_samples_y;
      from_rect.width  = to_rect.width;
      from_rect.height = to_rect.height;
   }
   rhi_deko3d_image_use(self, from, RHI_DEKO3D_USE_COPY_FROM, 0);
   rhi_deko3d_image_use(self, to, RHI_DEKO3D_USE_COPY_TO, 0);
   dkCmdBufCopyImage(RHI_DEKO3D_LIST(self)->dk_cmdbuf, &from_view, &from_rect, &to_view, &to_rect, 0);
   rhi_deko3d.dk_serial++;
}

static void commandbuffer_copy_image_to_buffer(struct CommandBuffer *self, const Buffer *dst,
      const Image *src, VkDeviceSize buffer_offset, const VkOffset3D *offset,
      const VkExtent3D *extent, unsigned row_length, unsigned slice_height,
      const VkImageSubresourceLayers *subresource)
{
   rhi_deko3d_image *img = RHI_DEKO3D_IMAGE(src);
   DkImageView view;
   DkImageRect rect;
   DkCopyBuf to;
   uint32_t rows;
   (void)slice_height;
   if (!extent->width || !extent->height)
      return;
   dkImageViewDefaults(&view, &img->dk_image);
   view.mipLevelOffset = (uint8_t)(subresource ? subresource->mipLevel : 0);
   view.mipLevelCount  = 1;
   rhi_deko3d_rect(&rect, offset, extent->width, extent->height, 1);
   to.addr        = RHI_DEKO3D_BUFFER(dst)->dk_gpu + buffer_offset;
   to.rowLength   = rhi_deko3d_row_bytes(src->create_info.format,
         row_length ? row_length : extent->width, extent->height, &rows);
   to.imageHeight = 0;
   rhi_deko3d_image_use(self, img, RHI_DEKO3D_USE_COPY_FROM, 0);
   dkCmdBufCopyImageToBuffer(RHI_DEKO3D_LIST(self)->dk_cmdbuf, &view, &rect, &to, 0);
   rhi_deko3d.dk_serial++;
}

/* Every level, as Vulkan's clear: each is the render target in turn. */
static void commandbuffer_clear_image(struct CommandBuffer *self, const Image *image,
      const VkClearValue *value)
{
   rhi_deko3d_list *cs = RHI_DEKO3D_LIST(self);
   rhi_deko3d_image *img = RHI_DEKO3D_IMAGE(image);
   const int depth = rhi_deko3d_is_depth(image->create_info.format);
   unsigned level;
   if (cs->dk_in_pass || !(img->dk_caps & RHI_DEKO3D_CAN_RENDER))
   {
      LOGE("[deko3d] an image could not be cleared\n");
      return;
   }
   rhi_deko3d_image_use(self, img, RHI_DEKO3D_USE_TARGET, 0);
   for (level = 0; level < image->create_info.levels; level++)
   {
      const DkImageView *target;
      DkImageView view;
      VkRect2D all;
      dkImageViewDefaults(&view, &img->dk_image);
      view.mipLevelOffset = (uint8_t)level;
      view.mipLevelCount  = 1;
      target = &view;
      all.offset.x = all.offset.y = 0;
      all.extent.width  = image->create_info.width >> level ? image->create_info.width >> level : 1;
      all.extent.height = image->create_info.height >> level ? image->create_info.height >> level : 1;
      dkCmdBufBindRenderTargets(cs->dk_cmdbuf, &target, depth ? 0 : 1, depth ? target : NULL);
      if (depth)
         rhi_deko3d_clear_depth(cs, value->depthStencil.depth, &all);
      else
      {
         rhi_deko3d_bind_scissor(cs, &all);
         dkCmdBufClearColor(cs->dk_cmdbuf, 0, DkColorMask_RGBA, value->color.uint32);
         rhi_deko3d.dk_serial++;
      }
   }
   img->dk_write_serial = rhi_deko3d.dk_serial;
}

/* The 2D engine's scaled copy. */
static void rhi_deko3d_scaled_copy(CommandBuffer *cb, const Image *dst, unsigned dst_level,
      const DkImageRect *dst_rect, const Image *src, unsigned src_level, const DkImageRect *src_rect,
      bool linear)
{
   rhi_deko3d_image *to = RHI_DEKO3D_IMAGE(dst), *from = RHI_DEKO3D_IMAGE(src);
   DkImageView to_view, from_view;
   if (!(to->dk_caps & from->dk_caps & RHI_DEKO3D_CAN_2D))
   {
      if (!rhi_deko3d.dk_blit_warned)
         LOGE("[deko3d] an image could not be copied by the 2D engine\n");
      rhi_deko3d.dk_blit_warned = 1;
      return;
   }
   if (!dst_rect->width || !dst_rect->height || !src_rect->width || !src_rect->height)
      return;
   dkImageViewDefaults(&to_view, &to->dk_image);
   to_view.mipLevelOffset = (uint8_t)dst_level;
   to_view.mipLevelCount  = 1;
   dkImageViewDefaults(&from_view, &from->dk_image);
   from_view.mipLevelOffset = (uint8_t)src_level;
   from_view.mipLevelCount  = 1;
   rhi_deko3d_image_use(cb, from, RHI_DEKO3D_USE_COPY_FROM, 0);
   rhi_deko3d_image_use(cb, to, RHI_DEKO3D_USE_COPY_TO, 0);
   dkCmdBufBlitImage(RHI_DEKO3D_LIST(cb)->dk_cmdbuf, &from_view, src_rect, &to_view, dst_rect,
         DkBlitFlag_ModeBlit | (linear ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest), 0);
   rhi_deko3d.dk_serial++;
}

/* A rectangle's samples are 2 or 4 times as many texels, halved in each
 * direction they lie in with the filter in the middle of them: their
 * average. (dkCmdBufResolveImage does the same, of whole images.) */
static void commandbuffer_resolve_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   DkImageRect to, from;
   rhi_deko3d_rect(&to, dst_offset, extent->width, extent->height, 1);
   rhi_deko3d_rect(&from, src_offset, extent->width, extent->height, 1);
   rhi_deko3d_scaled_copy(self, dst, 0, &to, src, 0, &from, true);
}

static void commandbuffer_blit_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset0, const VkOffset3D *dst_extent,
      const VkOffset3D *src_offset0, const VkOffset3D *src_extent, unsigned dst_level,
      unsigned src_level, unsigned dst_base_layer, uint32_t src_base_layer,
      unsigned num_layers, VkFilter filter)
{
   DkImageRect to, from;
   (void)dst_base_layer; (void)src_base_layer; (void)num_layers;
   if (dst_extent->x <= 0 || dst_extent->y <= 0 || src_extent->x <= 0 || src_extent->y <= 0)
      return;
   rhi_deko3d_rect(&to, dst_offset0, (uint32_t)dst_extent->x, (uint32_t)dst_extent->y, 1);
   rhi_deko3d_rect(&from, src_offset0, (uint32_t)src_extent->x, (uint32_t)src_extent->y, 1);
   rhi_deko3d_scaled_copy(self, dst, dst_level, &to, src, src_level, &from, filter == VK_FILTER_LINEAR);
}

/* ------------------------------------------------------------------ */
/* What the shared declarations name of Vulkan's own plumbing (memory
 * allocator, descriptor set allocators, pipeline layouts, render pass
 * and framebuffer objects, semaphores): nothing stands behind these on
 * deko3d. */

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
      if (ih_get(&rhi_deko3d.dk_transient[i].dk_handle) &&
            rhi_deko3d.dk_transient[i].dk_w == width &&
            rhi_deko3d.dk_transient[i].dk_h == height &&
            rhi_deko3d.dk_transient[i].dk_vkformat == format &&
            rhi_deko3d.dk_transient[i].dk_index == index &&
            rhi_deko3d.dk_transient[i].dk_samples == samples)
         return image_get_view(ih_get(&rhi_deko3d.dk_transient[i].dk_handle));
      if (slot == 8 && !ih_get(&rhi_deko3d.dk_transient[i].dk_handle))
         slot = i;
   }
   if (slot == 8)
   {
      slot = index & 7;
      ih_reset(&rhi_deko3d.dk_transient[slot].dk_handle);
   }
   info = image_create_info_render_target(width, height, format);
   info.domain = ImageDomain_Transient;
   info.samples = (VkSampleCountFlagBits)samples;
   rhi_deko3d.dk_transient[slot].dk_handle = device_create_image(self->device, &info, NULL);
   rhi_deko3d.dk_transient[slot].dk_w = width;
   rhi_deko3d.dk_transient[slot].dk_h = height;
   rhi_deko3d.dk_transient[slot].dk_vkformat = format;
   rhi_deko3d.dk_transient[slot].dk_index = index;
   rhi_deko3d.dk_transient[slot].dk_samples = samples;
   if (!ih_get(&rhi_deko3d.dk_transient[slot].dk_handle))
      return NULL;
   return image_get_view(ih_get(&rhi_deko3d.dk_transient[slot].dk_handle));
}

/* ------------------------------------------------------------------ */
/* The device                                                         */

static bool rhi_deko3d_make_shaders(void)
{
   DkShaderMaker maker;
   unsigned i;
   /* Unpacked in ordinary memory: the decoder reads back what it wrote,
    * and the GPU's is not cached. */
   uint8_t *pack = (uint8_t *)malloc(RHI_DEKO3D_PACK_BYTES);
   if (!pack)
      return false;
   if (rzstd_decode(pack, RHI_DEKO3D_PACK_BYTES, rhi_deko3d_pack, sizeof(rhi_deko3d_pack), NULL)
         != (int)RZSTD_PROCESS_END ||
         !(rhi_deko3d.dk_code = rhi_deko3d_block_make(DkMemBlockFlags_CpuUncached |
               DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code,
               RHI_DEKO3D_PACK_BYTES + DK_SHADER_CODE_UNUSABLE_SIZE)))
   {
      free(pack);
      return false;
   }
   memcpy(rhi_deko3d.dk_code->dk_cpu, pack, RHI_DEKO3D_PACK_BYTES);
   free(pack);
   for (i = 0; i < RHI_DEKO3D_NUM_SHADERS; i++)
   {
      if (!rhi_deko3d_shader_infos[i].size)
         continue;
      dkShaderMakerDefaults(&maker, rhi_deko3d.dk_code->dk_mem, rhi_deko3d_shader_infos[i].offset);
      dkShaderInitialize(&rhi_deko3d.dk_shaders[i], &maker);
      if (!dkShaderIsValid(&rhi_deko3d.dk_shaders[i]))
         return false;
   }
   return true;
}

/* The set all image descriptors are in, and behind it the samplers. */
static bool rhi_deko3d_make_descriptors(void)
{
   DkSamplerDescriptor *samplers;
   unsigned i;
   if (!(rhi_deko3d.dk_descriptor_memory = rhi_deko3d_block_make(
               DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
               RHI_DEKO3D_DESCRIPTORS * sizeof(DkImageDescriptor) +
               StockSampler_Count * sizeof(DkSamplerDescriptor))))
      return false;
   rhi_deko3d.dk_descriptors = (DkImageDescriptor *)(void *)rhi_deko3d.dk_descriptor_memory->dk_cpu;
   samplers = (DkSamplerDescriptor *)(void *)(rhi_deko3d.dk_descriptors + RHI_DEKO3D_DESCRIPTORS);
   memset(rhi_deko3d.dk_descriptors, 0, RHI_DEKO3D_DESCRIPTORS * sizeof(DkImageDescriptor));
   for (i = 0; i < RHI_DEKO3D_DESCRIPTORS; i++)
      rhi_deko3d.dk_free_descriptors[i] = (int)(RHI_DEKO3D_DESCRIPTORS - 1 - i);
   rhi_deko3d.dk_num_free_descriptors = RHI_DEKO3D_DESCRIPTORS;
   for (i = 0; i < (unsigned)StockSampler_Count; i++)
   {
      const int trilinear = i == StockSampler_TrilinearClamp || i == StockSampler_TrilinearWrap;
      const int linear    = trilinear || i == StockSampler_LinearClamp ||
         i == StockSampler_LinearWrap || i == StockSampler_LinearShadow;
      const int wrap      = i == StockSampler_NearestWrap || i == StockSampler_LinearWrap ||
         i == StockSampler_TrilinearWrap;
      DkSampler sampler;
      dkSamplerDefaults(&sampler);
      sampler.minFilter = sampler.magFilter = linear ? DkFilter_Linear : DkFilter_Nearest;
      sampler.mipFilter = trilinear ? DkMipFilter_Linear : DkMipFilter_Nearest;
      sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] =
         wrap ? DkWrapMode_Repeat : DkWrapMode_ClampToEdge;
      if (i == StockSampler_NearestShadow || i == StockSampler_LinearShadow)
      {
         sampler.compareEnable = true;
         sampler.compareOp     = DkCompareOp_Lequal;
      }
      dkSamplerDescriptorInitialize(&samplers[i], &sampler);
   }
   return true;
}

static void rhi_deko3d_device_close(Device *self);

/* What the layer keeps is made here, on the frontend's device; a queue is
 * the core's own. */
static bool rhi_deko3d_device_open(Device *self, DkDevice device)
{
   static uint32_t rhi_deko3d_spirv_base[1];
   DkQueueMaker queue;
   unsigned i, j;
   memset(&rhi_deko3d, 0, sizeof(rhi_deko3d));
   memset(self, 0, sizeof(*self));
   rhi_deko3d.dk_device = device;
   rhi_deko3d.dk_owner  = self;
   vk_spirv_words = rhi_deko3d_spirv_base;
   object_pool_raw_init(&self->handle_pool.buffers, sizeof(Buffer));
   object_pool_raw_init(&self->handle_pool.images, sizeof(Image));
   object_pool_raw_init(&self->handle_pool.image_views, sizeof(ImageView));
   object_pool_raw_init(&self->handle_pool.buffer_views, sizeof(BufferView));
   object_pool_raw_init(&self->handle_pool.fences, sizeof(FenceHolder));
   self->transient_allocator.device = self;

   /* What the shared renderer sizes itself by. */
   self->gpu_props.limits.maxFramebufferWidth          = RHI_DEKO3D_MAX_DIMENSION;
   self->gpu_props.limits.maxFramebufferHeight         = RHI_DEKO3D_MAX_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[0]     = RHI_DEKO3D_MAX_DIMENSION;
   self->gpu_props.limits.maxViewportDimensions[1]     = RHI_DEKO3D_MAX_DIMENSION;
   self->gpu_props.limits.maxImageDimension2D          = RHI_DEKO3D_MAX_DIMENSION;
   self->gpu_props.limits.maxTexelBufferElements       = 1u << 27;
   self->gpu_props.limits.framebufferColorSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
   self->gpu_props.limits.framebufferDepthSampleCounts = VK_SAMPLE_COUNT_1_BIT |
      VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
   self->ext.enabled_features.sampleRateShading        = VK_TRUE;
   self->ext.enabled_features.independentBlend         = VK_TRUE;
   self->ext.enabled_features.fragmentStoresAndAtomics = VK_TRUE;

   for (i = RHI_DEKO3D_PIECES; i; i--)
      rhi_deko3d_piece_drop(&rhi_deko3d.dk_pieces[i - 1]);
   dkQueueMakerDefaults(&queue, device);
   if (queue.perWarpScratchMemorySize < RHI_DEKO3D_WARP_SCRATCH)
      queue.perWarpScratchMemorySize = (RHI_DEKO3D_WARP_SCRATCH + DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1) &
         ~(uint32_t)(DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1);
   if (!(rhi_deko3d.dk_queue = dkQueueCreate(&queue)))
      goto fail;
   if (!rhi_deko3d_make_shaders() || !rhi_deko3d_make_descriptors())
      goto fail;
   if (!(rhi_deko3d.dk_list_memory = rhi_deko3d_block_make(DkMemBlockFlags_CpuUncached |
               DkMemBlockFlags_GpuCached, RHI_DEKO3D_FRAMES * RHI_DEKO3D_LISTS * RHI_DEKO3D_LIST_BYTES)))
      goto fail;
   for (i = 0; i < RHI_DEKO3D_FRAMES; i++)
   {
      rhi_deko3d_frame *f = &rhi_deko3d.dk_frames[i];
      for (j = 0; j < RHI_DEKO3D_LISTS; j++)
         if (!(f->dk_cmdbufs[j] = rhi_deko3d_make_cmdbuf()))
            goto fail;
      rhi_deko3d_lists_reset(i);
      if (!rhi_deko3d_upload_block(f, 0, RHI_DEKO3D_UPLOAD_BYTES))
         goto fail;
   }
   return true;
fail:
   LOGE("[deko3d] device layer failed to start\n");
   rhi_deko3d_device_close(self);
   return false;
}

static void rhi_deko3d_device_close(Device *self)
{
   unsigned i, j;
   (void)self;
   if (rhi_deko3d.dk_queue)
      dkQueueWaitIdle(rhi_deko3d.dk_queue);
   for (i = 0; i < 8; i++)
      ih_reset(&rhi_deko3d.dk_transient[i].dk_handle);
   for (i = 0; i < RHI_DEKO3D_FRAMES; i++)
      rhi_deko3d_collect(&rhi_deko3d.dk_frames[i]);
   while (rhi_deko3d.dk_programs)
   {
      rhi_deko3d_program *p = rhi_deko3d.dk_programs;
      rhi_deko3d.dk_programs = p->dk_next_program;
      free(p);
   }
   for (i = 0; i < RHI_DEKO3D_FRAMES; i++)
   {
      for (j = 0; j < RHI_DEKO3D_LISTS; j++)
         if (rhi_deko3d.dk_frames[i].dk_cmdbufs[j])
            dkCmdBufDestroy(rhi_deko3d.dk_frames[i].dk_cmdbufs[j]);
      for (j = 0; j < RHI_DEKO3D_SPARE_CMDBUFS; j++)
         if (rhi_deko3d.dk_frames[i].dk_spare_cmdbufs[j])
            dkCmdBufDestroy(rhi_deko3d.dk_frames[i].dk_spare_cmdbufs[j]);
   }
   if (rhi_deko3d.dk_queue)
      dkQueueDestroy(rhi_deko3d.dk_queue);
   for (i = 0; i < RHI_DEKO3D_BLOCKS; i++)
      rhi_deko3d_block_end(&rhi_deko3d.dk_blocks[i]);
   memset(&rhi_deko3d, 0, sizeof(rhi_deko3d));
}

/* ------------------------------------------------------------------ */
/* The libretro glue: rhi_lib_vulkan.c's, which talks to the frontend
 * through Vulkan's hw render interface. deko3d's has the same sync index,
 * the wait for it and the frame's image, so the glue is given them under
 * the names it uses. */

static const struct retro_hw_render_interface_deko3d *rhi_deko3d_frontend;
static struct retro_hw_render_interface_vulkan rhi_deko3d_shim;
/* The frame's image, from when the glue names it, before the commands that
 * draw it are submitted, until it is handed over behind them. */
static const rhi_deko3d_image *rhi_deko3d_frame_image;

static void rhi_deko3d_shim_nop(void *handle) { (void)handle; }

static void rhi_deko3d_shim_set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
   (void)handle; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
   rhi_deko3d_frame_image = (const rhi_deko3d_image *)(uintptr_t)image->create_info.image;
}

/* The commands that draw the frame are in the queue and the queue has been
 * flushed (device_submit), as the interface asks: the frame goes over with
 * the fence of the last of them. */
static void rhi_external_frame_submitted(void)
{
   struct retro_deko3d_image frame;
   const rhi_deko3d_image *img = rhi_deko3d_frame_image;
   if (!img || !rhi_deko3d.dk_submission)
      return;
   rhi_deko3d_frame_image = NULL;
   memset(&frame, 0, sizeof(frame));
   frame.image  = &img->dk_image;
   frame.width  = frame.image_width  = img->dk_width;
   frame.height = frame.image_height = img->dk_height;
   rhi_deko3d_frontend->set_image(rhi_deko3d_frontend->handle, &frame,
         &rhi_deko3d.dk_fences[rhi_deko3d.dk_submission % RHI_DEKO3D_FENCES]);
}

/* The frontend's interface, as the glue's `vulkan`. */
static bool rhi_external_get_interface(retro_environment_t cb,
      const struct retro_hw_render_interface_vulkan **out)
{
   const struct retro_hw_render_interface_deko3d *dk = NULL;
   *out = NULL;
   rhi_deko3d_frame_image = NULL;
   if (!cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&dk) || !dk)
      return false;
   if (dk->interface_type != RETRO_HW_RENDER_INTERFACE_DEKO3D ||
         dk->interface_version != RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION)
   {
      LOGE("[deko3d] the frontend's deko3d interface is not version %d\n",
            RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION);
      return false;
   }
   rhi_deko3d_frontend = dk;
   memset(&rhi_deko3d_shim, 0, sizeof(rhi_deko3d_shim));
   rhi_deko3d_shim.interface_type      = RETRO_HW_RENDER_INTERFACE_VULKAN;
   rhi_deko3d_shim.interface_version   = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   rhi_deko3d_shim.handle              = dk->handle;
   rhi_deko3d_shim.lock_queue          = rhi_deko3d_shim_nop;
   rhi_deko3d_shim.unlock_queue        = rhi_deko3d_shim_nop;
   rhi_deko3d_shim.get_sync_index      = dk->get_sync_index;
   rhi_deko3d_shim.get_sync_index_mask = dk->get_sync_index_mask;
   rhi_deko3d_shim.wait_sync_index     = dk->wait_sync_index;
   rhi_deko3d_shim.set_image           = rhi_deko3d_shim_set_image;
   *out = &rhi_deko3d_shim;
   return true;
}

/* (row 0 of the frame is its top, which is bottom_left_origin false) */
static bool rhi_external_set_hw_render(retro_environment_t cb,
      struct retro_hw_render_callback *hw)
{
#define RHI_DEKO3D_HAVE(name) && name
   if (!(true RHI_DEKO3D_LIBRARY(RHI_DEKO3D_HAVE)))
      return false;
#undef RHI_DEKO3D_HAVE
   hw->context_type  = RETRO_HW_CONTEXT_DEKO3D;
   hw->version_major = 1;
   hw->version_minor = 0;
   return cb(RETRO_ENVIRONMENT_SET_HW_RENDER, hw);
}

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
   if (rhi_deko3d_frontend && !rhi_deko3d_device_open(self, rhi_deko3d_frontend->device))
      self->submission_failed = true;
}

static void device_deinit(Device *self) { rhi_deko3d_device_close(self); }
static void device_next_frame_context(Device *self) { (void)self; rhi_deko3d_next_frame(); }
static void device_warm_settle(Device *self) { (void)self; }
static void device_warm_follow(Device *self, unsigned constant) { (void)self; (void)constant; }
static void device_warm_settle_drawn(Device *self) { (void)self; }
static bool device_warm_idle(Device *self) { (void)self; return true; }
static void context_deinit(Context *self) { (void)self; }

#define RHI_GLUE_PASS
#include "rhi_lib_vulkan.c"
