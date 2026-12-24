#!/bin/sh
# Primitive order lanes for the OpenGL renderer, run headless through
# glhost. Content is gen_order_exe.py: rectangles over each other in every
# mix of the state that batches are made by, read back through GP0(C0h).
#
# The renderer puts a primitive with an earlier batch when what it is moved
# past does not matter to it (gl_renderer_find_batch). The Software
# renderer draws in order, and at native resolution VRAM must be the same.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/order_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/glhost_order_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=120

make -s -C tools/glhost glhost
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/glhost/gen_order_exe.py "$OUT/order.exe"

run()
{
   # $1 name, $2 GLHOST_VARS
   GLHOST_VARS="$2" GLHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
      tools/glhost/glhost "$CORE" "$OUT/order.exe" - "$FRAMES" "$OUT/$1" \
      2> "$OUT/$1.log" || { cat "$OUT/$1.log"; exit 1; }
}

run sw "${P}_renderer=software"
run gl "${P}_renderer_software_fb=disabled;${P}_internal_resolution=1x(native);${P}_dither_mode=disabled"

python3 - "$OUT" <<'EOF'
import struct, sys
def load(name):
    d = open('%s/%s.bin' % (sys.argv[1], name), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
sw, gl = load('sw'), load('gl')
if len(set(sw)) < 100:
    sys.exit('order_lanes: FAIL (nothing was drawn)')
bad = sum(a != b for a, b in zip(sw, gl))
print('pixels differing from the Software renderer: %d of %d' % (bad, len(sw)))
if bad:
    sys.exit('order_lanes: FAIL')
print('order_lanes: PASS')
EOF
