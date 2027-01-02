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
# the Vulkan validation layer. Its frames take some 5 GB of TMPDIR.
# One display for all of it: the programs that run side by side share a
# wine session, whose desktop is on the display of whichever was first, and
# with a display each the other one could lose it.
if [ -z "${D3DHOST_DISPLAY:-}" ]; then
   D3DHOST_DISPLAY=1
   export D3DHOST_DISPLAY
   exec xvfb-run -a sh "$0" "$@"
fi
set -e
cd "$(dirname "$0")/../.."
CACHE="${D3DHOST_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-d3dhost}"
# (a wrapper from before Direct3D 9 was run does not load DXVK's)
{ [ -x "$CACHE/wine.sh" ] && grep -q D3DHOST_INPUT "$CACHE/wine.sh"; } || sh tools/d3dhost/run.sh
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
[ -f "$CORE" ] || { echo "no Linux core at $CORE (make HAVE_HW=1)"; exit 1; }
P=beetle_psx_hw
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
make -s -C tools/glhost glhost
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
# (for the ACES 2.0 table, used once it is made: some 265 frames)
python3 tools/rhi_coherence/gen_frame_exe.py "$T/still.exe" static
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
python3 tools/rhi_coherence/gen_edge_exe.py "$T/soft.exe" soft
# (single triangles: halves of sprites, mirrored or not, which are sampled as
# 2D artwork, and ones of a mesh, which are not)
python3 tools/glhost/gen_prim_exe.py "$T/half.exe" axis+tex+raw+one+flipped
python3 tools/glhost/gen_prim_exe.py "$T/mesh.exe" tex+window+semi
python3 tools/rhi_coherence/gen_edge_exe.py "$T/texread.exe" read

