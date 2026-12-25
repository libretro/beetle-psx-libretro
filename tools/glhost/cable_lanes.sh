#!/bin/sh
# What happens to a picture on its way out - the video cable simulation, the
# source's colour primaries, the MDEC chroma filter, the HDR post effects -
# on the OpenGL renderer and on the Vulkan one, run headless through glhost
# and vkhost. Content is gen_display_exe.py's: noise at every width, 15 and
# 24 bits a pixel, 240 to 576 lines, NTSC and PAL, and displays narrower and
# shorter than the picture. The two run the same shaders over it, and every
# frame has to come out the same; and other than without the option.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/cable_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=70
export VKHOST_SAVE_DIR="$OUT/save"

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# run <gl|vk> <dir> <options>
run()
{
   vars="${P}_pgxp_mode=disabled;$3"
   rm -rf "$OUT/$2"
   if [ "$1" = vk ]; then
      VKHOST_DUMP_INTERVAL=1 VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
         tools/vkhost/vkhost "$CORE" "$OUT/show.exe" - "$FRAMES" "$OUT/$2"
   else
      GLHOST_DUMP_INTERVAL=1 GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
         tools/glhost/glhost "$CORE" "$OUT/show.exe" - "$FRAMES" "$OUT/$2"
   fi > "$OUT/$2.log" 2>&1 || { tail -5 "$OUT/$2.log"; exit 1; }
}

# lane <most levels apart> <kinds> <seed> <resolution> <colour> [option=value]...
# (An HDR10 picture is dithered by the row it is on, counted from the bottom
# on OpenGL, and the hosts bring its ten bits down to eight in two ways.)
lane()
{
   most="$1"; kinds="$2"; seed="$3"
   plain="${P}_internal_resolution=$4;${P}_color_format=$5"
   what="$*"
   shift 5
   opts="$plain"
   for o in "$@"; do opts="$opts;${P}_$o"; done
   python3 tools/glhost/gen_display_exe.py "$OUT/show.exe" "$kinds" "$seed"
   run gl plain "$plain"
   run gl gl "$opts"
   run vk vk "$opts"
   python3 - "$OUT" "$FRAMES" "$most" "$what" <<'PY' || fail=1
import sys
from array import array
out, frames, most, what = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
def load(r, i):
    d = open('%s/%s/frame_%04d.ppm' % (out, r, i), 'rb').read()
    f = d.split(None, 4)
    w, h = int(f[1]), int(f[2])
    return w, h, d[len(d) - w * h * 3:]
bad, other, n, worst = [], 0, 0, 0
for i in range(24, frames + 1):
    a, b = load('gl', i), load('vk', i)
    if not any(b[2]):
        continue
    n += 1
    if a[:2] != b[:2]:
        bad.append('%d (%dx%d and %dx%d)' % (i, a[0], a[1], b[0], b[1]))
        continue
    if a[2] != b[2]:
        d = max(abs(p - q) for p, q in zip(a[2], b[2]))
        worst = max(worst, d)
        if d > most:
            bad.append(str(i))
    other += a[2] != load('plain', i)[2]
print('%s: %d of %d frames differ, by %d levels at most; the option changes %d%s'
      % (what, len(bad), n, worst, other, ': ' + ', '.join(bad[:6]) if bad else ''))
sys.exit(bool(bad) or n < 40 or other < n // 2)
PY
}

lane 0 rgb24          3 "1x(native)" 24bit video_cable=composite
lane 0 plain          1 2x           24bit video_cable=rf
lane 0 range+rgb24    5 "1x(native)" 24bit video_cable=svideo
lane 0 lace+rgb24     1 "1x(native)" 24bit video_cable=composite
lane 0 pal            2 "1x(native)" 24bit video_cable=rf
lane 0 pal+lace       2 "1x(native)" 24bit video_cable=composite
lane 0 range          6 2x           24bit video_cable=rgb
lane 1 rgb24          3 "1x(native)" 24bit src_primaries=smptec video_cable=composite
lane 1 rgb24          4 "1x(native)" 24bit src_primaries=ntsc1953
lane 1 lace+rgb24     1 2x           24bit mdec_yuv=enabled
lane 4 range          5 "1x(native)" 30bit_hdr video_cable=composite
lane 9 range          5 "1x(native)" 30bit_hdr hdr_bloom=intense hdr_chromatic=strong

[ "$fail" = 0 ] || { echo 'cable_lanes: FAIL'; exit 1; }
echo 'cable_lanes: PASS'
