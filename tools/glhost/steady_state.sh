#!/bin/sh
# Steady-state resource lanes for the OpenGL renderer: after warm-up, a
# frame must not re-specify buffers (glBufferData) or create GL objects.
# glhost counts both and reports how many fell in the second half of the
# run. Indices go through a ring that only re-specifies when it wraps, and
# the Display Transform's uniform buffer only when its contents change, so
# every display path must stay at (nearly) zero: per-flush or per-draw
# re-specification shows up as hundreds. Buffer maps that may wait for the
# GPU (no GL_MAP_UNSYNCHRONIZED_BIT) are held to one per frame: only the
# command vertex ring's wrap takes one, and a per-draw map shows up as
# thousands. The rollback lanes read VRAM back every frame; with a float
# (HDR) or byte (32 bpp) target the words are packed on the GPU, so they
# read back no more than the 16-bit target does (within a tenth). No lane
# may link a GL program inside retro_run: the copy, readback packing, cable
# and HDR post programs are built with the renderer or on an option change
# (the live lane switches the cable and HDR post on mid-run). An Internal
# GPU Resolution change under a still 32 bpp picture (1x to 3x) carries
# the scaled image over on the GPU: nothing read back, the picture kept to
# the pixel rather than cut to 15 bits.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/glhost/steady_state.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/gl_steady_state
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=600
LIMIT=16

make -s -C tools/glhost glhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" drawarea feedback

fail=0
while IFS='|' read -r name preempt vars at; do
   [ -n "$name" ] || continue
   scrgb=; [ "$name" = rollback_hdr ] && scrgb=1
   env ${preempt:+GLHOST_PREEMPT=$preempt} ${scrgb:+HOST_HDR_SCRGB=1} ${at:+GLHOST_VARS_AT=$at} GLHOST_VARS="${P}_renderer=hardware_gl;$vars" \
      tools/glhost/glhost "$CORE" "$OUT/frame.exe" - "$FRAMES" "$OUT/$name" \
      > "$OUT/$name.log" 2>&1 || { cat "$OUT/$name.log"; exit 1; }
   r=$(sed -n 's/.*steady state: \([0-9]*\) buffer re-specifications.*/\1/p' "$OUT/$name.log")
   o=$(sed -n 's/.*re-specifications, \([0-9]*\) GL objects.*/\1/p' "$OUT/$name.log")
   printf '%-10s %s buffer re-specifications, %s objects created in the last %d frames\n' \
      "$name" "${r:-?}" "${o:-?}" $((FRAMES / 2))
   if [ -z "$r" ] || [ -z "$o" ] || [ "$r" -gt "$LIMIT" ] || [ "$o" -gt "$LIMIT" ]; then
      fail=1
   fi
   l=$(sed -n 's/.*programs: \([0-9]*\) linked in frames.*/\1/p' "$OUT/$name.log")
   printf '%-10s %s programs linked in frames\n' "$name" "${l:-?}"
   if [ "${l:-1}" != 0 ]; then
      fail=1
   fi
   m=$(sed -n 's/.*steady state: \([0-9]*\) synchronized buffer maps.*/\1/p' "$OUT/$name.log")
   printf '%-10s %s synchronized buffer maps in the last %d frames\n' \
      "$name" "${m:-?}" $((FRAMES / 2))
   if [ -z "$m" ] || [ "$m" -gt $((FRAMES / 2)) ]; then
      fail=1
   fi
   b=$(sed -n 's/.*steady state: \([0-9]*\) bytes read back.*/\1/p' "$OUT/$name.log")
   case "$name" in
   rollback) base_read=$b ;;
   rollback_*)
      printf '%-10s %s bytes read back, %s with the 16-bit target\n' "$name" "$b" "$base_read"
      if [ -z "$b" ] || [ $((b * 10)) -gt $((base_read * 11)) ]; then
         fail=1
      fi ;;
   esac
done <<LANES
plain||
4x||${P}_internal_resolution=4x
switch3||${P}_internal_resolution=2x|300:${P}_internal_resolution=3x
hdr_aces2||${P}_color_format=30bit_hdr;${P}_hdr_display_transform=aces2full
hdr_post||${P}_color_format=30bit_hdr;${P}_hdr_bloom=standard;${P}_hdr_chromatic=heavy
composite||${P}_video_cable=composite
live||${P}_color_format=30bit_hdr|200:${P}_video_cable=svideo;250:${P}_hdr_bloom=standard;300:${P}_video_cable=rf
rollback|2|${P}_renderer_software_fb=disabled
rollback_hdr|2|${P}_renderer_software_fb=disabled;${P}_color_format=64bit_scrgb
rollback_32|2|${P}_renderer_software_fb=disabled;${P}_depth=32bpp
LANES

python3 tools/glhost/gen_copy_exe.py "$OUT/still.exe"
GLHOST_VARS="${P}_renderer=hardware_gl;${P}_internal_resolution=1x;${P}_depth=32bpp" \
   GLHOST_VARS_AT="90:${P}_internal_resolution=3x" \
   tools/glhost/glhost "$CORE" "$OUT/still.exe" - 150 "$OUT/rescale" \
   > "$OUT/rescale.log" 2>&1 || { cat "$OUT/rescale.log"; exit 1; }
b=$(sed -n 's/.*steady state: \([0-9]*\) bytes read back.*/\1/p' "$OUT/rescale.log")
printf '%-10s %s bytes read back across the switch\n' rescale "${b:-?}"
[ "${b:-1}" = 0 ] || fail=1
python3 - "$OUT/rescale/frame_0060.ppm" "$OUT/rescale/frame_0150.ppm" <<'EOF' || fail=1
import sys
def ppm(p):
    d = open(p, 'rb').read(); parts = d.split(b'\n', 3)
    w, h = map(int, parts[1].split()); return w, h, parts[3]
w1, h1, a = ppm(sys.argv[1]); w2, h2, b = ppm(sys.argv[2])
if (w2, h2) != (3 * w1, 3 * h1):
    print('rescale    not drawn at 3x: %dx%d' % (w2, h2)); sys.exit(1)
diff = sum(a[3 * (y * w1 + x):3 * (y * w1 + x) + 3] !=
           b[3 * (3 * y * w2 + 3 * x):3 * (3 * y * w2 + 3 * x) + 3]
           for y in range(h1) for x in range(w1))
print('rescale    %d of %d pixels changed across the switch' % (diff, w1 * h1))
sys.exit(1 if diff else 0)
EOF
[ "$fail" = 0 ] || exit 1
echo "glhost: steady state lanes passed"
