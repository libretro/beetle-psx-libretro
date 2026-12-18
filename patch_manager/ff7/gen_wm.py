import struct
import sys

# The entry points the core's table of writes names: wm_fps.S keeps them
# in this order, eight bytes each, at the start of the code.
ENTRIES = ("wm_entry_wait", "wm_entry_putdraw", "wm_entry_putdisp", "wm_entry_model",
           "wm_entry_steps")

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

# A third argument, "pal" or "int": the build for a PAL disc (FF_PAL) or
# the International release (FF_INT), an array after the first
if len(sys.argv) > 3:
    print("")
    print({"pal": "/* the same for a PAL disc (ff_addr.h) */",
           "int": "/* the same for the International release (ff_addr.h) */",
           "jp": "/* the same for the original Japanese release (ff_addr.h) */"}
          [sys.argv[3]])
    print("static const uint32_t wm_%s_code[] = {" % sys.argv[3])
else:
    print("/* Made by build_wm.sh from wm_fps.S and wm_build.c: do not edit. */")
    print("#define WM_CODE 0x%08Xu" % base)
    print("#define WM_STATE 0x%08Xu" % syms["wm_state"])
    print("static const uint32_t wm_code[] = {")
w = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(w), 6):
    print("   " + " ".join("0x%08X," % x for x in w[i:i + 6]).replace(",", "u,"))
print("};")
