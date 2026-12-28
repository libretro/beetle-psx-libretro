#!/bin/sh
# A jump to an address between two words, and an instruction in a delay slot
# that traps, are the same exception on every processor, and its handler finds
# every register as the program left it: see gen_traps_exe.py.
#
# usage: tools/lightrec/traps.sh [core]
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
python3 tools/lightrec/gen_traps_exe.py "$WORK/traps.exe"

fail=0
for pinned in disabled:394520991 run_interpreter:394520991 execute:394520991; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/traps.exe" 700 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1 \
      && ! grep -q "Segfault" "$WORK/log"; then
      echo "[traps] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[traps] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
