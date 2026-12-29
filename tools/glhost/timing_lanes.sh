#!/bin/sh
# Emulated GPU timing lanes: the GPU's busy time a game sees does not
# depend on the renderer, the Software Framebuffer option, PGXP or Line
# Render. Content is the gpu_thread probe
# (tools/gpu_thread/gpu_thread_test.c), which counts its waits for the
# GPU's DMA into RAM and draws lines as one-pixel-wide triangles; every lane
# runs with the core's default options, Line Render on among them, and
# must count what the software renderer without PGXP and without Line
# Render counts.
#
#   sw         software renderer, without and with PGXP, and without Line
#              Render
#   gl*, vk*   OpenGL and Vulkan, software framebuffer on and off, at 1x
#              and 2x, with and without PGXP
#
# With gen_time_exe.py's quads, which keep the texture cache full, a
# savestate saved and loaded at every frame, or gone back to as Run-Ahead
# does, leaves the time as it is on each of them (*_save, *_back).
#
# usage: tools/glhost/timing_lanes.sh [hw core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/glhost_timing_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=24
WAITS="F0000:4"

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
${CC:-cc} -std=c89 -pedantic -Wall -Wno-long-long -O1 \
   -Ilibretro-common/include -o "$OUT/gpu_thread_test" \
   tools/gpu_thread/gpu_thread_test.c -ldl
(cd "$OUT" && ./gpu_thread_test probe)
EXE="$OUT/gpu_thread_probe.exe"

gl()
{
   # $1 name, $2 GLHOST_VARS
   GLHOST_VARS="$2" GLHOST_RAM_OUT="$OUT/$1.bin:$WAITS" \
      tools/glhost/glhost "$CORE" "$EXE" - "$FRAMES" "$OUT/$1" \
      2> "$OUT/$1.log" || { cat "$OUT/$1.log"; exit 1; }
}
vk()
{
   # $1 name, $2 VKHOST_VARS
   VKHOST_VARS="${P}_renderer=hardware_vk;$2" VKHOST_RAM_OUT="$OUT/$1.bin:$WAITS" \
      tools/vkhost/vkhost "$CORE" "$EXE" - "$FRAMES" "$OUT/$1" \
      > "$OUT/$1.log" 2>&1 || { cat "$OUT/$1.log"; exit 1; }
}

OFF="${P}_renderer_software_fb=disabled"
ON="${P}_renderer_software_fb=enabled"
PGXP="${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled"
X2="${P}_internal_resolution=2x"
gl sw_noline "${P}_renderer=software;${P}_line_render=disabled"
gl sw        "${P}_renderer=software"
gl swpgxp    "${P}_renderer=software;$PGXP"
gl gl_on     "$ON"
gl gl_off    "$OFF"
gl gl_off2x  "$OFF;$X2"
gl gl_onpgxp "$ON;$PGXP"
gl gl_offpgxp "$OFF;$PGXP"
vk vk_on     "$ON"
vk vk_off    "$OFF"
vk vk_off2x  "$OFF;$X2"
vk vk_offpgxp "$OFF;$PGXP"

# the quads, with a state saved and loaded (1), or gone back to (2)
python3 tools/glhost/gen_time_exe.py "$OUT/time.exe"
EXE="$OUT/time.exe"
WAITS="F0000:8"
gl quads      "${P}_renderer=software"
for w in 1:save 2:back; do
   GLHOST_PREEMPT=${w%%:*}
   export GLHOST_PREEMPT
   gl "sw_${w#*:}"      "${P}_renderer=software"
   gl "gl_on_${w#*:}"   "$ON"
   gl "gl_off_${w#*:}"  "$OFF"
   gl "gl_2x_${w#*:}"   "$OFF;$X2"
done
unset GLHOST_PREEMPT
VKHOST_PREEMPT=1
export VKHOST_PREEMPT
vk vk_on_back  "$ON"
vk vk_off_back "$OFF"
unset VKHOST_PREEMPT

waits() { od -An -tu4 "$OUT/$1.bin" | sed 's/^ *//;s/  */ /g'; }
fail=0
check()
{
   # $1 reference, then the lanes that must match it
   r=$1; ref=$(waits "$r"); shift
   for n in "$@"; do
      got=$(waits "$n")
      if [ "$got" = "$ref" ]; then
         printf '%-11s waits %s  OK\n' "$n" "$got"
      else
         printf '%-11s waits %s, %s %s  FAIL\n' "$n" "$got" "$r" "$ref"
         fail=1
      fi
   done
}
check sw_noline sw swpgxp gl_on gl_off gl_off2x vk_on vk_off vk_off2x gl_onpgxp \
   gl_offpgxp vk_offpgxp
check quads sw_save gl_on_save gl_off_save gl_2x_save sw_back gl_on_back \
   gl_off_back gl_2x_back vk_on_back vk_off_back
[ "$fail" = 0 ] && echo "timing_lanes: PASS" || echo "timing_lanes: FAIL"
exit $fail
