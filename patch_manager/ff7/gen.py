import struct
import sys

# The entry points the core's table of writes names: ff_fps.S keeps them
# in this order, eight bytes each, at the start of the code.
KERNEL = ("ff_entry_logic", "ff_entry_model", "ff_entry_load",
          "ff_entry_rl_wait", "ff_entry_rl_script", "ff_entry_rl_pad",
          "ff_entry_rl_424c", "ff_entry_rl_4bec", "ff_entry_rl_14d8",
          "ff_entry_rl_pass", "ff_entry_rl_496c", "ff_entry_fade",
          "ff_entry_swirl", "ff_entry_menu", "ff_entry_list")

kernel = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)

base = syms[KERNEL[0]]
for i, name in enumerate(KERNEL):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)
if len(kernel) % 4:
    sys.exit("code is not whole words")

# A third argument, "pal" or "int", is the build for a PAL disc (FF_PAL)
# or the International release (FF_INT): the same layout, its words an
# array after the first
other = sys.argv[3] if len(sys.argv) > 3 else None
if other:
    print("")
    print({"pal": "/* the same for a PAL disc: its kernel's and its data's "
                  "addresses (ff_addr.h) */",
           "int": "/* the same for the International release: its kernel's "
                  "and its modules' addresses (ff_addr.h) */",
           "jp": "/* the same for the original Japanese release: its "
                 "addresses and its field's frame struct (ff_addr.h) */"}[other])
    print("static const uint32_t ff_fps_%s_code[] = {" % other)
else:
    print("/* Made by build.sh from ff_fps.S: do not edit. */")
    print("#define FF_FPS_STATE 0x%08Xu" % syms["ff"])
    print("#define FF_FPS_STATE_WORDS %uu" % ((base - syms["ff"]) // 4))
    print("#define FF_FPS_CODE 0x%08Xu" % base)
    print("static const uint32_t ff_fps_code[] = {")
w = struct.unpack("<%dI" % (len(kernel) // 4), kernel)
for i in range(0, len(w), 6):
    print("   " + " ".join("0x%08Xu," % x for x in w[i:i + 6]))
print("};")
