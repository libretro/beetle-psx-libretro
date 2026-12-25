#!/bin/sh
# Temporal upscaler lanes for the Vulkan renderer: vkhost offers the core
# a frontend upscaler (VKHOST_UPSCALER) over gen_motion_exe.py's scene and
# check.py checks what the core hands it: inputs with every frame, the
# Halton jitter, motion vectors that take each changed pixel back to where
# the frame before had it, the transparency mask on the translucent quad
# only and depth on what is drawn (PGXP's on the GTE triangles in the
# pgxp lanes, drawn with PGXP on, on the interpreter and on lightrec;
# the smooth lane has adaptive smoothing on; the windows lane draws one
# thing through another drawing area, a window of the buffer; the texels
# lane has something move behind see-through texels, and a triangle in
# perspective come nearer; the lace lane has 480 lines, interlaced, drawn
# and shown in one buffer; the halves lanes draw a picture over two
# frames, as they are and with one and two frames of run-ahead). The core must ask for the upscaler in
# retro_load_game, draw at the factor the request fits (2x for 640x480,
# 1x for 320x240, 4x for 1280x960, whatever Internal GPU Resolution says)
# without the frontend's video ever being reinitialised for it (a factor
# change rebuilds the renderer in place: the switch lane; from the first
# frame even where the core's pipelines build slowly: the 4x_slow lane;
# nor for a rate
# change: the rate lane, nor for an Internal GPU Resolution change: the
# resolution lane), and, as the
# other Vulkan paths, create no Vulkan objects once warm.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/upscaler/lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/vk_upscaler
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=90
FIRST=60
LIMIT=8

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/upscaler/gen_motion_exe.py "$OUT/motion.exe"
python3 tools/upscaler/gen_motion_exe.py "$OUT/windows.exe" windows
python3 tools/upscaler/gen_motion_exe.py "$OUT/texels.exe" texels
python3 tools/upscaler/gen_motion_exe.py "$OUT/halves.exe" halves
python3 tools/upscaler/gen_motion_exe.py "$OUT/lace.exe" lace

