import struct
import sys

# The entry points the core's table of writes names: ff_xram_stubs.S
# keeps them in this order, eight bytes each, at the start of the code.
ENTRIES = ("ff_xram_entry_read", "ff_xram_entry_unpack")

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
for i in range(len(words) - 1):
    w, n = words[i], words[i + 1]
    if (w >> 26) not in LOADS:
        continue
    rt = (w >> 16) & 31
    if rt and n and rt in names(n):
        sys.exit("0x%08X: the load's register is named in its delay slot"
                 % (base + 4 * i))

pal = len(sys.argv) > 3
if pal:
    print("")
    print("/* the same for a PAL disc: its kernel has the read and the unpack "
          "elsewhere */")
else:
    print("/* Made by build.sh from ff_xram.c and ff_xram_stubs.S: do not edit. */")
    print("#define FF_XRAM_STATE 0x%08Xu" % syms["ff_xram"])
    print("#define FF_XRAM_STATE_WORDS %uu" % ((base - syms["ff_xram"]) // 4))
    print("#define FF_XRAM_CODE 0x%08Xu" % base)
print("static const uint32_t %s[] = {" % ("ff_xram_pal_code" if pal else "ff_xram_code"))
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
