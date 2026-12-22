#!/bin/sh
# Synchronization validation lanes for the Vulkan renderer, run headless
# through vkhost (lavapipe works) with the layer's synchronization checks
# on: any hazard is a validation error and fails the lane.
#
# Content is gen_semi_exe.py (every semi-transparency mode under every
# mask setting: fixed-function blends and feedback reads in one pass) and
# tools/rhi_coherence/gen_frame_exe.py (additive, draw area, feedback),
# at 1x and 4x, with MSAA, supersampling, both together and the PGXP
# depth buffer, in 24-bit colour and (with the 16-bit float target's own
# subtractive paths) HDR10. vkhost defaults to HDR10, so each
# lane names its colour format and checks the scanout format it got: a
# value the core does not take falls back to 24-bit without a word. The frame content stays off supersampling: it draws
# outside the displayed rect, and the layer counts the resolve's sampler
# as reading all of the image, so it reports draws the resolve never
# reads.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/vkhost/sync_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/vkhost_sync_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/vkhost/gen_semi_exe.py "$OUT/semi.exe"
# (runs of feedback triangles, some of which the renderer draws together)
python3 tools/vkhost/gen_semi_exe.py "$OUT/batches.exe" batches
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" additive drawarea feedback

fail=0
lane()
{
   # $1 name, $2 content, $3 frames, $4 options, $5 scanout formats
   # the last frame may have (VkFormat numbers; 37 is 24-bit's RGBA8)
   VKHOST_DUMP_INTERVAL=$3 VKHOST_SYNC_VALIDATION=1 VKHOST_SYSTEM_DIR="$SYS" VKHOST_SAVE_DIR="$OUT/save" \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_renderer_software_fb=disabled;${P}_color_format=24bit;$4" \
      tools/vkhost/vkhost "$CORE" "$OUT/$2.exe" - "$3" "$OUT/$1" \
      > "$OUT/$1.log" 2>&1 || true
   if grep -q "done: $3 frames run, $3 valid, 0 validation errors" "$OUT/$1.log" &&
      grep -Eq "dumped .* fmt (${5:-37})\)" "$OUT/$1.log"; then
      echo "$1: ok"
   else
      grep -m 3 "VVL" "$OUT/$1.log" >&2 || tail -5 "$OUT/$1.log" >&2
      echo "$1: FAIL" >&2
      fail=1
   fi
}

R4="${P}_internal_resolution=4x"
lane semi_1x       semi  8 "${P}_internal_resolution=1x"
lane semi_4x       semi  8 "$R4"
lane semi_4x_msaa  semi  8 "$R4;${P}_msaa=4x"
lane semi_4x_ssaa  semi  8 "$R4;${P}_super_sampling=enabled"
lane semi_4x_both  semi  8 "$R4;${P}_msaa=4x;${P}_super_sampling=enabled"
HDR="${P}_color_format=30bit_hdr"
lane semi_2x_hdr   semi  8 "${P}_internal_resolution=2x;$HDR" "64|97"
lane semi_4x_both_hdr semi 8 "$R4;${P}_msaa=4x;${P}_super_sampling=enabled;$HDR" "64|97"
lane semi_2x_depth semi  8 "${P}_internal_resolution=2x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled"
lane batches_1x    batches 8 "${P}_internal_resolution=1x"
lane batches_4x    batches 8 "$R4"
lane batches_4x_msaa batches 8 "$R4;${P}_msaa=4x"
lane frame_2x      frame 12 "${P}_internal_resolution=2x"
lane frame_4x_msaa frame 12 "$R4;${P}_msaa=4x"
# (the multisampled framebuffer's fills and copies drawn, as on a device
# that cannot store to a multisampled image)
export BEETLE_RHI_NO_MSAA_STORE=1
lane frame_4x_msaa_draw frame 12 "$R4;${P}_msaa=4x"
lane semi_4x_msaa_draw  semi  8 "$R4;${P}_msaa=4x"
unset BEETLE_RHI_NO_MSAA_STORE

[ "$fail" -eq 0 ] || { echo "sync_lanes: FAIL" >&2; exit 1; }
echo "sync_lanes: ok"
