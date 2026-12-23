#!/bin/sh
# Texture edge lanes for the Vulkan renderer, run headless through vkhost
# (lavapipe works). A draw tells the framebuffer atlas which VRAM words
# its texture is sampled from; a draw that samples what the open render
# pass has drawn ends that pass. The words must be the ones sampled, no
# more and no fewer. Content is gen_edge_exe.py: a 4 or 8 bpp texture
# ending in VRAM's last column, the column after which is column 0, in
# the framebuffer.
#   - sprites sampling that texture while the framebuffer is drawn, and
#     nothing drawing to the texture: the frame is one render pass and
#     its scanout, not a pass for every sprite;
#   - a column drawn to and sampled in the same frame, the last the
#     sprite samples and the first of its block in the atlas, at 4 and at
#     8 bpp: the sprite shows what this frame drew, as it does with the
#     column moved inside a block - every frame the same picture as that
#     one - and the picture follows the frame;
#   - at native resolution and at 2x;
#   - a semi-transparent texture under each texture filter: the soft edge
#     a filter gives it blends as the rest of it does. No pixel is the
#     texture's own colour, as when the edge was drawn as opaque;
#   - the validation layer reports nothing.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/rhi_coherence/texel_edge_lanes.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/rhi_texel_edge_lanes
SYS=/tmp/vkhost_sys
P=beetle_psx_hw
FRAMES=60
BASE="${P}_renderer=hardware_vk;${P}_pgxp_mode=disabled;${P}_color_format=24bit;${P}_filter=nearest"

make -s -C tools/vkhost vkhost
rm -rf "$OUT"
mkdir -p "$OUT" "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/pass.exe" pass
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/read.exe" read
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/read_inner.exe" read inner
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/read8.exe" read8
python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/read8_inner.exe" read8 inner

for res in native 2x; do
   scale=2x
   [ "$res" = 2x ] || scale="1x(native)"
   for way in pass read read_inner read8 read8_inner; do
      # (a save directory each: the pipeline list of one run is not the
      # next one's to build)
      mkdir -p "$OUT/save_${res}_$way"
      VKHOST_DUMP_INTERVAL=1 VKHOST_SAVE_DIR="$OUT/save_${res}_$way" \
      VKHOST_VARS="$BASE;${P}_internal_resolution=$scale" \
         tools/vkhost/vkhost "$CORE" "$OUT/$way.exe" - "$FRAMES" "$OUT/${res}_$way" \
         > "$OUT/${res}_$way.log" 2>&1 || { tail -20 "$OUT/${res}_$way.log"; exit 1; }
   done
done

python3 tools/rhi_coherence/gen_edge_exe.py "$OUT/soft.exe" soft
FILTERS="nearest SABR xBR bilinear 3-point JINC2"
for f in $FILTERS; do
   mkdir -p "$OUT/save_soft_$f"
   VKHOST_SAVE_DIR="$OUT/save_soft_$f" \
   VKHOST_VARS="$BASE;${P}_filter=$f;${P}_internal_resolution=2x" \
      tools/vkhost/vkhost "$CORE" "$OUT/soft.exe" - 30 "$OUT/soft_$f" \
      > "$OUT/soft_$f.log" 2>&1 || { tail -20 "$OUT/soft_$f.log"; exit 1; }
done

python3 - "$OUT" "$FRAMES" $FILTERS <<'PY'
import re, sys
out, frames = sys.argv[1], int(sys.argv[2])
half = frames // 2
def frame(run, i): return open('%s/%s/frame_%04d.ppm' % (out, run, i), 'rb').read()
def log(run): return open('%s/%s.log' % (out, run)).read()
def passes(run): return int(re.search(r'(\d+) render passes begun', log(run)).group(1))
def errors(run): return int(re.search(r'(\d+) validation errors', log(run)).group(1))
ok = True
for res in ('native', '2x'):
    run = '%s_pass' % res
    n = passes(run)
    print('%-6s pass : %d render passes in %d frames; %d validation errors'
          % (res, n, frames - half, errors(run)))
    ok &= n <= 3 * (frames - half) and errors(run) == 0
    for way in ('read', 'read8'):
        e, i = '%s_%s' % (res, way), '%s_%s_inner' % (res, way)
        fe = [frame(e, k) for k in range(half, frames + 1)]
        differ = [k for k in range(half, frames + 1) if frame(i, k) != fe[k - half]]
        pictures = len(set(fe))
        print('%-6s %-5s: %d of %d frames differ from the column inside its block; '
              '%d pictures; %d validation errors'
              % (res, way, len(differ), len(fe), pictures, errors(e) + errors(i)))
        if differ:
            print('%-6s %-5s: frames that differ: %s' % (res, way, differ[:16]))
        ok &= not differ and pictures >= 3 and errors(e) + errors(i) == 0
for f in sys.argv[3:]:
    d = open('%s/soft_%s/frame_0030.ppm' % (out, f), 'rb').read()
    d = d[d.index(b'\n255\n') + 5:]
    px = [d[i:i + 3] for i in range(0, len(d) - 2, 3)]
    # the grey behind is 128: a blend keeps at least half its green
    grey  = sum(p[1] >= 40 and p[0] == p[1] == p[2] for p in px)
    red   = sum(p[1] < 40 and p[0] > 80 for p in px)
    blend = sum(p[1] >= 40 and p[0] != p[1] for p in px)
    print('soft edge %-8s: %d pixels blended, %d drawn as opaque; %d validation errors'
          % (f, blend, red, errors('soft_%s' % f)))
    ok &= blend > 1000 and grey > 1000 and red == 0 and errors('soft_%s' % f) == 0
print('texel_edge_lanes: %s' % ('PASS' if ok else 'FAIL'))
sys.exit(0 if ok else 1)
PY
