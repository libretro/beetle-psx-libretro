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
for pinned in disabled:1408283271 run_interpreter:212053138 execute:212053138; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/wait.exe" 600 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[wait] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[wait] cpu $cpu: FAIL" >&2
      fail=1
   fi
done

# On the controllers' port, whose own time a CPU clock scales
python3 tools/lightrec/gen_wait_exe.py "$WORK/port.exe" port
for pinned in 100%:3829143029 130%:1893631086 750%:2179413625; do
   for cpu in run_interpreter execute; do
      if LRHOST_VARS="beetle_psx_cpu_freq_scale=${pinned%%:*}" \
         timeout 120 "$WORK/host" "$CORE" "$WORK/port.exe" 600 "$cpu" "" \
         "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
         echo "[wait] port, CPU clock ${pinned%%:*}, cpu $cpu: OK"
      else
         grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
         echo "[wait] port, CPU clock ${pinned%%:*}, cpu $cpu: FAIL" >&2
         fail=1
      fi
   done
done
exit $fail
