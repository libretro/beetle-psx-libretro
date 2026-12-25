#!/bin/sh
# What core.sh runs on, made in a directory of its own:
#   sh tools/mtlhost/build.sh <dir>
# <dir>/libmtlsim.so   the stand-in for Metal (mtlsim.h), with the core's
#                      shaders: the AIR of rhi/shaders_metal/prebuilt as
#                      this machine's code, by air_native.py
# <dir>/mtlhost        the headless frontend
# <dir>/core           the core built with HAVE_HW=1 HAVE_METAL=1
# <dir>/alone          and with HAVE_METAL=1 and nothing else, which is
#                      only to link; MTLHOST_ALONE=0 leaves it out
# MTLHOST_SAN=1 builds all of it with AddressSanitizer and
# UndefinedBehaviorSanitizer. Needs gcc or clang, a clang and llvm-dis of
# version 15 or later (CLANG, LLVM_DIS), python3 and make.
set -e
cd "$(dirname "$0")/../.."
D="$1"
[ -n "$D" ] || { echo "usage: build.sh <dir>"; exit 1; }
mkdir -p "$D"
D="$(cd "$D" && pwd)"
CC="${CC:-cc}"
CLANG="${CLANG:-clang}"
LLVM_DIS="${LLVM_DIS:-$(command -v llvm-dis || ls /usr/bin/llvm-dis-* 2>/dev/null | sort -V | tail -1)}"
export LLVM_DIS
SAN=
SANITIZER=
if [ "${MTLHOST_SAN:-0}" = 1 ]; then
   SANITIZER=address,undefined
   SAN="-fsanitize=$SANITIZER"
fi
JOBS="${JOBS:-$(nproc)}"
# (without a fused multiply and add in the processor its library's stands in,
# to the same bits)
FMA=
grep -qw fma /proc/cpuinfo 2>/dev/null && FMA=-mfma
# (the shaders again when their pack or the translator is another)
SUM="$(cat rhi/shaders_metal/prebuilt/metal_shaders.h rhi/shaders_metal/prebuilt/metal_pack.inc \
   tools/mtlhost/air_native.py tools/mtlhost/mtlsim.h | cksum)"
if [ "$(cat "$D/shaders/.made" 2>/dev/null)" != "$SUM" ]; then
   rm -rf "$D/shaders"
   mkdir -p "$D/shaders"
   "$CC" -O2 -Ilibretro-common/include -o "$D/shaders/air_pack" tools/spirv_air/air_pack.c \
      libretro-common/encodings/encoding_rzstd.c libretro-common/encodings/encoding_xxh64.c
   "$D/shaders/air_pack" unpack rhi/shaders_metal/prebuilt/metal_pack.inc \
      "$(sed -n 's/^#define RHI_METAL_PACK_BYTES \([0-9]*\)u$/\1/p' rhi/shaders_metal/prebuilt/metal_shaders.h)" \
      "$D/shaders/pack.bin"
   python3 tools/mtlhost/air_native.py "$D/shaders/pack.bin" rhi/shaders_metal/prebuilt/metal_shaders.h "$D/shaders"
   # (-ffp-contract=off: what the pictures are compared with fuses nothing)
   ls "$D/shaders"/f*.ll | xargs -P "$JOBS" -I{} \
      "$CLANG" -O2 -fPIC -ffp-contract=off -Wno-override-module -c {} -o {}.o
   echo "$SUM" > "$D/shaders/.made"
fi
"$CC" -std=gnu99 -O3 -g -Wall -Wextra -Wno-clobbered -ffp-contract=off $FMA -fPIC -shared $SAN \
   -Itools/mtlhost/include -Itools/mtlhost tools/mtlhost/mtlsim.c "$D/shaders/air_native.c" "$D/shaders"/f*.o \
   -o "$D/libmtlsim.so" -lm -lpthread
"$CC" -std=gnu99 -O1 -g -Wall -Wextra $SAN -Itools/mtlhost/include -Itools/mtlhost -Ilibretro-common/include \
   tools/mtlhost/mtlhost.c -o "$D/mtlhost" -L"$D" -lmtlsim -Wl,-rpath,"$D" -ldl
# The core, out of tree: its objects have the usual build's names. (The
# stand-in goes in by the variable the Makefile links OpenGL by.)
core() {
   mkdir -p "$D/$1"
   git ls-files -co --exclude-standard -z | xargs -0 cp -u --parents -t "$D/$1"
   where="$1"
   gl="$2"
   shift 2
   make -s -C "$D/$where" platform=unix "$@" METAL_HEADERS="$D/$where/tools/mtlhost/include" \
      SANITIZER="$SANITIZER" GL_LIB="$gl -L$D -lmtlsim" -j"$JOBS" > "$D/$where.log" 2>&1 ||
      { grep -n "error\|undefined" "$D/$where.log" | head -20; echo "the core did not build ($*)"; exit 1; }
}
core core -lGL HAVE_HW=1 HAVE_METAL=1
[ "${MTLHOST_ALONE:-1}" = 0 ] || core alone "" HAVE_METAL=1
