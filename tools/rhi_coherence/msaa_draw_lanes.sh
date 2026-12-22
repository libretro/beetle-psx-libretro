#!/bin/sh
# Lanes for the multisampled scaled framebuffer's fills and copies as
# draws (renderer_msaa_fill, renderer_msaa_blit_batch,
# renderer_msaa_blit_ordered), on the Vulkan renderer through vkhost
# (lavapipe works) with the validation layer.
#
# Three compute passes store to the multisampled framebuffer: the fill
# from native VRAM, the VRAM to VRAM copy and the overlapping copy. A
# device that cannot store to a multisampled image draws them instead;
# the D3D layers are such devices. BEETLE_RHI_NO_MSAA_STORE makes the
# Vulkan layer answer as they do, so each content runs twice with 4x MSAA,
# dispatched and drawn, and both runs must show the same frames:
#   - frame: uploads the scaled framebuffer is filled from, textured and
#     semi-transparent draws, copies from the framebuffer into a texture
#     page and of a page;
#   - semi: every semi-transparency mode under every mask setting, over
#     an upload;
#   - copy: overlapping, wrapping and masked copies (its VRAM is checked
#     against a model in tools/glhost/copy_lanes.sh; here its frames).
# At 2x and 4x, and at 2x with the 16-bit float framebuffer of HDR.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/rhi_coherence/msaa_draw_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/rhi_msaa_draw_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=40

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" drawarea feedback light
python3 tools/vkhost/gen_semi_exe.py "$OUT/semi.exe"
python3 tools/glhost/gen_copy_exe.py "$OUT/copy.exe"

fail=0
lane()
{
   # $1 name, $2 content, $3 options
   V="${P}_renderer=hardware_vk;${P}_renderer_software_fb=disabled;${P}_msaa=4x;$3"
   for mode in store draw; do
      (
         [ "$mode" = draw ] && export BEETLE_RHI_NO_MSAA_STORE=1
         VKHOST_DUMP_INTERVAL=10 VKHOST_VARS="$V" \
            tools/vkhost/vkhost "$CORE" "$OUT/$2.exe" - "$FRAMES" "$OUT/$1_$mode" \
            > "$OUT/$1_$mode.log" 2>&1
      ) || { tail -20 "$OUT/$1_$mode.log"; exit 1; }
      if ! grep -q " 0 validation errors" "$OUT/$1_$mode.log"; then
         echo "$1 $mode: validation errors" >&2
         grep -m3 "VVL\|alidation" "$OUT/$1_$mode.log" | cut -c1-300 >&2
         fail=1
      fi
   done
   n=0; bad=0
   for f in "$OUT/$1_store"/*.ppm; do
      [ -f "$f" ] || continue
      n=$((n + 1))
      cmp -s "$f" "$OUT/$1_draw/$(basename "$f")" || bad=$((bad + 1))
   done
   echo "$1: $n frames compared, $bad differ"
   if [ "$n" -lt 3 ] || [ "$bad" != 0 ]; then fail=1; fi
}
for content in frame semi copy; do
   lane "${content}_2x" "$content" "${P}_internal_resolution=2x"
   lane "${content}_4x" "$content" "${P}_internal_resolution=4x"
   lane "${content}_2x_hdr" "$content" "${P}_internal_resolution=2x;${P}_color_format=30bit_hdr"
done
if [ "$fail" != 0 ]; then
   echo "rhi_coherence: msaa draw lanes FAILED" >&2
   exit 1
fi
echo "rhi_coherence: msaa draw lanes passed"
