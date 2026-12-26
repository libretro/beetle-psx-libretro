#!/bin/sh
# A loop that only waits ends at the very turn it would have, though compiled
# code passes most of its turns: see gen_wait_exe.py. The sums are the ones of
# processors that run every turn. They change only with what an instruction or
# a device costs.
#
# usage: tools/lightrec/wait.sh [core]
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
python3 tools/lightrec/gen_wait_exe.py "$WORK/wait.exe"

fail=0
for pinned in disabled:3819838403 run_interpreter:3275149308 execute:3275149308; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/wait.exe" 300 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[wait] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[wait] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
