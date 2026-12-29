#!/bin/sh
# Drawing mixed with everything else that touches VRAM, on the hardware
# renderers, run headless through glhost and vkhost. Content is
# gen_mix_exe.py: random primitives among fills, copies, uploads and changes
# of the drawing area, with textures and palettes taken from what was drawn,
# read back through GP0(C0h) with the software framebuffer off. At native
# resolution VRAM must be as the Software renderer leaves it: with HDR
# output, 32 bpp and a texture filter too, as far as those leave the colours
# alone (which pixels are drawn, and the texel each has, they never change).
#
# The same content drawn over and over, with a savestate taken and gone back
# to at every frame (as Preemptive Frames does, with ordinary states and in
# the managed context), or saved and loaded on the spot, leaves the same
# VRAM as without.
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
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
fail=0

# lane <kinds> <seed> [gl] [vk], with the options in WITH
WITH=
lane()
{
   kinds="$1"
   seed="$2"
   shift 2
   python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$kinds" "$seed"
   opts="${P}_renderer_software_fb=disabled;${P}_internal_resolution=1x(native);"
   # (each option once: the hosts differ in which of two they take)
   case "$WITH" in
      color_format*) opts="$opts${P}_filter=nearest" ;;
      filter*)       opts="$opts${P}_color_format=24bit" ;;
      pgxp_mode*)    opts="$opts${P}_filter=nearest;${P}_color_format=24bit" ;;
      *)             opts="$opts${P}_filter=nearest;${P}_color_format=24bit" ;;
   esac
   case "$WITH" in pgxp_mode*) ;; *) opts="$opts;${P}_pgxp_mode=disabled" ;; esac
   [ -z "$WITH" ] || opts="$opts;${P}_$WITH"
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
   python3 - "$OUT" "$kinds, seed $seed${WITH:+, $WITH}" "$@" <<'EOF' || fail=1
