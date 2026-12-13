#!/bin/sh
# Builds and runs coherence_test and blocks_test as strict C89, then under
# AddressSanitizer + UBSan (skipped where the toolchain lacks them).
# CC=x86_64-w64-mingw32-gcc RUN=wine runs it as a Windows build.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
FLAGS="-std=c89 -pedantic -Wno-long-long -Wno-variadic-macros -O2 -g -Wall -Wno-unused-function -Werror -I. -Ilibretro-common/include"
for t in coherence_test blocks_test; do
   SRC=tools/rhi_coherence/$t.c
   OUT=tools/rhi_coherence/$t
   $CC $FLAGS -o "$OUT" $SRC
   if [ -n "${RUN+x}" ]; then
      [ -f "$OUT.exe" ] && EXE="$OUT.exe" || EXE="$OUT"
      $RUN "$EXE"
   else
      "./$OUT"
   fi
   if [ -z "${RUN+x}" ] && $CC $FLAGS -fsanitize=address,undefined \
         -fno-sanitize-recover=undefined -o "${OUT}_asan" $SRC 2>/dev/null; then
      ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 "./${OUT}_asan"
   fi
   rm -f "$OUT" "$OUT.exe" "${OUT}_asan" "${OUT}_asan.exe"
done
