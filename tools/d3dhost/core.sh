#!/bin/sh
# The core's D3D12 and D3D11 renderers draw what its Vulkan renderer
# draws.
#
# The core is built for Windows (mingw-w64) and run under wine by
# tools/d3dhost/d3d12host.c on vkd3d-proton and tools/d3dhost/d3d11host.c
# on DXVK, headless libretro frontends; the same content with the same
# options runs on the Vulkan
# renderer through tools/vkhost, and the last frame of each lane must be
# the same picture, byte for byte. Both run on lavapipe here, so this says
# the two device layers do the same thing with the shared renderer, not
# that a Windows driver agrees.
#
# d3d12host also fails a lane when the core breaks the hardware render
# interface's contract (a frame without a texture, no wait_sync_index
# before a hand-over, a fence that never arrives), and three lanes run with
# the Vulkan validation layer under vkd3d-proton: a D3D12 resource used in
# a state it is not in shows up there as an image in the wrong layout.
# d3d11host offers version 2 of the D3D11 interface (the context shared
# by lock_context) and fails a lane on a breach of that; one lane more
# runs on version 1, and one with vertex buffers a frame outgrows.
#
#   sh tools/d3dhost/core.sh [core.so]
# core.so: the Linux core built with HAVE_HW=1 (default
# ./mednafen_psx_hw_libretro.so). D3DHOST_WINBUILD=<dir> keeps the Windows
# build tree there between runs. Needs run.sh's tools, make, python3 and
# the Vulkan validation layer.
set -e
cd "$(dirname "$0")/../.."
CACHE="${D3DHOST_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-d3dhost}"
# (a wrapper from before Direct3D 9 was run does not load DXVK's)
{ [ -x "$CACHE/wine.sh" ] && grep -q "d3d9," "$CACHE/wine.sh"; } || sh tools/d3dhost/run.sh
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
[ -f "$CORE" ] || { echo "no Linux core at $CORE (make HAVE_HW=1)"; exit 1; }
P=beetle_psx_hw
FRAMES=20
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

# The Windows core, out of tree: its objects have the Linux build's names.
W="${D3DHOST_WINBUILD:-$T/win}"
mkdir -p "$W"
git ls-files -co --exclude-standard -z | xargs -0 cp -u --parents -t "$W"
make -s -C "$W" platform=win CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ \
   HAVE_HW=1 -j"$(nproc)" > "$T/build.log" 2>&1 ||
   { grep -n "error" "$T/build.log" | head -20; echo "the Windows core did not build"; exit 1; }
cp "$W/mednafen_psx_hw_libretro.dll" "$T/"
x86_64-w64-mingw32-gcc -O1 -Wall -Ilibretro-common/include tools/d3dhost/d3d12host.c \
   -o "$T/d3d12host.exe" -ld3d12 -ldxguid
x86_64-w64-mingw32-gcc -O1 -Wall -Ilibretro-common/include tools/d3dhost/d3d11host.c \
   -o "$T/d3d11host.exe" -ld3d11 -ldxguid
x86_64-w64-mingw32-gcc -O1 -Wall -Ilibretro-common/include tools/d3dhost/d3d9host.c \
   -o "$T/d3d9host.exe" -ld3d9
make -s -C tools/vkhost vkhost
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/ppm_near" tools/d3dhost/ppm_near.c
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/raw10_near" tools/d3dhost/raw10_near.c

# No BIOS file in either system directory: both boot the built-in OpenBIOS.
mkdir -p "$T/sys" "$T/save"
python3 tools/rhi_coherence/gen_frame_exe.py "$T/frame.exe" drawarea feedback
python3 tools/vkhost/gen_semi_exe.py "$T/semi.exe"
# (runs of feedback triangles: the renderer puts those that cannot cover
# the same pixel in one draw, which here reads one copy of the target. A
# triangle joined to one it overlaps reads the copy from before that one
# drew, and the picture differs from Vulkan's)
python3 tools/vkhost/gen_semi_exe.py "$T/batches.exe" batches
# (a page the GPU rendered, sampled for frames on end and written again
# every fourth, and a sprite drawn over what it samples: the copy the D3D
# layers read rendered textures from is kept while nothing changed, and
# made again when something did; tools/rhi_coherence/snapshot_lanes.sh)
python3 tools/rhi_coherence/gen_frame_exe.py "$T/sparse.exe" drawarea feedback static sparse light
python3 tools/rhi_coherence/gen_frame_exe.py "$T/selfread.exe" drawarea static selfread
# (a still picture with VRAM written every frame in a colour of that
# frame: inside the display area, by each way there is, and on its edges
# alone. The picture a frame presents is kept while nothing it was made
# from is written; tools/rhi_coherence/keep_lanes.sh)
python3 tools/rhi_coherence/gen_keep_exe.py "$T/shown.exe" draw tri fill copy upload
python3 tools/rhi_coherence/gen_keep_exe.py "$T/beside.exe" beside
# (a 4 bpp texture ending in VRAM's last column, sampled while the
# framebuffer in column 0 is drawn, and a column drawn to and sampled in
# one frame: the words a draw is taken to sample are the ones it does;
# tools/rhi_coherence/texel_edge_lanes.sh)
python3 tools/rhi_coherence/gen_edge_exe.py "$T/texedge.exe" pass
python3 tools/rhi_coherence/gen_edge_exe.py "$T/texread.exe" read

