/* shader9_test: the Direct3D 9 renderer's shader table
 * (rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc, which tools/d3d9_asm makes)
 * on a Direct3D 9 device. Windows; run under wine on DXVK by
 * tools/d3dhost/run.sh.
 *
 *  - every shader's words are the words wine's D3DAssemble makes of the
 *    same text (TEXTDIR/NAME.asm, written by d3d9_asm -E), but for a sub
 *    and the place of a def, which are as Windows wants them, so the tree's
 *    assembler and another agree on the encoding. (Wine's does not know
 *    "dcl vPos.xy": it is given the text without that line, and the three
 *    words of it are held against what Direct3D 9 documents instead);
 *  - the device makes a shader of every one;
 *  - vs_color with ps_color: a triangle given in pixels covers the pixels
 *    whose centres it holds, in the colour of its vertices, and no others
 *    (the half pixel of Direct3D 9 is in the vertex shader's constants);
 *  - vs_rect with ps_copy: a texture drawn texel for pixel arrives as it
 *    is, every texel in its place;
 *  - vs_rect with ps_fill: one colour.
 *
 *   shader9_test.exe TEXTDIR
 * C89. */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RHI_D3D9_SHADER_LIST
#include "../../rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc"

#define N_SHADERS (sizeof(rhi_d3d9_shaders) / sizeof(rhi_d3d9_shaders[0]))
#define SIZE 16

typedef struct ID3DBlobLike ID3DBlobLike;
struct ID3DBlobLikeVtbl
{
   HRESULT (WINAPI *QueryInterface)(ID3DBlobLike *, REFIID, void **);
   ULONG   (WINAPI *AddRef)(ID3DBlobLike *);
   ULONG   (WINAPI *Release)(ID3DBlobLike *);
   void *  (WINAPI *GetBufferPointer)(ID3DBlobLike *);
   SIZE_T  (WINAPI *GetBufferSize)(ID3DBlobLike *);
};
struct ID3DBlobLike { const struct ID3DBlobLikeVtbl *lpVtbl; };
typedef HRESULT (WINAPI *assemble_t)(const void *data, SIZE_T size, const char *name,
      const void *defines, void *include, UINT flags, ID3DBlobLike **code, ID3DBlobLike **errors);

static IDirect3DDevice9 *device;
static int failures;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      fprintf(stderr, "shader9_test: FAILED: %s\n", what);
      failures++;
   }
}

static const DWORD *code_of(const char *name)
{
   unsigned i;
   for (i = 0; i < N_SHADERS; i++)
      if (!strcmp(rhi_d3d9_shaders[i].name, name))
         return rhi_d3d9_shaders[i].code;
   fprintf(stderr, "shader9_test: no shader %s\n", name);
   exit(2);
}

/* A SIZE x SIZE target drawn into with the pair of shaders, read back. */
static IDirect3DTexture9 *target;
static IDirect3DSurface9 *target_surface, *readback;
static DWORD pixels[SIZE * SIZE];

static void begin(const char *vs_name, const char *ps_name)
{
   static const float to_clip[4] = { 2.0f / SIZE, -2.0f / SIZE, -1.0f - 1.0f / SIZE, 1.0f + 1.0f / SIZE };
   IDirect3DVertexShader9 *vs = NULL;
   IDirect3DPixelShader9  *ps = NULL;
   IDirect3DDevice9_CreateVertexShader(device, code_of(vs_name), &vs);
   IDirect3DDevice9_CreatePixelShader(device, code_of(ps_name), &ps);
   IDirect3DDevice9_SetRenderTarget(device, 0, target_surface);
   IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xff000000ul, 1.0f, 0);
   IDirect3DDevice9_BeginScene(device);
   IDirect3DDevice9_SetVertexShader(device, vs);
   IDirect3DDevice9_SetPixelShader(device, ps);
   IDirect3DDevice9_SetVertexShaderConstantF(device, 0, to_clip, 1);
   IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, D3DZB_FALSE);
   IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, FALSE);
   if (vs)
      IDirect3DVertexShader9_Release(vs);
   if (ps)
      IDirect3DPixelShader9_Release(ps);
}

