#!/bin/sh
# Rebuilds rrr_fps_code.h, the words of rrr_fps.c and rrr_stubs.S the core
# writes into the game's memory. Needs a mipsel-linux-gnu GCC and binutils
# (Debian: gcc-mipsel-linux-gnu) and python3. The header is kept in the
# tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/rrr_fps.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -Os -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
$CC $FLAGS -c rrr_fps.c -o "$TMP/rr_fps.o"
$CC $FLAGS -c rrr_stubs.S -o "$TMP/rrr_stubs.o"
$LD -EL -T rrr_fps.ld "$TMP/rrr_stubs.o" "$TMP/rr_fps.o" -o "$TMP/rr_fps.elf"
$OBJCOPY -O binary -j .text "$TMP/rr_fps.elf" "$TMP/rr_fps.bin"
$NM "$TMP/rr_fps.elf" > "$TMP/rr_fps.sym"
python3 gen.py "$TMP/rr_fps.bin" "$TMP/rr_fps.sym" > rrr_fps_code.h
# Galaxian: code of its own in patch memory, beside the code above, whose
# state it reads
$CC $FLAGS -c rrr_gal.c -o "$TMP/rrr_gal.o"
$LD -EL -T rrr_gal.ld "$TMP/rrr_gal.o" -o "$TMP/rrr_gal.elf"
$OBJCOPY -O binary -j .text "$TMP/rrr_gal.elf" "$TMP/rrr_gal.bin"
$NM "$TMP/rrr_gal.elf" > "$TMP/rrr_gal.sym"
grep -E " rr$" "$TMP/rr_fps.sym" >> "$TMP/rrr_gal.sym"
python3 gen_gal.py "$TMP/rrr_gal.bin" "$TMP/rrr_gal.sym" > rrr_gal_code.h
rm -rf "$TMP"
# the course drawn twice as far: code of its own in patch memory
TMP=${TMPDIR:-/tmp}/rrr_gfx.$$
mkdir -p "$TMP"
$CC $FLAGS -c rrr_gfx.c -o "$TMP/rrr_gfx.o"
$CC $FLAGS -c rrr_gfx_stubs.S -o "$TMP/rrr_gfx_stubs.o"
$CC $FLAGS -c rrr_gfx_cull.S -o "$TMP/rrr_gfx_cull.o"
$LD -EL -T rrr_gfx.ld "$TMP/rrr_gfx_stubs.o" "$TMP/rrr_gfx.o" "$TMP/rrr_gfx_cull.o" -o "$TMP/rrr_gfx.elf"
$OBJCOPY -O binary -j .text "$TMP/rrr_gfx.elf" "$TMP/rrr_gfx.bin"
$NM "$TMP/rrr_gfx.elf" > "$TMP/rrr_gfx.sym"
python3 gen_gfx.py "$TMP/rrr_gfx.bin" "$TMP/rrr_gfx.sym" > rrr_gfx_code.h
rm -rf "$TMP"
