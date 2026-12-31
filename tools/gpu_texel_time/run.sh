#!/bin/sh
# The texture cache's timing along a triangle's rows against a look at every
# texel (see gpu_texel_time_test.c). Needs no core.
#
# usage: tools/gpu_texel_time/run.sh
set -e
cd "$(dirname "$0")/../.."
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
CC="${CC:-cc}"
run() # flags
{
   $CC -std=c89 -pedantic -Wall -Wno-long-long -O2 "$@" \
      -Ilibretro-common/include -o "$WORK/test" \
      tools/gpu_texel_time/gpu_texel_time_test.c
   ${RUN:-} "$WORK/test"
}
# with the processor's vectors, and without
case "$($CC -dumpmachine)" in
   aarch64*|arm64*) run -DGPU_HAVE_NEON -include arm_neon.h ;;
   *)               run ;;
esac
run -U__SSE2__