static void end(void)
{
   D3DLOCKED_RECT lock;
   int y;
   IDirect3DDevice9_EndScene(device);
   memset(pixels, 0x55, sizeof(pixels));
   if (     SUCCEEDED(IDirect3DDevice9_GetRenderTargetData(device, target_surface, readback))
         && SUCCEEDED(IDirect3DSurface9_LockRect(readback, &lock, NULL, D3DLOCK_READONLY)))
   {
      for (y = 0; y < SIZE; y++)
         memcpy(pixels + y * SIZE, (const char *)lock.pBits + y * lock.Pitch, SIZE * 4);
      IDirect3DSurface9_UnlockRect(readback);
   }
   else
      check(0, "the target could not be read back");
}

/* Wine's words as Microsoft's compiler writes them: every def before the
 * first dcl, and a sub an add of the second source with its sign turned. */
static void as_microsoft(DWORD *words, unsigned count)
{
   unsigned at = 1, defs = 1;
   while (at < count && words[at] != 0x0000fffful)
   {
      const unsigned op = (unsigned)(words[at] & 0xffff);
      const unsigned n  = 1 + (unsigned)((words[at] >> 24) & 15);
      if (op == 3)
      {
         words[at]    ^= 1;
         words[at + 3] ^= ((words[at + 3] >> 24) & 15) >= 11 ? 7ul << 24 : 1ul << 24;
      }
      else if (op == 0x51)
      {
         DWORD def[6];
         memcpy(def, words + at, sizeof(def));
         memmove(words + defs + 6, words + defs, (at - defs) * sizeof(DWORD));
         memcpy(words + defs, def, sizeof(def));
         defs += 6;
      }
      at += n;
   }
}

