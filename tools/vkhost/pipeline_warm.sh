#!/bin/sh
# Pipeline warm-up lanes for the Vulkan renderer, run headless through
# vkhost (lavapipe works). Content is tools/rhi_coherence/gen_frame_exe.py
# (textured, semi-transparent and feedback draws, VRAM copies).
#
# For each configuration a first run starts with an empty save directory,
# so it builds its pipelines on the frame's thread and writes the
# pipeline list. The driver's cache blob is then deleted, as a driver
# update makes it useless, and a second run must build none on the
# frame's thread: the list and the warm-up thread give it every one, before
# the first frame, though this content draws from that frame on and the
# run leaves no time between loading content and running it. Both runs
# must hand back the same frames.
#
# A second session in the same process (the content unloaded and loaded
# again, as a statically linked frontend does) makes the device again,
# which reads the list the first one wrote as it was torn down: it must
# build none on the frame's thread. A session torn down one frame in,
# while the warm-up thread is still building, must end clean (the
# validation layer reports any pipeline left at vkDestroyDevice) and keep
# the list.
#
# And a first run builds none in play either: the renderer asks for every
# pipeline it can draw with as it takes up its options, and the warm-up
# threads build them while the game starts (renderer_prepare_pipelines).
# tools/vkhost/gen_semi_exe.py late draws nothing for ten frames; the host
# waits for the threads in the third, and every way to blend, textured,
# flat and masked, that follows must find its pipeline. So must what the
# display runs when a cable, smoothing or supersampling is switched on in
# play (effects).
#
# Pipelines the driver fails to build are left out of the draws.
#
# Then the list file is damaged four ways (cut short, a byte changed,
# another version, not a list at all): each must be ignored - the run
# builds what a first run builds and draws the same frames - and replaced
# by a good one, which the run after that uses.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/vkhost/pipeline_warm.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/vkhost_pipeline_warm
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=90

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_frame_exe.py "$OUT/frame.exe" additive drawarea feedback

fail=0
run()
{
   # $1 name, $2 save directory, $3 options, $4 content for a second session
   if [ -n "$4" ]; then export VKHOST_NEXT_CONTENT="$4"; else unset VKHOST_NEXT_CONTENT; fi
   VKHOST_SAVE_DIR="$2" VKHOST_VARS="$3" VKHOST_DUMP_INTERVAL=15 \
   VKHOST_LOAD_PAUSE_MS=${PAUSE_MS:-0} \
      tools/vkhost/vkhost "$CORE" "$OUT/frame.exe" - "${RUN_FRAMES:-$FRAMES}" "$OUT/$1" \
      > "$OUT/$1.log" 2>&1 || { cat "$OUT/$1.log"; exit 1; }
}
# (with a second session, the counts at the end of each, the second's
# counting both)
counts()  { sed -n "s/.*pipelines: \([0-9]*\) built on the frame's thread.*/\1/p" "$OUT/$1.log"; }
built()   { counts "$1" | tail -n 1; }
in_play() { sed -n "s/.*frame's thread (\([0-9]*\) of them during play.*/\1/p" "$OUT/$1.log" | tail -n 1; }
behind()  { sed -n "s/.*, \([0-9]*\) on the core's own threads.*/\1/p" "$OUT/$1.log" | tail -n 1; }
same_frames()
{
   # $1 reference run, $2 run
   n=0
   for f in "$OUT/$1"/frame_*.ppm; do
      n=$((n + 1))
      if ! cmp -s "$f" "$OUT/$2/$(basename "$f")"; then
         echo "$2: $(basename "$f") differs from $1" >&2
         fail=1
      fi
   done
   [ "$n" -gt 0 ] || { echo "$1: no frames dumped" >&2; fail=1; }
}
list()  { ls "$1/Beetle PSX HW"/vulkan_pipeline_list_*.bin 2>/dev/null | head -n 1; }
blobs() { rm -f "$1/Beetle PSX HW"/vulkan_pipeline_cache_*.bin; }

