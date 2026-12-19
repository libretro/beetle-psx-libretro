#!/bin/sh
# Rebuilds the headers of words the core writes into Ridge Racer's memory,
# for each version: rr_fps.c and rr_stubs.S (FPS Unlock), rr_gal.c (the
# game played while it loads), rr_gfx.c with its stubs (Graphics
# Enhancements) and rr_ws.c with its stubs (Widescreen). One source for
# every version: rr_<serial>.h has the game's addresses of each, included
# first by the C, the assembly and the linker scripts. Needs a
# mipsel-linux-gnu GCC and binutils (Debian: gcc-mipsel-linux-gnu) and
# python3. The headers are kept in the tree: the core's own build needs
# none of this.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
LD=${MIPS_LD:-mipsel-linux-gnu-ld}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
NM=${MIPS_NM:-mipsel-linux-gnu-nm}
CPP="$CC -E -P -undef -x c"
TMP=${TMPDIR:-/tmp}/rr_build.$$
FLAGS="-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division -ffreestanding -nostdlib -fno-builtin -fno-asynchronous-unwind-tables -O2 -std=c89 -pedantic -Wall -Wextra -Werror"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

# serial, the prefix of its names in the headers ("" for the first, whose
# names are the ones the tree had before the others), its headers' prefix,
# and the parts it has: fps, gal (the game played while it loads), gfx
has() { case " $PARTS " in *" $1 "*) return 0 ;; esac; return 1; }

