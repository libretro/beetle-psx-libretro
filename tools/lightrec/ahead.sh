#!/bin/sh
# States gone back to after every frame, as a frontend that runs ahead does:
# the dynarec keeps its code but for what has changed, so a function that is
# written anew all the time returns what its code of that moment says, in RAM
# and in the patches' memory: see gen_ahead_exe.py. The states are run-ahead's
# in one instance and for a second one, and netplay's. The program goes as far
# as it does without states.
#
# usage: tools/lightrec/ahead.sh [core]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl
mkdir "$WORK/sys"
python3 tools/lightrec/gen_patch_disc.py "$WORK/patch.cue" \
   "$WORK/sys/scph5501.bin" "cdrom:SCUS_941.63;1"

cp "$CORE" "$WORK/second.so"

run() # cpu, frames ahead, passes, more of the host's variables
{
   env $4 LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" LRHOST_AHEAD=$2 \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$1;beetle_psx_patch_scus94163_opt=enabled;beetle_psx_renderer=software" \
      "$WORK/host" "$CORE" "$WORK/ahead.exe" 300 $1 "$3" selfcheck \
      > "$WORK/log" 2>&1
}

fail=0
for at in 0x80100ff8 0x80900ff8; do
   python3 tools/lightrec/gen_ahead_exe.py "$WORK/ahead.exe" $at
   for cpu in disabled run_interpreter execute; do
      for how in "0" "1" "2" "2 second" "2 netplay"; do
         ahead=${how%% *}
         more=
         case "$how" in
            0)        passes= ;;
            *second)  more="LRHOST_CONTEXT=2 LRHOST_SECOND=$WORK/second.so" ;;
            *netplay) more="LRHOST_CONTEXT=3" ;;
         esac
         if run $cpu $ahead "$passes" "$more"; then
            passes="$(sed -n 's/.* iterations=\([0-9]*\) .*/\1/p' "$WORK/log")"
            echo "[ahead] code at $at cpu $cpu, $how ahead: OK, $passes passes"
         else
            grep FAIL "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
            echo "[ahead] code at $at cpu $cpu, $how ahead: FAIL" >&2
            fail=1
         fi
      done
   done
done
exit $fail
