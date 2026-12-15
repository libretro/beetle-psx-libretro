import os
import struct
import sys

# a version's names (build.sh): RRR_ / rrr_ for SLUS-00214, RRR_PAL_ and
# so on for the others
MACRO = os.environ.get("RRR_MACRO", "RRR_")

# The entry point the core's table of writes names: rr_fio_stubs.S keeps
# it at the start of the code.
code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)
if len(code) % 4:
    sys.exit("code is not whole words")
# A third argument, "boot", is the build for the boot file: its own
# names and memory, and no screen.
BOOT = len(sys.argv) > 3 and sys.argv[3] == "boot"
ENTRIES = ("rrr_fio_entry_read", "rrr_fio_entry_sync") if BOOT else (
    "rrr_fio_entry_read", "rrr_fio_entry_sync", "rrr_fio_entry_screen",
    "rrr_fio_entry_card_start", "rrr_fio_entry_card_use")
LO, HI = (0x80868000, 0x80870000) if BOOT else (0x80860000, 0x80868000)
NAME = MACRO + ("BOOT" if BOOT else "FIO")
base = syms[ENTRIES[0]]
for i, nm in enumerate(ENTRIES):
    if syms[nm] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % nm)
if syms["rrr_fio"] < LO or base + len(code) > HI:
    sys.exit("the code is outside 0x%08X..0x%08X" % (LO, HI))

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

print("/* Made by build.sh from rrr_fio.c and rrr_fio_stubs.S: do not edit. */")
print("#define %s_STATE 0x%08Xu" % (NAME, syms["rrr_fio"]))
print("#define %s_STATE_WORDS %uu" % (NAME, (base - syms["rrr_fio"]) // 4))
print("#define %s_CODE 0x%08Xu" % (NAME, base))
print("static const uint32_t %s_code[] = {" % NAME.lower())
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
