#!/bin/sh
# The core's Metal renderer draws what its Vulkan renderer draws.
#
# The core is built with HAVE_METAL=1 on Linux and run by
# tools/mtlhost/mtlhost.c, a headless frontend with RetroArch's Metal
# interface, on a stand-in for Metal that runs the shaders' AIR in software
# (tools/mtlhost/mtlsim.h, which says what it holds the core to); the same
# content with the same options runs on the Vulkan renderer through
# tools/vkhost, and the last frame of each lane must be the same picture.
# So this says that the device layer asks of Metal what the shared renderer
# asks for, by Metal's rules as the stand-in knows them, and that the AIR
# computes what the SPIR-V does. It says nothing of a Mac:
# .github/workflows/metal.yml asks one.
#
#   sh tools/mtlhost/core.sh [lane...]
# MTLHOST_BUILD=<dir> keeps what build.sh makes there between runs;
# MTLHOST_KEEP=<dir> leaves the content and Vulkan's pictures of the lanes in
# mac.sh there, which a Mac's are laid beside;
# MTLHOST_SAN=1 runs all of it under AddressSanitizer and
# UndefinedBehaviorSanitizer. Needs build.sh's tools, a Vulkan driver
# (lavapipe) and what tools/vkhost needs.
set -e
cd "$(dirname "$0")/../.."
LANES="$*"
P=beetle_psx_hw
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
B="${MTLHOST_BUILD:-$T/build}"
MTLHOST_ALONE="${MTLHOST_ALONE:-0}" sh tools/mtlhost/build.sh "$B"
B="$(cd "$B" && pwd)"
CORE="$B/core/mednafen_psx_hw_libretro.so"
# (the core is linked to the stand-in, for vkhost as well)
export LD_LIBRARY_PATH="$B${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
export ASAN_OPTIONS
PRE=
# (what a sanitized core needs where the program that loads it is not one)
[ "${MTLHOST_SAN:-0}" = 1 ] && PRE="$("${CC:-cc}" -print-file-name=libasan.so) $("${CC:-cc}" -print-file-name=libubsan.so)"
make -s -C tools/vkhost vkhost
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/ppm_near" tools/d3dhost/ppm_near.c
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
# save directory for each; pictures in vk_<name> and mt_<name>, VRAM as the
# content copied it to RAM in <name>_vk.bin and <name>_mt.bin
both() {
   rm -rf "$T/save_vk" "$T/save_mt"
   mkdir -p "$T/save_vk" "$T/save_mt"
   VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$T/save_vk" VKHOST_VARS="${P}_renderer=hardware_vk;$4" \
      VKHOST_RAM_OUT="$T/$1_vk.bin:100000:100000" \
      LD_PRELOAD="$PRE" tools/vkhost/vkhost "$CORE" "$2" - "$3" "$T/vk_$1" > "$T/vk_$1.log" 2>&1 ||
      { tail -5 "$T/vk_$1.log"; echo "$1: vkhost failed"; exit 1; }
   if [ -n "$MTLHOST_KEEP" ] && grep -q "^$1|" tools/mtlhost/mac.lanes; then
      mkdir -p "$MTLHOST_KEEP"
      cp "$2" "$MTLHOST_KEEP/"
      cp "$T/vk_$1/$(printf 'frame_%04d.ppm' "$3")" "$MTLHOST_KEEP/$1.ppm"
   fi
   ran=$((ran + 1))
   if ! MTLHOST_SYSTEM_DIR="$T/sys" MTLHOST_SAVE_DIR="$T/save_mt" MTLHOST_VARS="$4" \
         MTLHOST_RAM_OUT="$T/$1_mt.bin:100000:100000" \
         "$B/mtlhost" "$CORE" "$2" "$3" "$T/mt_$1" > "$T/mt_$1.log" 2>&1; then
      grep "mtlsim\|mtlhost\|Metal\|runtime error\|Sanitizer" "$T/mt_$1.log" | sort | uniq -c | sort -rn | head -8
      echo "$1: the core did not run on Metal, or broke its rules"
      fail=1
      return 1
   fi
   # A pipeline state made where it is first drawn with is a hitch in play:
   # renderer_prepare lists what the options can ask for.
   if grep -q "made at its draw" "$T/mt_$1.log"; then
      grep "made at its draw" "$T/mt_$1.log" | head -4
      echo "$1: pipeline states were made in play"
      fail=1
   fi
   if grep -q "runtime error\|Sanitizer" "$T/mt_$1.log"; then
      grep "runtime error\|Sanitizer" "$T/mt_$1.log" | sort | uniq -c | head -8
      echo "$1: the sanitizers found something"
      fail=1
   fi
}
# Lanes whose picture is not Vulkan's to the bit, as name:pixels:delta, the
# most that may differ: arithmetic the shaders do not declare precise,
# which the two drivers round differently (tools/d3dhost/core.sh has
# such on Direct3D 11).
NEAR="hd2x:4:1 hd4x:4:1 smoothing:60000:2 smoothing3x:200000:2 composite:16:1"
same() {
   pic="$(printf 'frame_%04d.ppm' "$2")"
   if grep -q "lit 0," "$T/mt_$1.log"; then
      echo "$1: the frame is black, so there is nothing to compare: another frame count?"
      fail=1
      return
   fi
   if cmp -s "$T/vk_$1/$pic" "$T/mt_$1/$pic"; then
      echo "$1: same picture"
      return
   fi
   bound=
   near=
   for n in $NEAR; do [ "${n%%:*}" = "$1" ] && bound="${n#*:}"; done
   if [ -n "$bound" ] && near="$("$T/ppm_near" "$T/vk_$1/$pic" "$T/mt_$1/$pic" "${bound%%:*}" "${bound#*:}")"; then
      echo "$1: within its bound of Vulkan's ($near)"
   else
      echo "$1: another picture than Vulkan's (${near:-$("$T/ppm_near" "$T/vk_$1/$pic" "$T/mt_$1/$pic" 0 0)})"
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
      movie)    python3 tools/glhost/gen_copy_exe.py "$2" rgb24 ;;
      still)    python3 tools/rhi_coherence/gen_frame_exe.py "$2" static ;;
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
smoothing3x|semi|8|${P}_internal_resolution=3x;${P}_adaptive_smoothing=enabled
movie|movie|90|${P}_internal_resolution=2x
movie1x|movie|90|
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

