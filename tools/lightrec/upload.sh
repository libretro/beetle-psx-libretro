#!/bin/sh
# Pictures go to VRAM, and the MDEC's words both ways, in runs: every word at
# the time it had by itself, whatever is left in the devices when they stop.
# The same program as a single long block has more branches than the compiler
# takes in one. See gen_upload_exe.py. And lists of drawing commands of every
# kind, whose words go in runs too: gen_list_exe.py. And functions that a DMA
# reads out of VRAM over one another: gen_readcode_exe.py. The sums are the ones of transfers done
# word by word. They change only with what an instruction or a device costs.
#
# usage: tools/lightrec/upload.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl
python3 tools/lightrec/gen_upload_exe.py "$WORK/short.exe"
python3 tools/lightrec/gen_upload_exe.py "$WORK/long.exe" long
python3 tools/lightrec/gen_list_exe.py "$WORK/list.exe"
python3 tools/lightrec/gen_readcode_exe.py "$WORK/readcode.exe"

fail=0
for pinned in short:disabled:2349623481 short:run_interpreter:1753020232 \
   short:execute:1753020232 long:disabled:2958762572 \
   long:run_interpreter:497953042 long:execute:497953042 \
   list:disabled:2474378829 list:run_interpreter:3585325142 \
   list:execute:3585325142 readcode:disabled:3171363442 \
   readcode:run_interpreter:3171363442 readcode:execute:3171363442; do
   exe="${pinned%%:*}"
   cpu="${pinned#*:}"
   cpu="${cpu%%:*}"
   for gpu in "1x(native):disabled" "1x(native):enabled" "2x:disabled" "2x:4"; do
      if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$cpu;beetle_psx_hw_skip_bios=enabled;beetle_psx_hw_internal_resolution=${gpu%:*};beetle_psx_hw_gpu_thread=${gpu##*:}" \
         timeout 300 "$WORK/host" "$CORE" "$WORK/$exe.exe" 1500 "$cpu" "" \
         "sum=${pinned##*:}" > "$WORK/log" 2>&1; then
         echo "[upload] $exe, cpu $cpu, gpu $gpu: OK"
      else
         grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
         echo "[upload] $exe, cpu $cpu, gpu $gpu: FAIL" >&2
         fail=1
      fi
   done
done
exit $fail
