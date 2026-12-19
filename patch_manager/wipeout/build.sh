#!/bin/sh
# Rebuilds the *_code.h headers, the words the core writes into the
# game's memory: wo_fps.c with wo_stubs.S, wo_xram.c with
# wo_xram_stubs.S, wo_gfx.c with wo_gfx_stubs.S, and Ridge Racer's
# ../rr/rr_ws.c with wo_ws.h (Widescreen). Needs a mipsel-linux-gnu GCC
# and binutils (Debian: gcc-mipsel-linux-gnu) and python3. The headers
# are kept in the tree: the core's own build needs none of this.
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
# Widescreen: Ridge Racer's code (../rr/rr_ws.c), Wipeout's addresses
TMP=${TMPDIR:-/tmp}/wo_ws.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -std=c89 -pedantic -Wall -Wextra -Werror -include wo_ws.h"
mkdir -p "$TMP"
$CC $FLAGS -c ../rr/rr_ws.c -o "$TMP/rr_ws.o"
$CC $FLAGS -c ../rr/rr_ws_stubs.S -o "$TMP/rr_ws_stubs.o"
$LD -EL -T ../rr/rr_ws.ld "$TMP/rr_ws_stubs.o" "$TMP/rr_ws.o" -o "$TMP/rr_ws.elf"
$OBJCOPY -O binary -j .text "$TMP/rr_ws.elf" "$TMP/rr_ws.bin"
$NM "$TMP/rr_ws.elf" > "$TMP/rr_ws.sym"
RR_MACRO=WO_ RR_ARRAY=wo_ python3 ../rr/gen_ws.py "$TMP/rr_ws.bin" "$TMP/rr_ws.sym" > wo_ws_code.h
rm -rf "$TMP"
