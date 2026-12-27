#!/bin/sh
# Discs protected with LibCrypt, whose image has no marks of its own.
#
#   sh tools/libcrypt/run.sh             ASan + UBSan, then TSan
#   MINGW=1 sh tools/libcrypt/run.sh     also mingw-w64, under Wine if it
#                                        is there
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
LC=libretro-common
CD=mednafen/cdrom
WORK=${TMPDIR:-/tmp}/libcrypt.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

SRC="tools/libcrypt/libcrypt_test.c $CD/cdromif.c $CD/libcrypt.c
     $CD/CDUtility.c $CD/galois.c $CD/l-ec.c $CD/lec.c $CD/recover-raw.c
     $CD/edc_crc32.c $LC/rthreads/rthreads.c $LC/rthreads/retro_eventcount.c
     $LC/queues/retro_spsc.c $LC/queues/retro_waitable_spsc.c
     $LC/features/features_cpu.c $LC/time/rtime.c $LC/compat/compat_strl.c
     $LC/encodings/encoding_utf.c"
FLAGS="-O1 -g -Wall -fwrapv -DHAVE_THREADS -I$LC/include -Imednafen -I."

for san in address,undefined thread; do
   ${CC:-cc} $FLAGS -fsanitize=$san -fno-sanitize-recover=all \
      -o "$WORK/t" $SRC -lpthread
   "$WORK/t"
done

if [ -n "$MINGW" ]; then
   x86_64-w64-mingw32-gcc $FLAGS -o "$WORK/t.exe" $SRC -static
   if command -v wine > /dev/null; then
      WINEDEBUG=-all wine "$WORK/t.exe"
   fi
fi