BASE="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_internal_resolution=1x(native);${P}_filter=nearest"
last="$(printf 'frame_%04d.ppm' "$FRAMES")"
fail=0

# lane11 <name> <content> <vars> <vulkan lane> [directory]: the content on
# D3D11, its last frame against that Vulkan lane's.
# The Vulkan reference runs each get an empty save directory. With one
# shared, the renderer's pipeline list grew lane by lane and every later
# run built all of it before its first frame: seven seconds a run where
# two do. (The warm-up has its own lanes, tools/vkhost/pipeline_warm.sh;
# the D3D hosts do share theirs, so that their lists are read here.)
vk_save() {
   rm -rf "$T/save_vk"
   mkdir -p "$T/save_vk"
   echo "$T/save_vk"
}
# d3d_pair <tag> <options> <content> <frames> [ram tag]: both D3D hosts
# on a content, side by side; each leaves <host>_<tag>.log and its exit
# status in <host>_<tag>.status. With a ram tag, VRAM as the content
# copied it into RAM goes to <ram tag>_<host>.bin.
d3d_pair() {
   pair_pids=
   for pair_host in d3d12 d3d11; do
      (
         cd "$T" || exit 1
         [ -n "$5" ] && export D3D12HOST_RAM_OUT="${5}_$pair_host.bin:100000:100000"
         # (a save directory each: they run at once, and write memory cards)
         pair_save=save
         [ "$pair_host" = d3d11 ] && pair_save=save11
         mkdir -p "$pair_save"
         if D3D12HOST_VARS="$2" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="$pair_save" \
               xvfb-run -a timeout 600 "$CACHE/wine.sh" "./${pair_host}host.exe" \
               mednafen_psx_hw_libretro.dll "$3" "$4" "${pair_host}_$1" > "${pair_host}_$1.log" 2>&1 < /dev/null; then
            echo 0 > "${pair_host}_$1.status"
         else
            echo 1 > "${pair_host}_$1.status"
         fi
      ) &
      pair_pids="$pair_pids $!"
   done
   for pair_pid in $pair_pids; do
      wait "$pair_pid" || true
   done
}
# (in two halves, so that the picture lanes can run it beside the D3D12
# host: lane11_run only runs the host and leaves its exit status in a file)
lane11_run() {
   d="${5:-$T}"
   mkdir -p "$d/save11"
   if (cd "$d" && D3D12HOST_VARS="$BASE;$3" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save11 \
         xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d11host.exe \
         mednafen_psx_hw_libretro.dll "$2.exe" "$FRAMES" "d3d11_$1" > "d3d11_$1.log" 2>&1); then
      echo 0 > "$d/d3d11_$1.status"
   else
      echo 1 > "$d/d3d11_$1.status"
   fi
}
lane11() {
   lane11_run "$@"
   lane11_check "$@"
}
lane11_check() {
   d="${5:-$T}"
   if [ "$(cat "$d/d3d11_$1.status" 2>/dev/null)" != 0 ]; then
      grep "d3d11host\|D3D11\]" "$d/d3d11_$1.log" | tail -5
      echo "$1: the core did not run on D3D11, or broke the interface's contract"
      fail=1
   elif grep -q "\[D3D11\]" "$d/d3d11_$1.log"; then
      grep "\[D3D11\]" "$d/d3d11_$1.log" | sort | uniq -c | head -5
      echo "$1: the D3D11 device layer reported errors"
      fail=1
   elif cmp -s "$T/vk_$4/$last" "$d/d3d11_$1/$last"; then
      case " $D3D11_NEAR " in
         *" $1:"*) echo "$1: same picture on D3D11 now: take it off D3D11_NEAR"; fail=1 ;;
         *) echo "$1: same picture on D3D11" ;;
      esac
   else
      bound=""
      for n in $D3D11_NEAR; do
         [ "${n%%:*}" = "$1" ] && bound="${n#*:}"
      done
      if [ -n "$bound" ] && near=$("$T/ppm_near" "$T/vk_$4/$last" "$d/d3d11_$1/$last" "${bound%%:*}" "${bound#*:}"); then
         echo "$1: D3D11 within its bound of Vulkan ($near)"
      else
         echo "$1: D3D11 and Vulkan draw different pictures${near:+ ($near)}"
         fail=1
      fi
   fi
}
# Lanes whose D3D11 picture is not Vulkan's to the bit, as
# name:pixels:delta, the most that may differ. The two filters there add
# products of colours and weights; nothing in the shader says in what
# order (it is not declared precise), a driver may fuse a product and a
# sum into one rounding, and lavapipe does so differently for the SPIR-V
# DXVK makes of the DXBC and for the Vulkan renderer's own
# (tools/d3dhost/ops.sh shows the sum exact once it is precise). A lane
# listed here that matches fails, so the list cannot go stale.
D3D11_NEAR="bilinear:16:2 composite:4:1"
while IFS='|' read -r name content layers vars; do
   [ -n "$name" ] || continue
   VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$BASE;$vars" \
      tools/vkhost/vkhost "$CORE" "$T/$content.exe" - "$FRAMES" "$T/vk_$name" \
      > "$T/vk_$name.log" 2>&1 || { tail -5 "$T/vk_$name.log"; echo "$name: vkhost failed"; exit 1; }
   # The two D3D hosts side by side: they share nothing but the prefix.
   lane11_run "$name" "$content" "$vars" "$name" < /dev/null &
   lane11_pid=$!
   if ! (cd "$T" && D3D12HOST_VARS="$BASE;$vars" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save \
         VK_INSTANCE_LAYERS="$layers" xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
         mednafen_psx_hw_libretro.dll "$content.exe" "$FRAMES" "d3d_$name" > "d3d_$name.log" 2>&1 < /dev/null); then
      grep "d3d12host\|D3D12\]" "$T/d3d_$name.log" | tail -5
      echo "$name: the core did not run on D3D12, or broke the interface's contract"
      fail=1
      wait "$lane11_pid" || true
      lane11_check "$name" "$content" "$vars" "$name"
      continue
   fi
   if grep -q "\[D3D12\]" "$T/d3d_$name.log"; then
      grep "\[D3D12\]" "$T/d3d_$name.log" | sort | uniq -c | head -5
      echo "$name: the D3D12 device layer reported errors"
      fail=1
   fi
   if [ -n "$layers" ]; then
      n=$(grep -c "Validation Error" "$T/d3d_$name.log" || true)
      if [ "$n" != 0 ]; then
         grep -m3 "Validation Error" "$T/d3d_$name.log" | cut -c1-400
         echo "$name: $n Vulkan validation errors under vkd3d-proton"
         fail=1
      fi
   fi
   if cmp -s "$T/vk_$name/$last" "$T/d3d_$name/$last"; then
      echo "$name: same picture"
   else
      echo "$name: D3D12 and Vulkan draw different pictures"
      fail=1
   fi
   wait "$lane11_pid" || true
   lane11_check "$name" "$content" "$vars" "$name"
