#!/bin/sh
# spirv_pack.inc must be what tools/spirv_pack/pack.sh writes from the
# prebuilt modules today, and must unpack to them (tools/spirv_pack/
# unpack_test.c).
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
sh tools/spirv_pack/pack.sh "$WORK/spirv_pack.inc"
cmp -s "$WORK/spirv_pack.inc" rhi/shaders_vulkan/prebuilt/spirv_pack.inc \
   || { echo "FAIL spirv_pack.inc is stale: run sh tools/spirv_pack/pack.sh"; exit 1; }
"$CC" -std=c89 -pedantic -Wall -Wno-long-long -Werror -O1 \
   -Ilibretro-common/include -Irhi/shaders_vulkan/prebuilt \
   -o "$WORK/unpack_test" tools/spirv_pack/unpack_test.c \
   libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c
"$WORK/unpack_test"
