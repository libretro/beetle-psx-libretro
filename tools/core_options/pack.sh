#!/bin/sh
# Writes libretro_core_options_intl_z.h, the core option translations the
# core reads, from libretro_core_options_intl.h (tools/core_options/pack.c).
# Run it after the translations change.
#   sh tools/core_options/pack.sh [libretro_core_options_intl_z.h]
set -e
cd "$(dirname "$0")/../.."
OUT="${1:-libretro_core_options_intl_z.h}"
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT" ;; esac
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
${CC:-cc} -std=gnu89 -Wall -O2 -I. -Ilibretro-common/include -o "$WORK/pack" \
   tools/core_options/pack.c libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c
"$WORK/pack" "$OUT"
