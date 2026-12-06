import struct
import sys

# The entry points the core's table of writes names: wo_stubs.S keeps them
# in this order, eight bytes each, at the start of the code.
ENTRIES = ("wo_entry_vsync", "wo_entry_flipwait", "wo_entry_skip",
           "wo_entry_flip", "wo_entry_hudlogic", "wo_entry_hud",
           "wo_entry_setpos", "wo_entry_track_in", "wo_entry_track_out",
           "wo_entry_objects", "wo_entry_mat")

code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)
if len(code) % 4:
    sys.exit("code is not whole words")
base = syms["wo_entry_vsync"]
for i, name in enumerate(ENTRIES):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)
# The game's own data ends at 0x801F7760 and its deepest stack word is
# 0x801F9CD0 (main -> 0x80047D30 -> 0x8004CA24 -> 0x8003D430 -> 0x80046B9C):
# the patch lies between them.
if syms["wo"] < 0x801F7760 or base + len(code) > 0x801F9CD0:
    sys.exit("the code is outside the free memory 0x801F7760..0x801F9CD0")

# The first version's words are never changed where they lie: what is
# added follows them (wo_stubs.S, .ext).
V1_WORDS, V1_CRC = 1508, 0x5CEA7C78
import zlib
if len(code) < 4 * V1_WORDS or zlib.crc32(code[:4 * V1_WORDS]) != V1_CRC:
    sys.exit("the first version's words have changed")
# and the second version's, wo_gate and wo_keywait after them
V2_WORDS, V2_CRC = 1531, 0x00A16A00
if len(code) < 4 * V2_WORDS or zlib.crc32(code[:4 * V2_WORDS]) != V2_CRC:
    sys.exit("the second version's words have changed")
EXT = ("wo_gate", "wo_keywait", "wo_flipwait2", "wo_mat2")

print("/* Made by build.sh from wo_fps.c and wo_stubs.S: do not edit. */")
print("#define WO_FPS_STATE 0x%08Xu" % syms["wo"])
print("#define WO_FPS_STATE_WORDS %uu" % ((base - syms["wo"]) // 4))
print("#define WO_FPS_CODE 0x%08Xu" % base)
for name in EXT:
    print("#define %s (WO_FPS_CODE + 0x%Xu)" % (name.upper(), syms[name] - base))
print("static const uint32_t wo_fps_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
