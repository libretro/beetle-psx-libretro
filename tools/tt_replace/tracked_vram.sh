#!/bin/sh
# What the texture tracker knows of VRAM, through the Vulkan and the
# OpenGL renderer, headless (lavapipe and llvmpipe work). Content is
# gen_clut_exe.py swap: a palette and a page's first half sent once, its
# second half every fourth frame, one of two in turns. Checks:
#   - what is sent before the first frame ends is tracked, its palette
#     with it: every dump is named by the palette's hash and has colour;
#   - so is a palette sent long before tracking is turned on in play;
#   - with a pack for all of it, the pack is used from the start, loaded
#     as it is drawn or (the default) ahead, and the picture changes as
#     the page does;
#   - under run-ahead with managed states it is, frame for frame, the one
#     of normal play;
#   - with ordinary states, which hold VRAM's pixels alone (rewind,
#     netplay, run-ahead on a second instance), the same rects have their
#     replacements after a load, and what a load puts in VRAM is not
#     dumped as the game's;
#   - so have those of a state loaded as a session begins, whose textures
#     an earlier session with the pack saw sent.
#
# Usage (from the repository root, after a HAVE_HW=1 build):
#   sh tools/tt_replace/tracked_vram.sh [core.so]
set -e
cd "$(dirname "$0")/../.."
CORE="${1:-./mednafen_psx_hw_libretro.so}"
case "$CORE" in /*) ;; *) CORE="$PWD/$CORE" ;; esac
OUT=/tmp/tt_tracked_vram
P=beetle_psx_hw
T="${P}_track_textures=enabled"
D="${P}_dump_textures=enabled;${P}_replace_textures=disabled"
R="${P}_dump_textures=disabled;${P}_replace_textures=enabled"
export VKHOST_SYSTEM_DIR="$OUT/sys" GLHOST_SYSTEM_DIR="$OUT/sys" GLHOST_SAVE_DIR="$OUT/sys"
FRAMES=60
RES=2x
STATE=-

make -s -C tools/vkhost vkhost
make -s -C tools/glhost glhost
rm -rf "$OUT"
mkdir -p "$OUT/sys"

# run <renderer> <content dir> <name> <options> [host environment...]
run()
{
   api=$1; dir=$2; name=$3; vars="$4;${P}_internal_resolution=$RES"
   shift 4
   mkdir -p "$OUT/$api/$dir" "$OUT/$api/$name"
   test -f "$OUT/$api/$dir/hd.exe" \
      || python3 tools/tt_replace/gen_clut_exe.py "$OUT/$api/$dir/hd.exe" swap > /dev/null
   if [ "$api" = vk ]; then
      env "$@" HOST_VARIABLE_SIZE=1 VKHOST_DUMP_INTERVAL=1 \
         VKHOST_VARS="${P}_renderer=hardware_vk;$vars" \
         tools/vkhost/vkhost "$CORE" "$OUT/$api/$dir/hd.exe" "$STATE" "$FRAMES" "$OUT/$api/$name"
   else
      env "$@" HOST_VARIABLE_SIZE=1 GLHOST_FRAMEHASH=1 \
         GLHOST_VARS="${P}_renderer=hardware_gl;$vars" \
         tools/glhost/glhost "$CORE" "$OUT/$api/$dir/hd.exe" "$STATE" "$FRAMES" "$OUT/$api/$name"
   fi > "$OUT/$api/$name.log" 2>&1 || { tail -20 "$OUT/$api/$name.log"; exit 1; }
   if [ "$api" = vk ]; then
      (cd "$OUT/$api/$name" && md5sum frame_*.ppm | cut -d' ' -f1)
   else
      sed -n 's/.*frame [0-9]* hash \([0-9a-f]*\)$/\1/p' "$OUT/$api/$name.log"
   fi > "$OUT/$api/$name.hash"
}

for api in vk gl; do
   if [ $api = vk ]; then AT=VKHOST_VARS_AT; else AT=GLHOST_VARS_AT; fi
   run $api start start "$T;$D"
   run $api late late "${P}_track_textures=disabled;$D" "$AT=13:$T"
   python3 tools/tt_replace/make_pack.py "$OUT/$api/start/hd-texture-dump" \
      "$OUT/$api/start/hd-texture-replacements" > /dev/null
   run $api start eager "$T;$R;${P}_hd_caching_method=eager"
   H="$T;$R;${P}_hd_caching_method=lazy_sync"
   run $api start lazy_sync "$H"
   if [ $api = vk ]; then
      run $api start lazy_sync_1 "$H" VKHOST_RUNAHEAD=1 VKHOST_LIFETIME=1
      run $api start lazy_sync_2 "$H" VKHOST_RUNAHEAD=2 VKHOST_LIFETIME=1
      ORDINARY="VKHOST_RUNAHEAD=1"
   else
      run $api start lazy_sync_0 "$H" GLHOST_PREEMPT=2 GLHOST_LIFETIME=1
      ORDINARY="GLHOST_PREEMPT=2"
   fi
   # (a state has the picture at 1x, drawn by the software renderer: what
   # shows of it through transparent texels is without the replacements)
   RES="1x(native)"
   run $api start native_1x "$T;${P}_dump_textures=disabled;${P}_replace_textures=disabled"
   if [ $api = vk ]; then
      run $api start plain_1x "$H" VKHOST_SAVE_STATE="$OUT/22.state:22"
   else
      run $api start plain_1x "$H"
   fi
   # (the hosts dump the last frame: this one has the page's other half)
   FRAMES=56
   run $api start other_1x "$H"
   FRAMES=60
   STATE="$OUT/22.state"
   run $api start loaded "$H"
   run $api start loaded_eager "$T;$R;${P}_hd_caching_method=eager"
   STATE=-
   run $api start ordinary "$H" $ORDINARY
   run $api again again "$T;$D" $ORDINARY
   RES=2x
done

python3 - "$OUT" <<'EOF'
import os, struct, sys, zlib
out = sys.argv[1]; ok = True
def fail(s):
    global ok
    print('FAIL: ' + s); ok = False
def shows(path):
    # an RGBA PNG with anything but transparent texels
    b = open(path, 'rb').read(); at = 8; z = b''
    while at < len(b):
        n, t = struct.unpack('>I4s', b[at:at + 8])
        if t == b'IDAT': z += b[at + 8:at + 8 + n]
        at += 12 + n
    return any(zlib.decompress(z))
def lines(api, name): return open('%s/%s/%s.hash' % (out, api, name)).read().split()
# What is loaded ahead comes when it does: its last frames are looked at.
WARM = {'lazy_sync': 10, 'eager': -8}
for api, runs in (('vk', (('_1', 1), ('_2', 2))), ('gl', (('_0', 0),))):
    dumps = {}
    for run, want in (('start', 3), ('late', 2)):
        d = '%s/%s/%s/hd-texture-dump' % (out, api, run)
        dumps[run] = sorted(os.listdir(d)) if os.path.isdir(d) else []
        if len(dumps[run]) != want:
            fail('%s: %s dumped %s, %d expected' % (api, run, dumps[run], want))
        for f in dumps[run]:
            if not shows(os.path.join(d, f)):
                fail('%s: %s dumped %s blank' % (api, run, f))
    pal = set(f.split('-')[1] for r in dumps for f in dumps[r])
    if len(pal) != 1:
        fail('%s: one palette dumped as %s' % (api, sorted(pal)))
    native = lines(api, 'start')
    for m in ('lazy_sync', 'eager'):
        late = lines(api, m)[WARM[m]:]
        if set(late) & set(native):
            fail('%s: %s shows native pictures' % (api, m))
        if len(set(late)) != 2:
            fail('%s: %s shows %d pictures, not 2' % (api, m, len(set(late))))
    plain = lines(api, 'lazy_sync')
    for suffix, ahead in runs:
        other = lines(api, 'lazy_sync' + suffix)
        want  = range(WARM['lazy_sync'], len(plain) - ahead)
        same  = sum(other[i] == plain[i + ahead] for i in want)
        print('%s: %s: %d/%d frames as in normal play'
              % (api, 'run-ahead %d' % ahead if ahead else 'preemptive', same, len(want)))
        if same != len(want): fail('%s: %s differs' % (api, suffix))
def picture(api, name, i):
    b = open('%s/%s/%s/frame_%04d.ppm' % (out, api, name, i), 'rb').read()
    return b[-320 * 240 * 3:]
def wrong(a, b):
    # texels off by more than a state's 5 bits a colour round
    return sum(max(abs(x - y) for x, y in zip(a[k:k + 3], b[k:k + 3])) > 8
               for k in range(0, len(a), 3)) / (len(a) / 3.0)
for api, ahead in (('vk', 1), ('gl', 0)):
    d = '%s/%s/again/hd-texture-dump' % (out, api)
    first = sorted(os.listdir('%s/%s/start/hd-texture-dump' % (out, api)))
    if sorted(os.listdir(d)) != first:
        fail('%s: with ordinary states dumped %s, not %s' % (api, sorted(os.listdir(d))[:6], first))
    for i in (30, 60 - 10 * ahead):   # (glhost dumps these)
        want = picture(api, 'plain_1x', i + ahead)
        off  = wrong(picture(api, 'ordinary', i), want)
        hd   = wrong(picture(api, 'native_1x', i + ahead), want)
        print('%s: ordinary states, frame %d: %.1f%% off normal play (native is %.1f%% off)'
              % (api, i, 100 * off, 100 * hd))
        if off > 0.1 or hd < 0.8: fail('%s: ordinary states lose replacements' % api)
    two = [picture(api, 'plain_1x', 60), picture(api, 'other_1x', 56)]
    if wrong(*two) < 0.2: fail('%s: the page is the same at frames 56 and 60' % api)
    for name in ('loaded', 'loaded_eager'):
        off = min(wrong(picture(api, name, 60), p) for p in two)
        print('%s: %s as a session begins: %.1f%% off normal play' % (api, name, 100 * off))
        if off > 0.1: fail('%s: %s lacks replacements' % (api, name))
sys.exit(0 if ok else 1)
EOF
echo "tracked_vram: PASS"