done <<LANES
plain|frame||
2x|frame|VK_LAYER_KHRONOS_validation|${P}_internal_resolution=2x
4x|frame||${P}_internal_resolution=4x
semi|semi||
semi2x|semi|VK_LAYER_KHRONOS_validation|${P}_internal_resolution=2x
batches|batches||
batches2x|batches|VK_LAYER_KHRONOS_validation|${P}_internal_resolution=2x
bilinear|frame||${P}_filter=bilinear
smoothing|frame||${P}_internal_resolution=2x;${P}_adaptive_smoothing=enabled
composite|frame||${P}_video_cable=composite
pgxp|frame||${P}_internal_resolution=2x;${P}_pgxp_mode=memory only
vram|frame|VK_LAYER_KHRONOS_validation|${P}_display_vram=enabled
kept|sparse||${P}_internal_resolution=2x
selfread|selfread||
shown|shown||
beside|beside||${P}_internal_resolution=2x
texedge|texedge||${P}_internal_resolution=2x
texread|texread||
msaa|semi|VK_LAYER_KHRONOS_validation|${P}_internal_resolution=2x;${P}_msaa=4x
msaa4x|semi||${P}_internal_resolution=4x;${P}_msaa=4x
msaabatches|batches||${P}_internal_resolution=2x;${P}_msaa=4x
msaaframe|frame|VK_LAYER_KHRONOS_validation|${P}_internal_resolution=2x;${P}_msaa=4x
msaaself|selfread||${P}_internal_resolution=2x;${P}_msaa=4x
msaadepth|semi||${P}_internal_resolution=2x;${P}_msaa=4x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled
LANES
# Multisampling, on VRAM itself: tools/glhost/gen_copy_exe.py makes
# overlapping, wrapping and masked VRAM to VRAM copies over uploaded and
# rendered pixels and reads all of VRAM back into RAM. With 4x MSAA the D3D
# layers draw those copies (they cannot store to a multisampled image) and
# read VRAM back through a resolve; what lands in RAM must be what the
# Vulkan renderer leaves there, which tools/glhost/copy_lanes.sh holds to
# a model of the hardware.
python3 tools/glhost/gen_copy_exe.py "$T/copy.exe"
CV="$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x;${P}_msaa=4x"
VKHOST_NEGOTIATION=1 VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
   VKHOST_VARS="${P}_renderer=hardware_vk;$CV" VKHOST_RAM_OUT="$T/copy_vk.bin:100000:100000" \
   tools/vkhost/vkhost "$CORE" "$T/copy.exe" - 120 "$T/vk_copy" > "$T/vk_copy.log" 2>&1 ||
   { tail -5 "$T/vk_copy.log"; echo "copies: vkhost failed"; exit 1; }
