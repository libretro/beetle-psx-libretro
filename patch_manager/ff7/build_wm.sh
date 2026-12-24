#!/bin/sh
# Rebuilds wm_code.h and wm_gfx_code.h, the words of wm_fps.S and wm_build.c
# and of wm_gfx.S and wm_gfx.c the core writes into its patch memory for the
# world map. Needs a mipsel-linux-gnu GCC and
# binutils (Debian: gcc-mipsel-linux-gnu) and python3. The header is kept
# in the tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/wm_fps.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -ffunction-sections -fdata-sections -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
# once for an NTSC-U disc, once for a PAL one (FF_PAL), once for the
# International release (FF_INT) and once for the original Japanese one
# (FF_JP), ff_addr.h, the same layout
for V in ntsc pal int jp; do
   X=; [ $V = pal ] && X=-DFF_PAL; [ $V = int ] && X=-DFF_INT; [ $V = jp ] && X=-DFF_JP
   $CC $FLAGS $WM_BUILD_FLAGS $X -c wm_fps.S -o "$TMP/wm_fps.o"
   $CC $FLAGS $WM_BUILD_FLAGS $X -c wm_build.c -o "$TMP/wm_build.o"
   $LD -EL -T wm.ld "$TMP/wm_fps.o" "$TMP/wm_build.o" -o "$TMP/wm.elf"
   $OBJCOPY -O binary -j .text "$TMP/wm.elf" "$TMP/wm.bin"
   $NM "$TMP/wm.elf" > "$TMP/wm.sym"
   if [ $V != ntsc ]; then
      E=' (wm_state|wm_entry_[a-z0-9_]*)$'
      [ "$(grep -E "$E" "$TMP/wm.sym")" = "$(grep -E "$E" "$TMP/wm_ntsc.sym")" ] \
         || { echo "the $V world map's entries are not where the NTSC build has them"; exit 1; }
      python3 gen_wm.py "$TMP/wm.bin" "$TMP/wm.sym" $V >> wm_code.h
   else
      python3 gen_wm.py "$TMP/wm.bin" "$TMP/wm.sym" > wm_code.h
      cp "$TMP/wm.sym" "$TMP/wm_ntsc.sym"
   fi
done
# Graphics Enhancements' part (wm_gfx.S, wm_gfx.c), the same four times
for V in ntsc pal int jp; do
   X=; [ $V = pal ] && X=-DFF_PAL; [ $V = int ] && X=-DFF_INT; [ $V = jp ] && X=-DFF_JP
   $CC $FLAGS $X -c wm_gfx.S -o "$TMP/wm_gfx_s.o"
   $CC $FLAGS $X -c wm_gfx.c -o "$TMP/wm_gfx.o"
   $LD -EL -T wm_gfx.ld "$TMP/wm_gfx_s.o" "$TMP/wm_gfx.o" -o "$TMP/wm_gfx.elf"
   $OBJCOPY -O binary -j .text "$TMP/wm_gfx.elf" "$TMP/wm_gfx.bin"
   $NM "$TMP/wm_gfx.elf" > "$TMP/wm_gfx.sym"
   if [ $V != ntsc ]; then
      python3 gen_gfx.py "$TMP/wm_gfx.bin" "$TMP/wm_gfx.sym" $V >> wm_gfx_code.h
   else
      python3 gen_gfx.py "$TMP/wm_gfx.bin" "$TMP/wm_gfx.sym" > wm_gfx_code.h
   fi
done
rm -rf "$TMP"
