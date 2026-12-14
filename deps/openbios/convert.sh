#!/usr/bin/env sh
# Writes openbios.bin.h from openbios.bin: the image as one zstd frame
# (tools/openbios/pack.c), which libretro.c decodes into the BIOS ROM.
#   sh deps/openbios/convert.sh [openbios.bin.h]
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$DIR/../.."
OUT="${1:-$DIR/openbios.bin.h}"
TOOL="$(mktemp -d)/pack"
${CC:-cc} -std=c89 -pedantic -Wall -Wno-long-long -Werror -O2 \
   -I"$ROOT/libretro-common/include" -o "$TOOL" "$ROOT/tools/openbios/pack.c" \
   "$ROOT/libretro-common/encodings/encoding_rzstd.c" \
   "$ROOT/libretro-common/encodings/encoding_xxh64.c"
"$TOOL" "$DIR/openbios.bin" "$OUT"
rm -rf "$(dirname "$TOOL")"
