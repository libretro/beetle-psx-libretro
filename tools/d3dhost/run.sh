#!/bin/sh
# Runs the D3D checks without Windows: wine, with DXVK (D3D11) and
# vkd3d-proton (D3D12) on a Vulkan driver (lavapipe works).
#   dev_test: the D3D12 device layer (rhi/rhi_lib_d3d12.c) uploads to and
#   draws into images with the renderer's shaders and reads them back.
#   dev_test11: the same of the D3D11 device layer (rhi/rhi_lib_d3d11.c),
#   and what that layer does its own way: memory filled in after the
#   command that reads it, commands after a readback, a readback through
#   a storage buffer; once more with a vertex buffer too small for the
#   draw.
#   shader_create: every prebuilt DXBC shader is created on a D3D11
#   device, every DXIL compute shader and linked vertex/pixel pair
#   becomes a D3D12 pipeline state.
#   shader9_test: the Direct3D 9 shader table (tools/d3d9_asm) is word
#   for word what wine's D3DAssemble makes of the same text, a Direct3D 9
#   device (DXVK's) makes a shader of every one, and the first of them
#   draw a triangle, a copy and a fill exactly.
# Passing here is no proof for Windows' own D3D runtime, which checks
# more (it validates the DXIL signature hash, for one).
#
#   sh tools/d3dhost/run.sh
# Needs x86_64-w64-mingw32-gcc, wine (64-bit), xvfb-run, curl, tar, zstd,
# spirv-val
# and a Vulkan driver. D3DHOST_CACHE=<dir> keeps the downloads and prefix.
set -e
cd "$(dirname "$0")/../.."
CACHE="${D3DHOST_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/beetle-psx-d3dhost}"
DXVK=2.7.1
VKD3D=2.14.1
mkdir -p "$CACHE"
if [ ! -f "$CACHE/dxvk-$DXVK/x64/d3d11.dll" ]; then
   curl -sSLf "https://github.com/doitsujin/dxvk/releases/download/v$DXVK/dxvk-$DXVK.tar.gz" |
      tar xz -C "$CACHE"
fi
if [ ! -f "$CACHE/vkd3d-proton-$VKD3D/x64/d3d12.dll" ]; then
   curl -sSLf "https://github.com/HansKristian-Work/vkd3d-proton/releases/download/v$VKD3D/vkd3d-proton-$VKD3D.tar.zst" |
      tar --zstd -x -C "$CACHE"
fi
WINE="$(command -v wine64 || command -v wine || echo /usr/lib/wine/wine64)"
# A clean environment: wine 9.0 aborts on some inherited variables.
cat > "$CACHE/wine.sh" <<WEOF
#!/bin/sh
exec env -i HOME="$HOME" PATH=/usr/bin:/bin DISPLAY="\$DISPLAY" \\
   XAUTHORITY="\$XAUTHORITY" WINEPREFIX="$CACHE/prefix" WINEDEBUG=-all \\
   WINEDLLOVERRIDES="d3d9,d3d11,dxgi,d3d12,d3d12core=n;mscoree,mshtml=" \\
   \${VK_ICD_FILENAMES:+VK_ICD_FILENAMES="\$VK_ICD_FILENAMES"} \\
   \${DXVK_SHADER_DUMP_PATH:+DXVK_SHADER_DUMP_PATH="\$DXVK_SHADER_DUMP_PATH"} \\
   \${VK_INSTANCE_LAYERS:+VK_INSTANCE_LAYERS="\$VK_INSTANCE_LAYERS"} \\
   \${D3D12HOST_VARS:+D3D12HOST_VARS="\$D3D12HOST_VARS"} \\
   \${D3D12HOST_DUMP_EVERY:+D3D12HOST_DUMP_EVERY="\$D3D12HOST_DUMP_EVERY"} \\
   \${D3D12HOST_SYSTEM_DIR:+D3D12HOST_SYSTEM_DIR="\$D3D12HOST_SYSTEM_DIR"} \\
   \${D3D12HOST_SAVE_DIR:+D3D12HOST_SAVE_DIR="\$D3D12HOST_SAVE_DIR"} \\
   \${D3D12HOST_RAM_OUT:+D3D12HOST_RAM_OUT="\$D3D12HOST_RAM_OUT"} \\
   \${D3D11HOST_VERSION:+D3D11HOST_VERSION="\$D3D11HOST_VERSION"} \\
   \${D3D12HOST_VERSION:+D3D12HOST_VERSION="\$D3D12HOST_VERSION"} \\
   \${D3D9HOST_RESET_AT:+D3D9HOST_RESET_AT="\$D3D9HOST_RESET_AT"} \\
   \${D3D9HOST_SYNC_MASK:+D3D9HOST_SYNC_MASK="\$D3D9HOST_SYNC_MASK"} \\
   \${D3D9HOST_VAR_AT:+D3D9HOST_VAR_AT="\$D3D9HOST_VAR_AT"} \\
   \${D3D12HOST_VAR_AT:+D3D12HOST_VAR_AT="\$D3D12HOST_VAR_AT"} \\
   \${D3D12HOST_VAR_PAUSE:+D3D12HOST_VAR_PAUSE="\$D3D12HOST_VAR_PAUSE"} \\
   \${D3D9HOST_STATE:+D3D9HOST_STATE="\$D3D9HOST_STATE"} \\
   \${D3D9HOST_RUNAHEAD:+D3D9HOST_RUNAHEAD="\$D3D9HOST_RUNAHEAD"} \\
   \${D3D9HOST_PLAIN_STATES:+D3D9HOST_PLAIN_STATES="\$D3D9HOST_PLAIN_STATES"} \\
   \${D3DHOST_NO_SWITCH:+D3DHOST_NO_SWITCH="\$D3DHOST_NO_SWITCH"} \\
   \${D3DHOST_RUNAHEAD:+D3DHOST_RUNAHEAD="\$D3DHOST_RUNAHEAD"} \\
   \${D3DHOST_RESET_AT:+D3DHOST_RESET_AT="\$D3DHOST_RESET_AT"} \\
   \${D3DHOST_STATE:+D3DHOST_STATE="\$D3DHOST_STATE"} \\
   \${D3DHOST_INPUT:+D3DHOST_INPUT="\$D3DHOST_INPUT"} \\
   \${D3D12HOST_UPSCALER:+D3D12HOST_UPSCALER="\$D3D12HOST_UPSCALER"} \\
   \${D3D12HOST_UPSCALER_AT:+D3D12HOST_UPSCALER_AT="\$D3D12HOST_UPSCALER_AT"} \\
   \${D3D12HOST_UPSCALER_LOG:+D3D12HOST_UPSCALER_LOG="\$D3D12HOST_UPSCALER_LOG"} \\
   "$WINE" "\$@"
