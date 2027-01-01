#!/bin/sh
# What follows a load, or a move from a coprocessor, in a branch's delay slot:
# gen_slot_exe.py's sum in lightrec's interpreter and its compiled code is
# the one Beetle's interpreter has. The compiled code runs a few times: a
# value left over from elsewhere is another one each time.
#
# usage: tools/lightrec/slot.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/lightrec/gen_slot_exe.py "$WORK/slot.exe"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

run() {
   LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$1;beetle_psx_hw_skip_bios=enabled;beetle_psx_hw_renderer=software;beetle_psx_hw_pgxp_mode=$2" \
      "$WORK/host" "$CORE" "$WORK/slot.exe" 90 $1 "" nosum 2>&1 |
      sed -n 's/.* sum=\([0-9]*\).*/\1/p'
}

want="$(run disabled disabled)"
[ -n "$want" ] && [ "$want" != 0 ] || { echo "[slot] FAIL: no sum" >&2; exit 1; }

fail=0
for cpu in run_interpreter execute; do
   for pgxp in disabled "memory only" "memory + CPU"; do
      ok=1
      for n in 1 2 3 4; do
         [ "$(run $cpu "$pgxp")" = "$want" ] || ok=0
      done
      if [ $ok = 1 ]; then
         echo "[slot] cpu $cpu, PGXP $pgxp: OK"
      else
         echo "[slot] cpu $cpu, PGXP $pgxp: FAIL" >&2
         fail=1
      fi
   done
done
exit $fail
