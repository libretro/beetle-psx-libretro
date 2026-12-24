import struct
import sys

# The entry points the core's table of writes names: wm_gfx.S keeps them
# in this order, eight bytes each, at the start of the code.
ENTRIES = ("wm_gfx_entry_land", "wm_gfx_entry_bent", "wm_gfx_entry_effect",
           "wm_gfx_entry_sky")

code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)

base = syms[ENTRIES[0]]
for i, name in enumerate(ENTRIES):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)
if len(code) % 4:
    sys.exit("code is not whole words")

# A third argument: the release the build is for, an array after the first
name = "wm_gfx_code"
if len(sys.argv) > 3:
    name = "wm_gfx_%s_code" % sys.argv[3]
    print("")
else:
    print("/* Made by build_wm.sh from wm_gfx.S and wm_gfx.c: do not edit. */")
    print("#define WM_GFX_CODE 0x%08Xu" % base)
    print("#define WM_GFX_STATE 0x%08Xu" % syms["wm_gfx_state"])
print("static const uint32_t %s[] = {" % name)
w = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(w), 6):
    print("   " + " ".join("0x%08X," % x for x in w[i:i + 6]).replace(",", "u,"))
print("};")
