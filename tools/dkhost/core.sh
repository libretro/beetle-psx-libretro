#!/bin/sh
# The core's deko3d renderer draws what its Vulkan renderer draws.
#
# The core is built with HAVE_DEKO3D=1 and run by tools/dkhost/dkhost.c, a
# headless frontend with RetroArch's deko3d interface, on a model of
# deko3d that draws with OpenGL (tools/dkhost/dk_model.c, which says what
# it checks); the same content with the same options runs on the Vulkan
# renderer through tools/vkhost, and the last frame of each lane must be
# the same picture. So this says that the device layer records what the
# shared renderer asks for, by deko3d's rules as the model knows them. It
# says nothing of uam's code or of a Switch.
#
#   sh tools/dkhost/core.sh [core.so [lane...]]
# core.so: the core built with HAVE_HW=1 (default
# ./mednafen_psx_hw_libretro.so). DKHOST_BUILD=<dir> keeps what build.sh
# makes there between runs. DKHOST_SWITCH2=1 runs the Switch 2's build (a
# directory of its own for it). Needs build.sh's tools, python3, a Vulkan
# driver (lavapipe) and what tools/vkhost needs.
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
[ $# = 0 ] || shift
LANES="$*"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
[ -f "$CORE" ] || { echo "no core at $CORE (make HAVE_HW=1)"; exit 1; }
P=beetle_psx_hw
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
B="${DKHOST_BUILD:-$T/build}"
sh tools/dkhost/build.sh "$B"
B="$(cd "$B" && pwd)"
make -s -C tools/vkhost vkhost
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/ppm_near" tools/d3dhost/ppm_near.c
DKMODEL_SHADERS="$(cat "$B/shaders.path")"
export DKMODEL_SHADERS
fail=0
ran=0

BASE="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_internal_resolution=1x(native);${P}_filter=nearest"
# (no BIOS file in the system directory: the built-in OpenBIOS)
mkdir -p "$T/sys"
wanted() {
   [ -z "$LANES" ] && return 0
   for w in $LANES; do [ "$w" = "$1" ] && return 0; done
   return 1
}
# both <name> <content> <frames> <options>: the content on each, an empty
# save directory for each; pictures in vk_<name> and dk_<name>, VRAM as the
# content copied it to RAM in <name>_vk.bin and <name>_dk.bin
both() {
   rm -rf "$T/save_vk" "$T/save_dk"
   mkdir -p "$T/save_vk" "$T/save_dk"
   VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$T/save_vk" VKHOST_VARS="${P}_renderer=hardware_vk;$4" \
      VKHOST_RAM_OUT="$T/$1_vk.bin:100000:100000" \
      tools/vkhost/vkhost "$CORE" "$2" - "$3" "$T/vk_$1" > "$T/vk_$1.log" 2>&1 ||
      { tail -5 "$T/vk_$1.log"; echo "$1: vkhost failed"; exit 1; }
   ran=$((ran + 1))
   if ! DKHOST_SYSTEM_DIR="$T/sys" DKHOST_SAVE_DIR="$T/save_dk" DKHOST_VARS="$4" \
         DKHOST_RAM_OUT="$T/$1_dk.bin:100000:100000" \
         "$B/dkhost" "$B/core/mednafen_psx_hw_libretro.so" "$2" "$3" "$T/dk_$1" > "$T/dk_$1.log" 2>&1; then
      grep "breach\|dkhost\|deko3d" "$T/dk_$1.log" | sort | uniq -c | sort -rn | head -8
      echo "$1: the core did not run on deko3d, or broke its rules"
      fail=1
      return 1
   fi
   if grep -q "\[deko3d\]" "$T/dk_$1.log"; then
      grep "\[deko3d\]" "$T/dk_$1.log" | sort | uniq -c | head -5
      echo "$1: the deko3d device layer reported errors"
      fail=1
      return 1
   fi
}
# Lanes whose picture is not Vulkan's to the bit, as name:pixels:delta, the
# most that may differ: arithmetic the shaders do not declare precise,
# which the two drivers round differently (tools/d3dhost/core.sh has
# such on Direct3D 11).
NEAR="hd2x:4:1 hd4x:4:1"
same() {
   pic="$(printf 'frame_%04d.ppm' "$2")"
   if cmp -s "$T/vk_$1/$pic" "$T/dk_$1/$pic"; then
      echo "$1: same picture"
      return
   fi
   bound=
   near=
   for n in $NEAR; do [ "${n%%:*}" = "$1" ] && bound="${n#*:}"; done
   if [ -n "$bound" ] && near="$("$T/ppm_near" "$T/vk_$1/$pic" "$T/dk_$1/$pic" "${bound%%:*}" "${bound#*:}")"; then
      echo "$1: within its bound of Vulkan's ($near)"
   else
      echo "$1: another picture than Vulkan's (${near:-$("$T/ppm_near" "$T/vk_$1/$pic" "$T/dk_$1/$pic" 0 0)})"
      fail=1
   fi
}
gen() {
   case "$1" in
      frame)    python3 tools/rhi_coherence/gen_frame_exe.py "$2" drawarea feedback ;;
      semi)     python3 tools/vkhost/gen_semi_exe.py "$2" ;;
      batches)  python3 tools/vkhost/gen_semi_exe.py "$2" batches ;;
      sparse)   python3 tools/rhi_coherence/gen_frame_exe.py "$2" drawarea feedback static sparse light ;;
      selfread) python3 tools/rhi_coherence/gen_frame_exe.py "$2" drawarea static selfread ;;
      shown)    python3 tools/rhi_coherence/gen_keep_exe.py "$2" draw tri fill copy upload ;;
      beside)   python3 tools/rhi_coherence/gen_keep_exe.py "$2" beside ;;
      texedge)  python3 tools/rhi_coherence/gen_edge_exe.py "$2" pass ;;
      soft)     python3 tools/rhi_coherence/gen_edge_exe.py "$2" soft ;;
      texread)  python3 tools/rhi_coherence/gen_edge_exe.py "$2" read ;;
      loads)    python3 tools/glhost/gen_mix_exe.py "$2" tex+gouraud+load 3 ;;
      maskload) python3 tools/glhost/gen_mix_exe.py "$2" tex+gouraud+mask+load 1 ;;
      movie)    python3 tools/deinterlace/gen_movie_exe.py "$2" ;;
   esac
}
while IFS='|' read -r name content frames vars; do
   [ -n "$name" ] && wanted "$name" || continue
   [ -f "$T/$content.exe" ] || gen "$content" "$T/$content.exe"
   both "$name" "$T/$content.exe" "$frames" "$BASE;$vars" || continue
   same "$name" "$frames"
