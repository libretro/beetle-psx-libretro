#!/bin/sh
# The emulation thread wakes a parked GPU thread once per GPU_RING_WAKE
# words and where it must, not once per published batch: a wake is a
# system call on the emulation thread. Counts the futex wakes of a run
# with strace and fails above the limit per frame (a wake per batch
# makes about twice as many).
#
# usage: tools/gpu_thread/wakes.sh [core]   (Linux, needs strace)
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/gpu_thread_wakes
FRAMES=120
mkdir -p "$OUT" /tmp/lrhost_sys
[ -f /tmp/lrhost_sys/scph5501.bin ] || head -c 524288 /dev/zero > /tmp/lrhost_sys/scph5501.bin
cc -O2 -Ilibretro-common/include -o "$OUT/host" tools/lightrec/lightrec_host.c -ldl
python3 tools/glhost/gen_sw_vram_exe.py "$OUT/uploads.exe"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/draws.exe" additive drawarea feedback

fail=0
check()
{
   # $1 scene, $2 most wakes per frame
   LRHOST_VARS="beetle_psx_gpu_thread=1" strace -f -e trace=futex -o "$OUT/$1.trace" \
      "$OUT/host" "$CORE" "$OUT/$1.exe" $FRAMES execute "" nosum > "$OUT/$1.log" 2>&1 || true
   # (these programs keep no result for the host to check: only the run counts)
   grep -q "frames=$FRAMES" "$OUT/$1.log" || { cat "$OUT/$1.log"; exit 1; }
   n=$(grep -c FUTEX_WAKE "$OUT/$1.trace" || true)
   echo "$1: $n futex wakes in $FRAMES frames (at most $(($2 * FRAMES)))"
   [ "$n" -le $(($2 * FRAMES)) ] || fail=1
}
check uploads 30
check draws 12
rm -rf "$OUT"
[ "$fail" = 0 ] && echo "gpu_thread wakes: ok" || { echo "gpu_thread wakes: FAILED" >&2; exit 1; }
