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
for pinned in disabled:100%:3294691100 \
      run_interpreter:100%:3264762638 \
      execute:100%:3264762638 \
      disabled:130%:961316990 \
      run_interpreter:130%:3624375287 \
      execute:130%:3624375287 \
      disabled:300%:3735469907 \
      run_interpreter:300%:2149241925 \
      execute:300%:2149241925 \
      disabled:750%:3626389522 \
      run_interpreter:750%:4027526648 \
      execute:750%:4027526648; do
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