WEOF
chmod +x "$CACHE/wine.sh"
if [ ! -d "$CACHE/prefix/drive_c/windows/system32" ]; then
   xvfb-run -a "$CACHE/wine.sh" wineboot -i >/dev/null 2>&1 || true
fi
S="$CACHE/prefix/drive_c/windows/system32"
cp "$CACHE/dxvk-$DXVK/x64/d3d11.dll" "$CACHE/dxvk-$DXVK/x64/dxgi.dll" \
   "$CACHE/dxvk-$DXVK/x64/d3d9.dll" \
   "$CACHE/vkd3d-proton-$VKD3D/x64/d3d12.dll" \
   "$CACHE/vkd3d-proton-$VKD3D/x64/d3d12core.dll" "$S/"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
x86_64-w64-mingw32-gcc -O2 -Wall -Ilibretro-common/include \
   tools/d3dhost/shader_create.c libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c -o "$T/shader_create.exe" \
   -ld3d11 -ld3d12 -ldxgi
# DXVK accepts a shader at creation whatever it makes of it: it is also
# told to write the SPIR-V it translated each DXBC shader to, and every
# one must validate.
mkdir -p "$T/dump"
(cd "$T" && DXVK_SHADER_DUMP_PATH="Z:$(echo "$T/dump" | tr / '\\')" \
   xvfb-run -a "$CACHE/wine.sh" ./shader_create.exe 2>"$T/log") || {
   grep -v fixme "$T/log" | tail -40
   echo "shader_create failed"
   exit 1
}
n=0
for f in "$T"/dump/*.spv; do
   [ -f "$f" ] || { echo "DXVK wrote no SPIR-V"; exit 1; }
   spirv-val "$f" || { echo "DXVK's SPIR-V of a DXBC shader is invalid: $(basename "$f")"; exit 1; }
   n=$((n + 1))
done
echo "$n DXBC shaders valid as DXVK translates them"

# The D3D12 device layer, through the calls the shared renderer makes.
FL="-DHAVE_VULKAN -DHAVE_HW -DHAVE_THREADS -DWANT_THREADING -DHAVE_RZSTD
 -DTEXTURE_DUMPING_ENABLED -I. -Imednafen -Imednafen/include
 -Ilibretro-common/include -Iinclude -include include/debug.h
 -DMEDNAFEN_VERSION_NUMERIC=9386 -D__LIBRETRO__"
x86_64-w64-mingw32-gcc -O1 -w $FL tools/d3dhost/dev_test.c \
   libretro-common/encodings/encoding_rzstd.c \
   libretro-common/encodings/encoding_xxh64.c -o "$T/dev_test.exe" -ld3d12 -ldxgi
(cd "$T" && xvfb-run -a "$CACHE/wine.sh" ./dev_test.exe 2>"$T/log2") || {
   grep -v fixme "$T/log2" | tail -20
   echo "dev_test failed"
   exit 1
}

# The D3D11 device layer: as it is built, and with a vertex buffer that
# the test's draw outgrows.
for small in "" "-DRHI_D3D11_VERTEX_BYTES=64"; do
   x86_64-w64-mingw32-gcc -O1 -w $FL $small tools/d3dhost/dev_test11.c \
      libretro-common/encodings/encoding_rzstd.c \
      libretro-common/encodings/encoding_xxh64.c -o "$T/dev_test11.exe" \
      -ld3d11 -ldxgi -ldxguid
   (cd "$T" && xvfb-run -a "$CACHE/wine.sh" ./dev_test11.exe 2>"$T/log3") || {
      grep -v fixme "$T/log3" | tail -20
      echo "dev_test11 failed${small:+ ($small)}"
      exit 1
   }
done

# The Direct3D 9 shader table.
"${CC_HOST:-cc}" -std=c89 -pedantic -Wall -Wextra -O1 -o "$T/d3d9_asm" tools/d3d9_asm/d3d9_asm.c
mkdir -p "$T/text9"
grep -v '^#' rhi/shaders_d3d9/shaders.txt | while read -r entry; do
   [ -n "$entry" ] || continue
   (cd rhi/shaders_d3d9 && "$T/d3d9_asm" -E "$entry") > "$T/text9/${entry%%=*}.asm"
done
x86_64-w64-mingw32-gcc -O1 -Wall tools/d3dhost/shader9_test.c -o "$T/shader9_test.exe" -ld3d9
(cd "$T" && xvfb-run -a "$CACHE/wine.sh" ./shader9_test.exe text9 2>"$T/log4") || {
   grep "shader9_test" "$T/log4" | tail -20
   echo "shader9_test failed"
   exit 1
}