lane()
{
   # $1 name, $2 options
   save="$OUT/save_$1"
   run "$1_cold" "$save" "$2"
   if [ -z "$(list "$save")" ]; then
      echo "$1: no pipeline list written" >&2
      fail=1
      return
   fi
   blobs "$save"
   run "$1_warm" "$save" "$2"
   cold=$(built "$1_cold"); warm=$(built "$1_warm")
   printf '%s: %s pipelines built on the frame thread cold, %s with the list (%s by the warm-up thread)\n' \
      "$1" "$cold" "$warm" "$(behind "$1_warm")"
   [ "$cold" -gt 0 ] || { echo "$1: the first run built no pipeline" >&2; fail=1; }
   [ "$warm" = 0 ] || { echo "$1: the frame thread still built $warm" >&2; fail=1; }
   same_frames "$1_cold" "$1_warm"
}

lane plain   "${P}_internal_resolution=1x"
lane scaled  "${P}_internal_resolution=2x;${P}_msaa=4x;${P}_filter=bilinear"
# a scale that is no power of two
lane odd     "${P}_internal_resolution=3x;${P}_msaa=2x"

# The first run of all.
python3 tools/vkhost/gen_semi_exe.py "$OUT/late.exe" late
while IFS='|' read -r name vars at; do
   mkdir -p "$OUT/save_ahead_$name"
   for time in first second; do
      VKHOST_PAUSE_AT=3 VKHOST_LOAD_PAUSE_MS=1500 VKHOST_PAUSE_QUIET=1 VKHOST_DUMP_INTERVAL=4 \
      VKHOST_SAVE_DIR="$OUT/save_ahead_$name" VKHOST_VARS="$vars" VKHOST_VARS_AT="$at" \
         tools/vkhost/vkhost "$CORE" "$OUT/late.exe" - 24 "$OUT/ahead_${name}_$time" \
         > "$OUT/ahead_${name}_$time.log" 2>&1 < /dev/null ||
         { cat "$OUT/ahead_${name}_$time.log"; exit 1; }
      grep -q " 0 validation errors" "$OUT/ahead_${name}_$time.log" \
         || { echo "ahead, $name: validation errors" >&2; fail=1; }
   done
   printf 'first run, %s: %s pipelines built on the frame thread in play (%s by the warm-up threads)\n' \
      "$name" "$(in_play "ahead_${name}_first")" "$(behind "ahead_${name}_first")"
   [ "$(in_play "ahead_${name}_first")" = 0 ] || { echo "ahead, $name: built in play" >&2; fail=1; }
   # what was drawn with went on the list, so the next run has it at once
   [ "$(built "ahead_${name}_second")" = 0 ] \
      || { echo "ahead, $name: the second run built $(built "ahead_${name}_second")" >&2; fail=1; }
   same_frames "ahead_${name}_first" "ahead_${name}_second"
done <<EOF
scaled|${P}_internal_resolution=2x
msaa|${P}_internal_resolution=2x;${P}_msaa=4x
15bit|${P}_internal_resolution=2x;${P}_color_format=16bit
effects|${P}_internal_resolution=4x|13:${P}_video_cable=composite;15:${P}_video_cable=rgb;17:${P}_video_cable=off;18:${P}_adaptive_smoothing=enabled;20:${P}_adaptive_smoothing=disabled;21:${P}_super_sampling=enabled
EOF

