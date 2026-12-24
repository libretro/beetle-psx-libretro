#!/bin/sh
# CI: the deko3d shaders are current. Rebuilds them
# (rhi/shaders_deko3d/rebuild_shaders_deko3d.sh) and compares with
# rhi/shaders_deko3d/prebuilt: a shader changed without rebuilding these
# fails. The pack is compared unpacked, as another zstd may write another
# frame of the same bytes.
#   sh tools/spirv_deko3d/check.sh
set -e
cd "$(dirname "$0")/../.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/out" "$T/work"
DEKO3D_OUT="$T/out" DEKO3D_WORK="$T/work" sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh
P=rhi/shaders_deko3d/prebuilt
N="$(sed -n 's/^#define RHI_DEKO3D_PACK_BYTES \([0-9]*\)u$/\1/p' $P/deko3d_shaders.h)"
"$T/work/deko3d_pack" unpack $P/deko3d_pack.inc "$N" "$T/was.bin"
if ! cmp -s "$T/out/deko3d_shaders.h" $P/deko3d_shaders.h || ! cmp -s "$T/work/pack.bin" "$T/was.bin"; then
   echo "rhi/shaders_deko3d/prebuilt is stale: run sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh"
   exit 1
fi
echo "deko3d shaders: current ($(grep -c '^   {' $P/deko3d_shaders.h) modules, $N bytes unpacked)"
