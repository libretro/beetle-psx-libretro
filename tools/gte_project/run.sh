#!/bin/sh
# The GTE's projection of a vertex and of three at once against the same
# vertex by vertex (see gte_project_test.c), with the sanitizers and as the
# core is built. Needs no core.
#
# usage: tools/gte_project/run.sh [seed] [commands]
#   BENCH=1 shows the time of a command either way as well
set -e
cd "$(dirname "$0")/../.."
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
INC="-Ilibretro-common/include -I. -Imednafen"

$CC -std=gnu99 -Wall -O1 -g -fsanitize=address,undefined \
   -fno-sanitize-recover=all -fno-sanitize=shift,signed-integer-overflow \
   $INC -o "$WORK/checked" tools/gte_project/gte_project_test.c -lm
$CC -std=gnu99 -Wall -O2 $INC -o "$WORK/fast" \
   tools/gte_project/gte_project_test.c -lm
"$WORK/checked" "${1:-1}" 1000000
"$WORK/fast" "${1:-1}" "${2:-20000000}" ${BENCH:+bench}
