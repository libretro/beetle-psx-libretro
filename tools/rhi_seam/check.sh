#!/bin/sh
# The shared renderer in rhi/rhi_lib_vulkan.c (RHI-SHARED-BEGIN to
# RHI-SHARED-END) runs on more than one graphics API: it may call the
# device layer and use Vulkan's enums and plain structs as values, but
# not call Vulkan (vkXxx(...)) nor reach into the device layer's objects.
#   sh tools/rhi_seam/check.sh
cd "$(dirname "$0")/../.."
F=rhi/rhi_lib_vulkan.c
B=$(grep -n '^/\* RHI-SHARED-BEGIN' "$F" | cut -d: -f1)
E=$(grep -n '^/\* RHI-SHARED-END \*/' "$F" | cut -d: -f1)
if [ -z "$B" ] || [ -z "$E" ] || [ "$B" -ge "$E" ]; then
   echo "rhi_seam: region markers missing in $F"
   exit 1
fi
# Comments name API calls freely: strip them before looking.
sed -n "${B},${E}p" "$F" | awk -v base="$B" '
   {
      line = $0; out = ""
      while (length(line)) {
         if (inc) {
            i = index(line, "*/")
            if (!i) { line = ""; break }
            line = substr(line, i + 2); inc = 0
         } else {
            i = index(line, "/*")
            if (!i) { out = out line; break }
            out = out substr(line, 1, i - 1); line = substr(line, i + 2); inc = 1
         }
      }
      if (out ~ /(^|[^A-Za-z0-9_])vk[A-Z][A-Za-z0-9]*[ ]*\(/ ||
          out ~ /(^|[^A-Za-z0-9_])vk[A-Z][A-Za-z0-9]* *&&/ ||
          out ~ /->mem_props|->alloc\.memory_type|holder->fence/) {
         printf "%s:%d: %s\n", "rhi/rhi_lib_vulkan.c", base + NR - 1, out; bad = 1
      }
   }
   END { exit bad }' || { echo "rhi_seam: the shared renderer reaches past the device layer"; exit 1; }
echo "rhi_seam: shared renderer is clean ($((E - B)) lines)"
