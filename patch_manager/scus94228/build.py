"""Rebuild the R3000 patch headers with GNU MIPS tools."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binutils", type=Path, help="directory containing MIPS GCC and binutils")
parser.add_argument("--prefix", default="mipsel-none-elf-")
args = parser.parse_args()
source = Path(__file__).resolve().parent


def run(tool, *argv):
    path = args.binutils / (args.prefix + tool)
    if not path.is_file():
        path = path.with_suffix(path.suffix + ".exe")
    return subprocess.check_output([path.resolve(), *argv], cwd=source)


def build(region):
    define = f"-DREGION(us,eu,jp)={region}"

    def assemble(name, obj, *flags):
        path = obj.with_suffix(".s")
        run("gcc", "-E", "-P", define, name, "-o", path)
        run("as", "-EL", "-mips1", *flags, path, "-o", obj)

    with tempfile.TemporaryDirectory() as temp:
        obj = Path(temp) / "geometry.o"
        elf = obj.with_suffix(".elf")
        binary = obj.with_suffix(".bin")
        assemble("geometry.S", obj)
        wide = obj.with_name("widescreen.o")
        assemble("widescreen.S", wide)
        run("ld", "-EL", "-T", "geometry.ld", "-e", "spyro_frame", obj, wide, "-o", elf)
        sections = {}
        for section in (".text", ".near", ".widescreen"):
            run("objcopy", "-O", "binary", "-j", section, elf, binary)
            sections[section] = binary.read_bytes()
        entry = obj.with_name("entry.o")
        fps = obj.with_name("fps.o")
        program = obj.with_name("fps.elf")
        assemble("fps.S", entry, "-msoft-float")
        # Some assemblers pad .text to 16 bytes, moving spyro_fps_end.
        run("gcc", define, "-EL", "-march=r3000", "-mabi=32", "-msoft-float", "-G0",
            "-ffreestanding", "-fno-pic", "-mno-abicalls", "-Wa,-no-pad-sections",
            "-Os", "-Wall", "-Wextra", "-c", "fps.c", "-o", fps)
        script = obj.with_suffix(".ld")
        run("gcc", "-E", "-P", "-x", "c", define, "fps.ld", "-o", script)
        run("ld", "-EL", "-T", script, "-e", "spyro_fps", entry, fps, "-o", program)
        run("objcopy", "-O", "binary", "-j", ".fps", program, binary)
        sections[".fps"] = binary.read_bytes()
        symbols = {}
        for line in run("nm", elf, program).decode("ascii").splitlines():
            if not line or line.endswith(":"):
                continue
            address, _, name = line.split()
            # Some MIPS nm builds sign-extend 32-bit virtual addresses.
            value = int(address, 16)
            if 0xFFFFFFFF80000000 <= value <= 0xFFFFFFFFFFFFFFFF:
                value &= 0xFFFFFFFF
            if not 0 <= value <= 0xFFFFFFFF:
                raise ValueError(f"{name} is outside the R3000 address space")
            symbols[name] = value
    return sections, symbols


builds = [build(region) for region in ("us", "eu", "jp")]


def code_text(name, section, start, end, entries):
    # The entry points and patch RAM layout are common to all discs.
    symbols = builds[0][1]
    entries = tuple(entries)
    inputs = {"fps": "fps.S and fps.c", "near": "geometry.S"}.get(name, f"{name}.S")
    lines = [f"/* Made by build.py from {inputs}: do not edit. */",
             f"#define SPYRO_{name.upper()}_CODE 0x{symbols[start]:08X}u"]
    for entry in entries:
        lines.append(f"#define {entry.upper()} 0x{symbols[entry]:08X}u")
    for region, (sections, table) in zip(("us", "eu", "jp"), builds):
        for entry in (start, *entries):
            if table[entry] != symbols[entry]:
                raise ValueError(f"{region} moved {entry}")
        code = sections[section]
        size = table[end] - table[start]
        if not 0 < size <= len(code) or size % 4:
            raise ValueError(f"Invalid Spyro {name} size")
        words = struct.unpack("<" + "I" * (size // 4), code[:size])
        lines.append(f"static const uint32_t spyro_{region}_{name}_code[] = {{")
        for i in range(0, len(words), 6):
            lines.append("   " + " ".join(f"0x{word:08X}u," for word in words[i:i + 6]))
        lines.append("};")
    lines.append("")
    return "\n".join(lines)


def write_header(name, *args):
    text = code_text(name, *args)
    if name == "geometry":
        text += code_text("near", ".near", "spyro_close_quad", "spyro_frame_end",
                          ("spyro_queue_quad", "spyro_queue_tri", "spyro_queue_quads",
                           "spyro_queue_tris", "spyro_close_quad", "spyro_detail_centre",
                           "spyro_frame_entry", "spyro_frame_end"))
    (source / f"{name}_code.h").write_text(text, encoding="ascii", newline="\n")


write_header("geometry", ".text", "spyro_quad", "spyro_geometry_end",
             ("spyro_far_quad",
              "spyro_geometry_param", "spyro_winding_budget", "spyro_winding_max",
              "spyro_arena_first", "spyro_arena_second", "spyro_arena_size",
              "spyro_quad", "spyro_triangle", "spyro_centre", "spyro_centres",
              *(f"spyro_pack_{i}" for i in range(8)), "spyro_portal",
              "spyro_intersect", "spyro_portal_depth", "spyro_portal_side",
              "spyro_pad", "spyro_pad_alt", *(f"spyro_project_{i}" for i in range(4)),
              "spyro_split_order", "spyro_quad_links", "spyro_triangle_links",
              "spyro_quad_edge", "spyro_quad_piece",
              "spyro_triangle_edge", "spyro_triangle_piece"))
write_header("widescreen", ".widescreen", "spyro_camera", "spyro_ws_end",
             ("spyro_ws_param", "spyro_overlay", "spyro_sky",
              "spyro_sky_fade", "spyro_sky_portal"))
write_header("fps", ".fps", "spyro_fps", "spyro_fps_end",
             ("spyro_fps_state", "spyro_sync", "spyro_flip"))
