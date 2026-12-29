#!/bin/sh
# Random use of the root counters: what is read of them is what it was with
# each counted at every line's ends and between them. See gen_timers_exe.py.
#
# usage: tools/lightrec/timers.sh [core]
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

fail=0
for pinned in "1:disabled:100%:2469914337" \
   "1:disabled:130%:3756745516" \
   "1:run_interpreter:100%:771543548" \
   "1:run_interpreter:130%:3226388150" \
   "1:execute:100%:771543548" \
   "1:execute:130%:3226388150" \
   "2:disabled:100%:1395780787" \
   "2:execute:100%:1851020093" \
   "3:disabled:100%:2658967816" \
   "3:execute:100%:4174152484"; do
   seed="${pinned%%:*}"
   cpu="${pinned#*:}"
   clock="${cpu#*:}"
   cpu="${cpu%%:*}"
   clock="${clock%%:*}"
   python3 tools/lightrec/gen_timers_exe.py "$WORK/timers.exe" "$seed"
   vars=""
   for p in beetle_psx_ beetle_psx_hw_; do
      vars="$vars${p}cpu_dynarec=$cpu;${p}skip_bios=enabled;"
      vars="$vars${p}cpu_freq_scale=$clock;"
   done
   if LRHOST_VARS="$vars" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/timers.exe" 360 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[timers] seed $seed, cpu $cpu at $clock: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[timers] seed $seed, cpu $cpu at $clock: FAIL" >&2
      fail=1
   fi
done
exit $fail
