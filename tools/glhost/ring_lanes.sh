#!/bin/sh
# OpenGL's vertices and indices, in buffers mapped once (rhi/rhi_gl_ring.h).
#
#   sh tools/glhost/ring_lanes.sh [core.so]
#
# First the header alone against a GPU that finishes nothing it is not waited
# for (tools/gl_ring/gl_ring_test.c). Then the core, which must draw the same
# pictures with those buffers as with a map for each draw (BEETLE_GL_MAP_EACH),
# on the default driver and, where Mesa has it, on zink with GL on a thread of
# its own, where draws read their vertices long after they were issued. No GL
# errors either way. (Zink's pictures are held to the default driver's: Mesa
# 25.2's own are wrong with a map for each draw, on selfread, also when the GPU
# is made to finish before the buffer comes round.) core.so: built with
# HAVE_HW=1.
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
[ -f "$CORE" ] || { echo "no core at $CORE (make HAVE_HW=1)"; exit 1; }
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fail=0
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -Wno-long-long -Wno-unused-function -O1 -g \
   -fsanitize=address,undefined -Ilibretro-common/include \
   tools/gl_ring/gl_ring_test.c -o "$T/ring"
"$T/ring" || fail=1

make -s -C tools/glhost glhost
mkdir -p "$T/sys" "$T/save"
python3 tools/rhi_coherence/gen_frame_exe.py "$T/frame.exe" drawarea feedback
python3 tools/vkhost/gen_semi_exe.py "$T/semi.exe"
python3 tools/rhi_coherence/gen_frame_exe.py "$T/selfread.exe" drawarea static selfread
P=beetle_psx_hw
run() {
   GLHOST_SYSTEM_DIR="$T/sys" GLHOST_SAVE_DIR="$T/save" GLHOST_DUMP_INTERVAL=5 \
      GLHOST_VARS="${P}_renderer=hardware_gl;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x" \
      env $2 tools/glhost/glhost "$CORE" "$T/$3.exe" - 90 "$T/$1" > "$T/$1.log" 2>&1
}
for driver in default zink; do
   E="A=1"
   [ "$driver" = zink ] &&
      E="LIBGL_ALWAYS_SOFTWARE=1 MESA_LOADER_DRIVER_OVERRIDE=zink mesa_glthread=true"
   for content in frame semi selfread; do
      n="${driver}_$content"
      if ! run "$n" "$E" "$content"; then
         [ "$driver" = zink ] && { echo "zink: not here"; break; }
         tail -5 "$T/$n.log"; echo "$n: glhost failed"; exit 1
      fi
      if [ "$driver" = zink ] && ! grep -q "| zink" "$T/$n.log"; then
         echo "zink: not here"
         break
      fi
      ref="default_${content}_each"
      [ "$driver" = zink ] || run "$ref" "$E BEETLE_GL_MAP_EACH=1" "$content"
      if ! grep -q "index buffers: mapped once" "$T/$n.log"; then
         echo "$n: this driver has no buffers to map once"
         fail=1
      elif ! grep -q "index buffers: mapped for each draw" "$T/$ref.log"; then
         echo "$n: BEETLE_GL_MAP_EACH had no effect"
         fail=1
      elif grep -qi "GL error\|GL_INVALID" "$T/$n.log"; then
         grep -i "GL error\|GL_INVALID" "$T/$n.log" | head -3
         fail=1
      elif [ "$(cat "$T/$n"/*.ppm | cksum)" = "$(cat "$T/$ref"/*.ppm | cksum)" ] &&
            [ "$(cat "$T/$n"/*.ppm | tr -d '\000' | wc -c)" -gt 100000 ]; then
         echo "$n: same pictures"
      else
         echo "$n: other pictures, or none"
         fail=1
      fi
   done
done
[ "$fail" = 0 ] || exit 1
echo "ring_lanes: PASS"
