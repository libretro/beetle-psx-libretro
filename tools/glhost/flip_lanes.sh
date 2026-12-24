#!/bin/sh
# Mirrored rectangles on the hardware renderers, run headless through
# glhost and vkhost. Content is gen_flip_exe.py: textured rectangles,
# mirrored by GP0(E1h) in x, in y, in both or not, many with coordinates
# that run over the edge of the texture page or through a texture window,
# read back through GP0(C0h).
#
# VRAM must be as the Software renderer leaves it: at native resolution,
# and at 2x and 4x, where a native pixel's texel is all of its block.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/flip_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/glhost_flip_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=90

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$OUT" "$SYS"
# (a folder of its own: in the shared one every run warms up the pipelines
# of all the lanes before it)
export VKHOST_SAVE_DIR="$OUT/save"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/glhost/gen_flip_exe.py "$OUT/flip.exe"

# run <name> <options>: the renderer's name is in the first two letters
run()
{
   opts="$2;${P}_renderer_software_fb=disabled;${P}_dither_mode=disabled"
   rm -f "$OUT/$1.bin"
   if [ "${1%%_*}" = vk ]; then
      VKHOST_VARS="${P}_renderer=hardware_vk;$opts" VKHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
         tools/vkhost/vkhost "$CORE" "$OUT/flip.exe" - "$FRAMES" "$OUT/$1"
   else
      GLHOST_VARS="$opts" GLHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
         tools/glhost/glhost "$CORE" "$OUT/flip.exe" - "$FRAMES" "$OUT/$1"
   fi > "$OUT/$1.log" 2>&1 || { cat "$OUT/$1.log"; exit 1; }
}

run sw "${P}_renderer=software"
for scale in "1x(native)" 2x 4x; do
   run "gl_${scale%x*}" "${P}_renderer=hardware_gl;${P}_internal_resolution=$scale"
   run "vk_${scale%x*}" "${P}_internal_resolution=$scale"
done

python3 - "$OUT" <<'EOF'
import struct, sys
def load(name):
    d = open('%s/%s.bin' % (sys.argv[1], name), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
sw, fail = load('sw'), False
if len(set(sw)) < 1000:
    sys.exit('flip_lanes: FAIL (nothing was drawn)')
for name in ('gl_1', 'gl_2', 'gl_4', 'vk_1', 'vk_2', 'vk_4'):
    bad = sum(a != b for a, b in zip(sw, load(name)))
    print('%s: pixels differing from the Software renderer: %d of %d' % (name, bad, len(sw)))
    fail |= bad != 0
sys.exit('flip_lanes: FAIL' if fail else 0)
EOF
echo 'flip_lanes: PASS'