# Options changed in play: what is drawn with goes on until the pipelines
# of the change are made, and none is built on the frame's thread then
# either, nor on going back before they were. A larger frame has the
# frontend make its video anew, the device with it (grown*, native): what is
# drawn with is made in that restart.
python3 tools/vkhost/gen_semi_exe.py "$OUT/semi.exe"
while IFS='|' read -r name vars at; do
   VKHOST_PAUSE_AT=12 VKHOST_LOAD_PAUSE_MS=1500 VKHOST_PAUSE_QUIET=1 VKHOST_DUMP_INTERVAL=4 \
   VKHOST_SAVE_DIR="$(mktemp -d "$OUT/save_change.XXXXXX")" VKHOST_VARS="$vars" VKHOST_VARS_AT="$at" \
      tools/vkhost/vkhost "$CORE" "$OUT/semi.exe" - 24 "$OUT/change_$name" \
      > "$OUT/change_$name.log" 2>&1 < /dev/null || { cat "$OUT/change_$name.log"; exit 1; }
   grep -q " 0 validation errors" "$OUT/change_$name.log" \
      || { echo "change, $name: validation errors" >&2; fail=1; }
   printf 'changed in play, %s: %s pipelines built on the frame thread in play (%s by the warm-up threads)\n' \
      "$name" "$(in_play "change_$name")" "$(behind "change_$name")"
   [ "$(in_play "change_$name")" = 0 ] || { echo "change, $name: built in play" >&2; fail=1; }
done <<EOF
none|${P}_internal_resolution=2x|
grown|${P}_internal_resolution=2x|10:${P}_internal_resolution=4x
native|${P}_internal_resolution=1x|10:${P}_internal_resolution=4x
grown_msaa|${P}_internal_resolution=2x|10:${P}_internal_resolution=4x;10:${P}_msaa=4x
shrunk|${P}_internal_resolution=4x|10:${P}_internal_resolution=2x
msaa|${P}_internal_resolution=2x|10:${P}_msaa=4x
filter|${P}_internal_resolution=2x|10:${P}_filter=bilinear
msaa_back|${P}_internal_resolution=2x|10:${P}_msaa=4x;11:${P}_msaa=1x
filter_back|${P}_internal_resolution=2x|10:${P}_filter=bilinear;11:${P}_filter=nearest
EOF
same_frames change_none change_msaa_back
same_frames change_none change_filter_back
# (the change does come, once its pipelines are there)
for name in msaa filter; do
   cmp -s "$OUT/change_none/frame_0008.ppm" "$OUT/change_$name/frame_0008.ppm" \
      && ! cmp -s "$OUT/change_none/frame_0024.ppm" "$OUT/change_$name/frame_0024.ppm" \
      || { echo "change, $name: not drawn with after its pipelines were made" >&2; fail=1; }
done
# A thread that takes long over each: the frames go on as they were.
VKHOST_SLOW_PIPELINES=300 VKHOST_DUMP_INTERVAL=4 VKHOST_SAVE_DIR="$(mktemp -d "$OUT/save_change.XXXXXX")" \
VKHOST_PAUSE_AT=3 VKHOST_LOAD_PAUSE_MS=1500 VKHOST_PAUSE_QUIET=1 \
VKHOST_VARS="${P}_internal_resolution=2x" VKHOST_VARS_AT="10:${P}_filter=bilinear" \
   tools/vkhost/vkhost "$CORE" "$OUT/semi.exe" - 24 "$OUT/change_slow" > "$OUT/change_slow.log" 2>&1 < /dev/null \
   || { cat "$OUT/change_slow.log"; exit 1; }
[ "$(in_play change_slow)" = 0 ] || { echo "change, slow: built in play" >&2; fail=1; }
same_frames change_none change_slow

# A list written with MSAA off, then used at 4x and back: passes that
# differ only in sample count are told apart, so no pipeline is built for
# the other's pass (a validation error), and each setting's pipelines come
# from the list the second time.
for m in 1x 4x 4x_again 1x_again; do
   run "msaa_$m" "$OUT/save_msaa" "${P}_internal_resolution=1x;${P}_msaa=${m%_again}"
   grep -q " 0 validation errors" "$OUT/msaa_$m.log" \
      || { echo "msaa_$m: validation errors" >&2; fail=1; }
done
[ "$(built msaa_4x_again)" = 0 ] && [ "$(built msaa_1x_again)" = 0 ] \
   || { echo "msaa: the list did not hold both sample counts" >&2; fail=1; }
