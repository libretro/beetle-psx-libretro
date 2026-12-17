#!/bin/sh
# Wall-clock lane: the core's own sources read no wall clock. Emulation
# runs on the console's time; a wait that must be bounded is bounded by
# its sleeps (a timeout on each, and a count of them), not by a clock.
# libretro-common and deps/ are vendored and not checked here.
#
# usage: tools/wall_clock/run.sh
set -e
cd "$(dirname "$0")/../.."

PATTERN='cpu_features_get_time_usec|gettimeofday|clock_gettime|QueryPerformanceCounter|GetTickCount|timeGetTime|mach_absolute_time|retro_get_time_usec'

FOUND="$(find . \( -path ./libretro-common -o -path ./deps -o -path ./.git \
      -o -path ./tools \) -prune -o \
      \( -name '*.c' -o -name '*.h' -o -name '*.cpp' -o -name '*.hpp' \) \
      -type f -print \
   | xargs grep -nE "$PATTERN" 2>/dev/null || true)"

if [ -n "$FOUND" ]; then
   echo "$FOUND" | head -20
   echo "[wall_clock] the core reads a wall clock: FAIL"
   exit 1
fi
echo "[wall_clock] no wall-clock reads in the core's sources: OK"
