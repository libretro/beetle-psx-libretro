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
# The Switch 2's GPU runs other code: uam2 (github.com/ouncebrew/uam2)
# makes that of the same GLSL, for drako3d_shaders.h and drako3d_pack.inc.
# The modules that store to a multisampled image are left out: the layer
# has the renderer draw those texels (device_can_store_multisampled).
#
#   sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh
# Needs a C compiler, spirv-opt (SPIRV-Tools), spirv-cross, zstd and what
# build_uam.sh needs. UAM=<path> uses a uam already built; DEKO3D_OUT=<dir>
# writes there instead, DEKO3D_WORK=<dir> keeps the work files.
# UAM2=<path> is uam2, else the path's. Without one the Switch 2's files
# are left alone if they are of the GLSL there is now, which the checksum in
# drako3d_shaders.h says, and it is an error if they are not.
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
UAM2="${UAM2:-$(command -v uam2 || true)}"
mkdir -p "$WORK/switch2"

sed -n 's/^VK_SPIRV_MODULE([a-z0-9_]*, "\(.*\)\.inc")$/\1/p' "$VK/modules.h" \
   | grep -v '^resolve\.\(part\|texels\)\.' > "$WORK/list"   # (RHI_NO_PART_RESOLVE)
while read -r m; do
   case "$m" in
      *.vert) stage=vert ;;
      *.frag) stage=frag ;;
      *.comp) stage=comp ;;
      *) echo "unknown stage: $m" >&2; exit 1 ;;
   esac
   w="$WORK/$m"
   rm -f "$w.dksh" "$w.glsl" "$WORK/switch2/$m".*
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
   w2="$WORK/switch2/$m"
   cp "$w.glsl" "$w2.glsl"
   if [ -n "$UAM2" ] && ! "$UAM2" -s "$stage" -o "$w2.dksh" "$w.glsl" 2> "$w2.log"; then
      cat "$w2.log" >&2
      echo "uam2 does not compile $m" >&2
      exit 1
   fi
done < "$WORK/list"
pack() { # pack <dir with the DKSH files> <name>
   "$WORK/deko3d_pack" table "$WORK/list" "$1" "$1/pack.bin" "$OUT/$2_shaders.h"
   zstd -q -f -19 --single-thread --no-check "$1/pack.bin" -o "$1/pack.zst"
   "$WORK/deko3d_pack" frame "$1/pack.zst" "$(wc -c < "$1/pack.bin")" "$OUT/$2_pack.inc"
}
pack "$WORK" deko3d
STAMP="/* of GLSL: $(while read -r m; do [ ! -f "$WORK/$m.glsl" ] || cat "$WORK/$m.glsl"; done < "$WORK/list" | cksum) */"
if [ -n "$UAM2" ]; then
   while read -r m; do
      cp "$WORK/$m.info" "$WORK/$m.spec" "$WORK/switch2/"
   done < "$WORK/list"
   pack "$WORK/switch2" drako3d
   echo "$STAMP" >> "$OUT/drako3d_shaders.h"
elif grep -qxF "$STAMP" rhi/shaders_deko3d/prebuilt/drako3d_shaders.h; then
   echo "(no uam2 here: the Switch 2's shaders are of this GLSL, and stay)" >&2
else
   echo "the Switch 2's shaders are of other GLSL: uam2 is needed (UAM2=<path>)" >&2
   exit 1
fi
