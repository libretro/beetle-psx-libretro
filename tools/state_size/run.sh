#!/bin/sh
# State size lane: the size the core gives a frontend for its savestates
# holds every state a game comes to, and is little more than that (see
# state_size_test.c). Runs against an already built software core.
#
# usage: tools/state_size/run.sh [core]
#   core defaults to the core in the tree root (MSYS2: the .dll)
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/state_size/state_size_test.exe
      LIBS=""
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/state_size/state_size_test
      LIBS="-ldl"
      ;;
esac

[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -Ilibretro-common/include \
   -o "$HOST" tools/state_size/state_size_test.c $LIBS

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
HOST="$(pwd)/$HOST"

PROBE="$WORK/gpu_thread_test"
$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -Ilibretro-common/include \
   -o "$PROBE" tools/gpu_thread/gpu_thread_test.c $LIBS

fail=0
cd "$WORK"
"$PROBE" probe
for ram in "" ram8; do
   "$HOST" "$CORE" gpu_thread_probe.exe $ram || fail=1
done
rm -f "$HOST"
exit $fail
