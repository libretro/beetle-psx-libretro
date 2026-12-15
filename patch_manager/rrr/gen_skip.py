import os
import struct
import sys

# a version's names (build.sh), as gen_fio.py's
MACRO = os.environ.get("RRR_MACRO", "RRR_")

# The entry points the core's table of writes names: rrr_skip.S keeps
# them at the start of the code, eight bytes each.
code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)
if len(code) % 4:
    sys.exit("code is not whole words")
base = syms["rrr_skip_entry_frame"]
for n, name in enumerate(("frame", "end", "pad", "over", "show")):
    if syms["rrr_skip_entry_" + name] != base + 8 * n:
        sys.exit("rrr_skip_entry_%s is not where the core's writes expect it"
                 % name)
if syms["rrr_skip"] < 0x80870000 or base + len(code) > 0x80871000:
    sys.exit("the code is outside 0x80870000..0x80871000")

# The R3000's load delay: the instruction after a load sees its register
# as it was before it. No instruction there names the load's register.
LOADS = (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26)


def names(w):
    op = w >> 26
    if op in (2, 3):
        return ()
    if op == 0:
        return ((w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31)
    if op == 15:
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

print("/* Made by build.sh from rrr_skip.S: do not edit. */")
print("#define %sSKIP_STATE 0x%08Xu" % (MACRO, syms["rrr_skip"]))
print("#define %sSKIP_STATE_WORDS %uu" % (MACRO, (base - syms["rrr_skip"]) // 4))
print("#define %sSKIP_CODE 0x%08Xu" % (MACRO, base))
print("static const uint32_t %sskip_code[] = {" % MACRO.lower())
for i in range(0, len(words), 6):
    print("   " + " ".join("0x%08Xu," % w for w in words[i:i + 6]))
print("};")
