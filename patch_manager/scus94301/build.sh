#!/bin/sh
# Rebuilds wo_fps_code.h and wo_xram_code.h, the words of wo_fps.c with
# wo_stubs.S and of wo_xram.c with wo_xram_stubs.S the core writes into
# the game's memory. Needs a mipsel-linux-gnu GCC and binutils
# (Debian: gcc-mipsel-linux-gnu) and python3. The header is kept in the
# tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/wo_fps.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
$CC $FLAGS -c wo_fps.c -o "$TMP/wo_fps.o"
$CC $FLAGS -c wo_stubs.S -o "$TMP/wo_stubs.o"
$LD -EL -T wo_fps.ld "$TMP/wo_stubs.o" "$TMP/wo_fps.o" -o "$TMP/wo_fps.elf"
$OBJCOPY -O binary -j .text "$TMP/wo_fps.elf" "$TMP/wo_fps.bin"
$OBJCOPY -O binary -j .ext2 "$TMP/wo_fps.elf" "$TMP/wo_fps2.bin"
$NM "$TMP/wo_fps.elf" > "$TMP/wo_fps.sym"
python3 gen.py "$TMP/wo_fps.bin" "$TMP/wo_fps.sym" "$TMP/wo_fps2.bin" > wo_fps_code.h
$CC $FLAGS -c wo_xram.c -o "$TMP/wo_xram.o"
$CC $FLAGS -c wo_xram_stubs.S -o "$TMP/wo_xram_stubs.o"
$LD -EL -T wo_xram.ld "$TMP/wo_xram_stubs.o" "$TMP/wo_xram.o" -o "$TMP/wo_xram.elf"
$OBJCOPY -O binary -j .text "$TMP/wo_xram.elf" "$TMP/wo_xram.bin"
$NM "$TMP/wo_xram.elf" > "$TMP/wo_xram.sym"
python3 gen_xram.py "$TMP/wo_xram.bin" "$TMP/wo_xram.sym" > wo_xram_code.h
rm -rf "$TMP"
# Graphics Enhancements: code of its own in patch memory
TMP=${TMPDIR:-/tmp}/wo_gfx.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -Os -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
$CC $FLAGS -c wo_gfx.c -o "$TMP/wo_gfx.o"
$CC $FLAGS -c wo_gfx_stubs.S -o "$TMP/wo_gfx_stubs.o"
$LD -EL -T wo_gfx.ld "$TMP/wo_gfx_stubs.o" "$TMP/wo_gfx.o" -o "$TMP/wo_gfx.elf"
$OBJCOPY -O binary -j .text "$TMP/wo_gfx.elf" "$TMP/wo_gfx.bin"
$NM "$TMP/wo_gfx.elf" > "$TMP/wo_gfx.sym"
python3 gen_gfx.py "$TMP/wo_gfx.bin" "$TMP/wo_gfx.sym" > wo_gfx_code.h
rm -rf "$TMP"
