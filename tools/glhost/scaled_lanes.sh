#!/bin/sh
# What is drawn at four times the console's resolution, on the OpenGL and
# the Vulkan renderer, run headless through glhost and vkhost: the pictures
# are the same but for a texel here and there, whose rounding is the
# driver's. Content is gen_mix_exe.py's, with
# - copies from native textures into the drawing, over parts of it and under
#   the mask bit: what they leave keeps its resolution;
# - uploads over parts of the drawing, under the mask bit too, as well with
#   4x MSAA;
# - the mask bit asked for only after most was drawn: each pixel has its own;
# - textures and palettes made of what was drawn, palettes drawn over while
#   they are in use, with the software framebuffer (the default) and without.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/scaled_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=20
export VKHOST_SAVE_DIR="$OUT/save"

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <seed> [samples], with the software framebuffer as SOFT says
SOFT=disabled
lane()
{
   vars="${P}_renderer_software_fb=$SOFT;${P}_pgxp_mode=disabled"
   vars="$vars;${P}_dither_mode=disabled;${P}_color_format=24bit"
   vars="$vars;${P}_msaa=${3:-1x};${P}_internal_resolution=4x"
   python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$1" "$2"
   GLHOST_DUMP_INTERVAL=$FRAMES GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
      tools/glhost/glhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/gl" \
      > "$OUT/gl.log" 2>&1 || { tail -5 "$OUT/gl.log"; exit 1; }
   VKHOST_DUMP_INTERVAL=$FRAMES VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
      tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/vk" \
      > "$OUT/vk.log" 2>&1 || { tail -5 "$OUT/vk.log"; exit 1; }
   grep -q ' 0 validation errors' "$OUT/vk.log" \
      || { echo "$1 $2: validation errors"; fail=1; }
   python3 - "$OUT" "$FRAMES" "$*" <<'PY' || fail=1
import sys
out, frame, what = sys.argv[1:]
def picture(n):
    d = open('%s/%s/frame_%04d.ppm' % (out, n, int(frame)), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    return d[len(d) - w * h * 3:]
a, b = picture('gl'), picture('vk')
assert len(a) == len(b) and any(a)
bad = sum(max(abs(a[i + c] - b[i + c]) for c in range(3)) > 16
          for i in range(0, len(a), 3))
print('%s: %d of %d pixels differ' % (what, bad, len(a) // 3))
sys.exit(bad > 400)
PY
}

for seed in 1 2 3 4; do
   lane tex+semi+mask+copy+fill+gouraud+window+line "$seed"
done
for seed in 1 2 3; do
   lane tex+semi+mask+copy+fill+gouraud+window+line+late "$seed"
done
lane tex+gouraud+load 3
lane tex+gouraud+load 5
lane tex+gouraud+load 5 4x
for seed in 1 2 3; do
   lane tex+gouraud+mask+load "$seed"
done
lane tex+gouraud+mask+load+fill+copy 4
lane tex+gouraud+mask+load 2 4x
for SOFT in enabled disabled; do
   lane rects+tex+self+selfclut 3
   lane rects+tex+self+selfclut 5
done


[ "$fail" = 0 ] || { echo 'scaled_lanes: FAIL'; exit 1; }
echo 'scaled_lanes: PASS'
