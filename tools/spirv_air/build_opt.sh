#!/bin/sh
# Builds the opt of LLVM 3.5.2 that tools/spirv_air/gen_air.py writes AIR
# with, and prints its path. A build tool only: nothing of it is in the
# tree or in the core. Kept in $AIR_OPT_DIR (~/.cache/beetle-psx-air-opt).
#   OPT="$(sh tools/spirv_air/build_opt.sh)"
# Needs git, cmake and a C++ compiler. Not optimized: a compiler of today
# makes of that source at -O2 an opt that no longer folds constants.
set -e
D="${AIR_OPT_DIR:-$HOME/.cache/beetle-psx-air-opt}"
if [ ! -x "$D/opt" ]; then
   mkdir -p "$D"
   (
      cd "$D"
      [ -d src ] || git clone -q --depth 1 -b llvmorg-3.5.2 \
         https://github.com/llvm/llvm-project src
      cmake -S src/llvm -B build -DCMAKE_BUILD_TYPE=Release -DLLVM_TARGETS_TO_BUILD= \
         -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
         -DCMAKE_CXX_FLAGS="-std=c++11 -w -fpermissive -include cstdint" \
         -DCMAKE_CXX_FLAGS_RELEASE="-O0 -DNDEBUG"
      cmake --build build --target opt -j "$(getconf _NPROCESSORS_ONLN)"
      cp build/bin/opt opt
      rm -rf src build
   ) >&2
fi
echo "$D/opt"
