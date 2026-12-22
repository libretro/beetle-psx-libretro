/* dev_test11: the D3D11 device layer (rhi/rhi_lib_d3d11.c) through the
 * calls the shared renderer makes, with the renderer's own shaders:
 *   - a VRAM upload: copy_vram.comp from a texel buffer into an R32_UINT
 *     storage image, read back packed. Run twice: from a device buffer
 *     made with its texels, and from a host buffer whose texels are
 *     written after the dispatch is recorded, as the renderer does. The
 *     image is cleared again after the readback is recorded, in the same
 *     command buffer: the readback must not see that;
 *   - a readback through a storage buffer: readback_pack.comp;
 *   - a draw: flat.vert/flat.frag, a triangle given in VRAM coordinates,
 *     into a cleared render target, read back.
 * Exit 0 when the texels are the expected ones. Windows (mingw-w64);
 * tools/d3dhost/run.sh runs it under wine. C89. */
#define INITGUID
#define RHI_D3D11_DEVICE_ONLY

#include "../../rhi/rhi_lib_d3d11.c"
#include <stdio.h>

static Device test_device;
static unsigned test_fails;

static void expect(int ok, const char *what, unsigned got, unsigned want)
{
   if (!ok)
   {
      printf("FAIL %s: got %08x, expected %08x\n", what, got, want);
      test_fails++;
   }
}

static void test_log(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   (void)level;
   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
}

static void test_upload(int late)
{
   Device *dev = &test_device;
   ImageCreateInfo info = image_create_info_render_target(1024, 512, VK_FORMAT_R32_UINT);
   ImageHandle vram;
   BufferCreateInfo bi;
   BufferViewCreateInfo vi;
   BufferHandle texels, readback;
   BufferViewHandle view;
   CommandBufferHandle cmd;
   Program *prog;
   Fence fence;
   VkClearValue clear;
   VkOffset3D off = { 4, 6, 0 };
   VkExtent3D ext = { 20, 12, 1 };
   uint32_t src[16 * 8], *out;
   struct { uint32_t offset[2], extent[2], view_offset, mask_or; } push;
   unsigned x, y;

   info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   vram = device_create_image(dev, &info, NULL);
   for (x = 0; x < 16 * 8; x++)
      src[x] = 0x100 + x;
   memset(&bi, 0, sizeof(bi));
   bi.domain = late ? BufferDomain_Host : BufferDomain_Device;
   bi.size = sizeof(src);
   bi.usage = VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
   texels = device_create_buffer(dev, &bi, late ? NULL : src);
   memset(&vi, 0, sizeof(vi));
   vi.buffer = bh_get(&texels);
   vi.format = VK_FORMAT_R32_UINT;
   vi.range = sizeof(src);
   view = device_create_buffer_view(dev, &vi);
   bi.domain = BufferDomain_Host;
   bi.size = 20 * 12 * 4;
   bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   readback = device_create_buffer(dev, &bi, NULL);
   prog = device_request_program_compute_code(dev, VK_SPIRV(copy_vram_comp),
         VK_SPIRV_SIZE(copy_vram_comp), NULL);
   if (!ih_get(&vram) || !bh_get(&texels) || !bvh_get(&view) || !bh_get(&readback) || !prog)
   {
      printf("FAIL upload: objects\n");
      test_fails++;
      return;
   }
   cmd = device_request_command_buffer(dev, Type_Generic);
   memset(&clear, 0, sizeof(clear));
   clear.color.uint32[0] = 7;
   commandbuffer_clear_image(cbh_get(&cmd), ih_get(&vram), &clear);
   commandbuffer_set_program(cbh_get(&cmd), prog);
   commandbuffer_set_storage_texture(cbh_get(&cmd), 0, 0, image_get_view(ih_get(&vram)));
   commandbuffer_set_buffer_view(cbh_get(&cmd), 0, 1, bvh_get(&view));
   push.offset[0] = 5; push.offset[1] = 7;
   push.extent[0] = 16; push.extent[1] = 8;
   push.view_offset = 0;
   push.mask_or = 0x8000;
   commandbuffer_push_constants(cbh_get(&cmd), &push, 0, sizeof(push));
   commandbuffer_dispatch(cbh_get(&cmd), 2, 1, 1);
   commandbuffer_copy_image_to_buffer(cbh_get(&cmd), bh_get(&readback), ih_get(&vram), 0,
         &off, &ext, 0, 0, NULL);
   clear.color.uint32[0] = 9;
   commandbuffer_clear_image(cbh_get(&cmd), ih_get(&vram), &clear);
   if (late)
   {
      void *host = device_map_host_buffer(dev, bh_get(&texels), MEMORY_ACCESS_WRITE_BIT);
      if (host)
         memcpy(host, src, sizeof(src));
      device_unmap_host_buffer(dev, bh_get(&texels), MEMORY_ACCESS_WRITE_BIT);
   }
   memset(&fence, 0, sizeof(fence));
   device_submit(dev, &cmd, &fence, 0, NULL);
   fence_wait(&fence);
   fence_reset(&fence);
   out = (uint32_t *)device_map_host_buffer(dev, bh_get(&readback), MEMORY_ACCESS_READ_BIT);
   for (y = 0; y < 12 && out; y++)
      for (x = 0; x < 20; x++)
      {
         unsigned vx = x + 4, vy = y + 6, want = 7, got = out[y * 20 + x];
         if (vx >= 5 && vx < 21 && vy >= 7 && vy < 15)
            want = (0x100 + (vy - 7) * 16 + (vx - 5)) | 0x8000;
         if (got != want && test_fails < 8)
            expect(0, "upload texel", got, want);
         else if (got != want)
            test_fails++;
      }
   expect(out != NULL, "upload map", 0, 1);
   bh_reset(&readback);
   bvh_reset(&view);
   bh_reset(&texels);
   ih_reset(&vram);
}

