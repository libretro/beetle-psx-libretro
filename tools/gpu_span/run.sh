#!/bin/sh
# Software rasterizer span lane: a fixed GP0 stream covering every textured
# span variant hashes to the scalar renderer's VRAM and frame at 1x to
# 16x, and in interlaced pictures, with the same emulated GPU timing at each
# (see gpu_span_test.c).  Runs against an already built core; for an ARM
# build, CC=aarch64-linux-gnu-gcc RUN="qemu-aarch64 -L /usr/aarch64-linux-gnu".
# RUN="qemu-x86_64 -cpu Nehalem" has it drawn without AVX2: run it so too after a
# change to the spans' SSE2 code or the AVX2 one (gpu_wide_span).
#
# usage: tools/gpu_span/run.sh [core]
#   core defaults to the core in the tree root (MSYS2: the .dll)
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/gpu_span/gpu_span_test.exe
      LIBS=""
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/gpu_span/gpu_span_test
      LIBS="-ldl"
      ;;
esac

[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 -Ilibretro-common/include \
   -o "$HOST" tools/gpu_span/gpu_span_test.c $LIBS

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
HOST="$(pwd)/$HOST"

fail=0
for res in 1x 2x 4x 8x 16x "1x weave" "2x weave" "1x off" "2x off" \
   "1x moves" "2x moves" "4x moves" "8x moves" "16x moves" \
   "1x along" "2x along" "4x along"; do
   (cd "$WORK" && ${RUN:-} "$HOST" "$CORE" $res) || fail=1
done

# Triangles through the GTE, affine and with PGXP's perspective-correct
# texturing (gen_pgxp_exe.py): the screen, read back, has the sum it had
# with every pixel drawn by itself
SPAN_HOST="$WORK/lightrec_host"
$CC -O1 -Ilibretro-common/include -o "$SPAN_HOST" \
   tools/lightrec/lightrec_host.c $LIBS
python3 tools/gpu_span/gen_pgxp_exe.py "$WORK/pgxp.exe"
python3 tools/gpu_span/gen_pgxp_exe.py "$WORK/sprites.exe" sprites
python3 tools/lightrec/gen_list_exe.py "$WORK/list.exe"
mkdir -p /tmp/lrhost_sys
[ -f /tmp/lrhost_sys/scph5501.bin ] \
   || head -c 524288 /dev/zero > /tmp/lrhost_sys/scph5501.bin
pgxp()
{
   vars=""
   for p in beetle_psx_ beetle_psx_hw_; do
      vars="$vars${p}skip_bios=enabled;${p}renderer=software;"
      vars="$vars${p}internal_resolution=$1;${p}pgxp_vertex=enabled;"
      vars="$vars${p}pgxp_mode=$2;${p}pgxp_texture=$3;"
      vars="$vars${p}gpu_thread=$4;${p}dither_mode=${DITHER:-1x(native)};"
   done
   exe="${6:-pgxp}"
   if LRHOST_VARS="$vars" ${RUN:-} "$SPAN_HOST" "$CORE" "$WORK/$exe.exe" \
      "${FRAMES:-700}" disabled "" "sum=$5" > "$WORK/log" 2>&1; then
      echo "[gpu_span] $exe $1, PGXP $2, GPU thread $4: OK"
   else
      grep "FAIL" "$WORK/log" || tail -3 "$WORK/log"
      echo "[gpu_span] $exe $1, PGXP $2, GPU thread $4: FAIL"
      fail=1
   fi
}
# (compilers for 64-bit ARM join a multiplication and an addition into one
# that rounds once: PGXP's vertices are a little other ones there. Which they
# join can change with pgxp/ or the GTE's code: a core built with
# -ffp-contract=off has the sums below for all others, and then these three
# are to follow.)
case "$($CC -dumpmachine)" in
   aarch64*|arm64*) p1=773046837  p2=822366185  p4=3087300099 ;;
   *)               p1=3049521767 p2=1038399420 p4=1950034634 ;;
esac
for thread in disabled enabled 4; do
   LRHOST_PICTURE=67ce3d15
   export LRHOST_PICTURE
   pgxp "1x(native)" disabled disabled $thread 2482941099
   unset LRHOST_PICTURE
   LRHOST_PICTURE=8403177d
   export LRHOST_PICTURE
   pgxp 2x disabled disabled $thread 2620124121
   unset LRHOST_PICTURE
   LRHOST_PICTURE=941e12b5
   export LRHOST_PICTURE
   pgxp 4x disabled disabled $thread 2558366681
   unset LRHOST_PICTURE
   pgxp "1x(native)" "memory only" enabled $thread $p1
   pgxp 2x "memory only" enabled $thread $p2
   pgxp 4x "memory only" enabled $thread $p4
   # sprites: the same picture and the same time at every setting
   # (the hash is of the picture shown, with what an upscale adds)
   for p in "1x(native) 1f75ffb5" "2x 0037f445" "4x 903df1c5" "8x 694c05c5"; do
      export LRHOST_PICTURE="${p##* }"
      pgxp "${p%% *}" disabled disabled $thread 1317746986 sprites
      unset LRHOST_PICTURE
   done
   # commands of every kind, shaded, blended, dithered, clipped and masked
   FRAMES=1100
   DITHER="1x(native)"
   for p in "1x(native) 3806f265 2474378829" "2x ea2021c5 417412577" \
      "4x da6a3c85 2704618269" "" "2x 230a05dd 3590869408" \
      "4x c20a0985 1033113137"; do
      [ -n "$p" ] || { DITHER="internal resolution"; continue; }
      sum="${p##* }"
      p="${p% *}"
      export LRHOST_PICTURE="${p##* }"
      pgxp "${p%% *}" disabled disabled $thread "$sum" list
      unset LRHOST_PICTURE
   done
   unset FRAMES DITHER
done
rm -f "$HOST"
exit $fail
