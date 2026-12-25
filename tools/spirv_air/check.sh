#!/bin/sh
# CI: the Metal shaders are current. By their stamp (tools/spirv_air/
# stamp.sh): a Vulkan shader or the translator changed without rebuilding
# these fails. With OPT=<opt of LLVM 3.5> they are also made again
# (rhi/shaders_metal/rebuild_shaders_metal.sh) and compared, the pack
# unpacked, as another zstd may write another frame of the same bytes.
# spirv-opt of another version than the one they were made with may write
# other code: SPIRV_OPT_ANY=1 lets the comparison off, not the build.
#   sh tools/spirv_air/check.sh
set -e
cd "$(dirname "$0")/../.."
P=rhi/shaders_metal/prebuilt
if [ "$(tail -n 1 "$P/metal_shaders.h")" != "$(sh tools/spirv_air/stamp.sh)" ]; then
   echo "rhi/shaders_metal/prebuilt is stale: run sh rhi/shaders_metal/rebuild_shaders_metal.sh"
   exit 1
fi
N="$(sed -n 's/^#define RHI_METAL_PACK_BYTES \([0-9]*\)u$/\1/p' "$P/metal_shaders.h")"
if [ -n "$OPT" ]; then
   T="$(mktemp -d)"
   trap 'rm -rf "$T"' EXIT
   METAL_OUT="$T/out" METAL_WORK="$T/work" sh rhi/shaders_metal/rebuild_shaders_metal.sh
   "$T/work/air_pack" unpack "$P/metal_pack.inc" "$N" "$T/was.bin"
   if [ -z "$SPIRV_OPT_ANY" ] && { ! cmp -s "$T/out/metal_shaders.h" "$P/metal_shaders.h" ||
         ! cmp -s "$T/work/pack.bin" "$T/was.bin"; }; then
      echo "rhi/shaders_metal/prebuilt is not what the tools make now"
      exit 1
   fi
fi
echo "Metal shaders: current ($(grep -c '^   {' "$P/metal_shaders.h") modules, $N bytes unpacked)"
