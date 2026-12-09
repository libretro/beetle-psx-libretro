#!/bin/sh
# Builds tools/core_options/intl_check (C89; the option headers it reads
# are generated and not strict C89) as the software and the hardware build
# define their options, and runs each.
#   sh tools/core_options/intl.sh
set -e
cd "$(dirname "$0")/../.."
OUT=tools/core_options/intl_check
for defs in "" "-DHAVE_HW -DHAVE_OPENGL -DHAVE_VULKAN"; do
   ${CC:-cc} -std=gnu89 -Wall -Wno-unused-function -O1 $defs \
      -I. -Ilibretro-common/include -o "$OUT" tools/core_options/intl_check.c
   "./$OUT"
done
rm -f "$OUT"