d3d_pair copy "$CV" copy.exe 120 copy
for host in d3d12 d3d11; do
   if [ "$(cat "$T/${host}_copy.status" 2>/dev/null)" != 0 ]; then
      grep "host\]" "$T/${host}_copy.log" | tail -3
      echo "copies: the content did not run on $host with MSAA"
      fail=1
   elif [ ! -s "$T/copy_$host.bin" ]; then
      echo "copies: no RAM written on $host (a wine.sh from before D3D12HOST_RAM_OUT? run tools/d3dhost/run.sh)"
      fail=1
   elif cmp -s "$T/copy_vk.bin" "$T/copy_$host.bin"; then
      echo "copies: VRAM as Vulkan leaves it on $host with 4x MSAA"
   else
      echo "copies: VRAM differs from Vulkan's on $host with 4x MSAA"
      fail=1
   fi
done
# HDR: the frame handed over is 10 bits a channel, HDR10. Its texels are
# compared as they are, not cut to 8 bits. The encode is a chain of
# powers and products whose rounding a driver may take either way, as in
# the filter lanes: up to 512 texels of a frame may differ, by one step
# of 1023.
while IFS='|' read -r name content vars; do
   [ -n "$name" ] || continue
   HV="${P}_pgxp_mode=disabled;${P}_internal_resolution=2x;${P}_filter=nearest;${P}_color_format=30bit_hdr;$vars"
   VKHOST_DUMP_RAW=1 VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$HV" \
      tools/vkhost/vkhost "$CORE" "$T/$content.exe" - "$FRAMES" "$T/vk_$name" \
      > "$T/vk_$name.log" 2>&1 || { tail -5 "$T/vk_$name.log"; echo "$name: vkhost failed"; exit 1; }
   if ! grep -q "dumped .* fmt 64)" "$T/vk_$name.log"; then
      echo "$name: the Vulkan frame is not 10 bits a channel"
      fail=1
      continue
   fi
   d3d_pair "$name" "$HV" "$content.exe" "$FRAMES"
   for host in d3d12 d3d11; do
      if [ "$(cat "$T/${host}_$name.status" 2>/dev/null)" != 0 ]; then
         grep "host\]" "$T/${host}_$name.log" | tail -3
         echo "$name: the content did not run on $host in HDR"
         fail=1
      elif ! grep -q "texture, format 24," "$T/${host}_$name.log"; then
         echo "$name: the $host frame is not 10 bits a channel"
         fail=1
      elif near=$("$T/raw10_near" "$T/vk_$name/$last.raw" "$T/${host}_$name/${last%.ppm}.raw" 512 1); then
         echo "$name: $host within its bound of Vulkan ($near)"
      else
         echo "$name: $host and Vulkan hand over different HDR frames ($near)"
         fail=1
      fi
   done
