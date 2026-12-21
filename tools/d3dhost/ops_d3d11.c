/* ops_d3d11: runs spirv_dxbc's translation of tools/spirv_d3d/tests/ops.comp
 * on D3D11 and writes its 64x64 R32_UINT output raw, with the bindings
 * rhi/rhi_d3d_shaders.h describes (u0, push constants cb13, the
 * specialization buffer cb12).
 *   ops_d3d11 <in.dxbc> <out.raw>
 * Windows (mingw-w64); tools/d3dhost/ops.sh runs it under wine. C89. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d11.h>

struct push { unsigned seed; float scale; int offs[2]; unsigned table[4]; };

int main(int argc, char **argv)
{
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   ID3D11ComputeShader *cs = NULL;
   ID3D11Texture2D *tex = NULL, *stage = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11Buffer *cb_push = NULL, *cb_spec = NULL, *cbs[2];
   D3D11_TEXTURE2D_DESC td;
   D3D11_BUFFER_DESC bd;
   D3D11_SUBRESOURCE_DATA sd;
   D3D11_MAPPED_SUBRESOURCE map;
   D3D_FEATURE_LEVEL fl;
   struct push pc;
   unsigned spec[36];
   static unsigned char code[1 << 20];
   size_t len;
   unsigned y;
   FILE *f;

   if (argc != 3 || !(f = fopen(argv[1], "rb")))
      return 1;
   len = fread(code, 1, sizeof(code), f);
   fclose(f);
   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
               D3D11_SDK_VERSION, &dev, &fl, &ctx)))
      return 2;
   if (FAILED(ID3D11Device_CreateComputeShader(dev, code, len, NULL, &cs)))
      return 3;
   memset(&td, 0, sizeof(td));
   td.Width = td.Height = 64;
   td.MipLevels = td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R32_UINT;
   td.SampleDesc.Count = 1;
   td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &tex)))
      return 4;
   td.BindFlags = 0;
   td.Usage = D3D11_USAGE_STAGING;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &stage)))
      return 4;
   if (FAILED(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)tex, NULL, &uav)))
      return 5;
   pc.seed = 12345; pc.scale = 0.37f; pc.offs[0] = 3; pc.offs[1] = -4;
   pc.table[0] = 11; pc.table[1] = 22; pc.table[2] = 33; pc.table[3] = 44;
   memset(spec, 0, sizeof(spec));
   spec[3] = 7;            /* SPEC_ADD's default */
   spec[5] = 1;            /* SPEC_ON's default */
   spec[32] = 8; spec[33] = 8; spec[34] = 1;   /* Dispatch() counts */
   memset(&bd, 0, sizeof(bd));
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   bd.ByteWidth = sizeof(pc);
   sd.pSysMem = &pc; sd.SysMemPitch = sd.SysMemSlicePitch = 0;
   if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, &sd, &cb_push)))
      return 6;
   bd.ByteWidth = sizeof(spec);
   sd.pSysMem = spec;
   if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, &sd, &cb_spec)))
      return 6;
   cbs[0] = cb_spec;
   cbs[1] = cb_push;
   ID3D11DeviceContext_CSSetShader(ctx, cs, NULL, 0);
   ID3D11DeviceContext_CSSetConstantBuffers(ctx, 12, 2, cbs);
   ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uav, NULL);
   ID3D11DeviceContext_Dispatch(ctx, 8, 8, 1);
   ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stage, (ID3D11Resource *)tex);
   if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &map)))
      return 7;
   if (!(f = fopen(argv[2], "wb")))
      return 8;
   for (y = 0; y < 64; y++)
      fwrite((const unsigned char *)map.pData + y * map.RowPitch, 1, 64 * 4, f);
   fclose(f);
   return 0;
}
