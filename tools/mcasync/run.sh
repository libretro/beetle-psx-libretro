#!/bin/sh
# Builds and runs mc_async_test under ThreadSanitizer, then under
# AddressSanitizer + UBSan with leak detection.
# CC=x86_64-w64-mingw32-gcc RUN=wine runs it once as a Windows build.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
SRC="tools/mcasync/mc_async_test.c mc_async.c \
     libretro-common/rthreads/rthreads.c \
     libretro-common/rthreads/retro_eventcount.c \
     libretro-common/features/features_cpu.c \
     libretro-common/time/rtime.c"
FLAGS="-std=gnu11 -O1 -g -Wall -DMC_ASYNC_TEST -DHAVE_THREADS -D__LIBRETRO__ -Ilibretro-common/include"
OUT=tools/mcasync/mc_async_test
if [ -n "${RUN+x}" ]; then
   $CC $FLAGS -o "$OUT.exe" $SRC -lpthread -Wl,--wrap=malloc
   $RUN "$OUT.exe" "${1:-20000}"
   rm -f "$OUT.exe"
   exit 0
fi
$CC $FLAGS -fsanitize=thread -o ${OUT}_tsan $SRC -lpthread -Wl,--wrap=malloc
TSAN_OPTIONS=halt_on_error=1 ${OUT}_tsan "${1:-20000}"
$CC $FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined -o ${OUT}_asan $SRC -lpthread -Wl,--wrap=malloc
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 ${OUT}_asan "${1:-20000}"
rm -f ${OUT}_tsan ${OUT}_asan
