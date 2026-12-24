#!/bin/sh
# The core's deko3d renderer on the real deko3d library, its debug build,
# over a stand-in for libnx with no GPU (tools/dkhost/null_gpu.c). Nothing
# is drawn: the library's own checks of every call and the walk over the
# command words it wrote are what is run. tools/dkhost/core.sh has the
# pictures.
#   sh tools/dkhost/nullgpu.sh
# DKHOST_BUILD=<dir>: as core.sh's. Needs build.sh's tools, a C++ compiler
# (deko3d is C++; nothing of it goes into the core), bison and flex.
set -e
cd "$(dirname "$0")/../.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
B="${DKHOST_BUILD:-$T/build}"
sh tools/dkhost/build.sh "$B"
B="$(cd "$B" && pwd)"
CC="${CC:-cc}"
CXX="${CXX:-c++}"
fetch() {
   [ -d "$B/$1" ] && return 0
   git init -q "$B/$1"
   git -C "$B/$1" fetch -q --depth 1 "$2" "$3"
   git -C "$B/$1" checkout -q FETCH_HEAD
}
# deko3d's own tools, which make its register names and macros, and libnx's
# headers (ISC licence)
fetch dekotools https://github.com/fincs/dekotools c15523cea963c04fad77a46f23c3a96d26a86ab9
fetch libnx https://github.com/switchbrew/libnx 846b36ed45ee65afaafc683edc77cb115b58c689
[ -x "$B/dekotools/build/dekodef" ] ||
   { meson setup "$B/dekotools/build" "$B/dekotools" && ninja -C "$B/dekotools/build"; } > "$T/tools.log" 2>&1 ||
   { tail -5 "$T/tools.log"; echo "dekotools did not build"; exit 1; }
G="$B/real/gen"
S="$B/deko3d/source"
mkdir -p "$G"
if [ ! -f "$B/real/libdkmodel.so" ] || [ tools/dkhost/null_gpu.c -nt "$B/real/libdkmodel.so" ]; then
   mme=
   for d in "$S"/maxwell/*.def; do
      n="$(basename "$d" .def)"
      case "$n" in
         *_3d) "$B/dekotools/build/dekodef" -h "$G/$n.h" -m "$G/$n.mme" "$d"; mme="$G/$n.mme" ;;
         *)    "$B/dekotools/build/dekodef" -h "$G/$n.h" "$d" ;;
      esac
   done
   "$B/dekotools/build/dekomme" -o "$G/mme_macros.h" "$mme" "$S"/maxwell/*.mme
   INC="-I$G -I$S -I$S/maxwell -I$B/deko3d/include -Itools/dkhost/nullgpu_include -I$B/libnx/nx/include"
   for c in "$S"/*.cpp "$S"/maxwell/*.cpp; do
      # (nothing here is shown on a screen, and the renderer has no
      # variables; both files have what only an ARM or a console has)
      case "$c" in */dk_swapchain.cpp|*/dk_variable.cpp) continue ;; esac
      "$CXX" -std=gnu++17 -O2 -g -w -fPIC -fno-rtti -fno-exceptions -DDEBUG=1 -D__SWITCH__ -D__DK_INTERNAL__ \
         $INC -c "$c" -o "$G/$(basename "$c" .cpp).o"
   done
   "$CC" -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -fPIC -D__SWITCH__ $INC -Itools/dkhost \
      -c tools/dkhost/null_gpu.c -o "$G/null_gpu.o"
   # (under the model's name, which is what the core and dkhost were linked
   # to; what was left out stays unresolved and is not called)
   "$CXX" -shared -Wl,-soname,libdkmodel.so "$G"/*.o -o "$B/real/libdkmodel.so"
fi
P=beetle_psx_hw
mkdir -p "$T/sys"
fail=0
while IFS='|' read -r name frames gen vars; do
   [ -n "$name" ] || continue
   mkdir -p "$T/$name" "$T/save_$name"
   # shellcheck disable=SC2086
   python3 $(echo "$gen" | sed "s|OUT|$T/$name/content.exe|")
   if LD_LIBRARY_PATH="$B/real" DKHOST_NO_PICTURE=1 DKHOST_SYSTEM_DIR="$T/sys" DKHOST_SAVE_DIR="$T/save_$name" \
         DKHOST_VARS_AT="6:${P}_internal_resolution=1x(native)" DKHOST_RESET_AT=8 DKHOST_VARS="$vars" \
         "$B/dkhost" "$B/core/mednafen_psx_hw_libretro.so" "$T/$name/content.exe" "$frames" "$T/$name" \
         > "$T/$name.log" 2>&1 && ! grep -q "\[deko3d\]\|{FATAL}" "$T/$name.log"; then
      echo "$name: deko3d takes every call; $(sed -n 's/^\[nullgpu\] //p' "$T/$name.log")"
   else
      grep "deko3d\|nullgpu\|dkhost" "$T/$name.log" | sort | uniq -c | sort -rn | head -8
      echo "$name: failed"
      fail=1
   fi
done <<LANES
semi|14|tools/vkhost/gen_semi_exe.py OUT|${P}_internal_resolution=4x
frame|14|tools/rhi_coherence/gen_frame_exe.py OUT drawarea feedback|${P}_internal_resolution=2x;${P}_adaptive_smoothing=enabled
msaa2|14|tools/vkhost/gen_semi_exe.py OUT batches|${P}_internal_resolution=2x;${P}_msaa=2x
msaa4|14|tools/vkhost/gen_semi_exe.py OUT|${P}_internal_resolution=2x;${P}_msaa=4x;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_pgxp_depth_buffer=enabled
cable|14|tools/rhi_coherence/gen_frame_exe.py OUT drawarea feedback|${P}_internal_resolution=2x;${P}_video_cable=composite
copies|40|tools/glhost/gen_copy_exe.py OUT|${P}_renderer_software_fb=disabled;${P}_internal_resolution=2x;${P}_msaa=4x
LANES
exit $fail
