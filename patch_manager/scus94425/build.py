"""Build the SCUS-94425 patch with GNU MIPS tools."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binutils", type=Path)
parser.add_argument("--prefix", default="mipsel-none-elf-")
args = parser.parse_args()
source = Path(__file__).resolve().parent
shared = source.parent / "scus94228"


def run(tool, *argv):
    path = args.binutils / (args.prefix + tool)
    if not path.is_file():
        path = path.with_suffix(".exe")
    return subprocess.check_output([path.resolve(), *argv], cwd=source)


def compile_file(path, obj):
    run("gcc", "-include", "game.h", "-EL", "-march=r3000", "-mabi=32",
        "-msoft-float", "-G0", "-ffreestanding", "-fno-pic", "-mno-abicalls",
        "-Wa,-no-pad-sections", "-Os", "-Wall", "-Wextra", "-c", path, "-o", obj)


def emit(name, elf, begin, end, entries):
    symbols = {}
    for line in run("nm", elf).decode("ascii").splitlines():
        value, _, symbol = line.split()
        symbols[symbol] = int(value, 16) & 0xffffffff
    binary = elf.with_suffix(".bin")
    run("objcopy", "-O", "binary", "-j", "." + name, elf, binary)
    data = binary.read_bytes()
    length = symbols[end] - symbols[begin]
    if not 0 < length <= len(data) or length % 4:
        raise ValueError(f"Bad {name} section")
    words = struct.unpack("<" + "I" * (length // 4), data[:length])
    lines = ["/* Made by build.py. */"]
    for symbol in (begin, *entries):
        label = symbol.upper().replace("SPYRO_", "RIPTO_")
        lines.append(f"#define {label} 0x{symbols[symbol]:08X}u")
    lines.append(f"static const uint32_t ripto_{name}_code[] = {{")
    for i in range(0, len(words), 6):
        lines.append("   " + " ".join(f"0x{word:08X}u," for word in words[i:i + 6]))
    lines.append("};")
    (source / (name + "_code.h")).write_bytes(("\n".join(lines) + "\n").encode("ascii"))


with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    elf = tmp / "camera.elf"
    objects = []
    for unit in ("geometry.S", "widescreen.S", "overlay.c"):
        obj = tmp / Path(unit).with_suffix(".o")
        compile_file(unit, obj)
        objects.append(obj)
    run("ld", "-EL", "-T", "layout.ld", "-e", "ripto_frame", *objects, "-o", elf)
    emit("geometry", elf, "ripto_frame", "ripto_geometry_end",
         [*(f"ripto_pack_{i}" for i in range(8)), *(f"ripto_project_{i}" for i in range(4)),
          "ripto_centre", "ripto_centres", "ripto_shadow", "spyro_geometry_param"])
    emit("widescreen", elf, "ripto_camera", "ripto_wide_end",
         ["ripto_join", "ripto_sky", "ripto_present", "ripto_wait", "ripto_single",
          "ripto_bars", "ripto_pause", "ripto_counters", "ripto_dialog", "ripto_world",
          "ripto_wide_state", "ripto_showing"])
    compile_file(shared / "fps.S", tmp / "entry.o")
    compile_file(shared / "fps.c", tmp / "fps.o")
    run("gcc", "-E", "-P", "-x", "c", "-include", "game.h",
        shared / "fps.ld", "-o", tmp / "fps.ld")
    elf = tmp / "fps.elf"
    run("ld", "-EL", "-T", tmp / "fps.ld", "-e", "spyro_fps",
        tmp / "entry.o", tmp / "fps.o", "-o", elf)
    emit("fps", elf, "spyro_fps", "spyro_fps_end",
         ["spyro_fps_state", "spyro_sync", "spyro_flip"])
