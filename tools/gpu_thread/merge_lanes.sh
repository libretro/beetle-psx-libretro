#!/bin/sh
# Band lanes' texture cache merge: a draw under the texture page while
# the cache holds lines of it merges the lanes' caches into the one
# drawing in order would hold, and what is drawn after reads stale lines
# from it (gen_merge_exe.py). Triangle halves drawn bottom-up must not
# change which lane read a line last: the pictures with 2, 3 and 4 lanes
# match the GPU thread off, at 1x and 4x. Then with a savestate saved and
# loaded every frame, and with managed rollback: the lanes restart from a
# cache that may hold stale lines, and must not draw bands from it.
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
   # $1 name, $2 scale, $3 gpu thread, then extra environment
   name=$1 scale=$2 gt=$3
   shift 3
   env "$@" GLHOST_SYSTEM_DIR="$OUT/system" GLHOST_SAVE_DIR="$OUT/save" GLHOST_FRAMEHASH=1 \
   GLHOST_VARS="beetle_psx_hw_renderer=software;beetle_psx_hw_internal_resolution=$scale;beetle_psx_hw_gpu_thread=$gt" \
      tools/glhost/glhost "$CORE" "$OUT/merge.exe" - 60 "$OUT/$name" > "$OUT/$name.log" 2>&1
   grep -E 'frame [0-9]+ hash [0-9a-f]+$' "$OUT/$name.log" > "$OUT/$name.hash"
   test "$(wc -l < "$OUT/$name.hash")" -eq 60
}

fail=0
same()
{
   if cmp -s "$OUT/$1.hash" "$OUT/$2.hash"; then
      echo "$3: same picture"
   else
      echo "$3: a different picture" >&2
      fail=1
   fi
}
for scale in 1x 4x; do
   run inline_$scale $scale disabled
   run inline_states_$scale $scale disabled GLHOST_PREEMPT=1
   for lanes in 2 3 4 8; do
      run lanes_${scale}_$lanes $scale $lanes
      same inline_$scale lanes_${scale}_$lanes "$scale, $lanes lanes"
      run states_${scale}_$lanes $scale $lanes GLHOST_PREEMPT=1
      same inline_states_$scale states_${scale}_$lanes "$scale, $lanes lanes, a state saved and loaded every frame"
      run managed_${scale}_$lanes $scale $lanes GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
      same inline_$scale managed_${scale}_$lanes "$scale, $lanes lanes, managed rollback"
   done
done
[ "$fail" = 0 ] && echo "merge_lanes: ok" || { echo "merge_lanes: FAILED" >&2; exit 1; }
