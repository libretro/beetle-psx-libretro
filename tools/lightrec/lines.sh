#!/bin/sh
# The display's lines are seen at their own time, to the turn of a loop, though
# the processor does not stop where a line ends that it sees nothing of: see
# gen_lines_exe.py. The sums are the ones of a processor that stops at each.
# They change only with what an instruction or a device costs.
#
# "irq" has the interrupts taken by a handler, the others only looked for.
#
# usage: tools/lightrec/lines.sh [core]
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
python3 tools/lightrec/gen_lines_exe.py "$WORK/lines.exe"
python3 tools/lightrec/gen_lines_exe.py "$WORK/irq.exe" irq

fail=0
for pinned in lines:disabled:2064049652 lines:run_interpreter:1220410525 \
      lines:execute:1220410525 irq:disabled:631747266 \
      irq:run_interpreter:4144077935 irq:execute:4144077935; do
   exe="${pinned%%:*}"
   cpu="${pinned#*:}"
   cpu="${cpu%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$exe.exe" 900 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[lines] $exe, cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[lines] $exe, cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
