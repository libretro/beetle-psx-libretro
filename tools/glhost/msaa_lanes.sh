#!/bin/sh
# Multi-sampling on the OpenGL renderer, run headless through glhost, with
# vkhost beside it.
#
# - What has no slanted edge has nothing to smooth: rectangles, textures and
#   palettes made by drawing, blends, masks, fills, copies and uploads read
#   back as the Software renderer leaves them, at 1x and 2x, in every colour
#   depth, and after the option was changed while drawing went on.
# - Triangles, quads and lines read back as Vulkan's do, which takes the same
#   sample of a pixel, but for a texel here and there (its rounding is the
#   driver's, with samples or without).
# - The picture on the screen is Vulkan's as nearly, and is not the one
#   without samples.
# - Taken up while drawing goes on, or kept while the resolution changes,
#   the picture is the one the options draw from the start.
# - What was drawn on colour 0 and is a texture then has no dark rim: white
#   on white is not to be seen, on either renderer.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/msaa_lanes.sh [core.so]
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

FLAT=rects+tex+semi+mask+copy+load+fill+self+selfclut
ALL=tex+semi+self+mask+copy+load+fill+gouraud+window+line

# run <name> <gl|vk|software> <options> [changes]
run()
{
   vars="${P}_renderer_software_fb=disabled;${P}_pgxp_mode=disabled"
   vars="$vars;${P}_dither_mode=disabled;${P}_color_format=24bit;$3"
   if [ "$2" = vk ]; then
      VKHOST_DUMP_INTERVAL=$FRAMES VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
         VKHOST_VARS_AT="$4" VKHOST_VARS_SETTLE=300 \
         VKHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
         tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/$1"
   else
      [ "$2" = gl ] && r=hardware_gl || r=software
      GLHOST_DUMP_INTERVAL=$FRAMES GLHOST_VARS="$vars;${P}_renderer=$r" \
         GLHOST_VARS_AT="$4" GLHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
         tools/glhost/glhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/$1"
   fi > "$OUT/$1.log" 2>&1 || { tail -5 "$OUT/$1.log"; exit 1; }
}

# compare <what> <ours> <theirs> <most words apart> [<no samples> <most pixels>]
compare()
{
   python3 - "$OUT" "$FRAMES" "$@" <<'PY' || fail=1
import struct, sys
out, frames, what, ours, theirs, most = sys.argv[1:7]
word = lambda n: struct.unpack('<65536H', open('%s/%s.bin' % (out, n), 'rb').read())
a, b = word(ours), word(theirs)
bad = sum(x != y for x, y in zip(a, b))
ok = bad <= int(most) and any(b)
line = '%s: %d of 65536 words differ' % (what, bad)
if len(sys.argv) > 7:
    def picture(n):
        d = open('%s/%s/frame_%04d.ppm' % (out, n, int(frames)), 'rb').read()
        w, h = (int(v) for v in d.split(None, 3)[1:3])
        return d[len(d) - w * h * 3:]
    def apart(p, q):
        assert len(p) == len(q)
        return sum(any(abs(p[i + c] - q[i + c]) > 16 for c in range(3))
                   for i in range(0, len(p), 3))
    p = picture(ours)
    near, plain = apart(p, picture(theirs)), apart(p, picture(sys.argv[7]))
    line += '; %d pixels of the picture do, and %d from one without samples' \
            % (near, plain)
    ok = ok and near <= int(sys.argv[8]) and plain > 4 * int(sys.argv[8])
print(line)
sys.exit(not ok)
PY
}

python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$FLAT+again" 7
run sw software "${P}_internal_resolution=1x(native)"
for how in "1x(native);${P}_depth=native" "1x(native);${P}_depth=16bpp(native)" \
      "2x;${P}_depth=native" \
      "1x(native);${P}_depth=native;${P}_msaa=1x|9:${P}_msaa=4x" \
      "1x(native);${P}_depth=native;${P}_msaa=4x|9:${P}_msaa=1x" \
      "1x(native);${P}_depth=native;${P}_msaa=2x|9:${P}_msaa=4x"; do
   opts="${P}_internal_resolution=${how%%|*}"
   case "$how" in *msaa*) ;; *) opts="$opts;${P}_msaa=4x" ;; esac
   case "$how" in *\|*) at="${how#*|}" ;; *) at= ;; esac
   run gl gl "$opts" "$at"
   compare "flat, $how" gl sw 0
