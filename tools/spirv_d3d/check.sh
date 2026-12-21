#!/bin/sh
# CI: the D3D shaders are current and well formed.
# - rebuilds them (rhi/shaders_d3d/rebuild_shaders_d3d.sh) and compares
#   with rhi/shaders_d3d/prebuilt: a shader changed without rebuilding the
#   D3D ones fails;
# - every DXBC goes through vkd3d's parser (which checks the container
#   checksum) to SPIR-V, which must validate.
#   sh tools/spirv_d3d/check.sh
set -e
cd "$(dirname "$0")/../.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/out" "$T/work"
D3D_OUT="$T/out" D3D_WORK="$T/work" sh rhi/shaders_d3d/rebuild_shaders_d3d.sh
fail=0
for f in d3d_shaders.h dxbc_pack.inc dxil_pack.inc; do
   if ! cmp -s "$T/out/$f" "rhi/shaders_d3d/prebuilt/$f"; then
      echo "rhi/shaders_d3d/prebuilt/$f is stale: run sh rhi/shaders_d3d/rebuild_shaders_d3d.sh"
      fail=1
   fi
done
n=0
for d in "$T"/work/*.dxbc; do
   if ! vkd3d-compiler -x dxbc-tpf -b spirv-binary -o "$d.spv" "$d" ||
         ! spirv-val "$d.spv"; then
      echo "invalid DXBC: $(basename "$d")"
      fail=1
   fi
   n=$((n + 1))
done
echo "$n DXBC shaders parsed and validated"
exit $fail
