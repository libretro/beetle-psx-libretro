#!/bin/sh
# The PGXP Depth Buffer on OpenGL and Vulkan (gen_depth_exe.py's scene:
# two interpenetrating GTE triangles, then one textured from the frame
# being drawn, so Vulkan carries its depth group across a feedback split).
# With the depth buffer the frames must differ from painter order (the
# path ran), Vulkan must draw them with no validation message, and both
# must draw the same with the GPU thread and with a rollback every frame.
# The equal-depth Vulkan scene also checks the guest's GP0 readback.
# The interpenetrating scene also runs under tools/allocwatch/run.sh.
# Usage: sh tools/pgxp_depth/lanes.sh [core.so]
#   REF=other_core.so: also require the frames of that core.
set -eu
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
P=beetle_psx_hw
mkdir "$OUT/system" "$OUT/save"
head -c 524288 /dev/zero > "$OUT/system/scph5501.bin"
mkdir -p /tmp/vkhost_sys
[ -f /tmp/vkhost_sys/scph5501.bin ] || cp "$OUT/system/scph5501.bin" /tmp/vkhost_sys/
make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
python3 tools/pgxp_depth/gen_depth_exe.py "$OUT/scene.exe"
PGXP="${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled"
PGXP_2X="$PGXP;${P}_internal_resolution=2x"
FRAMES=${FRAMES:-12}

gl()
{
   # $1 core, $2 name, $3 options, then extra environment
   core=$1 name=$2 vars=$3
   shift 3
   env GLHOST_SYSTEM_DIR="$OUT/system" GLHOST_SAVE_DIR="$OUT/save" \
      GLHOST_VARS="${P}_renderer=hardware_gl;$PGXP_2X;$vars" GLHOST_FRAMEHASH=1 "$@" \
      tools/glhost/glhost "$core" "$OUT/scene.exe" - $FRAMES "$OUT/gl_$name" \
      > "$OUT/gl_$name.log" 2>&1 || { cat "$OUT/gl_$name.log"; exit 1; }
   grep -E 'frame [0-9]+ hash [0-9a-f]+$' "$OUT/gl_$name.log" > "$OUT/gl_$name.hash"
   test "$(wc -l < "$OUT/gl_$name.hash")" -eq $FRAMES
}

vk()
{
   core=$1 name=$2 vars=$3
   shift 3
   mkdir -p "$OUT/vk_$name"
   env VKHOST_DUMP_INTERVAL=1 VKHOST_DUMP_RAW=1 \
      VKHOST_VARS="${P}_renderer=hardware_vk;$PGXP_2X;$vars" "$@" \
      tools/vkhost/vkhost "$core" "$OUT/scene.exe" - $FRAMES "$OUT/vk_$name" \
      > "$OUT/vk_$name.log" 2>&1 || { cat "$OUT/vk_$name.log"; exit 1; }
   test "$(ls "$OUT/vk_$name" | grep -c 'raw$')" -eq $FRAMES
   grep -q "0 validation errors, 0 warnings" "$OUT/vk_$name.log" ||
      { grep -m5 -i 'vuid\|validation' "$OUT/vk_$name.log"; exit 1; }
}

same()
{
   if [ -d "$1" ]; then diff -rq "$1" "$2" > /dev/null; else cmp -s "$1" "$2"; fi
}

expect()
{
   # $1 what, $2 $3 captures, $4 same or differ
   if same "$2" "$3"; then r=same; else r=differ; fi
   if [ "$r" != "$4" ]; then
      echo "$1: $(basename "$2") and $(basename "$3") $r" >&2
      exit 1
   fi
}

echo "Logs and captures in $OUT"
ON="${P}_pgxp_depth_buffer=enabled"
OFF="${P}_pgxp_depth_buffer=disabled"
gl "$CORE" off "$OFF"
gl "$CORE" on "$ON"
gl "$CORE" on_rollback "$ON;${P}_cpu_dynarec=execute" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
expect gl "$OUT/gl_on.hash" "$OUT/gl_off.hash" differ
expect gl "$OUT/gl_on.hash" "$OUT/gl_on_rollback.hash" same
vk "$CORE" off "$OFF"
vk "$CORE" on "$ON"
vk "$CORE" on_thread "$ON;${P}_gpu_thread=3"
vk "$CORE" on_rollback "$ON" VKHOST_PREEMPT=1 VKHOST_LIFETIME=1
expect vk "$OUT/vk_on" "$OUT/vk_off" differ
expect vk "$OUT/vk_on" "$OUT/vk_on_thread" same
expect vk "$OUT/vk_on" "$OUT/vk_on_rollback" same
if [ -n "${REF:-}" ]; then
   gl "$REF" ref_on "$ON"
   vk "$REF" ref_on "$ON"
   vk "$REF" ref_off "$OFF"
   expect "gl reference" "$OUT/gl_on.hash" "$OUT/gl_ref_on.hash" same
   expect "vk reference" "$OUT/vk_on" "$OUT/vk_ref_on" same
   expect "vk reference" "$OUT/vk_off" "$OUT/vk_ref_off" same
fi

# A native-read-only split can change which equal-depth triangle wins.
# Check the overlap and both exclusive pixels through guest GP0 readback.
vk_equal_depth()
{
   scene=$1 depth=$2
   name="vk_${scene}_${depth}"
   vars="${P}_renderer=hardware_vk;$PGXP;${P}_internal_resolution=4x;${P}_pgxp_depth_buffer=$depth"
   vars="$vars;${P}_renderer_software_fb=disabled;${P}_compatibility_settings=disabled"
   vars="$vars;${P}_color_format=24bit;${P}_depth=32bpp;${P}_msaa=1x;${P}_filter=nearest"
   vars="$vars;${P}_frame_duping=disabled;${P}_cpu_dynarec=disabled"
   mkdir -p "$OUT/$name"
   env VKHOST_SYSTEM_DIR="$OUT/system" VKHOST_SAVE_DIR="$OUT/save" \
      VKHOST_NEGOTIATION=1 VKHOST_RAM_OUT="$OUT/$name.ram:80000:c" VKHOST_DUMP_INTERVAL=6 \
      VKHOST_VARS="$vars" \
      tools/vkhost/vkhost "$CORE" "$OUT/$scene.exe" - 6 "$OUT/$name" \
      > "$OUT/$name.log" 2>&1 || { cat "$OUT/$name.log"; exit 1; }
   grep -q "done: 6 frames run, 6 valid, 0 validation errors, 0 warnings" "$OUT/$name.log" \
      || { cat "$OUT/$name.log"; exit 1; }
   python3 - "$OUT/$name.ram" <<'PY'
import struct
import sys
from pathlib import Path

actual = tuple(word & 0xffff for word in struct.unpack("<3I", Path(sys.argv[1]).read_bytes()))
expected = (0x03e0, 0x001f, 0x03e0)
if actual != expected:
    sys.exit(f"{sys.argv[1]}: GP0 overlap and exclusive pixels {actual}, expected {expected}")
PY
}

python3 tools/pgxp_depth/gen_depth_exe.py "$OUT/equal.exe" equal
python3 tools/pgxp_depth/gen_depth_exe.py "$OUT/nearer.exe" nearer
vk_equal_depth equal enabled
vk_equal_depth equal disabled
vk_equal_depth nearer enabled

echo "pgxp_depth: ok"
