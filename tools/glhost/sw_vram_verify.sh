#!/bin/sh
# Software renderer managed savestates skip the VRAM pages no command wrote
# since the last capture. With BEETLE_SW_VRAM_VERIFY=1 the core checks each
# skipped page, and all of VRAM after each restore, against its capture and
# logs a difference, so a write path that does not mark its rows fails
# here. Every scene generator in the tree runs at 2x and 4x, inline and with
# raster workers, rolled back one frame every frame.
# Usage: sh tools/glhost/sw_vram_verify.sh [core.so]
set -eu
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
P=beetle_psx_hw
FRAMES=30
mkdir "$OUT/system" "$OUT/save"
head -c 524288 /dev/zero > "$OUT/system/scph5501.bin"
make -s -C tools/glhost glhost

scenes=""
add() { name=$1; shift; python3 "$@" > /dev/null; scenes="$scenes $name"; }
for v in plain readback additive drawarea feedback static light; do
   arg=$v; [ $v = plain ] && arg=
   add frame_$v tools/rhi_coherence/gen_frame_exe.py "$OUT/frame_$v.exe" $arg
done
add frame_mixed tools/rhi_coherence/gen_frame_exe.py "$OUT/frame_mixed.exe" \
   drawarea feedback readback
for g in glhost/gen_copy_exe glhost/gen_color_exe glhost/gen_dupe_exe \
         glhost/gen_resolve_exe vkhost/gen_war_exe tt_replace/gen_clut_exe \
         hdr_post/gen_post_exe lightrec/gen_gpu_exe; do
   n=$(basename $g)
   add $n tools/$g.py "$OUT/$n.exe"
done
add sw_vram tools/glhost/gen_sw_vram_exe.py "$OUT/sw_vram.exe"
add motion tools/upscaler/gen_motion_exe.py "$OUT/motion.exe"
add motion_rollback tools/upscaler/gen_motion_exe.py "$OUT/motion_rollback.exe" \
   pgxp-rollback

echo "Logs in $OUT"
fail=0
runs=0
for s in $scenes; do
   for scale in 2x 4x; do
      for workers in disabled 3; do
         log="$OUT/${s}_${scale}_$workers.log"
         rc=0
         env BEETLE_SW_VRAM_VERIFY=1 GLHOST_SYSTEM_DIR="$OUT/system" \
            GLHOST_SAVE_DIR="$OUT/save" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1 \
            GLHOST_VARS="${P}_renderer=software;${P}_internal_resolution=$scale;${P}_gpu_thread=$workers" \
            tools/glhost/glhost "$CORE" "$OUT/$s.exe" - $FRAMES "$OUT/out" \
            > "$log" 2>&1 || rc=$?
         runs=$((runs + 1))
         if [ $rc -ne 0 ] || grep -q '^\[sw_vram\]' "$log" ||
            ! grep -q "lifetime: $FRAMES saves" "$log"; then
            echo "$s $scale gpu_thread=$workers: exit $rc" >&2
            grep -E '^\[sw_vram\]|lifetime:' "$log" >&2 || true
            fail=1
         fi
      done
   done
done
[ $fail -eq 0 ] || exit 1
echo "Software VRAM capture verified in $runs runs"
