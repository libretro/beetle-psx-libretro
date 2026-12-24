#!/bin/sh
# Builds the deko3d renderer's shaders from the Vulkan renderer's prebuilt
# SPIR-V (rhi/shaders_vulkan/prebuilt, the modules modules.h lists), which
# is not changed. Every module is
#   inlined (spirv-opt), lowered (tools/spirv_d3d/spv_lower, as for D3D:
#   specialization constants and the dispatch size read from a uniform
#   buffer, input attachments made textures) and optimised (spirv-opt -O),
#   given deko3d's binding slots (tools/spirv_deko3d/spv_deko3d), written
#   as OpenGL GLSL 4.60 (spirv-cross) and compiled by devkitPro's uam,
# and tools/spirv_deko3d/deko3d_pack writes prebuilt/: deko3d_shaders.h,
# what each binds, and deko3d_pack.inc, all of them as one zstd frame.
# The modules that store to a multisampled image are left out: the layer
# has the renderer draw those texels (device_can_store_multisampled).
#
#   sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh
# Needs a C compiler, spirv-opt (SPIRV-Tools), spirv-cross, zstd and what
# build_uam.sh needs. UAM=<path> uses a uam already built; DEKO3D_OUT=<dir>
# writes there instead, DEKO3D_WORK=<dir> keeps the work files.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
VK=rhi/shaders_vulkan/prebuilt
OUT="${DEKO3D_OUT:-rhi/shaders_deko3d/prebuilt}"
if [ -n "$DEKO3D_WORK" ]; then
   WORK="$DEKO3D_WORK"
   mkdir -p "$WORK"
else
   WORK="$(mktemp -d)"
   trap 'rm -rf "$WORK"' EXIT
fi
FLAGS="-std=c89 -pedantic -Wall -Wextra -Wno-long-long -Wno-unused-function -O2"
"$CC" $FLAGS -o "$WORK/spv_lower" tools/spirv_d3d/spv_lower.c
"$CC" $FLAGS -o "$WORK/spv_deko3d" tools/spirv_deko3d/spv_deko3d.c
"$CC" $FLAGS -Ilibretro-common/include -o "$WORK/deko3d_pack" \
   tools/spirv_deko3d/deko3d_pack.c libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c
UAM="${UAM:-$(sh tools/spirv_deko3d/build_uam.sh)}"

sed -n 's/^VK_SPIRV_MODULE([a-z0-9_]*, "\(.*\)\.inc")$/\1/p' "$VK/modules.h" > "$WORK/list"
while read -r m; do
   case "$m" in
      *.vert) stage=vert ;;
      *.frag) stage=frag ;;
      *.comp) stage=comp ;;
      *) echo "unknown stage: $m" >&2; exit 1 ;;
   esac
   w="$WORK/$m"
   rm -f "$w.dksh"
   "$WORK/spv_lower" --binary "$VK/$m.inc" "$w.raw.spv"
   spirv-opt --merge-return --inline-entry-points-exhaustive \
      --eliminate-dead-functions "$w.raw.spv" -o "$w.in.spv"
   "$WORK/spv_lower" "$w.in.spv" "$w.low.spv" "$w.spec"
   spirv-opt -O "$w.low.spv" -o "$w.opt.spv"
   "$WORK/spv_lower" --loosen "$w.opt.spv" "$w.loose.spv"
   "$WORK/spv_deko3d" "$w.loose.spv" "$w.spv" "$w.info"
   if grep -q '^msstore$' "$w.info"; then
      continue
   fi
   spirv-cross --version 460 --no-es "$w.spv" --output "$w.glsl"
   # (uam warns of integer divisions made in floating point: see
   # rhi/DEKO3D_BACKEND.md for which there are)
   if ! "$UAM" -s "$stage" -o "$w.dksh" "$w.glsl" 2> "$w.log"; then
      cat "$w.log" >&2
      echo "uam does not compile $m" >&2
      exit 1
   fi
done < "$WORK/list"
"$WORK/deko3d_pack" table "$WORK/list" "$WORK" "$WORK/pack.bin" "$OUT/deko3d_shaders.h"
zstd -q -f -19 --single-thread --no-check "$WORK/pack.bin" -o "$WORK/pack.zst"
"$WORK/deko3d_pack" frame "$WORK/pack.zst" "$(wc -c < "$WORK/pack.bin")" "$OUT/deko3d_pack.inc"
