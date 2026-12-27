#!/bin/sh
# The display's lines are seen at their own time, to the turn of a loop, though
# the processor does not stop where a line ends that it sees nothing of: see
# gen_lines_exe.py. The sums are the ones of a processor that stops at each.
# They change only with what an instruction or a device costs.
#
# "irq" has the interrupts taken by a handler, the others only looked for.
#
# Each is run as a console's program and as one of a disc that has patches,
# where the core has event paths of its own.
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

run_patched() # program cpu check
{
   opt="patch_scus94163_opt=enabled"
   if LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_$opt;beetle_psx_$opt" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 900 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[lines] $1 patched, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[lines] $1 patched, cpu $2: FAIL" >&2
      fail=1
   fi
}

fail=0
run lines disabled sum=2064049652
run lines run_interpreter sum=1220410525
run lines execute sum=1220410525
run irq disabled sum=631747266
run irq run_interpreter sum=2051367885
run irq execute sum=2051367885
run_patched lines disabled sum=2486439583
run_patched lines run_interpreter sum=2644531023
run_patched lines execute sum=2644531023
run_patched irq disabled sum=3854894299
run_patched irq run_interpreter sum=1707275386
run_patched irq execute sum=1707275386
exit $fail