build() {
   V=$1
   H=rr_$V.h
   export RR_MACRO=RR_$2 RR_ARRAY=rr_$(echo "$2" | tr 'A-Z' 'a-z')
   OUT=rr_$3
   PARTS=${4:-fps gal gfx}
   F="$FLAGS -include $H"
   T=$TMP/$V
   mkdir -p "$T"
   RR_FPS_STATE=$(sed -n 's/^#define RRA_FPS_STATE *//p' $H)
   export RR_FPS_STATE
   if has fps; then
   for l in rr_fps rr_gal rr_gfx; do
      $CPP -include $H $l.ld > "$T/$l.ld"
   done
   $CC $F -c rr_fps.c -o "$T/rr_fps.o"
   $CC $F -c rr_stubs.S -o "$T/rr_stubs.o"
   $LD -EL -T "$T/rr_fps.ld" "$T/rr_stubs.o" "$T/rr_fps.o" -o "$T/rr_fps.elf"
   $OBJCOPY -O binary -j .text "$T/rr_fps.elf" "$T/rr_fps.bin"
   $NM "$T/rr_fps.elf" > "$T/rr_fps.sym"
   python3 gen.py "$T/rr_fps.bin" "$T/rr_fps.sym" > ${OUT}fps_code.h
   fi
   if has gal; then
   # the game played while it loads: code of its own in patch memory,
   # beside the code above, whose state it reads
   $CC $F -c rr_gal.c -o "$T/rr_gal.o"
   $LD -EL -T "$T/rr_gal.ld" "$T/rr_gal.o" -o "$T/rr_gal.elf"
   $OBJCOPY -O binary -j .text "$T/rr_gal.elf" "$T/rr_gal.bin"
   $NM "$T/rr_gal.elf" > "$T/rr_gal.sym"
   grep -E " (rr|rr_gal)$" "$T/rr_fps.sym" >> "$T/rr_gal.sym"
   python3 gen_gal.py "$T/rr_gal.bin" "$T/rr_gal.sym" > ${OUT}gal_code.h
   fi
   if has fio; then
   # the game's files read from the disc image: code of its own in patch
   # memory, in place of the one routine it loads a file with
   $CPP -include $H rr_fio.ld > "$T/rr_fio.ld"
   $CC $F -c rr_fio.c -o "$T/rr_fio.o"
   $CC $F -c rr_fio_stubs.S -o "$T/rr_fio_stubs.o"
   $LD -EL -T "$T/rr_fio.ld" "$T/rr_fio_stubs.o" "$T/rr_fio.o" -o "$T/rr_fio.elf"
   $OBJCOPY -O binary -j .text "$T/rr_fio.elf" "$T/rr_fio.bin"
   $NM "$T/rr_fio.elf" > "$T/rr_fio.sym"
   python3 gen_fio.py "$T/rr_fio.bin" "$T/rr_fio.sym" > ${OUT}fio_code.h
   # the game played while it loads left out: a few words in patch memory
   # in place of its frames, on a disc that has that game
   if grep -q '^#define RRA_GAL_FRAME ' $H; then
   $CPP -include $H rr_skip.ld > "$T/rr_skip.ld"
   $CC $F -c rr_skip.S -o "$T/rr_skip.o"
   $LD -EL -T "$T/rr_skip.ld" "$T/rr_skip.o" -o "$T/rr_skip.elf"
   $OBJCOPY -O binary -j .text "$T/rr_skip.elf" "$T/rr_skip.bin"
   $NM "$T/rr_skip.elf" > "$T/rr_skip.sym"
   python3 gen_skip.py "$T/rr_skip.bin" "$T/rr_skip.sym" > ${OUT}skip_code.h
   fi
   fi
   if has fiosites; then
   # the game's files read from the disc image by a game that calls
   # CdRead from many places (RR60): an entry of its own for each call
   $CPP -include $H rr_fio.ld > "$T/rr_fio.ld"
   $CC $F -c rr_fio.c -o "$T/rr_fio.o"
   $CC $F -c rr_fio_sites.S -o "$T/rr_fio_sites.o"
   $LD -EL -T "$T/rr_fio.ld" "$T/rr_fio_sites.o" "$T/rr_fio.o" -o "$T/rr_fio.elf"
   $OBJCOPY -O binary -j .text "$T/rr_fio.elf" "$T/rr_fio.bin"
   $NM "$T/rr_fio.elf" > "$T/rr_fio.sym"
   python3 gen_fio.py "$T/rr_fio.bin" "$T/rr_fio.sym" > ${OUT}fio_code.h
   fi
   if has gfx; then
   # the course drawn twice as far: code of its own in patch memory
   $CC $F -c rr_gfx.c -o "$T/rr_gfx.o"
   $CC $F -c rr_gfx_stubs.S -o "$T/rr_gfx_stubs.o"
   $CC $F -c rr_gfx_cull.S -o "$T/rr_gfx_cull.o"
   $LD -EL -T "$T/rr_gfx.ld" "$T/rr_gfx_stubs.o" "$T/rr_gfx.o" "$T/rr_gfx_cull.o" -o "$T/rr_gfx.elf"
   $OBJCOPY -O binary -j .text "$T/rr_gfx.elf" "$T/rr_gfx.bin"
   $NM "$T/rr_gfx.elf" > "$T/rr_gfx.sym"
   python3 gen_gfx.py "$T/rr_gfx.bin" "$T/rr_gfx.sym" > ${OUT}gfx_code.h
   fi
   if has ws; then
   # Widescreen: code of its own in patch memory, at DrawOTag's call of
   # the GPU's driver and the game's clearing of a frame's table
   $CC $F -c rr_ws.c -o "$T/rr_ws.o"
   $CC $F -c rr_ws_stubs.S -o "$T/rr_ws_stubs.o"
   $LD -EL -T rr_ws.ld "$T/rr_ws_stubs.o" "$T/rr_ws.o" -o "$T/rr_ws.elf"
   $OBJCOPY -O binary -j .text "$T/rr_ws.elf" "$T/rr_ws.bin"
   $NM "$T/rr_ws.elf" > "$T/rr_ws.sym"
   python3 gen_ws.py "$T/rr_ws.bin" "$T/rr_ws.sym" > ${OUT}ws_code.h
   fi
}

build scus94300 "" "" "fps gal gfx fio ws"
build sces00001 PAL_ sces00001_ "fps gal gfx fio ws"
build slps00001 JP_ slps00001_ "fps gal gfx fio ws"
build slus90049 BONUS_ slus90049_ "fps gfx fio ws"
build slus90049_rr60 BONUS60_ slus90049_rr60_ "fiosites"
