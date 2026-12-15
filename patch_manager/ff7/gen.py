import struct
import sys

# The entry points the core's table of writes names: ff_fps.S keeps them
# in this order, eight bytes each, at the start of the code.
KERNEL = ("ff_entry_logic", "ff_entry_model", "ff_entry_load",
          "ff_entry_rl_wait", "ff_entry_rl_script", "ff_entry_rl_pad",
          "ff_entry_rl_424c", "ff_entry_rl_4bec", "ff_entry_rl_14d8",
          "ff_entry_rl_pass")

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

# A third argument, "pal", is the build for a PAL disc (FF_PAL): the
# same layout, its words a second array after the first
pal = len(sys.argv) > 3 and sys.argv[3] == "pal"
if pal:
    print("")
    print("/* the same for a PAL disc: its kernel's and its data's addresses "
          "(ff_addr.h) */")
    print("static const uint32_t ff_fps_pal_code[] = {")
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
