#!/bin/sh
# The core on a Mac's own Metal: whether Apple's Metal takes the AIR in
# rhi/shaders_metal, makes every pipeline state of it and draws with them
# what the Vulkan renderer draws.
#
#   sh tools/mtlhost/mac.sh <core.dylib> <dir> [reference dir]
# The lanes are tools/mtlhost/mac.lanes; <dir> gets the frames and a log of
# each. The reference dir is what core.sh left with MTLHOST_KEEP: the
# content and Vulkan's pictures. Without it only that the core ran and drew
# is checked. A lane fails when Metal refused anything (its validation is
# on), nothing was drawn, or more than 2% of the pixels are off by more than
# 24 of 255: a GPU may round where the software driver did not, and takes
# the other texel where two are as near. Exits 77 with no Metal device.
# Needs a C compiler with the macOS SDK and python3.
cd "$(dirname "$0")/../.."
CORE="$1"
OUT="$2"
REF="$3"
[ -f "$CORE" ] && [ -n "$OUT" ] || { echo "usage: mac.sh <core.dylib> <dir> [reference dir]"; exit 1; }
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
P=beetle_psx_hw
mkdir -p "$OUT/sys" "$OUT/save"
"${CC:-cc}" -O1 -Wall -DMTLHOST_MAC -Ilibretro-common/include tools/mtlhost/mtlhost.c -o "$OUT/mtlhost" \
   -framework Metal -framework Foundation -lobjc || exit 1
fail=0
while IFS='|' read -r name content frames vars; do
   exe="$OUT/$content.exe"
   if [ -n "$REF" ] && [ -f "$REF/$content.exe" ]; then
      cp "$REF/$content.exe" "$exe"
   elif [ ! -f "$exe" ]; then
      case "$content" in
         frame)    python3 tools/rhi_coherence/gen_frame_exe.py "$exe" drawarea feedback ;;
         semi)     python3 tools/vkhost/gen_semi_exe.py "$exe" ;;
         batches)  python3 tools/vkhost/gen_semi_exe.py "$exe" batches ;;
         selfread) python3 tools/rhi_coherence/gen_frame_exe.py "$exe" drawarea static selfread ;;
         soft)     python3 tools/rhi_coherence/gen_edge_exe.py "$exe" soft ;;
         movie)    python3 tools/glhost/gen_copy_exe.py "$exe" rgb24 ;;
      esac
   fi
   opts="${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_internal_resolution=1x(native);${P}_filter=nearest"
   [ -n "$vars" ] && opts="$opts;$(printf '%s' "$vars" | sed "s/[^;][^;]*/${P}_&/g")"
   rc=0
   MTL_DEBUG_LAYER=1 MTLHOST_SYSTEM_DIR="$OUT/sys" MTLHOST_SAVE_DIR="$OUT/save" MTLHOST_VARS="$opts" \
      "$OUT/mtlhost" "$CORE" "$exe" "$frames" "$OUT/$name" > "$OUT/$name.log" 2>&1 < /dev/null || rc=$?
   if [ "$rc" = 77 ]; then
      echo "no Metal device here: nothing was drawn"
      exit 77
   fi
   if [ "$rc" != 0 ] || ! grep -q "lit [1-9]" "$OUT/$name.log"; then
      grep -v "^\[Metal warm\]" "$OUT/$name.log" | sort | uniq -c | sort -rn | head -12
      echo "$name: exit $rc: Metal refused something, or nothing was drawn"
      fail=1
      continue
   fi
   pic="$OUT/$name/$(printf 'frame_%04d.ppm' "$frames")"
   if [ -z "$REF" ] || [ ! -f "$REF/$name.ppm" ]; then
      echo "$name: drawn; no picture to lay it beside"
   elif near="$(python3 tools/mtlhost/far.py "$REF/$name.ppm" "$pic" 24 2)"; then
      echo "$name: Vulkan's picture ($near)"
   else
      echo "$name: another picture than Vulkan's ($near)"
      fail=1
   fi
done < tools/mtlhost/mac.lanes
exit $fail
