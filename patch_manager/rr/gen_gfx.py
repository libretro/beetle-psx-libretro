import os
import struct
import sys

# a version other than SCUS-94300 names its words with a prefix of its own
MACRO = os.environ.get("RR_MACRO", "RR_")
ARRAY = os.environ.get("RR_ARRAY", "rr_")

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
# what the code keeps, from its primitives' buffers on; its setting
# word is struct rr_gfx's second
print("#define " + MACRO + "GFX_STATE 0x%08Xu" % syms["rr_gfx_buf"])
print("#define " + MACRO + "GFX_STATE_WORDS %uu" % ((syms["rr_gfx_state_end"] - syms["rr_gfx_buf"]) // 4))
print("#define " + MACRO + "GFX_PARAM 0x%08Xu" % (syms["rr_gfx"] + 4))
print("#define " + MACRO + "GFX_CODE 0x%08Xu" % base)
# the stubs of rr_gfx_cull.S, by the game's word each takes the place of
for name in sorted(n for n in syms if n.startswith("rr_gfx_cull_")):
    print("#define " + MACRO + "GFX_CULL_%s 0x%08Xu" % (name[12:].upper(), syms[name]))
# the car models' stubs of the cull file, by the game's word each takes
# the place of
for kind in ("full", "simple", "done"):
    names = [n for n in syms if n.startswith("rr_gfx_lod_%s_" % kind)]
    if len(names) != 1:
        sys.exit("no single rr_gfx_lod_%s stub" % kind)
    print("#define " + MACRO + "GFX_LOD_%s 0x%08Xu" % (kind.upper(), syms[names[0]]))
# each stub of the cull file goes back to the word 8 bytes after the one
# it takes the place of, and nowhere else
words = struct.unpack("<%dI" % (len(code) // 4), code)
stubs = sorted((syms[n], n) for n in syms if n.startswith("rr_gfx_cull_"))
for k, (start, name) in enumerate(stubs):
    end = stubs[k + 1][0] if k + 1 < len(stubs) else min(
        [start + 0x80] + [syms[n] for n in syms
                          if n.startswith("rr_gfx_lod_") and syms[n] > start])
    site = int(name[len("rr_gfx_cull_"):], 16)
    jumps = [w for w in words[(start - base) // 4:(end - base) // 4]
             if (w >> 26) == 2]
    if len(jumps) != 1 or (0x80000000 | ((jumps[0] & 0x3FFFFFF) << 2)) != site + 8:
        sys.exit("%s does not go back to the word after the next" % name)
print("static const uint32_t " + ARRAY + "gfx_code[] = {")
words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