BASE="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_internal_resolution=1x(native);${P}_filter=nearest"
# How many frames of a content are drawn; the last one is compared. Some
# show all they have from the third on, the scene of gen_frame_exe.py from
# the twelfth; a sparse one copies its picture only every fourth.
frames_of() {
   case "$1" in
      semi*|batches*|shown*|beside*|texedge*|texread*) FRAMES=8 ;;
      sparse*) FRAMES=20 ;;
      still*) FRAMES=350 ;;
      *) FRAMES=14 ;;
   esac
   last="$(printf 'frame_%04d.ppm' "$FRAMES")"
}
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
               timeout 600 "$CACHE/wine.sh" "./${pair_host}host.exe" \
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
         timeout 600 "$CACHE/wine.sh" ./d3d11host.exe \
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
D3D11_NEAR="bilinear:16:2 smoothing:256:1 composite:4:1"
while IFS='|' read -r name content layers vars; do
   [ -n "$name" ] || continue
   frames_of "$content"
   VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$BASE;$vars" \
      tools/vkhost/vkhost "$CORE" "$T/$content.exe" - "$FRAMES" "$T/vk_$name" \
      > "$T/vk_$name.log" 2>&1 || { tail -5 "$T/vk_$name.log"; echo "$name: vkhost failed"; exit 1; }
   # The two D3D hosts side by side: they share nothing but the prefix.
   lane11_run "$name" "$content" "$vars" "$name" < /dev/null &
   lane11_pid=$!
   if ! (cd "$T" && D3D12HOST_VARS="$BASE;$vars" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save \
         VK_INSTANCE_LAYERS="$layers" timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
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
      # (a layer older than the driver does not know every structure that
      # vkd3d-proton asks the driver about, and says so: nothing of ours)
      grep "Validation Error" "$T/d3d_$name.log" |
         grep -v "structure with unknown VkStructureType" > "$T/said_$name.txt" || true
      n=$(wc -l < "$T/said_$name.txt")
      if [ "$n" != 0 ]; then
         head -n 3 "$T/said_$name.txt" | cut -c1-400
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
half|half||
half4x|half||${P}_internal_resolution=4x
mesh4x|mesh||${P}_internal_resolution=4x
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
softedge|soft||${P}_filter=bilinear;${P}_internal_resolution=2x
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
# Mirrored rectangles, many over the edge of their page or through a texture
# window (tools/glhost/gen_flip_exe.py; tools/glhost/flip_lanes.sh holds
# Vulkan to the Software renderer): the same VRAM.
python3 tools/glhost/gen_flip_exe.py "$T/flip.exe"
FV="$BASE;${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x"
VKHOST_NEGOTIATION=1 VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
   VKHOST_VARS="${P}_renderer=hardware_vk;$FV" VKHOST_RAM_OUT="$T/flip_vk.bin:100000:20000" \
   tools/vkhost/vkhost "$CORE" "$T/flip.exe" - 90 "$T/vk_flip" > "$T/vk_flip.log" 2>&1 ||
   { tail -5 "$T/vk_flip.log"; echo "flips: vkhost failed"; exit 1; }
d3d_pair flip "$FV" flip.exe 90 flip
for host in d3d12 d3d11; do
   if [ "$(cat "$T/${host}_flip.status" 2>/dev/null)" = 0 ] && [ -s "$T/flip_$host.bin" ] &&
         cmp -s -n 131072 "$T/flip_vk.bin" "$T/flip_$host.bin"; then
      echo "flips: VRAM as Vulkan leaves it on $host"
   else
      echo "flips: $host failed or leaves other VRAM than Vulkan"
      fail=1
   fi
done
# Random primitives (tools/glhost/gen_prim_exe.py; tools/glhost/prim_lanes.sh
# holds Vulkan to the Software renderer): the same VRAM, blended and masked
# at native resolution, and with the wide colours of HDR output.
while IFS='|' read -r name kinds vars; do
   [ -n "$name" ] || continue
   python3 tools/glhost/gen_prim_exe.py "$T/$name.exe" "$kinds"
   PV="${P}_renderer_software_fb=disabled;${P}_pgxp_mode=disabled;${P}_dither_mode=disabled;$vars"
   VKHOST_NEGOTIATION=1 VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$(vk_save)" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$PV" VKHOST_RAM_OUT="$T/${name}_vk.bin:100000:20000" \
      tools/vkhost/vkhost "$CORE" "$T/$name.exe" - 60 "$T/vk_$name" > "$T/vk_$name.log" 2>&1 ||
      { tail -5 "$T/vk_$name.log"; echo "$name: vkhost failed"; exit 1; }
   d3d_pair "$name" "$PV" "$name.exe" 60 "$name"
   for host in d3d12 d3d11; do
      if [ "$(cat "$T/${host}_$name.status" 2>/dev/null)" = 0 ] && [ -s "$T/${name}_$host.bin" ] &&
            cmp -s -n 131072 "$T/${name}_vk.bin" "$T/${name}_$host.bin"; then
         echo "$name: VRAM as Vulkan leaves it on $host"
      else
         echo "$name: $host failed or leaves other VRAM than Vulkan"
         fail=1
      fi
   done
done <<EOF
prims|quad+tex+raw+mask+semi|${P}_internal_resolution=1x(native);${P}_color_format=24bit
prims_hdr|quad+tex+grey|${P}_internal_resolution=1x(native);${P}_color_format=30bit_hdr
EOF
# HDR: the frame handed over is 10 bits a channel, HDR10. Its texels are
# compared as they are, not cut to 8 bits. The encode is a chain of
# powers and products whose rounding a driver may take either way, as in
# the filter lanes: up to 512 texels of a frame may differ, by one step
# of 1023.
while IFS='|' read -r name content vars; do
   [ -n "$name" ] || continue
   frames_of "$content"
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
hdraces2|frame|${P}_hdr_display_transform=aces2
hdrcube|still|${P}_hdr_display_transform=aces2full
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
# picture, and D3D11 must be within 256 pixels by 2 of 255 of it (its
# texture filter's arithmetic rounds as in the filter lanes).
frames_of hd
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
         elif [ "$host" = d3d11 ] && near=$("$T/ppm_near" "$T/vk_$hd$res/$last" "$T/${host}_$hd$res/$last" 256 2); then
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
frames_of frame
D3D11HOST_VERSION=1 lane11 v1 frame "" plain
if ! grep -q "interface version 1" "$T/d3d11_v1.log"; then
   echo "v1: the lane did not run on version 1"
   fail=1
fi
# Pipelines: a session lists the pipelines it drew with and stores them
# compiled (rhi_d3d12_cache_*); the next one makes them before its first
# frame. So a second session of the same content adds none - it rewrites
# the file only when one was added - and draws the same picture.
frames_of semi
mkdir -p "$T/save_p"
for run in 1 2; do
   (cd "$T" && D3D12HOST_VARS="$BASE;${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR=save_p timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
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
# And the first session of all, with no file, makes none at a draw: the
# renderer asks for every one it draws with before its first frame
# (renderer_prepare_pipelines). Each run has an empty save directory:
# every way to blend, at 1x, 2x, multisampled and in HDR, and a picture of
# 24-bit words, as a movie's.
python3 tools/glhost/gen_copy_exe.py "$T/movie.exe" rgb24
while IFS='|' read -r name content vars; do
   frames_of "$content"
   mkdir -p "$T/save_first_$name"
   (cd "$T" && D3D12HOST_VARS="$BASE;$vars" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR="save_first_$name" timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
      mednafen_psx_hw_libretro.dll "$content.exe" "$FRAMES" "d3d_first_$name" \
      > "d3d_first_$name.log" 2>&1 < /dev/null) ||
      { echo "first session, $name: the core did not run"; fail=1; }
   made=$(sed -n 's/.*\[D3D12 pipelines\].* \([0-9]*\) made at a draw.*/\1/p' "$T/d3d_first_$name.log" | tail -1)
   if [ "$made" = 0 ]; then
      echo "first session, $name: every pipeline was made before the first frame ($(grep -o "[0-9]* listed pipelines made" "$T/d3d_first_$name.log" | tail -1))"
   else
      echo "first session, $name: ${made:-no count of the} pipelines made at a draw"
      fail=1
   fi
done <<EOF
1x|semi|${P}_internal_resolution=1x(native)
2x|semi|${P}_internal_resolution=2x
msaa|semi|${P}_internal_resolution=2x;${P}_msaa=4x
hdr|semi|${P}_internal_resolution=2x;${P}_color_format=30bit_hdr
movie|movie|${P}_internal_resolution=2x
smooth|semi|${P}_internal_resolution=3x;${P}_adaptive_smoothing=enabled
cable|semi|${P}_internal_resolution=2x;${P}_video_cable=composite
bloom|semi|${P}_internal_resolution=2x;${P}_color_format=30bit_hdr;${P}_hdr_bloom=intense
EOF
# Nor when the scale or sample count changes in play, and no draw waits for
# the threads either: the renderer goes on as it was until they are done.
# The compute programs both renderers have are made once: a second round of
# them only for a sample count's own.
while IFS='|' read -r name vars at size rounds; do
   mkdir -p "$T/save_change_$name"
   (cd "$T" && D3D12HOST_VARS="$BASE;$vars" D3D12HOST_VAR_AT="$at" D3D12HOST_VAR_PAUSE=15000 \
      D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save_change_$name" timeout 600 "$CACHE/wine.sh" \
      ./d3d12host.exe mednafen_psx_hw_libretro.dll semi.exe 10 "d3d_change_$name" \
      > "d3d_change_$name.log" 2>&1 < /dev/null) ||
      { echo "changed in play, $name: the core did not run"; fail=1; }
   made=$(sed -n 's/.*\[D3D12 pipelines\].* \([0-9]* made at a draw, [0-9]* waited for\).*/\1/p' "$T/d3d_change_$name.log" | tail -1)
   drawn=$(sed -n 2p "$T/d3d_change_$name/frame_0010.ppm" 2>/dev/null)
   again=$(grep -c "\[D3D12 warm\] [0-9]* compute pipelines made" "$T/d3d_change_$name.log")
   if [ "$again" != "$rounds" ]; then
      echo "changed in play, $name: compute pipelines were made in $again rounds, not $rounds"
      fail=1
   elif [ "$made" = "0 made at a draw, 0 waited for" ] && [ "$drawn" = "$size" ]; then
      echo "changed in play, $name: every pipeline was made while the renderer before it drew"
   else
      echo "changed in play, $name: ${made:-no count of the pipelines}, drawn at ${drawn:-no size}, not $size"
      fail=1
   fi
done <<EOF
scale|${P}_internal_resolution=4x|5:${P}_internal_resolution=2x|640 480|1
msaa|${P}_internal_resolution=2x|5:${P}_msaa=4x|640 480|2
EOF
frames_of semi
# D3D11 has no pipelines, but blend, rasterizer, depth and input layout
# objects: a session lists the ones it drew with in
# <save>/Beetle PSX HW/d3d11_states.bin and the next makes them as its
# device opens. A second session that had to make one at a draw would
# write the file again, and say so; it must not, and draws the same
# picture.
mkdir -p "$T/save_s"
for run in 1 2; do
   (cd "$T" && D3D12HOST_VARS="$BASE;${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR=save_s timeout 600 "$CACHE/wine.sh" ./d3d11host.exe \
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
# And with 24 descriptors a heap: every way to blend (semi.exe) goes
# through several heaps in a frame.
# The D3D11 layer likewise with 4 KB vertex and index buffers, which the
# content's frames outgrow.
# (what the two objects were is put back afterwards, for the next run)
frames_of frame
mkdir -p "$T/objects"
mv "$W/rhi/rhi_lib_d3d12.o" "$W/rhi/rhi_lib_d3d11.o" "$W/rhi/rhi_lib_d3d9.o" "$T/objects/"
if make -s -C "$W" platform=win CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ \
      HAVE_HW=1 EXTRA_FLAGS="-DRHI_D3D12_UPLOAD_BYTES=65536 -DRHI_D3D12_GPU_VIEWS=24 -DRHI_D3D11_VERTEX_BYTES=4096 -DRHI_D3D11_INDEX_BYTES=4096 -DRHI_D3D9_BUFFER_VERTICES=48" \
      -j"$(nproc)" > "$T/build2.log" 2>&1; then
   mkdir -p "$T/small"
   cp "$W/mednafen_psx_hw_libretro.dll" "$T/small/"
   cp "$T/d3d12host.exe" "$T/d3d11host.exe" "$T/frame.exe" "$T/small/"
   mkdir -p "$T/small/sys" "$T/small/save"
   if (cd "$T/small" && D3D12HOST_VARS="$BASE" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=save \
         timeout 600 "$CACHE/wine.sh" ./d3d12host.exe mednafen_psx_hw_libretro.dll frame.exe \
         "$FRAMES" out > out.log 2>&1) && ! grep -q "\[D3D12\]" "$T/small/out.log" &&
         cmp -s "$T/small/out/$last" "$T/vk_plain/$last"; then
      echo "upload blocks, descriptor heaps: same picture with frames larger than one"
   else
      grep "\[D3D12\]" "$T/small/out.log" | sort | uniq -c | head -3
      echo "upload blocks: a frame larger than a block draws another picture"
      fail=1
   fi
   cp "$T/semi.exe" "$T/small/"
   if (cd "$T/small" && D3D12HOST_VARS="$BASE;${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys \
         D3D12HOST_SAVE_DIR=save timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
         mednafen_psx_hw_libretro.dll semi.exe 8 heaps > heaps.log 2>&1) &&
         ! grep -q "\[D3D12\]" "$T/small/heaps.log" &&
         cmp -s "$T/small/heaps/frame_0008.ppm" "$T/d3d_first_2x/frame_0008.ppm"; then
      echo "descriptor heaps: same picture through several in a frame"
   else
      grep "\[D3D12\]" "$T/small/heaps.log" | sort | uniq -c | head -3
      echo "descriptor heaps: another picture through several in a frame"
      fail=1
   fi
   lane11 "small buffers" frame "" plain "$T/small"
   # D3D9 with a vertex buffer of 48, filled again some times in a frame
   cp "$T/d3d9host.exe" "$T/small/"
   for dir in "$T" "$T/small"; do
      (cd "$dir" && D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=2x" \
            D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=. timeout 600 "$CACHE/wine.sh" ./d3d9host.exe \
            mednafen_psx_hw_libretro.dll semi.exe 8 vertices9 > vertices9.log 2>&1 < /dev/null) ||
            { tail -3 "$dir/vertices9.log"; fail=1; }
   done
   if cmp -s "$T/vertices9/frame_0008.ppm" "$T/small/vertices9/frame_0008.ppm"; then
      echo "vertex buffer: same picture on D3D9 when it is filled again within a frame"
   else
      echo "vertex buffer: another picture on D3D9 when it is filled again within a frame"
      fail=1
   fi
else
   grep -n "error" "$T/build2.log" | head; echo "upload blocks: build failed"; fail=1
fi
touch "$T/objects/rhi_lib_d3d12.o" "$T/objects/rhi_lib_d3d11.o" "$T/objects/rhi_lib_d3d9.o"
mv "$T/objects/rhi_lib_d3d12.o" "$T/objects/rhi_lib_d3d11.o" "$T/objects/rhi_lib_d3d9.o" "$W/rhi/"
rm -f "$W/mednafen_psx_hw_libretro.dll"

# Direct3D 9 (rhi/rhi_lib_d3d9.c): VRAM on the device, following the
# software rasterizer's, the polygons the device draws itself, and the
# frame made by the device from it.
# tools/d3dhost/d3d9host.c runs the core on DXVK's Direct3D 9, and fails a
# run that hands a frame over without the device held or without
# wait_sync_index first, that holds the device where the frontend needs
# it, or that leaves something on the device at context_destroy, so that
# it cannot be reset.
#
# Against the software renderer, run by the same host with no context:
# every fifth frame must be its frame, each pixel as many times larger as
# the internal resolution, a 15 bit pixel's five bits spread over the
# byte (tools/d3dhost/ppm_scaled.c). The content writes VRAM every frame
# by every way there is, right after the vertical blank, so that a frame
# shown line by line and one shown at its end are the same. The lanes: two
# sync indices, one, three with gaps; the device lost and reset in
# mid-run; 2x; 4x with a reset; the internal resolution changed in
# mid-run; a quad a frame and nothing else to say VRAM was written; a 24
# bit display at 1x and 2x, once its picture has arrived; an upload whose
# words come in over several frames.
#
# What the device draws itself (polygons and sprites, textured or not,
# dithered or not, and fills) at 1x is the software rasterizer's pixel for
# pixel where texels and pixels are one to one, and so at 2x and 4x, made
# larger; the textures are noise, so that a texel off is another colour.
# Shading the rasterizer steps in fixed point and the device does not: a
# number of pixels may be another step of a colour. A slanted texture's
# steps the device is given (rhi_d3d9_step_texels). A texture written after it is drawn from, with what was
# copied of what it is drawn in, one drawn from the area it is drawn on,
# and one with a CLUT that VRAM does not have any more, are left to the
# rasterizer.
# Blending, in the GPU's four ways, over noise, with the mask bit set and
# tested, comes out as the rasterizer's to the last bit, and so does what
# is blended on something the rasterizer made in the same frame. So do
# uploads, with what is drawn on them, and copies of what was drawn, on
# themselves and with the mask bit too, and an upload broken off. Triangles
# the line hack makes lines of are left to it.
# PGXP: vertices where the GTE had them, cut to whole pixels at 1x as the
# rasterizer cuts them, and a floor and a wall of noise in perspective.
#
# And what the device is told of VRAM: an upload that goes on into the
# next frame and is drawn beside on the same rows, the GPU's registers
# reset after a draw, drawing past the last row, which is the first one
# again, run-ahead (a state loaded every frame), and a state loaded with
# an upload half way through.
# The lanes run two at a time, each with its own save directory, and say
# what they have to in their order.
two_pid=""
two_end()
{
   [ -n "$two_pid" ] || return 0
   wait "$two_pid" || fail=1
   cat "$T/two_a.out"
   two_pid=""
}
two()
{
   if [ -z "$two_pid" ]; then
      (fail=0; "$@"; exit "$fail") > "$T/two_a.out" 2>&1 &
      two_pid=$!
      return 0
   fi
   (fail=0; "$@"; exit "$fail") > "$T/two_b.out" 2>&1 &
   two_b=$!
   two_end
   wait "$two_b" || fail=1
   cat "$T/two_b.out"
}
lane9()
{
   # $1 name, $2 content, $3 scale, $4 first frame compared, $5 "expand"
   # or "exact", and after a space how far off a channel may be and how
   # many pixels may be further off, $6...
   # environment for the Direct3D 9 run; OPTIONS9: more core options for
   # both, by which the reference is told from others of the content
   name9="$1"; content9="$2"; scale9="$3"; from9="$4"; mode9="$5"; shift 5
   mkdir -p "$T/save9_$name9"
   (cd "$T" && env "$@" D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=${scale9}x;${OPTIONS9:-}" \
      D3D12HOST_DUMP_EVERY=5 D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$name9" \
      timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      "$content9.exe" 40 "d3d9_$name9" > "d3d9_$name9.log" 2>&1) ||
   {
      grep -v "not in the menu" "$T/d3d9_$name9.log" | tail -4
      echo "$name9: the Direct3D 9 host failed"; fail=1; return
   }
   if ! grep -q "Direct3D 9 context" "$T/d3d9_$name9.log"; then
      echo "$name9: the core asked for no Direct3D 9 context"; fail=1; return
   fi
   # (run-ahead shows the frame after: the reference has it too)
   ahead9=""; ref9="sw9_$content9"
   case "$*" in *D3D9HOST_RUNAHEAD=*) ahead9="${*##*D3D9HOST_RUNAHEAD=}"; ref9="sw9_${content9}_ahead$ahead9" ;; esac
   [ -z "${OPTIONS9:-}" ] || ref9="${ref9}_${OPTIONS9##*=}"
   if [ ! -d "$T/$ref9" ]; then
      (cd "$T" && env ${ahead9:+D3D9HOST_RUNAHEAD="$ahead9"} D3D12HOST_VARS="${P}_renderer=software;${OPTIONS9:-}" D3D12HOST_DUMP_EVERY=5 \
         D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$name9" \
         timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
         "$content9.exe" 40 "ref9_$name9" > "ref9_$name9.log" 2>&1) ||
         { echo "$name9: the software renderer's run failed"; fail=1; return; }
      # (under its name once it is whole: the lane beside this one may be
      # after the same one, and may have been first)
      mv -T "$T/ref9_$name9" "$T/$ref9" 2>/dev/null || true
   fi
   n9=0
   for frame9 in 5 10 15 20 25 30 35 40; do
      [ "$frame9" -ge "$from9" ] || continue
      f9="$(printf 'frame_%04d.ppm' "$frame9")"
      n9=$((n9 + 1))
      # shellcheck disable=SC2086
      out9="$("$T/ppm_scaled" "$T/$ref9/$f9" "$T/d3d9_$name9/$f9" "$scale9" $mode9)" ||
         { echo "$out9" | tail -2; echo "$name9: $f9 is not the software renderer's frame at ${scale9}x"; fail=1; return; }
   done
   echo "$name9: same picture as the software renderer's at ${scale9}x, $n9 frames ($(grep -o "device resets [0-9]*" "$T/d3d9_$name9.log"))"
}
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/ppm_scaled" tools/d3dhost/ppm_scaled.c
python3 tools/glhost/gen_copy_exe.py "$T/still24.exe" rgb24
python3 tools/rhi_coherence/gen_keep_exe.py "$T/plain.exe" plain
python3 tools/rhi_coherence/gen_keep_exe.py "$T/shapes.exe" shapes
python3 tools/rhi_coherence/gen_keep_exe.py "$T/masked.exe" shapes masked
python3 tools/rhi_coherence/gen_keep_exe.py "$T/dithered.exe" shapes dither
python3 tools/glhost/gen_copy_exe.py "$T/still.exe"
python3 tools/rhi_coherence/gen_keep_exe.py "$T/slanted-dithered.exe" slanted dither
for way9 in halves reset wrap textures slanted retexture stream slope blended reblend lines thin transfer break; do
   python3 tools/rhi_coherence/gen_keep_exe.py "$T/$way9.exe" "$way9"
done
python3 tools/pgxp_depth/gen_depth_exe.py "$T/pgxp.exe"
python3 tools/pgxp_depth/gen_depth_exe.py "$T/floor.exe" noise
two lane9 d3d9 shown 1 5 expand
two lane9 d3d9-one-index shown 1 5 expand D3D9HOST_SYNC_MASK=1
two lane9 d3d9-three-indices shown 1 5 expand D3D9HOST_SYNC_MASK=0x15
two lane9 d3d9-reset shown 1 5 expand D3D9HOST_RESET_AT=12
two lane9 d3d9-2x shown 2 5 expand
two lane9 d3d9-drawn-only plain 2 5 expand
two lane9 d3d9-4x-reset shown 4 5 expand D3D9HOST_RESET_AT=17
two lane9 d3d9-resolution-changed shown 2 20 expand "D3D12HOST_VARS=${P}_renderer=hardware_d3d9" "D3D9HOST_VAR_AT=18:${P}_internal_resolution=2x"
two lane9 d3d9-24bit still24 1 25 exact
two lane9 d3d9-24bit-2x still24 2 25 exact
two lane9 d3d9-upload-over-frames still 2 25 expand
two lane9 d3d9-shapes shapes 1 5 "expand 0 200"
two lane9 d3d9-masked masked 1 5 "expand 0 200"
two lane9 d3d9-dithered dithered 1 5 "expand 0 200"
two lane9 d3d9-textures textures 1 5 expand
two lane9 d3d9-textures-2x textures 2 5 expand
two lane9 d3d9-textures-4x textures 4 5 expand
two lane9 d3d9-slanted slanted 1 5 "expand 9 600"
two lane9 d3d9-slanted-dithered slanted-dithered 1 5 "expand 9 600"
two lane9 d3d9-retexture retexture 1 5 expand
two lane9 d3d9-retexture-2x retexture 2 5 expand
two lane9 d3d9-retexture-runahead retexture 1 5 expand D3D9HOST_RUNAHEAD=40
two lane9 d3d9-stream stream 1 15 expand
two lane9 d3d9-stream-runahead stream 1 15 expand D3D9HOST_RUNAHEAD=40
two lane9 d3d9-blended blended 1 10 expand
two lane9 d3d9-blended-2x blended 2 10 expand
two lane9 d3d9-blended-4x-reset blended 4 10 expand D3D9HOST_RESET_AT=20
two lane9 d3d9-blended-runahead blended 2 10 expand D3D9HOST_RUNAHEAD=40
two lane9 d3d9-reblend reblend 1 10 expand
two lane9 d3d9-reblend-2x reblend 2 10 expand
two lane9 d3d9-transfer transfer 1 10 expand
two lane9 d3d9-transfer-runahead transfer 1 10 expand D3D9HOST_RUNAHEAD=40
two lane9 d3d9-transfer-reset transfer 1 10 expand D3D9HOST_RESET_AT=20
two lane9 d3d9-upload-broken-off break 2 10 expand
two lane9 d3d9-lines lines 1 5 expand
OPTIONS9="${P}_line_render=default"
two lane9 d3d9-thin thin 1 5 "expand 0 6"
OPTIONS9="${P}_line_render=aggressive"
two lane9 d3d9-thin-aggressive thin 1 5 "expand 0 6"
OPTIONS9="${P}_pgxp_mode=memory only;${P}_pgxp_texture=disabled"
two lane9 d3d9-pgxp pgxp 1 5 "expand 9 50"
OPTIONS9="${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled"
two lane9 d3d9-pgxp-perspective floor 1 5 "expand 9 50"
two lane9 d3d9-pgxp-runahead floor 1 5 "expand 9 50" D3D9HOST_RUNAHEAD=40
OPTIONS9=""
two lane9 d3d9-upload-in-halves halves 2 5 expand
two lane9 d3d9-gpu-reset reset 2 5 expand
two lane9 d3d9-rows-wrap wrap 2 5 expand
two lane9 d3d9-runahead shown 2 5 expand D3D9HOST_RUNAHEAD=40
two lane9 d3d9-state-in-upload still 2 25 expand D3D9HOST_RUNAHEAD=8

# Shapes by way of a 15 bit texture they were drawn in, against the same
# drawn at once (tools/rhi_coherence/same_tiles.py): what was drawn is
# sampled at the internal resolution. At 1x also against the software
# renderer.
lane9drawn()
{
   # $1 name, $2 scale, $3 options, $4 environment
   mkdir -p "$T/save9_$1"
   (cd "$T" && env ${4:+"$4"} D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=${2}x;$3" \
      D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$1" \
      timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      redrawn.exe 40 "d3d9_$1" > "d3d9_$1.log" 2>&1) ||
      { echo "$1: the Direct3D 9 host failed"; fail=1; return; }
   if out9="$(python3 tools/rhi_coherence/same_tiles.py "$T/d3d9_$1/frame_0040.ppm" "$2")"; then
      echo "$1: $out9"
   else
      echo "$out9"; echo "$1: what was drawn is not sampled as it was drawn"; fail=1
   fi
}
python3 tools/rhi_coherence/gen_keep_exe.py "$T/redrawn.exe" redrawn
two lane9 d3d9-redrawn redrawn 1 10 "expand 9 50"
two lane9 d3d9-redrawn-runahead redrawn 1 10 "expand 9 50" D3D9HOST_RUNAHEAD=40
two lane9drawn d3d9-redrawn-2x 2 "" ""
two lane9drawn d3d9-redrawn-4x-runahead 4 "" D3D9HOST_RUNAHEAD=8
two lane9drawn d3d9-redrawn-2x-bilinear 2 "${P}_filter=bilinear" ""
two lane9drawn d3d9-redrawn-2x-3point 2 "${P}_filter=3-point" ""
two lane9drawn d3d9-redrawn-2x-xbr 2 "${P}_filter=xBR" ""

# Run-ahead shows the frame that would be next: it is that one of a run
# without, to the pixel, above 1x too. Once with states whose picture is
# kept on the device, as RetroArch has them, and with plain ones, where
# what a load leaves of VRAM stays as it was drawn and the rest is VRAM's.
lane9ahead()
{
   # $1 name, $2 content, $3 scale, $4... environment for the second;
   # AHEAD9 has more options
   name9="$1"; content9="$2"; scale9="$3"; shift 3
   for run9 in next ahead; do
      frames9=31
      [ "$run9" = next ] || { frames9=30; set -- "$@" D3D9HOST_RUNAHEAD=30; }
      mkdir -p "$T/save9_$name9"
      (cd "$T" && if [ "$run9" = next ]; then set --; fi && env "$@" D3D12HOST_DUMP_EVERY=1 \
         D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=${scale9}x;${AHEAD9:-}" \
         D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$name9" \
         timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
         "$content9.exe" "$frames9" "${run9}9_$name9" > "${run9}9_$name9.log" 2>&1) ||
         { grep -v "not in the menu" "$T/${run9}9_$name9.log" | tail -4; echo "$name9: the Direct3D 9 host failed"; fail=1; return; }
   done
   for frame9 in 5 6 7 8 9 10 15 20 21 22 23 24 25 26 27 28 29; do
      cmp -s "$T/ahead9_$name9/$(printf 'frame_%04d.ppm' "$frame9")" "$T/next9_$name9/$(printf 'frame_%04d.ppm' $((frame9 + 1)))" ||
         { echo "$name9: frame $frame9 with run-ahead is not the next one without"; fail=1; return; }
   done
   echo "$name9: run-ahead's frames are the next ones without it, at ${scale9}x"
}
python3 tools/rhi_coherence/gen_keep_exe.py "$T/apart.exe" apart
two lane9ahead d3d9-ahead-redrawn redrawn 2
two lane9ahead d3d9-ahead-blended blended 2
two lane9ahead d3d9-ahead-halves halves 2
two lane9ahead d3d9-ahead-still still 2
two lane9ahead d3d9-ahead-apart apart 2
two lane9ahead d3d9-ahead-shown shown 4
# (with MSAA a state has the samples: of their averages, edges would fade)
AHEAD9="${P}_msaa=4x"
two lane9ahead d3d9-ahead-msaa apart 2
two lane9ahead d3d9-ahead-msaa-1x apart 1
AHEAD9=""
two lane9ahead d3d9-ahead-redrawn-plain redrawn 2 D3D9HOST_PLAIN_STATES=1
two lane9ahead d3d9-ahead-apart-plain apart 1 D3D9HOST_PLAIN_STATES=1

# PGXP Depth Buffer, against the Vulkan renderer at 4x: triangles that go
# through each other, one of them made of the frame, whose edges are not
# all to the pixel the same with it off either; and which triangles are
# tested against each other. With it on the picture is another.
lane9depth()
{
   # $1 scene, $2 how many pixels may differ
   for depth9 in enabled disabled; do
      options9="${P}_internal_resolution=4x;${P}_color_format=15bit;${P}_pgxp_mode=memory only"
      options9="$options9;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=$depth9"
      mkdir -p "$T/save9_depth$1"
      (cd "$T" && D3D12HOST_VARS="${P}_renderer=hardware_d3d9;$options9" \
         D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_depth$1" \
         timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
         "depth$1.exe" 40 "depth9_$1$depth9" > "depth9_$1$depth9.log" 2>&1) ||
         { grep -v "not in the menu" "$T/depth9_$1$depth9.log" | tail -4; echo "d3d9-depth-$1: the Direct3D 9 host failed"; fail=1; return; }
      VKHOST_SYSTEM_DIR="$T/sys" VKHOST_SAVE_DIR="$T/save9_depth$1" VKHOST_DUMP_INTERVAL=40 \
         VKHOST_VARS="${P}_renderer=hardware_vk;$options9" \
         tools/vkhost/vkhost "$CORE" "$T/depth$1.exe" - 40 "$T/depthvk_$1$depth9" > "$T/depthvk_$1$depth9.log" 2>&1 ||
         { tail -4 "$T/depthvk_$1$depth9.log"; echo "d3d9-depth-$1: the Vulkan host failed"; fail=1; return; }
      out9="$("$T/ppm_scaled" "$T/depthvk_$1$depth9/frame_0040.ppm" "$T/depth9_$1$depth9/frame_0040.ppm" 1 exact 16 "$2")" ||
         { echo "$out9" | tail -2; echo "d3d9-depth-$1: not the Vulkan renderer's picture, depth buffer $depth9"; fail=1; return; }
   done
   if cmp -s "$T/depth9_$1enabled/frame_0040.ppm" "$T/depth9_$1disabled/frame_0040.ppm"; then
      echo "d3d9-depth-$1: the depth buffer changes nothing"; fail=1; return
   fi
   echo "d3d9-depth-$1: the Vulkan renderer's picture at 4x, with the depth buffer and without"
}
python3 tools/pgxp_depth/gen_depth_exe.py "$T/depthscene.exe"
python3 tools/pgxp_depth/gen_depth_exe.py "$T/depthgroups.exe" groups
two lane9depth scene 400
two lane9depth groups 0

# What the renderer goes by is in the menu, which the software renderer
# beneath it hides, and what it does not is not.
two_end
menu9() { tr -d '\r' < "$T/$1.log" | grep "not in the menu: ${P}_$2\$" > /dev/null; }
menu9_ok=1
for option9 in depth super_sampling adaptive_smoothing msaa mdec_yuv track_textures filter filter_exclude_sprite filter_exclude_2d_polygon image_offset_cycles pgxp_vertex; do
   menu9 d3d9_d3d9-shapes "$option9" && { echo "d3d9-menu: $option9 is not in the menu"; menu9_ok=0; }
   menu9 ref9_d3d9-shapes "$option9" || { echo "d3d9-menu: $option9 is in the software renderer's menu"; menu9_ok=0; }
done
for option9 in image_offset; do
   menu9 d3d9_d3d9-shapes "$option9" || { echo "d3d9-menu: $option9 is in the menu"; menu9_ok=0; }
done
if [ "$menu9_ok" = 1 ]; then echo "d3d9-menu: the options it goes by are in the menu"; else fail=1; fi

# The texture filters, against a model of them worked out from the noise
# the content uploads (tools/rhi_coherence/filter_model.c): the other
# renderers take a texture's coordinates elsewhere in a pixel. With what
# looks like a sprite left out of filtering, all of it is unfiltered.
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O2 -o "$T/filter_model" tools/rhi_coherence/filter_model.c -lm
lane9filter()
{
   # $1 name, $2 scale, $3 the model's filter, $4 options
   mkdir -p "$T/save9_$1"
   (cd "$T" && D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=${2}x;$4" \
      D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$1" \
      timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      magnified.exe 40 "d3d9_$1" > "d3d9_$1.log" 2>&1) ||
      { grep -v "not in the menu" "$T/d3d9_$1.log" | tail -4; echo "$1: the Direct3D 9 host failed"; fail=1; return; }
   if out9="$("$T/filter_model" "$T/d3d9_$1/frame_0040.ppm" "$2" "$3")"; then
      echo "$1: $out9"
   else
      echo "$out9"; echo "$1: not the model's picture"; fail=1
   fi
}
# What is drawn from a texture that is then written in the same frame is at
# the internal resolution: to the bit what it is when nothing is written
# after it was drawn from.
python3 tools/rhi_coherence/gen_keep_exe.py "$T/ahead.exe" stream ahead
lane9stream()
{
   # $1 name, $2 environment for both
   for way9 in stream ahead; do
      mkdir -p "$T/save9_$1_$way9"
      (cd "$T" && env ${2:+$2} D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=4x" \
         D3D12HOST_DUMP_EVERY=13 D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$1_$way9" \
         timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
         "$way9.exe" 40 "d3d9_$1_$way9" > "d3d9_$1_$way9.log" 2>&1) ||
         { grep -v "not in the menu" "$T/d3d9_$1_$way9.log" | tail -4; echo "$1: the Direct3D 9 host failed"; fail=1; return; }
   done
   for f9 in 0026 0039; do
      cmp -s "$T/d3d9_$1_stream/frame_$f9.ppm" "$T/d3d9_$1_ahead/frame_$f9.ppm" ||
         { echo "$1: frame $f9 is another picture when its textures are written after it"; fail=1; return; }
   done
   echo "$1: same picture with its textures written after it"
}
two lane9stream d3d9-stream-4x ""
two lane9stream d3d9-stream-4x-runahead D3D9HOST_RUNAHEAD=40
two lane9stream d3d9-stream-4x-plain-states "D3D9HOST_RUNAHEAD=40 D3D9HOST_PLAIN_STATES=1"
two lane9stream d3d9-stream-4x-reset D3D9HOST_RESET_AT=20
python3 tools/rhi_coherence/gen_keep_exe.py "$T/magnified.exe" magnified
two lane9filter d3d9-nearest-2x 2 nearest ""
two lane9filter d3d9-bilinear 1 bilinear "${P}_filter=bilinear"
two lane9filter d3d9-bilinear-2x 2 bilinear "${P}_filter=bilinear"
two lane9filter d3d9-3point 1 3-point "${P}_filter=3-point"
two lane9filter d3d9-3point-2x 2 3-point "${P}_filter=3-point"
two lane9filter d3d9-sabr-2x 2 SABR "${P}_filter=SABR"
two lane9filter d3d9-xbr-2x 2 xBR "${P}_filter=xBR"
two lane9filter d3d9-jinc2-2x 2 JINC2 "${P}_filter=JINC2"
two lane9filter d3d9-bilinear-excluded-2x 2 nearest \
   "${P}_filter=bilinear;${P}_filter_exclude_sprite=all;${P}_filter_exclude_2d_polygon=all"

# The soft edge a filter gives a sprite that is blended is blended too, all
# of it: none of it is the sprite's own colour over what is there.
python3 tools/rhi_coherence/gen_edge_exe.py "$T/soft9.exe" soft
lane9soft()
{
   # $1 name, $2 filter
   mkdir -p "$T/save9_$1"
   (cd "$T" && D3D12HOST_VARS="${P}_renderer=hardware_d3d9;${P}_internal_resolution=4x;${P}_filter=$2" \
      D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$1" \
      timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      soft9.exe 24 "d3d9_$1" > "d3d9_$1.log" 2>&1) ||
      { grep -v "not in the menu" "$T/d3d9_$1.log" | tail -4; echo "$1: the Direct3D 9 host failed"; fail=1; return; }
   python3 - "$T/d3d9_$1/frame_0024.ppm" "$1" <<'EOF' || fail=1
import sys
d = open(sys.argv[1], 'rb').read()
w, h = (int(v) for v in d.split(None, 3)[1:3])
d = d[len(d) - w * h * 3:]
red = [d[i:i + 3] for i in range(0, len(d), 3) if d[i] != d[i + 1]]
over = sum(p[0] > 240 and p[1] < 9 for p in red)
print('%s: %d pixels of the sprite, %d not blended' % (sys.argv[2], len(red), over))
sys.exit(len(red) < 10000 or over != 0)
EOF
}
for f9 in bilinear 3-point SABR xBR JINC2; do
   two lane9soft "d3d9-soft-edge-$f9" "$f9"
done
two_end

# Against the OpenGL renderer (tools/glhost): the frame is laid out as
# that renderer lays it out - its size, and where in it the display lies -
# whatever the crop options (rhi/rhi_display_rect.h is both renderers').
# The last frame must be the same picture, byte for byte. And the shapes
# the device draws are the OpenGL renderer's shapes at 1x, 2x and 4x: no
# pixel further off than 16 of 255, the OpenGL renderer keeping eight bits
# a channel where this one keeps VRAM's five, so that an edge one pixel
# away would show.
lane9gl()
{
   # $1 name, $2 options, $3 content (shown), $4 how far off a channel may
   # be and, after a space, how many pixels may be further off, $5
   # environment for Direct3D 9
   content9="${3:-shown}"
   mkdir -p "$T/save9_$1"
   (cd "$T" && env ${5:+"$5"} D3D12HOST_VARS="${P}_renderer=hardware_d3d9;$2" \
      D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="save9_$1" \
      timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      "$content9.exe" 40 "d3d9_$1" > "d3d9_$1.log" 2>&1) ||
      { echo "$1: the Direct3D 9 host failed"; fail=1; return; }
   GLHOST_SYSTEM_DIR="$T/sys" GLHOST_VARS="${P}_renderer=hardware_gl;$2" \
      tools/glhost/glhost "$CORE" "$T/$content9.exe" - 40 "$T/gl9_$1" > "$T/gl9_$1.log" 2>&1 ||
      { tail -3 "$T/gl9_$1.log"; echo "$1: glhost failed"; fail=1; return; }
   if [ -n "${4:-}" ]; then
      # shellcheck disable=SC2086
      if out9="$("$T/ppm_scaled" "$T/gl9_$1/frame_0040.ppm" "$T/d3d9_$1/frame_0040.ppm" 1 exact $4)"; then
         echo "$1: the OpenGL renderer's shapes ($(sed -n 2p "$T/gl9_$1/frame_0040.ppm" | tr ' ' x); $(echo "$out9" | tail -1))"
      else
         echo "$out9" | tail -2
         echo "$1: other shapes than the OpenGL renderer's"; fail=1
      fi
   elif cmp -s "$T/gl9_$1/frame_0040.ppm" "$T/d3d9_$1/frame_0040.ppm"; then
      echo "$1: same picture as the OpenGL renderer's ($(sed -n 2p "$T/gl9_$1/frame_0040.ppm" | tr ' ' x))"
   else
      "$T/ppm_scaled" "$T/gl9_$1/frame_0040.ppm" "$T/d3d9_$1/frame_0040.ppm" 1 | tail -2
      echo "$1: another picture than the OpenGL renderer's"; fail=1
   fi
}
two lane9gl d3d9-layout ""
two lane9gl d3d9-layout-uncropped "${P}_crop_overscan=disabled"
two lane9gl d3d9-layout-smart "${P}_crop_overscan=smart;${P}_image_crop=4;${P}_image_offset_cycles=8"
two lane9gl d3d9-layout-lines "${P}_crop_overscan=smart;${P}_initial_scanline=8;${P}_last_scanline=231"
two lane9gl d3d9-layout-static "${P}_crop_overscan=static;${P}_initial_scanline=4"
two lane9gl d3d9-shapes-as-opengl "" shapes 16
two lane9gl d3d9-shapes-as-opengl-2x "${P}_internal_resolution=2x" shapes 16
two lane9gl d3d9-shapes-as-opengl-4x "${P}_internal_resolution=4x" shapes 16
# A slanting quad alone in the largest drawing area keeps its edges, and
# a texture whose words were drawn in the same pass is what was drawn (the
# software renderer has the console's texture cache there).
two lane9gl d3d9-slope-as-opengl-2x "${P}_internal_resolution=2x" slope 16
two lane9gl d3d9-texture-drawn-to "" texread 0
two lane9gl d3d9-texture-drawn-to-2x "${P}_internal_resolution=2x" texread 0
# Copies of what is drawn at 2x have its edges, but for one downward onto
# itself, which is left to the rasterizer: the pixels allowed.
two lane9gl d3d9-transfer-as-opengl-2x "${P}_internal_resolution=2x" transfer "16 320"
# PGXP's vertices between pixels: what differs is along the edge of a
# triangle textured from the frame being drawn, whose pixels are 1x there.
two lane9gl d3d9-pgxp-as-opengl-2x "${P}_internal_resolution=2x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled" pgxp "16 400"
# Internal Color Depth: with 32 bpp all of a byte is kept of what is drawn,
# and with Native white is 248, as the OpenGL renderer has them. Random
# drawing, and content the option is changed on, which has the three bits
# more of what is drawn from then on.
Q="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_dither_mode=disabled"
mix9() { python3 tools/glhost/gen_mix_exe.py "$T/$1.exe" "$2" "$3"; }
mix9 mix9blend gouraud+semi+rects+tex 5
mix9 mix9lines gouraud+semi+fill+line 3
mix9 mix9sprites rects+tex+semi 1
mix9 mix9odd rects+tex 1
two lane9gl d3d9-32bpp-2x "$Q;${P}_internal_resolution=2x;${P}_depth=32bpp" mix9blend 4
two lane9gl d3d9-32bpp-lines-2x "$Q;${P}_internal_resolution=2x;${P}_depth=32bpp" mix9lines "4 60"
two lane9gl d3d9-32bpp-lines "$Q;${P}_depth=32bpp" mix9lines 4
two lane9gl d3d9-32bpp-drawn-from "$Q;${P}_depth=32bpp" texread 2
two lane9gl d3d9-native-depth-2x "$Q;${P}_internal_resolution=2x;${P}_depth=native" mix9lines "8 60"
two lane9gl d3d9-32bpp-in-play "$Q" shown 7 "D3D9HOST_VAR_AT=18:${P}_depth=32bpp"
# A filtered texture is blended where the texel a place is in is, and one
# that starts at an odd texel has the console's columns at 1x with a filter
# too, where each of its texels is a pixel.
for f9 in bilinear 3-point; do
   two lane9gl "d3d9-filtered-blend-$f9-4x" "$Q;${P}_internal_resolution=4x;${P}_depth=32bpp;${P}_filter=$f9" mix9sprites 4
   two lane9gl "d3d9-odd-sprite-$f9" "$Q;${P}_depth=32bpp;${P}_filter=$f9" mix9odd 4
done
# Supersampling: native pixels, each the average of all that is drawn of it,
# as light. Once with the curve that has a straight part near black, once
# switched on in play and once with the device reset.
S9="$Q;${P}_super_sampling=enabled"
two lane9gl d3d9-supersampled-2x "$S9;${P}_internal_resolution=2x" mix9blend 4
two lane9gl d3d9-supersampled-8x-32bpp "$S9;${P}_internal_resolution=8x;${P}_depth=32bpp" mix9blend 4
two lane9gl d3d9-supersampled-srgb "$S9;${P}_internal_resolution=4x;${P}_hdr_sdr_gamma=srgb" mix9blend 4
two lane9gl d3d9-supersampled-reset "$S9;${P}_internal_resolution=4x" shown 4 D3D9HOST_RESET_AT=17
# Adaptive Smoothing: what is flat is read from the picture halved, which is
# once at 2x and three times at 8x, and with the device
# reset. With Supersampling too, that is what is shown.
S9="$Q;${P}_adaptive_smoothing=enabled"
two lane9gl d3d9-smoothed-2x "$S9;${P}_internal_resolution=2x" mix9blend 3
two lane9gl d3d9-smoothed-4x-native "$S9;${P}_internal_resolution=4x;${P}_depth=native" mix9blend 3
two lane9gl d3d9-smoothed-8x-32bpp "$S9;${P}_internal_resolution=8x;${P}_depth=32bpp" mix9blend 3
two lane9gl d3d9-smoothed-reset "$S9;${P}_internal_resolution=4x" shown 3 D3D9HOST_RESET_AT=17
two lane9gl d3d9-smoothed-supersampled "$S9;${P}_super_sampling=enabled;${P}_internal_resolution=2x" mix9blend 4
# MSAA: an edge has shades between, which are a little darker than the OpenGL
# renderer's, since Direct3D 9 averages what is stored and not its light: by
# 80 at most, where an edge without them is off by more. What is drawn along
# the pixels is the same, VRAM's first row and column too.
S9="$Q;${P}_msaa=4x;${P}_depth=32bpp"
mix9 mix9edges gouraud+flat+quad+again 4
two lane9gl d3d9-msaa "$S9" mix9edges "80 20"
two lane9gl d3d9-msaa-2x "$S9;${P}_internal_resolution=2x" mix9edges "80 20"
two lane9gl d3d9-msaa-reset "$S9;${P}_internal_resolution=2x" mix9edges "80 20" D3D9HOST_RESET_AT=17
two lane9gl d3d9-msaa-rectangles "$S9" mix9sprites 4
two lane9gl d3d9-msaa-supersampled "$S9;${P}_super_sampling=enabled;${P}_internal_resolution=2x" mix9sprites 4
# MDEC YUV Chroma Filter, on a display in 24 bits: from a place in VRAM, with
# 480 lines, and wider than it is with PAL's; with the device reset.
S9="$Q;${P}_mdec_yuv=enabled"
for movie9 in "rgb24+stay 3" "lace+rgb24+stay 2" "rgb24+range+pal+stay 5"; do
   # shellcheck disable=SC2086
   python3 tools/glhost/gen_display_exe.py "$T/movie9_${movie9##* }.exe" $movie9
done
two lane9gl d3d9-movie "$S9" movie9_3 2
two lane9gl d3d9-movie-4x "$S9;${P}_internal_resolution=4x" movie9_3 2 D3D9HOST_RESET_AT=17
two lane9gl d3d9-movie-480-2x "$S9;${P}_internal_resolution=2x" movie9_2 2
two lane9gl d3d9-movie-pal "$S9" movie9_5 2
# Textures followed: what is dumped is what the OpenGL renderer dumps, and a
# pack made of it is drawn where that draws it: sprites at 1x, where each
# texel is the smallest of the replacement's sizes, and at 4x, the largest;
# one page of two replacements; with the device reset. (A worker writes the
# dumps, and what it has not when the host ends is lost: many frames.)
H9="$Q;${P}_depth=32bpp;${P}_track_textures=enabled;${P}_hd_caching_method=lazy_sync"
R9="$H9;${P}_dump_textures=disabled;${P}_replace_textures=enabled"
mkdir -p "$T/pack9" "$T/page9" "$T/save9_dump"
mix9 pack9/hd tex+rects+semi 5
python3 tools/tt_replace/gen_clut_exe.py "$T/page9/hd.exe" swap flat
for pack9 in pack9 page9; do
   GLHOST_SYSTEM_DIR="$T/sys" GLHOST_VARS="${P}_renderer=hardware_gl;$H9;${P}_dump_textures=enabled" \
      tools/glhost/glhost "$CORE" "$T/$pack9/hd.exe" - 600 "$T/gl9_$pack9" > "$T/gl9_$pack9.log" 2>&1
   mv "$T/$pack9/hd-texture-dump" "$T/$pack9/gl-dump"
   (cd "$T" && D3D12HOST_VARS="${P}_renderer=hardware_d3d9;$H9;${P}_dump_textures=enabled" D3D12HOST_SYSTEM_DIR=sys \
      D3D12HOST_SAVE_DIR=save9_dump timeout 600 "$CACHE/wine.sh" ./d3d9host.exe mednafen_psx_hw_libretro.dll \
      "$pack9/hd.exe" 600 "d3d9_$pack9" > "d3d9_$pack9.log" 2>&1)
   if diff -r "$T/$pack9/gl-dump" "$T/$pack9/hd-texture-dump" > /dev/null 2>&1; then
      echo "d3d9-dump-$pack9: the OpenGL renderer's ($(ls "$T/$pack9/gl-dump" | grep -c png) textures)"
   else
      echo "d3d9-dump-$pack9: other textures than the OpenGL renderer's"; fail=1
   fi
   python3 tools/tt_replace/make_pack.py "$T/$pack9/gl-dump" "$T/$pack9/hd-texture-replacements" > /dev/null
done
two lane9gl d3d9-replaced "$R9" pack9/hd 4
two lane9gl d3d9-replaced-4x "$R9;${P}_internal_resolution=4x" pack9/hd 8
two lane9gl d3d9-replaced-page-4x "$R9;${P}_internal_resolution=4x" page9/hd 8
two lane9gl d3d9-replaced-reset "$R9;${P}_internal_resolution=4x" page9/hd 8 D3D9HOST_RESET_AT=17
# Textures and a CLUT sent again as they are, after sprites were drawn from
# them: those stay as they were drawn. (Right of what the content clears
# it blends over the same pixels each time, and roundings add up.)
mix9 mix9again tex+rects+semi+again 5
two lane9gl d3d9-sent-again-4x "$Q;${P}_internal_resolution=4x;${P}_depth=32bpp;${P}_filter=bilinear" mix9again 8
# At 480 lines the GPU draws on those of one field alone. The device draws on
# all of them, as the OpenGL renderer does: a scene drawn once is all there.
python3 tools/glhost/gen_mix_exe.py "$T/field9.exe" gouraud+semi+line+field 7
python3 tools/glhost/gen_mix_exe.py "$T/field9tex.exe" tex+semi+gouraud+field 8
two lane9gl d3d9-480i "$Q;${P}_internal_resolution=1x(native)" field9 "16 40"
two lane9gl d3d9-480i-4x "$Q;${P}_internal_resolution=4x" field9 "16 2500"
two lane9gl d3d9-480i-textured "$Q;${P}_internal_resolution=1x(native)" field9tex "16 40"
# A copy down over itself has the rows it has just made copied again, at the
# internal resolution.
mix9 mix9copies gouraud+copy 5
two lane9gl d3d9-copies-2x "$Q;${P}_internal_resolution=2x;${P}_depth=32bpp" mix9copies 4
# Slanted triangles at 1x have the texel the console steps to: of the noise
# another texel is another colour.
mix9 mix9slanted tex 1
mix9 mix9slanted2 tex+gouraud 3
two lane9gl d3d9-slanted-texels "$Q" mix9slanted "8 4"
two lane9gl d3d9-slanted-texels-2 "$Q" mix9slanted2 "8 8"
two_end
# Random drawing among fills, copies, uploads and palettes and textures made
# by drawing (tools/glhost/gen_mix_exe.py): VRAM is what the Software
# renderer leaves there, in uninterrupted play, with run-ahead whose states
# the device keeps, and with run-ahead whose states carry VRAM themselves.
lane_mixed()
{
   # $1 name, $2 resolution, $3 kinds, $4 more options
   python3 tools/glhost/gen_mix_exe.py "$T/$1.exe" "$3"
   # (each option once: which of two counts is up to the host)
   dither=disabled
   case "$3" in *dither*) dither="1x(native)" ;; esac
   MV="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_renderer_software_fb=disabled;${P}_dither_mode=$dither;${P}_internal_resolution=$2$4"
   mkdir -p "$T/$1"
   GLHOST_SYSTEM_DIR="$T/sys" GLHOST_VARS="${P}_renderer=software;$MV" GLHOST_RAM_OUT="$T/$1/sw.bin:100000:20000" \
      tools/glhost/glhost "$CORE" "$T/$1.exe" - 20 "$T/$1/sw" > "$T/$1/sw.log" 2>&1 ||
      { tail -4 "$T/$1/sw.log"; echo "$1: the software renderer failed"; fail=1; return; }
   for h in d3d12 d3d11; do
      for ahead in "" 60 60o; do
         r="${h}_$ahead"
         (cd "$T" && env ${ahead:+D3DHOST_RUNAHEAD=$ahead} D3D12HOST_VARS="$MV" D3D12HOST_SYSTEM_DIR=sys \
            D3D12HOST_RAM_OUT="$1/$r.bin:100000:20000" D3D12HOST_SAVE_DIR="$1" timeout 600 "$CACHE/wine.sh" \
            "./${h}host.exe" mednafen_psx_hw_libretro.dll "$1.exe" 20 "$1/$r" > "$T/$1/$r.log" 2>&1) ||
            { grep -v "not in the menu" "$T/$1/$r.log" | tail -4; echo "$1: the $h host failed"; fail=1; return; }
         cmp "$T/$1/sw.bin" "$T/$1/$r.bin" ||
            { echo "$1: not the Software renderer's VRAM on $h (run-ahead: ${ahead:-none})"; fail=1; return; }
      done
   done
   echo "$1: the Software renderer's VRAM on D3D12 and D3D11, with run-ahead too"
}
# What the renderer hands a frontend's temporal upscaler on D3D12: motion
# vectors, depth, transparency mask, jitter and flags of every frame are
# the Vulkan renderer's (which tools/upscaler/lanes.sh holds to what is
# drawn), as D3D12 resources in a state an upscaler can read.
lane_upscaler()
{
   # $1 name, $2 content's kind or motion, $3 more options, $4... environment
   # for the D3D12 run, and with VKHOST_ for the Vulkan one
   u="$1" kind="$2" UV="${P}_msaa=2x;${P}_color_format=24bit;$3"; shift 3
   python3 tools/upscaler/gen_motion_exe.py "$T/$u.exe" $([ "$kind" = motion ] || echo "$kind")
   mkdir -p "$T/$u/vk" "$T/$u/sys" "$T/$u/vksave"
   # (the same stand-in for a BIOS, so that both start on the same frame)
   head -c 524288 /dev/zero > "$T/$u/sys/scph5501.bin"
   env "$@" VKHOST_SYSTEM_DIR="$T/$u/sys" VKHOST_SAVE_DIR="$T/$u/vksave" VKHOST_UPSCALER=640,480 \
      VKHOST_UPSCALER_LOG="$T/$u/vk/upscaler.txt" VKHOST_DUMP_INTERVAL=1 VKHOST_DUMP_RAW=1 \
      VKHOST_VARS="${P}_renderer=hardware_vk;$UV" \
      tools/vkhost/vkhost "$CORE" "$T/$u.exe" - 60 "$T/$u/vk" > "$T/$u/vk.log" 2>&1 ||
      { tail -4 "$T/$u/vk.log"; echo "$u: the Vulkan run failed"; fail=1; return; }
   (cd "$T" && env "$@" D3D12HOST_UPSCALER=640,480 D3D12HOST_UPSCALER_LOG="$u/upscaler.txt" \
      D3D12HOST_DUMP_EVERY=1 D3D12HOST_VARS="$UV" D3D12HOST_SYSTEM_DIR="$u/sys" D3D12HOST_SAVE_DIR="$u" \
      timeout 600 "$CACHE/wine.sh" ./d3d12host.exe mednafen_psx_hw_libretro.dll "$u.exe" 60 "$u/d3d" > "$T/$u/d3d.log" 2>&1) ||
      { grep "d3d12host\]" "$T/$u/d3d.log" | tail -4; echo "$u: the D3D12 host failed"; fail=1; return; }
   grep -q "asked for in retro_load_game 1" "$T/$u/d3d.log" ||
      { echo "$u: the core did not ask for the upscaler in retro_load_game"; fail=1; return; }
   # (from the frame on at which both have settled)
   sed -n '10,60p' "$T/$u/vk/upscaler.txt" > "$T/$u/a.txt"
   sed -n '10,60p' "$T/$u/upscaler.txt" > "$T/$u/b.txt"
   if ! cmp -s "$T/$u/a.txt" "$T/$u/b.txt" || [ "$(grep -c jitter "$T/$u/b.txt")" != 51 ]; then
      diff "$T/$u/a.txt" "$T/$u/b.txt" | head -4
      echo "$u: another size, jitter or flags than Vulkan's"; fail=1; return
   fi
   n=10
   while [ "$n" -le 60 ]; do
      for i in mv depth mask; do
         f="$(printf 'frame_%04d.%s.raw' "$n" "$i")"
         cmp "$T/$u/vk/$f" "$T/$u/d3d/$f" || { echo "$u: not Vulkan's"; fail=1; return; }
      done
      n=$((n + 1))
   done
   echo "$u: Vulkan's motion vectors, depth and mask on D3D12, 51 frames"
}
# Switched on in play, with nothing of an earlier session on disk, no
# pipeline is made at a draw.
lane_upscaler_on()
{
   mkdir -p "$T/up_on"
   python3 tools/upscaler/gen_motion_exe.py "$T/up_on.exe"
   (cd "$T" && D3D12HOST_UPSCALER=1050,700,1000,650,1100,750 D3D12HOST_UPSCALER_AT=40:640,480 \
      D3D12HOST_VARS="${P}_internal_resolution=2x" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR=up_on \
      timeout 600 "$CACHE/wine.sh" ./d3d12host.exe mednafen_psx_hw_libretro.dll up_on.exe 50 up_on/d3d > "$T/up_on.log" 2>&1) &&
      grep -q "drawing at 2x, 640x480" "$T/up_on.log" && grep -q " 0 made at a draw" "$T/up_on.log" ||
      { grep "upscaler\|made at a draw" "$T/up_on.log"; echo "upscaler-on: a pipeline was made at a draw"; fail=1; return; }
   echo "upscaler-on: no pipeline made at a draw"
}
# The context goes and comes back while a picture stands still (fullscreen,
# on or off): the frame after it is the one before it.
lane_reset()
{
   mkdir -p "$T/reset"
   python3 tools/glhost/gen_display_exe.py "$T/reset.exe" plain 1
   for h in d3d12 d3d11; do
      (cd "$T" && D3DHOST_RESET_AT=61 D3D12HOST_DUMP_EVERY=20 D3D12HOST_VARS="$BASE" D3D12HOST_SYSTEM_DIR=sys \
         D3D12HOST_SAVE_DIR=reset timeout 600 "$CACHE/wine.sh" "./${h}host.exe" mednafen_psx_hw_libretro.dll \
         reset.exe 61 "reset/$h" > "$T/reset/$h.log" 2>&1) && grep -q "context resets 1" "$T/reset/$h.log" ||
         { grep "host\]" "$T/reset/$h.log" | tail -4; echo "reset: the $h host failed"; fail=1; return; }
      if cmp -s "$T/reset/$h/frame_0040.ppm" "$T/reset/$h/frame_0060.ppm" ||
            ! cmp "$T/reset/$h/frame_0060.ppm" "$T/reset/$h/frame_0061.ppm"; then
         echo "reset: another picture in the first frame of a new context on $h"; fail=1; return
      fi
   done
   echo "reset: the picture is there in the first frame of a new context on D3D12 and D3D11"
}
# Pictures a patch has the core present between the content's own
# (tools/patch_manager/picture_hw.sh says what is right on Vulkan): every
# frame is Vulkan's.
"${CC:-cc}" -std=c89 -pedantic -Wall -Wno-long-long -O1 -DHAVE_HW \
   -Ilibretro-common/include -o "$T/pm_files" \
   tools/patch_manager/patch_manager_test.c patch_manager/patch_manager.c -ldl
lane_patch()
{
   # $1 name, $2 what is drawn (tools/patch_manager/picture_test.S), $3 options
   d="$T/patch_$1"
   v="$BASE;${P}_patch_lane_time=120;$3"
   mkdir -p "$d/save_vk" "$d/save_d3d12" "$d/save_d3d11"
   (cd "$d" && "$T/pm_files" picture-files "70:$2:1" 100:80:0:0 120:80:0:1 140:80:0:2)
   VKHOST_NEGOTIATION=1 VKHOST_DUMP_INTERVAL=1 VKHOST_SYSTEM_DIR="$d" VKHOST_SAVE_DIR="$d/save_vk" \
      VKHOST_VARS="${P}_renderer=hardware_vk;$v" tools/vkhost/vkhost "$CORE" "$d/pm_lane.cue" - 160 "$d/vk" \
      > "$d/vk.log" 2>&1 || { tail -5 "$d/vk.log"; echo "patch-$1: vkhost failed"; fail=1; return; }
   if [ "$(cksum "$d"/vk/*.ppm | cut -d' ' -f1 | sort -u | wc -l)" -lt 4 ]; then
      echo "patch-$1: the pictures are not there on Vulkan"; fail=1; return
   fi
   for h in d3d12 d3d11; do
      (cd "$T" && D3D12HOST_DUMP_EVERY=1 D3D12HOST_VARS="$v" D3D12HOST_SYSTEM_DIR="patch_$1" \
         D3D12HOST_SAVE_DIR="patch_$1/save_$h" timeout 600 "$CACHE/wine.sh" "./${h}host.exe" \
         mednafen_psx_hw_libretro.dll "patch_$1/pm_lane.cue" 160 "patch_$1/$h" > "$d/$h.log" 2>&1) ||
         { grep "host\]" "$d/$h.log" | tail -4; echo "patch-$1: the $h host failed"; fail=1; return; }
      n=0
      for f in "$d"/vk/*.ppm; do
         cmp -s "$f" "$d/$h/${f##*/}" || n=$((n + 1))
      done
      [ "$n" = 0 ] || { echo "patch-$1: $n frames are not Vulkan's on $h"; fail=1; return; }
      rm -rf "$d/$h"
   done
   rm -rf "$d"
   echo "patch-$1: the pictures between are Vulkan's on D3D12 and D3D11"
}
# "Hardware (Auto)" is the renderer of the frontend's own driver, whether
# it says which that is or only refuses the others. (shapes at 2x: the
# software renderer, which it would fall back to, draws another picture.)
lane_auto()
{
   # $1 host, $2 its option
   d="$T/auto_$1"
   mkdir -p "$d"
   for run in forced auto unsaid; do
      vars="${P}_renderer=hardware;${P}_internal_resolution=2x"
      [ "$run" = forced ] && vars="${P}_renderer=$2;${P}_internal_resolution=2x"
      (cd "$T" && [ "$run" != unsaid ] || { D3DHOST_NO_SWITCH=1; export D3DHOST_NO_SWITCH; }
         cd "$T" && D3D12HOST_VARS="$vars" D3D12HOST_SYSTEM_DIR=sys D3D12HOST_SAVE_DIR="auto_$1" \
         timeout 600 "$CACHE/wine.sh" "./$1host.exe" mednafen_psx_hw_libretro.dll shapes.exe 8 "auto_$1/$run" > "$d/$run.log" 2>&1) ||
         { grep -v "not in the menu" "$d/$run.log" | tail -4; echo "auto-$1: the host failed ($run)"; fail=1; return; }
      cmp -s "$d/forced/frame_0008.ppm" "$d/$run/frame_0008.ppm" ||
         { echo "auto-$1: Hardware (Auto) is not $2's picture ($run)"; fail=1; return; }
   done
   if "$T/ppm_scaled" "$T/sw9_shapes/frame_0040.ppm" "$d/auto/frame_0008.ppm" 2 expand 9 200 > /dev/null; then
      echo "auto-$1: the picture is the software renderer's"; fail=1; return
   fi
   echo "auto-$1: Hardware (Auto) is $2"
}
lane_ahead()
{
   # $1 name, $2 content, $3 options: with run-ahead, whose states a
   # hardware renderer keeps on the device, a frame is the next one
   # without. A state that could not be kept there says so.
   for h in d3d12 d3d11; do
      d="$T/ahead_$1_$h"
      mkdir -p "$d"
      for run in 19 20; do
         ahead=""
         [ "$run" = 19 ] && ahead=19
         (cd "$T" && env ${ahead:+D3DHOST_RUNAHEAD=$ahead} D3D12HOST_VARS="$BASE;$3" D3D12HOST_SYSTEM_DIR=sys \
            D3D12HOST_SAVE_DIR="ahead_$1_$h" timeout 600 "$CACHE/wine.sh" "./${h}host.exe" \
            mednafen_psx_hw_libretro.dll "$2.exe" "$run" "ahead_$1_$h/$run" > "$d/$run.log" 2>&1) ||
            { grep -v "not in the menu" "$d/$run.log" | tail -4; echo "ahead-$1: the $h host failed"; fail=1; return; }
         if grep -q "\[D3D1[12]\]" "$d/$run.log"; then
            grep "\[D3D1[12]\]" "$d/$run.log" | sort | uniq -c | head -4
            echo "ahead-$1: the $h device layer reported errors"; fail=1; return
         fi
      done
      cmp -s "$d/19/frame_0019.ppm" "$d/20/frame_0020.ppm" ||
         { echo "ahead-$1: run-ahead changes the picture on $h"; fail=1; return; }
   done
   echo "ahead-$1: the next frame's picture on D3D12 and D3D11"
}
lane_old()
{
   # A frontend with only version 1 of the D3D12 interface is not asked for
   # a D3D12 context, by the option that forces the renderer or by Auto.
   d="$T/old_d3d12"
   mkdir -p "$d"
   for run in hardware_d3d12 hardware; do
      (cd "$T" && D3D12HOST_VERSION=1 D3D12HOST_VARS="${P}_renderer=$run" D3D12HOST_SYSTEM_DIR=sys \
         D3D12HOST_SAVE_DIR=old_d3d12 timeout 600 "$CACHE/wine.sh" ./d3d12host.exe \
         mednafen_psx_hw_libretro.dll shapes.exe 4 "old_d3d12/$run" > "$d/$run.log" 2>&1) || true
      grep -q "did not ask for a D3D12 context" "$d/$run.log" &&
         grep -q "has no version 2" "$d/$run.log" ||
         { tail -4 "$d/$run.log"; echo "old-d3d12: a D3D12 context was asked of a frontend with version 1 only ($run)"; fail=1; return; }
   done
   echo "old-d3d12: a frontend without version 2 is not asked for D3D12"
}
two lane_ahead plain shown "${P}_internal_resolution=2x"
two lane_ahead msaa shown "${P}_internal_resolution=2x;${P}_msaa=4x"
python3 tools/rhi_coherence/gen_keep_exe.py "$T/echo.exe" echo
two lane_ahead echo echo "${P}_internal_resolution=1x(native)"
two lane_ahead echo-2x echo "${P}_internal_resolution=2x"
two lane_mixed mixed "1x(native)" tex+semi+line+gouraud+mask+area+load+copy+fill+window+dither+self+selfclut+again
two lane_mixed mixed-msaa 2x tex+rects+semi+mask+copy+fill+load+self+selfclut+again ";${P}_msaa=4x"
two lane_upscaler upscaler motion ""
two lane_upscaler upscaler-texels texels "${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled"
two lane_upscaler upscaler-ahead halves "" D3DHOST_RUNAHEAD=60 VKHOST_RUNAHEAD=1 VKHOST_LIFETIME=1 HOST_VARIABLE_SIZE=1
two lane_upscaler upscaler-hdr motion "${P}_color_format=30bit_hdr"
two lane_upscaler_on
two lane_reset
two lane_patch pictures 51 "${P}_internal_resolution=1x(native)"
two lane_patch msaa 51 "${P}_internal_resolution=1x(native);${P}_msaa=4x"
two lane_patch layers 18051 "${P}_internal_resolution=2x"
two lane_patch rows 2051 "${P}_internal_resolution=2x"
two lane_auto d3d12 hardware_d3d12
two lane_old
two lane_auto d3d11 hardware_d3d11
two lane_auto d3d9 hardware_d3d9
two_end
# (and at 2x they are not the software rasterizer's pixels made larger,
# which they would be had the device not drawn them)
if "$T/ppm_scaled" "$T/sw9_shapes/frame_0040.ppm" "$T/d3d9_d3d9-shapes-as-opengl-2x/frame_0040.ppm" 2 expand 9 200 > /dev/null; then
   echo "d3d9-shapes-as-opengl-2x: the shapes are the software rasterizer's, made larger"; fail=1
fi

[ "$fail" = 0 ] || exit 1
echo "d3dhost: the D3D12 and D3D11 renderers match the Vulkan renderer (D3D11 within a bound on: $D3D11_NEAR)"
