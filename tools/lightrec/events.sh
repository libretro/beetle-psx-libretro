#!/bin/sh
# Interrupts come at their own time, to the turn of a loop, though the
# processor does not stop for the events before them: see gen_events_exe.py.
# The sums are the ones of a processor that stops for every event. They
# change only with what an instruction or a device costs.
#
# usage: tools/lightrec/events.sh [core]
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
python3 tools/lightrec/gen_events_exe.py "$WORK/events.exe"

fail=0
for pinned in disabled:759652958 run_interpreter:870370420 execute:870370420; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/events.exe" 300 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[events] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[events] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
