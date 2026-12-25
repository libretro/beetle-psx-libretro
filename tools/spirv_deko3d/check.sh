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
current() { # current <name> <work dir>
   N="$(sed -n 's/^#define RHI_DEKO3D_PACK_BYTES \([0-9]*\)u$/\1/p' "$P/$1_shaders.h")"
   "$T/work/deko3d_pack" unpack "$P/$1_pack.inc" "$N" "$T/was.bin"
   if ! cmp -s "$T/out/$1_shaders.h" "$P/$1_shaders.h" || ! cmp -s "$2/pack.bin" "$T/was.bin"; then
      echo "rhi/shaders_deko3d/prebuilt is stale ($1): run sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh"
      exit 1
   fi
   echo "$1 shaders: current ($(grep -c '^   {' "$P/$1_shaders.h") modules, $N bytes unpacked)"
}
current deko3d "$T/work"
# (where there is no uam2 the script has compared the GLSL's checksum)
[ ! -f "$T/out/drako3d_shaders.h" ] || current drako3d "$T/work/switch2"
