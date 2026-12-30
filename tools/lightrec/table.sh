#!/bin/sh
# Ordering tables that DMA clears and lists of mostly empty packets that it
# sends take their time, and leave RAM and the channel, as word by word: see
# gen_table_exe.py. The sums change only with what an instruction or a device
# costs.
#
# usage: tools/lightrec/table.sh [core]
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
python3 tools/lightrec/gen_table_exe.py "$WORK/table.exe"

fail=0
for pinned in disabled:100%:1918082614 run_interpreter:100%:3423306306 \
      execute:100%:3423306306 disabled:300%:2975374743 \
      run_interpreter:300%:3158561938 execute:300%:3158561938; do
   cpu="${pinned%%:*}"
   clock="${pinned#*:}"
   clock="${clock%%:*}"
   if LRHOST_VARS="beetle_psx_cpu_freq_scale=$clock" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/table.exe" 900 "$cpu" "" \
      "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
      echo "[table] cpu $cpu, clock $clock: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[table] cpu $cpu, clock $clock: FAIL" >&2
      fail=1
   fi
done
exit $fail
