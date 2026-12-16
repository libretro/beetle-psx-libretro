import struct
import sys

# The entry points the core's table of writes names: ff_xram_stubs.S
# keeps them in this order, eight bytes each, at the start of the code.
ENTRIES = ("ff_xram_entry_read", "ff_xram_entry_unpack")
# the others, named to the core by their place
NAMED = (("FF_XRAM_STREAM", "ff_xram_entry_stream"),
         ("FF_XRAM_DIRREAD", "ff_xram_entry_dirread"),
         ("FF_XRAM_DIRSYNC", "ff_xram_entry_dirsync"),
         ("FF_XRAM_BWAIT", "ff_xram_entry_bwait"),
         ("FF_XRAM_SWIRL", "ff_xram_entry_swirl"),
         ("FF_XRAM_STEP", "ff_xram_entry_step"),
         ("FF_XRAM_POST", "ff_xram_entry_post"))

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
# Where a call from the code comes back to stays where it was: a
# savestate of an earlier core can hold a return into xr_unpack's call of
# the game's unpack, which every version has made from 0x808FF0D8 and
# come back to at 0x808FF0E0 (ff_xram_stubs.S)
if syms["xr_unpack"] != 0x808FF0AC:
    sys.exit("xr_unpack is not where every earlier version had it")
UNPACK_BACK = (0x8FA50018, 0x8FA40014, None, 0x00000000, 0x8FA40014,
               0x00000000, 0x00801025, 0x8FBF0010, 0x27BD0020, 0x03E00008)
# patch memory, the top past where the battle stack reaches (README 2.3)
if syms["ff_xram"] < 0x808FF000 or base + len(code) > 0x80900000:
    sys.exit("the code is outside 0x808FF000..0x80900000")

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
at = (0x808FF0D8 - base) // 4
if words[at] != 0x0100F809 or words[at + 1] != 0x27BDFFD8:
    sys.exit("the call of the game's unpack is not where it was")
for i, w in enumerate(UNPACK_BACK):
    if w is not None and words[at + 2 + i] != w:
        sys.exit("what xr_unpack comes back to is not what it was")

for i in range(len(words) - 1):
    w, n = words[i], words[i + 1]
    if (w >> 26) not in LOADS:
        continue
    rt = (w >> 16) & 31
    if rt and n and rt in names(n):
        sys.exit("0x%08X: the load's register is named in its delay slot"
                 % (base + 4 * i))

other = len(sys.argv) > 3
# another region's build's entries where the NTSC build's are: one set of
# names
if other:
    want = {}
    for line in open(sys.argv[4]):
        p = line.split()
        if len(p) == 3:
            want[p[2]] = int(p[0], 16)
    for macro, name in NAMED + tuple((n, n) for n in ENTRIES):
        if syms[name] != want[name]:
            sys.exit("%s is not where the NTSC build has it" % name)
if other:
    print("")
    print({"pal": "/* the same for a PAL disc: its kernel has the read and the "
                  "unpack elsewhere */",
           "jp": "/* the same for the first Japanese release (SLPS-00700) */",
           "int": "/* the same for the International release (SLPS-01057) */"}
          [sys.argv[3]])
else:
    print("/* Made by build.sh from ff_xram.c and ff_xram_stubs.S: do not edit. */")
    print("#define FF_XRAM_STATE 0x%08Xu" % syms["ff_xram"])
    print("#define FF_XRAM_STATE_WORDS %uu" % ((base - syms["ff_xram"]) // 4))
    print("#define FF_XRAM_CODE 0x%08Xu" % base)
    for macro, name in NAMED:
        print("#define %s 0x%08Xu" % (macro, syms[name]))
print("static const uint32_t %s[] = {" % (("ff_xram_%s_code" % sys.argv[3]) if other
                                       else "ff_xram_code"))
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
