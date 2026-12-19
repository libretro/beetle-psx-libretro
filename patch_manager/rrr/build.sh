#!/bin/sh
# Rebuilds each version's headers of words the core writes into Ridge
# Racer Revolution's memory: rrr_fps.c and rrr_stubs.S (FPS Unlock),
# rrr_gal.c (the game played while it loads), rrr_gfx.c with its stubs
# (Graphics Enhancements) and Ridge Racer's ../rr/rr_ws.c (Widescreen).
# One source for every version: rrr_<serial>.h has the version's
# addresses, included first by the C, the assembly and the linker
# scripts. Needs a mipsel-linux-gnu GCC and binutils (Debian:
# gcc-mipsel-linux-gnu) and python3. The headers are kept in the tree:
# the core's own build needs none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
CPP="$CC -E -P -undef -x c"
TMP=${TMPDIR:-/tmp}/rrr_build.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -Os -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

# serial, the prefix of its names in the headers ("" for SLUS-00214,
# whose names are the ones the tree had before the others), and its
# headers' prefix
build() {
   V=$1
   H=rrr_$V.h
   export RRR_MACRO=RRR_$2 RRR_ARRAY=rrr_$(echo "$2" | tr 'A-Z' 'a-z')
   OUT=rrr_$3
   F="$FLAGS -include $H"
   T=$TMP/$V
   mkdir -p "$T"
   RRR_FPS_STATE=$(sed -n 's/^#define RRA_FPS_STATE *//p' $H)
   export RRR_FPS_STATE
   for l in rrr_fps rrr_gal rrr_gfx; do
      $CPP -include $H $l.ld > "$T/$l.ld"
   done
   $CC $F -c rrr_fps.c -o "$T/rr_fps.o"
   $CC $F -c rrr_stubs.S -o "$T/rrr_stubs.o"
   $LD -EL -T "$T/rrr_fps.ld" "$T/rrr_stubs.o" "$T/rr_fps.o" -o "$T/rr_fps.elf"
   $OBJCOPY -O binary -j .text "$T/rr_fps.elf" "$T/rr_fps.bin"
   $NM "$T/rr_fps.elf" > "$T/rr_fps.sym"
   python3 gen.py "$T/rr_fps.bin" "$T/rr_fps.sym" > ${OUT}fps_code.h
   # Galaxian: code of its own in patch memory, beside the code above,
   # whose state it reads
   $CC $F -c rrr_gal.c -o "$T/rrr_gal.o"
   $LD -EL -T "$T/rrr_gal.ld" "$T/rrr_gal.o" -o "$T/rrr_gal.elf"
   $OBJCOPY -O binary -j .text "$T/rrr_gal.elf" "$T/rrr_gal.bin"
   $NM "$T/rrr_gal.elf" > "$T/rrr_gal.sym"
   grep -E " rr$" "$T/rr_fps.sym" >> "$T/rrr_gal.sym"
   python3 gen_gal.py "$T/rrr_gal.bin" "$T/rrr_gal.sym" > ${OUT}gal_code.h
   # the course drawn twice as far: code of its own in patch memory
   $CC $F -c rrr_gfx.c -o "$T/rrr_gfx.o"
   $CC $F -c rrr_gfx_stubs.S -o "$T/rrr_gfx_stubs.o"
   $CC $F -c rrr_gfx_cull.S -o "$T/rrr_gfx_cull.o"
   $LD -EL -T "$T/rrr_gfx.ld" "$T/rrr_gfx_stubs.o" "$T/rrr_gfx.o" "$T/rrr_gfx_cull.o" -o "$T/rrr_gfx.elf"
   $OBJCOPY -O binary -j .text "$T/rrr_gfx.elf" "$T/rrr_gfx.bin"
   $NM "$T/rrr_gfx.elf" > "$T/rrr_gfx.sym"
   python3 gen_gfx.py "$T/rrr_gfx.bin" "$T/rrr_gfx.sym" > ${OUT}gfx_code.h
   # the game's files read from the disc image, in place of the first
   # word of each of the two routines it loads with: only for a version
   # whose header has their addresses
   if grep -q '^#define RRRA_CDREAD ' $H; then
      $CPP -include $H rrr_fio.ld > "$T/rrr_fio.ld"
      $CC $F -c rrr_fio.c -o "$T/rrr_fio.o"
      $CC $F -c rrr_fio_stubs.S -o "$T/rrr_fio_stubs.o"
      $LD -EL -T "$T/rrr_fio.ld" "$T/rrr_fio_stubs.o" "$T/rrr_fio.o" \
         -o "$T/rrr_fio.elf"
      $OBJCOPY -O binary -j .text "$T/rrr_fio.elf" "$T/rrr_fio.bin"
      $NM "$T/rrr_fio.elf" > "$T/rrr_fio.sym"
      python3 gen_fio.py "$T/rrr_fio.bin" "$T/rrr_fio.sym" > ${OUT}fio_code.h
   fi
   # the same for the boot file's load of the game's executable, for a
   # version whose header has the boot file's two calls
   if grep -q '^#define RRRA_BOOT_CDREAD ' $H; then
      $CPP -DRRR_FIO_BOOT -include $H rrr_fio.ld > "$T/rrr_boot.ld"
      $CC $F -DRRR_FIO_BOOT -c rrr_fio.c -o "$T/rrr_boot.o"
      $CC $F -DRRR_FIO_BOOT -c rrr_fio_stubs.S -o "$T/rrr_boot_stubs.o"
      $LD -EL -T "$T/rrr_boot.ld" "$T/rrr_boot_stubs.o" "$T/rrr_boot.o" \
         -o "$T/rrr_boot.elf"
      $OBJCOPY -O binary -j .text "$T/rrr_boot.elf" "$T/rrr_boot.bin"
      $NM "$T/rrr_boot.elf" > "$T/rrr_boot.sym"
      python3 gen_fio.py "$T/rrr_boot.bin" "$T/rrr_boot.sym" boot \
         > ${OUT}boot_code.h
   fi
   # the game played while it loads left out: a few words in patch memory
   # in place of its frames, for a version whose header has them
   if grep -q '^#define RRRA_GAL_FRAME ' $H; then
      $CPP -include $H rrr_skip.ld > "$T/rrr_skip.ld"
      $CC $F -c rrr_skip.S -o "$T/rrr_skip.o"
      $LD -EL -T "$T/rrr_skip.ld" "$T/rrr_skip.o" -o "$T/rrr_skip.elf"
      $OBJCOPY -O binary -j .text "$T/rrr_skip.elf" "$T/rrr_skip.bin"
      $NM "$T/rrr_skip.elf" > "$T/rrr_skip.sym"
      python3 gen_skip.py "$T/rrr_skip.bin" "$T/rrr_skip.sym" > ${OUT}skip_code.h
   fi
   # Widescreen: Ridge Racer's code (../rr/rr_ws.c), built for this
   # version's addresses and its RRA_WS_*
   $CC $F -c ../rr/rr_ws.c -o "$T/rr_ws.o"
   $CC $F -c ../rr/rr_ws_stubs.S -o "$T/rr_ws_stubs.o"
   $LD -EL -T ../rr/rr_ws.ld "$T/rr_ws_stubs.o" "$T/rr_ws.o" -o "$T/rr_ws.elf"
   $OBJCOPY -O binary -j .text "$T/rr_ws.elf" "$T/rr_ws.bin"
   $NM "$T/rr_ws.elf" > "$T/rr_ws.sym"
   RR_MACRO=$RRR_MACRO RR_ARRAY=$RRR_ARRAY python3 ../rr/gen_ws.py \
      "$T/rr_ws.bin" "$T/rr_ws.sym" > ${OUT}ws_code.h
}

build slus00214 "" ""
build sces00242 PAL_ sces00242_
build slps00150 JP_ slps00150_
build slps00150r1 JP1_ slps00150r1_
