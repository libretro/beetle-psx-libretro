/* The Metal renderer (macOS, iOS, tvOS): the shared renderer of
 * rhi_lib_vulkan.c over a device layer on Metal (rhi/METAL_BACKEND.md).
 * Shaders are the prebuilt AIR of rhi/shaders_metal (no Metal source,
 * nothing compiled from text at run time).
 *
 * Written in C: Metal is reached through the Objective-C runtime, each
 * message sent as the function its method is. The device and the queue are
 * the frontend's (libretro_metal.h).
 *
 * The shared declarations keep their Vulkan handle fields; this layer
 * stores a pointer to its own object in each: Image.image a
 * rhi_metal_image, ImageView.view a rhi_metal_view, Buffer.buffer a
 * rhi_metal_buffer, BufferView.view a rhi_metal_view. FenceHolder.fence is
 * the number of a submission.
 *
 * How it differs from the other layers:
 * - A command buffer keeps what it uses, so what is let go of is released
 *   at once and there is no list of garbage. Metal orders the passes of a
 *   queue by what they read and write: no barriers either.
 * - Work is recorded by encoders, one kind of work each. The layer opens
 *   one when the first command of its kind comes and closes it when one of
 *   another kind does. A render pass is opened by its first draw.
 * - Nothing is an input and a target at once. A draw that blends in its
 *   shader reads a copy of the attachment, as on D3D: the pass is closed,
 *   what the draw can cover is copied, and the pass goes on.
 * - Only a whole attachment is cleared by a pass; part of one, and depth
 *   inside a pass, is drawn (rhi/shaders_metal/fill.frag.spvasm).
 *
 * Nothing of this renderer has run on a Mac yet. What has been checked,
 * and how, is in rhi/METAL_BACKEND.md. C89. */

#define RHI_DEVICE_LAYER_EXTERNAL
#include "rhi_lib_vulkan.c"

#include <TargetConditionals.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include <features/features_cpu.h>
#include <rthreads/rthreads.h>
#include <retro_atomic.h>
#include <encodings/rzstd.h>
#include <libretro_metal.h>

#include "rhi_metal_shaders.h"
#include "shaders_metal/prebuilt/metal_shaders.h"
#include "shaders_metal/prebuilt/metal_pack.inc"

/* Of libdispatch. Its header has this only where the compiler has blocks.
 * Without a destructor the data is copied. */
extern id dispatch_data_create(const void *buffer, size_t size, void *queue, void *destructor);

typedef unsigned long rhi_metal_uint;       /* NSUInteger */
typedef struct { rhi_metal_uint width, height, depth; } rhi_metal_size;
typedef struct { rhi_metal_uint x, y, z; } rhi_metal_origin;
typedef struct { rhi_metal_uint x, y, width, height; } rhi_metal_rect;
typedef struct { rhi_metal_uint location, length; } rhi_metal_range;
typedef struct { double red, green, blue, alpha; } rhi_metal_color;
typedef struct { double x, y, width, height, znear, zfar; } rhi_metal_viewport;

/* From Metal's headers */
#define RHI_MTL_STORAGE_SHARED          0
#define RHI_MTL_STORAGE_PRIVATE         2
#define RHI_MTL_USAGE_READ              1
#define RHI_MTL_USAGE_WRITE             2
#define RHI_MTL_USAGE_TARGET            4
#define RHI_MTL_USAGE_VIEW              16
#define RHI_MTL_TEXTURE_2D              2
#define RHI_MTL_TEXTURE_2D_ARRAY        3
#define RHI_MTL_TEXTURE_2D_SAMPLES      4
#define RHI_MTL_TEXTURE_3D              7
#define RHI_MTL_LOAD_DONT_CARE          0
#define RHI_MTL_LOAD_LOAD               1
#define RHI_MTL_LOAD_CLEAR              2
#define RHI_MTL_STORE_DONT_CARE         0
#define RHI_MTL_STORE_STORE             1
#define RHI_MTL_STORE_AND_RESOLVE       3
#define RHI_MTL_STORE_UNKNOWN           4
#define RHI_MTL_INDEX_UINT32            1
#define RHI_MTL_STEP_PER_INSTANCE       2
#define RHI_MTL_STATUS_COMPLETED        4
#define RHI_MTL_STATUS_ERROR            5
#define RHI_MTL_DEPTH32                 252

#define RHI_METAL_FRAMES          4
#define RHI_METAL_LISTS           8
/* Submissions whose command buffer is kept, to ask or to wait for; an
 * older one has completed when the oldest kept has. */
#define RHI_METAL_FLOWN           32
/* A frame context's memory for vertices, indices and constants: this much
 * is made when the device opens. A frame that needs more gets further
 * blocks of the same size, made then and kept. */
#define RHI_METAL_UPLOAD_BYTES    (8u << 20)
#define RHI_METAL_UPLOAD_BLOCKS   16
/* Of a uniform buffer's offset, on the Macs that ask for the most */
#define RHI_METAL_CONSTANT_ALIGN  256u
#define RHI_METAL_PIPELINES       1024      /* a power of two */
#define RHI_METAL_WARM_THREADS    4
#define RHI_METAL_WARM_MAX        768
/* What a shader reads where nothing was bound */
#define RHI_METAL_NOTHING_BYTES   65536u

/* ------------------------------------------------------------------ */
/* Messages, by what they take and return. objc_msgSend() goes on to the
 * method with the arguments as they are: it has to be called as what the
 * method is, never as what it is declared.                             */

static void (*rhi_metal_message)(void) = (void (*)(void))objc_msgSend;

#define RHI_METAL_SEL(name) sel_registerName(name)

static id rhi_metal_send(id object, const char *name)
{
   return ((id (*)(id, SEL))rhi_metal_message)(object, RHI_METAL_SEL(name));
}

static id rhi_metal_send_id(id object, const char *name, id value)
{
   return ((id (*)(id, SEL, id))rhi_metal_message)(object, RHI_METAL_SEL(name), value);
}

static id rhi_metal_send_uint(id object, const char *name, rhi_metal_uint value)
{
   return ((id (*)(id, SEL, rhi_metal_uint))rhi_metal_message)(object, RHI_METAL_SEL(name), value);
}

static rhi_metal_uint rhi_metal_get(id object, const char *name)
{
   return ((rhi_metal_uint (*)(id, SEL))rhi_metal_message)(object, RHI_METAL_SEL(name));
}

static void rhi_metal_set(id object, const char *name, rhi_metal_uint value)
{
   ((void (*)(id, SEL, rhi_metal_uint))rhi_metal_message)(object, RHI_METAL_SEL(name), value);
}

static void rhi_metal_set_bool(id object, const char *name, int value)
{
   ((void (*)(id, SEL, BOOL))rhi_metal_message)(object, RHI_METAL_SEL(name), value ? 1 : 0);
}

static void rhi_metal_set_id(id object, const char *name, id value)
{
   ((void (*)(id, SEL, id))rhi_metal_message)(object, RHI_METAL_SEL(name), value);
}

static int rhi_metal_responds(id object, const char *name)
{
   return ((BOOL (*)(id, SEL, SEL))rhi_metal_message)(object, RHI_METAL_SEL("respondsToSelector:"),
         RHI_METAL_SEL(name)) != 0;
}

/* The caller's to release */
static id rhi_metal_new(const char *name)
{
   return rhi_metal_send((id)objc_getClass(name), "new");
}

static void rhi_metal_release(id *object)
{
   if (*object)
      rhi_metal_send(*object, "release");
   *object = NULL;
}

/* What the calls hand out without a reference goes with this: everything
 * that can meet such an object has one around it. */
static id rhi_metal_pool_new(void)
{
   return rhi_metal_new("NSAutoreleasePool");
}

static void rhi_metal_pool_drain(id pool)
{
   rhi_metal_send(pool, "drain");
}

static void rhi_metal_log_error(const char *what, id error)
{
   id text = error ? rhi_metal_send(error, "localizedDescription") : NULL;
   LOGE("[Metal] %s: %s\n", what,
         text ? (const char *)rhi_metal_send(text, "UTF8String") : "no reason given");
}

/* ------------------------------------------------------------------ */
/* The layer's objects                                                */

typedef struct rhi_metal_image
{
   id mt_texture;
   id mt_copy;                /* what is read of it where it is written as well */
   unsigned mt_format;        /* MTLPixelFormat */
   uint32_t mt_caps;          /* RHI_METAL_CAN_* */
   unsigned mt_width, mt_height, mt_samples, mt_levels;
} rhi_metal_image;

typedef struct rhi_metal_view
{
   rhi_metal_image *mt_owner; /* NULL: a view of a buffer */
   id mt_texture;
   id mt_buffer;
   rhi_metal_uint mt_offset;
} rhi_metal_view;

typedef struct rhi_metal_buffer
{
   id mt_buffer;
   uint8_t *mt_cpu;
} rhi_metal_buffer;

typedef struct rhi_metal_program
{
   Program base;
   struct rhi_metal_program *mt_next_program;
   int mt_places[RHI_METAL_NUM_STAGES];      /* in the table, -1: none */
   uint8_t mt_reads_spec, mt_reads_push;     /* a bit per stage */
   uint32_t mt_spec_defaults[RHI_METAL_SPEC_WORDS];
   id mt_compute;                            /* a compute program's pipeline */
   int mt_compute_failed;
} rhi_metal_program;

/* What a render pipeline is made of */
typedef struct rhi_metal_recipe
{
   int32_t mt_vertex, mt_fragment;
   uint32_t mt_blend;            /* RHI_METAL_BLEND_*; 0: off */
   uint32_t mt_flags;            /* alpha to coverage, no colour written */
   uint32_t mt_formats[VULKAN_NUM_ATTACHMENTS];
   uint32_t mt_num_color, mt_depth, mt_samples;
   struct
   {
      uint32_t mt_format, mt_offset, mt_buffer;
   } mt_attribs[VULKAN_NUM_VERTEX_ATTRIBS];
   uint32_t mt_strides[VULKAN_NUM_VERTEX_BUFFERS];    /* the top bit: per instance */
} rhi_metal_recipe;

#define RHI_METAL_PER_INSTANCE   0x80000000u
#define RHI_METAL_FLAG_COVERAGE  1u
#define RHI_METAL_FLAG_NO_COLOR  2u

typedef struct rhi_metal_pipeline
{
   rhi_metal_recipe mt_recipe;
   uint32_t mt_hash;             /* 0: the place is empty */
   id mt_state;
   int mt_made;                  /* tried: mt_state is it, or it was refused */
} rhi_metal_pipeline;

/* What a pass draws to */
typedef struct rhi_metal_target
{
   id mt_texture;
   unsigned mt_format, mt_level;
} rhi_metal_target;

typedef struct rhi_metal_place
{
   id mt_buffer;
   rhi_metal_uint mt_offset;
} rhi_metal_place;

typedef struct rhi_metal_frame
{
   id mt_blocks[RHI_METAL_UPLOAD_BLOCKS];
   uint8_t *mt_maps[RHI_METAL_UPLOAD_BLOCKS];
   rhi_metal_uint mt_sizes[RHI_METAL_UPLOAD_BLOCKS];
   unsigned mt_block;            /* the one being filled */
   rhi_metal_uint mt_used;       /* of that block */
   uint64_t mt_submission;       /* the frame's last */
} rhi_metal_frame;

enum rhi_metal_encoder_kind
{
   RHI_METAL_ENCODER_NONE = 0,
   RHI_METAL_ENCODER_DRAW,
   RHI_METAL_ENCODER_COMPUTE,
   RHI_METAL_ENCODER_COPY
};

/* What a slot was given (cs->mt_slot_kind) */
enum rhi_metal_slot_kind
{
   RHI_METAL_GIVEN_NOTHING = 0,
   RHI_METAL_GIVEN_TEXTURE,
   RHI_METAL_GIVEN_BUFFER_VIEW,
   RHI_METAL_GIVEN_STORAGE_IMAGE,
   RHI_METAL_GIVEN_STORAGE_BUFFER,
   RHI_METAL_GIVEN_ATTACHMENT    /* the copy of it is read */
};

/* A command list being recorded: what the shared CommandBuffer has no
 * field for, and what the open encoder has set, so that a draw sets only
 * what differs. An encoder starts with nothing set. */
