#!/bin/sh
# Runs linktest.exe on two consoles joined by the link cable in RetroArch's
# link harness (samples/link/harness), six times as its "make proof" does:
# the bytes each console takes, a pulled and replugged cable, a reset, and
# a save taken while bytes are on the wire, loaded in a new process and in
# the running session. Needs a RetroArch checkout, a BIOS folder (the
# harness's system folder; scph1001.bin or scph5501.bin) and the core:
#
#   tools/link_sio/run.sh /abs/RetroArch /abs/bios /abs/mednafen_psx_hw_libretro.so
#
# The scenario sets the hardware build's options (beetle_psx_hw_*): the
# software-only build declares none of them, so it needs them taken out.
set -e
RA=$1
BIOS=$2
CORE=$3
if [ -z "$RA" ] || [ -z "$BIOS" ] || [ -z "$CORE" ]; then
   echo "usage: $0 RETROARCH_DIR BIOS_DIR CORE" >&2
   exit 2
fi
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
"$HERE/build.sh" "$OUT/linktest.exe"
make -C "$RA/samples/link/harness" proof PROOF="$HERE/linktest.scn" \
   BUILD_DIR="$OUT/harness" \
   BIND="beetle=$CORE linktest=$OUT/linktest.exe sys=$BIOS"
