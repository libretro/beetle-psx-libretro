#!/bin/sh
# Lanes for the copy a pass reads rendered textures from
# (renderer_snapshot_scaled_texture_reads), on the Vulkan renderer through
# vkhost (lavapipe works) with the validation layer.
#
# The renderer keeps that copy between passes and copies again only the
# blocks of the framebuffer that changed since. Vulkan normally samples
# the framebuffer itself, so each content runs twice: as it is, and with
# BEETLE_RHI_NO_TARGET_SAMPLE, which makes the Vulkan layer answer as the
# D3D layers do and every such read go through the copy. Both runs must
# show the same frames, at 1x and 2x:
#   - feedback: a page copied from the framebuffer every frame and
#     sampled (the copy is always out of date);
#   - sparse: the page copied every fourth frame, of a square whose
#     colour follows the frame, and sampled every frame (the copy is kept
#     for three frames, and must be made again on the fourth);
#   - selfread: a sprite drawn over the corner of the buffer it is
#     textured from, at half brightness, and a later pass that samples
#     the corner again (the copy was made before the sprite drew, and
#     must be made again). Here the later sprite must also show the
#     corner as it is on screen, and one drawn before it the background,
#     in both runs;
#   - rollback: feedback, restoring a savestate every frame as
#     RetroArch's Preemptive Frames does (the framebuffer is rewritten
#     behind the renderer's bookkeeping).
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/rhi_coherence/snapshot_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/rhi_snapshot_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=90

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/feedback.exe" drawarea feedback light
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/sparse.exe" drawarea feedback static sparse light
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/selfread.exe" drawarea static selfread light
cp "$OUT/feedback.exe" "$OUT/rollback.exe"

fail=0
for res in 1x 2x; do
   for content in feedback sparse selfread rollback; do
      V="${P}_renderer=hardware_vk;${P}_renderer_software_fb=disabled;${P}_internal_resolution=$res"
      pre=
      [ "$content" = rollback ] && pre=1
      for mode in live copy; do
         (
            [ "$mode" = copy ] && export BEETLE_RHI_NO_TARGET_SAMPLE=1
            [ -n "$pre" ] && export VKHOST_PREEMPT=1
            VKHOST_DUMP_INTERVAL=10 VKHOST_VARS="$V" \
               tools/vkhost/vkhost "$CORE" "$OUT/$content.exe" - "$FRAMES" "$OUT/${content}_${res}_$mode" \
               > "$OUT/${content}_${res}_$mode.log" 2>&1
         ) || { tail -20 "$OUT/${content}_${res}_$mode.log"; exit 1; }
         if ! grep -q "^0 validation errors\| 0 validation errors" "$OUT/${content}_${res}_$mode.log"; then
            echo "$content $res $mode: validation errors" >&2
            grep -i "validation" "$OUT/${content}_${res}_$mode.log" | head -5 >&2
            fail=1
         fi
      done
      n=0; bad=0
      for f in "$OUT/${content}_${res}_live"/*.ppm; do
         [ -f "$f" ] || continue
         g=$(echo "$f" | sed "s/_live\//_copy\//")
         n=$((n + 1))
         cmp -s "$f" "$g" || bad=$((bad + 1))
      done
      echo "$content $res: $n frames compared, $bad differ"
      if [ "$n" -lt 5 ] || [ "$bad" != 0 ]; then fail=1; fi
      if [ "$content" = selfread ]; then
         for mode in live copy; do
            python3 - "$OUT/${content}_${res}_$mode/frame_0090.ppm" "${res%x}" "$mode $res" <<'PY' || fail=1
import re, sys
d = open(sys.argv[1], 'rb').read()
m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', d)
w, s, px = int(m.group(1)), int(sys.argv[2]), d[m.end():]
def at(x, y):
    o = 3 * (y * s * w + x * s)
    return px[o:o + 3]
def far(a, b): return max(abs(a[i] - b[i]) for i in range(3))
first, second, square = at(12, 228), at(36, 228), at(300, 12)
if far(second, square) > 4 or far(first, square) < 12:
    sys.exit('selfread %s: first sprite %s, second %s, square %s' % (sys.argv[3], tuple(first), tuple(second), tuple(square)))
PY
         done
      fi
   done
done
if [ "$fail" != 0 ]; then
   echo "rhi_coherence: snapshot lanes FAILED" >&2
   exit 1
fi
echo "rhi_coherence: snapshot lanes passed"
