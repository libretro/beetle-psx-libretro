#!/bin/sh
# Kept scanout lanes for the Vulkan renderer, run headless through vkhost
# (lavapipe works). The picture a frame presents is made from the display
# area alone, so the renderer keeps it while VRAM is written elsewhere -
# a game drawing its next frame into the other buffer - and makes it again
# when the display area is. Content is gen_keep_exe.py: a still picture
# and, every frame, writes in a colour that steps with the frame.
#   - a quad and a triangle whose drawing area has one pixel in the
#     display area, a fill, a VRAM copy and a CPU upload into it: each
#     alone gives a new picture every frame;
#   - quads, a triangle, a fill, a copy and an upload on the display area's edges,
#     none inside it: the picture stands, the frames are those of the
#     same content with a write inside the display area added, and each
#     frame costs a render pass less than that one's;
#   - at native resolution, at 2x with 4x multisampling, and at 2x with
#     adaptive smoothing (each makes its scanout another way);
#   - the validation layer reports nothing.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/rhi_coherence/keep_lanes.sh [core.so] [sets]
# sets: some of "native msaa smooth", to run those alone.
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/rhi_keep_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
SETS="${2:-native msaa smooth}"
FRAMES=120

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
for way in draw tri fill copy upload beside; do
   python3 tools/rhi_coherence/gen_keep_exe.py "$OUT/$way.exe" $way
done
python3 tools/rhi_coherence/gen_keep_exe.py "$OUT/touch.exe" beside touch

while IFS='|' read -r set vars; do
   case " $SETS " in *" $set "*) ;; *) continue ;; esac
   for way in draw tri fill copy upload beside touch; do
      # (a save directory each: the pipeline list of one run is not the
      # next one's to build)
      mkdir -p "$OUT/save_${set}_$way"
      VKHOST_DUMP_INTERVAL=1 VKHOST_SAVE_DIR="$OUT/save_${set}_$way" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$vars" \
         tools/vkhost/vkhost "$CORE" "$OUT/$way.exe" - "$FRAMES" "$OUT/${set}_$way" \
         > "$OUT/${set}_$way.log" 2>&1 || { tail -20 "$OUT/${set}_$way.log"; exit 1; }
   done
done <<EOF
native|${P}_internal_resolution=1x(native)
msaa|${P}_internal_resolution=2x;${P}_msaa=4x
smooth|${P}_internal_resolution=2x;${P}_adaptive_smoothing=enabled
EOF

python3 - "$OUT" "$FRAMES" $SETS <<'PY'
import re, sys
out, frames, sets = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
half = frames // 2
def frame(run, i): return open('%s/%s/frame_%04d.ppm' % (out, run, i), 'rb').read()
def log(run): return open('%s/%s.log' % (out, run)).read()
def passes(run): return int(re.search(r'(\d+) render passes begun', log(run)).group(1))
def errors(run): return int(re.search(r'(\d+) validation errors', log(run)).group(1))
ok = True
for s in sets:
    for way in ('draw', 'tri', 'fill', 'copy', 'upload'):
        run = '%s_%s' % (s, way)
        f = [frame(run, i) for i in range(half, frames + 1)]
        stale = [half + i for i in range(1, len(f)) if f[i] == f[i - 1]]
        print('%-6s %-6s: %d of %d frames repeat the one before; %d validation errors'
              % (s, way, len(stale), frames - half, errors(run)))
        if stale:
            print('%-6s %-6s: frames that repeat: %s' % (s, way, stale[:16]))
        ok &= not stale and errors(run) == 0
    b, t = '%s_beside' % s, '%s_touch' % s
    fb = [frame(b, i) for i in range(half, frames + 1)]
    moved = [half + i for i in range(1, len(fb)) if fb[i] != fb[0]]
    differ = [i for i in range(half, frames + 1) if frame(t, i) != fb[i - half]]
    pb, pt = passes(b), passes(t)
    print('%-6s beside: %d of %d frames are not the still picture, %d not the frame with the write inside; '
          '%d render passes, %d with it; %d validation errors'
          % (s, len(moved), frames - half, len(differ), pb, pt, errors(b) + errors(t)))
    ok &= not moved and not differ and errors(b) + errors(t) == 0
    ok &= pt - pb >= (frames - half) * 9 // 10
print('keep_lanes: %s' % ('PASS' if ok else 'FAIL'))
sys.exit(0 if ok else 1)
PY
