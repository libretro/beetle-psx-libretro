#ifndef __RHI_METAL_SHADERS_H__
#define __RHI_METAL_SHADERS_H__

/* The Metal renderer's shaders: the Vulkan renderer's SPIR-V modules as
 * AIR in .metallib containers, a library for each, all made when the
 * shaders are built (rhi/shaders_metal/rebuild_shaders_metal.sh) and
 * packed into one zstd frame that is unpacked as the renderer opens. Each
 * is there twice, for macOS and for iOS and tvOS, which differ in the
 * target they name; in the frame the second takes next to nothing.
 *
 * Metal has arguments by number for each stage, buffers, textures and
 * samplers apart; the table says which a descriptor set's binding has
 * (tools/spirv_air/gen_air.py assigns them). A texture's sampler has the
 * texture's number. Push constants and the specialization constants are
 * uniform buffers:
 *
 *   uint32_t spec[32];            spec[id] = constant with SpecId id
 *   uint32_t num_workgroups[4];   the dispatch's counts, w unused
 */

#include <stdint.h>

enum rhi_metal_shader_stage
{
   RHI_METAL_STAGE_VERTEX = 0,
   RHI_METAL_STAGE_FRAGMENT,
   RHI_METAL_STAGE_COMPUTE,
   RHI_METAL_NUM_STAGES
};

/* As tools/spirv_air/gen_air.py has them */
enum rhi_metal_bind_kind
{
   RHI_METAL_BIND_TEXTURE = 1,
   RHI_METAL_BIND_IMAGE_WRITE,   /* a storage image, to be written */
   RHI_METAL_BIND_IMAGE_READ,    /* and to be read; one binding can be both */
   RHI_METAL_BIND_UBO,
   RHI_METAL_BIND_SSBO,
   RHI_METAL_BIND_TEXEL,         /* a texel buffer of 16 bit words */
   RHI_METAL_BIND_PUSH,
   RHI_METAL_BIND_SPEC
};

enum rhi_metal_texture_type
{
   RHI_METAL_TEXTURE_FLOAT = 0,
   RHI_METAL_TEXTURE_UINT,
   RHI_METAL_TEXTURE_SAMPLES,    /* multisampled, of floats */
   RHI_METAL_TEXTURE_3D,         /* of floats */
   RHI_METAL_NUM_TEXTURE_TYPES
};

#define RHI_METAL_SPEC_WORDS    36
#define RHI_METAL_MAX_BINDINGS  16
#define RHI_METAL_MAX_SPECS     16
#define RHI_METAL_SLOT_SPEC     2
#define RHI_METAL_SLOT_PUSH     3
/* The first of a vertex function's buffers with vertices */
#define RHI_METAL_SLOT_VERTICES 26
#define RHI_METAL_BUFFER_SLOTS  32
#define RHI_METAL_TEXTURE_SLOTS 24
#define RHI_METAL_SAMPLER_SLOTS 16

struct rhi_metal_binding
{
   uint8_t set;       /* 255: push constants */
   uint8_t binding;
   uint8_t kind;      /* enum rhi_metal_bind_kind */
   uint8_t slot;
   uint8_t type;      /* of a texture or an image: enum rhi_metal_texture_type */
};

struct rhi_metal_spec_default
{
   uint32_t id;
   uint32_t value;
};

struct rhi_metal_shader_info
{
   uint32_t offset[2];    /* in the unpacked pack: macOS, iOS and tvOS */
   uint32_t size[2];      /* 0: not built, the layer never asks for it */
   uint32_t input_mask;   /* a vertex shader's attributes */
   uint16_t group[3];     /* a compute shader's threadgroup */
   uint8_t  stage;        /* enum rhi_metal_shader_stage */
   uint8_t  num_bindings;
   uint8_t  num_specs;
   struct rhi_metal_binding bindings[RHI_METAL_MAX_BINDINGS];
   struct rhi_metal_spec_default specs[RHI_METAL_MAX_SPECS];
};

#endif
