#!/bin/sh
# PGXP has the same precise corners from compiled code, whose loads, stores
# and moves between registers and the GTE's do its part of the work inline, as
# from the interpreter: the pictures of gen_pgxp_exe.py's scenes on OpenGL at
# four times the resolution are the same, and not those there are without
# PGXP; and so they are run again from a state, as preemptive frames are, which keeps only the
# pages of PGXP's memory that have changed.
#
# usage: tools/lightrec/pgxp.sh [core] [first seed] [seeds]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
FIRST="${2:-1}"
SEEDS="${3:-6}"
FRAMES="${FRAMES:-40}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
P=beetle_psx_hw
mkdir "$WORK/system" "$WORK/save"
head -c 524288 /dev/zero > "$WORK/system/scph5501.bin"
make -s -C tools/glhost glhost

draw() # what to call it, cpu, PGXP, more of glhost's variables
{
   env $4 GLHOST_SYSTEM_DIR="$WORK/system" GLHOST_SAVE_DIR="$WORK/save" \
      GLHOST_FRAMEHASH=1 \
      GLHOST_VARS="${P}_renderer=hardware_gl;${P}_internal_resolution=${SCALE:-4x};${P}_cpu_dynarec=$2;${P}_pgxp_mode=$3" \
      tools/glhost/glhost "$CORE" "$WORK/scene.exe" - "$FRAMES" "$WORK/$1" \
      > "$WORK/$1.log" 2>&1 || { tail -5 "$WORK/$1.log" >&2; exit 1; }
   grep -E 'frame [0-9]+ hash [0-9a-f]+$' "$WORK/$1.log" > "$WORK/$1.hash"
   test "$(wc -l < "$WORK/$1.hash")" -eq "$FRAMES"
}

seed=$FIRST
while [ "$seed" -lt $((FIRST + SEEDS)) ]; do
   python3 tools/lightrec/gen_pgxp_exe.py "$WORK/scene.exe" "$seed"
   for mode in "memory only" "memory + CPU"; do
      draw interpreter disabled "$mode"
      draw compiled execute "$mode"
      if ! cmp -s "$WORK/interpreter.hash" "$WORK/compiled.hash"; then
         echo "[pgxp] seed $seed, $mode: compiled code draws another picture" >&2
         exit 1
      fi
   done
   # (a state loaded where the BIOS starts the program has the code
   # interpreted for the 93 frames after)
   SHORT=$FRAMES FRAMES=120 SCALE=2x
   draw once execute "memory only"
   draw again execute "memory only" "GLHOST_PREEMPT=2 GLHOST_LIFETIME=1"
   sed -n 's/ (replay)$//p' "$WORK/again.log" > "$WORK/replay.hash"
   test "$(wc -l < "$WORK/replay.hash")" -ge $((FRAMES - 2))
   FRAMES=$SHORT SCALE=4x
   if grep -vxFf "$WORK/once.hash" "$WORK/replay.hash" >&2; then
      echo "[pgxp] seed $seed: a frame run again draws another picture" >&2
      exit 1
   fi
   draw without execute disabled
   if cmp -s "$WORK/without.hash" "$WORK/compiled.hash"; then
      echo "[pgxp] seed $seed: PGXP makes no difference" >&2
      exit 1
   fi
   echo "[pgxp] seed $seed: OK"
   seed=$((seed + 1))
done
