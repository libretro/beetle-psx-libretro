import os
import struct
import sys

# a version other than SCUS-94300 names its words with a prefix of its own
MACRO = os.environ.get("RR_MACRO", "RR_")
ARRAY = os.environ.get("RR_ARRAY", "rr_")

# rr_ws.c's words for patch memory: where they go, what the code keeps,
# and the entry points the core's table of writes names, eight bytes each
# in this order at the start of the code.
ENTRIES = ("rr_ws_entry_clear", "rr_ws_entry_otag", "rr_ws_entry_galclear",
           "rr_ws_entry_facing", "rr_ws_entry_cull",
           "rr_ws_entry_sprite", "rr_ws_entry_picture")

code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)
if len(code) % 4:
    sys.exit("code is not whole words")
base = syms[ENTRIES[0]]
for i, name in enumerate(ENTRIES):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)

print("/* Made by build.sh from rr_ws.c and rr_ws_stubs.S: do not edit. */")
# what the code keeps, then its buffers to the end of patch memory; its
# setting word is struct rr_ws's fifth
print("#define " + MACRO + "WS_STATE 0x%08Xu" % syms["rr_ws"])
print("#define " + MACRO + "WS_STATE_WORDS %uu" % ((syms["rr_ws_end"] - syms["rr_ws"]) // 4))
print("#define " + MACRO + "WS_PARAM 0x%08Xu" % (syms["rr_ws"] + 16))
print("#define " + MACRO + "WS_CODE 0x%08Xu" % base)
print("static const uint32_t " + ARRAY + "ws_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
