#!/bin/sh
# Interrupts that are waiting are taken as the processor can go on:
# gen_irq_exe.py checks itself, in Beetle's interpreter and in lightrec's
# and its compiled code.
#
# usage: tools/lightrec/irq.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/lightrec/gen_irq_exe.py "$WORK/irq.exe"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

fail=0
for cpu in disabled run_interpreter execute; do
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      "$WORK/host" "$CORE" "$WORK/irq.exe" 60 $cpu "" selfcheck \
      > "$WORK/log" 2>&1; then
      echo "[irq] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[irq] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
