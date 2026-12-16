import struct
import sys

# The entry points the core's table of writes names: mg_fps.S keeps them
# in this order, eight bytes each, at the start of the code.
ENTRIES = ("mg_entry_gb_last", "mg_entry_gb_part1", "mg_entry_gb_part2",
           "mg_entry_gb_part3", "mg_entry_gb_part4",
           "mg_entry_gb_model", "mg_entry_gb_vsync",
           "mg_entry_ch_wait", "mg_entry_ch_bones1", "mg_entry_ch_bones2",
           "mg_entry_ch_bones3", "mg_entry_sb_exec", "mg_entry_sb_vsync",
           "mg_entry_cd_exec", "mg_entry_cd_vsync",
           "mg_entry_jt_vsync", "mg_entry_jt_draw_a", "mg_entry_jt_draw_b",
           "mg_entry_jt_beams", "mg_entry_sm_keep", "mg_entry_sm_vsync")

code = open(sys.argv[1], "rb").read()
syms = {}
for line in open(sys.argv[2]):
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)

base = syms[ENTRIES[0]]
for i, name in enumerate(ENTRIES):
    if syms[name] != base + 8 * i:
        sys.exit("%s is not where the core's writes expect it" % name)
if len(code) % 4:
    sys.exit("code is not whole words")

variant = sys.argv[3] if len(sys.argv) > 3 else ""
pal = variant != ""
if variant == "pal":
    print("/* the same for a PAL disc (MG_PAL): kernel addresses 0x134 lower */")
elif variant == "int":
    print("/* the same for the International release (MG_INT, mg_addr.h) */")
elif variant == "jp":
    print("/* the same for the original Japanese release (MG_JP, mg_addr.h) */")
else:
    print("/* Made by build_mg.sh from mg_fps.S, mg_gbike.c, mg_choco.c, mg_snow.c, mg_condor.c, mg_jet.c and mg_sub.c: do not edit. */")
if not pal:
    print("#define MG_CODE 0x%08Xu" % base)
if not pal:
    print("#define MG_GB_STATE 0x%08Xu" % syms["mg_gb"])
if not pal:
    print("#define MG_CH_STATE 0x%08Xu" % syms["mg_ch"])
if not pal:
    print("#define MG_SB_STATE 0x%08Xu" % syms["mg_sb"])
if not pal:
    print("#define MG_CD_STATE 0x%08Xu" % syms["mg_cd"])
if not pal:
    print("#define MG_JT_STATE 0x%08Xu" % syms["mg_jt"])
if not pal:
    print("#define MG_SM_STATE 0x%08Xu" % syms["mg_sm"])
print("static const uint32_t %s[] = {" % (("mg_code_" + variant) if pal else "mg_code"))
w = struct.unpack("<%dI" % (len(code) // 4), code)
for i in range(0, len(w), 6):
    print("   " + " ".join("0x%08X," % x for x in w[i:i + 6]).replace(",", "u,"))
print("};")
