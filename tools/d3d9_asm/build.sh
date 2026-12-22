#!/bin/sh
# rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc from the assembly in
# rhi/shaders_d3d9 (shaders.txt lists what is made of which file).
#   sh tools/d3d9_asm/build.sh [OUT.inc]
set -e
cd "$(dirname "$0")/../.."
OUT="${1:-rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O1 -o "$T/d3d9_asm" tools/d3d9_asm/d3d9_asm.c
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT" ;; esac
cd rhi/shaders_d3d9
"$T/d3d9_asm" "$OUT" $(grep -v '^#' shaders.txt)
