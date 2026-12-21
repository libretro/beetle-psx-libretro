/* shader_create: every prebuilt D3D shader must be accepted by the API.
 * Unpacks rhi/shaders_d3d/prebuilt's frames and creates each DXBC shader
 * on a D3D11 device and each DXIL compute shader as a D3D12 pipeline
 * state (graphics stages: as a root-signature-free shader blob check by
 * a pipeline of the stage with a null partner where D3D12 allows none,
 * so vertex/pixel DXIL are created in pairs below). Exit 0 when all are.
 *
 * Windows (mingw-w64) program; CI runs it under wine with DXVK and
 * vkd3d-proton on lavapipe (tools/d3dhost/run.sh). C89. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d11.h>
#include <d3d12.h>
#include <encodings/rzstd.h>
#include "../../rhi/rhi_d3d_shaders.h"
#include "../../rhi/shaders_d3d/prebuilt/d3d_shaders.h"
#include "../../rhi/shaders_d3d/prebuilt/dxbc_pack.inc"
#include "../../rhi/shaders_d3d/prebuilt/dxil_pack.inc"

static uint8_t *unpack(const uint8_t *z, size_t zlen, size_t len)
{
   uint8_t *d = (uint8_t *)malloc(len);
   if (!d || rzstd_decode(d, len, z, zlen, NULL) != (int)RZSTD_PROCESS_END)
   {
      fprintf(stderr, "unpack failed\n");
      exit(1);
   }
   return d;
}

/* An empty root signature, version 1.0, for compute pipelines that bind
 * nothing is not enough: the DXIL declares resources. D3D12 lets the
 * root signature come from the DXIL only when it carries one; here a
 * root signature with every range the shader may use is serialized. */
static ID3D12RootSignature *root_sig(ID3D12Device *dev, int graphics)
{
   D3D12_DESCRIPTOR_RANGE ranges[16];
   D3D12_ROOT_PARAMETER params[16];
   D3D12_ROOT_SIGNATURE_DESC desc;
   ID3DBlob *blob = NULL, *err = NULL;
   ID3D12RootSignature *rs = NULL;
   unsigned n = 0, space;
   HRESULT (WINAPI *ser)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION,
         ID3DBlob **, ID3DBlob **);
   HMODULE m = GetModuleHandleA("d3d12.dll");
   ser = (HRESULT (WINAPI *)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION,
            ID3DBlob **, ID3DBlob **))GetProcAddress(m, "D3D12SerializeRootSignature");
   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   for (space = 0; space < 3; space++)
   {
      unsigned t;
      for (t = 0; t < 4; t++)
      {
         D3D12_DESCRIPTOR_RANGE *r = &ranges[n];
         r->RangeType = t == 0 ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV :
            t == 1 ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV :
            t == 2 ? D3D12_DESCRIPTOR_RANGE_TYPE_CBV : D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
         r->NumDescriptors = 16;
         r->RegisterSpace = space;
         r->OffsetInDescriptorsFromTableStart = 0;
         params[n].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
         params[n].DescriptorTable.NumDescriptorRanges = 1;
         params[n].DescriptorTable.pDescriptorRanges = r;
         params[n].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
         n++;
      }
   }
   params[n].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[n].Constants.ShaderRegister = 0;
   params[n].Constants.RegisterSpace = 30;
   params[n].Constants.Num32BitValues = 32;
   params[n].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   n++;
   memset(&desc, 0, sizeof(desc));
   desc.NumParameters = n;
   desc.pParameters = params;
   desc.Flags = graphics ? D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT : 0;
   if (!ser || FAILED(ser(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err)))
   {
      fprintf(stderr, "root signature failed\n");
      exit(1);
   }
   if (FAILED(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob),
               ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs)))
   {
      fprintf(stderr, "CreateRootSignature failed\n");
      exit(1);
   }
   return rs;
}

