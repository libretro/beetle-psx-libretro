import os
import struct
import sys

# a version other than SCUS-94300 names its words with a prefix of its own
MACRO = os.environ.get("RR_MACRO", "RR_")
ARRAY = os.environ.get("RR_ARRAY", "rr_")

# The entry points the core's table of writes names: rr_stubs.S keeps them
# in this order, eight bytes each, at the start of the code.
ENTRIES = ("rr_entry_vsync", "rr_entry_wait", "rr_entry_pad", "rr_entry_cd",
           "rr_entry_sound", "rr_entry_dispatch", "rr_entry_track1",
           "rr_entry_track2", "rr_entry_scenery1", "rr_entry_scenery2",
           "rr_entry_spin", "rr_entry_swing", "rr_entry_window",
           "rr_entry_galaxian", "rr_entry_galrand", "rr_entry_stream",
           "rr_entry_rotor", "rr_entry_name_ring", "rr_entry_name_back",
           "rr_entry_name_view", "rr_entry_name_wave", "rr_entry_name_tilt",
           "rr_entry_roll")

code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)
if len(code) % 4:
    sys.exit("code is not whole words")
base = syms["rr_entry_vsync"]
for i, name in enumerate(ENTRIES):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)

print("/* Made by build.sh from rr_fps.c and rr_stubs.S: do not edit. */")
print("#define " + MACRO + "FPS_STATE 0x%08Xu" % syms["rr"])
print("#define " + MACRO + "FPS_STATE_WORDS %uu" % ((base - syms["rr"]) // 4))
print("#define " + MACRO + "FPS_CODE 0x%08Xu" % base)
print("static const uint32_t " + ARRAY + "fps_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
