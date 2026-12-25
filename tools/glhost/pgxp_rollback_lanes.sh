#!/bin/sh
# PGXP under rollback, on OpenGL and Vulkan: gen_motion_exe.py's
# pgxp-rollback scene draws a GTE packet built in an earlier frame and a
# vertex the vertex cache answers for, at 4x with PGXP on. Rolled back by
# one frame every frame, managed savestates must draw what uninterrupted
# play draws; ordinary ones lose the PGXP state and must not, or the scene
# does not depend on what is being checked.
# Usage: sh tools/glhost/pgxp_rollback_lanes.sh [core.so]
set -eu
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
P=beetle_psx_hw
mkdir "$OUT/system" "$OUT/save"
head -c 524288 /dev/zero > "$OUT/system/scph5501.bin"
# vkhost takes its BIOS from here
mkdir -p /tmp/vkhost_sys
[ -f /tmp/vkhost_sys/scph5501.bin ] || cp "$OUT/system/scph5501.bin" /tmp/vkhost_sys/
make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
python3 tools/upscaler/gen_motion_exe.py "$OUT/scene.exe" pgxp-rollback
PGXP="${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_vertex=enabled"
FRAMES=60

gl()
{
   name=$1
   vars=$2
   shift 2
   env GLHOST_SYSTEM_DIR="$OUT/system" GLHOST_SAVE_DIR="$OUT/save" \
      GLHOST_VARS="${P}_renderer=hardware_gl;${P}_internal_resolution=4x;$vars" \
      GLHOST_FRAMEHASH=1 "$@" \
      tools/glhost/glhost "$CORE" "$OUT/scene.exe" - $FRAMES "$OUT/gl_$name" \
      > "$OUT/gl_$name.log" 2>&1
   grep -E 'frame [0-9]+ hash [0-9a-f]+$' "$OUT/gl_$name.log" > "$OUT/gl_$name.hash"
   test "$(wc -l < "$OUT/gl_$name.hash")" -eq $FRAMES
}

vk()
{
   name=$1
   vars=$2
   shift 2
   mkdir -p "$OUT/vk_$name"
   env VKHOST_DUMP_INTERVAL=1 VKHOST_DUMP_RAW=1 \
      VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=4x;$vars" \
      "$@" tools/vkhost/vkhost "$CORE" "$OUT/scene.exe" - $FRAMES "$OUT/vk_$name" \
      > "$OUT/vk_$name.log" 2>&1
   test "$(ls "$OUT/vk_$name" | grep -c 'raw$')" -eq $FRAMES
}

same()
{
   if [ -d "$1" ]; then diff -rq "$1" "$2" > /dev/null; else cmp -s "$1" "$2"; fi
}

check()
{
   api=$1
   a=$2
   b=$3
   if ! same "$a.$4" "$b.$4" && [ "$5" = same ]; then
      echo "$api: $(basename "$a") and $(basename "$b") differ" >&2
      exit 1
   fi
   if same "$a.$4" "$b.$4" && [ "$5" = differ ]; then
      echo "$api: $(basename "$a") and $(basename "$b") do not differ" >&2
      exit 1
   fi
}

echo "Logs and captures in $OUT"
gl off "${P}_pgxp_mode=disabled"
gl plain "$PGXP"
gl managed "$PGXP" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
gl legacy "$PGXP" GLHOST_PREEMPT=2
grep -q "lifetime: $FRAMES saves, $FRAMES releases" "$OUT/gl_managed.log"
check gl "$OUT/gl_plain" "$OUT/gl_off" hash differ
check gl "$OUT/gl_plain" "$OUT/gl_managed" hash same
check gl "$OUT/gl_plain" "$OUT/gl_legacy" hash differ
echo 'OpenGL PGXP rollback checks passed'

vk_dirs()
{
   for n in off plain managed legacy; do
      mv "$OUT/vk_$n" "$OUT/vk_$n.dump"
   done
}
vk off "${P}_pgxp_mode=disabled"
vk plain "$PGXP"
vk managed "$PGXP" VKHOST_PREEMPT=1 VKHOST_LIFETIME=1
vk legacy "$PGXP" VKHOST_PREEMPT=1
grep -q "lifetime: $FRAMES managed saves, $FRAMES releases, 0 refused loads" \
   "$OUT/vk_managed.log"
vk_dirs
check vk "$OUT/vk_plain" "$OUT/vk_off" dump differ
check vk "$OUT/vk_plain" "$OUT/vk_managed" dump same
check vk "$OUT/vk_plain" "$OUT/vk_legacy" dump differ
echo 'Vulkan PGXP rollback checks passed'