done <<LANES
plain|frame|14|
2x|frame|14|${P}_internal_resolution=2x
4x|frame|14|${P}_internal_resolution=4x
semi|semi|8|
semi2x|semi|8|${P}_internal_resolution=2x
batches|batches|8|
batches2x|batches|8|${P}_internal_resolution=2x
bilinear|frame|14|${P}_filter=bilinear
smoothing|frame|14|${P}_internal_resolution=2x;${P}_adaptive_smoothing=enabled
composite|frame|14|${P}_video_cable=composite
pgxp|frame|14|${P}_internal_resolution=2x;${P}_pgxp_mode=memory only
vram|frame|14|${P}_display_vram=enabled
kept|sparse|20|${P}_internal_resolution=2x
selfread|selfread|14|
selfread2x|selfread|14|${P}_internal_resolution=2x
shown|shown|8|
beside|beside|8|${P}_internal_resolution=2x
texedge|texedge|8|${P}_internal_resolution=2x
softedge|soft|8|${P}_filter=bilinear;${P}_internal_resolution=2x
texread|texread|8|
loads|loads|20|${P}_internal_resolution=2x
maskload|maskload|20|${P}_internal_resolution=2x
maskloadmsaa|maskload|20|${P}_internal_resolution=2x;${P}_msaa=4x
msaa|semi|8|${P}_internal_resolution=2x;${P}_msaa=4x
msaa4x|semi|8|${P}_internal_resolution=4x;${P}_msaa=4x
msaabatches|batches|8|${P}_internal_resolution=2x;${P}_msaa=4x
msaaframe|frame|14|${P}_internal_resolution=2x;${P}_msaa=4x
msaaself|selfread|14|${P}_internal_resolution=2x;${P}_msaa=4x
msaadepth|semi|8|${P}_internal_resolution=2x;${P}_msaa=4x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled
depth|semi|8|${P}_internal_resolution=2x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled
LANES

# The GPU's work done as soon as it is flushed and not as late as can be:
# the same pictures.
if wanted early; then
   for e in semi2x:semi:8 msaaframe:frame:14; do
      name="${e%%:*}"; rest="${e#*:}"
      [ -f "$T/${rest%%:*}.exe" ] || gen "${rest%%:*}" "$T/${rest%%:*}.exe"
      case "$name" in msaa*) v="${P}_msaa=4x" ;; *) v= ;; esac
      DKMODEL_EARLY=1
      export DKMODEL_EARLY
      both "early_$name" "$T/${rest%%:*}.exe" "${rest#*:}" "$BASE;${P}_internal_resolution=2x;$v" &&
         same "early_$name" "${rest#*:}"
      unset DKMODEL_EARLY
   done
fi
# The context lost and made again, and options that make the renderer
# anew, in mid-run.
if wanted reset; then
   [ -f "$T/semi.exe" ] || gen semi "$T/semi.exe"
   DKHOST_RESET_AT=5
   DKHOST_VARS_AT="7:${P}_internal_resolution=4x;9:${P}_internal_resolution=2x"
   export DKHOST_RESET_AT DKHOST_VARS_AT
   both reset "$T/semi.exe" 14 "$BASE;${P}_internal_resolution=2x" && same reset 14
   unset DKHOST_RESET_AT DKHOST_VARS_AT
fi

