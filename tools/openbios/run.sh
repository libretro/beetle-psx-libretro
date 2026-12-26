#!/bin/sh
# OpenBIOS lane: the image matches the header built from it and the SHA-256
# in deps/openbios/README.md; then the built-in OpenBIOS boots a disc and a
# side-loaded EXE with Skip BIOS off and on (openbios_boot_test.c), and
# Skip BIOS reaches the disc's program sooner than the full boot does.
#
# usage: tools/openbios/run.sh [core]
#   core defaults to the core in the tree root (MSYS2: the .dll)
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/openbios/openbios_boot_test.exe
      LIBS=""
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/openbios/openbios_boot_test
      LIBS="-ldl"
      ;;
esac

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# The image and what the tree says of it
sh deps/openbios/convert.sh "$WORK/openbios.bin.h"
cmp -s "$WORK/openbios.bin.h" deps/openbios/openbios.bin.h \
   || { echo "FAIL openbios.bin.h is not convert.sh's output for openbios.bin"; exit 1; }
sum="$(sha256sum deps/openbios/openbios.bin | cut -d' ' -f1)"
grep -q "$sum" deps/openbios/README.md \
   || { echo "FAIL README.md does not give openbios.bin's SHA-256 ($sum)"; exit 1; }
echo "ok   openbios image: header and README match ($sum)"

# Undoing the README's two patches gives the upstream image back
cp deps/openbios/openbios.bin "$WORK/upstream.bin"
dd if=/dev/zero of="$WORK/upstream.bin" bs=1 seek=393216 count=48 conv=notrunc 2>/dev/null
printf '\132\014\360\017' | dd of="$WORK/upstream.bin" bs=1 seek=32516 conv=notrunc 2>/dev/null
dd if=/dev/zero of="$WORK/upstream.bin" bs=1 seek=150516 count=4 conv=notrunc 2>/dev/null
up="$(sha256sum "$WORK/upstream.bin" | cut -d' ' -f1)"
grep -q "Upstream \`openbios.bin\` SHA-256: \`$up\`" deps/openbios/README.md \
   || { echo "FAIL openbios image: undoing the patches gives $up, not the upstream image"; exit 1; }
echo "ok   openbios image: the README's patches are the only change from upstream"
rm -f "$WORK"/*

[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -Ilibretro-common/include \
   -o "$HOST" tools/openbios/openbios_boot_test.c $LIBS
HOST="$(pwd)/$HOST"

fail=0
for content in cd exe; do
   for skip in noskip skip; do
      (cd "$WORK" && $RUN "$HOST" "$CORE" $content $skip) \
         > "$WORK/$content.$skip.log" || fail=1
      cat "$WORK/$content.$skip.log"
   done
done
full="$(sed -n 's/.*from frame \([0-9]*\).*/\1/p' "$WORK/cd.noskip.log")"
fast="$(sed -n 's/.*from frame \([0-9]*\).*/\1/p' "$WORK/cd.skip.log")"
if [ -n "$full" ] && [ -n "$fast" ]; then
   if [ "$fast" -lt "$full" ]; then
      echo "ok   openbios Skip BIOS: frame $fast, full boot frame $full"
   else
      echo "FAIL openbios Skip BIOS: frame $fast, no sooner than full boot's $full"
      fail=1
   fi
fi
rm -f "$HOST"
exit $fail
