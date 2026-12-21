#ifndef __RHI_D3D_SHADERS_H__
#define __RHI_D3D_SHADERS_H__

/* The D3D11/D3D12 renderers' shaders: the Vulkan renderer's SPIR-V
 * modules translated when the shaders are built (no HLSL anywhere):
 * DXBC Shader Model 5.0 for D3D11 (tools/spirv_d3d/spirv_dxbc) and DXIL
 * for D3D12 (Mesa's spirv_to_dxil), each set packed into one zstd frame
 * (tools/spirv_d3d/d3d_pack) and unpacked once as a renderer opens.
 *
 * Bindings keep the Vulkan descriptor set and binding. D3D12 uses them
 * as register space and register; D3D11, which has no spaces, uses the
 * slot each binding carries (spirv_dxbc's table). Push constants are
 * D3D11 cb13 / D3D12 space 30 b0. Specialization constants and the
 * dispatch size are read from a constant buffer the renderer binds
 * (D3D11 cb12, D3D12 space 2 b0):
 *
 *   uint32_t spec[32];            spec[id] = constant with SpecId id
 *   uint32_t num_workgroups[4];   Dispatch() counts, w unused
 */

#include <stdint.h>

enum rhi_d3d_stage
{
   RHI_D3D_STAGE_VS = 0,
   RHI_D3D_STAGE_PS,
   RHI_D3D_STAGE_CS
};

enum rhi_d3d_bind_kind
{
   RHI_D3D_BIND_TEX = 1,
   RHI_D3D_BIND_SAMPLER,
   RHI_D3D_BIND_UAV,
   RHI_D3D_BIND_CB,
   RHI_D3D_BIND_SUBPASS,   /* input attachment: a texture read at the pixel */
   RHI_D3D_BIND_PUSH,
   RHI_D3D_BIND_SPEC
};

#define RHI_D3D_SPEC_CONSTANTS 32
#define RHI_D3D_SPEC_CB_BYTES  144
#define RHI_D3D_SPEC_CB_SLOT   12
#define RHI_D3D_PUSH_CB_SLOT   13
#define RHI_D3D_MAX_BINDINGS   20
#define RHI_D3D_MAX_SPECS      16

struct rhi_d3d_binding
{
   uint8_t set;       /* 255: push constants */
   uint8_t binding;
   uint8_t kind;      /* enum rhi_d3d_bind_kind */
   uint8_t slot;      /* D3D11 register */
};

struct rhi_d3d_shader_info
{
   uint8_t  stage;
   uint16_t local_size[3];
   uint16_t cb_rows[14];          /* 16-byte rows per D3D11 constant buffer */
   uint32_t input_mask;           /* vertex shaders: TEXCOORD<n> read */
   uint8_t  num_bindings;
   struct rhi_d3d_binding bindings[RHI_D3D_MAX_BINDINGS];
};

struct rhi_d3d_spec_default
{
   uint8_t  id;
   uint32_t value;
};

struct rhi_d3d_shader_specs
{
   uint8_t num;
   struct rhi_d3d_spec_default defaults[RHI_D3D_MAX_SPECS];
};

#endif
