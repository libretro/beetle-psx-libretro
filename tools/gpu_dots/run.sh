#!/bin/sh
# The dots in a line's clocks against the division (see gpu_dots_test.c).
# Needs no core.
#
# usage: tools/gpu_dots/run.sh
set -e
cd "$(dirname "$0")/../.."
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
${CC:-cc} -std=c89 -Wall -O2 -Ilibretro-common/include -o "$WORK/test" \
   tools/gpu_dots/gpu_dots_test.c
"$WORK/test"
