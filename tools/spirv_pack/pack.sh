#!/bin/sh
# Writes rhi/shaders_vulkan/prebuilt/spirv_pack.inc from the modules
# modules.h lists (tools/spirv_pack/spirv_pack.c); run after the prebuilt
# modules change (rhi/shaders_vulkan/rebuild_shaders.sh runs it).
#   sh tools/spirv_pack/pack.sh [out.inc]
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
TOOL="$(mktemp -d)/spirv_pack"
"$CC" -std=c89 -pedantic -Wall -Wextra -Wno-long-long -Werror -O2 \
   -Ilibretro-common/include -o "$TOOL" tools/spirv_pack/spirv_pack.c \
   libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c
"$TOOL" rhi/shaders_vulkan/prebuilt rhi/shaders_vulkan/prebuilt/modules.h \
   "${1:-rhi/shaders_vulkan/prebuilt/spirv_pack.inc}"
rm -rf "$(dirname "$TOOL")"