# A sample count above the device's falls back to the highest it has,
# past any between it does not have either (lavapipe: 16x over 8x to 4x),
# rather than looking for one forever.
if ! VKHOST_SAVE_DIR="$OUT/save_msaa16" VKHOST_VARS="${P}_internal_resolution=1x;${P}_msaa=16x" \
      timeout 300 tools/vkhost/vkhost "$CORE" "$OUT/frame.exe" - 10 "$OUT/msaa_16x" \
      > "$OUT/msaa_16x.log" 2>&1 \
   || ! grep -q " 0 validation errors" "$OUT/msaa_16x.log"; then
   echo "msaa_16x: did not finish clean" >&2
   tail -3 "$OUT/msaa_16x.log" >&2
   fail=1
fi

# A pipeline the driver fails to build (every third here): the draws that
# needed it are left out, never issued with no pipeline bound, and the
# run goes on clean.
rm -rf "$OUT/save_fail"
export VKHOST_FAIL_PIPELINES=3
RUN_FRAMES=30 run failing "$OUT/save_fail" "${P}_internal_resolution=2x"
unset VKHOST_FAIL_PIPELINES
grep -q " 0 validation errors" "$OUT/failing.log" \
   || { echo "failing: pipelines that failed to build were drawn with" >&2; fail=1; }
echo "pipelines failing to build: left out, clean"

# The device made again in the same process.
run session "$OUT/save_session" "${P}_internal_resolution=1x" "$OUT/frame.exe"
first=$(counts session | head -n 1); both=$(built session)
printf 'second session: %s pipelines built on the frame thread in the first, %s in the second\n' \
   "$first" $((both - first))
[ "$first" -gt 0 ] && [ "$both" = "$first" ] \
   || { echo "session: the second session built $((both - first)) on the frame thread" >&2; fail=1; }
same_frames session/next session

# Torn down one frame in, the warm-up thread still busy: a clean end, and
# the list kept.
PAUSE_MS=0 RUN_FRAMES=1 run early "$OUT/save_plain" "${P}_internal_resolution=1x"
grep -q " 0 validation errors" "$OUT/early.log" \
   || { echo "early: validation errors at teardown" >&2; fail=1; }
run after_early "$OUT/save_plain" "${P}_internal_resolution=1x"
[ "$(built after_early)" = 0 ] \
   || { echo "after_early: the list was lost" >&2; fail=1; }
echo "torn down one frame in: clean, list kept"

# A damaged list is ignored and replaced.
good="$(list "$OUT/save_plain")"
size=$(wc -c < "$good")
for damage in short byte version junk; do
   save="$OUT/save_$damage"
   mkdir -p "$save/Beetle PSX HW"
   bad="$save/Beetle PSX HW/$(basename "$good")"
   case $damage in
      short)   head -c $((size - 7)) "$good" > "$bad" ;;
      byte)    cp "$good" "$bad"
               printf '\377' | dd of="$bad" bs=1 seek=$((size / 2)) conv=notrunc 2>/dev/null ;;
      version) cp "$good" "$bad"
               printf '\377' | dd of="$bad" bs=1 seek=8 conv=notrunc 2>/dev/null ;;
      junk)    head -c "$size" /dev/urandom > "$bad" ;;
   esac
   run "damaged_$damage" "$save" "${P}_internal_resolution=1x"
   if ! grep -q "\[Vulkan pipeline list\] ignoring" "$OUT/damaged_$damage.log"; then
      echo "damaged_$damage: the list was not refused" >&2
      fail=1
   fi
   # (how many a first run builds itself is a race with the threads)
   [ "$(built "damaged_$damage")" -gt 0 ] \
      || { echo "damaged_$damage: built none, as with a list" >&2; fail=1; }
   same_frames plain_cold "damaged_$damage"
   run "repaired_$damage" "$save" "${P}_internal_resolution=1x"
   [ "$(built "repaired_$damage")" = 0 ] \
      || { echo "repaired_$damage: the rewritten list was not used" >&2; fail=1; }
   echo "damaged list ($damage): refused, replaced, used"
done

[ "$fail" = 0 ] && echo "pipeline_warm: ok" || { echo "pipeline_warm: FAILED" >&2; exit 1; }
