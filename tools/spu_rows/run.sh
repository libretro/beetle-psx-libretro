#!/bin/sh
# The SPU's samples wait to be run some at a time and voice by voice: the
# sound and SPU RAM are the same as with each run when it is due, which a
# core does whose events are 1024 cycles apart. See gen_sound_exe.py.
#
# usage: tools/spu_rows/run.sh [core] [first seed] [seeds]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_libretro.so}"
FIRST="${2:-1}"
SEEDS="${3:-6}"
CC="${CC:-cc}"
case "$CORE" in
   /*) ;;
   *) CORE="$(pwd)/$CORE" ;;
esac
TOOLS="$(pwd)/tools/spu_rows"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

$CC -O1 -Ilibretro-common/include -o "$WORK/host" \
   tools/spu_silent/spu_silent_test.c -ldl
cd "$WORK"

fail=0
seed="$FIRST"
while [ "$seed" -lt $((FIRST + SEEDS)) ]; do
   python3 "$TOOLS/gen_sound_exe.py" sound.exe "$seed"
   python3 "$TOOLS/gen_sound_exe.py" dry.exe "$seed" dry
   for run in "on exe" "off exe" "on dry" "off dry" "on cue" "off cue"; do
      silent="${run% *}"
      with="${run#* }"
      case $with in dry) file=dry.exe ;; *) file=sound.$with ;; esac
      [ "$with" != cue ] || python3 "$TOOLS/gen_sound_exe.py" sound.cue "$seed" cd
      each="$(./host "$CORE" $silent "$file" 1024)"
      rows="$(./host "$CORE" $silent "$file" 128)"
      if [ -n "$each" ] && [ "$each" = "$rows" ]; then
         echo "[spu_rows] seed $seed ($with), silent voices skipped $silent: OK"
      else
         echo "[spu_rows] seed $seed ($with), silent voices skipped $silent: $rows, not $each FAIL" >&2
         fail=1
      fi
   done
   # with the CPU's clock another a sample is as many of its clocks more
   for clock in 50% 130% 300%; do
      each="$(./host "$CORE" on sound.exe 4096 $clock)"
      rows="$(./host "$CORE" on sound.exe 128 $clock)"
      if [ -n "$each" ] && [ "$each" = "$rows" ]; then
         echo "[spu_rows] seed $seed, CPU clock $clock: OK"
      else
         echo "[spu_rows] seed $seed, CPU clock $clock: $rows, not $each FAIL" >&2
         fail=1
      fi
   done
   seed=$((seed + 1))
done

# With transfers to the SPU, which the time between events moves: pinned
for pinned in "1:10b92ef8 bc6c932c 137088" "2:a73ce78f dc56f427 137088" \
      "3:5a97f548 212593d5 137088"; do
   python3 "$TOOLS/gen_sound_exe.py" sound.exe "${pinned%%:*}" dma
   rows="$(./host "$CORE" on sound.exe 128)"
   if [ "$rows" = "${pinned#*:}" ]; then
      echo "[spu_rows] transfers ${pinned%%:*}: OK"
   else
      echo "[spu_rows] transfers ${pinned%%:*}: $rows, not ${pinned#*:} FAIL" >&2
      fail=1
   fi
done
exit $fail
