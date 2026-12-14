import os
import struct
import sys

MACRO = os.environ.get("RRR_MACRO", "RRR_")
ARRAY = os.environ.get("RRR_ARRAY", "rrr_")

# rrr_gal.c's words for patch memory: where they go, and the entry the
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
if syms["rrr_shots"][0] + 0x20000 != base:
    sys.exit("the code is not where rrr_gal.ld's state ends")
# what rrr_gal.c reads of rrr_fps.c's
if syms["rr"][0] != int(os.environ.get("RRR_FPS_STATE", "0x801f6000"), 16):
    sys.exit("rr is not where rrr_gal.c has it")

print("/* Made by build.sh from rrr_gal.c: do not edit. */")
print("#define " + MACRO + "GAL_STATE 0x%08Xu" % syms["rrr_shots"][0])
print("#define " + MACRO + "GAL_CODE 0x%08Xu" % base)
print("#define " + MACRO + "GAL_WAIT 0x%08Xu" % syms["rrr_shots_wait"][0])
print("static const uint32_t %sgal_code[] = {" % ARRAY)
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