typedef struct rhi_metal_list
{
   id mt_cmd, mt_encoder;                    /* both kept; NULL until needed */
   unsigned mt_kind;                         /* of the encoder */

   rhi_metal_place mt_constants[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   uint8_t mt_slot_kind[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   uint8_t mt_slot_sampler[VULKAN_NUM_DESCRIPTOR_SETS][VULKAN_NUM_BINDINGS];
   rhi_metal_place mt_vertices[VULKAN_NUM_VERTEX_BUFFERS];
   rhi_metal_place mt_indices;
   int mt_bindings_dirty;
   VkRect2D mt_self_rect, mt_attachment_rect;

   /* The render pass */
   const ImageView *mt_color[VULKAN_NUM_ATTACHMENTS];
   rhi_metal_target mt_targets[VULKAN_NUM_ATTACHMENTS], mt_depth_target;
   unsigned mt_num_color, mt_samples;
   int mt_has_depth, mt_no_color;
   unsigned mt_target_width, mt_target_height;
   int mt_in_pass, mt_pass_opened;
   int mt_store_depth;
   uint8_t mt_color_load[VULKAN_NUM_ATTACHMENTS];
   uint8_t mt_depth_load;
   VkClearColorValue mt_clear_color[VULKAN_NUM_ATTACHMENTS];
   float mt_clear_depth;
   /* Clears of part of the attachments, drawn when the pass opens */
   uint32_t mt_clear_parts;
   VkRect2D mt_clear_rect;

   /* What is set */
   const rhi_metal_pipeline *mt_pipeline;    /* of the state as it is now */
   const rhi_metal_pipeline *mt_pipeline_set;
   const rhi_metal_program *mt_compute_set;
   int mt_depth_state;                       /* -1: none */
   int mt_cull;
   rhi_metal_place mt_buffers[RHI_METAL_NUM_STAGES][RHI_METAL_BUFFER_SLOTS];
   id mt_textures[RHI_METAL_NUM_STAGES][RHI_METAL_TEXTURE_SLOTS];
   int8_t mt_samplers[RHI_METAL_NUM_STAGES][RHI_METAL_SAMPLER_SLOTS];
   VkViewport mt_viewport;
   VkRect2D mt_scissor;
   float mt_blend_constant[4];
   uint8_t mt_viewport_set, mt_scissor_set, mt_blend_constant_set;

   /* The last resolve, while nothing came after it: a second one of the
    * same images would store the same */
   id mt_resolved, mt_resolved_to;

   /* The constants last uploaded */
   uint32_t mt_spec[RHI_METAL_SPEC_WORDS];
   rhi_metal_place mt_spec_at;
   uint8_t mt_push[VULKAN_PUSH_CONSTANT_SIZE];
   rhi_metal_place mt_push_at;
} rhi_metal_list;

static struct
{
   id mt_device, mt_queue;                   /* the frontend's */
   Device *mt_owner;
   id mt_functions[RHI_METAL_NUM_SHADERS];
   rhi_metal_program *mt_programs;
   rhi_metal_frame mt_frames[RHI_METAL_FRAMES];
   unsigned mt_frame;
   CommandBuffer mt_cmds[RHI_METAL_LISTS];
   rhi_metal_list mt_lists[RHI_METAL_LISTS];
   uint8_t mt_list_busy[RHI_METAL_LISTS];
   uint64_t mt_submission;                   /* lists submitted so far */
   id mt_flown[RHI_METAL_FLOWN];             /* submission n: n % count */
   id mt_samplers[StockSampler_Count];
   id mt_depth_states[16];                   /* compare, and 8: written */
   id mt_nothing_buffer;
   id mt_nothing[RHI_METAL_NUM_TEXTURE_TYPES];
   id mt_corners;                            /* one triangle over 0..1, for the layer's draws */
   uint32_t mt_sample_counts;
   int mt_late_store, mt_store_and_resolve, mt_bc;
   int mt_blit_warned;
   Program *mt_blit_program, *mt_copy_program, *mt_fill_program;

   rhi_metal_pipeline mt_pipelines[RHI_METAL_PIPELINES];
   /* Pipelines being made ahead: the threads each make their share of the
    * list and touch nothing else of the layer; only the renderer's thread
    * looks at a pipeline, and only once they have ended. */
   struct
   {
      sthread_t *mt_thread;
      unsigned mt_first, mt_step;
   } mt_warm[RHI_METAL_WARM_THREADS];
   unsigned mt_warm_threads, mt_warm_total;
   retro_atomic_int_t mt_warm_ended;
   rhi_metal_pipeline *mt_warm_draws[RHI_METAL_WARM_MAX];
   unsigned mt_warm_num_draws;
   rhi_metal_program *mt_warm_computes[RHI_METAL_NUM_SHADERS];
   unsigned mt_warm_num_computes;
   /* Between commandbuffer_prepare_begin and _end */
   CommandBuffer mt_prepare_saved;
   rhi_metal_list mt_prepare_list;
   unsigned mt_made_at_draw;

   struct
   {
      unsigned mt_w, mt_h, mt_index, mt_samples;
      VkFormat mt_vkformat;
      ImageHandle mt_handle;
   } mt_transient[8];

   /* What a draw sends */
   SEL mt_sel_pipeline, mt_sel_compute_pipeline, mt_sel_depth_state, mt_sel_cull;
   SEL mt_sel_viewport, mt_sel_scissor, mt_sel_blend_color, mt_sel_draw, mt_sel_draw_indexed;
   SEL mt_sel_dispatch;
   SEL mt_sel_buffer[RHI_METAL_NUM_STAGES], mt_sel_buffer_offset[RHI_METAL_NUM_STAGES];
   SEL mt_sel_texture[RHI_METAL_NUM_STAGES], mt_sel_sampler[RHI_METAL_NUM_STAGES];
} rhi_metal;

#define RHI_METAL_LIST(cb)   (&rhi_metal.mt_lists[(cb) - rhi_metal.mt_cmds])
#define RHI_METAL_IMAGE(i)   ((rhi_metal_image *)(uintptr_t)(i)->image)
#define RHI_METAL_VIEW(v)    ((rhi_metal_view *)(uintptr_t)(v)->view)
#define RHI_METAL_BUFFER(b)  ((rhi_metal_buffer *)(uintptr_t)(b)->buffer)

/* ------------------------------------------------------------------ */
/* Formats: what Metal's feature set tables give every GPU            */

#define RHI_METAL_CAN_TARGET    (1u << 0)
#define RHI_METAL_CAN_STORE     (1u << 1)
#define RHI_METAL_CAN_BLEND     (1u << 2)
#define RHI_METAL_CAN_FILTER    (1u << 3)
#define RHI_METAL_CAN_ALL       0xfu

static unsigned rhi_metal_format(VkFormat format, uint32_t *caps)
{
   static const struct
   {
      VkFormat mt_vkformat;
      unsigned short mt_format, mt_caps;
   } rhi_metal_formats[] = {
      { VK_FORMAT_R8_UNORM,                  10, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R8G8_UNORM,                30, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R16_UNORM,                 20, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R16_SFLOAT,                25, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R16G16_SFLOAT,             65, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R8G8B8A8_UNORM,            70, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R8G8B8A8_SRGB,             71, RHI_METAL_CAN_ALL & ~RHI_METAL_CAN_STORE },
      { VK_FORMAT_B8G8R8A8_UNORM,            80, RHI_METAL_CAN_ALL & ~RHI_METAL_CAN_STORE },
      { VK_FORMAT_A2B10G10R10_UNORM_PACK32,  90, RHI_METAL_CAN_ALL & ~RHI_METAL_CAN_STORE },
      { VK_FORMAT_B10G11R11_UFLOAT_PACK32,   92, RHI_METAL_CAN_ALL & ~RHI_METAL_CAN_STORE },
      { VK_FORMAT_R16G16B16A16_UNORM,       110, RHI_METAL_CAN_ALL },
      { VK_FORMAT_R16G16B16A16_SFLOAT,      115, RHI_METAL_CAN_ALL },
      /* (neither filtered nor blended on every GPU) */
      { VK_FORMAT_R32_SFLOAT,                55, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R32G32_SFLOAT,            105, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R32G32B32A32_SFLOAT,      125, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R16_UINT,                  23, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R32_UINT,                  53, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R32_SINT,                  54, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_R8G8B8A8_UINT,             73, RHI_METAL_CAN_TARGET | RHI_METAL_CAN_STORE },
      { VK_FORMAT_D32_SFLOAT, RHI_MTL_DEPTH32, RHI_METAL_CAN_TARGET },
      { VK_FORMAT_BC1_RGBA_UNORM_BLOCK,     130, RHI_METAL_CAN_FILTER },
      { VK_FORMAT_BC2_UNORM_BLOCK,          132, RHI_METAL_CAN_FILTER },
      { VK_FORMAT_BC3_UNORM_BLOCK,          134, RHI_METAL_CAN_FILTER },
      { VK_FORMAT_BC7_UNORM_BLOCK,          152, RHI_METAL_CAN_FILTER }
   };
   unsigned i;
   if (caps)
      *caps = 0;
   for (i = 0; i < sizeof(rhi_metal_formats) / sizeof(rhi_metal_formats[0]); i++)
      if (rhi_metal_formats[i].mt_vkformat == format)
      {
         if (rhi_metal_formats[i].mt_format >= 130 && rhi_metal_formats[i].mt_format <= 153 &&
               !rhi_metal.mt_bc)
            return 0;
         if (caps)
            *caps = rhi_metal_formats[i].mt_caps;
         return rhi_metal_formats[i].mt_format;
      }
   return 0;
}

/* Bytes in a row of @width texels, and rows of blocks in @height. */
static uint32_t rhi_metal_row_bytes(VkFormat format, uint32_t width, uint32_t height, uint32_t *rows)
{
   uint32_t block_w = 1, block_h = 1;
   tfl_format_block_dim(format, &block_w, &block_h);
   *rows = (height + block_h - 1) / block_h;
   return (width + block_w - 1) / block_w * tfl_format_block_size(format);
}

/* ------------------------------------------------------------------ */
/* Submissions, frames, upload memory                                 */

static rhi_metal_frame *rhi_metal_cur(void)
{
   return &rhi_metal.mt_frames[rhi_metal.mt_frame];
}

static id rhi_metal_buffer_new(rhi_metal_uint bytes, uint8_t **cpu)
{
   id b = ((id (*)(id, SEL, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(rhi_metal.mt_device,
         RHI_METAL_SEL("newBufferWithLength:options:"), bytes,
         (rhi_metal_uint)RHI_MTL_STORAGE_SHARED << 4);
   *cpu = b ? (uint8_t *)rhi_metal_send(b, "contents") : NULL;
   if (b && !*cpu)
      rhi_metal_release(&b);
   return b;
}

/* Whether the GPU is past submission @number; with @wait, once it is. */
static bool rhi_metal_past(uint64_t number, bool wait)
{
   id cmd;
   rhi_metal_uint status;
   if (!number)
      return true;
   /* (submissions end in their order: an older one with the oldest kept) */
   if (rhi_metal.mt_submission >= RHI_METAL_FLOWN && number <= rhi_metal.mt_submission - RHI_METAL_FLOWN)
      number = rhi_metal.mt_submission - RHI_METAL_FLOWN + 1;
   if (!(cmd = rhi_metal.mt_flown[number % RHI_METAL_FLOWN]))
      return true;
   status = rhi_metal_get(cmd, "status");
   if (status < RHI_MTL_STATUS_COMPLETED && wait)
   {
      rhi_metal_send(cmd, "waitUntilCompleted");
      status = rhi_metal_get(cmd, "status");
   }
   if (status == RHI_MTL_STATUS_ERROR && rhi_metal.mt_owner && !rhi_metal.mt_owner->submission_failed)
   {
      id pool = rhi_metal_pool_new();
      rhi_metal_log_error("a command buffer failed", rhi_metal_send(cmd, "error"));
      rhi_metal_pool_drain(pool);
      rhi_metal.mt_owner->submission_failed = true;
   }
   return status >= RHI_MTL_STATUS_COMPLETED;
}

/* Block @block of a frame context's memory, at least @bytes large: the one
 * it has, or a new one. One too small for a single piece is passed over. */
static bool rhi_metal_upload_block(rhi_metal_frame *f, unsigned block, rhi_metal_uint bytes)
{
   if (f->mt_blocks[block])
      return f->mt_sizes[block] >= bytes;
   if (bytes < RHI_METAL_UPLOAD_BYTES)
      bytes = RHI_METAL_UPLOAD_BYTES;
   f->mt_blocks[block] = rhi_metal_buffer_new(bytes, &f->mt_maps[block]);
   f->mt_sizes[block]  = f->mt_blocks[block] ? bytes : 0;
   return f->mt_blocks[block] != NULL;
}

/* Memory of this frame context for the GPU to read: where the CPU writes
 * it, and the buffer and offset it is at. Never handed out twice in a
 * frame. NULL when there is no more to be had: what asked is not drawn. */
static void *rhi_metal_upload(rhi_metal_uint size, rhi_metal_uint align, rhi_metal_place *at)
{
   rhi_metal_frame *f = rhi_metal_cur();
   rhi_metal_uint offset = (f->mt_used + align - 1) & ~(align - 1);
   if (offset > f->mt_sizes[f->mt_block] || size > f->mt_sizes[f->mt_block] - offset)
   {
      unsigned block = f->mt_block + 1;
      while (block < RHI_METAL_UPLOAD_BLOCKS && !rhi_metal_upload_block(f, block, size) &&
            f->mt_blocks[block])
         block++;
      if (block >= RHI_METAL_UPLOAD_BLOCKS || !f->mt_blocks[block])
      {
         LOGE("[Metal] a frame's memory is used up (%u bytes asked for)\n", (unsigned)size);
         at->mt_buffer = NULL;
         return NULL;
      }
      f->mt_block = block;
      offset      = 0;
   }
   f->mt_used    = offset + size;
   at->mt_buffer = f->mt_blocks[f->mt_block];
   at->mt_offset = offset;
   return f->mt_maps[f->mt_block] + offset;
}

/* The next frame context. Its last use is four frames old; where the GPU
 * is still not past it, this waits, as the Vulkan layer waits for its
 * fence: what the renderer keeps for each context is written again now,
 * and VRAM's contents allow no frame to be left out. */
static void rhi_metal_next_frame(void)
{
   rhi_metal_frame *f;
   rhi_metal.mt_frame = (rhi_metal.mt_frame + 1) % RHI_METAL_FRAMES;
   f = rhi_metal_cur();
   rhi_metal_past(f->mt_submission, true);
   f->mt_used  = 0;
   f->mt_block = 0;
   if (rhi_metal.mt_owner)
      rhi_metal.mt_owner->frame_context_index = rhi_metal.mt_frame;
}

/* ------------------------------------------------------------------ */
/* Encoders                                                           */

/* The list's command buffer. */
static id rhi_metal_cmd(rhi_metal_list *cs)
{
   if (!cs->mt_cmd)
   {
      id pool = rhi_metal_pool_new();
      id cmd  = rhi_metal_send(rhi_metal.mt_queue, "commandBuffer");
      if (cmd)
         cs->mt_cmd = rhi_metal_send(cmd, "retain");
      rhi_metal_pool_drain(pool);
      if (!cs->mt_cmd && rhi_metal.mt_owner)
      {
         LOGE("[Metal] no command buffer\n");
         rhi_metal.mt_owner->submission_failed = true;
      }
   }
   return cs->mt_cmd;
}

/* An encoder knows nothing of what the one before had set. */
static void rhi_metal_forget(rhi_metal_list *cs)
{
   memset(cs->mt_buffers, 0, sizeof(cs->mt_buffers));
   memset(cs->mt_textures, 0, sizeof(cs->mt_textures));
   memset(cs->mt_samplers, -1, sizeof(cs->mt_samplers));
   cs->mt_pipeline_set  = NULL;
   cs->mt_compute_set   = NULL;
   cs->mt_depth_state   = -1;
   cs->mt_cull          = 0;           /* (none, as an encoder has it) */
   cs->mt_viewport_set  = cs->mt_scissor_set = cs->mt_blend_constant_set = 0;
   cs->mt_bindings_dirty = 1;
}

/* @goes_on: a render pass is closed to be opened again. */
static void rhi_metal_close(rhi_metal_list *cs, int goes_on)
{
   cs->mt_resolved = NULL;
   if (!cs->mt_encoder)
      return;
   if (cs->mt_kind == RHI_METAL_ENCODER_DRAW && cs->mt_has_depth && rhi_metal.mt_late_store)
      rhi_metal_set(cs->mt_encoder, "setDepthStoreAction:",
            goes_on || cs->mt_store_depth ? RHI_MTL_STORE_STORE : RHI_MTL_STORE_DONT_CARE);
   rhi_metal_send(cs->mt_encoder, "endEncoding");
   rhi_metal_release(&cs->mt_encoder);
   cs->mt_kind = RHI_METAL_ENCODER_NONE;
}

static id rhi_metal_copy_encoder(rhi_metal_list *cs)
{
   if (cs->mt_kind != RHI_METAL_ENCODER_COPY)
   {
      id pool, cmd;
      rhi_metal_close(cs, 1);
      if (!(cmd = rhi_metal_cmd(cs)))
         return NULL;
      pool = rhi_metal_pool_new();
      cs->mt_encoder = rhi_metal_send(rhi_metal_send(cmd, "blitCommandEncoder"), "retain");
      cs->mt_kind    = RHI_METAL_ENCODER_COPY;
      rhi_metal_pool_drain(pool);
   }
   return cs->mt_encoder;
}

static id rhi_metal_compute_encoder(rhi_metal_list *cs)
{
   if (cs->mt_kind != RHI_METAL_ENCODER_COMPUTE)
   {
      id pool, cmd;
      rhi_metal_close(cs, 1);
      if (!(cmd = rhi_metal_cmd(cs)))
         return NULL;
      pool = rhi_metal_pool_new();
      cs->mt_encoder = rhi_metal_send(rhi_metal_send(cmd, "computeCommandEncoder"), "retain");
      cs->mt_kind    = RHI_METAL_ENCODER_COMPUTE;
      rhi_metal_pool_drain(pool);
      rhi_metal_forget(cs);
   }
   return cs->mt_encoder;
}

static void rhi_metal_attach(id attachment, const rhi_metal_target *target, unsigned load, unsigned store)
{
   rhi_metal_set_id(attachment, "setTexture:", target->mt_texture);
   if (target->mt_level)
      rhi_metal_set(attachment, "setLevel:", target->mt_level);
   rhi_metal_set(attachment, "setLoadAction:", load);
   rhi_metal_set(attachment, "setStoreAction:", store);
}

static void rhi_metal_fill(CommandBuffer *cb, const VkRect2D *rect, const VkClearColorValue *color,
      const float *depth);

/* The render pass's encoder, opened when the first draw comes, and again
 * after what had to come between two draws of it. */
static id rhi_metal_draw_encoder(CommandBuffer *cb)
{
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   id pool, cmd, desc, colors;
   unsigned i;
   if (cs->mt_kind == RHI_METAL_ENCODER_DRAW)
      return cs->mt_encoder;
   rhi_metal_close(cs, 1);
   if (!cs->mt_in_pass || !(cmd = rhi_metal_cmd(cs)))
      return NULL;
   pool   = rhi_metal_pool_new();
   desc   = rhi_metal_send((id)objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
   colors = rhi_metal_send(desc, "colorAttachments");
   for (i = 0; i < cs->mt_num_color; i++)
   {
      id a = rhi_metal_send_uint(colors, "objectAtIndexedSubscript:", i);
      rhi_metal_attach(a, &cs->mt_targets[i], cs->mt_pass_opened ? RHI_MTL_LOAD_LOAD : cs->mt_color_load[i],
            RHI_MTL_STORE_STORE);
      if (!cs->mt_pass_opened && cs->mt_color_load[i] == RHI_MTL_LOAD_CLEAR)
      {
         rhi_metal_color c;
         c.red   = cs->mt_clear_color[i].float32[0];
         c.green = cs->mt_clear_color[i].float32[1];
         c.blue  = cs->mt_clear_color[i].float32[2];
         c.alpha = cs->mt_clear_color[i].float32[3];
         ((void (*)(id, SEL, rhi_metal_color))rhi_metal_message)(a, RHI_METAL_SEL("setClearColor:"), c);
      }
   }
   if (cs->mt_has_depth)
   {
      id a = rhi_metal_send(desc, "depthAttachment");
      rhi_metal_attach(a, &cs->mt_depth_target, cs->mt_pass_opened ? RHI_MTL_LOAD_LOAD : cs->mt_depth_load,
            rhi_metal.mt_late_store ? RHI_MTL_STORE_UNKNOWN : RHI_MTL_STORE_STORE);
      ((void (*)(id, SEL, double))rhi_metal_message)(a, RHI_METAL_SEL("setClearDepth:"),
            cs->mt_clear_depth);
   }
   cs->mt_encoder = rhi_metal_send(rhi_metal_send_id(cmd, "renderCommandEncoderWithDescriptor:", desc),
         "retain");
   cs->mt_kind    = RHI_METAL_ENCODER_DRAW;
   rhi_metal_pool_drain(pool);
   rhi_metal_forget(cs);
   if (!cs->mt_pass_opened)
   {
      const uint32_t parts = cs->mt_clear_parts;
      cs->mt_pass_opened = 1;
      cs->mt_clear_parts = 0;
      if (parts & 1)
         rhi_metal_fill(cb, &cs->mt_clear_rect, &cs->mt_clear_color[0], NULL);
   }
   return cs->mt_encoder;
}

/* ------------------------------------------------------------------ */
/* Barriers: Metal orders the work of a queue itself, by what each
 * encoder, and each dispatch in one, reads and writes. What the renderer
 * says for Vulkan is known here already.                              */

static void commandbuffer_image_barrier(struct CommandBuffer *self, const Image *image,
      VkImageLayout old_layout, VkImageLayout new_layout, VkPipelineStageFlags src_stage,
      VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   (void)self; (void)image; (void)old_layout; (void)new_layout;
   (void)src_stage; (void)src_access; (void)dst_stage; (void)dst_access;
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
/* (the draw reads a copy, made for it: rhi_metal_flush_graphics) */
static void commandbuffer_pixel_barrier(struct CommandBuffer *self) { (void)self; }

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
/* Buffers: shared memory, which the CPU writes and the GPU reads where
 * it is, and the other way about.                                     */

static BufferHandle device_create_buffer(Device *self, const BufferCreateInfo *create_info,
      const void *initial)
{
   DeviceAllocation alloc;
   Buffer *b;
   rhi_metal_buffer *buf = (rhi_metal_buffer *)calloc(1, sizeof(*buf));
   if (!buf)
      return bh_make(NULL);
   if (!create_info->size ||
         !(buf->mt_buffer = rhi_metal_buffer_new((rhi_metal_uint)create_info->size, &buf->mt_cpu)))
   {
      LOGE("[Metal] no memory for a buffer of %u bytes\n", (unsigned)create_info->size);
      free(buf);
      return bh_make(NULL);
   }
   if (initial)
      memcpy(buf->mt_cpu, initial, (size_t)create_info->size);
   memset(&alloc, 0, sizeof(alloc));
   alloc.size = (uint32_t)create_info->size;
   if (create_info->domain != BufferDomain_Device)
      alloc.host_base = buf->mt_cpu;
   b = (Buffer *)object_pool_raw_allocate(&self->handle_pool.buffers);
   buffer_init(b, self, (VkBuffer)(uintptr_t)buf, &alloc, create_info);
   return bh_make(b);
}

static void buffer_release_reference(struct Buffer *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffers;
      rhi_metal_buffer *buf = RHI_METAL_BUFFER(self);
      if (buf)
         rhi_metal_release(&buf->mt_buffer);
      free(buf);
      object_pool_raw_free(pool, self);
   }
}

/* (shared memory has the CPU's usual cache) */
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

/* A texel buffer: the shaders read its 16 bit words as memory. */
static BufferViewHandle device_create_buffer_view(Device *self, const BufferViewCreateInfo *view_info)
{
   rhi_metal_view *v;
   BufferView *bv;
   BufferViewHandle h;
   h.data = NULL;
   if (view_info->format != VK_FORMAT_R16_UINT || (view_info->offset & 3))
   {
      LOGE("[Metal] a texel buffer of format %d\n", (int)view_info->format);
      return h;
   }
   if (!(v = (rhi_metal_view *)calloc(1, sizeof(*v))))
      return h;
   v->mt_buffer = rhi_metal_send(RHI_METAL_BUFFER(view_info->buffer)->mt_buffer, "retain");
   v->mt_offset = (rhi_metal_uint)view_info->offset;
   bv = (BufferView *)object_pool_raw_allocate(&self->handle_pool.buffer_views);
   bufferview_init(bv, self, (VkBufferView)(uintptr_t)v, view_info);
   h.data = bv;
   return h;
}

static void rhi_metal_view_free(rhi_metal_view *v)
{
   if (!v)
      return;
   rhi_metal_release(&v->mt_texture);
   rhi_metal_release(&v->mt_buffer);
   free(v);
}

static void bufferview_release_reference(struct BufferView *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.buffer_views;
      rhi_metal_view_free(RHI_METAL_VIEW(self));
      object_pool_raw_free(pool, self);
   }
}

/* ------------------------------------------------------------------ */
/* Images                                                             */

static id rhi_metal_texture_new(unsigned type, unsigned format, unsigned w, unsigned h, unsigned d,
      unsigned levels, unsigned samples, unsigned usage)
{
   id texture;
   id desc = rhi_metal_new("MTLTextureDescriptor");
   if (!desc)
      return NULL;
   rhi_metal_set(desc, "setTextureType:", type);
   rhi_metal_set(desc, "setPixelFormat:", format);
   rhi_metal_set(desc, "setWidth:", w);
   rhi_metal_set(desc, "setHeight:", h);
   if (type == RHI_MTL_TEXTURE_3D)
      rhi_metal_set(desc, "setDepth:", d);
   else if (d > 1)
      rhi_metal_set(desc, "setArrayLength:", d);
   rhi_metal_set(desc, "setMipmapLevelCount:", levels);
   rhi_metal_set(desc, "setSampleCount:", samples);
   rhi_metal_set(desc, "setStorageMode:", RHI_MTL_STORAGE_PRIVATE);
   rhi_metal_set(desc, "setUsage:", usage);
   texture = rhi_metal_send_id(rhi_metal.mt_device, "newTextureWithDescriptor:", desc);
   rhi_metal_release(&desc);
   return texture;
}

static rhi_metal_view *rhi_metal_view_make(const Image *image, VkFormat format,
      unsigned base_level, unsigned levels, unsigned base_layer, unsigned layers)
{
   rhi_metal_image *img = RHI_METAL_IMAGE(image);
   const ImageCreateInfo *ci = &image->create_info;
   const unsigned pixels = format == VK_FORMAT_UNDEFINED || format == ci->format
      ? img->mt_format : rhi_metal_format(format, NULL);
   rhi_metal_view *v;
   if (levels == VK_REMAINING_MIP_LEVELS || base_level + levels > ci->levels)
      levels = ci->levels - base_level;
   if (layers == VK_REMAINING_ARRAY_LAYERS)
      layers = ci->layers - base_layer;
   if (!pixels || !(v = (rhi_metal_view *)calloc(1, sizeof(*v))))
      return NULL;
   v->mt_owner = img;
   if (pixels == img->mt_format && !base_level && levels == ci->levels && !base_layer && layers == ci->layers)
      v->mt_texture = rhi_metal_send(img->mt_texture, "retain");
   else
   {
      rhi_metal_range of_levels, of_slices;
      of_levels.location = base_level;
      of_levels.length   = levels;
      of_slices.location = base_layer;
      of_slices.length   = layers;
      v->mt_texture = ((id (*)(id, SEL, rhi_metal_uint, rhi_metal_uint, rhi_metal_range,
                  rhi_metal_range))rhi_metal_message)(img->mt_texture,
            RHI_METAL_SEL("newTextureViewWithPixelFormat:textureType:levels:slices:"), pixels,
            rhi_metal_get(img->mt_texture, "textureType"), of_levels, of_slices);
   }
   if (!v->mt_texture)
   {
      free(v);
      return NULL;
   }
   return v;
}

static Image *rhi_metal_image_make(Device *self, const ImageCreateInfo *ci)
{
   const unsigned samples = ci->samples ? (unsigned)ci->samples : 1;
   const int volume = ci->type == VK_IMAGE_TYPE_3D;
   const VkImageUsageFlags targets = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
   DeviceAllocation alloc;
   rhi_metal_image *img = (rhi_metal_image *)calloc(1, sizeof(*img));
   rhi_metal_view *view;
   Image *image;
   unsigned usage = 0;
   id pool;
   if (!img)
      return NULL;
   img->mt_format  = rhi_metal_format(ci->format, &img->mt_caps);
   img->mt_width   = ci->width;
   img->mt_height  = ci->height;
   img->mt_levels  = ci->levels;
   img->mt_samples = samples;
   if (ci->usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT))
      usage |= RHI_MTL_USAGE_READ;
   if ((ci->usage & VK_IMAGE_USAGE_STORAGE_BIT) && (img->mt_caps & RHI_METAL_CAN_STORE) && samples == 1)
      usage |= RHI_MTL_USAGE_WRITE;
   /* (a clear outside a pass is a pass here: commandbuffer_clear_image) */
   if ((img->mt_caps & RHI_METAL_CAN_TARGET) && !volume &&
         (ci->usage & (targets | VK_IMAGE_USAGE_TRANSFER_DST_BIT)))
      usage |= RHI_MTL_USAGE_TARGET;
   if (ci->flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT)
      usage |= RHI_MTL_USAGE_VIEW;
   pool = rhi_metal_pool_new();
   if (img->mt_format && ci->width && ci->height)
      img->mt_texture = rhi_metal_texture_new(volume ? RHI_MTL_TEXTURE_3D :
            samples > 1 ? RHI_MTL_TEXTURE_2D_SAMPLES : ci->layers > 1 ? RHI_MTL_TEXTURE_2D_ARRAY : RHI_MTL_TEXTURE_2D,
            img->mt_format, ci->width, ci->height, volume ? ci->depth : ci->layers, ci->levels, samples, usage);
   rhi_metal_pool_drain(pool);
   if (!img->mt_texture)
   {
      LOGE("[Metal] image %ux%u format %d failed\n", ci->width, ci->height, (int)ci->format);
      free(img);
      return NULL;
   }
   memset(&alloc, 0, sizeof(alloc));
   image = (Image *)object_pool_raw_allocate(&self->handle_pool.images);
   image_init(image, self, (VkImage)(uintptr_t)img, VK_NULL_HANDLE, &alloc, ci);
   view = rhi_metal_view_make(image, ci->format, 0, ci->levels, 0, ci->layers);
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

/* The texture that holds what is read of an image where the same work
 * writes it. */
static id rhi_metal_copy_of(rhi_metal_image *img)
{
   if (!img->mt_copy)
   {
      id pool = rhi_metal_pool_new();
      img->mt_copy = rhi_metal_texture_new(img->mt_samples > 1 ? RHI_MTL_TEXTURE_2D_SAMPLES : RHI_MTL_TEXTURE_2D,
            img->mt_format, img->mt_width, img->mt_height, 1, 1, img->mt_samples,
            RHI_MTL_USAGE_READ | (img->mt_samples > 1 ? RHI_MTL_USAGE_TARGET : 0));
      rhi_metal_pool_drain(pool);
      if (!img->mt_copy)
         LOGE("[Metal] no memory for the copy of an image a draw reads\n");
   }
   return img->mt_copy;
}

static void device_prepare_input_attachment(Device *self, const Image *image)
{
   (void)self;
   rhi_metal_copy_of(RHI_METAL_IMAGE(image));
}

/* Texels at an offset of a buffer into a level of an image. */
static void rhi_metal_copy_in(rhi_metal_list *cs, id texture, unsigned level, unsigned slice,
      const VkOffset3D *at, const VkExtent3D *extent, id buffer, rhi_metal_uint offset,
      rhi_metal_uint row_bytes, rhi_metal_uint image_bytes)
{
   rhi_metal_origin to;
   rhi_metal_size size;
   id copy = rhi_metal_copy_encoder(cs);
   if (!copy)
      return;
   to.x = (rhi_metal_uint)at->x;
   to.y = (rhi_metal_uint)at->y;
   to.z = (rhi_metal_uint)at->z;
   size.width  = extent->width;
   size.height = extent->height;
   size.depth  = extent->depth;
   ((void (*)(id, SEL, id, rhi_metal_uint, rhi_metal_uint, rhi_metal_uint, rhi_metal_size, id,
              rhi_metal_uint, rhi_metal_uint, rhi_metal_origin))rhi_metal_message)(copy,
         RHI_METAL_SEL("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:"
            "toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
         buffer, offset, row_bytes, image_bytes, size, texture, slice, level, to);
}

static ImageHandle device_create_image(Device *self, const ImageCreateInfo *create_info,
      const ImageInitialData *initial)
{
   Image *image = rhi_metal_image_make(self, create_info);
   if (image && initial && initial[0].data)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned level, row, slice;
      for (level = 0; cbh_get(&cmd) && level < create_info->levels && initial[level].data; level++)
      {
         const uint8_t *data = (const uint8_t *)initial[level].data;
         VkOffset3D at;
         VkExtent3D extent;
         uint32_t rows, bytes, stride, tall;
         rhi_metal_uint size;
         rhi_metal_place from;
         id own = NULL;
         uint8_t *up;
         memset(&at, 0, sizeof(at));
         extent.width  = create_info->width >> level ? create_info->width >> level : 1;
         extent.height = create_info->height >> level ? create_info->height >> level : 1;
         extent.depth  = 1;
         if (create_info->type == VK_IMAGE_TYPE_3D && create_info->depth >> level)
            extent.depth = create_info->depth >> level;
         bytes  = rhi_metal_row_bytes(create_info->format, extent.width, extent.height, &rows);
         stride = initial[level].row_length ? rhi_metal_row_bytes(create_info->format,
               initial[level].row_length, extent.height, &tall) : bytes;
         tall   = rows;
         if (initial[level].image_height)
            rhi_metal_row_bytes(create_info->format, extent.width, initial[level].image_height, &tall);
         size = (rhi_metal_uint)bytes * rows * extent.depth;
         /* (a large one in memory of its own, which goes with the copy) */
         if (size > RHI_METAL_UPLOAD_BYTES / 2)
         {
            own = rhi_metal_buffer_new(size, &up);
            from.mt_buffer = own;
            from.mt_offset = 0;
         }
         else
            up = (uint8_t *)rhi_metal_upload(size, 256, &from);
         if (!up)
            break;
         for (slice = 0; slice < extent.depth; slice++)
            for (row = 0; row < rows; row++)
               memcpy(up + ((size_t)slice * rows + row) * bytes, data + ((size_t)slice * tall + row) * stride, bytes);
         rhi_metal_copy_in(RHI_METAL_LIST(cbh_get(&cmd)), RHI_METAL_IMAGE(image)->mt_texture, level, 0,
               &at, &extent, from.mt_buffer, from.mt_offset, bytes, (rhi_metal_uint)bytes * rows);
         rhi_metal_release(&own);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

/* (the GPU reads the texels where they are, and the command buffer keeps
 * the buffer until it has) */
static ImageHandle device_create_image_from_staging_buffer(Device *self,
      const ImageCreateInfo *create_info, const InitialImageBuffer *buffer)
{
   Image *image = rhi_metal_image_make(self, create_info);
   const Buffer *src = bh_get(&buffer->buffer);
   if (image && src)
   {
      CommandBufferHandle cmd = device_request_command_buffer(self, Type_Generic);
      unsigned i;
      for (i = 0; cbh_get(&cmd) && i < buffer->num_blits; i++)
      {
         const VkBufferImageCopy *c = &buffer->blits[i];
         uint32_t rows;
         const uint32_t bytes = rhi_metal_row_bytes(create_info->format,
               c->bufferRowLength ? c->bufferRowLength : c->imageExtent.width, c->imageExtent.height, &rows);
         rhi_metal_copy_in(RHI_METAL_LIST(cbh_get(&cmd)), RHI_METAL_IMAGE(image)->mt_texture,
               c->imageSubresource.mipLevel, c->imageSubresource.baseArrayLayer, &c->imageOffset,
               &c->imageExtent, RHI_METAL_BUFFER(src)->mt_buffer, (rhi_metal_uint)c->bufferOffset,
               bytes, (rhi_metal_uint)bytes * rows);
      }
      device_submit(self, &cmd, NULL, 0, NULL);
   }
   return ih_make(image);
}

static ImageViewHandle device_create_image_view(Device *self, const ImageViewCreateInfo *create_info)
{
   ImageViewHandle h;
   id pool = rhi_metal_pool_new();
   rhi_metal_view *view = rhi_metal_view_make(create_info->image, create_info->format,
         create_info->base_level, create_info->levels, create_info->base_layer, create_info->layers);
   rhi_metal_pool_drain(pool);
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
      rhi_metal_view_free(RHI_METAL_VIEW(self));
      object_pool_raw_free(pool, self);
   }
}

static void image_release_reference(struct Image *self)
{
   if (counter_release(&self->reference_count))
   {
      struct ObjectPoolRaw *pool = &self->device->handle_pool.images;
      rhi_metal_image *img = RHI_METAL_IMAGE(self);
      if (self->view.data)
         imageview_release_reference(self->view.data);
      if (img)
      {
         rhi_metal_release(&img->mt_texture);
         rhi_metal_release(&img->mt_copy);
      }
      free(img);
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
   if (!rhi_metal_format(format, &caps))
      return false;
   if ((required & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) && !(caps & RHI_METAL_CAN_FILTER))
      return false;
   if ((required & (VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT)) &&
         (!(caps & RHI_METAL_CAN_TARGET) || format == VK_FORMAT_D32_SFLOAT))
      return false;
   if ((required & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) && !(caps & RHI_METAL_CAN_BLEND))
      return false;
   if ((required & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) && format != VK_FORMAT_D32_SFLOAT)
      return false;
   if ((required & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && !(caps & RHI_METAL_CAN_STORE))
      return false;
   return true;
}

static bool device_get_image_format_properties(Device *self, VkFormat format,
      VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage,
      VkImageCreateFlags flags, VkImageFormatProperties *properties)
{
   uint32_t caps = 0;
   const uint32_t side = self->gpu_props.limits.maxImageDimension2D;
   (void)type; (void)tiling; (void)usage; (void)flags;
   if (!rhi_metal_format(format, &caps))
      return false;
   memset(properties, 0, sizeof(*properties));
   properties->maxExtent.width = properties->maxExtent.height = side;
   properties->maxExtent.depth = 2048;
   properties->maxMipLevels = side >= 16384 ? 15 : side >= 8192 ? 14 : 13;
   properties->maxArrayLayers = 2048;
   properties->sampleCounts = caps & RHI_METAL_CAN_TARGET ? rhi_metal.mt_sample_counts : VK_SAMPLE_COUNT_1_BIT;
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
   RHI_METAL_LIST(self)->mt_pipeline = NULL;
   RHI_METAL_LIST(self)->mt_bindings_dirty = 1;
}

static CommandBufferHandle device_request_command_buffer(Device *self, CommandBufferType type)
{
   CommandBufferHandle h;
   rhi_metal_list *cs;
   unsigned i;
   h.data = NULL;
   for (i = 0; i < RHI_METAL_LISTS; i++)
      if (!rhi_metal.mt_list_busy[i])
         break;
   if (i == RHI_METAL_LISTS || !rhi_metal.mt_queue)
   {
      LOGE("[Metal] out of command lists\n");
      return h;
   }
   rhi_metal.mt_list_busy[i] = 1;
   h.data = &rhi_metal.mt_cmds[i];
   cs     = &rhi_metal.mt_lists[i];
   memset(h.data, 0, sizeof(*h.data));
   memset(cs, 0, sizeof(*cs));
   rhi_metal_forget(cs);
   h.data->device = self;
   h.data->type = type;
   counter_init(&h.data->reference_count);
   commandbuffer_begin_context(h.data);
   return h;
}

static void commandbuffer_release_reference(struct CommandBuffer *self)
{
   if (counter_release(&self->reference_count))
   {
      /* Dropped without a submit: what it holds is not run. */
      const unsigned i = (unsigned)(self - rhi_metal.mt_cmds);
      if (rhi_metal.mt_list_busy[i])
      {
         rhi_metal_close(&rhi_metal.mt_lists[i], 0);
         rhi_metal_release(&rhi_metal.mt_lists[i].mt_cmd);
         rhi_metal.mt_list_busy[i] = 0;
      }
   }
}

static void device_submit(Device *self, CommandBufferHandle *cmd, Fence *fence,
      unsigned semaphore_count, Semaphore *semaphores)
{
   CommandBuffer *cb = cbh_get(cmd);
   rhi_metal_list *cs;
   (void)semaphore_count; (void)semaphores;
   if (!cb)
      return;
   cs = RHI_METAL_LIST(cb);
   rhi_metal_close(cs, 0);
   /* (a list with nothing in it is not sent) */
   if (cs->mt_cmd)
   {
      id *flown;
      rhi_metal.mt_submission++;
      flown = &rhi_metal.mt_flown[rhi_metal.mt_submission % RHI_METAL_FLOWN];
      rhi_metal_send(cs->mt_cmd, "commit");
      rhi_metal_release(flown);
      *flown = cs->mt_cmd;
      cs->mt_cmd = NULL;
   }
   rhi_metal_cur()->mt_submission = rhi_metal.mt_submission;
   rhi_metal.mt_list_busy[cb - rhi_metal.mt_cmds] = 0;
   cmd->data = NULL;
   if (fence)
   {
      FenceHolder *holder = (FenceHolder *)object_pool_raw_allocate(&self->handle_pool.fences);
      holder->device = self;
      holder->fence = (VkFence)(uintptr_t)rhi_metal.mt_submission;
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
   rhi_metal_past(rhi_metal.mt_submission, true);
}

/* The readback's wait. */
static bool fence_wait(Fence *fence)
{
   FenceHolder *holder = fence_get(fence);
   return holder && rhi_metal_past((uint64_t)(uintptr_t)holder->fence, true) &&
      !holder->device->submission_failed;
}

static void fenceholder_release_reference(struct FenceHolder *self)
{
   if (counter_release(&self->reference_count))
      object_pool_raw_free(&self->device->handle_pool.fences, self);
}

/* ------------------------------------------------------------------ */
/* Programs                                                           */

/* The shared renderer names a module by its SPIR-V (VK_SPIRV(name), an
 * offset into Vulkan's pack); the table here has the modules in the order
 * modules.h has them, and then the layer's own. */
static int rhi_metal_module(const uint32_t *code)
{
   static const unsigned rhi_metal_modules[] = {
#define VK_SPIRV_MODULE(name, file) VK_SPIRV_OFF_##name,
#include "shaders_vulkan/prebuilt/modules.h"
#undef VK_SPIRV_MODULE
   };
   typedef char rhi_metal_modules_are_the_table[
      sizeof(rhi_metal_modules) / sizeof(rhi_metal_modules[0]) == RHI_METAL_SHADER_FILL ? 1 : -1];
   const unsigned offset = (unsigned)(code - vk_spirv_words);
   int i;
   (void)sizeof(rhi_metal_modules_are_the_table);
   for (i = 0; i < RHI_METAL_SHADER_FILL; i++)
      if (rhi_metal_modules[i] == offset)
         return rhi_metal.mt_functions[i] ? i : -1;
   return -1;
}

/* A program is made once however many renderers ask for it. */
static Program *rhi_metal_request_program(Device *self, int vertex, int fragment, int compute)
{
   rhi_metal_program *p;
   unsigned stage, i;
   for (p = rhi_metal.mt_programs; p; p = p->mt_next_program)
      if (p->mt_places[RHI_METAL_STAGE_VERTEX] == vertex && p->mt_places[RHI_METAL_STAGE_FRAGMENT] == fragment &&
            p->mt_places[RHI_METAL_STAGE_COMPUTE] == compute)
         return &p->base;
   if ((compute < 0 && (vertex < 0 || fragment < 0)) ||
         !(p = (rhi_metal_program *)calloc(1, sizeof(*p))))
   {
      LOGE("[Metal] no shader for a program (%d, %d, %d)\n", vertex, fragment, compute);
      return NULL;
   }
   p->base.device = self;
   p->mt_places[RHI_METAL_STAGE_VERTEX]   = vertex;
   p->mt_places[RHI_METAL_STAGE_FRAGMENT] = fragment;
   p->mt_places[RHI_METAL_STAGE_COMPUTE]  = compute;
   for (stage = 0; stage < RHI_METAL_NUM_STAGES; stage++)
   {
      const struct rhi_metal_shader_info *info;
      if (p->mt_places[stage] < 0)
         continue;
      info = &rhi_metal_shader_infos[p->mt_places[stage]];
      for (i = 0; i < info->num_specs; i++)
         p->mt_spec_defaults[info->specs[i].id] = info->specs[i].value;
      for (i = 0; i < info->num_bindings; i++)
         if (info->bindings[i].kind == RHI_METAL_BIND_SPEC)
            p->mt_reads_spec |= (uint8_t)(1u << stage);
         else if (info->bindings[i].kind == RHI_METAL_BIND_PUSH)
            p->mt_reads_push |= (uint8_t)(1u << stage);
   }
   p->mt_next_program = rhi_metal.mt_programs;
   rhi_metal.mt_programs = p;
   return &p->base;
}

static Program *device_request_program_graphics_code(Device *self,
      const uint32_t *vertex_data, size_t vertex_size, const ShaderModuleInfo *vertex_info,
      const uint32_t *fragment_data, size_t fragment_size, const ShaderModuleInfo *fragment_info)
{
   (void)vertex_size; (void)vertex_info; (void)fragment_size; (void)fragment_info;
   return rhi_metal_request_program(self, rhi_metal_module(vertex_data), rhi_metal_module(fragment_data), -1);
}

static Program *device_request_program_compute_code(Device *self,
      const uint32_t *compute_data, size_t compute_size, const ShaderModuleInfo *compute_info)
{
   (void)compute_size; (void)compute_info;
   return rhi_metal_request_program(self, -1, -1, rhi_metal_module(compute_data));
}

static void commandbuffer_set_program(struct CommandBuffer *self, Program *program)
{
   if (self->current_program == program)
      return;
   self->current_program = program;
   commandbuffer_set_dirty(self, COMMAND_BUFFER_DIRTY_PIPELINE_BIT |
         COMMAND_BUFFER_DIRTY_PUSH_CONSTANTS_BIT | COMMAND_BUFFER_DYNAMIC_BITS);
   self->dirty_sets = ~0u;
   RHI_METAL_LIST(self)->mt_bindings_dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Bindings                                                           */

static void rhi_metal_set_image(CommandBuffer *cb, unsigned set, unsigned binding,
      const ImageView *view, unsigned kind, StockSampler sampler)
{
   ResourceBinding *b = &cb->bindings.bindings[set][binding];
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   b->image.fp.imageView = (VkImageView)(uintptr_t)view;
   b->image.fp.sampler = VK_NULL_HANDLE;
   cs->mt_slot_kind[set][binding]    = (uint8_t)kind;
   cs->mt_slot_sampler[set][binding] = (uint8_t)sampler;
   cs->mt_bindings_dirty = 1;
}

static void commandbuffer_set_texture_view_stock(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view, StockSampler stock)
{
   rhi_metal_set_image(self, set, binding, view, RHI_METAL_GIVEN_TEXTURE, stock);
}

static void commandbuffer_set_storage_texture(struct CommandBuffer *self, unsigned set,
      unsigned binding, const ImageView *view)
{
   rhi_metal_set_image(self, set, binding, view, RHI_METAL_GIVEN_STORAGE_IMAGE, StockSampler_NearestClamp);
   RHI_METAL_LIST(self)->mt_self_rect.extent.width = 0;
}

static void commandbuffer_set_buffer_view(struct CommandBuffer *self, unsigned set,
      unsigned binding, const BufferView *view)
{
   self->bindings.bindings[set][binding].buffer_view = (VkBufferView)(uintptr_t)view;
   RHI_METAL_LIST(self)->mt_slot_kind[set][binding] = RHI_METAL_GIVEN_BUFFER_VIEW;
   RHI_METAL_LIST(self)->mt_bindings_dirty = 1;
}

static void commandbuffer_set_storage_buffer(struct CommandBuffer *self, unsigned set,
      unsigned binding, const Buffer *buffer, VkDeviceSize offset, VkDeviceSize range)
{
   ResourceBinding *b = &self->bindings.bindings[set][binding];
   b->buffer.buffer = (VkBuffer)(uintptr_t)buffer;
   b->buffer.offset = offset;
   b->buffer.range = range;
   RHI_METAL_LIST(self)->mt_slot_kind[set][binding] = RHI_METAL_GIVEN_STORAGE_BUFFER;
   RHI_METAL_LIST(self)->mt_bindings_dirty = 1;
}

static void commandbuffer_set_input_attachments(struct CommandBuffer *self, unsigned set,
      unsigned start_binding)
{
   rhi_metal_set_image(self, set, start_binding, RHI_METAL_LIST(self)->mt_color[0],
         RHI_METAL_GIVEN_ATTACHMENT, StockSampler_NearestClamp);
   RHI_METAL_LIST(self)->mt_attachment_rect.extent.width = 0;
}

static bool device_input_attachment_is_copy(void) { return true; }
static bool device_can_sample_render_target(void) { return false; }
static unsigned device_frame_context_count(const Device *self) { (void)self; return RHI_METAL_FRAMES; }
static bool device_can_store_multisampled(void) { return false; }
static bool device_can_load_own_stores(void) { return false; }
static bool device_can_blit_images(void) { return false; }

static void device_set_blit_program(Device *self, Program *program)
{
   (void)self;
   rhi_metal.mt_blit_program = program;
}

static void device_set_feedback_copy_program(Device *self, Program *program)
{
   (void)self;
   rhi_metal.mt_copy_program = program;
}

static void commandbuffer_set_input_attachment_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   RHI_METAL_LIST(self)->mt_attachment_rect = *rect;
}

static void commandbuffer_set_self_read_rect(struct CommandBuffer *self, const VkRect2D *rect)
{
   RHI_METAL_LIST(self)->mt_self_rect = *rect;
}

static void commandbuffer_host_buffer_reads(struct CommandBuffer *self,
      const Buffer *buffer, VkDeviceSize offset, VkDeviceSize size)
{
   (void)self; (void)buffer; (void)offset; (void)size;
}

static void *commandbuffer_allocate_constant_data(struct CommandBuffer *self, unsigned set,
      unsigned binding, VkDeviceSize size)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   cs->mt_bindings_dirty = 1;
   return rhi_metal_upload((rhi_metal_uint)((size + 15) & ~(VkDeviceSize)15), RHI_METAL_CONSTANT_ALIGN,
         &cs->mt_constants[set][binding]);
}

static void rhi_metal_set_vertices(CommandBuffer *cb, uint32_t binding, const rhi_metal_place *at,
      VkDeviceSize stride, VkVertexInputRate step_rate)
{
   RHI_METAL_LIST(cb)->mt_vertices[binding] = *at;
   if (cb->vbo.strides[binding] != stride || cb->vbo.input_rates[binding] != step_rate)
      commandbuffer_set_dirty(cb, COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT);
   cb->vbo.strides[binding] = stride;
   cb->vbo.input_rates[binding] = step_rate;
   cb->dirty_vbos |= 1u << binding;
}

static void *commandbuffer_allocate_vertex_data(struct CommandBuffer *self, unsigned binding,
      VkDeviceSize size, VkDeviceSize stride, VkVertexInputRate step_rate)
{
   rhi_metal_place at;
   void *p = rhi_metal_upload((rhi_metal_uint)size, 16, &at);
   if (p)
      rhi_metal_set_vertices(self, binding, &at, stride, step_rate);
   return p;
}

static uint32_t *commandbuffer_allocate_index_data(struct CommandBuffer *self, uint32_t count)
{
   return (uint32_t *)rhi_metal_upload((rhi_metal_uint)count * 4, 16, &RHI_METAL_LIST(self)->mt_indices);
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
   rhi_metal_place at;
   at.mt_buffer = RHI_METAL_BUFFER(buffer)->mt_buffer;
   at.mt_offset = (rhi_metal_uint)offset;
   rhi_metal_set_vertices(self, binding, &at, stride, step_rate);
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

static uint32_t rhi_metal_blend_factor(unsigned factor)
{
   switch (factor)
   {
      case VK_BLEND_FACTOR_ZERO:                     return 0;
      case VK_BLEND_FACTOR_SRC_COLOR:                return 2;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:      return 3;
      case VK_BLEND_FACTOR_SRC_ALPHA:                return 4;
      case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:      return 5;
      case VK_BLEND_FACTOR_DST_COLOR:                return 6;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR:      return 7;
      case VK_BLEND_FACTOR_DST_ALPHA:                return 8;
      case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:      return 9;
      case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE:       return 10;
      case VK_BLEND_FACTOR_CONSTANT_COLOR:           return 11;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: return 12;
      case VK_BLEND_FACTOR_CONSTANT_ALPHA:           return 13;
      case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return 14;
      default: break;
   }
   return 1;   /* one */
}

static uint32_t rhi_metal_blend_op(unsigned op)
{
   switch (op)
   {
      case VK_BLEND_OP_SUBTRACT:         return 1;
      case VK_BLEND_OP_REVERSE_SUBTRACT: return 2;
      case VK_BLEND_OP_MIN:              return 3;
      case VK_BLEND_OP_MAX:              return 4;
      default: break;
   }
   return 0;   /* add */
}

static unsigned rhi_metal_vertex_format(VkFormat format)
{
   switch (format)
   {
      case VK_FORMAT_R32_SFLOAT:          return 28;
      case VK_FORMAT_R32G32_SFLOAT:       return 29;
      case VK_FORMAT_R32G32B32_SFLOAT:    return 30;
      case VK_FORMAT_R32G32B32A32_SFLOAT: return 31;
      case VK_FORMAT_R32_SINT:            return 32;
      case VK_FORMAT_R32G32B32A32_SINT:   return 35;
      case VK_FORMAT_R32_UINT:            return 36;
      case VK_FORMAT_R32G32_UINT:         return 37;
      case VK_FORMAT_R32G32B32A32_UINT:   return 39;
      case VK_FORMAT_R16G16B16A16_UINT:   return 15;
      case VK_FORMAT_R16G16B16A16_SINT:   return 18;
      case VK_FORMAT_R16G16B16A16_UNORM:  return 21;
      case VK_FORMAT_R16G16_SFLOAT:       return 25;
      case VK_FORMAT_R16G16B16A16_SFLOAT: return 27;
      case VK_FORMAT_R8G8B8A8_UINT:       return 3;
      case VK_FORMAT_R8G8B8A8_UNORM:      return 9;
      default: break;
   }
   return 0;
}

/* What Vulkan makes a pipeline of, as far as Metal does. */
static bool rhi_metal_fill_recipe(const CommandBuffer *cb, const rhi_metal_list *cs, rhi_metal_recipe *r)
{
   const rhi_metal_program *p = (const rhi_metal_program *)cb->current_program;
   const State *st = &cb->static_state.state;
   uint32_t reads;
   unsigned i;
   memset(r, 0, sizeof(*r));
   r->mt_vertex   = p->mt_places[RHI_METAL_STAGE_VERTEX];
   r->mt_fragment = p->mt_places[RHI_METAL_STAGE_FRAGMENT];
   if (st->blend_enable)
      r->mt_blend = 1u | rhi_metal_blend_factor(st->src_color_blend) << 1 |
         rhi_metal_blend_factor(st->dst_color_blend) << 5 |
         rhi_metal_blend_factor(st->src_alpha_blend) << 9 |
         rhi_metal_blend_factor(st->dst_alpha_blend) << 13 |
         rhi_metal_blend_op(st->color_blend_op) << 17 | rhi_metal_blend_op(st->alpha_blend_op) << 20;
   if (st->alpha_to_coverage)
      r->mt_flags |= RHI_METAL_FLAG_COVERAGE;
   if (cs->mt_no_color)
      r->mt_flags |= RHI_METAL_FLAG_NO_COLOR;
   r->mt_num_color = cs->mt_num_color;
   for (i = 0; i < cs->mt_num_color; i++)
      r->mt_formats[i] = cs->mt_targets[i].mt_format;
   r->mt_depth   = cs->mt_has_depth ? RHI_MTL_DEPTH32 : 0;
   r->mt_samples = cs->mt_samples;
   reads = rhi_metal_shader_infos[r->mt_vertex].input_mask;
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      if (reads & (1u << i))
      {
         const VertexAttribState *attr = &cb->attribs[i];
         if (!(r->mt_attribs[i].mt_format = rhi_metal_vertex_format(attr->format)))
         {
            LOGE("[Metal] vertex format %d is not known\n", (int)attr->format);
            return false;
         }
         r->mt_attribs[i].mt_offset = attr->offset;
         r->mt_attribs[i].mt_buffer = attr->binding;
         r->mt_strides[attr->binding] = (uint32_t)cb->vbo.strides[attr->binding] |
            (cb->vbo.input_rates[attr->binding] == VK_VERTEX_INPUT_RATE_INSTANCE ? RHI_METAL_PER_INSTANCE : 0);
      }
   return true;
}

/* Asks Metal for the pipeline. From any thread. */
static id rhi_metal_build(const rhi_metal_recipe *r)
{
   id pool = rhi_metal_pool_new();
   id desc = rhi_metal_new("MTLRenderPipelineDescriptor");
   id colors, error = NULL, state = NULL;
   unsigned i, num = 0;
   if (!desc)
   {
      rhi_metal_pool_drain(pool);
      return NULL;
   }
   rhi_metal_set_id(desc, "setVertexFunction:", rhi_metal.mt_functions[r->mt_vertex]);
   rhi_metal_set_id(desc, "setFragmentFunction:", rhi_metal.mt_functions[r->mt_fragment]);
   for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      num += r->mt_attribs[i].mt_format != 0;
   if (num)
   {
      id layout  = rhi_metal_send((id)objc_getClass("MTLVertexDescriptor"), "vertexDescriptor");
      id attribs = rhi_metal_send(layout, "attributes"), layouts = rhi_metal_send(layout, "layouts");
      for (i = 0; i < VULKAN_NUM_VERTEX_ATTRIBS; i++)
      {
         id a;
         if (!r->mt_attribs[i].mt_format)
            continue;
         a = rhi_metal_send_uint(attribs, "objectAtIndexedSubscript:", i);
         rhi_metal_set(a, "setFormat:", r->mt_attribs[i].mt_format);
         rhi_metal_set(a, "setOffset:", r->mt_attribs[i].mt_offset);
         rhi_metal_set(a, "setBufferIndex:", RHI_METAL_SLOT_VERTICES + r->mt_attribs[i].mt_buffer);
      }
      for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
      {
         id l;
         if (!r->mt_strides[i])
            continue;
         l = rhi_metal_send_uint(layouts, "objectAtIndexedSubscript:", RHI_METAL_SLOT_VERTICES + i);
         rhi_metal_set(l, "setStride:", r->mt_strides[i] & ~RHI_METAL_PER_INSTANCE);
         if (r->mt_strides[i] & RHI_METAL_PER_INSTANCE)
            rhi_metal_set(l, "setStepFunction:", RHI_MTL_STEP_PER_INSTANCE);
      }
      rhi_metal_set_id(desc, "setVertexDescriptor:", layout);
   }
   colors = rhi_metal_send(desc, "colorAttachments");
   for (i = 0; i < r->mt_num_color; i++)
   {
      id c = rhi_metal_send_uint(colors, "objectAtIndexedSubscript:", i);
      rhi_metal_set(c, "setPixelFormat:", r->mt_formats[i]);
      if (r->mt_flags & RHI_METAL_FLAG_NO_COLOR)
         rhi_metal_set(c, "setWriteMask:", 0);
      if (!(r->mt_blend & 1u))
         continue;
      rhi_metal_set_bool(c, "setBlendingEnabled:", 1);
      rhi_metal_set(c, "setSourceRGBBlendFactor:", (r->mt_blend >> 1) & 15);
      rhi_metal_set(c, "setDestinationRGBBlendFactor:", (r->mt_blend >> 5) & 15);
      rhi_metal_set(c, "setSourceAlphaBlendFactor:", (r->mt_blend >> 9) & 15);
      rhi_metal_set(c, "setDestinationAlphaBlendFactor:", (r->mt_blend >> 13) & 15);
      rhi_metal_set(c, "setRgbBlendOperation:", (r->mt_blend >> 17) & 7);
      rhi_metal_set(c, "setAlphaBlendOperation:", (r->mt_blend >> 20) & 7);
   }
   if (r->mt_depth)
      rhi_metal_set(desc, "setDepthAttachmentPixelFormat:", r->mt_depth);
   rhi_metal_set(desc, "setSampleCount:", r->mt_samples);
   if (r->mt_flags & RHI_METAL_FLAG_COVERAGE)
      rhi_metal_set_bool(desc, "setAlphaToCoverageEnabled:", 1);
   state = ((id (*)(id, SEL, id, id *))rhi_metal_message)(rhi_metal.mt_device,
         RHI_METAL_SEL("newRenderPipelineStateWithDescriptor:error:"), desc, &error);
   if (!state)
      rhi_metal_log_error("a pipeline state was refused", error);
   rhi_metal_release(&desc);
   rhi_metal_pool_drain(pool);
   return state;
}

static id rhi_metal_build_compute(const rhi_metal_program *p)
{
   const int place = p->mt_places[RHI_METAL_STAGE_COMPUTE];
   const uint16_t *group = rhi_metal_shader_infos[place].group;
   id pool = rhi_metal_pool_new(), error = NULL;
   id state = ((id (*)(id, SEL, id, id *))rhi_metal_message)(rhi_metal.mt_device,
         RHI_METAL_SEL("newComputePipelineStateWithFunction:error:"), rhi_metal.mt_functions[place], &error);
   if (!state)
      rhi_metal_log_error("a compute pipeline state was refused", error);
   else if (rhi_metal_get(state, "maxTotalThreadsPerThreadgroup") <
         (rhi_metal_uint)group[0] * group[1] * group[2])
   {
      LOGE("[Metal] this GPU runs no threadgroup of %u by %u\n", group[0], group[1]);
      rhi_metal_release(&state);
   }
   rhi_metal_pool_drain(pool);
   return state;
}

/* The recipe's place in the table, new or not; NULL when it is full. */
static rhi_metal_pipeline *rhi_metal_find(const rhi_metal_recipe *r)
{
   const uint8_t *d = (const uint8_t *)r;
   uint32_t hash = 2166136261u;
   unsigned i, at;
   for (i = 0; i < sizeof(*r); i++)
      hash = (hash ^ d[i]) * 16777619u;
   if (!hash)
      hash = 1;
   for (i = 0, at = hash; i < RHI_METAL_PIPELINES; i++, at++)
   {
      rhi_metal_pipeline *e = &rhi_metal.mt_pipelines[at & (RHI_METAL_PIPELINES - 1)];
      if (e->mt_hash == hash && !memcmp(&e->mt_recipe, r, sizeof(*r)))
         return e;
      if (!e->mt_hash)
      {
         e->mt_hash   = hash;
         e->mt_recipe = *r;
         return e;
      }
   }
   return NULL;
}

/* ------------------------------------------------------------------ */
/* Pipelines made ahead of the draws that need them                   */

static void rhi_metal_warm_thread(void *data)
{
   const unsigned k = (unsigned)(uintptr_t)data;
   const unsigned computes = rhi_metal.mt_warm_num_computes;
   unsigned i;
   for (i = rhi_metal.mt_warm[k].mt_first; i < computes + rhi_metal.mt_warm_num_draws;
         i += rhi_metal.mt_warm[k].mt_step)
      if (i < computes)
         rhi_metal.mt_warm_computes[i]->mt_compute = rhi_metal_build_compute(rhi_metal.mt_warm_computes[i]);
      else
         rhi_metal.mt_warm_draws[i - computes]->mt_state =
            rhi_metal_build(&rhi_metal.mt_warm_draws[i - computes]->mt_recipe);
   retro_atomic_fetch_add_int(&rhi_metal.mt_warm_ended, 1);
}

/* The threads have ended, or are waited for: before the first frame, or
 * for a draw that comes sooner. */
static void rhi_metal_warm_end(void)
{
   unsigned i;
   if (!rhi_metal.mt_warm_total)
      return;
   for (i = 0; i < RHI_METAL_WARM_THREADS; i++)
      if (rhi_metal.mt_warm[i].mt_thread)
      {
         sthread_join(rhi_metal.mt_warm[i].mt_thread);
         rhi_metal.mt_warm[i].mt_thread = NULL;
      }
   for (i = 0; i < rhi_metal.mt_warm_num_draws; i++)
      rhi_metal.mt_warm_draws[i]->mt_made = 1;
   for (i = 0; i < rhi_metal.mt_warm_num_computes; i++)
      rhi_metal.mt_warm_computes[i]->mt_compute_failed = !rhi_metal.mt_warm_computes[i]->mt_compute;
   LOGI("[Metal warm] %u pipelines and %u compute pipelines made on %u threads\n",
         rhi_metal.mt_warm_num_draws, rhi_metal.mt_warm_num_computes, rhi_metal.mt_warm_threads);
   rhi_metal.mt_warm_num_draws = rhi_metal.mt_warm_num_computes = 0;
   rhi_metal.mt_warm_threads = rhi_metal.mt_warm_total = 0;
}

/* Starts what is listed, and the compute programs that have no pipeline
 * yet, while the renderer goes on starting and the content loads. */
static void rhi_metal_warm_start(void)
{
   unsigned k, want = cpu_features_get_core_amount();
   rhi_metal_program *p;
   rhi_metal.mt_warm_num_computes = 0;
   for (p = rhi_metal.mt_programs; p; p = p->mt_next_program)
      if (p->mt_places[RHI_METAL_STAGE_COMPUTE] >= 0 && !p->mt_compute && !p->mt_compute_failed &&
            rhi_metal.mt_warm_num_computes < RHI_METAL_NUM_SHADERS)
         rhi_metal.mt_warm_computes[rhi_metal.mt_warm_num_computes++] = p;
   if (want > RHI_METAL_WARM_THREADS)
      want = RHI_METAL_WARM_THREADS;
   if (want > rhi_metal.mt_warm_num_draws + rhi_metal.mt_warm_num_computes)
      want = rhi_metal.mt_warm_num_draws + rhi_metal.mt_warm_num_computes;
   rhi_metal.mt_warm_total = want;
   retro_atomic_int_init(&rhi_metal.mt_warm_ended, 0);
   for (k = 0; k < want; k++)
   {
      rhi_metal.mt_warm[k].mt_first = k;
      rhi_metal.mt_warm[k].mt_step  = want;
   }
   for (k = 0; k < want; k++)
      if ((rhi_metal.mt_warm[k].mt_thread = sthread_create(rhi_metal_warm_thread, (void *)(uintptr_t)k)))
         rhi_metal.mt_warm_threads++;
      else   /* (no thread: its share here) */
         rhi_metal_warm_thread((void *)(uintptr_t)k);
}

static unsigned device_prepares_pipelines(Device *self) { (void)self; return DEVICE_PREPARES_STATES; }
static void device_prepared_in_use(Device *self) { (void)self; }

/* The state set and the bindings made until the end are the list's own:
 * the command buffer comes back as it was, with nothing recorded. */
static void commandbuffer_prepare_begin(struct CommandBuffer *self)
{
   rhi_metal_warm_end();
   rhi_metal.mt_prepare_saved = *self;
   rhi_metal.mt_prepare_list  = *RHI_METAL_LIST(self);
   memset(self->vbo.input_rates, 0, sizeof(self->vbo.input_rates));
   self->framebuffer = (const Framebuffer *)(uintptr_t)1;
}

static void commandbuffer_prepare_draw(struct CommandBuffer *self)
{
   rhi_metal_recipe r;
   rhi_metal_pipeline *e;
   unsigned i;
   const rhi_metal_program *p = (const rhi_metal_program *)self->current_program;
   if (!p || p->mt_places[RHI_METAL_STAGE_VERTEX] < 0 || !rhi_metal_fill_recipe(self, RHI_METAL_LIST(self), &r) ||
         !(e = rhi_metal_find(&r)) || e->mt_made || rhi_metal.mt_warm_num_draws == RHI_METAL_WARM_MAX)
      return;
   for (i = 0; i < rhi_metal.mt_warm_num_draws; i++)
      if (rhi_metal.mt_warm_draws[i] == e)
         return;
   rhi_metal.mt_warm_draws[rhi_metal.mt_warm_num_draws++] = e;
}

/* (a compute program has the one pipeline) */
static void commandbuffer_prepare_dispatch(struct CommandBuffer *self) { (void)self; }

static void rhi_metal_fill_state(CommandBuffer *cb);

static void commandbuffer_prepare_target(struct CommandBuffer *self, const PrepareTarget *target)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   unsigned i;
   cs->mt_targets[0].mt_format = rhi_metal_format(target->color, NULL);
   cs->mt_num_color = 1;
   for (i = 0; i < 2 && target->also[i] != VK_FORMAT_UNDEFINED; i++)
      cs->mt_targets[cs->mt_num_color++].mt_format = rhi_metal_format(target->also[i], NULL);
   cs->mt_has_depth = target->depth != VK_FORMAT_UNDEFINED;
   cs->mt_samples   = target->samples ? target->samples : 1;
   self->vbo.strides[0] = target->stride;
   if (cs->mt_has_depth)
   {
      /* (the layer's clears inside such a pass) */
      const CommandBuffer saved = *self;
      rhi_metal_fill_state(self);
      commandbuffer_prepare_draw(self);
      cs->mt_no_color = 1;
      commandbuffer_prepare_draw(self);
      cs->mt_no_color = 0;
      *self = saved;
   }
}

static void rhi_metal_corner_state(CommandBuffer *cb)
{
   rhi_metal_place at;
   commandbuffer_set_quad_state(cb);
   commandbuffer_set_primitive_topology(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_vertex_attrib(cb, 0, 0, VK_FORMAT_R32G32_SFLOAT, 0);
   at.mt_buffer = rhi_metal.mt_corners;
   at.mt_offset = 0;
   rhi_metal_set_vertices(cb, 0, &at, 8, VK_VERTEX_INPUT_RATE_VERTEX);
}

static void commandbuffer_prepare_end(struct CommandBuffer *self)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   /* The layer's own draw, a replacement page's levels: with the first
    * replaced texture otherwise, in play. */
   if (rhi_metal.mt_blit_program)
   {
      PrepareTarget page;
      memset(&page, 0, sizeof(page));
      page.color   = VK_FORMAT_R8G8B8A8_UNORM;
      page.samples = 1;
      commandbuffer_prepare_target(self, &page);
      commandbuffer_set_program(self, rhi_metal.mt_blit_program);
      rhi_metal_corner_state(self);
      commandbuffer_prepare_draw(self);
   }
   *self = rhi_metal.mt_prepare_saved;
   *cs   = rhi_metal.mt_prepare_list;
   cs->mt_pipeline       = NULL;
   cs->mt_bindings_dirty = 1;
   self->dirty      = ~0u;
   self->dirty_sets = ~0u;
   self->dirty_vbos = ~0u;
   rhi_metal_warm_start();
}

/* The pipeline of the state as it is. */
static const rhi_metal_pipeline *rhi_metal_pipeline_of(CommandBuffer *cb, rhi_metal_list *cs)
{
   rhi_metal_recipe r;
   rhi_metal_pipeline *e;
   if (!rhi_metal_fill_recipe(cb, cs, &r) || !(e = rhi_metal_find(&r)))
      return NULL;
   if (!e->mt_made)
   {
      rhi_metal_warm_end();
      if (!e->mt_made)
      {
         e->mt_state = rhi_metal_build(&r);
         e->mt_made  = 1;
         rhi_metal.mt_made_at_draw++;
         LOGI("[Metal] a pipeline was made at its draw (%u so far; shaders %d, %d)\n",
               rhi_metal.mt_made_at_draw, r.mt_vertex, r.mt_fragment);
      }
   }
   return e;
}

/* ------------------------------------------------------------------ */
/* Draw-time binding                                                  */

static void rhi_metal_bind_buffer(rhi_metal_list *cs, unsigned stage, unsigned slot, const rhi_metal_place *at)
{
   rhi_metal_place *is = &cs->mt_buffers[stage][slot];
   if (is->mt_buffer == at->mt_buffer)
   {
      if (is->mt_offset != at->mt_offset)
         ((void (*)(id, SEL, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(cs->mt_encoder,
               rhi_metal.mt_sel_buffer_offset[stage], at->mt_offset, slot);
   }
   else
      ((void (*)(id, SEL, id, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(cs->mt_encoder,
            rhi_metal.mt_sel_buffer[stage], at->mt_buffer, at->mt_offset, slot);
   *is = *at;
}

static void rhi_metal_bind_texture(rhi_metal_list *cs, unsigned stage, unsigned slot, id texture)
{
   if (cs->mt_textures[stage][slot] == texture)
      return;
   cs->mt_textures[stage][slot] = texture;
   ((void (*)(id, SEL, id, rhi_metal_uint))rhi_metal_message)(cs->mt_encoder,
         rhi_metal.mt_sel_texture[stage], texture, slot);
}

static const ImageView *rhi_metal_given_view(const CommandBuffer *cb, const rhi_metal_list *cs,
      const struct rhi_metal_binding *b)
{
   const unsigned kind = cs->mt_slot_kind[b->set][b->binding];
   if (kind != RHI_METAL_GIVEN_TEXTURE && kind != RHI_METAL_GIVEN_STORAGE_IMAGE &&
         kind != RHI_METAL_GIVEN_ATTACHMENT)
      return NULL;
   return (const ImageView *)(uintptr_t)cb->bindings.bindings[b->set][b->binding].image.fp.imageView;
}

/* Binds what differs from what the encoder has. @written: the image a
 * dispatch writes; where it reads that too it is given the copy. A
 * shader can name what it does not read this time and nothing was bound
 * for: it is given something of the right kind, as Metal wants. */
static void rhi_metal_bind_stage(CommandBuffer *cb, rhi_metal_list *cs, unsigned stage, int place,
      const rhi_metal_image *written)
{
   const struct rhi_metal_shader_info *info = &rhi_metal_shader_infos[place];
   unsigned i;
   for (i = 0; i < info->num_bindings; i++)
   {
      const struct rhi_metal_binding *b = &info->bindings[i];
      switch (b->kind)
      {
         case RHI_METAL_BIND_TEXTURE:
         case RHI_METAL_BIND_IMAGE_READ:
         case RHI_METAL_BIND_IMAGE_WRITE:
         {
            const ImageView *view = rhi_metal_given_view(cb, cs, b);
            rhi_metal_view *v = view ? RHI_METAL_VIEW(view) : NULL;
            id texture = v ? v->mt_texture : NULL;
            if (v && ((v->mt_owner == written && b->kind != RHI_METAL_BIND_IMAGE_WRITE) ||
                     cs->mt_slot_kind[b->set][b->binding] == RHI_METAL_GIVEN_ATTACHMENT))
               texture = rhi_metal_copy_of(v->mt_owner);
            if (!texture)
               texture = rhi_metal.mt_nothing[b->type];
            rhi_metal_bind_texture(cs, stage, b->slot, texture);
            if (b->kind == RHI_METAL_BIND_TEXTURE && b->slot < RHI_METAL_SAMPLER_SLOTS)
            {
               const int8_t sampler = view ? (int8_t)cs->mt_slot_sampler[b->set][b->binding] : 0;
               if (cs->mt_samplers[stage][b->slot] != sampler)
               {
                  cs->mt_samplers[stage][b->slot] = sampler;
                  ((void (*)(id, SEL, id, rhi_metal_uint))rhi_metal_message)(cs->mt_encoder,
                        rhi_metal.mt_sel_sampler[stage], rhi_metal.mt_samplers[sampler], b->slot);
               }
            }
            break;
         }
         case RHI_METAL_BIND_UBO:
         case RHI_METAL_BIND_SSBO:
         case RHI_METAL_BIND_TEXEL:
         {
            const ResourceBinding *rb = &cb->bindings.bindings[b->set][b->binding];
            const unsigned kind = cs->mt_slot_kind[b->set][b->binding];
            rhi_metal_place at;
            at.mt_buffer = NULL;
            at.mt_offset = 0;
            if (b->kind == RHI_METAL_BIND_UBO)
               at = cs->mt_constants[b->set][b->binding];
            else if (b->kind == RHI_METAL_BIND_SSBO && kind == RHI_METAL_GIVEN_STORAGE_BUFFER && rb->buffer.buffer)
            {
               at.mt_buffer = RHI_METAL_BUFFER((const Buffer *)(uintptr_t)rb->buffer.buffer)->mt_buffer;
               at.mt_offset = (rhi_metal_uint)rb->buffer.offset;
            }
            else if (b->kind == RHI_METAL_BIND_TEXEL && kind == RHI_METAL_GIVEN_BUFFER_VIEW && rb->buffer_view)
            {
               const rhi_metal_view *v = RHI_METAL_VIEW((const BufferView *)(uintptr_t)rb->buffer_view);
               at.mt_buffer = v->mt_buffer;
               at.mt_offset = v->mt_offset;
            }
            if (!at.mt_buffer)
            {
               at.mt_buffer = rhi_metal.mt_nothing_buffer;
               at.mt_offset = 0;
            }
            rhi_metal_bind_buffer(cs, stage, b->slot, &at);
            break;
         }
         default:
            break;
      }
   }
}

/* The specialization constants and push constants: a uniform buffer for
 * each set of values, not for each draw. */
static bool rhi_metal_bind_values(CommandBuffer *cb, rhi_metal_list *cs,
      const rhi_metal_program *p, const uint32_t *groups)
{
   unsigned stage;
   if (p->mt_reads_spec)
   {
      uint32_t spec[RHI_METAL_SPEC_WORDS];
      const uint32_t mask = cb->static_state.state.spec_constant_mask;
      memcpy(spec, p->mt_spec_defaults, sizeof(spec));
      for (stage = 0; stage < VULKAN_NUM_SPEC_CONSTANTS; stage++)
         if (mask & (1u << stage))
            spec[stage] = cb->potential_static_state.spec_constants[stage];
      if (groups)
         memcpy(spec + 32, groups, 3 * sizeof(*groups));
      if (!cs->mt_spec_at.mt_buffer || memcmp(spec, cs->mt_spec, sizeof(spec)))
      {
         void *to = rhi_metal_upload(sizeof(spec), RHI_METAL_CONSTANT_ALIGN, &cs->mt_spec_at);
         if (!to)
            return false;
         memcpy(to, spec, sizeof(spec));
         memcpy(cs->mt_spec, spec, sizeof(spec));
      }
      for (stage = 0; stage < RHI_METAL_NUM_STAGES; stage++)
         if (p->mt_reads_spec & (1u << stage))
            rhi_metal_bind_buffer(cs, stage, RHI_METAL_SLOT_SPEC, &cs->mt_spec_at);
   }
   if (p->mt_reads_push)
   {
      if (!cs->mt_push_at.mt_buffer || memcmp(cb->bindings.push_constant_data, cs->mt_push, sizeof(cs->mt_push)))
      {
         void *to = rhi_metal_upload(sizeof(cs->mt_push), RHI_METAL_CONSTANT_ALIGN, &cs->mt_push_at);
         if (!to)
            return false;
         memcpy(to, cb->bindings.push_constant_data, sizeof(cs->mt_push));
         memcpy(cs->mt_push, cb->bindings.push_constant_data, sizeof(cs->mt_push));
      }
      for (stage = 0; stage < RHI_METAL_NUM_STAGES; stage++)
         if (p->mt_reads_push & (1u << stage))
            rhi_metal_bind_buffer(cs, stage, RHI_METAL_SLOT_PUSH, &cs->mt_push_at);
   }
   return true;
}

/* The scissor, inside the target as Metal has to have it. False when
 * nothing is left of it. */
static bool rhi_metal_bind_scissor(rhi_metal_list *cs, const VkRect2D *rect)
{
   int64_t l = rect->offset.x, t = rect->offset.y;
   int64_t r = l + rect->extent.width, b = t + rect->extent.height;
   if (l < 0) l = 0;
   if (t < 0) t = 0;
   if (r > (int64_t)cs->mt_target_width)  r = cs->mt_target_width;
   if (b > (int64_t)cs->mt_target_height) b = cs->mt_target_height;
   if (r <= l || b <= t)
      return false;
   if (!cs->mt_scissor_set || memcmp(rect, &cs->mt_scissor, sizeof(*rect)))
   {
      rhi_metal_rect s;
      s.x      = (rhi_metal_uint)l;
      s.y      = (rhi_metal_uint)t;
      s.width  = (rhi_metal_uint)(r - l);
      s.height = (rhi_metal_uint)(b - t);
      ((void (*)(id, SEL, rhi_metal_rect))rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_scissor, s);
      cs->mt_scissor     = *rect;
      cs->mt_scissor_set = 1;
   }
   return true;
}

static void rhi_metal_copy_attachment(CommandBuffer *cb, rhi_metal_list *cs, const ImageView *view);

/* The attachment the fragment shader reads, if it does. */
static const ImageView *rhi_metal_attachment_read(const CommandBuffer *cb, const rhi_metal_list *cs, int place)
{
   const struct rhi_metal_shader_info *info = &rhi_metal_shader_infos[place];
   unsigned i;
   for (i = 0; i < info->num_bindings; i++)
      if (info->bindings[i].kind == RHI_METAL_BIND_TEXTURE &&
            cs->mt_slot_kind[info->bindings[i].set][info->bindings[i].binding] == RHI_METAL_GIVEN_ATTACHMENT)
         return rhi_metal_given_view(cb, cs, &info->bindings[i]);
   return NULL;
}

static bool rhi_metal_flush_graphics(CommandBuffer *cb)
{
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   const rhi_metal_program *p = (const rhi_metal_program *)cb->current_program;
   const State *st = &cb->static_state.state;
   const ImageView *attachment;
   int state;
   unsigned i;
   if (!p || p->mt_places[RHI_METAL_STAGE_VERTEX] < 0 || !cs->mt_in_pass)
      return false;
   if ((attachment = rhi_metal_attachment_read(cb, cs, p->mt_places[RHI_METAL_STAGE_FRAGMENT])))
      rhi_metal_copy_attachment(cb, cs, attachment);
   if (!rhi_metal_draw_encoder(cb))
      return false;
   if (!cs->mt_pipeline || (cb->dirty & (COMMAND_BUFFER_DIRTY_STATIC_STATE_BIT |
               COMMAND_BUFFER_DIRTY_STATIC_VERTEX_BIT | COMMAND_BUFFER_DIRTY_PIPELINE_BIT)))
      cs->mt_pipeline = rhi_metal_pipeline_of(cb, cs);
   if (!cs->mt_pipeline || !cs->mt_pipeline->mt_state || !rhi_metal_bind_scissor(cs, &cb->scissor))
      return false;
   if (cs->mt_pipeline != cs->mt_pipeline_set)
   {
      ((void (*)(id, SEL, id))rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_pipeline,
            cs->mt_pipeline->mt_state);
      cs->mt_pipeline_set = cs->mt_pipeline;
   }
   if (cs->mt_has_depth)
   {
      state = (st->depth_test ? (int)st->depth_compare : 7) | (st->depth_write ? 8 : 0);
      if (state != cs->mt_depth_state)
      {
         ((void (*)(id, SEL, id))rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_depth_state,
               rhi_metal.mt_depth_states[state]);
         cs->mt_depth_state = state;
      }
   }
   state = st->cull_mode == VK_CULL_MODE_BACK_BIT ? 2 : st->cull_mode == VK_CULL_MODE_FRONT_BIT ? 1 : 0;
   if (state != cs->mt_cull)
   {
      /* (counter clockwise is the front, as on the other layers) */
      rhi_metal_set(cs->mt_encoder, "setFrontFacingWinding:", 1);
      ((void (*)(id, SEL, rhi_metal_uint))rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_cull,
            (rhi_metal_uint)state);
      cs->mt_cull = state;
   }
   if (st->blend_enable && (!cs->mt_blend_constant_set || memcmp(cs->mt_blend_constant,
               cb->potential_static_state.blend_constants, sizeof(cs->mt_blend_constant))))
   {
      memcpy(cs->mt_blend_constant, cb->potential_static_state.blend_constants, sizeof(cs->mt_blend_constant));
      ((void (*)(id, SEL, float, float, float, float))rhi_metal_message)(cs->mt_encoder,
            rhi_metal.mt_sel_blend_color, cs->mt_blend_constant[0], cs->mt_blend_constant[1],
            cs->mt_blend_constant[2], cs->mt_blend_constant[3]);
      cs->mt_blend_constant_set = 1;
   }
   if (!cs->mt_viewport_set || memcmp(&cb->viewport, &cs->mt_viewport, sizeof(cb->viewport)))
   {
      /* (y is turned over by the vertex functions: row 0 of a target is
       * clip space's y = -1 of Vulkan) */
      rhi_metal_viewport vp;
      vp.x      = cb->viewport.x;
      vp.y      = cb->viewport.y;
      vp.width  = cb->viewport.width;
      vp.height = cb->viewport.height;
      vp.znear  = cb->viewport.minDepth;
      vp.zfar   = cb->viewport.maxDepth;
      ((void (*)(id, SEL, rhi_metal_viewport))rhi_metal_message)(cs->mt_encoder,
            rhi_metal.mt_sel_viewport, vp);
      cs->mt_viewport     = cb->viewport;
      cs->mt_viewport_set = 1;
   }
   for (i = 0; i < VULKAN_NUM_VERTEX_BUFFERS; i++)
      if (cs->mt_pipeline->mt_recipe.mt_strides[i])
      {
         if (!cs->mt_vertices[i].mt_buffer)
            return false;
         rhi_metal_bind_buffer(cs, RHI_METAL_STAGE_VERTEX, RHI_METAL_SLOT_VERTICES + i, &cs->mt_vertices[i]);
      }
   cb->dirty_vbos = 0;
   if (cs->mt_bindings_dirty)
   {
      rhi_metal_bind_stage(cb, cs, RHI_METAL_STAGE_VERTEX, p->mt_places[RHI_METAL_STAGE_VERTEX], NULL);
      rhi_metal_bind_stage(cb, cs, RHI_METAL_STAGE_FRAGMENT, p->mt_places[RHI_METAL_STAGE_FRAGMENT], NULL);
      cs->mt_bindings_dirty = 0;
   }
   if (!rhi_metal_bind_values(cb, cs, p, NULL))
      return false;
   cb->dirty = 0;
   return true;
}

static rhi_metal_uint rhi_metal_primitive(const CommandBuffer *cb)
{
   switch (cb->static_state.state.topology)
   {
      case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:     return 0;
      case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:      return 1;
      case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:     return 2;
      case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: return 4;
      default: break;
   }
   return 3;   /* triangles */
}

/* (no draw of the renderer's starts at another instance than the first,
 * which not every GPU can) */
static void commandbuffer_draw(struct CommandBuffer *self, uint32_t vertex_count,
      uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance)
{
   (void)first_instance;
   if (vertex_count && instance_count && rhi_metal_flush_graphics(self))
      ((void (*)(id, SEL, rhi_metal_uint, rhi_metal_uint, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(
            RHI_METAL_LIST(self)->mt_encoder, rhi_metal.mt_sel_draw, rhi_metal_primitive(self),
            first_vertex, vertex_count, instance_count);
}

static void commandbuffer_draw_indexed(struct CommandBuffer *self, uint32_t index_count,
      uint32_t first_index)
{
   const rhi_metal_list *cs = RHI_METAL_LIST(self);
   if (index_count && cs->mt_indices.mt_buffer && rhi_metal_flush_graphics(self))
      ((void (*)(id, SEL, rhi_metal_uint, rhi_metal_uint, rhi_metal_uint, id, rhi_metal_uint))
       rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_draw_indexed, rhi_metal_primitive(self),
            index_count, RHI_MTL_INDEX_UINT32, cs->mt_indices.mt_buffer,
            cs->mt_indices.mt_offset + (rhi_metal_uint)first_index * 4);
}

/* Part of a level of one texture to the same place in level 0 of another. */
static void rhi_metal_copy_part(rhi_metal_list *cs, id from, unsigned level, id to,
      unsigned x, unsigned y, unsigned w, unsigned h)
{
   rhi_metal_origin at;
   rhi_metal_size size;
   id copy = rhi_metal_copy_encoder(cs);
   if (!copy || !to)
      return;
   at.x = x;
   at.y = y;
   at.z = 0;
   size.width  = w;
   size.height = h;
   size.depth  = 1;
   ((void (*)(id, SEL, id, rhi_metal_uint, rhi_metal_uint, rhi_metal_origin, rhi_metal_size, id,
              rhi_metal_uint, rhi_metal_uint, rhi_metal_origin))rhi_metal_message)(copy,
         RHI_METAL_SEL("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
         from, 0, level, at, size, to, 0, 0, at);
}

/* An image a dispatch both writes and reads (a VRAM to VRAM copy): what it
 * reads, into the image's copy. All of the level when the renderer did
 * not say what is read, or that runs past the edge. */
static const rhi_metal_image *rhi_metal_copy_self(CommandBuffer *cb, rhi_metal_list *cs, int place)
{
   const struct rhi_metal_shader_info *info = &rhi_metal_shader_infos[place];
   const VkRect2D *rect = &cs->mt_self_rect;
   const ImageView *view = NULL;
   rhi_metal_image *img;
   unsigned i, w, h;
   for (i = 0; i < info->num_bindings && !view; i++)
      if (info->bindings[i].kind == RHI_METAL_BIND_IMAGE_WRITE)
         view = rhi_metal_given_view(cb, cs, &info->bindings[i]);
   if (!view)
      return NULL;
   img = RHI_METAL_VIEW(view)->mt_owner;
   for (i = 0; i < info->num_bindings; i++)
      if (info->bindings[i].kind == RHI_METAL_BIND_IMAGE_READ || info->bindings[i].kind == RHI_METAL_BIND_TEXTURE)
      {
         const ImageView *read = rhi_metal_given_view(cb, cs, &info->bindings[i]);
         if (read && RHI_METAL_VIEW(read)->mt_owner == img)
            break;
      }
   if (i == info->num_bindings)
      return NULL;
   w = img->mt_width >> view->info.base_level;
   h = img->mt_height >> view->info.base_level;
   if (rect->extent.width && rect->extent.height && rect->offset.x >= 0 && rect->offset.y >= 0 &&
         (uint32_t)rect->offset.x + rect->extent.width <= w && (uint32_t)rect->offset.y + rect->extent.height <= h)
      rhi_metal_copy_part(cs, img->mt_texture, view->info.base_level, rhi_metal_copy_of(img),
            (unsigned)rect->offset.x, (unsigned)rect->offset.y, rect->extent.width, rect->extent.height);
   else
      rhi_metal_copy_part(cs, img->mt_texture, view->info.base_level, rhi_metal_copy_of(img), 0, 0,
            w ? w : 1, h ? h : 1);
   return img;
}

static void commandbuffer_dispatch(struct CommandBuffer *self, uint32_t groups_x,
      uint32_t groups_y, uint32_t groups_z)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   rhi_metal_program *p = (rhi_metal_program *)self->current_program;
   const rhi_metal_image *written;
   rhi_metal_size groups, threads;
   uint32_t counts[3];
   int place;
   if (!p || (place = p->mt_places[RHI_METAL_STAGE_COMPUTE]) < 0 || !groups_x || !groups_y || !groups_z)
      return;
   if (!p->mt_compute && !p->mt_compute_failed)
   {
      rhi_metal_warm_end();
      if (!p->mt_compute && !p->mt_compute_failed)
      {
         p->mt_compute        = rhi_metal_build_compute(p);
         p->mt_compute_failed = !p->mt_compute;
      }
   }
   if (!p->mt_compute)
      return;
   written = rhi_metal_copy_self(self, cs, place);
   if (!rhi_metal_compute_encoder(cs))
      return;
   if (p != cs->mt_compute_set)
   {
      ((void (*)(id, SEL, id))rhi_metal_message)(cs->mt_encoder, rhi_metal.mt_sel_compute_pipeline, p->mt_compute);
      cs->mt_compute_set = p;
   }
   counts[0] = groups_x;
   counts[1] = groups_y;
   counts[2] = groups_z;
   rhi_metal_bind_stage(self, cs, RHI_METAL_STAGE_COMPUTE, place, written);
   if (!rhi_metal_bind_values(self, cs, p, counts))
      return;
   groups.width   = groups_x;
   groups.height  = groups_y;
   groups.depth   = groups_z;
   threads.width  = rhi_metal_shader_infos[place].group[0];
   threads.height = rhi_metal_shader_infos[place].group[1];
   threads.depth  = rhi_metal_shader_infos[place].group[2];
   ((void (*)(id, SEL, rhi_metal_size, rhi_metal_size))rhi_metal_message)(cs->mt_encoder,
         rhi_metal.mt_sel_dispatch, groups, threads);
}

/* ------------------------------------------------------------------ */
/* Render targets                                                     */

/* @w, @h: the target's, of the level drawn to. */
static void rhi_metal_pass_defaults(CommandBuffer *cb, rhi_metal_list *cs, unsigned w, unsigned h,
      const VkRect2D *area)
{
   cs->mt_target_width  = w;
   cs->mt_target_height = h;
   cs->mt_in_pass       = 1;
   cs->mt_pass_opened   = 0;
   cs->mt_clear_parts   = 0;
   cs->mt_no_color      = 0;
   cs->mt_pipeline      = NULL;
   cb->viewport.x = 0.0f;
   cb->viewport.y = 0.0f;
   cb->viewport.width = (float)w;
   cb->viewport.height = (float)h;
   cb->viewport.minDepth = 0.0f;
   cb->viewport.maxDepth = 1.0f;
   cb->scissor = *area;
   cb->current_subpass = 0;
   /* The shared code asks "is there a framebuffer" of these. */
   cb->framebuffer = (const Framebuffer *)(uintptr_t)1;
   cb->actual_render_pass = (const RenderPass *)(uintptr_t)1;
}

static void rhi_metal_target_of(rhi_metal_target *t, const ImageView *view)
{
   const rhi_metal_image *img = RHI_METAL_VIEW(view)->mt_owner;
   t->mt_texture = img->mt_texture;
   t->mt_format  = img->mt_format;
   t->mt_level   = view->info.base_level;
}

static void commandbuffer_begin_render_pass(struct CommandBuffer *self,
      const RenderPassInfo *info, VkSubpassContents contents)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   const ImageView *any = info->num_color_attachments ? info->color_attachments[0] : info->depth_stencil;
   const ImageCreateInfo *ci = &any->info.image->create_info;
   const unsigned w = ci->width >> any->info.base_level ? ci->width >> any->info.base_level : 1;
   const unsigned h = ci->height >> any->info.base_level ? ci->height >> any->info.base_level : 1;
   VkRect2D area = info->render_area;
   uint32_t parts = 0;
   unsigned i;
   bool whole;
   (void)contents;
   rhi_metal_close(cs, 0);
   /* As Vulkan's render area: the pass clears and draws inside it only,
    * with the viewport the whole attachment (the shaders take the
    * fragment position as VRAM coordinates). */
   if ((uint32_t)area.offset.x > w) area.offset.x = (int32_t)w;
   if ((uint32_t)area.offset.y > h) area.offset.y = (int32_t)h;
   if (w - (uint32_t)area.offset.x < area.extent.width)  area.extent.width  = w - (uint32_t)area.offset.x;
   if (h - (uint32_t)area.offset.y < area.extent.height) area.extent.height = h - (uint32_t)area.offset.y;
   whole = !area.offset.x && !area.offset.y && area.extent.width == w && area.extent.height == h;
   cs->mt_num_color = info->num_color_attachments;
   cs->mt_samples   = ci->samples ? (unsigned)ci->samples : 1;
   for (i = 0; i < info->num_color_attachments; i++)
   {
      cs->mt_color[i] = info->color_attachments[i];
      rhi_metal_target_of(&cs->mt_targets[i], info->color_attachments[i]);
      cs->mt_clear_color[i] = info->clear_color[i];
      /* Metal's actions are for the whole attachment: what lies outside
       * the area stays, so it is loaded, and the part is drawn over */
      cs->mt_color_load[i] = RHI_MTL_LOAD_LOAD;
      if (whole && !(info->load_attachments & (1u << i)))
         cs->mt_color_load[i] = info->clear_attachments & (1u << i) ? RHI_MTL_LOAD_CLEAR : RHI_MTL_LOAD_DONT_CARE;
      else if (info->clear_attachments & (1u << i))
         parts |= 1u << i;
   }
   cs->mt_has_depth = info->depth_stencil != NULL;
   if (info->depth_stencil)
      rhi_metal_target_of(&cs->mt_depth_target, info->depth_stencil);
   /* (nothing outside the area is kept of a depth buffer that is not
    * loaded: all of it is cleared) */
   cs->mt_depth_load  = info->op_flags & RENDER_PASS_OP_CLEAR_DEPTH_STENCIL_BIT ? RHI_MTL_LOAD_CLEAR :
      info->op_flags & RENDER_PASS_OP_LOAD_DEPTH_STENCIL_BIT ? RHI_MTL_LOAD_LOAD : RHI_MTL_LOAD_DONT_CARE;
   cs->mt_clear_depth = info->clear_depth_stencil.depth;
   cs->mt_store_depth = (info->op_flags & RENDER_PASS_OP_STORE_DEPTH_STENCIL_BIT) != 0;
   rhi_metal_pass_defaults(self, cs, w, h, &area);
   if (area.extent.width && area.extent.height)
      cs->mt_clear_parts = parts;
   cs->mt_clear_rect = area;
   commandbuffer_begin_graphics(self);
}

static void commandbuffer_next_subpass(struct CommandBuffer *self)
{
   self->current_subpass++;
   self->dirty = ~0u;
   self->dirty_sets = ~0u;
   RHI_METAL_LIST(self)->mt_bindings_dirty = 1;
}

/* Whether a pass nothing was drawn in has something to do all the same. */
static bool rhi_metal_pass_clears(const rhi_metal_list *cs)
{
   unsigned i;
   if (cs->mt_clear_parts || (cs->mt_has_depth && cs->mt_store_depth && cs->mt_depth_load == RHI_MTL_LOAD_CLEAR))
      return true;
   for (i = 0; i < cs->mt_num_color; i++)
      if (cs->mt_color_load[i] == RHI_MTL_LOAD_CLEAR)
         return true;
   return false;
}

static void commandbuffer_end_render_pass(struct CommandBuffer *self)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   if (!cs->mt_pass_opened && rhi_metal_pass_clears(cs))
      rhi_metal_draw_encoder(self);
   rhi_metal_close(cs, 0);
   cs->mt_in_pass = 0;
   cs->mt_num_color = 0;
   cs->mt_has_depth = 0;
   cs->mt_pipeline = NULL;
   self->framebuffer = NULL;
   self->actual_render_pass = NULL;
   commandbuffer_begin_compute(self);
}

/* ------------------------------------------------------------------ */
/* The layer's own draws. They go through its entry points; what the
 * renderer had set is put back after and looked at again.             */

static void rhi_metal_fill_state(CommandBuffer *cb)
{
   commandbuffer_set_program(cb, rhi_metal.mt_fill_program);
   rhi_metal_corner_state(cb);
}

/* A rectangle of the open pass's targets, all of one colour or one depth. */
static void rhi_metal_fill(CommandBuffer *cb, const VkRect2D *rect, const VkClearColorValue *color,
      const float *depth)
{
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   const CommandBuffer saved = *cb;
   const rhi_metal_place vertices = cs->mt_vertices[0];
   VkViewport vp;
   rhi_metal_fill_state(cb);
   if (color)
      commandbuffer_push_constants(cb, color->float32, 0, sizeof(color->float32));
   cs->mt_no_color = !color;
   if (depth)
   {
      commandbuffer_set_depth_test(cb, false, true);
      commandbuffer_set_depth_compare(cb, VK_COMPARE_OP_ALWAYS);
   }
   vp.x        = vp.y = 0.0f;
   vp.width    = (float)cs->mt_target_width;
   vp.height   = (float)cs->mt_target_height;
   vp.minDepth = vp.maxDepth = depth ? *depth : 0.0f;
   cb->viewport = vp;
   cb->scissor  = *rect;
   commandbuffer_draw(cb, 3, 1, 0, 0);
   *cb = saved;
   cs->mt_vertices[0]    = vertices;
   cs->mt_no_color       = 0;
   cs->mt_pipeline       = NULL;
   cs->mt_bindings_dirty = 1;
   cb->dirty = cb->dirty_sets = cb->dirty_vbos = ~0u;
}

static bool device_can_clear_depth_rects(void) { return true; }

static void commandbuffer_clear_depth_rects(struct CommandBuffer *self, VkFormat format,
      float depth, unsigned count, const VkRect2D *rects)
{
   unsigned i;
   (void)format;
   if (!RHI_METAL_LIST(self)->mt_in_pass || !RHI_METAL_LIST(self)->mt_has_depth ||
         !rhi_metal_draw_encoder(self))
      return;
   for (i = 0; i < count; i++)
      if (rects[i].extent.width && rects[i].extent.height)
         rhi_metal_fill(self, &rects[i], NULL, &depth);
}

/* A pass of the layer's own on a level of an image, between two draws of
 * the renderer's or outside its passes. */
typedef struct rhi_metal_aside
{
   CommandBuffer mt_saved;
   rhi_metal_list mt_list;
} rhi_metal_aside;

static void rhi_metal_aside_begin(CommandBuffer *cb, rhi_metal_aside *aside, id texture,
      const rhi_metal_image *img, unsigned level, unsigned load)
{
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   VkRect2D all;
   rhi_metal_close(cs, 1);
   aside->mt_saved = *cb;
   aside->mt_list  = *cs;
   all.offset.x = all.offset.y = 0;
   all.extent.width  = img->mt_width >> level ? img->mt_width >> level : 1;
   all.extent.height = img->mt_height >> level ? img->mt_height >> level : 1;
   cs->mt_num_color = 1;
   cs->mt_targets[0].mt_texture = texture;
   cs->mt_targets[0].mt_format  = img->mt_format;
   cs->mt_targets[0].mt_level   = level;
   cs->mt_color_load[0] = (uint8_t)load;
   cs->mt_has_depth = 0;
   cs->mt_samples   = img->mt_samples;
   rhi_metal_pass_defaults(cb, cs, all.extent.width, all.extent.height, &all);
}

static void rhi_metal_aside_end(CommandBuffer *cb, rhi_metal_aside *aside)
{
   rhi_metal_list *cs = RHI_METAL_LIST(cb);
   rhi_metal_close(cs, 0);
   aside->mt_list.mt_cmd = cs->mt_cmd;
   *cb = aside->mt_saved;
   *cs = aside->mt_list;
   rhi_metal_forget(cs);
   cb->dirty = cb->dirty_sets = cb->dirty_vbos = ~0u;
}

/* Part of a multisampled image into another, sample for sample, by the
 * renderer's copy program: Metal's copies are of texels. */
static void rhi_metal_draw_samples(CommandBuffer *cb, id to, const rhi_metal_image *img, const ImageView *from,
      const VkRect2D *rect, int dx, int dy)
{
   rhi_metal_aside aside;
   rhi_metal_place at;
   float *v;
   unsigned i;
   struct
   {
      float inv_size[2];
      int32_t size[2];
   } push;
   if (!rhi_metal.mt_copy_program || !(v = (float *)rhi_metal_upload(3 * 5 * sizeof(*v), 16, &at)))
      return;
   for (i = 0; i < 3; i++, v += 5)
   {
      v[0] = i == 1 ? 2.0f * (float)img->mt_width : 0.0f;
      v[1] = i == 2 ? 2.0f * (float)img->mt_height : 0.0f;
      v[2] = (float)dx;
      v[3] = (float)dy;
      v[4] = 0.0f;
   }
   rhi_metal_aside_begin(cb, &aside, to, img, 0, RHI_MTL_LOAD_LOAD);
   commandbuffer_set_program(cb, rhi_metal.mt_copy_program);
   commandbuffer_set_quad_state(cb);
   commandbuffer_set_primitive_topology(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_vertex_attrib(cb, 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0);
   commandbuffer_set_vertex_attrib(cb, 1, 0, VK_FORMAT_R32_SFLOAT, 16);
   rhi_metal_set_vertices(cb, 0, &at, 20, VK_VERTEX_INPUT_RATE_VERTEX);
   commandbuffer_set_texture_view_stock(cb, 0, 1, from, StockSampler_NearestClamp);
   push.inv_size[0] = 1.0f / (float)img->mt_width;
   push.inv_size[1] = 1.0f / (float)img->mt_height;
   push.size[0]     = (int32_t)img->mt_width;
   push.size[1]     = (int32_t)img->mt_height;
   commandbuffer_push_constants(cb, &push, 0, sizeof(push));
   cb->scissor = *rect;
   commandbuffer_draw(cb, 3, 1, 0, 0);
   rhi_metal_aside_end(cb, &aside);
}

/* The attachment's texels as they are now, into its copy, for the draw
 * about to be made: only what it can cover, inside the scissor (the
 * shader reads the texel under its own fragment); all of it when not
 * told. */
static void rhi_metal_copy_attachment(CommandBuffer *cb, rhi_metal_list *cs, const ImageView *view)
{
   rhi_metal_image *img = RHI_METAL_VIEW(view)->mt_owner;
   const VkRect2D *fr = &cs->mt_attachment_rect;
   VkRect2D part;
   int64_t l = cb->scissor.offset.x, t = cb->scissor.offset.y;
   int64_t r = l + cb->scissor.extent.width, b = t + cb->scissor.extent.height;
   if (fr->extent.width && fr->extent.height)
   {
      if (fr->offset.x > l) l = fr->offset.x;
      if (fr->offset.y > t) t = fr->offset.y;
      if (fr->offset.x + (int64_t)fr->extent.width < r)  r = fr->offset.x + (int64_t)fr->extent.width;
      if (fr->offset.y + (int64_t)fr->extent.height < b) b = fr->offset.y + (int64_t)fr->extent.height;
   }
   if (l < 0) l = 0;
   if (t < 0) t = 0;
   if (r > (int64_t)cs->mt_target_width)  r = cs->mt_target_width;
   if (b > (int64_t)cs->mt_target_height) b = cs->mt_target_height;
   if (r <= l || b <= t || !rhi_metal_copy_of(img))
      return;   /* (nothing can be drawn) */
   /* (a pass that starts with a clear has it done first) */
   if (!cs->mt_pass_opened && rhi_metal_pass_clears(cs))
      rhi_metal_draw_encoder(cb);
   if (img->mt_samples > 1)
   {
      part.offset.x      = (int32_t)l;
      part.offset.y      = (int32_t)t;
      part.extent.width  = (uint32_t)(r - l);
      part.extent.height = (uint32_t)(b - t);
      rhi_metal_draw_samples(cb, img->mt_copy, img, view, &part, 0, 0);
   }
   else
      rhi_metal_copy_part(cs, img->mt_texture, view->info.base_level, img->mt_copy, (unsigned)l, (unsigned)t,
            (unsigned)(r - l), (unsigned)(b - t));
}

/* ------------------------------------------------------------------ */
/* Copies and clears                                                  */

static void commandbuffer_copy_buffer(struct CommandBuffer *self, const Buffer *dst,
      VkDeviceSize dst_offset, const Buffer *src, VkDeviceSize src_offset, VkDeviceSize size)
{
   id copy = size ? rhi_metal_copy_encoder(RHI_METAL_LIST(self)) : NULL;
   if (copy)
      ((void (*)(id, SEL, id, rhi_metal_uint, id, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(copy,
            RHI_METAL_SEL("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"),
            RHI_METAL_BUFFER(src)->mt_buffer, (rhi_metal_uint)src_offset,
            RHI_METAL_BUFFER(dst)->mt_buffer, (rhi_metal_uint)dst_offset, (rhi_metal_uint)size);
}

static void commandbuffer_copy_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   const rhi_metal_image *to = RHI_METAL_IMAGE(dst), *from = RHI_METAL_IMAGE(src);
   rhi_metal_origin at, of;
   rhi_metal_size size;
   id copy;
   if (!extent->width || !extent->height || !extent->depth)
      return;
   if (from->mt_samples > 1 && (extent->width != from->mt_width || extent->height != from->mt_height))
   {
      VkRect2D rect;
      rect.offset.x = dst_offset->x;
      rect.offset.y = dst_offset->y;
      rect.extent.width  = extent->width;
      rect.extent.height = extent->height;
      rhi_metal_draw_samples(self, to->mt_texture, to, src->view.data, &rect,
            src_offset->x - dst_offset->x, src_offset->y - dst_offset->y);
      return;
   }
   if (!(copy = rhi_metal_copy_encoder(RHI_METAL_LIST(self))))
      return;
   at.x = (rhi_metal_uint)dst_offset->x;
   at.y = (rhi_metal_uint)dst_offset->y;
   at.z = (rhi_metal_uint)dst_offset->z;
   of.x = (rhi_metal_uint)src_offset->x;
   of.y = (rhi_metal_uint)src_offset->y;
   of.z = (rhi_metal_uint)src_offset->z;
   size.width  = extent->width;
   size.height = extent->height;
   size.depth  = extent->depth;
   ((void (*)(id, SEL, id, rhi_metal_uint, rhi_metal_uint, rhi_metal_origin, rhi_metal_size, id,
              rhi_metal_uint, rhi_metal_uint, rhi_metal_origin))rhi_metal_message)(copy,
         RHI_METAL_SEL("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
         from->mt_texture, 0, 0, of, size, to->mt_texture, 0, 0, at);
}

static void commandbuffer_copy_image_to_buffer(struct CommandBuffer *self, const Buffer *dst,
      const Image *src, VkDeviceSize buffer_offset, const VkOffset3D *offset,
      const VkExtent3D *extent, unsigned row_length, unsigned slice_height,
      const VkImageSubresourceLayers *subresource)
{
   rhi_metal_origin of;
   rhi_metal_size size;
   uint32_t rows;
   rhi_metal_uint bytes;
   id copy;
   (void)slice_height;
   if (!extent->width || !extent->height || !(copy = rhi_metal_copy_encoder(RHI_METAL_LIST(self))))
      return;
   of.x = (rhi_metal_uint)offset->x;
   of.y = (rhi_metal_uint)offset->y;
   of.z = (rhi_metal_uint)offset->z;
   size.width  = extent->width;
   size.height = extent->height;
   size.depth  = 1;
   bytes = rhi_metal_row_bytes(src->create_info.format, row_length ? row_length : extent->width,
         extent->height, &rows);
   ((void (*)(id, SEL, id, rhi_metal_uint, rhi_metal_uint, rhi_metal_origin, rhi_metal_size, id,
              rhi_metal_uint, rhi_metal_uint, rhi_metal_uint))rhi_metal_message)(copy,
         RHI_METAL_SEL("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
         RHI_METAL_IMAGE(src)->mt_texture, 0, subresource ? subresource->mipLevel : 0, of, size,
         RHI_METAL_BUFFER(dst)->mt_buffer, (rhi_metal_uint)buffer_offset, bytes, bytes * rows);
}

/* Every level, as Vulkan's clear: a pass on each, with nothing drawn. */
static void commandbuffer_clear_image(struct CommandBuffer *self, const Image *image,
      const VkClearValue *value)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   const rhi_metal_image *img = RHI_METAL_IMAGE(image);
   const int depth = img->mt_format == RHI_MTL_DEPTH32;
   const bool uints = img->mt_format == 53 || img->mt_format == 23 || img->mt_format == 73;
   unsigned level;
   id cmd;
   if (cs->mt_in_pass || !(img->mt_caps & RHI_METAL_CAN_TARGET))
   {
      LOGE("[Metal] an image could not be cleared\n");
      return;
   }
   rhi_metal_close(cs, 0);
   if (!(cmd = rhi_metal_cmd(cs)))
      return;
   for (level = 0; level < img->mt_levels; level++)
   {
      id pool   = rhi_metal_pool_new();
      id desc   = rhi_metal_send((id)objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
      id target = depth ? rhi_metal_send(desc, "depthAttachment") :
         rhi_metal_send_uint(rhi_metal_send(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
      rhi_metal_target t;
      t.mt_texture = img->mt_texture;
      t.mt_format  = img->mt_format;
      t.mt_level   = level;
      rhi_metal_attach(target, &t, RHI_MTL_LOAD_CLEAR, RHI_MTL_STORE_STORE);
      if (depth)
         ((void (*)(id, SEL, double))rhi_metal_message)(target, RHI_METAL_SEL("setClearDepth:"),
               value->depthStencil.depth);
      else
      {
         rhi_metal_color c;
         c.red   = uints ? (double)value->color.uint32[0] : value->color.float32[0];
         c.green = uints ? (double)value->color.uint32[1] : value->color.float32[1];
         c.blue  = uints ? (double)value->color.uint32[2] : value->color.float32[2];
         c.alpha = uints ? (double)value->color.uint32[3] : value->color.float32[3];
         ((void (*)(id, SEL, rhi_metal_color))rhi_metal_message)(target, RHI_METAL_SEL("setClearColor:"), c);
      }
      rhi_metal_send(rhi_metal_send_id(cmd, "renderCommandEncoderWithDescriptor:", desc), "endEncoding");
      rhi_metal_pool_drain(pool);
   }
}

/* The average of each texel's samples: a pass's end can store that, of
 * the whole attachment. (What the rectangle leaves out the renderer has
 * no use for: it is the copy its draws read rendered texels from.) */
static void commandbuffer_resolve_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset, const VkOffset3D *src_offset,
      const VkExtent3D *extent)
{
   rhi_metal_list *cs = RHI_METAL_LIST(self);
   id pool, desc, target, cmd;
   rhi_metal_target t;
   (void)dst_offset; (void)src_offset; (void)extent;
   if (cs->mt_resolved && cs->mt_resolved == RHI_METAL_IMAGE(src)->mt_texture &&
         cs->mt_resolved_to == RHI_METAL_IMAGE(dst)->mt_texture && !cs->mt_encoder)
      return;
   rhi_metal_close(cs, 0);
   if (!(cmd = rhi_metal_cmd(cs)))
      return;
   pool   = rhi_metal_pool_new();
   desc   = rhi_metal_send((id)objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
   target = rhi_metal_send_uint(rhi_metal_send(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
   t.mt_texture = RHI_METAL_IMAGE(src)->mt_texture;
   t.mt_format  = RHI_METAL_IMAGE(src)->mt_format;
   t.mt_level   = 0;
   rhi_metal_attach(target, &t, RHI_MTL_LOAD_LOAD, RHI_MTL_STORE_AND_RESOLVE);
   rhi_metal_set_id(target, "setResolveTexture:", RHI_METAL_IMAGE(dst)->mt_texture);
   rhi_metal_send(rhi_metal_send_id(cmd, "renderCommandEncoderWithDescriptor:", desc), "endEncoding");
   rhi_metal_pool_drain(pool);
   cs->mt_resolved    = RHI_METAL_IMAGE(src)->mt_texture;
   cs->mt_resolved_to = RHI_METAL_IMAGE(dst)->mt_texture;
}

/* Metal has no scaled copy between textures that every system has: one
 * triangle is drawn over the destination rectangle of the destination
 * level, sampling the source level with the filter asked for (blit.vert,
 * blit.frag, from the renderer). */
static void commandbuffer_blit_image(struct CommandBuffer *self, const Image *dst,
      const Image *src, const VkOffset3D *dst_offset0, const VkOffset3D *dst_extent,
      const VkOffset3D *src_offset0, const VkOffset3D *src_extent, unsigned dst_level,
      unsigned src_level, unsigned dst_base_layer, uint32_t src_base_layer,
      unsigned num_layers, VkFilter filter)
{
   const ImageCreateInfo *sci = &src->create_info;
   const float src_w = (float)(sci->width >> src_level ? sci->width >> src_level : 1);
   const float src_h = (float)(sci->height >> src_level ? sci->height >> src_level : 1);
   rhi_metal_aside aside;
   struct
   {
      float offset[2];
      float extent[2];
      float lod;
   } push;
   (void)dst_base_layer; (void)src_base_layer; (void)num_layers;
   if (!rhi_metal.mt_blit_program || RHI_METAL_LIST(self)->mt_in_pass ||
         !(RHI_METAL_IMAGE(dst)->mt_caps & RHI_METAL_CAN_TARGET))
   {
      if (!rhi_metal.mt_blit_warned)
         LOGE("[Metal] an image blit could not be drawn\n");
      rhi_metal.mt_blit_warned = 1;
      return;
   }
   if (dst_extent->x <= 0 || dst_extent->y <= 0)
      return;
   rhi_metal_aside_begin(self, &aside, RHI_METAL_IMAGE(dst)->mt_texture, RHI_METAL_IMAGE(dst), dst_level,
         RHI_MTL_LOAD_LOAD);
   commandbuffer_set_program(self, rhi_metal.mt_blit_program);
   rhi_metal_corner_state(self);
   commandbuffer_set_texture_view_stock(self, 0, 0, src->view.data,
         filter == VK_FILTER_LINEAR ? StockSampler_LinearClamp : StockSampler_NearestClamp);
   push.offset[0] = (float)src_offset0->x / src_w;
   push.offset[1] = (float)src_offset0->y / src_h;
   push.extent[0] = (float)src_extent->x / src_w;
   push.extent[1] = (float)src_extent->y / src_h;
   push.lod       = (float)src_level;
   commandbuffer_push_constants(self, &push, 0, sizeof(push));
   self->viewport.x = (float)dst_offset0->x;
   self->viewport.y = (float)dst_offset0->y;
   self->viewport.width  = (float)dst_extent->x;
   self->viewport.height = (float)dst_extent->y;
   self->scissor.offset.x = dst_offset0->x;
   self->scissor.offset.y = dst_offset0->y;
   self->scissor.extent.width  = (uint32_t)dst_extent->x;
   self->scissor.extent.height = (uint32_t)dst_extent->y;
   commandbuffer_draw(self, 3, 1, 0, 0);
   rhi_metal_aside_end(self, &aside);
}

/* ------------------------------------------------------------------ */
/* What the shared declarations name of Vulkan's own plumbing (memory
 * allocator, descriptor set allocators, pipeline layouts, render pass
 * and framebuffer objects, semaphores): nothing stands behind these on
 * Metal. */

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
      if (ih_get(&rhi_metal.mt_transient[i].mt_handle) &&
            rhi_metal.mt_transient[i].mt_w == width &&
            rhi_metal.mt_transient[i].mt_h == height &&
            rhi_metal.mt_transient[i].mt_vkformat == format &&
            rhi_metal.mt_transient[i].mt_index == index &&
            rhi_metal.mt_transient[i].mt_samples == samples)
         return image_get_view(ih_get(&rhi_metal.mt_transient[i].mt_handle));
      if (slot == 8 && !ih_get(&rhi_metal.mt_transient[i].mt_handle))
         slot = i;
   }
   if (slot == 8)
   {
      slot = index & 7;
      ih_reset(&rhi_metal.mt_transient[slot].mt_handle);
   }
   info = image_create_info_render_target(width, height, format);
   info.domain = ImageDomain_Transient;
   info.samples = (VkSampleCountFlagBits)samples;
   rhi_metal.mt_transient[slot].mt_handle = device_create_image(self->device, &info, NULL);
   rhi_metal.mt_transient[slot].mt_w = width;
   rhi_metal.mt_transient[slot].mt_h = height;
   rhi_metal.mt_transient[slot].mt_vkformat = format;
   rhi_metal.mt_transient[slot].mt_index = index;
   rhi_metal.mt_transient[slot].mt_samples = samples;
   if (!ih_get(&rhi_metal.mt_transient[slot].mt_handle))
      return NULL;
   return image_get_view(ih_get(&rhi_metal.mt_transient[slot].mt_handle));
}

/* ------------------------------------------------------------------ */
/* The device                                                         */

/* Each shader's function, from its library, the way this system's are
 * named. A function is looked at by Metal's compiler when a pipeline is
 * made of it. */
static bool rhi_metal_make_functions(void)
{
#if TARGET_OS_IPHONE
   const unsigned system = 1;
#else
   const unsigned system = 0;
#endif
   unsigned i;
   id pool, name;
   bool ok = true;
   uint8_t *pack = (uint8_t *)malloc(RHI_METAL_PACK_BYTES);
   if (!pack)
      return false;
   if (rzstd_decode(pack, RHI_METAL_PACK_BYTES, rhi_metal_pack, sizeof(rhi_metal_pack), NULL)
         != (int)RZSTD_PROCESS_END)
   {
      free(pack);
      return false;
   }
   pool = rhi_metal_pool_new();
   name = ((id (*)(id, SEL, const char *))rhi_metal_message)((id)objc_getClass("NSString"),
         RHI_METAL_SEL("stringWithUTF8String:"), "main0");
   for (i = 0; ok && i < RHI_METAL_NUM_SHADERS; i++)
   {
      const struct rhi_metal_shader_info *info = &rhi_metal_shader_infos[i];
      id data, library, error = NULL;
      if (!info->size[system])
         continue;
      data    = dispatch_data_create(pack + info->offset[system], info->size[system], NULL, NULL);
      library = ((id (*)(id, SEL, id, id *))rhi_metal_message)(rhi_metal.mt_device,
            RHI_METAL_SEL("newLibraryWithData:error:"), data, &error);
      if (library)
         rhi_metal.mt_functions[i] = rhi_metal_send_id(library, "newFunctionWithName:", name);
      if (!rhi_metal.mt_functions[i])
      {
         rhi_metal_log_error("a shader library was refused", error);
         ok = false;
      }
      rhi_metal_release(&library);
      rhi_metal_release(&data);
   }
   rhi_metal_pool_drain(pool);
   free(pack);
   return ok;
}

static bool rhi_metal_make_states(void)
{
   static const unsigned rhi_metal_nothing_formats[RHI_METAL_NUM_TEXTURE_TYPES] = { 70, 53, 70, 70 };
   static const float rhi_metal_corner_data[6] = { 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 2.0f };
   uint8_t *map = NULL;
   unsigned i;
   for (i = 0; i < (unsigned)StockSampler_Count; i++)
   {
      const int trilinear = i == StockSampler_TrilinearClamp || i == StockSampler_TrilinearWrap;
      const int linear    = trilinear || i == StockSampler_LinearClamp ||
         i == StockSampler_LinearWrap || i == StockSampler_LinearShadow;
      const int wrap      = i == StockSampler_NearestWrap || i == StockSampler_LinearWrap ||
         i == StockSampler_TrilinearWrap;
      id desc = rhi_metal_new("MTLSamplerDescriptor");
      if (!desc)
         return false;
      rhi_metal_set(desc, "setMinFilter:", linear);
      rhi_metal_set(desc, "setMagFilter:", linear);
      rhi_metal_set(desc, "setMipFilter:", trilinear ? 2 : 1);
      rhi_metal_set(desc, "setSAddressMode:", wrap ? 2 : 0);
      rhi_metal_set(desc, "setTAddressMode:", wrap ? 2 : 0);
      rhi_metal_set(desc, "setRAddressMode:", wrap ? 2 : 0);
      rhi_metal.mt_samplers[i] = rhi_metal_send_id(rhi_metal.mt_device, "newSamplerStateWithDescriptor:", desc);
      rhi_metal_release(&desc);
      if (!rhi_metal.mt_samplers[i])
         return false;
   }
   /* (Metal's comparisons are numbered as Vulkan's) */
   for (i = 0; i < 16; i++)
   {
      id desc = rhi_metal_new("MTLDepthStencilDescriptor");
      if (!desc)
         return false;
      rhi_metal_set(desc, "setDepthCompareFunction:", i & 7);
      rhi_metal_set_bool(desc, "setDepthWriteEnabled:", (i & 8) != 0);
      rhi_metal.mt_depth_states[i] = rhi_metal_send_id(rhi_metal.mt_device,
            "newDepthStencilStateWithDescriptor:", desc);
      rhi_metal_release(&desc);
      if (!rhi_metal.mt_depth_states[i])
         return false;
   }
   for (i = 0; i < RHI_METAL_NUM_TEXTURE_TYPES; i++)
   {
      const unsigned samples = i == RHI_METAL_TEXTURE_SAMPLES ? 4 : 1;
      rhi_metal.mt_nothing[i] = rhi_metal_texture_new(i == RHI_METAL_TEXTURE_3D ? RHI_MTL_TEXTURE_3D :
            samples > 1 ? RHI_MTL_TEXTURE_2D_SAMPLES : RHI_MTL_TEXTURE_2D,
            rhi_metal_nothing_formats[i], 1, 1, 1, 1, samples, RHI_MTL_USAGE_READ);
      if (!rhi_metal.mt_nothing[i])
         return false;
   }
   if (!(rhi_metal.mt_nothing_buffer = rhi_metal_buffer_new(RHI_METAL_NOTHING_BYTES, &map)))
      return false;
   memset(map, 0, RHI_METAL_NOTHING_BYTES);
   if (!(rhi_metal.mt_corners = rhi_metal_buffer_new(sizeof(rhi_metal_corner_data), &map)))
      return false;
   memcpy(map, rhi_metal_corner_data, sizeof(rhi_metal_corner_data));
   return true;
}

static void rhi_metal_make_selectors(void)
{
   static const char *const rhi_metal_binders[RHI_METAL_NUM_STAGES][4] = {
      { "setVertexBuffer:offset:atIndex:", "setVertexBufferOffset:atIndex:",
         "setVertexTexture:atIndex:", "setVertexSamplerState:atIndex:" },
      { "setFragmentBuffer:offset:atIndex:", "setFragmentBufferOffset:atIndex:",
         "setFragmentTexture:atIndex:", "setFragmentSamplerState:atIndex:" },
      { "setBuffer:offset:atIndex:", "setBufferOffset:atIndex:",
         "setTexture:atIndex:", "setSamplerState:atIndex:" }
   };
   unsigned i;
   for (i = 0; i < RHI_METAL_NUM_STAGES; i++)
   {
      rhi_metal.mt_sel_buffer[i]        = RHI_METAL_SEL(rhi_metal_binders[i][0]);
      rhi_metal.mt_sel_buffer_offset[i] = RHI_METAL_SEL(rhi_metal_binders[i][1]);
      rhi_metal.mt_sel_texture[i]       = RHI_METAL_SEL(rhi_metal_binders[i][2]);
      rhi_metal.mt_sel_sampler[i]       = RHI_METAL_SEL(rhi_metal_binders[i][3]);
   }
   rhi_metal.mt_sel_pipeline         = RHI_METAL_SEL("setRenderPipelineState:");
   rhi_metal.mt_sel_compute_pipeline = RHI_METAL_SEL("setComputePipelineState:");
   rhi_metal.mt_sel_depth_state      = RHI_METAL_SEL("setDepthStencilState:");
   rhi_metal.mt_sel_cull             = RHI_METAL_SEL("setCullMode:");
   rhi_metal.mt_sel_viewport         = RHI_METAL_SEL("setViewport:");
   rhi_metal.mt_sel_scissor          = RHI_METAL_SEL("setScissorRect:");
   rhi_metal.mt_sel_blend_color      = RHI_METAL_SEL("setBlendColorRed:green:blue:alpha:");
   rhi_metal.mt_sel_draw             = RHI_METAL_SEL("drawPrimitives:vertexStart:vertexCount:instanceCount:");
   rhi_metal.mt_sel_draw_indexed     =
      RHI_METAL_SEL("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:");
   rhi_metal.mt_sel_dispatch         = RHI_METAL_SEL("dispatchThreadgroups:threadsPerThreadgroup:");
}

static int rhi_metal_family(long family)
{
   return rhi_metal_responds(rhi_metal.mt_device, "supportsFamily:") &&
      ((BOOL (*)(id, SEL, long))rhi_metal_message)(rhi_metal.mt_device, RHI_METAL_SEL("supportsFamily:"), family);
}

static void rhi_metal_device_close(Device *self);

/* What the layer keeps is made here, on the frontend's device; the queue
 * is the frontend's too. */
static bool rhi_metal_device_open(Device *self, id device, id queue)
{
   static uint32_t rhi_metal_spirv_base[1];
   uint32_t side = 16384;
   unsigned i;
   memset(&rhi_metal, 0, sizeof(rhi_metal));
   memset(self, 0, sizeof(*self));
   rhi_metal.mt_owner = self;
   vk_spirv_words = rhi_metal_spirv_base;
   object_pool_raw_init(&self->handle_pool.buffers, sizeof(Buffer));
   object_pool_raw_init(&self->handle_pool.images, sizeof(Image));
   object_pool_raw_init(&self->handle_pool.image_views, sizeof(ImageView));
   object_pool_raw_init(&self->handle_pool.buffer_views, sizeof(BufferView));
   object_pool_raw_init(&self->handle_pool.fences, sizeof(FenceHolder));
   self->transient_allocator.device = self;
   if (!device || !queue)
      goto fail;
   rhi_metal.mt_device = rhi_metal_send(device, "retain");
   rhi_metal.mt_queue  = rhi_metal_send(queue, "retain");
   rhi_metal_make_selectors();

#if TARGET_OS_IPHONE
   /* (an A9 or later; before iOS 13 nobody says) */
   if (!rhi_metal_family(1003))
      side = 8192;
   rhi_metal.mt_bc = rhi_metal_responds(rhi_metal.mt_device, "supportsBCTextureCompression") &&
      ((BOOL (*)(id, SEL))rhi_metal_message)(rhi_metal.mt_device, RHI_METAL_SEL("supportsBCTextureCompression"));
#else
   rhi_metal.mt_bc = 1;
#endif
   /* The store action of depth can be left for the pass's end from macOS
    * 10.13, iOS 11 and tvOS 11 on, as this came with them */
   rhi_metal.mt_late_store = rhi_metal_responds(rhi_metal.mt_device, "argumentBuffersSupport");
   /* and a pass can store the samples and their average from macOS 10.12,
    * iOS 10 and tvOS 10 on. Without that there is no multisampling. */
   rhi_metal.mt_store_and_resolve = objc_getClass("MTLFunctionConstantValues") != NULL;
   rhi_metal.mt_sample_counts = VK_SAMPLE_COUNT_1_BIT;
   for (i = 2; rhi_metal.mt_store_and_resolve && i <= 8; i *= 2)
      if (((BOOL (*)(id, SEL, rhi_metal_uint))rhi_metal_message)(rhi_metal.mt_device,
               RHI_METAL_SEL("supportsTextureSampleCount:"), i))
         rhi_metal.mt_sample_counts |= i;

   /* What the shared renderer sizes itself by. */
   self->gpu_props.limits.maxFramebufferWidth          = side;
   self->gpu_props.limits.maxFramebufferHeight         = side;
   self->gpu_props.limits.maxViewportDimensions[0]     = side;
   self->gpu_props.limits.maxViewportDimensions[1]     = side;
   self->gpu_props.limits.maxImageDimension2D          = side;
   self->gpu_props.limits.maxTexelBufferElements       = 1u << 27;
   self->gpu_props.limits.framebufferColorSampleCounts = rhi_metal.mt_sample_counts;
   self->gpu_props.limits.framebufferDepthSampleCounts = rhi_metal.mt_sample_counts;
   self->ext.enabled_features.sampleRateShading        = VK_TRUE;
   self->ext.enabled_features.independentBlend         = VK_TRUE;
   self->ext.enabled_features.fragmentStoresAndAtomics = VK_TRUE;

   if (!rhi_metal_make_functions() || !rhi_metal_make_states())
      goto fail;
   {
      const int blit = rhi_metal_module(vk_spirv_words + VK_SPIRV_OFF_blit_vert);
      if (!(rhi_metal.mt_fill_program = rhi_metal_request_program(self, blit, RHI_METAL_SHADER_FILL, -1)))
         goto fail;
   }
   for (i = 0; i < RHI_METAL_FRAMES; i++)
      if (!rhi_metal_upload_block(&rhi_metal.mt_frames[i], 0, RHI_METAL_UPLOAD_BYTES))
         goto fail;
   return true;
fail:
   LOGE("[Metal] device layer failed to start\n");
   rhi_metal_device_close(self);
   return false;
}

static void rhi_metal_device_close(Device *self)
{
   unsigned i, j;
   (void)self;
   rhi_metal_warm_end();
   /* (what the CPU wrote for it may go only once the GPU has read it, which
    * the command buffers see to: nothing is waited for) */
   for (i = 0; i < 8; i++)
      ih_reset(&rhi_metal.mt_transient[i].mt_handle);
   for (i = 0; i < RHI_METAL_PIPELINES; i++)
      rhi_metal_release(&rhi_metal.mt_pipelines[i].mt_state);
   while (rhi_metal.mt_programs)
   {
      rhi_metal_program *p = rhi_metal.mt_programs;
      rhi_metal.mt_programs = p->mt_next_program;
      rhi_metal_release(&p->mt_compute);
      free(p);
   }
   for (i = 0; i < RHI_METAL_LISTS; i++)
   {
      rhi_metal_close(&rhi_metal.mt_lists[i], 0);
      rhi_metal_release(&rhi_metal.mt_lists[i].mt_cmd);
   }
   for (i = 0; i < RHI_METAL_FRAMES; i++)
      for (j = 0; j < RHI_METAL_UPLOAD_BLOCKS; j++)
         rhi_metal_release(&rhi_metal.mt_frames[i].mt_blocks[j]);
   for (i = 0; i < RHI_METAL_FLOWN; i++)
      rhi_metal_release(&rhi_metal.mt_flown[i]);
   for (i = 0; i < RHI_METAL_NUM_SHADERS; i++)
      rhi_metal_release(&rhi_metal.mt_functions[i]);
   for (i = 0; i < (unsigned)StockSampler_Count; i++)
      rhi_metal_release(&rhi_metal.mt_samplers[i]);
   for (i = 0; i < 16; i++)
      rhi_metal_release(&rhi_metal.mt_depth_states[i]);
   for (i = 0; i < RHI_METAL_NUM_TEXTURE_TYPES; i++)
      rhi_metal_release(&rhi_metal.mt_nothing[i]);
   rhi_metal_release(&rhi_metal.mt_nothing_buffer);
   rhi_metal_release(&rhi_metal.mt_corners);
   rhi_metal_release(&rhi_metal.mt_queue);
   rhi_metal_release(&rhi_metal.mt_device);
   memset(&rhi_metal, 0, sizeof(rhi_metal));
}

/* ------------------------------------------------------------------ */
/* The libretro glue: rhi_lib_vulkan.c's, which talks to the frontend
 * through Vulkan's hw render interface. Metal's has the same sync index,
 * the wait for it and the frame's texture, so the glue is given them
 * under the names it uses. */

static const struct retro_hw_render_interface_metal *rhi_metal_frontend;
static struct retro_hw_render_interface_vulkan rhi_metal_shim;
/* The frame's image, from when the glue names it, before the commands that
 * draw it are committed, until it is handed over behind them. */
static const rhi_metal_image *rhi_metal_frame_image;

static void rhi_metal_shim_nop(void *handle) { (void)handle; }

static void rhi_metal_shim_set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
   (void)handle; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
   rhi_metal_frame_image = (const rhi_metal_image *)(uintptr_t)image->create_info.image;
}

/* The commands that draw the frame are committed: the texture itself is
 * what the frontend shows. */
static void rhi_external_frame_submitted(void)
{
   const rhi_metal_image *img = rhi_metal_frame_image;
   rhi_metal_frame_image = NULL;
   if (img && rhi_metal_frontend)
      rhi_metal_frontend->set_texture(rhi_metal_frontend->handle, (void *)img->mt_texture);
}

/* The frontend's interface, as the glue's `vulkan`. */
static bool rhi_external_get_interface(retro_environment_t cb,
      const struct retro_hw_render_interface_vulkan **out)
{
   const struct retro_hw_render_interface_metal *mtl = NULL;
   *out = NULL;
   rhi_metal_frame_image = NULL;
   if (!cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&mtl) || !mtl)
      return false;
   if (mtl->interface_type != RETRO_HW_RENDER_INTERFACE_METAL ||
         mtl->interface_version != RETRO_HW_RENDER_INTERFACE_METAL_VERSION)
   {
      LOGE("[Metal] the frontend's Metal interface is not version %d\n",
            RETRO_HW_RENDER_INTERFACE_METAL_VERSION);
      return false;
   }
   rhi_metal_frontend = mtl;
   memset(&rhi_metal_shim, 0, sizeof(rhi_metal_shim));
   rhi_metal_shim.interface_type      = RETRO_HW_RENDER_INTERFACE_VULKAN;
   rhi_metal_shim.interface_version   = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   rhi_metal_shim.handle              = mtl->handle;
   rhi_metal_shim.lock_queue          = rhi_metal_shim_nop;
   rhi_metal_shim.unlock_queue        = rhi_metal_shim_nop;
   rhi_metal_shim.get_sync_index      = mtl->get_sync_index;
   rhi_metal_shim.get_sync_index_mask = mtl->get_sync_index_mask;
   rhi_metal_shim.wait_sync_index     = mtl->wait_sync_index;
   rhi_metal_shim.set_image           = rhi_metal_shim_set_image;
   *out = &rhi_metal_shim;
   return true;
}

static bool rhi_external_set_hw_render(retro_environment_t cb,
      struct retro_hw_render_callback *hw)
{
   hw->context_type  = RETRO_HW_CONTEXT_METAL;
   hw->version_major = 0;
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
   if (!rhi_metal_frontend || !rhi_metal_device_open(self, (id)rhi_metal_frontend->device,
            (id)rhi_metal_frontend->command_queue))
      self->submission_failed = true;
}

/* The frontend is told to let go of the last frame first. */
static void device_deinit(Device *self)
{
   if (rhi_metal.mt_device && rhi_metal_frontend)
      rhi_metal_frontend->set_texture(rhi_metal_frontend->handle, NULL);
   rhi_metal_frame_image = NULL;
   rhi_metal_device_close(self);
}

static void device_next_frame_context(Device *self) { (void)self; rhi_metal_next_frame(); }
/* (the first draw waits for the threads, or the first frame's: there is
 * no list of an earlier session's to settle here) */
static void device_warm_settle(Device *self) { (void)self; }
static void device_warm_follow(Device *self, unsigned constant) { (void)self; (void)constant; }
static void device_warm_settle_drawn(Device *self) { (void)self; }

static bool device_warm_idle(Device *self)
{
   (void)self;
   if (rhi_metal.mt_warm_total && retro_atomic_load_acquire_int(&rhi_metal.mt_warm_ended) <
         (int)rhi_metal.mt_warm_total)
      return false;
   rhi_metal_warm_end();
   return true;
}

static void context_deinit(Context *self) { (void)self; }

/* Beside the Vulkan renderer the glue's entry points go by this backend's
 * names (rhi/rhi_intf_metal.h sends the calls to the one that is open).
 * RHI_METAL_ALONE: there is no Vulkan renderer in the core, and they are
 * the ones of rhi_lib_vulkan.h. */
#ifndef RHI_METAL_ALONE
#define rhi_vulkan_apply_pending_geometry rhi_metal_apply_pending_geometry
#define rhi_vulkan_begin_pgxp_depth_group rhi_metal_begin_pgxp_depth_group
#define rhi_vulkan_context_ready rhi_metal_context_ready
#define rhi_vulkan_copy_rect rhi_metal_copy_rect
#define rhi_vulkan_fill_rect rhi_metal_fill_rect
#define rhi_vulkan_finalize_frame rhi_metal_finalize_frame
#define rhi_vulkan_get_system_av_info rhi_metal_get_system_av_info
#define rhi_vulkan_has_software_renderer rhi_metal_has_software_renderer
#define rhi_vulkan_invalidate_clut_cache rhi_metal_invalidate_clut_cache
#define rhi_vulkan_read_clut_cache rhi_metal_read_clut_cache
#define rhi_vulkan_select_clut_cache rhi_metal_select_clut_cache
#define rhi_vulkan_load_image rhi_metal_load_image
#define rhi_vulkan_open rhi_metal_open
#define rhi_vulkan_prepare_frame rhi_metal_prepare_frame
#define rhi_vulkan_push_line rhi_metal_push_line
#define rhi_vulkan_push_quad rhi_metal_push_quad
#define rhi_vulkan_push_triangle rhi_metal_push_triangle
#define rhi_vulkan_read_vram_rects rhi_metal_read_vram_rects
#define rhi_vulkan_read_ahead rhi_metal_read_ahead
#define rhi_vulkan_read_ahead_end rhi_metal_read_ahead_end
#define rhi_vulkan_refresh_variables rhi_metal_refresh_variables
#define rhi_vulkan_set_blend_mode rhi_metal_set_blend_mode
#define rhi_vulkan_set_display_mode rhi_metal_set_display_mode
#define rhi_vulkan_set_draw_area rhi_metal_set_draw_area
#define rhi_vulkan_set_environment rhi_metal_set_environment
#define rhi_vulkan_set_horizontal_display_range rhi_metal_set_horizontal_display_range
#define rhi_vulkan_set_tex_window rhi_metal_set_tex_window
#define rhi_vulkan_set_vertical_display_range rhi_metal_set_vertical_display_range
#define rhi_vulkan_set_video_refresh rhi_metal_set_video_refresh
#define rhi_vulkan_set_vram_framebuffer_coords rhi_metal_set_vram_framebuffer_coords
#define rhi_vulkan_slot_begin rhi_metal_slot_begin
#define rhi_vulkan_slot_capture rhi_metal_slot_capture
#define rhi_vulkan_slot_end rhi_metal_slot_end
#define rhi_vulkan_slot_show rhi_metal_slot_show
#define rhi_vulkan_history_restart rhi_metal_history_restart
#define rhi_vulkan_slot_stash rhi_metal_slot_stash
#define rhi_vulkan_snapshot_release rhi_metal_snapshot_release
#define rhi_vulkan_snapshot_restore rhi_metal_snapshot_restore
#define rhi_vulkan_snapshot_save rhi_metal_snapshot_save
#define rhi_vulkan_snapshot_valid rhi_metal_snapshot_valid
#define rhi_vulkan_toggle_display rhi_metal_toggle_display

#include "rhi_lib_metal.h"
#endif

#define RHI_GLUE_PASS
#include "rhi_lib_vulkan.c"
