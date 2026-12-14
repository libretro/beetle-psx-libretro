import os
import struct
import sys

# a version other than SCUS-94300 names its words with a prefix of its own
MACRO = os.environ.get("RR_MACRO", "RR_")
ARRAY = os.environ.get("RR_ARRAY", "rr_")

# rr_gal.c's words for patch memory: where they go, and the entry the
# core's table of writes names.
code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = (int(parts[0], 16), parts[1])
if len(code) % 4:
    sys.exit("code is not whole words")
base = min(a for a, t in syms.values() if t in "Tt")
if syms["rr_shots"][0] + 0x10000 != base:
    sys.exit("the code is not where rr_gal.ld's state ends")
# what rr_gal.c reads of rr_fps.c's
fps = int(os.environ.get("RR_FPS_STATE", "0x801f8000"), 16)
for name, where in (("rr", fps), ("rr_gal", fps + 0x1000)):
    if syms[name][0] != where:
        sys.exit("%s is not where rr_gal.c has it" % name)

print("/* Made by build.sh from rr_gal.c: do not edit. */")
print("#define " + MACRO + "GAL_STATE 0x%08Xu" % syms["rr_shots"][0])
print("#define " + MACRO + "GAL_CODE 0x%08Xu" % base)
print("#define " + MACRO + "GAL_WAIT 0x%08Xu" % syms["rr_shots_wait"][0])
print("static const uint32_t " + ARRAY + "gal_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
