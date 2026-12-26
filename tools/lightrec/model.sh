#!/bin/sh
# Opcodes at random against a model of the processor (gen_model_exe.py), in
# Beetle's interpreter and in lightrec's and its compiled code; with
# opcodes that read a register right after a load to it, and without.
#
# usage: tools/lightrec/model.sh [core [first seed [last seed]]]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
FIRST="${2:-1}"
LAST="${3:-$FIRST}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

fail=0
seed=$FIRST
while [ "$seed" -le "$LAST" ]; do
   for early in "" early; do
      python3 tools/lightrec/gen_model_exe.py "$WORK/model.exe" 96 "$seed" $early
      for cpu in disabled run_interpreter execute; do
         if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
            "$WORK/host" "$CORE" "$WORK/model.exe" 60 $cpu "" selfcheck \
            > "$WORK/log" 2>&1; then
            echo "[model] seed $seed $early cpu $cpu: OK"
         else
            grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
            echo "[model] seed $seed $early cpu $cpu: FAIL" >&2
            fail=1
         fi
      done
   done
   seed=$((seed + 1))
done
exit $fail
