#!/bin/sh
# Rebuilds mg_code.h, the words of mg_fps.S, mg_gbike.c, mg_choco.c, mg_snow.c, mg_condor.c, mg_jet.c and mg_sub.c the core writes
# into its patch memory for the minigames. Needs a mipsel-linux-gnu GCC and
# binutils (Debian: gcc-mipsel-linux-gnu) and python3; run after build.sh
# (the setting's word is the field part's, from ff_fps_code.h). The header
# is kept in the tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/mg_fps.$$
STATE=$(sed -n 's/^#define FF_FPS_STATE \(0x[0-9A-F]*\)u$/\1/p' ff_fps_code.h)
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -ffunction-sections -fdata-sections -std=c89 -pedantic -Wall -Wextra -Werror -DFF_FPS_STATE=$STATE"
mkdir -p "$TMP"
# once for the NTSC-U disc, once for the PAL one (MG_PAL), once for the
# International release (MG_INT) and once for the original Japanese one
# (MG_JP)
for V in ntsc pal int jp; do
   X=; [ $V = pal ] && X=-DMG_PAL; [ $V = int ] && X=-DMG_INT; [ $V = jp ] && X=-DMG_JP
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_fps.S -o "$TMP/mg_fps.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_gbike.c -o "$TMP/mg_gbike.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_choco.c -o "$TMP/mg_choco.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_snow.c -o "$TMP/mg_snow.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_condor.c -o "$TMP/mg_condor.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_jet.c -o "$TMP/mg_jet.o"
   $CC $FLAGS $X $MG_BUILD_FLAGS -c mg_sub.c -o "$TMP/mg_sub.o"
   $LD -EL -T mg.ld "$TMP/mg_fps.o" "$TMP/mg_gbike.o" "$TMP/mg_choco.o" "$TMP/mg_snow.o" "$TMP/mg_condor.o" "$TMP/mg_jet.o" "$TMP/mg_sub.o" -o "$TMP/mg.elf"
   $OBJCOPY -O binary -j .text "$TMP/mg.elf" "$TMP/mg.bin"
   $NM "$TMP/mg.elf" > "$TMP/mg.sym"
   if [ $V != ntsc ]; then
      python3 gen_mg.py "$TMP/mg.bin" "$TMP/mg.sym" $V >> mg_code.h
   else
      python3 gen_mg.py "$TMP/mg.bin" "$TMP/mg.sym" > mg_code.h
   fi
done
rm -rf "$TMP"
