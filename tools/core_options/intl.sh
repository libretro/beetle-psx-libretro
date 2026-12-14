#!/bin/sh
# Builds tools/core_options/intl_check (C89; the option headers it reads
# are generated and not strict C89) as the software build and as a build
# with every option define their options, and runs each; then checks that
# libretro_core_options_intl_z.h is libretro_core_options_intl.h packed.
#   sh tools/core_options/intl.sh
set -e
cd "$(dirname "$0")/../.."
OUT=tools/core_options/intl_check
for defs in "" "-DHAVE_HW -DHAVE_OPENGL -DHAVE_VULKAN -DHAVE_LIGHTREC \
      -DTEXTURE_DUMPING_ENABLED -DINTL_CHECK_ALL_OPTIONS"; do
   ${CC:-cc} -std=gnu89 -Wall -Wno-unused-function -O1 $defs \
      -I. -Ilibretro-common/include -o "$OUT" tools/core_options/intl_check.c \
      libretro-common/encodings/encoding_rzstd.c \
      libretro-common/encodings/encoding_xxh64.c
   "./$OUT"
done
rm -f "$OUT"

# the packed text the core reads is the text in libretro_core_options_intl.h
PACKED="$(mktemp)"
trap 'rm -f "$PACKED"' EXIT
sh tools/core_options/pack.sh "$PACKED"
cmp -s "$PACKED" libretro_core_options_intl_z.h || {
   echo "FAIL: libretro_core_options_intl_z.h is not libretro_core_options_intl.h packed (run tools/core_options/pack.sh)"
   exit 1
}
echo "core option translations: libretro_core_options_intl_z.h matches"
