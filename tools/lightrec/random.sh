#!/bin/sh
# Random programs give the same in lightrec's interpreter and in its compiled
# code as in Beetle's interpreter: see gen_random_exe.py.
#
# usage: tools/lightrec/random.sh [core] [first seed] [seeds]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
FIRST="${2:-1}"
SEEDS="${3:-6}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

run() # cpu check
{
   LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$1;beetle_psx_hw_skip_bios=enabled" \
      "$WORK/host" "$CORE" "$WORK/random.exe" 120 "$1" "" "$2" > "$WORK/log" 2>&1
}

fail=0
seed="$FIRST"
while [ "$seed" -lt $((FIRST + SEEDS)) ]; do
   python3 tools/lightrec/gen_random_exe.py "$WORK/random.exe" "$seed"
   run disabled nosum || { tail -3 "$WORK/log" >&2; exit 1; }
   sum="$(sed -n 's/.*\[lrhost\] mode.* sum=\([0-9]*\) .*/\1/p' "$WORK/log")"
   for cpu in run_interpreter execute; do
      if run $cpu "sum=$sum"; then
         echo "[random] seed $seed cpu $cpu: OK"
      else
         grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
         echo "[random] seed $seed cpu $cpu: FAIL" >&2
         fail=1
      fi
   done
   seed=$((seed + 1))
done
exit $fail
