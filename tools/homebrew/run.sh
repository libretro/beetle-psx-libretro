#!/bin/sh
# Homebrew lane (see homebrew_test.c): small programs that rely on what a
# real console does where games seldom go.
#
# usage: tools/homebrew/run.sh [core]
#   core defaults to the core in the tree root
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/homebrew/homebrew_test.exe
      LIBS="-lm"
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/homebrew/homebrew_test
      LIBS="-ldl -lm"
      ;;
esac
[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -Ilibretro-common/include \
   -o "$HOST" tools/homebrew/homebrew_test.c $LIBS
HOST="$(pwd)/$HOST"

fail=0
for name in fifo vblank last last-field last-pal pal mdec dots skip timer2 timer0 registers stack stack-offset; do
   (cd "$WORK" && $RUN "$HOST" "$CORE" $name) || fail=1
done
rm -f "$HOST"
exit $fail