/* Texels out through a storage buffer the shader packs them into, two
 * 16-bit words to a uint, as the renderer reads VRAM back. */
static void test_pack(void)
{
   Device *dev = &test_device;
   ImageCreateInfo info = image_create_info_render_target(1024, 512, VK_FORMAT_R32_UINT);
   ImageHandle vram;
   BufferCreateInfo bi;
   BufferHandle packed;
   CommandBufferHandle cmd;
   Program *prog;
   Fence fence;
   VkClearValue clear;
   const uint32_t *out;
   struct { uint32_t offset[2], extent[2], word_offset, row_words; } push;
   unsigned i;

   info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   vram = device_create_image(dev, &info, NULL);
   memset(&bi, 0, sizeof(bi));
   bi.domain = BufferDomain_CachedHost;
   bi.size = 4096;
   bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
   packed = device_create_buffer(dev, &bi, NULL);
   prog = device_request_program_compute_code(dev, VK_SPIRV(readback_pack_comp),
         VK_SPIRV_SIZE(readback_pack_comp), NULL);
   if (!ih_get(&vram) || !bh_get(&packed) || !prog)
   {
      printf("FAIL pack: objects\n");
      test_fails++;
      return;
   }
   cmd = device_request_command_buffer(dev, Type_Generic);
   memset(&clear, 0, sizeof(clear));
   clear.color.uint32[0] = 0x1234;
   commandbuffer_clear_image(cbh_get(&cmd), ih_get(&vram), &clear);
   commandbuffer_set_program(cbh_get(&cmd), prog);
   commandbuffer_set_storage_texture(cbh_get(&cmd), 0, 0, image_get_view(ih_get(&vram)));
   commandbuffer_set_storage_buffer(cbh_get(&cmd), 0, 1, bh_get(&packed), 0, 4096);
   push.offset[0] = 16; push.offset[1] = 32;
   push.extent[0] = 16; push.extent[1] = 8;
   push.word_offset = 4;
   push.row_words = 8;
   commandbuffer_push_constants(cbh_get(&cmd), &push, 0, sizeof(push));
   commandbuffer_dispatch(cbh_get(&cmd), 1, 1, 1);
   memset(&fence, 0, sizeof(fence));
   device_submit(dev, &cmd, &fence, 0, NULL);
   fence_wait(&fence);
   fence_reset(&fence);
   out = (const uint32_t *)device_map_host_buffer(dev, bh_get(&packed), 0);
   if (!out || !device_invalidate_host_buffer(dev, bh_get(&packed), 0, (4 + 8 * 8) * 4))
      expect(0, "pack map", 0, 1);
   else
      for (i = 0; i < 8 * 8; i++)
         if (out[4 + i] != 0x12341234u)
         {
            expect(0, "packed word", out[4 + i], 0x12341234u);
            break;
         }
   bh_reset(&packed);
   ih_reset(&vram);
}

