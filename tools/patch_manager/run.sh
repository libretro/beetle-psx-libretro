#!/bin/sh
# Patch Manager lane: patch_manager.c by itself, then the built core with
# a disc of each serial that has patches (see patch_manager_test.c).
#
# usage: tools/patch_manager/run.sh [core]
#   core defaults to the core in the tree root (MSYS2: the .dll)
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      CORE="${1:-mednafen_psx_libretro.dll}"
      HOST=tools/patch_manager/patch_manager_test.exe
      LIBS=""
      ;;
   *)
      CORE="${1:-./mednafen_psx_libretro.so}"
      HOST=tools/patch_manager/patch_manager_test
      LIBS="-ldl"
      ;;
esac

[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac

# the option keys are the core's: a hardware build has its own prefix
case "$CORE" in
   *_hw_*) DEFS="-DHAVE_HW" ;;
   *) DEFS="" ;;
esac

$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 $DEFS ${SANITIZE:-} \
   -Ilibretro-common/include \
   -o "$HOST" tools/patch_manager/patch_manager_test.c \
   patch_manager/patch_manager.c $LIBS

# Wipeout's Expansion RAM cache, its code on the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/wo_xram_test tools/patch_manager/wo_xram_test.c
${RUN:-} tools/patch_manager/wo_xram_test

# A patch's wait for the GPU, its R3000 code run on the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -Ilibretro-common/include \
   -o tools/patch_manager/gpu_wait_test tools/patch_manager/gpu_wait_test.c \
   patch_manager/patch_manager.c
${RUN:-} tools/patch_manager/gpu_wait_test

# The order split terrain and its objects are drawn in, the patch's own
# R3000 code for every version, run on the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -Ilibretro-common/include \
   -o tools/patch_manager/terrain_order_test \
   tools/patch_manager/terrain_order_test.c
${RUN:-} tools/patch_manager/terrain_order_test

# The packed formats PATCH_MANAGER_UNPACK_PORT unpacks, on the host; the
# inflater is libretro-common's, its files built as the core builds them
# (POSIX, not C89)
UNPACK_OBJ=tools/patch_manager/unpack_objs
mkdir -p $UNPACK_OBJ
for f in encodings/encoding_deflate encodings/encoding_crc32 \
      features/features_cpu; do
   $CC -O1 ${SANITIZE:-} -DHAVE_CHD -Ilibretro-common/include \
      -c libretro-common/$f.c -o $UNPACK_OBJ/$(basename $f).o
