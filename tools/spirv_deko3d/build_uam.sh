#!/bin/sh
# Builds uam, devkitPro's shader compiler for deko3d, which the deko3d
# renderer's shaders are made with
# (rhi/shaders_deko3d/rebuild_shaders_deko3d.sh). Build tool only: nothing
# of it goes into the core.
#   One line of it is corrected. For the last instruction of a block, uam
# asks which barriers the next block's first instruction waits on, to give
# the barrier the extra cycle it needs, before it has written that: it
# reads memory it never set, and the stall count depends on what was there
# (seen: one shader of ours differed by it between two builds of uam, and
# devkitPro's 1.1.0 does it too). Every block but the first waits on all
# barriers, so that is what is put there.
#   Another uam, UAM=<path> for the rebuild script, may so make files that
# differ in such a count.
#   sh tools/spirv_deko3d/build_uam.sh [dir]     prints the uam path
# JOBS=<n> limits the build to n jobs.
# Needs git, meson, ninja, python3 with mako and distutils (setuptools),
# bison and flex.
set -e
DIR="${1:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-uam}"
REV=5a5afc2bae8b55409ab36ba45be63fcb73f68993
BIN="$DIR/build/uam"
if [ -x "$BIN" ] && [ "$(cat "$DIR/.rev" 2>/dev/null)" = "$REV fixed" ]; then
   echo "$BIN"
   exit 0
fi
rm -rf "$DIR"
mkdir -p "$DIR"
git -C "$DIR" init -q src
git -C "$DIR/src" fetch -q --depth 1 https://github.com/devkitPro/uam "$REV" >&2
git -C "$DIR/src" checkout -q FETCH_HEAD
F="$DIR/src/mesa-imported/codegen/nv50_ir_emit_gm107.cpp"
sed -i 's/^   setDelay(insn, bbDelay, next);$/   if (next) next->sched |= 0x01f800;\n&/' "$F"
if [ "$(grep -c 'next->sched |= 0x01f800;' "$F")" != 1 ]; then
   echo "build_uam.sh: the line to correct is not there" >&2
   exit 1
fi
meson setup "$DIR/build" "$DIR/src" >&2
ninja -C "$DIR/build" ${JOBS:+-j$JOBS} uam >&2
echo "$REV fixed" > "$DIR/.rev"
echo "$BIN"
