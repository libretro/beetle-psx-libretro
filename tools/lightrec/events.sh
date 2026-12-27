#!/bin/sh
# Interrupts come at their own time, to the turn of a loop, though the
# processor does not stop for the events before them: see gen_events_exe.py.
# The sums are the ones of a processor that stops for every event. They
# change only with what an instruction or a device costs.
#
# Each is run as a console's program and as one of a disc that has patches,
# where the core has event paths of its own.
#
# usage: tools/lightrec/events.sh [core]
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
python3 tools/lightrec/gen_events_exe.py "$WORK/events.exe"

mkdir "$WORK/sys"
python3 tools/lightrec/gen_patch_disc.py "$WORK/patch.cue" \
   "$WORK/sys/scph5501.bin" "cdrom:SCUS_941.63;1"

run() # program cpu check
{
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_skip_bios=enabled" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 300 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[events] $1, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[events] $1, cpu $2: FAIL" >&2
      fail=1
   fi
}

run_patched() # program cpu check
{
   opt="patch_scus94163_opt=enabled"
   if LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_$opt;beetle_psx_$opt" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 300 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[events] $1 patched, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[events] $1 patched, cpu $2: FAIL" >&2
      fail=1
   fi
}

fail=0
run events disabled sum=3358509004
run events run_interpreter sum=1359467653
run events execute sum=1359467653
run_patched events disabled sum=4225705886
run_patched events run_interpreter sum=2416155643
run_patched events execute sum=2416155643
exit $fail
