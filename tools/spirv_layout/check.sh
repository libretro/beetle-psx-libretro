#!/bin/sh
# Every prebuilt SPIR-V module must be stripped and its .info.inc must
# be what spirv_layout writes for it today; a stale or unstripped one
# must be caught.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
TOOL="$(mktemp -d)/spirv_layout"
"$CC" -std=c89 -pedantic -Wall -Wextra -Wno-long-long -Werror -O2 \
   -o "$TOOL" tools/spirv_layout/spirv_layout.c

n=0
for inc in rhi/shaders_vulkan/prebuilt/*.inc; do
   case "$inc" in *.info.inc|*/spirv_pack.inc) continue ;; esac
   "$TOOL" --check "$inc" "${inc%.inc}.info.inc"
   n=$((n + 1))
done

# Every .info.inc has its module.
for info in rhi/shaders_vulkan/prebuilt/*.info.inc; do
   [ -f "${info%.info.inc}.inc" ] || { echo "orphan $info"; exit 1; }
done

# A layout that no longer matches its module fails.
stale="$(dirname "$TOOL")/stale.info.inc"
sed 's/^{ 0x[0-9a-f]*ull,/{ 0x0ull,/' \
   rhi/shaders_vulkan/prebuilt/copy_vram.comp.info.inc > "$stale"
if "$TOOL" --check rhi/shaders_vulkan/prebuilt/copy_vram.comp.inc "$stale" 2>/dev/null; then
   echo "stale hash not caught"; exit 1
fi
sed 's/{ 0x0u, 0x1u, 0x0u, 0x0u, 0x2u,/{ 0x0u, 0x1u, 0x0u, 0x0u, 0x0u,/' \
   rhi/shaders_vulkan/prebuilt/copy_vram.comp.info.inc > "$stale"
if cmp -s "$stale" rhi/shaders_vulkan/prebuilt/copy_vram.comp.info.inc; then
   echo "negative case did not change the layout"; exit 1
fi
if "$TOOL" --check rhi/shaders_vulkan/prebuilt/copy_vram.comp.inc "$stale" 2>/dev/null; then
   echo "stale layout not caught"; exit 1
fi

# A module still carrying a debug instruction fails.
sed '2s/^0x00000000,/0x00000000,0x0001013d,/' \
   rhi/shaders_vulkan/prebuilt/copy_vram.comp.inc > "$stale"
if cmp -s "$stale" rhi/shaders_vulkan/prebuilt/copy_vram.comp.inc; then
   echo "negative case did not add a debug instruction"; exit 1
fi
if "$TOOL" --check "$stale" rhi/shaders_vulkan/prebuilt/copy_vram.comp.info.inc 2>/dev/null; then
   echo "unstripped module not caught"; exit 1
fi

# A module past one of the renderer's limits (rhi/rhi_vulkan_limits.h),
# or with a separate image, is refused. Each case rewrites one decoration of a real module.
past()
{
   # $1 what, $2 module, $3 sed expression on its joined words
   tr -d '\n' < "rhi/shaders_vulkan/prebuilt/$2" | sed -E "$3" > "$stale"
   if tr -d '\n' < "rhi/shaders_vulkan/prebuilt/$2" | cmp -s - "$stale"; then
      echo "negative case for $1 changed nothing"; exit 1
   fi
   if "$TOOL" "$stale" "$stale.info" 2>/dev/null; then
      echo "$1 past the renderer's limit not refused"; exit 1
   fi
}
past "constant_id" resolve.scaled.comp.inc \
   's/(0x00040047,0x[0-9a-f]{8},0x00000001,)0x[0-9a-f]{8}/\10x0000000d/'
past "binding" copy_vram.comp.inc \
   's/(0x00040047,0x[0-9a-f]{8},0x00000021,)0x[0-9a-f]{8}/\10x00000010/'
past "vertex input location" quad.vert.inc \
   's/(0x00040047,0x[0-9a-f]{8},0x0000001e,)0x[0-9a-f]{8}/\10x00000010/g'
past "fragment output location" scaled.quad.frag.inc \
   's/(0x00040047,0x[0-9a-f]{8},0x0000001e,)0x[0-9a-f]{8}/\10x00000008/g'
past "push constant size" copy_vram.comp.inc \
   's/(0x00050048,0x0000000d,0x00000003,0x00000023,)0x00000014/\10x00000080/'
past "separate image" copy_vram.comp.inc \
   's/(0x00090019,0x[0-9a-f]{8},0x[0-9a-f]{8},0x00000001,0x[0-9a-f]{8},0x[0-9a-f]{8},0x[0-9a-f]{8},)0x00000002/\10x00000001/'

rm -rf "$(dirname "$TOOL")"
echo "spirv_layout: $n modules match"
