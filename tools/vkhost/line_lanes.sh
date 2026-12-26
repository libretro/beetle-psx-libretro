#!/bin/sh
# Line lane for the Vulkan renderer, run headless through vkhost (lavapipe
# works): at 1x, lines are to have the console's pixels, those of
# gen_line_exe.py, whatever PGXP is set to.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/vkhost/line_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
P=beetle_psx_hw
FRAMES=60

make -s -C tools/vkhost vkhost
python3 tools/vkhost/gen_line_exe.py "$OUT/line.exe" "$OUT/line.ppm"
mkdir "$OUT/system"

fail=0
for mode in disabled "memory only" "memory + CPU"; do
   rm -rf "$OUT/run"
   mkdir "$OUT/run"
   VKHOST_SYSTEM_DIR="$OUT/system" VKHOST_DUMP_INTERVAL=$FRAMES \
   VKHOST_VARS="${P}_renderer=hardware_vk;${P}_color_format=24bit;${P}_pgxp_mode=$mode" \
      tools/vkhost/vkhost "$CORE" "$OUT/line.exe" - "$FRAMES" "$OUT/run" \
      > "$OUT/log" 2>&1 || { cat "$OUT/log"; exit 1; }
   python3 - "$OUT/line.ppm" "$OUT/run" "$mode" <<'EOF' || fail=1
import glob, sys
def read(path):
    kind, size, top, data = open(path, 'rb').read().split(b'\n', 3)
    return tuple(map(int, size.split())), data
size, want = read(sys.argv[1])
got_size, got = read(sorted(glob.glob(sys.argv[2] + '/*.ppm'))[-1])
if got_size != size:
    print('FAIL PGXP %s: %dx%d' % ((sys.argv[3],) + got_size)); sys.exit(1)
bad = sum(any(a >> 3 != b >> 3 for a, b in zip(want[i:i + 3], got[i:i + 3]))
          for i in range(0, len(want), 3))
print('%s PGXP %s: %d pixels are not the console\'s' % ('FAIL' if bad else 'ok  ', sys.argv[3], bad))
sys.exit(bad != 0)
EOF
done
exit $fail
