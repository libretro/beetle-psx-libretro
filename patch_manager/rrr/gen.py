import os
import struct
import sys

MACRO = os.environ.get("RRR_MACRO", "RRR_")
ARRAY = os.environ.get("RRR_ARRAY", "rrr_")

# The entry points the core's table of writes names: rrr_stubs.S keeps them
# in this order, eight bytes each, at the start of the code; the calls that
# draw follow, eight bytes each, and after them the entries of LATER.
ENTRIES = ("rr_entry_vsync", "rr_entry_wait", "rr_entry_pad", "rr_entry_cd",
           "rr_entry_music", "rr_entry_time", "rr_entry_dispatch",
           "rr_entry_spin", "rr_entry_swing", "rr_entry_rotor",
           "rr_entry_stream", "rr_entry_calls")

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
# after the 22 calls that draw
LATER = ("rr_entry_galaxian",)
for i, name in enumerate(LATER):
    if syms[name] != base + 8 * (len(ENTRIES) - 1 + 22 + i):
        sys.exit("%s is not where the core's writes expect it" % name)

print("/* Made by build.sh from rrr_fps.c and rrr_stubs.S: do not edit. */")
print("#define " + MACRO + "FPS_STATE 0x%08Xu" % syms["rr"])
print("#define " + MACRO + "FPS_STATE_WORDS %uu" % ((syms["rr_end"] - syms["rr"]) // 4))
print("#define " + MACRO + "FPS_CODE 0x%08Xu" % base)
print("static const uint32_t %sfps_code[] = {" % ARRAY)
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
