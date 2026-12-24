#!/bin/sh
# Drawing mixed with everything else that touches VRAM, on the hardware
# renderers, run headless through glhost and vkhost. Content is
# gen_mix_exe.py: random primitives among fills, copies, uploads and changes
# of the drawing area, with textures and palettes taken from what was drawn,
# read back through GP0(C0h) with the software framebuffer off. At native
# resolution VRAM must be as the Software renderer leaves it.
#
# (No vertices off the edge of VRAM on Vulkan: lavapipe clips there, and
# the edge of what is left passes on the other side of a pixel now and then.)
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/mix_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/glhost_mix_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=12

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$OUT" "$SYS"
# (a folder of its own: in the shared one every run warms up the pipelines
# of all the lanes before it)
export VKHOST_SAVE_DIR="$OUT/save"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <seed> [gl] [vk]
lane()
{
   kinds="$1"
   seed="$2"
   shift 2
   python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$kinds" "$seed"
   opts="${P}_renderer_software_fb=disabled;${P}_pgxp_mode=disabled;${P}_internal_resolution=1x(native);${P}_color_format=24bit"
   case "$kinds" in
      *dither*) opts="$opts;${P}_dither_mode=1x(native)" ;;
      *)        opts="$opts;${P}_dither_mode=disabled" ;;
   esac
   rm -f "$OUT"/*.bin
   for r in sw "$@"; do
      if [ "$r" = vk ]; then
         VKHOST_VARS="$opts;${P}_renderer=hardware_vk" VKHOST_RAM_OUT="$OUT/vk.bin:100000:20000" \
            tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/vk"
      else
         name=software
         [ "$r" = gl ] && name=hardware_gl
         GLHOST_VARS="$opts;${P}_renderer=$name" GLHOST_RAM_OUT="$OUT/$r.bin:100000:20000" \
            tools/glhost/glhost "$CORE" "$OUT/mix.exe" - "$FRAMES" "$OUT/$r"
      fi > "$OUT/$r.log" 2>&1 || { cat "$OUT/$r.log"; exit 1; }
   done
   python3 - "$OUT" "$kinds, seed $seed" "$@" <<'EOF' || fail=1
import struct, sys
out, what = sys.argv[1:3]
def load(n):
    d = open('%s/%s.bin' % (out, n), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
sw, wrong = load('sw'), 0
if len(set(sw)) < 50:
    sys.exit('%s: nothing was drawn' % what)
for r in sys.argv[3:]:
    bad = sum(a != b for a, b in zip(sw, load(r)))
    print('%s %s: pixels differing from the Software renderer: %d of %d' % (r, what, bad, len(sw)))
    wrong += bad
sys.exit(wrong != 0)
EOF
}

# uploads that test and set the mask bit
lane tex+mask+load 1 gl vk
lane tex+semi+self+mask+copy+load+fill 2 gl vk
# palettes drawn over, and replaced, while draws that use them wait
lane tex+selfclut+semi+mask+fill 4 gl vk
lane tex+self+selfclut+load+dither+gouraud 3 gl vk
lane tex+self+selfclut+load+dither+gouraud 5 gl vk
# everything at once
ALL=tex+semi+line+gouraud+mask+area+load+copy+fill+window+dither+self+selfclut
lane "$ALL" 1 gl vk
lane "$ALL" 2 gl vk
lane "$ALL+off+out" 1 gl
lane "$ALL+off+out" 2 gl

[ "$fail" = 0 ] || { echo 'mix_lanes: FAIL'; exit 1; }
echo 'mix_lanes: PASS'
