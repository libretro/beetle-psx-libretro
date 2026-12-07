import struct
import sys

# rr_gfx.c's words for patch memory: where they go, what the code keeps,
# and the entry points the core's table of writes names, eight bytes each
# in this order at the start of the code.
ENTRIES = ("rr_gfx_entry_cells", "rr_gfx_entry_more")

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

print("/* Made by build.sh from rr_gfx.c and rr_gfx_stubs.S: do not edit. */")
print("#define RR_GFX_STATE 0x%08Xu" % syms["rr_gfx"])
print("#define RR_GFX_STATE_WORDS %uu" % ((syms["rr_gfx_state_end"] - syms["rr_gfx"]) // 4))
print("#define RR_GFX_CODE 0x%08Xu" % base)
print("static const uint32_t rr_gfx_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