int main(int argc, char **argv)
{
   static const D3DVERTEXELEMENT9 color_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT2,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 8, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
      D3DDECL_END()
   };
   static const D3DVERTEXELEMENT9 rect_elements[] = {
      { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      D3DDECL_END()
   };
   struct color_vertex { float x, y; DWORD color; };
   struct rect_vertex { float x, y, u, v; };
   IDirect3DVertexDeclaration9 *color_decl = NULL, *rect_decl = NULL;
   IDirect3D9 *d3d;
   D3DPRESENT_PARAMETERS pp;
   WNDCLASSA wc;
   HWND window;
   HMODULE compiler;
   assemble_t assemble;
   unsigned i, same = 0, made = 0;
   int x, y;

   if (argc != 2)
   {
      fprintf(stderr, "usage: %s TEXTDIR\n", argv[0]);
      return 2;
   }

   /* The words against another assembler's. */
   compiler = LoadLibraryA("d3dcompiler_47.dll");
   assemble = compiler ? (assemble_t)(void *)GetProcAddress(compiler, "D3DAssemble") : NULL;
   if (!assemble)
   {
      fprintf(stderr, "shader9_test: no D3DAssemble to compare with\n");
      return 2;
   }
   for (i = 0; i < N_SHADERS; i++)
   {
      static char  text[262144];
      static DWORD ours[16384];
      static const DWORD position[3] = { 0x0200001f, 0x80000000, 0x90031000 };
      char  *line;
      unsigned ours_words = rhi_d3d9_shaders[i].words, w;
      char path[600];
      ID3DBlobLike *code = NULL, *errors = NULL;
      size_t n;
      FILE *f;
      snprintf(path, sizeof(path), "%s/%s.asm", argv[1], rhi_d3d9_shaders[i].name);
      f = fopen(path, "rb");
      if (!f)
      {
         fprintf(stderr, "shader9_test: no %s\n", path);
         return 2;
      }
      n = fread(text, 1, sizeof(text) - 1, f);
      fclose(f);
      text[n] = 0;
      if (ours_words > sizeof(ours) / sizeof(ours[0]))
      {
         fprintf(stderr, "shader9_test: %s is too long\n", rhi_d3d9_shaders[i].name);
         return 2;
      }
      memcpy(ours, rhi_d3d9_shaders[i].code, ours_words * 4);
      if ((line = strstr(text, "dcl vPos.xy")))
      {
         memset(line, ' ', strlen("dcl vPos.xy"));
         for (w = 1; w + 3 <= ours_words; w++)
            if (!memcmp(&ours[w], position, sizeof(position)))
               break;
         if (w + 3 > ours_words)
         {
            fprintf(stderr, "shader9_test: %s: no dcl vPos.xy as documented\n", rhi_d3d9_shaders[i].name);
            failures++;
            continue;
         }
         memmove(&ours[w], &ours[w + 3], (ours_words - w - 3) * 4);
         ours_words -= 3;
      }
      if (FAILED(assemble(text, n, rhi_d3d9_shaders[i].name, NULL, NULL, 0, &code, &errors)) || !code)
      {
         fprintf(stderr, "shader9_test: D3DAssemble refused %s: %s\n", rhi_d3d9_shaders[i].name,
               errors ? (const char *)errors->lpVtbl->GetBufferPointer(errors) : "");
         failures++;
         continue;
      }
      as_microsoft((DWORD *)code->lpVtbl->GetBufferPointer(code), (unsigned)(code->lpVtbl->GetBufferSize(code) / 4));
      if (     code->lpVtbl->GetBufferSize(code) == ours_words * 4
            && !memcmp(code->lpVtbl->GetBufferPointer(code), ours,
               ours_words * 4))
         same++;
      else
      {
         const DWORD *other = (const DWORD *)code->lpVtbl->GetBufferPointer(code);
         unsigned k, words = (unsigned)(code->lpVtbl->GetBufferSize(code) / 4);
         fprintf(stderr, "shader9_test: %s: %u words here, %u from D3DAssemble\n",
               rhi_d3d9_shaders[i].name, ours_words, words);
         for (k = 0; k < words && k < ours_words; k++)
            if (other[k] != ours[k])
            {
               fprintf(stderr, "   word %u: %08lx here, %08lx there\n", k,
                     (unsigned long)ours[k], (unsigned long)other[k]);
               break;
            }
         failures++;
      }
      code->lpVtbl->Release(code);
   }

   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc   = DefWindowProcA;
   wc.hInstance     = GetModuleHandleA(NULL);
   wc.lpszClassName = "shader9_test";
   RegisterClassA(&wc);
   window = CreateWindowA("shader9_test", "shader9_test", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64,
         NULL, NULL, wc.hInstance, NULL);
   d3d = Direct3DCreate9(D3D_SDK_VERSION);
   memset(&pp, 0, sizeof(pp));
   pp.Windowed         = TRUE;
   pp.SwapEffect       = D3DSWAPEFFECT_DISCARD;
   pp.BackBufferFormat = D3DFMT_X8R8G8B8;
   pp.BackBufferWidth  = 64;
   pp.BackBufferHeight = 64;
   pp.hDeviceWindow    = window;
   if (!d3d || FAILED(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
               D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &device)))
   {
      fprintf(stderr, "shader9_test: no Direct3D 9 device\n");
      return 2;
   }

   for (i = 0; i < N_SHADERS; i++)
   {
      IUnknown *shader = NULL;
      HRESULT hr = !strncmp(rhi_d3d9_shaders[i].name, "vs_", 3)
         ? IDirect3DDevice9_CreateVertexShader(device, rhi_d3d9_shaders[i].code, (IDirect3DVertexShader9 **)&shader)
         : IDirect3DDevice9_CreatePixelShader(device, rhi_d3d9_shaders[i].code, (IDirect3DPixelShader9 **)&shader);
      if (SUCCEEDED(hr) && shader)
      {
         made++;
         IUnknown_Release(shader);
      }
      else
      {
         fprintf(stderr, "shader9_test: the device refused %s (%08lx)\n", rhi_d3d9_shaders[i].name, (unsigned long)hr);
         failures++;
      }
   }

   if (     FAILED(IDirect3DDevice9_CreateTexture(device, SIZE, SIZE, 1, D3DUSAGE_RENDERTARGET,
               D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &target, NULL))
         || FAILED(IDirect3DTexture9_GetSurfaceLevel(target, 0, &target_surface))
         || FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, SIZE, SIZE, D3DFMT_A8R8G8B8,
               D3DPOOL_SYSTEMMEM, &readback, NULL))
         || FAILED(IDirect3DDevice9_CreateVertexDeclaration(device, color_elements, &color_decl))
         || FAILED(IDirect3DDevice9_CreateVertexDeclaration(device, rect_elements, &rect_decl)))
   {
      fprintf(stderr, "shader9_test: no target\n");
      return 2;
   }

   /* A triangle with its right angle at the top left, corners on pixel
    * corners: (2,2) (10,2) (2,10). Pixel (x,y), centre (x+0.5, y+0.5), is
    * inside when x >= 2, y >= 2 and x + y + 1 < 12. */
   {
      static const struct color_vertex tri[3] = {
         { 2.0f, 2.0f, 0xff204060ul }, { 10.0f, 2.0f, 0xff204060ul }, { 2.0f, 10.0f, 0xff204060ul }
      };
      int wrong = 0;
      begin("vs_color", "ps_color");
      IDirect3DDevice9_SetVertexDeclaration(device, color_decl);
      IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, 1, tri, sizeof(tri[0]));
      end();
      for (y = 0; y < SIZE; y++)
         for (x = 0; x < SIZE; x++)
         {
            const int inside = x >= 2 && y >= 2 && x + y + 1 < 12;
            if (pixels[y * SIZE + x] != (inside ? 0xff204060ul : 0xff000000ul))
               wrong++;
         }
      if (wrong)
         fprintf(stderr, "shader9_test: triangle: %d pixels wrong\n", wrong);
      check(!wrong, "a triangle covers the pixels whose centres it holds, in its colour");
   }

   /* A texture of SIZE x SIZE texels, each its own value, drawn texel for
    * pixel over the whole target. */
   {
      static const struct rect_vertex quad[4] = {
         { 0.0f, 0.0f, 0.0f, 0.0f }, { SIZE, 0.0f, SIZE, 0.0f }, { 0.0f, SIZE, 0.0f, SIZE }, { SIZE, SIZE, SIZE, SIZE }
      };
      static const float texel[4] = { 1.0f / SIZE, 1.0f / SIZE, 0.0f, 0.0f };
      IDirect3DTexture9 *texture = NULL;
      D3DLOCKED_RECT lock;
      int wrong = 0;
      if (     SUCCEEDED(IDirect3DDevice9_CreateTexture(device, SIZE, SIZE, 1, D3DUSAGE_DYNAMIC,
                  D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture, NULL))
            && SUCCEEDED(IDirect3DTexture9_LockRect(texture, 0, &lock, NULL, D3DLOCK_DISCARD)))
      {
         for (y = 0; y < SIZE; y++)
            for (x = 0; x < SIZE; x++)
               ((DWORD *)((char *)lock.pBits + y * lock.Pitch))[x] =
                  0xff000000ul | ((DWORD)(x * 16 + 3) << 16) | ((DWORD)(y * 16 + 5) << 8) | (DWORD)(x ^ y);
         IDirect3DTexture9_UnlockRect(texture, 0);
      }
      else
         check(0, "no texture");
      begin("vs_rect", "ps_copy");
      IDirect3DDevice9_SetVertexShaderConstantF(device, 1, texel, 1);
      IDirect3DDevice9_SetVertexDeclaration(device, rect_decl);
      IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)texture);
      IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
      IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
      IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
      IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
      IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
      IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
      IDirect3DDevice9_SetTexture(device, 0, NULL);
      end();
      for (y = 0; y < SIZE; y++)
         for (x = 0; x < SIZE; x++)
            if (pixels[y * SIZE + x] !=
                  (0xff000000ul | ((DWORD)(x * 16 + 3) << 16) | ((DWORD)(y * 16 + 5) << 8) | (DWORD)(x ^ y)))
               wrong++;
      if (wrong)
         fprintf(stderr, "shader9_test: copy: %d pixels wrong\n", wrong);
      check(!wrong, "a texture drawn texel for pixel arrives as it is");

      /* One colour over the left half. */
      {
         static const struct rect_vertex half[4] = {
            { 0.0f, 0.0f, 0.0f, 0.0f }, { SIZE / 2, 0.0f, 0.0f, 0.0f }, { 0.0f, SIZE, 0.0f, 0.0f }, { SIZE / 2, SIZE, 0.0f, 0.0f }
         };
         static const float colour[4] = { 1.0f, 128.0f / 255.0f, 0.0f, 1.0f };
         wrong = 0;
         begin("vs_rect", "ps_fill");
         IDirect3DDevice9_SetVertexShaderConstantF(device, 1, texel, 1);
         IDirect3DDevice9_SetPixelShaderConstantF(device, 0, colour, 1);
         IDirect3DDevice9_SetVertexDeclaration(device, rect_decl);
         IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, half, sizeof(half[0]));
         end();
         for (y = 0; y < SIZE; y++)
            for (x = 0; x < SIZE; x++)
               if (pixels[y * SIZE + x] != (x < SIZE / 2 ? 0xffff8000ul : 0xff000000ul))
                  wrong++;
         if (wrong)
            fprintf(stderr, "shader9_test: fill: %d pixels wrong\n", wrong);
         check(!wrong, "a fill is its colour, where it is drawn");
      }
      if (texture)
         IDirect3DTexture9_Release(texture);
   }

   printf("shader9_test: %u of %u shaders are the words D3DAssemble makes, the device made %u; %d failed\n",
         same, (unsigned)N_SHADERS, made, failures);
   return failures ? 1 : 0;
}
