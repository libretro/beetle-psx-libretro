import struct
import sys

# The battle part's entry points the core's group names: bt_fps.S keeps
# them in this order, eight bytes each, at the start of its code.
ENTRIES = ("bt_entry_wait", "bt_entry_stage", "bt_entry_actor_p",
           "bt_entry_actor_e", "bt_entry_shadow_p", "bt_entry_shadow_e",
           "bt_entry_post_stage", "bt_entry_post_actor", "bt_entry_post_shadow",
           "bt_entry_rot_root", "bt_entry_rot_bone",
           "bt_entry_post_emit", "bt_entry_emit")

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
    print("static const uint32_t bt_fps_%s_code[] = {" % sys.argv[3])
else:
    print("/* Made by build.sh from bt_fps.S and bt_build.c: do not edit. */")
    print("#define BT_FPS_CODE 0x%08Xu" % base)
    print("#define BT_FPS_STATE 0x%08Xu" % syms["bt"])
    print("static const uint32_t bt_fps_code[] = {")
w = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(w), 6):
    print("   " + " ".join("0x%08Xu," % x for x in w[i:i + 6]))
print("};")