done
grep -q 'MSAA is limited\|No MSAA' "$OUT/gl.log" && { echo 'no 4x here'; exit 1; }

# (at 2x without what is drawn from the scaled picture itself, where the two
# renderers take other texels of it, with samples or without)
for how in "$ALL|1|1x(native)" "$ALL|2|1x(native)" \
      "tex+semi+mask+copy+load+fill+gouraud+window+line|1|2x" \
      "tex+semi+mask+copy+load+fill+gouraud+window+line|2|2x"; do
   kinds="${how%%|*}"; res="${how##*|}"; seed="${how#*|}"; seed="${seed%|*}"
   python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$kinds" "$seed"
   opts="${P}_internal_resolution=$res"
   run gl gl "$opts;${P}_msaa=4x"
   run vk vk "$opts;${P}_msaa=4x"
   run one gl "$opts;${P}_msaa=1x"
   compare "$how" gl vk 200 one 700
done

# (Subtracted from in HDR, what is drawn from a picture has a pass before it,
# whose shader is to read what the averaged picture is in: the validation of
# vkhost says so.)
python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" tex+semi+copy+self+area+again 739
for how in "1x(native)|1x|1x(native)|4x" "2x|1x|2x|4x" "4x|4x|2x|4x" "2x|2x|1x(native)|4x" \
      "2x|4x|2x|1x" "2x;${P}_color_format=30bit_hdr|1x|2x|4x"; do
   IFS='|' read -r res msaa to_res to_msaa <<HOW
$how
HOW
   for on in gl vk; do
      other="${res#"${res%%;*}"}"
      run "switched_$on" "$on" "${P}_internal_resolution=$res;${P}_msaa=$msaa" \
         "9:${P}_internal_resolution=$to_res;9:${P}_msaa=$to_msaa;12:${P}_msaa=$to_msaa;15:${P}_msaa=$to_msaa"
      run "started_$on" "$on" "${P}_internal_resolution=$to_res$other;${P}_msaa=$to_msaa"
      python3 - "$OUT" "$on" "$FRAMES" "$how" <<'PY' || fail=1
import sys
out, on, frames, how = sys.argv[1:]
def picture(n):
    d = open('%s/%s_%s/frame_%04d.ppm' % (out, n, on, int(frames)), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    d = d[len(d) - w * h * 3:]
    # (the part every pass draws again)
    return w, h, [d[y * w * 3:y * w * 3 + w // 320 * 250 * 3] for y in range(h)]
a, b = picture('switched'), picture('started')
n = -1 if a[:2] != b[:2] else sum(p[i:i + 3] != q[i:i + 3] for p, q in zip(a[2], b[2]) for i in range(0, len(p), 3))
print('switched in play, %s, %s: %s' % (on, how, '%d pixels are not as from the start' % n if n >= 0 else 'another size'))
sys.exit(n != 0)
PY
   done
done

python3 tools/glhost/gen_picture_exe.py "$OUT/mix.exe"
for how in "1x(native)" 2x 4x "2x;${P}_depth=32bpp" "2x;${P}_color_format=30bit_hdr"; do
   for on in gl vk; do
      run "cut_$on" "$on" "${P}_internal_resolution=$how;${P}_msaa=4x"
      python3 - "$OUT/cut_$on/frame_00$FRAMES.ppm" "$on, $how" <<'PY' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
w, h = (int(v) for v in d.split(None, 3)[1:3])
d = d[len(d) - w * h * 3:]
s = w // 320
white = d[(8 * s * w + 8 * s) * 3 + 1]
dark = sum(d[(y * w + x) * 3 + 1] + 8 < white
           for y in range(16 * s, 144 * s) for x in range(16 * s, 144 * s))
print('white on white, %s: %d pixels are dark' % (sys.argv[2], dark))
sys.exit(dark != 0 or white < 100)
PY
   done
done

[ "$fail" = 0 ] || { echo 'msaa_lanes: FAIL'; exit 1; }
echo 'msaa_lanes: PASS'