done <<LANES
hdr|semi|
hdrframe|frame|
hdrmsaa|semi|${P}_msaa=4x
LANES
# HD texture replacement, with small synthetic packs made as
# tools/tt_replace/hd_upload.sh and fused_page_sync.sh make them (what the
# content uploads is dumped, then scaled 4x with a per-texel pattern, so
# every mip level of a replacement differs from the native texture):
#   - hd: one replaced texture, sampled as it was uploaded;
#   - hdfused: a 4 bpp page uploaded as two halves, both replaced, so
#     draws across it sample a fused page, which is cleared and then
#     filled, every mip level, with image blits. The D3D layers draw
#     those (commandbuffer_blit_image).
# At 2x and 4x the pack must be used on Vulkan, D3D12 must draw Vulkan's
# picture, and D3D11 must be within 64 pixels by 2 of 255 of it (its
# texture filter's arithmetic rounds as in the filter lanes).
for hd in hd hdfused; do
   mkdir -p "$T/$hd"
   if [ "$hd" = hd ]; then
      python3 tools/rhi_coherence/gen_frame_exe.py "$T/$hd/hd.exe" static
   else
      python3 tools/tt_replace/gen_clut_exe.py "$T/$hd/hd.exe" static
   fi
   HD="$BASE;${P}_track_textures=enabled;${P}_hd_caching_method=lazy_sync"
   VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$HD;${P}_dump_textures=enabled;${P}_replace_textures=disabled;${P}_internal_resolution=2x" \
      tools/vkhost/vkhost "$CORE" "$T/$hd/hd.exe" - "$FRAMES" "$T/vk_${hd}off" > "$T/vk_${hd}off.log" 2>&1 ||
      { tail -5 "$T/vk_${hd}off.log"; echo "$hd: vkhost failed"; exit 1; }
   python3 tools/tt_replace/make_pack.py "$T/$hd/hd-texture-dump" "$T/$hd/hd-texture-replacements" > /dev/null
   for res in 2x 4x; do
      HV="$HD;${P}_dump_textures=disabled;${P}_replace_textures=enabled;${P}_internal_resolution=$res"
      VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" VKHOST_VARS="${P}_renderer=hardware_vk;$HV" \
         tools/vkhost/vkhost "$CORE" "$T/$hd/hd.exe" - "$FRAMES" "$T/vk_$hd$res" > "$T/vk_$hd$res.log" 2>&1 ||
         { tail -5 "$T/vk_$hd$res.log"; echo "$hd $res: vkhost failed"; exit 1; }
      d3d_pair "$hd$res" "$HV" "$hd/hd.exe" "$FRAMES"
      for host in d3d12 d3d11; do
         if [ "$(cat "$T/${host}_$hd$res.status" 2>/dev/null)" != 0 ]; then
            grep "host\]" "$T/${host}_$hd$res.log" | tail -3
            echo "$hd $res: the content did not run on $host"
            fail=1
         elif grep -q "blit could not be drawn" "$T/${host}_$hd$res.log"; then
            echo "$hd $res: $host could not draw an image blit"
            fail=1
         elif cmp -s "$T/vk_$hd$res/$last" "$T/${host}_$hd$res/$last"; then
            echo "$hd $res: same picture on $host"
         elif [ "$host" = d3d11 ] && near=$("$T/ppm_near" "$T/vk_$hd$res/$last" "$T/${host}_$hd$res/$last" 64 2); then
            echo "$hd $res: $host within its bound of Vulkan ($near)"
         else
            echo "$hd $res: $host and Vulkan draw different pictures"
            fail=1
         fi
      done
   done
   # (with the pack off the picture must be another, or nothing was shown)
   if cmp -s "$T/vk_${hd}2x/$last" "$T/vk_${hd}off/$last"; then
      echo "$hd: the replacement pack was not used"
      fail=1
   fi
done
# The D3D11 interface's version 1: no turn-taking, one frame, handed over
# as the view at pixel shader register 0.
D3D11HOST_VERSION=1 lane11 v1 frame "" plain
if ! grep -q "interface version 1" "$T/d3d11_v1.log"; then
   echo "v1: the lane did not run on version 1"
   fail=1
