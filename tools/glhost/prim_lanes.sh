#!/bin/sh
# Random primitives of every kind on the hardware renderers, run headless
# through glhost and vkhost. Content is gen_prim_exe.py, read back through
# GP0(C0h) with the software framebuffer off.
#
# VRAM must be as the Software renderer leaves it:
# - at native resolution, for triangles, quads and lines, flat, shaded and
#   textured, blended, masked, windowed and dithered, on OpenGL and Vulkan;
#   with PGXP as well, which has nothing to correct in them;
# - at 4x, for quads square to the screen with a texel a pixel, and for
#   halves of them but for the slanted side;
# - with HDR output, where Vulkan keeps the colours wide, for flat and
#   neutrally textured primitives (shaded and blended ones stay wide there).
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/prim_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/glhost_prim_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=12

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <name=options>...: names begin gl or vk
lane()
{
   kinds="$1"
   shift
   export SLANT="${SLANT:-0}"
   python3 tools/glhost/gen_prim_exe.py "$OUT/prim.exe" "$kinds"
   case "$kinds" in
      *dither*) all="${P}_dither_mode=1x(native)" ;;
      *)        all="${P}_dither_mode=disabled" ;;
   esac
   all="$all;${P}_renderer_software_fb=disabled;${P}_pgxp_mode=${PGXP:-disabled}"
   rm -f "$OUT"/*.bin
   GLHOST_VARS="$all;${P}_renderer=software" GLHOST_RAM_OUT="$OUT/sw.bin:100000:20000" \
      tools/glhost/glhost "$CORE" "$OUT/prim.exe" - "$FRAMES" "$OUT/sw" > "$OUT/sw.log" 2>&1 ||
      { cat "$OUT/sw.log"; exit 1; }
   for run in "$@"; do
      name="${run%%=*}"
      opts="$all;${run#*=}"
      case "$name" in
         vk*) VKHOST_VARS="$opts;${P}_renderer=hardware_vk" \
                 VKHOST_RAM_OUT="$OUT/$name.bin:100000:20000" \
                 tools/vkhost/vkhost "$CORE" "$OUT/prim.exe" - "$FRAMES" "$OUT/$name" ;;
         *)   GLHOST_VARS="$opts;${P}_renderer=hardware_gl" \
                 GLHOST_RAM_OUT="$OUT/$name.bin:100000:20000" \
                 tools/glhost/glhost "$CORE" "$OUT/prim.exe" - "$FRAMES" "$OUT/$name" ;;
      esac > "$OUT/$name.log" 2>&1 || { cat "$OUT/$name.log"; exit 1; }
      python3 - "$OUT" "$name" "$kinds" <<'EOF' || fail=1
import os, struct, sys
out, name, kinds = sys.argv[1:]
def load(n):
    d = open('%s/%s.bin' % (out, n), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
sw = load('sw')
if len(set(sw)) < 50:
    sys.exit('%s: nothing was drawn' % kinds)
bad = sum(a != b for a, b in zip(sw, load(name)))
print('%-34s %-7s pixels differing from the Software renderer: %d of %d' % (kinds, name, bad, len(sw)))
sys.exit(bad > int(os.environ.get('SLANT', 0)))
EOF
   done
}

R="${P}_internal_resolution"
SDR="${P}_color_format=24bit"
for kinds in line+gouraud+semi tex+gouraud+window quad+tex+raw+mask+semi \
      dither+line+gouraud dither+quad+tex+gouraud+semi; do
   lane "$kinds" "gl_1x=$R=1x(native)" "vk_1x=$R=1x(native);$SDR"
   PGXP='memory only'
   lane "$kinds" "gl_pgxp=$R=1x(native)" "vk_pgxp=$R=1x(native);$SDR"
   PGXP=
done
for kinds in quad+axis+semi quad+axis+tex+raw+one+flipped+window quad+axis+tex+grey+one+semi+mask; do
   lane "$kinds" "gl_4x=$R=4x" "vk_4x=$R=4x;$SDR"
done
for kinds in quad quad+tex+grey; do
   lane "$kinds" "vk_hdr=$R=1x(native)"
done
# (what lies along a triangle's slanted side has four times the steps)
# (and a pixel's first texel, an eighth of a pixel off, decides: some 600 of
# them are on the other side of it, and from the middle texel 3,000)
for kinds in axis+semi axis+tex+raw+one axis+tex+raw+one+flipped; do
   SLANT=1024
   lane "$kinds" "gl_4x=$R=4x" "vk_4x=$R=4x;$SDR"
   SLANT=0
done
lane axis+tex+raw+one+flipped "gl_1x=$R=1x(native)" "gl_1x24=$R=1x(native);$SDR" \
   "vk_1x=$R=1x(native);$SDR"
PGXP='memory only'
lane axis+tex+raw+one+flipped "gl_pgxp=$R=1x(native)" "vk_pgxp=$R=1x(native);$SDR"
PGXP=
lane quad+axis "vk_hdr4x=$R=4x" "vk_hdrms=$R=1x(native);${P}_msaa=4x"

# With a texture filter OpenGL blends in the shader, from a copy of what is
# drawn on: one copy for all that do not lie on each other, also not the
# halves of a quad that is folded
for kinds in quad+semi quad+semi+folded quad+semi+apart line+semi; do
   lane "$kinds" "gl_blend=$R=1x(native);${P}_filter=bilinear"
done

# llvmpipe with a thread to draw on can give a read what it had drawn so far:
# one run in four here, before the core made it finish first (reads_early)
PGXP='memory only'
export LP_NUM_THREADS=1
lane quad+tex+raw+mask+semi $(for i in 1 2 3 4 5 6 7 8 9 10 11 12; do
   echo "gl_again$i=$R=1x(native)"; done)
unset LP_NUM_THREADS
PGXP=

[ "$fail" = 0 ] || { echo 'prim_lanes: FAIL'; exit 1; }
echo 'prim_lanes: PASS'
