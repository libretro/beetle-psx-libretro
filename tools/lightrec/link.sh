#!/bin/sh
# Code that is written over is not run once more by a block that jumps there
# directly, and stores beside code leave it: see gen_link_exe.py. The sum is
# the same for every processor.
#
# usage: tools/lightrec/link.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl
python3 tools/lightrec/gen_link_exe.py "$WORK/link.exe"

fail=0
for pinned in disabled:2636323035 run_interpreter:2636323035 execute:2636323035; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/link.exe" 900 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[link] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[link] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
