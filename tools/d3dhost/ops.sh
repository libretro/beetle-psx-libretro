#!/bin/sh
# The DXBC translator computes what the SPIR-V computes:
# tools/spirv_d3d/tests/ops.comp (a row of results per operation) runs as
# SPIR-V on Vulkan and, lowered and translated by tools/spirv_d3d, as DXBC
# on D3D11 under wine (see run.sh, which must have run once: it makes the
# prefix), and the two output images are compared (ops_cmp.c).
#   sh tools/d3dhost/ops.sh
# Needs glslangValidator, spirv-opt, a C compiler, libvulkan and run.sh's
# tools.
set -e
cd "$(dirname "$0")/../.."
CACHE="${D3DHOST_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-d3dhost}"
[ -x "$CACHE/wine.sh" ] || sh tools/d3dhost/run.sh
CC="${CC:-cc}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
F="-std=c89 -pedantic -Wall -Wextra -Wno-long-long -Wno-unused-function -O2"
"$CC" $F -o "$T/spv_lower" tools/spirv_d3d/spv_lower.c
"$CC" $F -o "$T/spirv_dxbc" tools/spirv_d3d/spirv_dxbc.c
"$CC" $F -o "$T/ops_cmp" tools/d3dhost/ops_cmp.c
"$CC" -O2 -Iinclude -o "$T/ops_vk" tools/d3dhost/ops_vk.c -l:libvulkan.so.1
x86_64-w64-mingw32-gcc -O2 -Wall tools/d3dhost/ops_d3d11.c -o "$T/ops_d3d11.exe" -ld3d11
glslangValidator -V tools/spirv_d3d/tests/ops.comp -o "$T/ops.spv" >/dev/null
spirv-opt --merge-return --inline-entry-points-exhaustive \
   --eliminate-dead-functions "$T/ops.spv" -o "$T/ops.in.spv"
"$T/spv_lower" "$T/ops.in.spv" "$T/ops.low.spv" "$T/ops.spec"
spirv-opt -O "$T/ops.low.spv" -o "$T/ops.opt.spv"
"$T/spirv_dxbc" "$T/ops.opt.spv" "$T/ops.dxbc"
"$T/ops_vk" "$T/ops.spv" "$T/ref.raw"
(cd "$T" && xvfb-run -a "$CACHE/wine.sh" ./ops_d3d11.exe ops.dxbc d3d.raw 2>/dev/null) ||
   { echo "ops_d3d11 failed"; exit 1; }
"$T/ops_cmp" "$T/ref.raw" "$T/d3d.raw"
