#!/bin/sh
# Software renderer lane: the pictures of gpu_bench.c's load at 1x and 4x,
# with the GPU thread off and on, must hash as below. A change meant to
# keep the renderer's output (a refactor, a size cut) keeps them; one meant
# to change it updates them. The ms per frame it prints are for comparing
# builds by hand on one machine, not checked here.
#
# usage: tools/gpu_bench/run.sh [core]
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/gpu_bench/gpu_bench.exe
      LIBS=""
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/gpu_bench/gpu_bench
      LIBS="-ldl"
      ;;
esac
[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

$CC -std=c89 -pedantic -Wall -Wno-long-long -O2 -Ilibretro-common/include \
   -o "$HOST" tools/gpu_bench/gpu_bench.c $LIBS
HOST="$(pwd)/$HOST"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

fail=0
check()
{
   out="$(cd "$WORK" && ${RUN:-} "$HOST" "$CORE" "$1" "$2" 1)"
   echo "$out"
   case "$out" in
      *"pictures $3"*) ;;
      *) echo "FAIL gpu_bench $1 $2: pictures should hash $3"; fail=1 ;;
   esac
}
check "1x(native)" disabled 275A430D
check "1x(native)" enabled  275A430D
check 4x           disabled EA6B7785
check 4x           enabled  EA6B7785
rm -f "$HOST"
exit $fail
