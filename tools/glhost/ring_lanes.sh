#!/bin/sh
# OpenGL's vertices, indices and uploads, in buffers mapped once
# (rhi/rhi_gl_ring.h).
#
#   sh tools/glhost/ring_lanes.sh [core.so]
#
# First the header alone against a GPU that finishes nothing it is not waited
# for (tools/gl_ring/gl_ring_test.c). Then the core, which must draw the same
# pictures with those buffers as with a map for each draw and uploads from its
# own memory (BEETLE_GL_MAP_EACH), on the default driver and, where Mesa has
# it, on zink with GL on a thread of its own, where the GPU reads the buffers
# long after the call. No GL errors, and no draw with its target bound to a
# unit that its program samples (GLHOST_LOOP_CHECK). Zink runs without its
# render pass optimization (norp): with it Mesa 25.2 draws selfread wrong when
# frames queue up, from the same calls that llvmpipe draws right. core.so:
# built with HAVE_HW=1.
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
python3 tools/rhi_coherence/gen_keep_exe.py "$T/upload.exe" draw tri fill copy upload
P=beetle_psx_hw
run() {
   GLHOST_SYSTEM_DIR="$T/sys" GLHOST_SAVE_DIR="$T/save" GLHOST_DUMP_INTERVAL=5 \
      GLHOST_VARS="${P}_renderer=hardware_gl;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x;$VARS" \
      env $2 tools/glhost/glhost "$CORE" "$T/$3.exe" - 90 "$T/$1" > "$T/$1.log" 2>&1
}
# A replacement pack for the texture that hd.exe uploads: dumped, then made
# 4x as large (tools/tt_replace/hd_upload.sh does so for Vulkan)
HD="${P}_track_textures=enabled;${P}_hd_caching_method=lazy_sync"
mkdir -p "$T/hd"
python3 tools/rhi_coherence/gen_frame_exe.py "$T/hd/hd.exe" static
VARS="$HD;${P}_dump_textures=enabled;${P}_replace_textures=disabled"
run native "A=1" hd/hd
python3 tools/tt_replace/make_pack.py "$T/hd/hd-texture-dump" "$T/hd/hd-texture-replacements" > /dev/null
for driver in default zink; do
   E="A=1"
   [ "$driver" = zink ] &&
      E="LIBGL_ALWAYS_SOFTWARE=1 MESA_LOADER_DRIVER_OVERRIDE=zink ZINK_DEBUG=norp mesa_glthread=true"
   for content in frame semi selfread upload hd; do
      VARS=
      exe=$content
      [ "$content" = hd ] && { exe=hd/hd; VARS="$HD;${P}_replace_textures=enabled"; }
      n="${driver}_$content"
      if ! run "$n" "$E" "$exe"; then
         [ "$driver" = zink ] && { echo "zink: not here"; break; }
         tail -5 "$T/$n.log"; echo "$n: glhost failed"; exit 1
      fi
      if [ "$driver" = zink ] && ! grep -q "| zink" "$T/$n.log"; then
         echo "zink: not here"
         break
      fi
      ref="default_${content}_each"
      [ "$driver" = zink ] ||
         run "$ref" "$E BEETLE_GL_MAP_EACH=1 GLHOST_LOOP_CHECK=1" "$exe"
      if ! grep -q "index buffers: mapped once" "$T/$n.log"; then
         echo "$n: this driver has no buffers to map once"
         fail=1
      elif ! grep -q "index buffers: mapped for each draw" "$T/$ref.log"; then
         echo "$n: BEETLE_GL_MAP_EACH had no effect"
         fail=1
      elif [ "$content" = hd ] && cmp -s "$T/$n/frame_0090.ppm" "$T/native/frame_0090.ppm"; then
         echo "$n: the replacement pack was not used"
         fail=1
      elif grep "feedback loop" "$T/$ref.log"; then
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
# The same check with what else is drawn on the way to the screen
while IFS='|' read -r name vars; do
   GLHOST_LOOP_CHECK=1 GLHOST_SYSTEM_DIR="$T/sys" GLHOST_SAVE_DIR="$T/save" \
      GLHOST_VARS="${P}_renderer=hardware_gl;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x;$vars" \
      tools/glhost/glhost "$CORE" "$T/selfread.exe" - 20 "$T/loop_$name" > "$T/loop_$name.log" 2>&1 ||
      { tail -5 "$T/loop_$name.log"; echo "$name: glhost failed"; exit 1; }
   if grep "feedback loop" "$T/loop_$name.log"; then
      fail=1
   else
      echo "$name: no target sampled"
   fi
done <<LANES
msaa|${P}_msaa=4x
smooth|${P}_adaptive_smoothing=enabled
hdr|${P}_color_format=30bit_hdr;${P}_hdr_bloom=intense
cable|${P}_video_cable=composite
LANES
[ "$fail" = 0 ] || exit 1
echo "ring_lanes: PASS"
