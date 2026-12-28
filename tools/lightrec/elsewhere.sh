#!/bin/sh
# A jump to where there is no memory, and an instruction that is none, are an
# exception on every processor, with the same cause and address, and the
# dynarec goes on after it: see gen_elsewhere_exe.py.
#
# usage: tools/lightrec/elsewhere.sh [core]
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
python3 tools/lightrec/gen_elsewhere_exe.py "$WORK/elsewhere.exe"

fail=0
for pinned in disabled:2009061667 run_interpreter:2009061667 execute:2009061667; do
   cpu="${pinned%%:*}"
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/elsewhere.exe" 700 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1 \
      && ! grep -q "Segfault" "$WORK/log"; then
      echo "[elsewhere] cpu $cpu: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[elsewhere] cpu $cpu: FAIL" >&2
      fail=1
   fi
done
exit $fail
