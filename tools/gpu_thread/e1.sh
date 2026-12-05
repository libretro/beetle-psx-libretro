#!/bin/sh
# GPUSTAT's draw mode bits after GP0(E1h) and textured polygons with
# "allow texture disable" (GP1 09h) on and off: gen_e1_exe.py, ps1-tests
# gpu/gp0-e1 and a polygon's texpage through the same gate, checked by
# the program itself. Both CPU paths, the GPU thread off, on and in
# bands: GPUSTAT is read on the emulation thread's side.
#
# usage: tools/gpu_thread/e1.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/gpu_thread/gen_e1_exe.py "$WORK/e1.exe"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl

fail=0
for cpu in disabled execute; do
   for thread in disabled enabled 4; do
      if LRHOST_VARS="beetle_psx_gpu_thread=$thread" \
         "$WORK/host" "$CORE" "$WORK/e1.exe" 60 $cpu "" selfcheck \
         > "$WORK/log" 2>&1; then
         echo "[e1] cpu $cpu, gpu thread $thread: OK"
      else
         grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
         echo "[e1] cpu $cpu, gpu thread $thread: FAIL" >&2
         fail=1
      fi
   done
done
exit $fail
