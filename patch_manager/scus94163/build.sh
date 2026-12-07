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
$CC $FLAGS $FF_BUILD_FLAGS -c ff_fps.S -o "$TMP/ff_fps.o"
# FF_BUILD_FLAGS=-DFF_PIC_EMULATE: the builder's test bench (ff_build.c)
$CC $FLAGS $FF_BUILD_FLAGS -c ff_build.c -o "$TMP/ff_build.o"
$LD -EL -T ff_fps.ld "$TMP/ff_fps.o" "$TMP/ff_build.o" -o "$TMP/ff_fps.elf"
$OBJCOPY -O binary -j .text "$TMP/ff_fps.elf" "$TMP/ff_fps.bin"
$NM "$TMP/ff_fps.elf" > "$TMP/ff_fps.sym"
python3 gen.py "$TMP/ff_fps.bin" "$TMP/ff_fps.sym" > ff_fps_code.h
rm -rf "$TMP"
