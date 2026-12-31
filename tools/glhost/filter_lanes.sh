#!/bin/sh
# Texture filter lanes for the OpenGL renderer, run headless through glhost.
#
# A filter picked in play must draw what the same filter draws from the
# start, whether or not the frontend makes the context again when it is
# told a frame of the size it has (RetroArch does not). Each filter that
# has a program of its own must also draw another picture than bilinear.
#
# The soft edge a filter gives a semi-transparent texture blends as the rest
# of it does: no pixel is the texture's own colour, as when the edge was
# drawn as opaque (texel_edge_lanes.sh holds Vulkan to the same).
#
# Round the holes of a texture that is not semi-transparent its colour is
# its own up to the edge, not darker: the black of a transparent texel is
# not mixed in. (On Vulkan too.)
#
# And noise magnified is what filter_model.c works out from the texels, on
# both. Its places are the console's, which are the renderer's at native
# resolution.
#
# A picture drawn earlier and read as 16-bit colours has the internal
# resolution already and is not filtered, nor is a VRAM copy of one; a
# texture copied in VRAM still is, and is as fine in its colours when it is
# tinted as the texture itself. (Vulkan is asked that too.)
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
make -s -C tools/vkhost vkhost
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
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/soft.exe" soft
for f in nearest 3-point SABR xBR JINC2 bilinear; do
   for scale in "1x(native)" 2x; do
      GLHOST_VARS="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_internal_resolution=$scale;${P}_filter=$f" \
         tools/glhost/glhost "$CORE" "$OUT/soft.exe" - 30 "$OUT/soft_$f" \
         2> "$OUT/soft_$f.log" || { cat "$OUT/soft_$f.log"; exit 1; }
      python3 - "$(last "soft_$f")" "$f at $scale" <<'EOF' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
d = d[d.index(b'\n255\n') + 5:]
px = [d[i:i + 3] for i in range(0, len(d) - 2, 3)]
# the grey behind is 128: a blend keeps at least half its green
own   = sum(p[1] < 40 and p[0] > 80 for p in px)
blend = sum(p[1] >= 40 and p[0] != p[1] for p in px)
print('soft edge %s: %d pixels blended, %d drawn as opaque' % (sys.argv[2], blend, own))
sys.exit(blend < 250 or own != 0)
EOF
   done
done
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/cutout.exe" soft cutout
for f in nearest 3-point SABR xBR JINC2 bilinear; do
   vars="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled;${P}_internal_resolution=4x;${P}_filter=$f"
   GLHOST_VARS="$vars" tools/glhost/glhost "$CORE" "$OUT/cutout.exe" - 24 \
      "$OUT/cutout_gl" 2> "$OUT/cutout_gl.log" || { cat "$OUT/cutout_gl.log"; exit 1; }
   VKHOST_VARS="$vars;${P}_renderer=hardware_vk" VKHOST_DUMP_INTERVAL=24 \
      tools/vkhost/vkhost "$CORE" "$OUT/cutout.exe" - 24 "$OUT/cutout_vk" \
      > "$OUT/cutout_vk.log" 2>&1 || { tail -5 "$OUT/cutout_vk.log"; exit 1; }
   for on in gl vk; do
      python3 - "$(last "cutout_$on")" "$f, $on" <<'EOF' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
w, h = (int(v) for v in d.split(None, 3)[1:3])
d = d[len(d) - w * h * 3:]
px = [d[i:i + 3] for i in range(0, len(d), 3)]
red  = [p for p in px if p[0] != p[1]]
dark = sum(p[0] < 244 or p[1] > 8 for p in red)
print('cut-out %s: %d pixels of the texture, %d darker than it' % (sys.argv[2], len(red), dark))
sys.exit(len(red) < 10000 or dark != 0)
EOF
   done
done
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$OUT/filter_model" \
   tools/rhi_coherence/filter_model.c -lm
