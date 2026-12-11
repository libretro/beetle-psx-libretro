#!/bin/sh
# CPU overclock deadline lane (see overclock_test.c): strict C89, then
# under AddressSanitizer + UBSan with no recovery.
# CC=x86_64-w64-mingw32-gcc RUN=wine runs it as a Windows build.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
SRC=tools/overclock/overclock_test.c
OUT=tools/overclock/overclock_test
WARN="-O1 -g -Wall -Wextra -Werror -Wno-unused-function -Ilibretro-common/include"
$CC -std=c89 -pedantic -Wno-long-long $WARN -o "$OUT" $SRC
if [ -n "${RUN+x}" ]; then
   [ -f "$OUT.exe" ] && EXE="$OUT.exe" || EXE="$OUT"
   $RUN "$EXE"
else
   "./$OUT"
   $CC $WARN -fsanitize=address,undefined -fno-sanitize-recover=undefined \
      -o "$OUT" $SRC
   "./$OUT"
fi
rm -f "$OUT" "$OUT.exe"
