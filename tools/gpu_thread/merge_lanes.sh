#!/bin/sh
# Band lanes' texture cache merge: a draw under the texture page while
# the cache holds lines of it merges the lanes' caches into the one
# drawing in order would hold, and what is drawn after reads stale lines
# from it (gen_merge_exe.py). Triangle halves drawn bottom-up must not
# change which lane read a line last: the pictures with 2, 3 and 4 lanes
# match the GPU thread off, at 1x and 4x.
#
# usage: sh tools/gpu_thread/merge_lanes.sh [core.so]   (a HAVE_HW=1 build)
set -eu
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
mkdir "$OUT/system" "$OUT/save"
head -c 524288 /dev/zero > "$OUT/system/scph5501.bin"
make -s -C tools/glhost glhost
python3 tools/gpu_thread/gen_merge_exe.py "$OUT/merge.exe"

run()
{
   # $1 name, $2 scale, $3 gpu thread
   GLHOST_SYSTEM_DIR="$OUT/system" GLHOST_SAVE_DIR="$OUT/save" GLHOST_FRAMEHASH=1 \
   GLHOST_VARS="beetle_psx_hw_renderer=software;beetle_psx_hw_internal_resolution=$2;beetle_psx_hw_gpu_thread=$3" \
      tools/glhost/glhost "$CORE" "$OUT/merge.exe" - 30 "$OUT/$1" > "$OUT/$1.log" 2>&1
   grep -E 'frame [0-9]+ hash [0-9a-f]+$' "$OUT/$1.log" > "$OUT/$1.hash"
   test "$(wc -l < "$OUT/$1.hash")" -eq 30
}

fail=0
for scale in 1x 4x; do
   run inline_$scale $scale disabled
   for lanes in 2 3 4; do
      run lanes_${scale}_$lanes $scale $lanes
      if cmp -s "$OUT/inline_$scale.hash" "$OUT/lanes_${scale}_$lanes.hash"; then
         echo "$scale, $lanes lanes: same picture"
      else
         echo "$scale, $lanes lanes: a different picture" >&2
         fail=1
      fi
   done
done
[ "$fail" = 0 ] && echo "merge_lanes: ok" || { echo "merge_lanes: FAILED" >&2; exit 1; }