# How far behind the GPU is must not show: every command buffer done as soon
# as the frame is handed over, or eight of them left, which is more frames
# than the layer keeps buffers for. And macOS 10.11, which has none of what
# came after Metal 1.1.
if wanted lag; then
   for how in "MTLHOST_LAG=0" "MTLHOST_LAG=8" "MTLHOST_OLD=1"; do
      for e in semi2x:semi:8 msaaframe:frame:14; do
         name="${e%%:*}"; rest="${e#*:}"
         [ -f "$T/${rest%%:*}.exe" ] || gen "${rest%%:*}" "$T/${rest%%:*}.exe"
         case "$name" in msaa*) v="${P}_msaa=4x" ;; *) v= ;; esac
         tag="$(echo "${how#MTLHOST_}_$name" | tr '=' '_')"
         export "${how?}"
         both "$tag" "$T/${rest%%:*}.exe" "${rest#*:}" "$BASE;${P}_internal_resolution=2x;$v" &&
            same "$tag" "${rest#*:}"
         unset "${how%%=*}"
      done
   done
fi
# The context lost and made again, and options that make the renderer
# anew, in mid-run.
if wanted reset; then
   [ -f "$T/semi.exe" ] || gen semi "$T/semi.exe"
   MTLHOST_RESET_AT=5
   MTLHOST_VARS_AT="7:${P}_internal_resolution=4x;9:${P}_internal_resolution=2x"
   export MTLHOST_RESET_AT MTLHOST_VARS_AT
   both reset "$T/semi.exe" 14 "$BASE;${P}_internal_resolution=2x" && same reset 14
   unset MTLHOST_RESET_AT MTLHOST_VARS_AT
fi

# Run-ahead: every frame but the last run hidden, saved, run ahead and
# loaded (tools/d3dhost/host_ahead.h). A hidden frame is not handed over, so
# nothing of the frontend's stands behind the layer's own frame contexts.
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
   if [ -s "$T/$1_vk.bin" ] && cmp -s -n "$2" "$T/$1_vk.bin" "$T/$1_mt.bin"; then
      echo "$1: the same VRAM"
   else
      echo "$1: other VRAM than Vulkan's ($(cmp -l -n "$2" "$T/$1_vk.bin" "$T/$1_mt.bin" 2>/dev/null | wc -l) bytes)"
      fail=1
   fi
}
if wanted copies; then
   python3 tools/glhost/gen_copy_exe.py "$T/copy.exe"
   both copies "$T/copy.exe" 120 "$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x" && vram copies 1048576
   both copies1x "$T/copy.exe" 120 "$BASE;${P}_renderer_software_fb=disabled" && vram copies1x 1048576
   both copies7x "$T/copy.exe" 120 "$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=7x" && vram copies7x 1048576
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
   MTLHOST_HDR=1
   export MTLHOST_HDR
   both prims_hdr "$T/prims_hdr.exe" 60 "$PV;${P}_color_format=30bit_hdr" && vram prims_hdr 131072
   unset MTLHOST_HDR
fi

# What an HDR frontend is handed: the 10 bits a channel themselves, each
# within 1 of 1023 (the logarithms and powers of the output curve are the
# maths library's here and the driver's own on Vulkan).
if wanted hdr; then
   "${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/raw10_near" tools/d3dhost/raw10_near.c
   MTLHOST_HDR=1 VKHOST_DUMP_RAW=1 MTLHOST_DUMP_RAW=1
   export MTLHOST_HDR VKHOST_DUMP_RAW MTLHOST_DUMP_RAW
   while IFS='|' read -r name content frames vars; do
      [ -n "$name" ] || continue
      [ -f "$T/$content.exe" ] || gen "$content" "$T/$content.exe"
      both "$name" "$T/$content.exe" "$frames" \
         "${P}_pgxp_mode=disabled;${P}_internal_resolution=2x;${P}_filter=nearest;${P}_color_format=30bit_hdr;$vars" || continue
      f="$(printf 'frame_%04d' "$frames")"
      if near="$("$T/raw10_near" "$T/vk_$name/$f.ppm.raw" "$T/mt_$name/$f.raw" 307200 1 2>&1)"; then
         echo "$name: within its bound of Vulkan's ($near)"
      else
         echo "$name: another HDR frame than Vulkan's ($near)"
         fail=1
      fi
   done <<LANES
hdr|semi|8|
hdrframe|frame|14|
hdrmsaa|semi|8|${P}_msaa=4x
hdraces2|frame|14|${P}_hdr_display_transform=aces2
hdrcube|still|14|${P}_hdr_display_transform=aces2full
hdrbloom|semi|8|${P}_hdr_bloom=intense
LANES
   unset MTLHOST_HDR VKHOST_DUMP_RAW MTLHOST_DUMP_RAW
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
[ "$fail" = 0 ] && echo "Metal: $ran runs draw what Vulkan draws" || echo "Metal: failed"
exit $fail
