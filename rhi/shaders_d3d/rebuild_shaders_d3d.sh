#!/bin/sh
# Builds the D3D11 and D3D12 renderers' shaders from the Vulkan renderer's
# prebuilt SPIR-V (rhi/shaders_vulkan/prebuilt, the modules modules.h
# lists). No HLSL: every module is
#   inlined (spirv-opt), lowered (tools/spirv_d3d/spv_lower: specialization
#   constants and the dispatch size read from a constant buffer) and
#   optimised (spirv-opt -O), then translated
#   to DXBC Shader Model 5.0 (tools/spirv_d3d/spirv_dxbc) for D3D11 and
#   to DXIL (Mesa's spirv2dxil, tools/spirv_d3d/build_mesa.sh) for D3D12:
#   compute shaders alone, vertex and pixel shaders as the linked pairs
#   the renderer draws with (tools/spirv_d3d/pairs.sh),
# and tools/spirv_d3d/d3d_pack signs them and writes prebuilt/:
# d3d_shaders.h, dxbc_pack.inc and dxil_pack.inc. Two modules more, the
# temporal upscaler's, are not in Vulkan's pack and are made for D3D12
# alone, the one of the two that has an upscaler.
#
#   sh rhi/shaders_d3d/rebuild_shaders_d3d.sh
# Needs a C compiler, spirv-opt and spirv-val (SPIRV-Tools), and what
# build_mesa.sh needs. SPIRV2DXIL=<path> uses a spirv2dxil already built;
# D3D_OUT=<dir> writes there instead, D3D_WORK=<dir> keeps the work files.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
VK=rhi/shaders_vulkan/prebuilt
OUT="${D3D_OUT:-rhi/shaders_d3d/prebuilt}"
if [ -n "$D3D_WORK" ]; then
   WORK="$D3D_WORK"
   mkdir -p "$WORK"
else
   WORK="$(mktemp -d)"
   trap 'rm -rf "$WORK"' EXIT
fi
FLAGS="-std=c89 -pedantic -Wall -Wextra -Wno-long-long -Wno-unused-function -O2"
"$CC" $FLAGS -o "$WORK/spv_lower" tools/spirv_d3d/spv_lower.c
"$CC" $FLAGS -o "$WORK/spirv_dxbc" tools/spirv_d3d/spirv_dxbc.c
"$CC" $FLAGS -Ilibretro-common/include -o "$WORK/d3d_pack" \
   tools/spirv_d3d/d3d_pack.c libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c
S2D="${SPIRV2DXIL:-$(sh tools/spirv_d3d/build_mesa.sh)}"

: > "$WORK/list"
# module <name>: its DXBC, and for a compute shader its DXIL
module()
{
   m="$1"
   case "$m" in
      *.vert) stage=vertex; flip=--yflip ;;
      *.frag) stage=fragment; flip= ;;
      *.comp) stage=compute; flip= ;;
      *) echo "unknown stage: $m" >&2; exit 1 ;;
   esac
   w="$WORK/$m"
   "$WORK/spv_lower" --binary "$VK/$m.inc" "$w.raw.spv"
   spirv-opt --merge-return --inline-entry-points-exhaustive \
      --eliminate-dead-functions "$w.raw.spv" -o "$w.in.spv"
   "$WORK/spv_lower" "$w.in.spv" "$w.low.spv" "$w.spec"
   spirv-val "$w.low.spv"
   spirv-opt -O "$w.low.spv" -o "$w.opt.spv"
   "$WORK/spv_lower" --loosen "$w.opt.spv" "$w.spv"
   "$WORK/spirv_dxbc" "$w.spv" "$w.dxbc" "$w.info.inc"
   if [ "$stage" = compute ]; then
      "$S2D" -s compute -o "$w.dxil" "$w.spv" >/dev/null
   fi
   echo "module $m" >> "$WORK/list"
}
sed -n 's/^VK_SPIRV_MODULE([a-z0-9_]*, "\(.*\)\.inc")$/\1/p' "$VK/modules.h" > "$WORK/modules"
while read -r name; do
   module "$name"
done < "$WORK/modules"
# Compute modules after the last graphics one in modules.h go after the
# pairs: adding one there leaves the packed bytes before it as they were.
LATE=$(awk '/\.(vert|frag)$/ { n = NR } { m[NR] = $0 }
   END { for (i = n + 1; i <= NR; i++) print m[i] }' "$WORK/list")
grep -vxF -e "$LATE" "$WORK/list" > "$WORK/list.early" || true
mv "$WORK/list.early" "$WORK/list"
# D3D12 links a vertex and a pixel shader register for register: each
# pair the renderer uses gets its own linked DXIL.
pair()
{
   v="$1" f="$2" i="$3"
   "$S2D" --yflip -s vertex -o "$WORK/pair$i.vs.dxil" "$WORK/$v.spv" \
      -s fragment -o "$WORK/pair$i.ps.dxil" "$WORK/$f.spv" >/dev/null
   echo "pair $v $f pair$i" >> "$WORK/list"
}
sh tools/spirv_d3d/pairs.sh > "$WORK/pairs"
n=0
while read -r vs fs; do
   pair "$vs" "$fs" "$n"
   n=$((n + 1))
done < "$WORK/pairs"
[ -z "$LATE" ] || echo "$LATE" >> "$WORK/list"
# (at the end, for the same reason)
module upscaler_texels.vert
module upscaler_texels.frag
rm "$WORK/upscaler_texels.vert.dxbc" "$WORK/upscaler_texels.frag.dxbc"
pair upscaler_texels.vert upscaler_texels.frag "$n"
"$WORK/d3d_pack" "$WORK/list" "$WORK" "$OUT"