import os, struct, sys
out, what = sys.argv[1:3]
off = os.environ.get('OFF', '')
def load(n):
    d = open('%s/%s.bin' % (out, n), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
sw, wrong = load('sw'), 0
if len(set(sw)) < 50:
    sys.exit('%s: nothing was drawn' % what)
for r in sys.argv[3:]:
    if off:
        def level(a, b):
            d = [(b >> k & 31) - (a >> k & 31) for k in (0, 5, 10)]
            return min(d) < -1 or (off == 'near' and max(d) > 1) or (a ^ b) >> 15
        bad = sum(a != b and level(a, b) != 0 for a, b in zip(sw, load(r)))
    else:
        bad = sum(a != b for a, b in zip(sw, load(r)))
    print('%s %s: pixels %s the Software renderer: %d of %d' % (r, what,
        {'near': 'more than a level off', 'darker': 'more than a level darker than'}.get(off,
            'differing from'), bad, len(sw)))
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

# colours kept as wide as they are, but not those a blend makes
WITH=color_format=30bit_hdr
lane line 3 gl vk
lane tex 3 gl vk
# (the target holds a mask bit of 2 where the texel's and the GPU's meet)
lane tex+mask+load+fill 1 gl vk
lane rects+tex+mask+copy+load+fill+self+selfclut 1 gl vk
lane rects+tex+mask+copy+load+fill+self+selfclut 3 gl vk
export OFF=near
lane tex+gouraud+mask 3 gl vk
# a quad whose halves overlap subtracts twice there
export NP=47
lane gouraud+semi 5 gl vk
unset NP
# what is subtracted under the mask bit ends at zero, for what is added next;
# sums over white stay (and are brighter for it)
OFF=darker
lane tex+mask+semi 5 gl vk
lane rects+tex+mask+semi 8 gl vk
unset OFF
WITH=depth=32bpp
lane line 3 gl vk
lane rects+copy+fill+load 3 gl vk
# a filter finds a rectangle's own texels where a pixel is a texel, and has
# nothing to do with what has no texture
for f in 3-point bilinear xBR SABR; do
   WITH=filter=$f
   lane line 3 gl vk
   lane rects+tex+mask 2 gl vk
done
WITH=filter=bilinear
lane line+gouraud+dither 3 gl vk
# what is kept from the filter is the console's, blended or not
for f in 3-point bilinear JINC2 xBR SABR; do
   WITH="filter=$f;${P}_filter_exclude_sprite=all"
   lane rects+tex+semi+mask+copy+load+fill+self 2 gl vk
   WITH="$WITH;${P}_filter_exclude_2d_polygon=all"
   lane flat2d+tex+semi+mask 2 gl vk
done
# PGXP has nothing on any of these, so they are the console's
WITH="pgxp_mode=memory only"
lane tex 3 gl vk
lane gouraud 3 gl vk
lane "$ALL" 1 gl vk
WITH="pgxp_mode=memory + CPU"
lane tex+gouraud+line+rects+semi+dither 3 gl vk
WITH=

# states <name> <reference, or - to make one> <gl|vk> <resolution> [VAR=value...]
states()
{
   name="$1"
   ref="$2"
   host="$3"
   opts="${P}_renderer_software_fb=${SWFB:-disabled};${P}_pgxp_mode=disabled;${P}_internal_resolution=$4;${P}_color_format=24bit;${P}_dither_mode=1x(native)"
   shift 4
   rm -f "$OUT/$name.bin"
   if [ "$host" = vk ]; then
      env "$@" VKHOST_VARS="$opts;${P}_renderer=hardware_vk" VKHOST_RAM_OUT="$OUT/$name.bin:100000:20000" \
         tools/vkhost/vkhost "$CORE" "$OUT/mix.exe" - 20 "$OUT/$name"
   else
      env "$@" GLHOST_VARS="$opts;${P}_renderer=hardware_gl" GLHOST_RAM_OUT="$OUT/$name.bin:100000:20000" \
         tools/glhost/glhost "$CORE" "$OUT/mix.exe" - 20 "$OUT/$name"
   fi > "$OUT/$name.log" 2>&1 || { cat "$OUT/$name.log"; exit 1; }
   [ "$ref" != - ] || return 0
   if cmp -s -n 131072 "$OUT/$ref.bin" "$OUT/$name.bin"; then
      echo "states: $name leaves the VRAM of $ref"
   else
      echo "states: $name leaves other VRAM than $ref: $(cmp -l -n 131072 "$OUT/$ref.bin" "$OUT/$name.bin" 2>/dev/null | wc -l) bytes"
      fail=1
   fi
}
python3 tools/glhost/gen_mix_exe.py "$OUT/mix.exe" "$ALL+again" 1
rm -f "$OUT"/*.bin
GLHOST_VARS="${P}_renderer=software;${P}_dither_mode=1x(native)" GLHOST_RAM_OUT="$OUT/sw.bin:100000:20000" \
   tools/glhost/glhost "$CORE" "$OUT/mix.exe" - 20 "$OUT/sw" > "$OUT/sw.log" 2>&1 || { cat "$OUT/sw.log"; exit 1; }
N="1x(native)"
states gl          sw   gl "$N"
states gl_preempt  sw   gl "$N" GLHOST_PREEMPT=2
states vk          sw   vk "$N"
states vk_preempt  sw   vk "$N" VKHOST_PREEMPT=1
states vk_managed  sw   vk "$N" VKHOST_PREEMPT=1 VKHOST_LIFETIME=1
# the software framebuffer, which the GPU thread is still drawing into when
# a state is loaded: with a managed one the rest is dropped
SWFB=enabled
states gl_fb_preempt sw gl "$N" GLHOST_PREEMPT=2
states gl_fb_managed sw gl "$N" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
states vk_fb_preempt sw vk "$N" VKHOST_PREEMPT=1
states vk_fb_managed sw vk "$N" VKHOST_PREEMPT=1 VKHOST_LIFETIME=1
SWFB=
states vk_reload   sw   vk "$N" VKHOST_RELOAD=1
states gl2x        -    gl 2x
states gl2x_managed gl2x gl 2x GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
states vk2x        -    vk 2x
states vk2x_managed vk2x vk 2x VKHOST_PREEMPT=1 VKHOST_LIFETIME=1

[ "$fail" = 0 ] || { echo 'mix_lanes: FAIL'; exit 1; }
echo 'mix_lanes: PASS'
