#!/bin/sh
# Builds Mesa's spirv2dxil, the SPIR-V to DXIL translator the D3D12
# renderer's shaders are made with (rhi/shaders_d3d/rebuild_shaders_d3d.sh).
# Build tool only: nothing of Mesa goes into the core.
#
# Mesa is cloned at a fixed commit and mesa_spirv2dxil.patch applied: it
# lets -Dspirv-to-dxil=true build NIR on its own and gives spirv2dxil a
# --yflip option (Vulkan clip space Y points down, D3D's up).
#   sh tools/spirv_d3d/build_mesa.sh [dir]     prints the spirv2dxil path
# Needs git, meson >= 1.7, ninja, python3 with mako and pyyaml, bison,
# flex and SPIRV-Tools.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
DIR="${1:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-mesa}"
REV=103bc1356299e752dadf467029ee105ec2b62ab7
# (the commit and the patch: a build from before either changed is made again)
STAMP="$REV $(cksum < "$HERE/mesa_spirv2dxil.patch")"
BIN="$DIR/build/src/microsoft/spirv_to_dxil/spirv2dxil"
if [ -x "$BIN" ] && [ "$(cat "$DIR/.rev" 2>/dev/null)" = "$STAMP" ]; then
   echo "$BIN"
   exit 0
fi
rm -rf "$DIR"
mkdir -p "$DIR"
git -C "$DIR" init -q src
git -C "$DIR/src" fetch -q --depth 1 https://gitlab.freedesktop.org/mesa/mesa.git "$REV" >&2
git -C "$DIR/src" checkout -q FETCH_HEAD
git -C "$DIR/src" apply "$HERE/mesa_spirv2dxil.patch"
meson setup "$DIR/build" "$DIR/src" -Dbuildtype=release -Dspirv-to-dxil=true \
   -Dgallium-drivers= -Dvulkan-drivers= -Dplatforms= -Dglx=disabled \
   -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dopengl=false \
   -Dgles1=disabled -Dgles2=disabled -Dzstd=disabled -Dvalgrind=disabled \
   -Dlibunwind=disabled -Dexpat=disabled >&2
ninja -C "$DIR/build" src/microsoft/spirv_to_dxil/spirv2dxil >&2
echo "$STAMP" > "$DIR/.rev"
echo "$BIN"
