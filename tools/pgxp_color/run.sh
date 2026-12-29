#!/bin/sh
# Builds and runs the PGXP checks (oracle, transport, range, gte_projection,
# state, plain)
# and the game database checks, then again under AddressSanitizer + UBSan
# (skipped where the toolchain lacks them).
# CC=x86_64-w64-mingw32-gcc RUN=wine runs them as a Windows build.
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
TESTS="tools/pgxp_color/oracle tools/pgxp_color/transport
       tools/pgxp_color/range tools/pgxp_color/gte_projection
       tools/pgxp_color/state tools/pgxp_color/precision
       tools/pgxp_color/isolation tools/pgxp_color/plain
       tools/game_database/compatibility"

run_all()
{
   for t in $TESTS; do
      if [ -n "${RUN+x}" ]; then
         [ -f "$t.exe" ] && exe="$t.exe" || exe="$t"
         $RUN "$exe"
      else
         "./$t"
      fi
   done
}

clean()
{
   make -s -C tools/pgxp_color clean
   make -s -C tools/game_database clean
   rm -f tools/pgxp_color/*.exe tools/game_database/*.exe
}

clean
make -s -C tools/pgxp_color CC="$CC" all
make -s -C tools/game_database CC="$CC" all
run_all
clean

SAN="-O1 -g -fwrapv -fsanitize=address,undefined -fno-sanitize-recover=undefined"
if [ -z "${RUN+x}" ] && echo 'int main(void){return 0;}' | \
      $CC $SAN -x c -o /dev/null - 2>/dev/null; then
   make -s -C tools/pgxp_color CC="$CC" CFLAGS="$SAN" all
   make -s -C tools/game_database CC="$CC" CFLAGS="$SAN" all
   ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 run_all
   clean
fi
