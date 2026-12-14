#!/bin/sh
# Rebuilds wm_code.h, the words of wm_fps.S and wm_build.c the core writes
# into its patch memory for the world map. Needs a mipsel-linux-gnu GCC and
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
$CC $FLAGS $WM_BUILD_FLAGS -c wm_fps.S -o "$TMP/wm_fps.o"
$CC $FLAGS $WM_BUILD_FLAGS -c wm_build.c -o "$TMP/wm_build.o"
$LD -EL -T wm.ld "$TMP/wm_fps.o" "$TMP/wm_build.o" -o "$TMP/wm.elf"
$OBJCOPY -O binary -j .text "$TMP/wm.elf" "$TMP/wm.bin"
$NM "$TMP/wm.elf" > "$TMP/wm.sym"
python3 gen_wm.py "$TMP/wm.bin" "$TMP/wm.sym" > wm_code.h
rm -rf "$TMP"
