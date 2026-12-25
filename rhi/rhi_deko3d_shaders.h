#ifndef __RHI_DEKO3D_SHADERS_H__
#define __RHI_DEKO3D_SHADERS_H__

/* The deko3d renderer's shaders: the Vulkan renderer's SPIR-V modules, as
 * GLSL (spirv-cross) through devkitPro's uam into DKSH files, all made
 * when the shaders are built (rhi/shaders_deko3d/rebuild_shaders_deko3d.sh)
 * and packed into one zstd frame that is unpacked as the renderer opens.
 * The Switch 2's are uam2's of the same GLSL, in files of their own.
 *
 * deko3d numbers each kind of binding from 0 in every stage; the table
 * says which slot a descriptor set's binding has (tools/spirv_deko3d/
 * spv_deko3d.c assigns them). Push constants and the specialization
 * constants are uniform buffers:
 *
 *   uint32_t spec[32];            spec[id] = constant with SpecId id
 *   uint32_t num_workgroups[4];   the dispatch's counts, w unused
 */

#include <stdint.h>

enum rhi_deko3d_shader_stage
{
   RHI_DEKO3D_STAGE_VERTEX = 0,
   RHI_DEKO3D_STAGE_FRAGMENT,
   RHI_DEKO3D_STAGE_COMPUTE,
   RHI_DEKO3D_NUM_STAGES
};

enum rhi_deko3d_bind_kind
{
   RHI_DEKO3D_BIND_TEXTURE = 1,
   RHI_DEKO3D_BIND_IMAGE,
   RHI_DEKO3D_BIND_UBO,
   RHI_DEKO3D_BIND_SSBO,
   RHI_DEKO3D_BIND_PUSH,
   RHI_DEKO3D_BIND_SPEC
};

#define RHI_DEKO3D_SPEC_WORDS   36
#define RHI_DEKO3D_MAX_BINDINGS 16
#define RHI_DEKO3D_MAX_SPECS    16

struct rhi_deko3d_binding
{
   uint8_t set;       /* 255: push constants */
   uint8_t binding;
   uint8_t kind;      /* enum rhi_deko3d_bind_kind */
   uint8_t slot;
};

struct rhi_deko3d_spec_default
{
   uint32_t id;
   uint32_t value;
};

struct rhi_deko3d_shader_info
{
   uint32_t offset;       /* in the unpacked pack, a multiple of 256 */
   uint32_t size;         /* 0: not built, the layer never asks for it */
   uint32_t input_mask;   /* a vertex shader's attributes */
   uint8_t  stage;        /* enum rhi_deko3d_shader_stage */
   uint8_t  num_bindings;
   uint8_t  num_specs;
   struct rhi_deko3d_binding bindings[RHI_DEKO3D_MAX_BINDINGS];
   struct rhi_deko3d_spec_default specs[RHI_DEKO3D_MAX_SPECS];
};

#endif
