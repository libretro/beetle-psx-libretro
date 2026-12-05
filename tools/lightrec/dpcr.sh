#!/bin/sh
# DMA channels with their DPCR enable bit off: gen_dpcr_exe.py (ps1-tests
# dma/dpcr and dma/otc-test) checks itself, in Beetle's interpreter and
# in lightrec.
#
# usage: tools/lightrec/dpcr.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/lightrec/gen_dpcr_exe.py "$WORK/dpcr.exe"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

fail=0
for cpu in disabled execute; do
   if "$WORK/host" "$CORE" "$WORK/dpcr.exe" 60 $cpu "" selfcheck \
      > "$WORK/log" 2>&1; then
      echo "[dpcr] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[dpcr] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
