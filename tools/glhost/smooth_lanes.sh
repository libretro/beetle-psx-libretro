#!/bin/sh
# Supersampling and Adaptive Smoothing on the OpenGL renderer, run headless
# through glhost, with vkhost beside it.
#
# - The picture is Vulkan's, a few levels of rounding apart, at more than one
#   resolution, with and without multisampling, a texture filter, the video
#   cable and HDR output, and is not the one without the option. (All but the
#   outermost native pixel: Vulkan repeats half of that in Adaptive
#   Smoothing.)
# - A picture of the option switched to, or of the resolution, while a game
#   runs is the one it would have had from the start.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/smooth_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=24

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# run <name> <gl|vk> <options, without the prefix> [changes]
run()
{
   vars="$(echo ";pgxp_mode=disabled;dither_mode=disabled;$3" | sed "s/;/;${P}_/g; s/^;//")"
   case "$3" in *color_format*) ;; *) vars="$vars;${P}_color_format=24bit" ;; esac
   rm -rf "${OUT:?}/$1"
   if [ "$2" = vk ]; then
      VKHOST_DUMP_INTERVAL=$FRAMES VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
         tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/$1"
   else
      GLHOST_DUMP_INTERVAL=$FRAMES GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
         GLHOST_VARS_AT="$4" \
         tools/glhost/glhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/$1"
   fi > "$OUT/$1.log" 2>&1 || { tail -5 "$OUT/$1.log"; exit 1; }
}

# compare <what> <ours> <theirs> <most levels apart> [<the one without>]
compare()
{
   python3 - "$OUT" "$FRAMES" "$@" <<'PY' || fail=1
import sys
out, frames, what, ours, theirs, most = sys.argv[1:7]
def picture(n):
    d = open('%s/%s/frame_%04d.ppm' % (out, n, int(frames)), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    return w, h, d[len(d) - w * h * 3:]
w, h, p = picture(ours)
W, H, q = picture(theirs)
if (w, h) != (W, H):
    sys.exit('%s: %dx%d, not %dx%d' % (what, w, h, W, H))
s = h // 240
inside = lambda d: b''.join(d[(y * w + s) * 3:(y * w + w - s) * 3]
                            for y in range(s, h - s))
p, q = inside(p), inside(q)
bad = sum(abs(a - b) > int(most) for a, b in zip(p, q))
line = '%s, %dx%d: %d of %d bytes are more than %s apart' % (
    what, w, h, bad, len(p), most)
ok = bad <= (len(p) // 100000 if int(most) else 0) and any(p)
if len(sys.argv) > 7:
    W, H, r = picture(sys.argv[7])
    if (w, h) == (W, H):
        moved = sum(abs(a - b) > int(most) for a, b in zip(p, inside(r)))
        line += '; %d from the one without' % moved
        ok = ok and moved > len(p) // 50
    else:
        line += '; %dx%d without' % (W, H)
print(line)
sys.exit(not ok)
PY
}

python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" tex+gouraud+rects+semi+line 3
A=adaptive_smoothing=enabled
S=super_sampling=enabled
for how in "2x;$S" "4x;$S" "2x;$S;msaa=4x" "4x;$S;filter=bilinear" \
      "4x;$S;color_format=30bit_hdr" "4x;$S;color_format=64bit_scrgb" \
      "4x;$S;video_cable=composite" "4x;$S;depth=native" \
      "2x;$A" "4x;$A" "8x;$A" "4x;$A;msaa=4x" \
      "2x;$A;depth=32bpp" "4x;$A;color_format=30bit_hdr"; do
   opts="internal_resolution=$how"
   most=4
   # (Vulkan cuts a display of 5 bits to those after the average)
   case "$how" in *native*) most=9 ;; esac
   run gl gl "$opts"
   run vk vk "$opts"
   run off gl "$(echo "$opts" | sed "s/$A/adaptive_smoothing=disabled/; s/$S/super_sampling=disabled/")"
   compare "$how" gl vk $most off
done

# With HDR output what is averaged has no grain laid over it: flat rectangles
# have as many colours as on Vulkan.
python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" rects 3
for r in gl vk; do
   run $r $r "internal_resolution=2x;$S;color_format=30bit_hdr"
done
python3 - "$OUT" "$FRAMES" <<'PY' || fail=1
import sys
def colours(n):
    d = open('%s/%s/frame_%04d.ppm' % (sys.argv[1], n, int(sys.argv[2])), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    d = d[len(d) - w * h * 3:]
    return len(set(d[i:i + 3] for i in range(0, len(d), 3)))
gl, vk = colours('gl'), colours('vk')
print('HDR, supersampled: %d colours, %d on Vulkan' % (gl, vk))
sys.exit(not (1 < gl <= vk + 4))
PY

# to <options> <changes at frame 9> <what that makes them>
to()
{
   run gl gl "$1" "9:$(echo ";$2" | sed "s/;/;${P}_/g; s/^;//")"
   run start gl "$3"
   compare "$1, then $2" gl start 0
}
R=internal_resolution
# (drawn over and over, as what was drawn at another resolution stays so)
python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" tex+gouraud+rects+semi+line+again 3
to "$R=4x;super_sampling=disabled" "$S" "$R=4x;$S"
to "$R=4x;$S" super_sampling=disabled "$R=4x"
to "$R=2x;$A" "$R=4x" "$R=4x;$A"
to "$R=2x;$S" "$R=1x(native)" "$R=1x(native);$S"
to "$R=1x(native);$A" "$R=2x" "$R=2x;$A"

[ "$fail" = 0 ] || { echo 'smooth_lanes: FAIL'; exit 1; }
echo 'smooth_lanes: PASS'
