#!/bin/sh
# Interrupts come at their own time, to the turn of a loop, though the
# processor does not stop for the events before them: see gen_events_exe.py.
# The sums are the ones of a processor that stops for every event. They
# change only with what an instruction or a device costs.
#
# Each is run as a console's program and as one of a disc that has patches,
# where the core has event paths of its own, at frame rates of the display's
# with the console's time kept beside it too.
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

run() # program cpu check [CPU clock]
{
   if LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_skip_bios=enabled;beetle_psx_cpu_freq_scale=${4:-100%}" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 300 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[events] $1, cpu $2 at ${4:-100%}: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[events] $1, cpu $2 at ${4:-100%}: FAIL" >&2
      fail=1
   fi
}

run_patched() # program cpu check rate
{
   opt="patch_scus94163_opt=enabled"
   fps="patch_scus94163_fps=$4"
   if LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$2;beetle_psx_hw_$opt;beetle_psx_$opt;beetle_psx_hw_$fps;beetle_psx_$fps" \
      timeout 120 "$WORK/host" "$CORE" "$WORK/$1.exe" 300 "$2" "" "$3" \
      > "$WORK/log" 2>&1; then
      echo "[events] $1 patched, rate $4, cpu $2: OK"
   else
      grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
      echo "[events] $1 patched, rate $4, cpu $2: FAIL" >&2
      fail=1
   fi
}

fail=0
run events disabled sum=3293215560
run events run_interpreter sum=3801159639
run events execute sum=3801159639
# A CPU clock moves the devices' events apart: a slower one, one that EventCycles
# of the DMA's are no whole clocks of, and faster ones
run events disabled sum=721733483 50%
run events run_interpreter sum=2712067695 50%
run events execute sum=2712067695 50%
run events disabled sum=661334652 130%
run events run_interpreter sum=1237267420 130%
run events execute sum=1237267420 130%
run events disabled sum=3337794351 300%
run events run_interpreter sum=88621824 300%
run events execute sum=88621824 300%
run events disabled sum=3153421172 750%
run events run_interpreter sum=3016739779 750%
run events execute sum=3016739779 750%
for rate in disabled 60; do
   run_patched events disabled sum=164802289 "$rate"
   run_patched events run_interpreter sum=2467016318 "$rate"
   run_patched events execute sum=2467016318 "$rate"
done
# (a run of so many frames is a shorter time at these)
run_patched events disabled sum=2446095325 90
run_patched events run_interpreter sum=2621200492 90
run_patched events execute sum=2621200492 90
run_patched events disabled sum=2241608110 120
run_patched events run_interpreter sum=4219057157 120
run_patched events execute sum=4219057157 120
exit $fail