# Run-ahead: every frame but the last run hidden, saved, run ahead and
# loaded (tools/d3dhost/host_ahead.h). A hidden frame is not handed over, so
# no wait of the frontend's stands behind the layer's own frame contexts.
if wanted ahead; then
   for e in frame:14 semi:8; do
      name="${e%%:*}"
      [ -f "$T/$name.exe" ] || gen "$name" "$T/$name.exe"
      D3DHOST_RUNAHEAD=5
      export D3DHOST_RUNAHEAD
      both "ahead_$name" "$T/$name.exe" "${e#*:}" "$BASE;${P}_internal_resolution=2x" && same "ahead_$name" "${e#*:}"
      both "ahead_msaa_$name" "$T/$name.exe" "${e#*:}" "$BASE;${P}_internal_resolution=2x;${P}_msaa=4x" &&
         same "ahead_msaa_$name" "${e#*:}"
      unset D3DHOST_RUNAHEAD
   done
fi

# VRAM itself, read back: copies that overlap, wrap and are masked;
# mirrored rectangles; random primitives (tools/d3dhost/core.sh says more).
vram() {
   if [ -s "$T/$1_vk.bin" ] && cmp -s -n "$2" "$T/$1_vk.bin" "$T/$1_dk.bin"; then
      echo "$1: the same VRAM"
   else
      echo "$1: other VRAM than Vulkan's ($(cmp -l -n "$2" "$T/$1_vk.bin" "$T/$1_dk.bin" 2>/dev/null | wc -l) bytes)"
      fail=1
   fi
}
if wanted copies; then
   python3 tools/glhost/gen_copy_exe.py "$T/copy.exe"
   both copies "$T/copy.exe" 120 "$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x" && vram copies 1048576
   both copies_msaa "$T/copy.exe" 120 "$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x;${P}_msaa=4x" && vram copies_msaa 1048576
fi
if wanted flips; then
   python3 tools/glhost/gen_flip_exe.py "$T/flip.exe"
   both flips "$T/flip.exe" 90 "$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x" && vram flips 131072
fi
PV="${P}_renderer_software_fb=disabled;${P}_pgxp_mode=disabled;${P}_dither_mode=disabled;${P}_internal_resolution=1x(native)"
if wanted prims; then
   python3 tools/glhost/gen_prim_exe.py "$T/prims.exe" quad+tex+raw+mask+semi
   both prims "$T/prims.exe" 60 "$PV;${P}_color_format=24bit" && vram prims 131072
   # (above 1x with the device's own blending, the mask bit in the alpha)
   both prims2x "$T/prims.exe" 60 "$PV;${P}_color_format=24bit;${P}_internal_resolution=2x" &&
      vram prims2x 131072 && same prims2x 60
   python3 tools/glhost/gen_prim_exe.py "$T/masked.exe" quad+mask+semi 2
   both masked2x "$T/masked.exe" 60 "$PV;${P}_color_format=24bit;${P}_internal_resolution=2x" && vram masked2x 131072
   both prims_msaa "$T/prims.exe" 60 "$PV;${P}_color_format=24bit;${P}_internal_resolution=2x;${P}_msaa=4x" &&
      vram prims_msaa 131072 && same prims_msaa 60
fi
if wanted prims_hdr; then
   python3 tools/glhost/gen_prim_exe.py "$T/prims_hdr.exe" quad+tex+grey
   DKHOST_HDR=1
   export DKHOST_HDR
   both prims_hdr "$T/prims_hdr.exe" 60 "$PV;${P}_color_format=30bit_hdr" && vram prims_hdr 131072
   unset DKHOST_HDR
fi

# HD texture replacement: a replaced texture, and a page of two halves,
# which is filled, every mip level, with image blits.
for hd in hd hdfused; do
   wanted "$hd" || continue
   mkdir -p "$T/$hd"
   if [ "$hd" = hd ]; then
      python3 tools/rhi_coherence/gen_frame_exe.py "$T/$hd/hd.exe" static
   else
      python3 tools/tt_replace/gen_clut_exe.py "$T/$hd/hd.exe" static
   fi
   HD="$BASE;${P}_track_textures=enabled;${P}_hd_caching_method=lazy_sync"
   both "${hd}off" "$T/$hd/hd.exe" 14 "$HD;${P}_dump_textures=enabled;${P}_replace_textures=disabled;${P}_internal_resolution=2x" || true
   python3 tools/tt_replace/make_pack.py "$T/$hd/hd-texture-dump" "$T/$hd/hd-texture-replacements" > /dev/null
   for res in 2x 4x; do
      both "$hd$res" "$T/$hd/hd.exe" 14 "$HD;${P}_dump_textures=disabled;${P}_replace_textures=enabled;${P}_internal_resolution=$res" &&
         same "$hd$res" 14
   done
   if cmp -s "$T/vk_${hd}2x/frame_0014.ppm" "$T/vk_${hd}off/frame_0014.ppm"; then
      echo "$hd: the replacement pack was not used"
      fail=1
   fi
done
[ "$ran" != 0 ] || { echo "no lane ran"; exit 1; }
[ "$fail" = 0 ] && echo "deko3d: $ran runs draw what Vulkan draws" || echo "deko3d: failed"
exit $fail
