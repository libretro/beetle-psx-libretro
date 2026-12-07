#!/bin/sh
# Rebuilds rr_fps_code.h, the words of rr_fps.c and rr_stubs.S the core
# writes into the game's memory. Needs a mipsel-linux-gnu GCC and binutils
# (Debian: gcc-mipsel-linux-gnu) and python3. The header is kept in the
# tree: the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
TMP=${TMPDIR:-/tmp}/rr_fps.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
$CC $FLAGS -c rr_fps.c -o "$TMP/rr_fps.o"
$CC $FLAGS -c rr_stubs.S -o "$TMP/rr_stubs.o"
$LD -EL -T rr_fps.ld "$TMP/rr_stubs.o" "$TMP/rr_fps.o" -o "$TMP/rr_fps.elf"
$OBJCOPY -O binary -j .text "$TMP/rr_fps.elf" "$TMP/rr_fps.bin"
$NM "$TMP/rr_fps.elf" > "$TMP/rr_fps.sym"
python3 gen.py "$TMP/rr_fps.bin" "$TMP/rr_fps.sym" > rr_fps_code.h
# the game played while it loads: code of its own in patch memory, beside
# the code above, whose state it reads
$CC $FLAGS -c rr_gal.c -o "$TMP/rr_gal.o"
$LD -EL -T rr_gal.ld "$TMP/rr_gal.o" -o "$TMP/rr_gal.elf"
$OBJCOPY -O binary -j .text "$TMP/rr_gal.elf" "$TMP/rr_gal.bin"
$NM "$TMP/rr_gal.elf" > "$TMP/rr_gal.sym"
grep -E " (rr|rr_gal)$" "$TMP/rr_fps.sym" >> "$TMP/rr_gal.sym"
python3 gen_gal.py "$TMP/rr_gal.bin" "$TMP/rr_gal.sym" > rr_gal_code.h
# the course drawn twice as far: code of its own in patch memory
$CC $FLAGS -c rr_gfx.c -o "$TMP/rr_gfx.o"
$CC $FLAGS -c rr_gfx_stubs.S -o "$TMP/rr_gfx_stubs.o"
$CC $FLAGS -c rr_gfx_cull.S -o "$TMP/rr_gfx_cull.o"
$LD -EL -T rr_gfx.ld "$TMP/rr_gfx_stubs.o" "$TMP/rr_gfx.o" "$TMP/rr_gfx_cull.o" -o "$TMP/rr_gfx.elf"
$OBJCOPY -O binary -j .text "$TMP/rr_gfx.elf" "$TMP/rr_gfx.bin"
$NM "$TMP/rr_gfx.elf" > "$TMP/rr_gfx.sym"
python3 gen_gfx.py "$TMP/rr_gfx.bin" "$TMP/rr_gfx.sym" > rr_gfx_code.h
rm -rf "$TMP"
