#!/bin/sh
# Nothing allocated during play: runs scenes on every renderer, with the
# dynarec and its compiler threads, the GPU thread, PGXP, a savestate
# save and load every frame and managed rollback every frame, under the
# allocwatch shim, and fails on any
# allocation the core makes from the first frame on (see report.py for
# what is allowed). Linux only (LD_PRELOAD).
#
# Usage (from the repository root, after `make HAVE_HW=1 EXTRA_FLAGS=-g`):
#   sh tools/allocwatch/run.sh [core.so]
# LANES="vulkan vk_rollback" runs only the lanes named.
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/allocwatch
P=beetle_psx_hw
FRAMES=${FRAMES:-120}
# A savestate or rollback every frame takes the same paths each frame
STATE_FRAMES=${STATE_FRAMES:-60}
WARMUP=${WARMUP:-1}

rm -rf "$OUT"
mkdir -p "$OUT/system" "$OUT/save" "$OUT/res" /tmp/vkhost_sys
head -c 524288 /dev/zero > "$OUT/system/scph5501.bin"
[ -f /tmp/vkhost_sys/scph5501.bin ] || cp "$OUT/system/scph5501.bin" /tmp/vkhost_sys/
cc -O1 -g -shared -fPIC -o "$OUT/allocwatch.so" tools/allocwatch/allocwatch.c -ldl
make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" drawarea feedback readback light additive
python3 tools/glhost/gen_sw_vram_exe.py "$OUT/sw_vram.exe"
python3 tools/upscaler/gen_motion_exe.py "$OUT/motion.exe" pgxp-rollback
python3 tools/lightrec/gen_gpu_exe.py "$OUT/gpu.exe"
python3 tools/lightrec/gen_dma_exe.py "$OUT/dma.exe"
python3 tools/glhost/gen_copy_exe.py "$OUT/copy.exe"
python3 tools/tt_replace/gen_clut_exe.py "$OUT/clut.exe"
python3 tools/hdr_post/gen_post_exe.py "$OUT/post.exe"
python3 tools/pgxp_depth/gen_depth_exe.py "$OUT/depth.exe"

ALL="frame sw_vram motion gpu dma copy clut post"
scenes=$ALL
PG="${P}_pgxp_mode=memory + CPU;${P}_pgxp_texture=enabled;${P}_pgxp_vertex=enabled;${P}_pgxp_nclip=enabled"
watch()
{
   # $1 lane, $2 gl or vk, $3 renderer, $4 options, then extra environment
   lane=$1 host=$2 r=$3 vars=$4
   shift 4
   case "$*" in *PREEMPT*) frames=$STATE_FRAMES ;; *) frames=$FRAMES ;; esac
   case " ${LANES:-$lane} " in *" $lane "*) ;; *) return 0 ;; esac
   for scene in $scenes; do
      res="$OUT/res/$lane.$scene"
      if [ "$host" = gl ]; then
         env "$@" ALLOCWATCH_WARMUP=$WARMUP ALLOCWATCH_CORE="$(basename "$CORE")" \
            ALLOCWATCH_OUT="$res" LD_PRELOAD="$OUT/allocwatch.so" \
            GLHOST_SYSTEM_DIR="$OUT/system" GLHOST_SAVE_DIR="$OUT/save" \
            GLHOST_VARS="${P}_renderer=$r;$vars" \
            tools/glhost/glhost "$CORE" "$OUT/$scene.exe" - $frames "$OUT/o" \
            > "$OUT/$lane.$scene.log" 2>&1
      else
         env "$@" ALLOCWATCH_WARMUP=$WARMUP ALLOCWATCH_CORE="$(basename "$CORE")" \
            ALLOCWATCH_OUT="$res" LD_PRELOAD="$OUT/allocwatch.so" \
            VKHOST_NO_VALIDATION=1 VKHOST_SAVE_DIR="$OUT/save" \
            VKHOST_VARS="${P}_renderer=hardware_vk;$vars" \
            tools/vkhost/vkhost "$CORE" "$OUT/$scene.exe" - $frames "$OUT/o" \
            > "$OUT/$lane.$scene.log" 2>&1
      fi || { cat "$OUT/$lane.$scene.log"; exit 1; }
   done
   echo "$lane: watched"
}

watch software   gl software    "${P}_cpu_dynarec=disabled;${P}_gpu_thread=disabled;${P}_internal_resolution=2x"
watch sw_threads gl software    "${P}_cpu_dynarec=execute;${P}_gpu_thread=3;${P}_internal_resolution=2x;$PG"
watch sw_rollback gl software   "${P}_cpu_dynarec=execute;${P}_gpu_thread=3;${P}_internal_resolution=4x" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
watch sw_states  gl software    "${P}_cpu_dynarec=execute;${P}_gpu_thread=3;${P}_internal_resolution=2x" GLHOST_PREEMPT=1
watch gl         gl hardware_gl "${P}_cpu_dynarec=disabled;${P}_internal_resolution=2x;$PG"
watch gl_rollback gl hardware_gl "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG;${P}_renderer_software_fb=disabled" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
watch gl_states  gl hardware_gl "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG" GLHOST_PREEMPT=1
watch vulkan     vk hardware_vk "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG"
watch vk_rollback vk hardware_vk "${P}_cpu_dynarec=disabled;${P}_internal_resolution=2x;$PG" VKHOST_PREEMPT=1 VKHOST_LIFETIME=1

watch vk_states  vk hardware_vk "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG" VKHOST_PREEMPT=1
# The PGXP Depth Buffer: its groups, its feedback splits and its stored
# depth (tools/pgxp_depth)
scenes="depth motion"
watch gl_depth   gl hardware_gl "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG;${P}_pgxp_depth_buffer=enabled"
watch vk_depth   vk hardware_vk "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;$PG;${P}_pgxp_depth_buffer=enabled"
# The video cable filters cost most of a frame on llvmpipe and lavapipe
# and do not depend on what is drawn: one scene each
scenes=frame
watch gl_cable   gl hardware_gl "${P}_cpu_dynarec=disabled;${P}_internal_resolution=2x;${P}_video_cable=composite"
watch vk_cable   vk hardware_vk "${P}_cpu_dynarec=execute;${P}_internal_resolution=2x;${P}_video_cable=rf"
scenes=$ALL

python3 tools/allocwatch/report.py "$CORE" "$OUT"/res/*
echo "allocwatch: ok"
