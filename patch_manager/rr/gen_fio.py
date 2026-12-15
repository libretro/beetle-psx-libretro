import os
import struct
import sys

MACRO = os.environ.get("RR_MACRO", "RR_")
ARRAY = os.environ.get("RR_ARRAY", "rr_")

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
if "rr_fio_entry_sites" in syms:
    # rr_fio_sites.S: the CdReadSync entry first, then one for each call
    # of CdRead, eight bytes each
    base = syms["rr_fio_entry_sync"]
    if syms["rr_fio_entry_sites"] != base + 8:
        sys.exit("rr_fio_entry_sites is not where the core's writes expect it")
else:
    base = syms["rr_fio_entry_read"]
    if syms["rr_fio_entry_sync"] != base + 8:
        sys.exit("rr_fio_entry_sync is not where the core's writes expect it")
    if syms["rr_fio_entry_gal"] != base + 16:
        sys.exit("rr_fio_entry_gal is not where the core's writes expect it")
    if "rr_fio_entry_wait" in syms and syms["rr_fio_entry_wait"] != base + 24:
        sys.exit("rr_fio_entry_wait is not where the core's writes expect it")
if syms["rr_fio"] < 0x80840000 or base + len(code) > 0x80850000:
    sys.exit("the code is outside 0x80840000..0x80850000")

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

print("/* Made by build.sh from rr_fio.c and %s: do not edit. */"
      % ("rr_fio_sites.S" if "rr_fio_entry_sites" in syms else "rr_fio_stubs.S"))
print("#define %sFIO_STATE 0x%08Xu" % (MACRO, syms["rr_fio"]))
print("#define %sFIO_STATE_WORDS %uu" % (MACRO, (base - syms["rr_fio"]) // 4))
print("#define %sFIO_CODE 0x%08Xu" % (MACRO, base))
print("static const uint32_t %sfio_code[] = {" % ARRAY)
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