done
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -DHAVE_CHD \
   -Ilibretro-common/include -o tools/patch_manager/pm_unpack_test \
   tools/patch_manager/pm_unpack_test.c patch_manager/patch_manager_unpack.c \
   $UNPACK_OBJ/*.o
${RUN:-} tools/patch_manager/pm_unpack_test

# The linked-list work PATCH_MANAGER_CHAIN_PORT does, on the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -Ilibretro-common/include \
   -o tools/patch_manager/pm_chain_test tools/patch_manager/pm_chain_test.c \
   patch_manager/patch_manager_chain.c
${RUN:-} tools/patch_manager/pm_chain_test

# The land PATCH_MANAGER_TERRAIN_PORT draws, on the host
$CC -std=c89 -pedantic -Wall -Wno-long-long -O1 ${SANITIZE:-} \
   -Ilibretro-common/include -o tools/patch_manager/pm_terrain_test \
   tools/patch_manager/pm_terrain_test.c \
   patch_manager/patch_manager_terrain.c patch_manager/patch_manager_unpack.c
${RUN:-} tools/patch_manager/pm_terrain_test

# The faces PATCH_MANAGER_FACES_PORT draws, on the host with the core's GTE
$CC -std=gnu99 -Wall -O1 ${SANITIZE:-} -Ilibretro-common/include -I. \
   -Imednafen -o tools/patch_manager/pm_faces_test \
   tools/patch_manager/pm_faces_test.c \
   patch_manager/patch_manager_faces.c -lm
${RUN:-} tools/patch_manager/pm_faces_test

# Final Fantasy VII's modules kept in Expansion RAM and its Fast I/O, its
# code on the host, the core's unpacking with it
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -DHAVE_CHD \
   -Ilibretro-common/include -o tools/patch_manager/ff_xram_test \
   tools/patch_manager/ff_xram_test.c patch_manager/patch_manager_unpack.c \
   $UNPACK_OBJ/*.o
${RUN:-} tools/patch_manager/ff_xram_test

# Final Fantasy VII's patch code names the game's addresses only through
# ff_addr.h, each release its own
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/ff_addr_test tools/patch_manager/ff_addr_test.c
${RUN:-} tools/patch_manager/ff_addr_test patch_manager/ff7/ff_fps.S \
   patch_manager/ff7/ff_blank.c \
   patch_manager/ff7/ff_build.c patch_manager/ff7/ff_real.c \
   patch_manager/ff7/bt_fps.S patch_manager/ff7/bt_build.c \
   patch_manager/ff7/wm_fps.S patch_manager/ff7/wm_build.c \
   patch_manager/ff7/wm_gfx.S patch_manager/ff7/wm_gfx.c
# a minigame's own module's addresses through the macros that map them
${RUN:-} tools/patch_manager/ff_addr_test -m SC,SD,SJ,SM_AREA,MG_K \
   patch_manager/ff7/mg_sub.c

# Final Fantasy VII's pictures between the game's own: where they go among
# the core's presents, and which words they take whole
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/ff_between_test tools/patch_manager/ff_between_test.c
${RUN:-} tools/patch_manager/ff_between_test

# a model's bones between two ticks': none shrinks where one is turned far
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/ff_bones_test tools/patch_manager/ff_bones_test.c -lm
${RUN:-} tools/patch_manager/ff_bones_test

# and a battle model's bone's way, kept once a frame
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/bt_way_test tools/patch_manager/bt_way_test.c
${RUN:-} tools/patch_manager/bt_way_test

# and a scene's view along a line, to parts of a pixel
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/ff_view_test tools/patch_manager/ff_view_test.c -lm
${RUN:-} tools/patch_manager/ff_view_test

# Ridge Racer's files read from the disc image, its code on the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/rr_fio_test tools/patch_manager/rr_fio_test.c
${RUN:-} tools/patch_manager/rr_fio_test

# Ridge Racer Revolution's files read from the disc image, its code on
# the host
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/rrr_fio_test tools/patch_manager/rrr_fio_test.c
${RUN:-} tools/patch_manager/rrr_fio_test

# Wipeout's Graphics Enhancements far scenery, its plain-C parts
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/wo_gfx_test tools/patch_manager/wo_gfx_test.c
${RUN:-} tools/patch_manager/wo_gfx_test

# Geometry Correction (Internal)'s picture tables
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} \
   -o tools/patch_manager/pgxp_picture_test tools/patch_manager/pgxp_picture_test.c
${RUN:-} tools/patch_manager/pgxp_picture_test

# Geometry Correction's writes for the games that copy corners through
# CPU registers (Wipeout, Ridge Racer Revolution)
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -I. \
   -o tools/patch_manager/geom_writes_test tools/patch_manager/geom_writes_test.c
${RUN:-} tools/patch_manager/geom_writes_test

# Burning Road's view between ticks, its plain-C part
$CC -std=c89 -pedantic -Wall -O1 ${SANITIZE:-} -I. \
   -o tools/patch_manager/br_camera_test tools/patch_manager/br_camera_test.c -lm
${RUN:-} tools/patch_manager/br_camera_test

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
HOST="$(pwd)/$HOST"

fail=0
for serial in SCUS-94228 SCES-01438 SCPS-10083 SCPS-10085 SCUS-94300 SCES-00001 SLPS-00001 SLUS-90049 SCUS-94301 SLUS-00214 SCES-00242 SLPS-00150 SCUS-94163 SCUS-94164 SCUS-94165 SLUS-00324 SLES-00345 SLPS-00518 SLUS-01222 SLES-02605 SLPS-02878 SCUS-94182 SCUS-A4182; do
   "$HOST" unit "$serial" || fail=1
   (cd "$WORK" && ${RUN:-} "$HOST" core "$CORE" "$serial") || fail=1
done
"$HOST" fpstype || fail=1
# the European disc's three serials: the patches (the core's own run is
# the NTSC rates')
for serial in SCES-00867 SCES-10867 SCES-20867; do
   "$HOST" unit "$serial" || fail=1
done
# the Japanese releases' discs: Fast I/O and Expansion RAM Enhancements
for serial in SLPS-00700 SLPS-00701 SLPS-00702 SLPS-01057 SLPS-01058 \
      SLPS-01059; do
   "$HOST" unit "$serial" || fail=1
done
# patch memory, which is the same for every game with patches
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" pmem "$CORE" SCUS-94300 $dynarec) || fail=1
   (cd "$WORK" && ${RUN:-} "$HOST" pmem-pgxp "$CORE" SCUS-94300 $dynarec) || fail=1
   (cd "$WORK" && ${RUN:-} "$HOST" stray "$CORE" SCUS-94300 $dynarec) || fail=1
done
# free code and free sections, for every game with patches, on both CPU
# cores
for serial in SCUS-94300 SCUS-94301 SLUS-00214 SCES-00242 SLPS-00150; do
   for dynarec in disabled execute; do
      (cd "$WORK" && ${RUN:-} "$HOST" free "$CORE" "$serial" $dynarec) || fail=1
   done
done
# GameShark parsing, slot lifecycle, and undo across a saved free section.
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" cheats "$CORE" $dynarec) || fail=1
done
# a patch that keeps the console's time, at every setting, on an NTSC and
# a PAL console (the lane's own patch and discs)
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" stock "$CORE" $dynarec) || fail=1
done
# pictures a patch has the core present: drawn by a program in a free
# section, shown at their presents, nothing of them left in the console;
# inline and on the GPU thread, at the console's resolution and above it
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" picture "$CORE" $dynarec) || fail=1
done
# interrupts at a patch's hook: where and as without it
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" hook "$CORE" $dynarec) || fail=1
done
# a store in a branch delay slot over code the dynarec has compiled
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" dsstore "$CORE" $dynarec) || fail=1
done
# loads and stores where nothing is mapped, which the dynarec goes on with
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" unmapped "$CORE" $dynarec) || fail=1
done
# the CPU clock option and the devices' time, which is the same without
# patches
for dynarec in disabled execute; do
   (cd "$WORK" && ${RUN:-} "$HOST" clock "$CORE" $dynarec) || fail=1
done
# polling loops: each game's listed wait, turns run against turns passed
for serial in SCUS-94228 SCES-01438 SCPS-10083 SCPS-10085 SCUS-94300 SCES-00001 SLUS-90049 SCUS-94301 SLUS-00214 SCES-00242 SLPS-00150 SLUS-00324 SLES-00345 SLPS-00518 \
      SCUS-94163 SCES-00867 SLPS-00700 SLPS-01057 SLUS-01222 SLES-02605 SLPS-02878 SCUS-94182 SCUS-A4182; do
   for dynarec in disabled execute; do
      (cd "$WORK" && ${RUN:-} "$HOST" wait "$CORE" "$serial" $dynarec) || fail=1
   done
done
# Final Fantasy VII's chocobo race and a battle at 120, and a netplay
# state saved there, on the user's own
# disc and BIOS
# (FF7_USA_CUE: disc 1's cue; FF7_BIOS: an NTSC-U BIOS image); skipped
# without them
if [ -n "${FF7_USA_CUE:-}" ] && [ -n "${FF7_BIOS:-}" ]; then
   FF7_WORK="$WORK/ff7"
   mkdir -p "$FF7_WORK"
   ln -sf "$FF7_BIOS" "$FF7_WORK/scph5501.bin"
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7choco "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7battle "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" netstate "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7real "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7early "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7back "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7redraw "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7scenes "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7land "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7world "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7cast "$CORE" "$FF7_USA_CUE") || fail=1
   (cd "$FF7_WORK" && ${RUN:-} "$HOST" ff7spells "$CORE" "$FF7_USA_CUE") || fail=1
else
   echo "ff7choco: skipped (FF7_USA_CUE and FF7_BIOS not set)"
fi
# the Real type on the other releases, each with its disc 1's cue and a
# BIOS image of its region: FF7_PAL_CUE, FF7_INT_CUE, FF7_JP_CUE and
# FF7_PAL_BIOS (scph5502), FF7_JP_BIOS (scph5500, both Japanese ones)
ff7_real() {
   if [ -z "$2" ] || [ -z "$3" ]; then
      echo "ff7real $1: skipped (its cue and BIOS not set)"
      return
   fi
   mkdir -p "$WORK/ff7$1"
   ln -sf "$3" "$WORK/ff7$1/$4"
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7real "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7redraw "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7scenes "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7land "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7world "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7cast "$CORE" "$2" "$1") || fail=1
   (cd "$WORK/ff7$1" && ${RUN:-} "$HOST" ff7spells "$CORE" "$2" "$1") || fail=1
}
ff7_real pal "${FF7_PAL_CUE:-}" "${FF7_PAL_BIOS:-}" scph5502.bin
ff7_real int "${FF7_INT_CUE:-}" "${FF7_JP_BIOS:-}" scph5500.bin
ff7_real jp "${FF7_JP_CUE:-}" "${FF7_JP_BIOS:-}" scph5500.bin
rm -f "$HOST"
exit $fail
