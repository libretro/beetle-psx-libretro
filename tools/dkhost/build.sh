#!/bin/sh
# What core.sh and nullgpu.sh run on, made in a directory of its own:
#   sh tools/dkhost/build.sh <dir>
# <dir>/deko3d     deko3d's sources at a fixed commit (zlib licence), for
#                  its header and, in nullgpu.sh, the library itself
# <dir>/shaders    the GLSL and DKSH the prebuilt pack was made from
# <dir>/core       the core built with HAVE_DEKO3D=1 against the model
# <dir>/libdkmodel.so, <dir>/dkhost
# DKHOST_SWITCH2=1 makes the layer as the Switch 2 has it (RHI_DRAKO3D),
# with uam2's shaders (UAM2=<path>). drako3d's header is deko3d's but for its
# clock, so that one does for both.
# DKHOST_DEKO3D=<dir> uses deko3d's sources found there. Needs git, a C
# compiler, make, EGL and OpenGL (Mesa's llvmpipe will do) and what
# rhi/shaders_deko3d/rebuild_shaders_deko3d.sh needs.
set -e
cd "$(dirname "$0")/../.."
D="$1"
[ -n "$D" ] || { echo "usage: build.sh <dir>"; exit 1; }
mkdir -p "$D"
D="$(cd "$D" && pwd)"
CC="${CC:-cc}"
REV=373bfd43d8b2d805fa2eb7d406dbb823032df958
if [ -n "$DKHOST_DEKO3D" ]; then
   rm -f "$D/deko3d"
   ln -s "$DKHOST_DEKO3D" "$D/deko3d"
elif [ ! -f "$D/deko3d/include/deko3d.h" ]; then
   git init -q "$D/deko3d"
   git -C "$D/deko3d" fetch -q --depth 1 https://github.com/devkitPro/deko3d "$REV"
   git -C "$D/deko3d" checkout -q FETCH_HEAD
fi
# (the shaders again when their pack is another)
DEFS=
PACK=deko3d
KEPT="$D/shaders"
if [ "${DKHOST_SWITCH2:-0}" = 1 ]; then
   DEFS=-DRHI_DRAKO3D
   PACK=drako3d
   KEPT="$D/shaders/switch2"
fi
echo "$KEPT" > "$D/shaders.path"
SUM="$PACK $(cksum < rhi/shaders_deko3d/prebuilt/${PACK}_pack.inc)"
if [ "$(cat "$D/shaders/.pack" 2>/dev/null)" != "$SUM" ]; then
   rm -rf "$D/shaders"
   mkdir -p "$D/shaders" "$D/shaders/out"
   DEKO3D_OUT="$D/shaders/out" DEKO3D_WORK="$D/shaders" sh rhi/shaders_deko3d/rebuild_shaders_deko3d.sh
   echo "$SUM" > "$D/shaders/.pack"
fi
"$CC" -std=gnu99 -O1 -g -Wall -Wextra -fPIC -shared $DEFS -I"$D/deko3d/include" \
   tools/dkhost/dk_model.c -o "$D/libdkmodel.so" -lEGL -lGL
"$CC" -std=gnu99 -O1 -g -Wall -Wextra $DEFS -Ilibretro-common/include -I"$D/deko3d/include" \
   tools/dkhost/dkhost.c -o "$D/dkhost" -L"$D" -ldkmodel -Wl,-rpath,"$D" -ldl
# The core, out of tree: its objects have the usual build's names. (The
# library goes in by the variable the Makefile links OpenGL by, which this
# build has none of.)
mkdir -p "$D/core"
git ls-files -co --exclude-standard -z | xargs -0 cp -u --parents -t "$D/core"
make -s -C "$D/core" HAVE_HW=1 HAVE_DEKO3D=1 -j"$(nproc)" \
   EXTRA_FLAGS="$DEFS -I$D/deko3d/include" GL_LIB="-L$D -ldkmodel" > "$D/build.log" 2>&1 ||
   { grep -n "error" "$D/build.log" | head -20; echo "the core did not build with HAVE_DEKO3D=1"; exit 1; }
