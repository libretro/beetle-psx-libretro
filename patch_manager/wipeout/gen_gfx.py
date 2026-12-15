import struct
import sys

# wo_gfx.c's words for patch memory: where they go, what the code keeps,
# and the entry points the core's table of writes names, eight bytes each
# in this order at the start of the code.
ENTRIES = ("wo_gfx_entry_scene", "wo_gfx_entry_mid", "wo_gfx_entry_far",
           "wo_gfx_entry_ship", "wo_gfx_entry_rot", "wo_gfx_entry_trans",
           "wo_gfx_entry_obj")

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
words = struct.unpack("<%dI" % (len(code) // 4), code)
# the stubs for SetRotMatrix and SetTransMatrix go back to the word after
# the one the game's j has in its delay slot, and nowhere else
for name, back in (("wo_gfx_rot_s", 0x80065568), ("wo_gfx_trans_s", 0x800655F8)):
    at = (syms[name] - base) // 4
    jumps = [w for w in words[at:at + 8] if (w >> 26) == 2]
    if len(jumps) != 1 or (0x80000000 | ((jumps[0] & 0x3FFFFFF) << 2)) != back:
        sys.exit("%s does not go back to the game's code" % name)

print("/* Made by build.sh from wo_gfx.c and wo_gfx_stubs.S: do not edit. */")
print("#define WO_GFX_STATE 0x%08Xu" % syms["wo_gfx"])
print("#define WO_GFX_STATE_WORDS %uu" % ((base - syms["wo_gfx"]) // 4))
print("#define WO_GFX_CODE 0x%08Xu" % base)
print("static const uint32_t wo_gfx_code[] = {")
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
