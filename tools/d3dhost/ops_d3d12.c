/* ops_d3d12: runs the DXIL that Mesa's spirv2dxil makes of
 * tools/spirv_d3d/tests/ops.comp on D3D12 and writes its 64x64 R32_UINT
 * output raw, with the bindings the D3D12 device layer gives a shader
 * (u0 in space 0, the specialization buffer b0 in space 2, push constants
 * b0 in space 30). The push constants are given as a constant buffer
 * here, where the device layer gives root constants: the test indexes
 * them with a variable, which vkd3d-proton does not translate for root
 * constants (the renderer's shaders do not do that).
 *   ops_d3d12 <in.dxil> <out.raw>
 * Windows (mingw-w64); tools/d3dhost/ops.sh runs it under wine. C89. */
#define COBJMACROS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d12.h>

struct push { unsigned seed; float scale; int offs[2]; unsigned table[4]; };

typedef void (STDMETHODCALLTYPE *heap_cpu_t)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *);
typedef void (STDMETHODCALLTYPE *heap_gpu_t)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);

static ID3D12Device *dev;

static ID3D12Resource *make(D3D12_HEAP_TYPE type, const D3D12_RESOURCE_DESC *desc,
      D3D12_RESOURCE_STATES state)
{
   D3D12_HEAP_PROPERTIES hp;
   ID3D12Resource *r = NULL;
   memset(&hp, 0, sizeof(hp));
   hp.Type = type;
   ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, desc, state, NULL,
         &IID_ID3D12Resource, (void **)&r);
   return r;
}