fi
# Pipelines: a session lists the pipelines it drew with and stores them
# compiled (rhi_d3d12_cache_*); the next one makes them before its first
# frame. So a second session of the same content adds none - it rewrites
# the file only when one was added - and draws the same picture.
mkdir -p "$T/save_p"
for run in 1 2; do
   (cd "$T" && D3D12HOST_VARS="$BASE;${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR=save_p xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
      mednafen_psx_hw_libretro.dll semi.exe "$FRAMES" "d3d_pipelines$run" > "d3d_pipelines$run.log" 2>&1) ||
      { echo "pipelines: session $run failed"; fail=1; }
done
f="$T/save_p/Beetle PSX HW/d3d12_pipelines.bin"
if ! grep -q "\[D3D12 pipelines\]" "$T/d3d_pipelines1.log" || [ ! -s "$f" ]; then
   echo "pipelines: the first session wrote no pipelines file"
   fail=1
elif grep -q "\[D3D12 pipelines\]" "$T/d3d_pipelines2.log"; then
   echo "pipelines: the second session made pipelines the first had not listed"
   fail=1
elif ! grep -q "\[D3D12 warm\] [1-9][0-9]* listed pipelines made on [1-9] threads, 0 refused" "$T/d3d_pipelines2.log"; then
   echo "pipelines: the second session did not make the listed pipelines on its threads"
   grep "\[D3D12 warm\]" "$T/d3d_pipelines2.log"
   fail=1
elif ! cmp -s "$T/d3d_pipelines1/$last" "$T/d3d_pipelines2/$last" ||
      ! cmp -s "$T/d3d_pipelines2/$last" "$T/d3d_semi2x/$last"; then
   echo "pipelines: a session drawing from listed pipelines draws another picture"
   fail=1
else
   echo "pipelines: $(grep -o "[0-9]* listed, [0-9]* bytes" "$T/d3d_pipelines1.log" | tail -1) compiled; the second session added none ($(grep -o "[0-9]* listed pipelines made on [0-9]* threads" "$T/d3d_pipelines2.log" | tail -1))"