python3 tools/rhi_coherence/gen_keep_exe.py "$OUT/magnified.exe" magnified
for f in nearest bilinear 3-point; do
   GLHOST_VARS="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled;${P}_internal_resolution=1x(native);${P}_filter=$f" \
      tools/glhost/glhost "$CORE" "$OUT/magnified.exe" - "$FRAMES" "$OUT/noise_$f" \
      2> "$OUT/noise_$f.log" || { cat "$OUT/noise_$f.log"; exit 1; }
   "$OUT/filter_model" "$(last "noise_$f")" 1 "$f" || fail=1
   VKHOST_VARS="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled;${P}_internal_resolution=1x(native);${P}_filter=$f;${P}_renderer=hardware_vk" \
      VKHOST_DUMP_INTERVAL="$FRAMES" \
      tools/vkhost/vkhost "$CORE" "$OUT/magnified.exe" - "$FRAMES" "$OUT/noise_vk_$f" \
      > "$OUT/noise_vk_$f.log" 2>&1 || { tail -5 "$OUT/noise_vk_$f.log"; exit 1; }
   echo "(Vulkan)"
   "$OUT/filter_model" "$(last "noise_vk_$f")" 1 "$f" || fail=1
done
python3 tools/glhost/gen_picture_exe.py "$OUT/picture.exe"
for f in nearest bilinear 3-point SABR xBR JINC2; do
   GLHOST_VARS="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled;${P}_internal_resolution=2x;${P}_filter=$f" \
      tools/glhost/glhost "$CORE" "$OUT/picture.exe" - "$FRAMES" "$OUT/picture_$f" \
      2> "$OUT/picture_$f.log" || { cat "$OUT/picture_$f.log"; exit 1; }
   [ "$f" = nearest ] && continue
   python3 - "$(last picture_nearest)" "$(last "picture_$f")" "$f" <<'EOF' || fail=1
import sys
def picture(name):
    d = open(name, 'rb').read()
    return d[len(d) - 640 * 480 * 3:]
near, ours = picture(sys.argv[1]), picture(sys.argv[2])
def part(d, x, y, size=64):
    return [d[((y + r) * 640 + x) * 3:((y + r) * 640 + x + size * 2) * 3]
            for r in range(size * 2)]
def at(x, y): return part(near, x * 2, y * 2), part(ours, x * 2, y * 2)
drawn   = [a == b for a, b in (at(160, 16), at(240, 16))]
textures = [at(x, 144) for x in (16, 96, 176)]
alike   = all(b == textures[0][1] for a, b in textures)
changed = all(a != b for a, b in textures)
print('%s: drawn pictures %s, textures %s' % (sys.argv[3],
      'as they were' if all(drawn) else 'FILTERED AGAIN',
      'filtered' if changed and alike else 'NOT FILTERED ALIKE'))
sys.exit(not (all(drawn) and alike and changed))
EOF
done
for depth in "16bpp(native)" 32bpp; do
   vars="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled;${P}_internal_resolution=2x;${P}_filter=bilinear;${P}_depth=$depth"
   GLHOST_VARS="$vars" tools/glhost/glhost "$CORE" "$OUT/picture.exe" - 24 \
      "$OUT/tint_gl" 2> "$OUT/tint_gl.log" || { cat "$OUT/tint_gl.log"; exit 1; }
   VKHOST_VARS="$vars;${P}_renderer=hardware_vk" VKHOST_DUMP_INTERVAL=24 \
      tools/vkhost/vkhost "$CORE" "$OUT/picture.exe" - 24 "$OUT/tint_vk" \
      > "$OUT/tint_vk.log" 2>&1 || { tail -5 "$OUT/tint_vk.log"; exit 1; }
   for on in gl vk; do
      python3 - "$(last "tint_$on")" "$on, $depth" <<'EOF' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
d = d[len(d) - 640 * 480 * 3:]
def at(x): return b''.join(d[(y * 640 + x * 2) * 3:(y * 640 + x * 2 + 128) * 3]
                           for y in range(160, 288))
a, b = at(160), at(240)
n = sum(a[i:i + 3] != b[i:i + 3] for i in range(0, len(a), 3))
print('tinted, %s: %d pixels of the copied texture are other colours, of %d'
      % (sys.argv[2], n, len(set(a[i:i + 3] for i in range(0, len(a), 3)))))
sys.exit(n != 0)
EOF
   done
done
[ "$fail" = 0 ] && echo "filter_lanes: PASS" || { echo "filter_lanes: FAIL" >&2; exit 1; }
