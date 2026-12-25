#!/bin/sh
# Builds the Metal renderer's shaders from the Vulkan renderer's prebuilt
# SPIR-V (rhi/shaders_vulkan/prebuilt, the modules modules.h lists), which
# is not changed. Every module is
#   inlined (spirv-opt), lowered (tools/spirv_d3d/spv_lower, as for D3D:
#   specialization constants and the dispatch size read from a uniform
#   buffer, input attachments made textures) and optimised (spirv-opt -O),
#   and translated to AIR (tools/spirv_air/gen_air.py; no Metal source),
# and tools/spirv_air/air_pack writes prebuilt/: metal_shaders.h, what each
# binds, and metal_pack.inc, all of them as one zstd frame. The modules
# that store to a multisampled image are left out: Metal has no such
# texture and the layer has the renderer draw those texels
# (device_can_store_multisampled). rhi/shaders_metal/fill.frag.spvasm is
# the layer's own.
#
#   sh rhi/shaders_metal/rebuild_shaders_metal.sh
# Needs a C compiler, python3, spirv-opt (SPIRV-Tools), zstd and the opt of
# LLVM 3.5: OPT=<path>, else tools/spirv_air/build_opt.sh builds one.
# METAL_OUT=<dir> writes there instead, METAL_WORK=<dir> keeps the work
# files.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
VK=rhi/shaders_vulkan/prebuilt
OUT="${METAL_OUT:-rhi/shaders_metal/prebuilt}"
if [ -n "$METAL_WORK" ]; then
   WORK="$METAL_WORK"
   mkdir -p "$WORK"
else
   WORK="$(mktemp -d)"
   trap 'rm -rf "$WORK"' EXIT
fi
mkdir -p "$OUT"
OPT="${OPT:-$(sh tools/spirv_air/build_opt.sh)}"
export OPT
FLAGS="-std=c89 -pedantic -Wall -Wextra -Wno-long-long -Wno-unused-function -O2"
"$CC" $FLAGS -o "$WORK/spv_lower" tools/spirv_d3d/spv_lower.c
"$CC" $FLAGS -Ilibretro-common/include -o "$WORK/air_pack" \
   tools/spirv_air/air_pack.c libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c

sed -n 's/^VK_SPIRV_MODULE([a-z0-9_]*, "\(.*\)\.inc")$/\1/p' "$VK/modules.h" > "$WORK/list"
while read -r m; do
   w="$WORK/$m"
   rm -f "$w".*metallib
   "$WORK/spv_lower" --binary "$VK/$m.inc" "$w.raw.spv"
   spirv-opt --merge-return --inline-entry-points-exhaustive \
      --eliminate-dead-functions "$w.raw.spv" -o "$w.in.spv"
   "$WORK/spv_lower" "$w.in.spv" "$w.low.spv" "$w.spec"
   spirv-opt -O "$w.low.spv" -o "$w.opt.spv"
   "$WORK/spv_lower" --loosen "$w.opt.spv" "$w.spv"
   rm -f "$w.raw.spv" "$w.in.spv" "$w.low.spv" "$w.opt.spv"
done < "$WORK/list"
# The layer's own, which is not the renderer's: at the end of the list
spirv-as rhi/shaders_metal/fill.frag.spvasm -o "$WORK/fill.frag.spv"
: > "$WORK/fill.frag.spec"
echo fill.frag >> "$WORK/list"
python3 tools/spirv_air/gen_air.py "$WORK/list" "$WORK"
"$WORK/air_pack" table "$WORK/list" "$WORK" "$WORK/pack.bin" "$OUT/metal_shaders.h"
zstd -q -f -19 --single-thread --no-check "$WORK/pack.bin" -o "$WORK/pack.zst"
"$WORK/air_pack" frame "$WORK/pack.zst" "$(wc -c < "$WORK/pack.bin")" "$OUT/metal_pack.inc"
sh tools/spirv_air/stamp.sh >> "$OUT/metal_shaders.h"
