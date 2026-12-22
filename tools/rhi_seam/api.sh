#!/bin/sh
# What a device layer has to define. rhi/rhi_lib_vulkan.c is compiled the
# way another backend includes it (tools/rhi_seam/probe.c, for Windows,
# with no device layer): it must compile without an error and define no
# global symbol, and the static functions it uses without defining are
# the device layer's API, kept in tools/rhi_seam/device_api.txt.
#   sh tools/rhi_seam/api.sh            compare with device_api.txt
#   sh tools/rhi_seam/api.sh --write    rewrite it
# Needs x86_64-w64-mingw32-gcc.
cd "$(dirname "$0")/../.."
CC=x86_64-w64-mingw32-gcc
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
FL="-DHAVE_VULKAN -DHAVE_HW -DHAVE_THREADS -DWANT_THREADING -DHAVE_RZSTD
 -DTEXTURE_DUMPING_ENABLED -I. -Imednafen -Imednafen/include
 -Ilibretro-common/include -Iinclude -include include/debug.h
 -DMEDNAFEN_VERSION_NUMERIC=9386 -D__LIBRETRO__"
if ! $CC -c -O0 -Wall -Wno-unused -fmax-errors=20 $FL tools/rhi_seam/probe.c \
      -o "$T/probe.o" 2> "$T/log"; then
   grep "error" "$T/log" | head -20
   echo "rhi_seam: rhi_lib_vulkan.c does not compile as another backend includes it"
   exit 1
fi
G=$(x86_64-w64-mingw32-nm "$T/probe.o" | awk '$2 ~ /^[TDBC]$/ && $3 !~ /^\.refptr/ {print $3}')
if [ -n "$G" ]; then
   echo "rhi_seam: global symbols a second backend would define again: $G"
   exit 1
fi
sed -n "s/.*'\([A-Za-z0-9_]*\)' used but never defined.*/\1/p" "$T/log" |
   sort -u > "$T/api.txt"
if [ "$1" = "--write" ]; then
   cp "$T/api.txt" tools/rhi_seam/device_api.txt
elif ! cmp -s "$T/api.txt" tools/rhi_seam/device_api.txt; then
   diff "$T/api.txt" tools/rhi_seam/device_api.txt | head -20
   echo "rhi_seam: the device layer's API changed: every device layer needs the"
   echo "change, then sh tools/rhi_seam/api.sh --write"
   exit 1
fi
# The D3D12 device layer defines every one of them.
if ! $CC -c -O0 -Wall -Wno-unused -Werror=implicit-function-declaration \
      -Wdeclaration-after-statement -fmax-errors=20 $FL rhi/rhi_lib_d3d12.c \
      -o "$T/d3d12.o" 2> "$T/log12"; then
   grep "error" "$T/log12" | head -20
   echo "rhi_seam: rhi/rhi_lib_d3d12.c does not compile"
   exit 1
fi
if grep -q "used but never defined\|rhi_lib_d3d12.c:.*warning" "$T/log12"; then
   grep "used but never defined\|rhi_lib_d3d12.c:.*warning" "$T/log12" | head -20
   echo "rhi_seam: the D3D12 device layer misses part of the device API, or warns"
   exit 1
fi
# So does the D3D11 one. It has no glue yet, and exports nothing.
if ! $CC -c -O0 -Wall -Wno-unused -Werror=implicit-function-declaration \
      -Wdeclaration-after-statement -fmax-errors=20 $FL rhi/rhi_lib_d3d11.c \
      -o "$T/d3d11.o" 2> "$T/log11"; then
   grep "error" "$T/log11" | head -20
   echo "rhi_seam: rhi/rhi_lib_d3d11.c does not compile"
   exit 1
fi
if grep -q "used but never defined\|rhi_lib_d3d11.c:.*warning" "$T/log11"; then
   grep "used but never defined\|rhi_lib_d3d11.c:.*warning" "$T/log11" | head -20
   echo "rhi_seam: the D3D11 device layer misses part of the device API, or warns"
   exit 1
fi
G=$(x86_64-w64-mingw32-nm "$T/d3d11.o" | awk '$2 ~ /^[TDBC]$/ && $3 !~ /^\.refptr/ {print $3}')
if [ -n "$G" ]; then
   echo "rhi_seam: rhi/rhi_lib_d3d11.c exports: $G"
   exit 1
fi
echo "rhi_seam: device layer API, $(wc -l < tools/rhi_seam/device_api.txt) functions"
# With its glue it exports the entry points rhi_intf.c reaches through
# rhi/rhi_intf_d3d12.h, and nothing else.
python3 tools/rhi_seam/dispatch.py --check
want=$(grep -v '^ *//' rhi/rhi_lib_d3d12.h | sed -n 's/^.*[( ]rhi_d3d12_\([a-z0-9_]*\)(.*$/rhi_d3d12_\1/p' | sort -u)
have=$(x86_64-w64-mingw32-nm "$T/d3d12.o" | awk '$2 ~ /^[TDBRS]$/ && $3 !~ /^\.refptr\./ { print $3 }' | sort -u)
if [ "$want" != "$have" ]; then
   echo "$want" > "$T/want"; echo "$have" > "$T/have"
   diff "$T/want" "$T/have" | head -20
   echo "rhi_seam: rhi/rhi_lib_d3d12.c does not export exactly rhi/rhi_lib_d3d12.h"
   exit 1
fi
