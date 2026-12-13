#!/bin/sh
# Synchronization validation lanes for the Vulkan renderer, run headless
# through vkhost (lavapipe works) with the layer's synchronization checks
# on: any hazard is a validation error and fails the lane.
#
# Content is gen_semi_exe.py (every semi-transparency mode under every
# mask setting: fixed-function blends and feedback reads in one pass) and
# tools/rhi_coherence/gen_frame_exe.py (additive, draw area, feedback),
# at 1x and 4x, with MSAA, supersampling, both together, HDR and the PGXP
# depth buffer. The frame content stays off supersampling: it draws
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
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" additive drawarea feedback

fail=0
lane()
{
   # $1 name, $2 content, $3 frames, $4 options
   VKHOST_SYNC_VALIDATION=1 VKHOST_SYSTEM_DIR="$SYS" VKHOST_SAVE_DIR="$OUT/save" \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_renderer_software_fb=disabled;$4" \
      tools/vkhost/vkhost "$CORE" "$OUT/$2.exe" - "$3" "$OUT/$1" \
      > "$OUT/$1.log" 2>&1 || true
   if grep -q "done: $3 frames run, $3 valid, 0 validation errors" "$OUT/$1.log"; then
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
lane semi_2x_hdr   semi  8 "${P}_internal_resolution=2x;${P}_color_format=hdr10"
lane semi_2x_depth semi  8 "${P}_internal_resolution=2x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled"
lane frame_2x      frame 12 "${P}_internal_resolution=2x"
lane frame_4x_msaa frame 12 "$R4;${P}_msaa=4x"

[ "$fail" -eq 0 ] || { echo "sync_lanes: FAIL" >&2; exit 1; }
echo "sync_lanes: ok"
