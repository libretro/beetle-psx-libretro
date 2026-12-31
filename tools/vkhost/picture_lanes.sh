#!/bin/sh
# Pictures at 2x that OpenGL and Vulkan are to draw alike, run headless
# through glhost and vkhost (llvmpipe and lavapipe work). Content is
# tools/glhost/gen_mix_exe.py: random commands of the kinds named, seeded.
#
#   - textures under each filter;
#   - textures made by drawing, which have the internal resolution and are
#     filtered only as far as they are read through a palette;
#   - with HDR output, blends where the mask bit is tested, which Vulkan
#     works out in the shader and OpenGL has the GPU make;
#   - with HDR output, textures beside what was drawn, and copies of both:
#     what was drawn is cut to the console's colours when it is tinted, and
#     a texture is not, however near it is.
#
# A few pixels may differ, where a pixel is as near to one texel as to the
# next and the two round apart: the most of them is what follows the seed.
# More for textures made by drawing and read through a filter, where a level
# apart in one is another colour of the palette in the next. (xBR is not
# held to it: it compares sums that are often equal but for the rounding.)
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/vkhost/picture_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/vkhost_picture_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <seed> <most pixels apart> <filter> <colour format> [depth]
lane()
{
   python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$1" "$2"
   vars="${P}_pgxp_mode=disabled;${P}_dither_mode=disabled;${P}_internal_resolution=2x;${P}_filter=$4;${P}_color_format=$5;${P}_depth=${6:-16bpp(native)}"
   GLHOST_DUMP_INTERVAL=24 GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
      tools/glhost/glhost "$CORE" "$OUT/mix.exe" - 24 "$OUT/gl" \
      > "$OUT/gl.log" 2>&1 || { tail -5 "$OUT/gl.log"; exit 1; }
   VKHOST_DUMP_INTERVAL=24 VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
      tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - 24 "$OUT/vk" \
      > "$OUT/vk.log" 2>&1 || { tail -5 "$OUT/vk.log"; exit 1; }
   python3 - "$OUT" "$3" "$1, seed $2, $4, $5${6:+, $6}" <<'EOF' || fail=1
import sys
out, most, what = sys.argv[1], int(sys.argv[2]), sys.argv[3]
def load(r):
    d = open('%s/%s/frame_0024.ppm' % (out, r), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    return w, h, d[len(d) - w * h * 3:]
a, b = load('gl'), load('vk')
if a[:2] != b[:2]:
    sys.exit('%s: %dx%d on OpenGL, %dx%d on Vulkan' % ((what,) + a[:2] + b[:2]))
a, b = a[2], b[2]
if len(set(a[i:i + 3] for i in range(0, len(a), 3))) < 50:
    sys.exit('%s: nothing was drawn' % what)
n = sum(any(abs(a[i + k] - b[i + k]) > 16 for k in range(3)) for i in range(0, len(a), 3))
print('%s: %d pixels apart, %d allowed' % (what, n, most))
sys.exit(n > most)
EOF
}

SDR=24bit
HDR=30bit_hdr
for f in 3-point bilinear JINC2 SABR; do
   lane rects+tex 1 30 $f $SDR
   lane tex 2 60 $f $SDR
done
lane self+rects+tex 2 200 JINC2 $SDR
lane self+rects+tex 2 200 bilinear $SDR
lane rects+tex 1 30 bilinear $SDR 32bpp
lane rects+tex+semi+mask 2 30 nearest $HDR
lane rects+tex+semi+mask 3 30 nearest $HDR
lane tex+semi+mask+gouraud 1 60 nearest $HDR
lane tex+mask+load+fill+copy+window 99 60 nearest $HDR 32bpp
lane tex+mask+copy+window 413 60 nearest $HDR 32bpp
lane tex+semi+mask+load+fill+copy+selfclut+window 574 60 nearest $HDR
[ "$fail" = 0 ] || { echo 'picture_lanes: FAIL'; exit 1; }
echo 'picture_lanes: PASS'