int main(void)
{
   uint8_t *dxbc = unpack(rhi_d3d_dxbc_pack, sizeof(rhi_d3d_dxbc_pack), RHI_D3D_DXBC_PACK_BYTES);
   uint8_t *dxil = unpack(rhi_d3d_dxil_pack, sizeof(rhi_d3d_dxil_pack), RHI_D3D_DXIL_PACK_BYTES);
   ID3D11Device *d11 = NULL;
   ID3D11DeviceContext *c11 = NULL;
   ID3D12Device *d12 = NULL;
   ID3D12RootSignature *rs_c, *rs_g;
   D3D_FEATURE_LEVEL fl;
   unsigned i, fails = 0, n11 = 0, n12 = 0;

   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
               D3D11_SDK_VERSION, &d11, &fl, &c11)))
   {
      fprintf(stderr, "no D3D11 device\n");
      return 1;
   }
   if (FAILED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d12)))
   {
      fprintf(stderr, "no D3D12 device\n");
      return 1;
   }
   rs_c = root_sig(d12, 0);
   rs_g = root_sig(d12, 1);

   for (i = 0; i < RHI_D3D_NUM_SHADERS; i++)
   {
      const struct rhi_d3d_shader_info *info = &rhi_d3d_shader_infos[i];
      const uint8_t *b = dxbc + rhi_d3d_dxbc_blobs[i][0];
      SIZE_T len = rhi_d3d_dxbc_blobs[i][1];
      HRESULT hr = S_OK;
      if (len)
      {
         if (info->stage == RHI_D3D_STAGE_VS)
         {
            ID3D11VertexShader *s = NULL;
            hr = ID3D11Device_CreateVertexShader(d11, b, len, NULL, &s);
            if (s) ID3D11VertexShader_Release(s);
         }
         else if (info->stage == RHI_D3D_STAGE_PS)
         {
            ID3D11PixelShader *s = NULL;
            hr = ID3D11Device_CreatePixelShader(d11, b, len, NULL, &s);
            if (s) ID3D11PixelShader_Release(s);
         }
         else
         {
            ID3D11ComputeShader *s = NULL;
            hr = ID3D11Device_CreateComputeShader(d11, b, len, NULL, &s);
            if (s) ID3D11ComputeShader_Release(s);
         }
         n11++;
         if (FAILED(hr))
         {
            printf("D3D11 FAIL %u (stage %u) hr=%08lx\n", i, info->stage, (unsigned long)hr);
            fails++;
         }
      }
      len = rhi_d3d_dxil_blobs[i][1];
      if (len && info->stage == RHI_D3D_STAGE_CS)
      {
         D3D12_COMPUTE_PIPELINE_STATE_DESC cd;
         ID3D12PipelineState *ps = NULL;
         memset(&cd, 0, sizeof(cd));
         cd.pRootSignature = rs_c;
         cd.CS.pShaderBytecode = dxil + rhi_d3d_dxil_blobs[i][0];
         cd.CS.BytecodeLength = len;
         hr = ID3D12Device_CreateComputePipelineState(d12, &cd, &IID_ID3D12PipelineState, (void **)&ps);
         if (ps) ID3D12PipelineState_Release(ps);
         n12++;
         if (FAILED(hr))
         {
            printf("D3D12 FAIL %u (compute) hr=%08lx\n", i, (unsigned long)hr);
            fails++;
         }
      }
   }
   /* The linked vertex/pixel pairs, as the renderer builds them. */
   for (i = 0; i < RHI_D3D_NUM_PAIRS; i++)
   {
      const uint32_t *p = rhi_d3d_dxil_pairs[i];
      const struct rhi_d3d_shader_info *vi = &rhi_d3d_shader_infos[p[0]];
      D3D12_GRAPHICS_PIPELINE_STATE_DESC gd;
      D3D12_INPUT_ELEMENT_DESC el[32];
      ID3D12PipelineState *ps = NULL;
      unsigned e, nel = 0;
      HRESULT hr;
      memset(&gd, 0, sizeof(gd));
      memset(el, 0, sizeof(el));
      for (e = 0; e < 32; e++)
         if (vi->input_mask & (1u << e))
         {
            el[nel].SemanticName = "TEXCOORD";
            el[nel].SemanticIndex = e;
            el[nel].Format = DXGI_FORMAT_R32G32B32A32_UINT;
            el[nel].AlignedByteOffset = 16 * e;
            el[nel].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
            nel++;
         }
      gd.InputLayout.pInputElementDescs = el;
      gd.InputLayout.NumElements = nel;
      gd.pRootSignature = rs_g;
      gd.VS.pShaderBytecode = dxil + p[2];
      gd.VS.BytecodeLength = p[3];
      gd.PS.pShaderBytecode = dxil + p[4];
      gd.PS.BytecodeLength = p[5];
      for (e = 0; e < 3; e++)
         gd.BlendState.RenderTarget[e].RenderTargetWriteMask = 0xf;
      gd.SampleMask = 0xffffffffu;
      gd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
      gd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
      gd.RasterizerState.DepthClipEnable = TRUE;
      gd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      gd.NumRenderTargets = 3;
      gd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
      gd.RTVFormats[1] = DXGI_FORMAT_R32_FLOAT;
      gd.RTVFormats[2] = DXGI_FORMAT_R32_FLOAT;
      gd.SampleDesc.Count = 1;
      hr = ID3D12Device_CreateGraphicsPipelineState(d12, &gd,
            &IID_ID3D12PipelineState, (void **)&ps);
      if (ps) ID3D12PipelineState_Release(ps);
      n12++;
      if (FAILED(hr))
      {
         printf("D3D12 FAIL pair %u (shaders %u, %u) hr=%08lx\n", i,
               (unsigned)p[0], (unsigned)p[1], (unsigned long)hr);
         fails++;
      }
   }
   printf("D3D11 %u shaders, D3D12 %u pipelines, %u failed\n", n11, n12, fails);
   return fails ? 1 : 0;
}
