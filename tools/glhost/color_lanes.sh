#!/bin/sh
# Hardware color lanes for the OpenGL renderer, run headless through glhost
# (surfaceless EGL; llvmpipe works). Content is gen_color_exe.py; each run
# dumps VRAM (0,0)-(255,255) as the content reads it back through GP0(C0h).
#
#   1. Software renderer: the reference.
#   2. GL 1x, software framebuffer off: every native average cell equals
#      (S + D) >> 1 and the triangle matches the reference.
#   3. As 2, on a driver without glProvokingVertex (GL 3.0/3.1): the
#      renderer must not call it and the native planes still hold.
#   4. GL 4x with the software framebuffer on, switched to 2x mid-run: the
#      framebuffer rebuild must keep the software VRAM, so the triangle
#      still matches the reference.
#   5. A picture drawn on itself again and again, a little darker, a little
#      lighter and as it is, on Vulkan too: black, white and as it was, in
#      HDR as without it.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/color_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT=/tmp/glhost_color_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=300

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/glhost/gen_color_exe.py "$OUT/color.exe"

run()
{
   # $1 name, $2 GLHOST_VARS, $3 GLHOST_VARS_AT, $4 GLHOST_HIDE_PROCS
   GLHOST_VARS="$2" GLHOST_VARS_AT="$3" GLHOST_HIDE_PROCS="$4" \
   GLHOST_RAM_OUT="$OUT/$1.bin:100000:20000" \
      tools/glhost/glhost "$CORE" "$OUT/color.exe" - "$FRAMES" "$OUT/$1" \
      2> "$OUT/$1.log" || { cat "$OUT/$1.log"; exit 1; }
}

run sw "${P}_renderer=software" ""
run gl1x "${P}_renderer_software_fb=disabled" ""
run gl30 "${P}_renderer_software_fb=disabled" "" glProvokingVertex
run gl4to2 "${P}_internal_resolution=4x" "150:${P}_internal_resolution=2x"

python3 - "$OUT" <<'EOF'
import struct, sys
out = sys.argv[1]
def load(name):
    d = open('%s/%s.bin' % (out, name), 'rb').read()
    return struct.unpack('<%dH' % (len(d) // 2), d)
ref = load('sw')
def average_wrong(v):
    bad = 0
    for s in range(32):
        for d in range(32):
            w = v[(s * 4 + 1) * 256 + d * 4 + 1]
            e = (s + d) >> 1
            bad += (w & 31, (w >> 5) & 31, (w >> 10) & 31) != (e, e, e)
    return bad
def triangle_diff(v):
    return sum(1 for y in range(256) for x in range(128, 256)
               if v[y * 256 + x] != ref[y * 256 + x])
fail = 0
for name, check_average in (('sw', True), ('gl1x', True), ('gl30', True),
                            ('gl4to2', False)):
    v = load(name)
    a = average_wrong(v) if check_average else 0
    t = triangle_diff(v)
    ok = a == 0 and t == 0
    fail |= not ok
    print('%-7s average cells wrong: %4d  triangle pixels differing: %5d  %s'
          % (name, a, t, 'OK' if ok else 'FAIL'))
sys.exit(1 if fail else 0)
EOF

python3 tools/glhost/gen_picture_exe.py "$OUT/fade.exe" fade
fail=0
for how in "24bit;${P}_internal_resolution=2x" "30bit_hdr;${P}_internal_resolution=1x(native)" \
      "30bit_hdr;${P}_internal_resolution=2x" "64bit_scrgb;${P}_internal_resolution=2x"; do
   vars="${P}_pgxp_mode=disabled;${P}_dither_mode=disabled;${P}_renderer_software_fb=disabled;${P}_color_format=$how"
   GLHOST_DUMP_INTERVAL=24 GLHOST_VARS="$vars" tools/glhost/glhost "$CORE" \
      "$OUT/fade.exe" - 24 "$OUT/fade_gl" > "$OUT/fade.log" 2>&1 || { tail -5 "$OUT/fade.log"; exit 1; }
   VKHOST_DUMP_INTERVAL=24 VKHOST_VARS="$vars;${P}_renderer=hardware_vk" tools/vkhost/vkhost "$CORE" \
      "$OUT/fade.exe" - 24 "$OUT/fade_vk" > "$OUT/fade.log" 2>&1 || { tail -5 "$OUT/fade.log"; exit 1; }
   for on in gl vk; do
      python3 - "$OUT/fade_$on/frame_0024.ppm" "$on, $how" <<'EOF' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
w, h = (int(v) for v in d.split(None, 3)[1:3])
d = d[len(d) - w * h * 3:]
s = h // 240
at = lambda y: [d[(y * s * w + (i * 16 + 8) * s) * 3 + 1] for i in range(16)]
was, darker, lighter, same = at(20), at(60), at(110), at(160)
bad = []
if max(darker) > 1: bad.append('the fade ends at %d' % max(darker))
if max(lighter) > max(was) + 3 or min(lighter[8:]) < max(was) - 3: bad.append('white is %d and drawn lighter %d to %d' % (max(was), min(lighter[8:]), max(lighter)))
if any(b < a - 1 for a, b in zip(was, lighter)): bad.append('shades get darker drawn lighter: %s, %s' % (was, lighter))
if any(abs(a - b) > 1 for a, b in zip(was, same)): bad.append('what is drawn as it is changes: %s, %s' % (was, same))
print('drawn on itself, %s: %s' % (sys.argv[2], '; '.join(bad) or 'black, white and as it was'))
sys.exit(bool(bad))
EOF
   done
done
[ "$fail" = 0 ] || { echo 'color_lanes: FAIL'; exit 1; }
