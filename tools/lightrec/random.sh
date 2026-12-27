#!/bin/sh
# Random programs give the same in lightrec's interpreter and in its compiled
# code as in Beetle's interpreter: see gen_random_exe.py. Every seed is run as
# a console's program and as one of a disc that has patches, whose memory,
# free sections and compiled code are the core's own for those. Such a disc
# with its patches off, closed wherever the program is, must close. With PGXP
# every load and store has a callback: compiled code is run with it as well.
# Before them, what the compiler takes to be known of a register is checked by
# itself: see constprop_test.c.
#
# usage: tools/lightrec/random.sh [core] [first seed] [seeds]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
FIRST="${2:-1}"
SEEDS="${3:-6}"
CC="${CC:-cc}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
SYS=/tmp/lrhost_sys

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
$CC -O1 -Ilibretro-common/include -o "$WORK/host" tools/lightrec/lightrec_host.c -ldl
$CC -O2 -fwrapv -Ideps/lightrec -Ideps/lightning/include -Iinclude \
   -Ilibretro-common/include -DENABLE_THREADED_COMPILER=0 \
   -DENABLE_DISASSEMBLER=0 -DLOG_LEVEL=3 -DHAS_DEFAULT_ELM=1 \
   -o "$WORK/constprop" tools/lightrec/constprop_test.c \
   deps/lightrec/constprop.c

mkdir "$WORK/sys"
python3 tools/lightrec/gen_patch_disc.py "$WORK/patch.cue" \
   "$WORK/sys/scph5501.bin" "cdrom:SCUS_941.63;1"

run() # cpu check
{
   LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$1;beetle_psx_hw_skip_bios=enabled;beetle_psx_hw_pgxp_mode=$pgxp;beetle_psx_pgxp_mode=$pgxp" \
      "$WORK/host" "$CORE" "$WORK/random.exe" 120 "$1" "" "$2" > "$WORK/log" 2>&1
}

run_patched() # cpu check [patch's setting]
{
   # (this one writes nothing to memory)
   opt="patch_scus94163_opt=${3:-enabled}"
   LRHOST_DISC="$WORK/patch.cue" LRHOST_SYS="$WORK/sys" \
      LRHOST_VARS="beetle_psx_hw_cpu_dynarec=$1;beetle_psx_hw_$opt;beetle_psx_$opt;beetle_psx_hw_pgxp_mode=$pgxp;beetle_psx_pgxp_mode=$pgxp" \
      "$WORK/host" "$CORE" "$WORK/random.exe" 120 "$1" "" "$2" > "$WORK/log" 2>&1
}

compare() # run's name, what to call it
{
   $1 disabled nosum || { tail -3 "$WORK/log" >&2; exit 1; }
   sum="$(sed -n 's/.*\[lrhost\] mode.* sum=\([0-9]*\) .*/\1/p' "$WORK/log")"
   for cpu in run_interpreter execute pgxp; do
      pgxp=disabled
      mode=$cpu
      [ $cpu = pgxp ] && { mode=execute; pgxp="memory only"; }
      if $1 $mode "sum=$sum"; then
         echo "[random] seed $seed$2 cpu $cpu: OK"
      else
         grep "FAIL" "$WORK/log" >&2 || tail -3 "$WORK/log" >&2
         echo "[random] seed $seed$2 cpu $cpu: FAIL" >&2
         fail=1
      fi
   done
   pgxp=disabled
}

fail=0
pgxp=disabled
"$WORK/constprop" "$FIRST" || fail=1
seed="$FIRST"
while [ "$seed" -lt $((FIRST + SEEDS)) ]; do
   python3 tools/lightrec/gen_random_exe.py "$WORK/random.exe" "$seed"
   compare run ""
   python3 tools/lightrec/gen_random_exe.py "$WORK/random.exe" "$seed" 1200 patched
   compare run_patched " patched"
   if ! run_patched execute nosum disabled; then
      tail -3 "$WORK/log" >&2
      echo "[random] seed $seed patches off: FAIL" >&2
      fail=1
   fi
   seed=$((seed + 1))
done
exit $fail