fail=0
# name|request|resolution option|expected drawing line|check flags|more options
while IFS='|' read -r name request res expect flags vars envs; do
   [ -n "$name" ] || continue
   mkdir -p "$OUT/$name"
   content=motion
   case "$name" in windows|texels|lace) content=$name ;; halves*) content=halves ;; esac
   env $envs VKHOST_UPSCALER="$request" VKHOST_UPSCALER_LOG="$OUT/$name/upscaler.txt" \
      VKHOST_DUMP_INTERVAL=1 VKHOST_DUMP_RAW=1 \
      VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=$res;${P}_msaa=2x$vars" \
      tools/vkhost/vkhost "$CORE" "$OUT/$content.exe" - "$FRAMES" "$OUT/$name" \
      > "$OUT/$name.log" 2>&1 || { cat "$OUT/$name.log"; exit 1; }
   if ! grep -q "asked for in retro_load_game 1" "$OUT/$name.log"; then
      echo "$name: the core did not ask for the upscaler in retro_load_game" >&2
      fail=1
   fi
   if ! grep -q "Temporal upscaler: drawing at $expect" "$OUT/$name.log"; then
      echo "$name: the core did not say it draws at $expect" >&2
      grep "Temporal upscaler" "$OUT/$name.log" >&2 || true
      fail=1
   fi
   # drawn at the factor from the first frame, not once a build catches up
   size=${expect#*, }
   other=$(awk -v s="$size" '$2 != s { print $1 ": " $2; exit }' "$OUT/$name/upscaler.txt")
   if [ -n "$other" ]; then
      echo "$name: frame $other, want $size from the first frame" >&2
      fail=1
   fi
   if ! python3 tools/upscaler/check.py "$OUT/$name" "$OUT/$name/upscaler.txt" "$FIRST" "$FRAMES" $flags \
         > "$OUT/$name.check" 2>&1; then
      cat "$OUT/$name.check"
      echo "$name: check.py failed" >&2
      fail=1
   fi
   n=$(sed -n 's/.*steady state: \([0-9]*\) Vulkan objects.*/\1/p' "$OUT/$name.log")
   printf '%-8s %s objects created in the last %d frames\n' "$name" "${n:-?}" $((FRAMES / 2))
   if [ -z "$n" ] || [ "$n" -gt "$LIMIT" ]; then
      fail=1
   fi
   if ! grep -q " 0 validation errors" "$OUT/$name.log"; then
      echo "$name: Vulkan validation errors" >&2
      fail=1
   fi
   # the factor is the renderer's business: the frontend's video is
   # never reinitialised for it
   if grep -q "context reset" "$OUT/$name.log"; then
      echo "$name: the upscaler's factor reinitialised the frontend's video" >&2
      fail=1
   fi
done <<LANES
2x|640,480|4x|2x, 640x480|--scene
1x|320,240,160,120,640,480|2x|1x, 320x240|--scene
4x|1280,960|1x|4x, 1280x960|--scene
4x_slow|1280,960|1x|4x, 1280x960|--scene||VKHOST_SLOW_PIPELINES=200
pgxp|640,480|2x|2x, 640x480|--scene --gte-depth 0.5|;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled
lightrec|640,480|2x|2x, 640x480|--scene --gte-depth 0.5|;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled;${P}_cpu_dynarec=execute
windows|640,480|2x|2x, 640x480|--scene
texels|640,480|2x|2x, 640x480|--scene --texels|;${P}_pgxp_mode=memory only;${P}_pgxp_texture=enabled
lace|640,960|2x|2x, 640x960|--scene
halves|640,480|2x|2x, 640x480|--scene --repeats
halves_1|640,480|2x|2x, 640x480|--scene --repeats||VKHOST_RUNAHEAD=1 VKHOST_LIFETIME=1 HOST_VARIABLE_SIZE=1
halves_2|640,480|2x|2x, 640x480|--scene --repeats||VKHOST_RUNAHEAD=2 VKHOST_LIFETIME=1 HOST_VARIABLE_SIZE=1
smooth|640,480|4x|2x, 640x480|--scene --tolerance 8 --halo 2|;${P}_adaptive_smoothing=enabled
LANES

# the request changes mid-run (the output did): the core moves from 2x to
# 4x in place, with no frontend reinit, and keeps handing inputs over (once
# the warm-up threads have built what it draws with at 4x)
mkdir -p "$OUT/switch"
VKHOST_PAUSE_AT=42 VKHOST_LOAD_PAUSE_MS=1000 VKHOST_PAUSE_QUIET=1 \
VKHOST_UPSCALER="640,480" VKHOST_UPSCALER_AT="40:1280,960" VKHOST_UPSCALER_LOG="$OUT/switch/upscaler.txt" \
   VKHOST_DUMP_INTERVAL=1 VKHOST_DUMP_RAW=1 \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=2x;${P}_msaa=2x" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - "$FRAMES" "$OUT/switch" > "$OUT/switch.log" 2>&1 || { cat "$OUT/switch.log"; exit 1; }
if ! grep -q "drawing at 2x, 640x480" "$OUT/switch.log" || ! grep -q "drawing at 4x, 1280x960" "$OUT/switch.log" \
      || grep -q "context reset" "$OUT/switch.log" || ! grep -q " 0 validation errors" "$OUT/switch.log"; then
   echo "switch: the core did not move from 2x to 4x in place" >&2
   grep "Temporal upscaler\|context reset\|validation errors" "$OUT/switch.log" >&2 || true
   fail=1
fi
if ! python3 tools/upscaler/check.py "$OUT/switch" "$OUT/switch/upscaler.txt" "$FIRST" "$FRAMES" --scene > "$OUT/switch.check" 2>&1; then
   cat "$OUT/switch.check"
   echo "switch: check.py failed after the switch" >&2
   fail=1
fi

# a rate change while the upscaler draws at less than the options say
# (the interlacing toggling the rate, here the option): the maximum size
# the frontend has is the options', so its video is not reinitialised
mkdir -p "$OUT/rate"
VKHOST_UPSCALER="1280,960" \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=8x;${P}_core_timing_fps=auto_toggle" \
   VKHOST_VARS_AT="40:${P}_core_timing_fps=force_interlaced;60:${P}_core_timing_fps=force_progressive" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 80 "$OUT/rate" > "$OUT/rate.log" 2>&1 || { cat "$OUT/rate.log"; exit 1; }
if ! grep -q "drawing at 4x, 1280x960" "$OUT/rate.log" || grep -q "context reset" "$OUT/rate.log"; then
   echo "rate: a rate change reinitialised the frontend's video" >&2
   grep "Temporal upscaler\|context reset" "$OUT/rate.log" >&2 || true
   fail=1
fi

# Internal GPU Resolution changed while running, below the largest frame
# the frontend has been told of: the maximum size stays, so its video is
# not reinitialised (that makes the device and every pipeline again), and
# the new configuration's programs
# are made first, the renderer rebuilt once the warm-up thread has their
# pipelines: the frames go on meanwhile, none waiting for a build (no long
# frame spends more than half a second outside pipelines built on the
# frame's own thread and waits for the GPU), and the new scales are drawn.
# The maximum size is that of the resolution the game starts at, not of
# the highest there is: a frontend allocates its shader passes after it.
rm -rf "$OUT/resolution" "$OUT/resolution_save"
mkdir -p "$OUT/resolution" "$OUT/resolution_save"
VKHOST_SAVE_DIR="$OUT/resolution_save" VKHOST_DUMP_INTERVAL=10 VKHOST_VARS_SETTLE=500 \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=4x" \
   VKHOST_VARS_AT="20:${P}_internal_resolution=2x;35:${P}_super_sampling=enabled;50:${P}_super_sampling=disabled;120:${P}_internal_resolution=4x" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 220 "$OUT/resolution" > "$OUT/resolution.log" 2>&1 || { cat "$OUT/resolution.log"; exit 1; }
# (each long frame's time less its pipeline builds, CD and AV info change,
# and the time it waited for the GPU to finish an earlier frame, which
# vkhost reports right after: a software GPU can take long over a frame
# at a new scale, and that holds no build up)
stall=$(sed -n -e 's/^Frame took \([0-9]*\) ms: \([0-9]*\) ms building .* \([0-9]*\) ms waiting for the CD, \([0-9]*\) ms in.*/T \1 \2 \3 \4/p' \
      -e 's/^\[vkhost\] frame [0-9]*: \([0-9]*\) ms of it waiting for the GPU$/G \1/p' \
   "$OUT/resolution.log" | awk '
      function done() { if (have && o > m) m = o; have = 0 }
      $1 == "T" { done(); o = $2 - $3 - $4 - $5; have = 1; next }
      $1 == "G" { if (have) o -= $2; done() }
      END { done(); print m + 0 }')
if grep -q "context reset\|above the maximum size" "$OUT/resolution.log" \
   || ! grep -q "maximum size 2800x2304" "$OUT/resolution.log" \
   || ! grep -q "frame_01[01][0-9].ppm (640x480" "$OUT/resolution.log" \
   || ! grep -q "frame_0220.ppm (1280x960" "$OUT/resolution.log" \
   || [ "$stall" -gt 500 ]; then
   echo "resolution: the maximum size is not the starting resolution's, a resolution change within it reinitialised the frontend's video, waited ${stall} ms in a frame, or was not drawn" >&2
   grep "maximum size\|context reset\|Frame took\|(640x480\|frame_0220" "$OUT/resolution.log" >&2 || true
   fail=1
fi

# A frame larger than any before: the frontend is told the new maximum
# size before the frame (its video reinitialised once, there), and no
# frame is ever above the maximum it has. Supersampling's frames are 1x
# whatever the resolution, so 8x under it raises nothing until it is off.
rm -rf "$OUT/raise" "$OUT/raise_save"
mkdir -p "$OUT/raise" "$OUT/raise_save"
VKHOST_SAVE_DIR="$OUT/raise_save" VKHOST_DUMP_INTERVAL=10 VKHOST_VARS_SETTLE=500 \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=1x" \
   VKHOST_VARS_AT="20:${P}_internal_resolution=4x;60:${P}_super_sampling=enabled;80:${P}_internal_resolution=8x;110:${P}_super_sampling=disabled" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 160 "$OUT/raise" > "$OUT/raise.log" 2>&1 || { cat "$OUT/raise.log"; exit 1; }
if ! grep -q "maximum size 700x576" "$OUT/raise.log" \
   || [ "$(grep -c "context reset" "$OUT/raise.log")" != 2 ] \
   || ! grep -q "(max 2800x2304): context reset" "$OUT/raise.log" \
   || ! grep -q "(max 5600x4608): context reset" "$OUT/raise.log" \
   || grep -q "above the maximum size" "$OUT/raise.log" \
   || ! grep -q "frame_0050.ppm (1280x960" "$OUT/raise.log" \
   || ! grep -q "frame_0100.ppm (320x240" "$OUT/raise.log" \
   || ! grep -q "frame_0160.ppm (2560x1920" "$OUT/raise.log"; then
   echo "raise: the maximum size did not start at 1x, was not raised once for each larger frame, or a frame was above it" >&2
   grep "maximum size\|context reset\|frame_0050\|frame_0100\|frame_0160" "$OUT/raise.log" >&2 || true
   fail=1
fi

# a state the user loads (every frame here): the history starts over
mkdir -p "$OUT/load"
VKHOST_RELOAD=1 HOST_VARIABLE_SIZE=1 VKHOST_UPSCALER="640,480" VKHOST_UPSCALER_LOG="$OUT/load/upscaler.txt" \
   VKHOST_VARS="${P}_renderer=hardware_vk" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 30 "$OUT/load" > "$OUT/load.log" 2>&1 || { cat "$OUT/load.log"; exit 1; }
if [ "$(awk '$1 > 10 && $7 % 16 >= 8' "$OUT/load/upscaler.txt" | wc -l)" -lt 19 ]; then
   echo "load: the history did not start over with a loaded state" >&2
   fail=1
fi

# the upscaler switched on in play, with nothing of an earlier session on
# disk: its pass's pipelines were made with the others, on the core's own
# threads, and not in the frame that is the first to need them
rm -rf "$OUT/on" "$OUT/on_save"
mkdir -p "$OUT/on" "$OUT/on_save"
VKHOST_SAVE_DIR="$OUT/on_save" VKHOST_PAUSE_AT=40 VKHOST_LOAD_PAUSE_MS=1500 VKHOST_PAUSE_QUIET=1 \
VKHOST_UPSCALER="1050,700,1000,650,1100,750" VKHOST_UPSCALER_AT="50:640,480" VKHOST_UPSCALER_LOG="$OUT/on/upscaler.txt" \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=2x" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 70 "$OUT/on" > "$OUT/on.log" 2>&1 || { cat "$OUT/on.log"; exit 1; }
if ! grep -q "drawing at 2x, 640x480" "$OUT/on.log" || ! grep -q "(0 of them during play)" "$OUT/on.log"; then
   echo "on: the upscaler switched on in play had pipelines built in a frame" >&2
   grep "Temporal upscaler\|pipelines:" "$OUT/on.log" >&2 || true
   fail=1
fi

# a request no factor fits (320x240: 3x is 960x720, 4x 1280x960): the
# core says so and renders as the options say
mkdir -p "$OUT/unfit"
VKHOST_UPSCALER="1050,700,1000,650,1100,750" VKHOST_UPSCALER_LOG="$OUT/unfit/upscaler.txt" \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_internal_resolution=2x" \
   tools/vkhost/vkhost "$CORE" "$OUT/motion.exe" - 30 "$OUT/unfit" > "$OUT/unfit.log" 2>&1 || { cat "$OUT/unfit.log"; exit 1; }
if ! grep -q "no factor of 320x240 fits" "$OUT/unfit.log" || ! grep -q " none$" "$OUT/unfit/upscaler.txt"; then
   echo "unfit: a request no factor fits was not said, or got inputs" >&2
   fail=1
fi

exit $fail
