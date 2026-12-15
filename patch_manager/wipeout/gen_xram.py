import struct
import sys

# The entry points the core's table of writes names: wo_xram_stubs.S keeps
# them in this order, eight bytes each, at the start of the code.
ENTRIES = ("wo_xram_entry_hit_file", "wo_xram_entry_hit_dir",
           "wo_xram_entry_hit_dir_next", "wo_xram_entry_fill_file",
           "wo_xram_entry_fill_dir", "wo_xram_entry_expand",
           "wo_xram_entry_hit_pvd", "wo_xram_entry_hit_ptab",
           "wo_xram_entry_text", "wo_xram_entry_venue",
           "wo_xram_entry_venue_file")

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
# patch memory, clear of the byte a game's load reads there
# (PATCH_MANAGER_MEM_GAME_LOAD, 0x80807568)
if syms["wo_xram"] < 0x80800000 or base + len(code) > 0x80807568:
    sys.exit("the code is outside 0x80800000..0x80807568")

# The R3000's load delay: the instruction after a load sees its register
# as it was before it (the recompiler may not, the interpreter does). No
# instruction there names the load's register, read or written.
LOADS = (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26)


def names(w):
    """The registers an instruction names. Only an R-type instruction
    (opcode 0) has a register in bits 11..15; in every other one those
    bits are part of an immediate, and reading them there says a
    register is named that is not."""
    op = w >> 26
    if op in (2, 3):            # j, jal: no register
        return ()
    if op == 0:                 # R-type: rs, rt, rd
        return ((w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31)
    if op == 15:                # lui: rt alone
        return (((w >> 16) & 31),)
    return ((w >> 21) & 31, (w >> 16) & 31)


words = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(len(words) - 1):
    w, n = words[i], words[i + 1]
    if (w >> 26) not in LOADS:
        continue
    rt = (w >> 16) & 31
    if rt and n and rt in ((n >> 21) & 31, (n >> 16) & 31, (n >> 11) & 31):
        sys.exit("0x%08X: the load's register is named in its delay slot"
                 % (base + 4 * i))

print("/* Made by build.sh from wo_xram.c and wo_xram_stubs.S: do not edit. */")
print("#define WO_XRAM_STATE 0x%08Xu" % syms["wo_xram"])
print("#define WO_XRAM_STATE_WORDS %uu" % ((base - syms["wo_xram"]) // 4))
print("#define WO_XRAM_CODE 0x%08Xu" % base)
print("static const uint32_t wo_xram_code[] = {")
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
