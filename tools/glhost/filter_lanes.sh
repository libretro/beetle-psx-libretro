#!/bin/sh
# Texture filter lanes for the OpenGL renderer, run headless through glhost.
#
# A filter picked in play must draw what the same filter draws from the
# start, whether or not the frontend makes the context again when it is
# told a frame of the size it has (RetroArch does not). Each filter that
# has a program of its own must also draw another picture than bilinear.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/filter_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/glhost_filter_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=40

make -s -C tools/glhost glhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" additive static

run()
{
   # $1 name, $2 the filter at the start, $3 GLHOST_VARS_AT
   GLHOST_VARS="${P}_internal_resolution=4x;${P}_filter=$2" GLHOST_VARS_AT="$3" \
      tools/glhost/glhost "$CORE" "$OUT/frame.exe" - "$FRAMES" "$OUT/$1" \
      2> "$OUT/$1.log" || { cat "$OUT/$1.log"; exit 1; }
}
last() { ls "$OUT/$1"/*.ppm | tail -n 1; }

fail=0
run bilinear bilinear ""
for f in nearest 3-point SABR xBR JINC2 bilinear; do
   # The texture here is a ramp, on which 3-point and bilinear agree: both
   # are reached from xBR, and not held apart.
   case "$f" in bilinear|3-point) from=xBR ;; *) from=bilinear ;; esac
   run "at_start_$f" "$f" ""
   run "in_play_$f" "$from" "20:${P}_filter=$f"
   if ! cmp -s "$(last "at_start_$f")" "$(last "in_play_$f")"; then
      echo "$f: picked in play it draws another picture than from the start" >&2
      fail=1
   elif [ "$from" = bilinear ] && cmp -s "$(last "in_play_$f")" "$(last bilinear)"; then
      echo "$f: the picture is bilinear's" >&2
      fail=1
   else
      echo "$f: the same picked in play as from the start"
   fi
done
[ "$fail" = 0 ] && echo "filter_lanes: PASS" || { echo "filter_lanes: FAIL" >&2; exit 1; }
