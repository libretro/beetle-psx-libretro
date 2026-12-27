#!/bin/sh
# The display's lines are seen at their own time, to the turn of a loop, though
# the processor does not stop where a line ends that it sees nothing of: see
# gen_lines_exe.py. The sums are the ones of a processor that stops at each.
# They change only with what an instruction or a device costs.
#
# "irq" has the interrupts taken by a handler, the others only looked for.
#
# Each is run as a console's program and as one of a disc that has patches,
# where the core has event paths of its own, at frame rates of the display's
# with the console's time kept beside it too: the program sees no
# difference.
#
# usage: tools/lightrec/lines.sh [core]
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
python3 tools/lightrec/gen_lines_exe.py "$WORK/lines.exe"
python3 tools/lightrec/gen_lines_exe.py "$WORK/irq.exe" irq

mkdir "$WORK/sys"
python3 tools/lightrec/gen_patch_disc.py "$WORK/patch.cue" \
   "$WORK/sys/scph5501.bin" "cdrom:SCUS_941.63;1"

run() # program cpu check
{
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 900 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[lines] $1, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[lines] $1, cpu $2: FAIL" >&2
      fail=1
   fi
}

run_patched() # program cpu check rate
{
   opt="patch_scus94163_opt=enabled"
   fps="patch_scus94163_fps=$4"
   if LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_$opt;beetle_psx_$opt;beetle_psx_hw_$fps;beetle_psx_$fps" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 900 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[lines] $1 patched, rate $4, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[lines] $1 patched, rate $4, cpu $2: FAIL" >&2
      fail=1
   fi
}

fail=0
run lines disabled sum=2448809012
run lines run_interpreter sum=2265622899
run lines execute sum=2265622899
run irq disabled sum=1955446885
run irq run_interpreter sum=3972322063
run irq execute sum=3972322063
for rate in disabled 60 90 120; do
   run_patched lines disabled sum=116938895 "$rate"
   run_patched lines run_interpreter sum=2364669105 "$rate"
   run_patched lines execute sum=2364669105 "$rate"
   run_patched irq disabled sum=686203804 "$rate"
   run_patched irq run_interpreter sum=112661461 "$rate"
   run_patched irq execute sum=112661461 "$rate"
done
exit $fail
