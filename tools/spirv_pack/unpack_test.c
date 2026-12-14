/* spirv_pack.inc unpacks to the prebuilt modules modules.h lists, word for
 * word, as rhi_lib_vulkan.c unpacks it. Run from the tree's root. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <encodings/rzstd.h>

#include "spirv_pack.inc"

struct spirv_pack_test_module
{
   const char *name;
   const char *file;
   size_t      off;
   size_t      bytes;
};

#define VK_SPIRV_MODULE(n, f) { #n, f, VK_SPIRV_OFF_##n, VK_SPIRV_BYTES_##n },
static const struct spirv_pack_test_module spirv_pack_test_modules[] = {
#include "modules.h"
   { NULL, NULL, 0, 0 }
};
#undef VK_SPIRV_MODULE

int main(void)
{
   static uint8_t words[VK_SPIRV_PACK_WORDS * 4];
   const struct spirv_pack_test_module *m;
   size_t wrote = 0;
   unsigned checked = 0, failed = 0;

   if (rzstd_decode(words, sizeof(words), vk_spirv_pack, sizeof(vk_spirv_pack),
            &wrote) != RZSTD_PROCESS_END || wrote != sizeof(words))
   {
      printf("FAIL spirv_pack: the frame does not unpack to %lu bytes\n",
            (unsigned long)sizeof(words));
      return 1;
   }
   for (m = spirv_pack_test_modules; m->name; m++)
   {
      char path[512];
      FILE *f;
      size_t n = 0;
      int c, prev = 0, same = 1;

      sprintf(path, "rhi/shaders_vulkan/prebuilt/%.400s", m->file);
      if (!(f = fopen(path, "r")))
      {
         printf("FAIL spirv_pack: cannot read %s\n", path);
         return 1;
      }
      while ((c = fgetc(f)) != EOF)
      {
         if (prev == '0' && (c == 'x' || c == 'X'))
         {
            unsigned long w;
            const uint8_t *p = words + (m->off + n) * 4;
            if (fscanf(f, "%lx", &w) != 1)
               break;
            if ((m->off + n + 1) * 4 > sizeof(words)
                  || ((uint32_t)p[0] | ((uint32_t)p[1] << 8)
                     | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24))
                     != (uint32_t)w)
               same = 0;
            n++;
            prev = 0;
            continue;
         }
         prev = c;
      }
      fclose(f);
      if (!same || n * 4 != m->bytes)
      {
         printf("FAIL spirv_pack: %s differs from %s\n", m->name, m->file);
         failed++;
      }
      checked++;
   }
   if (failed)
      return 1;
   printf("spirv_pack: %u modules unpack to their files\n", checked);
   return 0;
}
