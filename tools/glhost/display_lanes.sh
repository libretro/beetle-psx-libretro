#!/bin/sh
# How VRAM is shown, on the hardware renderers, run headless through glhost
# and vkhost. Content is gen_display_exe.py: noise, shown from one random
# place after another, over the edges of VRAM too, at every width, with 240
# and 480 lines, 15 and 24 bits a pixel. Every picture that stands still
# must be the Software renderer's, to the five bits a channel VRAM has.
# And one must be there still in the first frame of a new context.
#
# (2560 clocks are not a whole number of 368 mode's pixels. The Software
# renderer's picture is 366 of them wide; the hardware renderers' is 365,
# with the last one black. Those two columns at the right are left out.)
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/display_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=112

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <seed> <resolution>
lane()
{
   python3 tools/glhost/gen_display_exe.py "$OUT/show.exe" "$1" "$2"
   vars="${P}_pgxp_mode=disabled;${P}_internal_resolution=$3;${P}_color_format=24bit"
   rm -rf "$OUT/sw" "$OUT/gl" "$OUT/vk"
   for r in sw gl vk; do
      case "$r" in
         vk) VKHOST_DUMP_INTERVAL=1 VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
                tools/vkhost/vkhost "$CORE" "$OUT/show.exe" - "$FRAMES" "$OUT/vk" ;;
         gl) GLHOST_DUMP_INTERVAL=1 GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
                tools/glhost/glhost "$CORE" "$OUT/show.exe" - "$FRAMES" "$OUT/gl" ;;
         *)  GLHOST_DUMP_INTERVAL=1 GLHOST_VARS="$vars;${P}_renderer=software" \
                tools/glhost/glhost "$CORE" "$OUT/show.exe" - "$FRAMES" "$OUT/sw" ;;
      esac > "$OUT/$r.log" 2>&1 || { tail -5 "$OUT/$r.log"; exit 1; }
   done
   python3 - "$OUT" "$FRAMES" "$*" <<'EOF' || fail=1
import sys
out, frames, what = sys.argv[1], int(sys.argv[2]), sys.argv[3]
five = bytes(v & 0xf8 for v in range(256))
def load(r, i):
    d = open('%s/%s/frame_%04d.ppm' % (out, r, i), 'rb').read()
    f = d.split(None, 4)
    w, h = int(f[1]), int(f[2])
    return w, h, d[len(d) - w * h * 3:]
def narrowed(p, w):
    return b''.join(p[2][y * p[0] * 3:(y * p[0] + w) * 3] for y in range(p[1])).translate(five)
wrong = 0
sw = [None] + [load('sw', i) for i in range(1, frames + 1)]
# standing still, once VRAM is filled: the same for the two frames before and the one after
still = [i for i in range(26, frames) if sw[i - 2] == sw[i - 1] == sw[i] == sw[i + 1]
         and any(sw[i][2])]
ways = len(set(sw[i][2] for i in still))
for r in ('gl', 'vk'):
    bad = []
    for i in still:
        a, b = sw[i], load(r, i)
        # a pixel of 368 mode, at the internal resolution
        dot = a[0] // 366 if a[0] % 366 == 0 else 0
        if (b[0], b[1]) != (a[0] - dot, a[1]):
            bad.append('%d (%dx%d, not %dx%d)' % (i, b[0], b[1], a[0], a[1]))
        elif narrowed(a, b[0] - dot) != narrowed(b, b[0] - dot):
            bad.append(str(i))
    print('%s %s: %d of %d still frames, %d pictures, are not the Software renderer\'s%s'
          % (r, what, len(bad), len(still), ways, ': ' + ', '.join(bad[:6]) if bad else ''))
    wrong += len(bad)
if ways < 8:
    sys.exit('%s: only %d pictures stood still' % (what, ways))
sys.exit(wrong != 0)
EOF
}

lane plain 1 "1x(native)"
lane rgb24 3 "1x(native)"
lane rgb24 4 "1x(native)"
lane rgb24+drawn 4 "1x(native)"
lane rgb24+drawn 8 "1x(native)"
lane lace+rgb24 1 "1x(native)"
lane lace+rgb24 3 2x

# reset <options>: the context goes and comes back while a picture stands
# still (fullscreen, on or off): the frame after it is the one before it
reset()
{
   python3 tools/glhost/gen_display_exe.py "$OUT/show.exe" plain 1
   rm -rf "$OUT/gl" "$OUT/vk"
   VKHOST_RESET_AT=61 VKHOST_DUMP_INTERVAL=1 \
      VKHOST_VARS="${P}_pgxp_mode=disabled;${P}_internal_resolution=1x(native);${P}_renderer=hardware_vk;$1" \
      tools/vkhost/vkhost "$CORE" "$OUT/show.exe" - 62 "$OUT/vk" > "$OUT/vk.log" 2>&1 || { tail -5 "$OUT/vk.log"; exit 1; }
   GLHOST_RESET_AT=61 GLHOST_DUMP_INTERVAL=1 \
      GLHOST_VARS="${P}_pgxp_mode=disabled;${P}_internal_resolution=1x(native);${P}_renderer=hardware_gl;$1" \
      tools/glhost/glhost "$CORE" "$OUT/show.exe" - 62 "$OUT/gl" > "$OUT/gl.log" 2>&1 || { tail -5 "$OUT/gl.log"; exit 1; }
   for r in gl vk; do
      if ! grep -q "frame 61: context reset" "$OUT/$r.log" || cmp -s "$OUT/$r/frame_0040.ppm" "$OUT/$r/frame_0060.ppm"; then
         echo "$r reset $1: the run is not what it should be"; fail=1
      elif cmp "$OUT/$r/frame_0060.ppm" "$OUT/$r/frame_0061.ppm"; then
         echo "$r reset $1: the picture is there in the first frame"
      else
         echo "$r reset $1: another picture in the first frame"; fail=1
      fi
   done
}
reset "${P}_color_format=24bit"
reset "${P}_color_format=30bit_hdr"

[ "$fail" = 0 ] || { echo 'display_lanes: FAIL'; exit 1; }
echo 'display_lanes: PASS'
