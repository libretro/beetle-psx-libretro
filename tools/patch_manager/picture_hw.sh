#!/bin/sh
# Pictures a patch has the core present, on the hardware renderers, run
# headless through tools/glhost and tools/vkhost (llvmpipe and lavapipe
# work). The content is the lane's own disc and picture program
# (picture_test.S), which here works by itself: at one vertical blank it
# draws three pictures with a shaded triangle in a free section, each kept
# in a slot and shown at its present, with the checking mode on; at later
# ones the game's own lane draws the same three pictures in the same
# buffer and the display is moved there.
#
# Every lane must present, in order and with nothing else between: the
# display's own picture, the three slots, the display's own picture again
# as it was (VRAM put back), then the three pictures drawn directly (a
# frame of a drawing still under way may come before each) - each slot's
# frame equal to the direct one's pixel for pixel, at the console's
# resolution and above it. The program's results must say three
# pictures kept and shown and VRAM unchanged around each.
#
#   gl1x gl4x     OpenGL, Software Framebuffer on (the default)
#   gl2xhw        OpenGL without it
#   gl2xblit      OpenGL without glCopyImageSubData
#   gl2xmsaa      OpenGL with 4x MSAA
#   gl4xsuper     OpenGL with Supersampling
#   gl4xsmooth    OpenGL with Adaptive Smoothing
#   vk1x vk4x     Vulkan, Software Framebuffer on
#   vk2xhw        Vulkan without it
#   vk2xmsaa      Vulkan with 4x MSAA
#   vk1xpart vk4xpart vk2xmsaapart
#                 Vulkan, the slots' pictures with 160 rows of the display's
#                 240: each slot's frame has the direct one's rows there and
#                 the display's own below
#   vk4xfine vk2xhwfine
#                 Vulkan, each slot's triangle half a line lower
#                 (PATCH_MANAGER_PICTURE_PART): it begins that much lower in
#                 the slots' frames than in the direct ones
#   vk1xlayer vk4xlayer
#                 Vulkan, what a layer's drawing offset has
#                 half a line higher: the triangle, and a tile whose lower
#                 side is the drawing area's and stays there. At 1x it lies
#                 on whole lines
#   vk4xfar       Vulkan, the same a line and a half higher, the tile's lower
#                 side a line past the drawing area's: it still reaches it
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/patch_manager/picture_hw.sh [core.so] [lanes...]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
[ $# -gt 0 ] && shift
LANES="${*:-gl1x gl4x gl2xhw gl2xblit gl2xmsaa gl4xsuper gl4xsmooth vk1x vk4x vk2xhw vk2xmsaa vk1xpart vk4xpart vk2xmsaapart vk4xfine vk2xhwfine vk1xlayer vk4xlayer vk4xfar}"
CC="${CC:-cc}"
P=beetle_psx_hw
FRAMES=320
FIRST=100
ROOT="$PWD"

make -s -C tools/glhost glhost
make -s -C tools/vkhost vkhost
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -DHAVE_HW \
   -Ilibretro-common/include -o "$OUT/files" \
   tools/patch_manager/patch_manager_test.c patch_manager/patch_manager.c -ldl
(cd "$OUT" && ./files picture-files 70:51:1 100:80:0:0 120:80:0:1 140:80:0:2)
mkdir "$OUT/part"
(cd "$OUT/part" && ../files picture-files 70:2051:1 100:80:0:0 120:80:0:1 140:80:0:2)
mkdir "$OUT/fine" "$OUT/layer" "$OUT/far"
(cd "$OUT/far" && ../files picture-files 70:18051:1 100:80:0:0 120:80:0:1 140:80:0:2)
(cd "$OUT/layer" && ../files picture-files 70:8051:1 100:80:0:0 120:80:0:1 140:80:0:2)
(cd "$OUT/fine" && ../files picture-files 70:4051:1 100:80:0:0 120:80:0:1 140:80:0:2)

# the pictures presented from frame FIRST on, one line for each run of
# equal frames, from lines "frame sum"
runs()
{
   awk -v first="$FIRST" '$1 >= first && $2 != last { print $2; last = $2 }'
}

# a frame's sum: with part, of its first two thirds and of the rest
frame_sum()
{
   if [ -n "$fine" ]; then
      # (where a triangle ends is not looked at, a tile at the last row is)
      "$OUT/files" picture-rows "$1" \
         | awk -F '[-/]' '{ print $1 ($1 && $2 < $3 ? "" : "-" $2) "/" $3 }'
   elif [ -n "$part" ]; then
      set -- "$1" $(sed -n 2p "$1")
      head -c $(($(head -n 3 "$1" | wc -c) + $2 * 3 * ($3 * 2 / 3))) "$1" \
         | cksum | tr ' ' '-' | tr '\n' '/'
      tail -c $(($2 * 3 * ($3 - $3 * 2 / 3))) "$1" | cksum | tr ' ' '-'
   else
      cksum < "$1" | tr ' ' '-'
   fi
}

fail=0
for lane in $LANES; do
   vars="${P}_patch_lane_time=120"
   hide=""
   part=""
   fine=""
   disc="$OUT"
   case "$lane" in *part) part=1; disc="$OUT/part" ;; *fine) fine=1; disc="$OUT/fine" ;;
      *layer) fine=-1; disc="$OUT/layer" ;; *far) fine=-3; disc="$OUT/far" ;; esac
   case "$lane" in *1x|*1xpart|*1xlayer) ;; *4x|*4xpart|*4xfine|*4xlayer|*4xfar|*4xsuper|*4xsmooth) vars="$vars;${P}_internal_resolution=4x" ;;
      *) vars="$vars;${P}_internal_resolution=2x" ;; esac
   case "$lane" in *hw|*hwfine) vars="$vars;${P}_renderer_software_fb=disabled" ;; esac
   case "$lane" in *blit) hide="glCopyImageSubData,glCopyImageSubDataARB,glCopyImageSubDataEXT,glCopyImageSubDataOES,glCopyImageSubDataNV" ;; esac
   case "$lane" in *msaa|*msaapart) vars="$vars;${P}_msaa=4x" ;; esac
   case "$lane" in *super) vars="$vars;${P}_super_sampling=enabled" ;; esac
   case "$lane" in *smooth) vars="$vars;${P}_adaptive_smoothing=enabled" ;; esac
   mkdir -p "$OUT/$lane"
   case "$lane" in
      gl*)
         GLHOST_SYSTEM_DIR="$OUT" GLHOST_SAVE_DIR="$OUT/$lane" \
         GLHOST_FRAMEHASH=1 GLHOST_VARS="$vars" GLHOST_HIDE_PROCS="$hide" \
         GLHOST_RAM_OUT="$OUT/$lane/ram.bin:440:1c" \
            "$ROOT/tools/glhost/glhost" "$CORE" "$OUT/pm_lane.cue" - \
            "$FRAMES" "$OUT/$lane" 2> "$OUT/$lane/log" > /dev/null \
            || { tail -5 "$OUT/$lane/log"; echo "picture $lane: FAILED (host)"; fail=1; continue; }
         sed -n 's/^\[glhost\] frame \([0-9]*\) hash \([0-9a-f]*\).*/\1 \2/p' \
            "$OUT/$lane/log" | runs > "$OUT/$lane/runs"
         ;;
      *)
         VKHOST_SYSTEM_DIR="$disc" VKHOST_SAVE_DIR="$OUT/$lane" \
         VKHOST_NEGOTIATION=1 VKHOST_DUMP_INTERVAL=1 \
         VKHOST_VARS="${P}_renderer=hardware_vk;$vars" \
         VKHOST_RAM_OUT="$OUT/$lane/ram.bin:440:1c" \
            "$ROOT/tools/vkhost/vkhost" "$CORE" "$disc/pm_lane.cue" - \
            "$FRAMES" "$OUT/$lane" > "$OUT/$lane/log" 2>&1 \
            || { tail -5 "$OUT/$lane/log"; echo "picture $lane: FAILED (host)"; fail=1; continue; }
         n=1
         while [ $n -le $FRAMES ]; do
            f="$OUT/$lane/$(printf 'frame_%04d.ppm' $n)"
            if [ -f "$f" ]; then
               echo "$n $(frame_sum "$f")"
               rm -f "$f"
            fi
            n=$((n + 1))
         done | runs > "$OUT/$lane/runs"
         ;;
   esac
   if [ -n "$fine" ]; then
      # own, slots, own, direct: where what is drawn begins in each, and
      # with a layer's where it ends
      set -- $(cat "$OUT/$lane/runs")
      n=$((${1#*/} / 240))
      own="0-0/$((n * 240))"
      last=""
      [ "$fine" = 1 ] || last="-$((n * 240))"
      if [ $# = 4 ] && [ "$1 $3" = "$own $own" ] && [ "${4%%[-/]*}" -gt 0 ] \
            && [ "$2" = "$((${4%%[-/]*} + fine * (n / 2)))$last/$((n * 240))" ]; then
         echo "picture $lane: ok"
      else
         echo "picture $lane: FAILED"
         echo "  the rows drawn: $*"
         fail=1
      fi
      continue
   fi
   # own, slot 0-2, own, direct 0-2
   set -- $(cat "$OUT/$lane/runs")
   res="$(od -An -tx4 -v "$OUT/$lane/ram.bin" | tr -s ' \n' ' ')"
   set -- "$@" x x x x x x x x
   ok=1
   [ "$1" != "$2" ] && [ "$2" != "$3" ] && [ "$3" != "$4" ] && [ "$2" != "$4" ] \
      && [ "$1" = "$5" ] || ok=0
   if [ -n "$part" ]; then
      # below them the display's own rows, as they are with no slot shown
      for i in "$2" "$3" "$4"; do
         [ "${i#*/}" = "${1#*/}" ] || ok=0
      done
      sed 's,/.*,,' "$OUT/$lane/runs" | awk '$0 != l { print; l = $0 }' \
         > "$OUT/$lane/tops"
      mv "$OUT/$lane/tops" "$OUT/$lane/runs"
      set -- "${1%/*}" "${2%/*}" "${3%/*}" "${4%/*}"
   fi
   # the game's own drawings may take more than a frame: the frames
   # between them are left out, and the three must then be the slots'
   direct="$(tail -n +6 "$OUT/$lane/runs" | grep -x -e "$2" -e "$3" -e "$4" \
      | tr '\n' ' ')"
   [ "$direct" = "$2 $3 $4 " ] || ok=0
   [ "$(wc -l < "$OUT/$lane/runs")" -le 11 ] || ok=0
   # 0x444 SAVEs, 0x448 SHOWs, 0x450 the checking mode's count
   case "$res" in " "????????" 00000007 00000007 "????????" "????0000" "*) ;; *) ok=0 ;; esac
   if [ $ok = 1 ]; then
      echo "picture $lane: ok"
   else
      echo "picture $lane: FAILED"
      echo "  pictures presented: $(tr '\n' ' ' < "$OUT/$lane/runs")"
      echo "  results:$res"
      fail=1
   fi
done
exit $fail
