#!/bin/sh
# A replacement drawn larger than it is, on the Vulkan and the OpenGL
# renderer, headless through vkhost and glhost: the picture is of the
# largest size alone, sharp, and the same on both. (Its level of detail is
# below 0 then, whose fraction once went into it as so much of the next
# smaller size.) No game content: the pack is hd_upload.sh's, of a generated
# PS-X EXE, 4x as large and drawn a texel a pixel, so at 8x twice enlarged
# and at 4x just about its own size.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/tt_replace/hd_enlarged.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=30
fail=0

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
EXE="$OUT/hd.exe"
python3 tools/rhi_coherence/gen_frame_exe.py "$EXE" static

# run <name> <gl|vk> <options, without the prefix>
run()
{
   vars="$(echo ";color_format=24bit;pgxp_mode=disabled;track_textures=enabled;hd_caching_method=lazy_sync;$3" |
      sed "s/;/;${P}_/g; s/^;//")"
   if [ "$2" = vk ]; then
      VKHOST_DUMP_INTERVAL=$FRAMES VKHOST_VARS="$vars;${P}_renderer=hardware_vk" \
         tools/vkhost/vkhost "$CORE" "$EXE" - "$FRAMES" "$OUT/$1" > "$OUT/$1.log" 2>&1
   else
      GLHOST_DUMP_INTERVAL=$FRAMES GLHOST_VARS="$vars;${P}_renderer=hardware_gl" \
         tools/glhost/glhost "$CORE" "$EXE" - "$FRAMES" "$OUT/$1" > "$OUT/$1.log" 2>&1
   fi || { tail -20 "$OUT/$1.log"; exit 1; }
}

run dump vk "dump_textures=enabled;replace_textures=disabled"
python3 tools/tt_replace/make_pack.py "$OUT/hd-texture-dump" "$OUT/hd-texture-replacements"

for scale in 4x 8x; do
   R="internal_resolution=$scale;dump_textures=disabled;replace_textures"
   run vk vk "$R=enabled"
   run gl gl "$R=enabled"
   run off vk "$R=disabled"
   python3 - "$OUT" "$FRAMES" "$scale" <<'PY' || fail=1
import sys
def picture(n):
    d = open('%s/%s/frame_%04d.ppm' % (sys.argv[1], n, int(sys.argv[2])), 'rb').read()
    w, h = (int(v) for v in d.split(None, 3)[1:3])
    return w, h, d[len(d) - w * h * 3:]
(w, h, vk), (W, H, gl), (_, _, off) = picture('vk'), picture('gl'), picture('off')
if (w, h) != (W, H):
    sys.exit('%s: %dx%d, %dx%d on OpenGL' % (sys.argv[3], w, h, W, H))
apart = sum(abs(a - b) > 2 for a, b in zip(vk, gl))
moved = sum(abs(a - b) > 2 for a, b in zip(vk, off))
print('%s, %dx%d: %d of %d bytes are more than 2 from OpenGL\'s; %d from the one without the pack' % (
    sys.argv[3], w, h, apart, len(vk), moved))
sys.exit(not (apart <= len(vk) // 100000 and moved > len(vk) // 50))
PY
done

[ "$fail" = 0 ] || { echo 'hd_enlarged: FAIL'; exit 1; }
echo 'hd_enlarged: PASS'
