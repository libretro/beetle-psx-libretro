#!/bin/sh
# Rebuilds ff_fps_code.h, the words of ff_fps.S the core
# writes into its patch memory. Needs a mipsel-linux-gnu GCC and binutils
# (Debian: gcc-mipsel-linux-gnu) and python3. The header is kept in the
# tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/ff_fps.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -ffunction-sections -fdata-sections -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
# once for an NTSC-U disc, once for a PAL one (FF_PAL), once for the
# International release (FF_INT) and once for the original Japanese one
# (FF_JP), ff_addr.h, the same layout
for V in ntsc pal int jp; do
   X=; [ $V = pal ] && X=-DFF_PAL; [ $V = int ] && X=-DFF_INT; [ $V = jp ] && X=-DFF_JP
   $CC $FLAGS $FF_BUILD_FLAGS $X -c ff_fps.S -o "$TMP/ff_fps.o"
   # FF_BUILD_FLAGS=-DFF_PIC_EMULATE: the builder's test bench (ff_build.c)
   $CC $FLAGS $FF_BUILD_FLAGS $X -c ff_build.c -o "$TMP/ff_build.o"
   $CC $FLAGS $FF_BUILD_FLAGS $X -c ff_real.c -o "$TMP/ff_real.o"
   $CC $FLAGS $FF_BUILD_FLAGS $X -c ff_blank.c -o "$TMP/ff_blank.o"
   $LD -EL -T ff_fps.ld "$TMP/ff_fps.o" "$TMP/ff_build.o" "$TMP/ff_real.o" \
      "$TMP/ff_blank.o" -o "$TMP/ff_fps.elf"
   $OBJCOPY -O binary -j .text "$TMP/ff_fps.elf" "$TMP/ff_fps.bin"
   $NM "$TMP/ff_fps.elf" > "$TMP/ff_fps.sym"
   if [ $V != ntsc ]; then
      # the core names the code by its state and its entries, which the
      # two builds must have in the same places
      E=' (ff|ff_entry_[a-z0-9_]*)$'
      [ "$(grep -E "$E" "$TMP/ff_fps.sym")" = "$(grep -E "$E" "$TMP/ff_fps_ntsc.sym")" ] \
         || { echo "the $V build's entries are not where the NTSC build has them"; exit 1; }
      python3 gen.py "$TMP/ff_fps.bin" "$TMP/ff_fps.sym" $V >> ff_fps_code.h
   else
      python3 gen.py "$TMP/ff_fps.bin" "$TMP/ff_fps.sym" > ff_fps_code.h
      cp "$TMP/ff_fps.sym" "$TMP/ff_fps_ntsc.sym"
   fi
done
rm -rf "$TMP"
# The battle's part (bt_fps.S, bt_build.c) -> bt_fps_code.h, the code of a
# group of the battle module's words
TMP=${TMPDIR:-/tmp}/bt_fps.$$
mkdir -p "$TMP"
# once for an NTSC-U disc, once for a PAL one (FF_PAL) and once for the
# International release (FF_INT), ff_addr.h
for V in ntsc pal int jp; do
   X=; [ $V = pal ] && X=-DFF_PAL; [ $V = int ] && X=-DFF_INT; [ $V = jp ] && X=-DFF_JP
   $CC $FLAGS $X -c bt_fps.S -o "$TMP/bt_fps.o"
   $CC $FLAGS $X $BT_BUILD_FLAGS -c bt_build.c -o "$TMP/bt_build.o"
   $LD -EL -T bt_fps.ld "$TMP/bt_fps.o" "$TMP/bt_build.o" -o "$TMP/bt_fps.elf"
   $OBJCOPY -O binary -j .text "$TMP/bt_fps.elf" "$TMP/bt_fps.bin"
   $NM "$TMP/bt_fps.elf" > "$TMP/bt_fps.sym"
   if [ $V != ntsc ]; then
      E=' (bt|bt_entry_[a-z0-9_]*)$'
      [ "$(grep -E "$E" "$TMP/bt_fps.sym")" = "$(grep -E "$E" "$TMP/bt_fps_ntsc.sym")" ] \
         || { echo "the $V battle's entries are not where the NTSC build has them"; exit 1; }
      python3 gen_bt.py "$TMP/bt_fps.bin" "$TMP/bt_fps.sym" $V >> bt_fps_code.h
   else
      python3 gen_bt.py "$TMP/bt_fps.bin" "$TMP/bt_fps.sym" > bt_fps_code.h
      cp "$TMP/bt_fps.sym" "$TMP/bt_fps_ntsc.sym"
   fi
done
rm -rf "$TMP"
# Expansion RAM Enhancements (ff_xram.c, ff_xram_stubs.S) -> ff_xram_code.h,
# once for an NTSC-U disc, once for a PAL one and once for each Japanese
# release, whose kernels have the read and the unpack elsewhere
TMP=${TMPDIR:-/tmp}/ff_xram.$$
mkdir -p "$TMP"
for V in ntsc pal jp int; do
   case $V in
      pal) X=-DFF_XRAM_PAL ;;
      jp)  X=-DFF_XRAM_JP ;;
      int) X=-DFF_XRAM_INT ;;
      *)   X= ;;
   esac
   # for size: the code has 4 KiB (ff_xram.ld) and runs a few times a load
   $CC $FLAGS -Os $X -c ff_xram.c -o "$TMP/ff_xram.o"
   $CC $FLAGS $X -c ff_xram_stubs.S -o "$TMP/ff_xram_stubs.o"
   $LD -EL -T ff_xram.ld "$TMP/ff_xram_stubs.o" "$TMP/ff_xram.o" \
      -o "$TMP/ff_xram.elf"
   $OBJCOPY -O binary -j .text "$TMP/ff_xram.elf" "$TMP/ff_xram.bin"
   $NM "$TMP/ff_xram.elf" > "$TMP/ff_xram.sym"
   if [ $V = ntsc ]; then
      python3 gen_xram.py "$TMP/ff_xram.bin" "$TMP/ff_xram.sym" \
         > ff_xram_code.h
      cp "$TMP/ff_xram.sym" "$TMP/ff_xram_ntsc.sym"
   else
      python3 gen_xram.py "$TMP/ff_xram.bin" "$TMP/ff_xram.sym" $V \
         "$TMP/ff_xram_ntsc.sym" >> ff_xram_code.h
   fi
done
rm -rf "$TMP"