fi
# D3D11 has no pipelines, but blend, rasterizer, depth and input layout
# objects: a session lists the ones it drew with in
# <save>/Beetle PSX HW/d3d11_states.bin and the next makes them as its
# device opens. A second session that had to make one at a draw would
# write the file again, and say so; it must not, and draws the same
# picture.
mkdir -p "$T/save_s"
for run in 1 2; do
   (cd "$T" && D3D12HOST_VARS="$BASE;${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR=save_s xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d11host.exe \
      mednafen_psx_hw_libretro.dll semi.exe "$FRAMES" "d3d11_states$run" > "d3d11_states$run.log" 2>&1) ||
      { echo "states: session $run failed"; fail=1; }
done
f="$T/save_s/Beetle PSX HW/d3d11_states.bin"
if ! grep -q "\[D3D11 states\]" "$T/d3d11_states1.log" || [ ! -s "$f" ]; then
   echo "states: the first D3D11 session wrote no states file"
   fail=1
elif grep -q "\[D3D11 states\]" "$T/d3d11_states2.log"; then
   echo "states: the second D3D11 session made objects the first had not listed"
   fail=1
elif ! cmp -s "$T/d3d11_states1/$last" "$T/d3d11_states2/$last" ||
      ! cmp -s "$T/d3d11_states2/$last" "$T/d3d11_semi2x/$last"; then
   echo "states: a D3D11 session drawing with listed objects draws another picture"
   fail=1
else
   echo "states: $(grep -o "[0-9]* states and [0-9]* input layouts" "$T/d3d11_states1.log" | tail -1) listed on D3D11; the second session added none"
fi
# A frame that needs more upload memory than a frame context starts with:
# the device layer built with 64 KB per block. The content's frames stage
# about 360 KB, most of it in single pieces larger than a block, so every
# frame runs into further blocks and into ones made for a piece. Same
# picture.
# The D3D11 layer likewise with 4 KB vertex and index buffers, which the
# content's frames outgrow.
rm -f "$W/rhi/rhi_lib_d3d12.o" "$W/rhi/rhi_lib_d3d11.o"
if make -s -C "$W" platform=win CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ \
      HAVE_HW=1 EXTRA_FLAGS="-DRHI_D3D12_UPLOAD_BYTES=65536 -DRHI_D3D11_VERTEX_BYTES=4096 -DRHI_D3D11_INDEX_BYTES=4096" \
      -j"$(nproc)" > "$T/build2.log" 2>&1; then
   mkdir -p "$T/small"
   cp "$W/mednafen_psx_hw_libretro.dll" "$T/small/"
   cp "$T/d3d12host.exe" "$T/d3d11host.exe" "$T/frame.exe" "$T/small/"
   mkdir -p "$T/small/sys" "$T/small/save"
   if (cd "$T/small" && D3D12HOST_VARS="$BASE" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save \
         xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d12host.exe mednafen_psx_hw_libretro.dll frame.exe \
         "$FRAMES" out > out.log 2>&1) && ! grep -q "\[D3D12\]" "$T/small/out.log" &&
         cmp -s "$T/small/out/$last" "$T/vk_plain/$last"; then
      echo "upload blocks: same picture with frames larger than a block"
   else
      grep "\[D3D12\]" "$T/small/out.log" | sort | uniq -c | head -3
      echo "upload blocks: a frame larger than a block draws another picture"
      fail=1
   fi
   lane11 "small buffers" frame "" plain "$T/small"
else
   grep -n "error" "$T/build2.log" | head; echo "upload blocks: build failed"; fail=1
fi
rm -f "$W/rhi/rhi_lib_d3d12.o" "$W/rhi/rhi_lib_d3d11.o"

# Direct3D 9 (rhi/rhi_lib_d3d9.c), so far the frame's way to the frontend:
# the software rasterizer's picture in a texture of the device's, by the
# rules of libretro_d3d9.h. tools/d3dhost/d3d9host.c runs the core with
# the device and without one, and every fifth frame must be the same
# picture, byte for byte; it fails a run that hands a frame over without
# the device held or without wait_sync_index first, that holds the device
# where the frontend needs it, or that leaves something on the device at
# context_destroy, so that it cannot be reset. The lanes: two sync
# indices, one, and three with gaps between them; the device lost and
# reset in the middle of the run; a frame larger than the textures made at
# the start.
lane9()
{
   # $1 name, $2 options, $3... environment for the host
   name9="$1"; vars9="$2"; shift 2
   for mode9 in hardware_d3d9 software; do
      (cd "$T" && env "$@" D3D12HOST_VARS="${P}_renderer=$mode9;$vars9" D3D12HOST_DUMP_EVERY=5 \
         D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save9 \
         xvfb-run -a timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
         frame.exe "$FRAMES" "d3d9_${name9}_$mode9" > "d3d9_${name9}_$mode9.log" 2>&1) ||
      {
         grep "d3d9host\]\|D3D9\]" "$T/d3d9_${name9}_$mode9.log" | tail -4
         echo "$name9: the Direct3D 9 host failed ($mode9)"; fail=1; return
      }
   done
   if ! grep -q "Direct3D 9 context" "$T/d3d9_${name9}_hardware_d3d9.log"; then
      echo "$name9: the core asked for no Direct3D 9 context"; fail=1; return
   fi
   n9=0
   for f9 in "$T/d3d9_${name9}_software"/*.ppm; do
      n9=$((n9 + 1))
      cmp -s "$f9" "$T/d3d9_${name9}_hardware_d3d9/$(basename "$f9")" ||
         { echo "$name9: $(basename "$f9") is another picture on Direct3D 9"; fail=1; return; }
   done
   [ "$n9" -gt 0 ] || { echo "$name9: no frames"; fail=1; return; }
   echo "$name9: same picture on Direct3D 9, $n9 frames ($(grep -o "device resets [0-9]*" "$T/d3d9_${name9}_hardware_d3d9.log"))"
}
mkdir -p "$T/save9"
lane9 "d3d9" ""
lane9 "d3d9-one-index" "" D3D9HOST_SYNC_MASK=1
lane9 "d3d9-three-indices" "" D3D9HOST_SYNC_MASK=0x15
lane9 "d3d9-reset" "" D3D9HOST_RESET_AT=12
lane9 "d3d9-larger-frame" "${P}_internal_resolution=4x" D3D9HOST_RESET_AT=7

[ "$fail" = 0 ] || exit 1
echo "d3dhost: the D3D12 and D3D11 renderers match the Vulkan renderer (D3D11 within a bound on: $D3D11_NEAR)"