int main(int argc, char **argv)
{
   ID3D12CommandQueue *queue = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *list = NULL;
   ID3D12RootSignature *root = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Fence *fence = NULL;
   ID3D12Resource *tex, *spec_buf, *push_buf, *readback;
   ID3D12CommandList *lists[1];
   D3D12_COMMAND_QUEUE_DESC qd;
   D3D12_DESCRIPTOR_RANGE range;
   D3D12_ROOT_PARAMETER params[3];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC rd;
   D3D12_COMPUTE_PIPELINE_STATE_DESC pd;
   D3D12_DESCRIPTOR_HEAP_DESC hd;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_BARRIER b;
   D3D12_TEXTURE_COPY_LOCATION src, dst;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   ID3DBlob *blob = NULL;
   HANDLE event;
   struct push pc;
   unsigned spec[64];
   static unsigned char code[1 << 20];
   unsigned char *map = NULL;
   void *p = NULL;
   size_t len;
   unsigned y;
   FILE *f;

   if (argc != 3 || !(f = fopen(argv[1], "rb")))
      return 1;
   len = fread(code, 1, sizeof(code), f);
   fclose(f);
   if (FAILED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev)))
      return 2;
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
   ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue);
   ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
         &IID_ID3D12CommandAllocator, (void **)&alloc);
   ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL,
         &IID_ID3D12GraphicsCommandList, (void **)&list);
   ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
   if (!queue || !alloc || !list || !fence)
      return 2;

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range.NumDescriptors = 1;
   memset(params, 0, sizeof(params));
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[0].DescriptorTable.NumDescriptorRanges = 1;
   params[0].DescriptorTable.pDescriptorRanges = &range;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[1].Descriptor.RegisterSpace = 2;
   params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[2].Descriptor.RegisterSpace = 30;
   memset(&rd, 0, sizeof(rd));
   rd.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   rd.Desc_1_0.NumParameters = 3;
   rd.Desc_1_0.pParameters = params;
   if (FAILED(D3D12SerializeVersionedRootSignature(&rd, &blob, NULL)) ||
         FAILED(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob),
               ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root)))
      return 3;
   memset(&pd, 0, sizeof(pd));
   pd.pRootSignature = root;
   pd.CS.pShaderBytecode = code;
   pd.CS.BytecodeLength = len;
   if (FAILED(ID3D12Device_CreateComputePipelineState(dev, &pd, &IID_ID3D12PipelineState,
               (void **)&pso)))
      return 4;

   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = desc.Height = 64;
   desc.DepthOrArraySize = desc.MipLevels = 1;
   desc.Format = DXGI_FORMAT_R32_UINT;
   desc.SampleDesc.Count = 1;
   desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
   tex = make(D3D12_HEAP_TYPE_DEFAULT, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   ID3D12Device_GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp, NULL, NULL, NULL);
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = 256;
   desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   spec_buf = make(D3D12_HEAP_TYPE_UPLOAD, &desc, D3D12_RESOURCE_STATE_GENERIC_READ);
   push_buf = make(D3D12_HEAP_TYPE_UPLOAD, &desc, D3D12_RESOURCE_STATE_GENERIC_READ);
   desc.Width = (UINT64)fp.Footprint.RowPitch * 64;
   readback = make(D3D12_HEAP_TYPE_READBACK, &desc, D3D12_RESOURCE_STATE_COPY_DEST);
   if (!tex || !spec_buf || !push_buf || !readback)
      return 5;

   pc.seed = 12345; pc.scale = 0.37f; pc.offs[0] = 3; pc.offs[1] = -4;
   pc.table[0] = 11; pc.table[1] = 22; pc.table[2] = 33; pc.table[3] = 44;
   memset(spec, 0, sizeof(spec));
   spec[3] = 7;            /* SPEC_ADD's default */
   spec[5] = 1;            /* SPEC_ON's default */
   spec[32] = 8; spec[33] = 8; spec[34] = 1;   /* Dispatch() counts */
   if (FAILED(ID3D12Resource_Map(spec_buf, 0, NULL, &p)))
      return 6;
   memcpy(p, spec, sizeof(spec));
   if (FAILED(ID3D12Resource_Map(push_buf, 0, NULL, &p)))
      return 6;
   memcpy(p, &pc, sizeof(pc));

   memset(&hd, 0, sizeof(hd));
   hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
   hd.NumDescriptors = 1;
   hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
   if (FAILED(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap)))
      return 6;
   ((heap_cpu_t)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &cpu);
   ((heap_gpu_t)heap->lpVtbl->GetGPUDescriptorHandleForHeapStart)(heap, &gpu);
   ID3D12Device_CreateUnorderedAccessView(dev, tex, NULL, NULL, cpu);

   ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap);
   ID3D12GraphicsCommandList_SetComputeRootSignature(list, root);
   ID3D12GraphicsCommandList_SetPipelineState(list, pso);
   ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu);
   ID3D12GraphicsCommandList_SetComputeRootConstantBufferView(list, 1,
         ID3D12Resource_GetGPUVirtualAddress(spec_buf));
   ID3D12GraphicsCommandList_SetComputeRootConstantBufferView(list, 2,
         ID3D12Resource_GetGPUVirtualAddress(push_buf));
   ID3D12GraphicsCommandList_Dispatch(list, 8, 8, 1);
   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource = tex;
   b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
   b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
   memset(&src, 0, sizeof(src));
   memset(&dst, 0, sizeof(dst));
   src.pResource = tex;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   dst.pResource = readback;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = fp;
   ID3D12GraphicsCommandList_CopyTextureRegion(list, &dst, 0, 0, 0, &src, NULL);
   ID3D12GraphicsCommandList_Close(list);
   lists[0] = (ID3D12CommandList *)list;
   ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
   event = CreateEventA(NULL, FALSE, FALSE, NULL);
   ID3D12CommandQueue_Signal(queue, fence, 1);
   ID3D12Fence_SetEventOnCompletion(fence, 1, event);
   if (WaitForSingleObject(event, 60000) != WAIT_OBJECT_0)
      return 7;
   if (FAILED(ID3D12Resource_Map(readback, 0, NULL, (void **)&map)) || !map)
      return 7;
   if (!(f = fopen(argv[2], "wb")))
      return 8;
   for (y = 0; y < 64; y++)
      fwrite(map + fp.Offset + (size_t)y * fp.Footprint.RowPitch, 1, 64 * 4, f);
   fclose(f);
   return 0;
}