static void test_draw(void)
{
   Device *dev = &test_device;
   ImageCreateInfo info = image_create_info_render_target(1024, 512, VK_FORMAT_R8G8B8A8_UNORM);
   ImageHandle target;
   BufferCreateInfo bi;
   BufferHandle readback;
   CommandBufferHandle cmd;
   Program *prog;
   RenderPassInfo rp;
   Fence fence;
   VkOffset3D off = { 0, 0, 0 };
   VkExtent3D ext = { 1024, 512, 1 };
   struct vert { float pos[4]; float color[4]; int32_t param[4]; uint32_t fog[4]; } *v;
   static const float xy[3][2] = { { 0, 0 }, { 400, 0 }, { 0, 400 } };
   uint32_t *out;
   unsigned i;

   info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   target = device_create_image(dev, &info, NULL);
   memset(&bi, 0, sizeof(bi));
   bi.domain = BufferDomain_Host;
   bi.size = 1024 * 512 * 4;
   bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   readback = device_create_buffer(dev, &bi, NULL);
   prog = device_request_program_graphics_code(dev, VK_SPIRV(flat_vert), VK_SPIRV_SIZE(flat_vert),
         NULL, VK_SPIRV(flat_frag), VK_SPIRV_SIZE(flat_frag), NULL);
   if (!ih_get(&target) || !bh_get(&readback) || !prog)
   {
      printf("FAIL draw: objects\n");
      test_fails++;
      return;
   }
   cmd = device_request_command_buffer(dev, Type_Generic);
   render_pass_info_defaults(&rp);
   rp.color_attachments[0] = image_get_view(ih_get(&target));
   rp.num_color_attachments = 1;
   rp.clear_attachments = 1;
   rp.store_attachments = 1;
   rp.clear_color[0].float32[2] = 1.0f;
   rp.clear_color[0].float32[3] = 1.0f;
   commandbuffer_begin_render_pass(cbh_get(&cmd), &rp, VK_SUBPASS_CONTENTS_INLINE);
   commandbuffer_set_quad_state(cbh_get(&cmd));
   commandbuffer_set_primitive_topology(cbh_get(&cmd), VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
   commandbuffer_set_program(cbh_get(&cmd), prog);
   v = (struct vert *)commandbuffer_allocate_vertex_data(cbh_get(&cmd), 0, 3 * sizeof(*v),
         sizeof(*v), VK_VERTEX_INPUT_RATE_VERTEX);
   memset(v, 0, 3 * sizeof(*v));
   for (i = 0; i < 3; i++)
   {
      v[i].pos[0] = xy[i][0];
      v[i].pos[1] = xy[i][1];
      v[i].pos[3] = 1.0f;
      v[i].color[0] = 1.0f;
      v[i].color[3] = 1.0f;
   }
   commandbuffer_set_vertex_attrib(cbh_get(&cmd), 0, 0, VK_FORMAT_R32G32B32A32_UINT, 0);
   commandbuffer_set_vertex_attrib(cbh_get(&cmd), 1, 0, VK_FORMAT_R32G32B32A32_UINT, 16);
   commandbuffer_set_vertex_attrib(cbh_get(&cmd), 3, 0, VK_FORMAT_R32G32B32A32_SINT, 32);
   commandbuffer_set_vertex_attrib(cbh_get(&cmd), 6, 0, VK_FORMAT_R32G32B32A32_UINT, 48);
   commandbuffer_draw(cbh_get(&cmd), 3, 1, 0, 0);
   commandbuffer_end_render_pass(cbh_get(&cmd));
   commandbuffer_copy_image_to_buffer(cbh_get(&cmd), bh_get(&readback), ih_get(&target), 0,
         &off, &ext, 0, 0, NULL);
   memset(&fence, 0, sizeof(fence));
   device_submit(dev, &cmd, &fence, 0, NULL);
   fence_wait(&fence);
   fence_reset(&fence);
   out = (uint32_t *)device_map_host_buffer(dev, bh_get(&readback), MEMORY_ACCESS_READ_BIT);
   if (out)
   {
      uint32_t in = out[50 * 1024 + 50], outside = out[450 * 1024 + 900], below = out[450 * 1024 + 20];
      expect((in & 0xff) >= 0xf0 && ((in >> 8) & 0xff) < 0x10 && ((in >> 16) & 0xff) < 0x10,
            "inside the triangle (red)", in, 0xff0000ffu);
      expect(outside == 0xffff0000u, "outside (the clear colour)", outside, 0xffff0000u);
      expect(below == 0xffff0000u, "below the triangle: Y is not flipped", below, 0xffff0000u);
   }
   expect(out != NULL, "draw map", 0, 1);
   bh_reset(&readback);
   ih_reset(&target);
}

int main(void)
{
   ID3D11Device *device = NULL;
   ID3D11DeviceContext *context = NULL;
   D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0, got;
   libretro_log = test_log;
   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1,
               D3D11_SDK_VERSION, &device, &got, &context)))
   {
      printf("no D3D11 device\n");
      return 1;
   }
   if (!rhi_d3d11_device_open(&test_device, device, context))
   {
      printf("device layer did not open\n");
      return 1;
   }
   test_upload(0);
   test_upload(1);
   rhi_d3d11_next_frame();
   test_pack();
   test_draw();
   rhi_d3d11_next_frame();
   rhi_d3d11_device_close(&test_device);
   printf("dev_test11: %u failed\n", test_fails);
   return test_fails ? 1 : 0;
}
