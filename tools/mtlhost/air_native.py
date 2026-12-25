#!/usr/bin/env python3
"""air_native.py: the Metal renderer's shaders as this machine's code, for
mtlsim (mtlsim.h).

   air_native.py <pack.bin> <rhi/shaders_metal/prebuilt/metal_shaders.h> <out dir>

<pack.bin> is what the core unpacks (air_pack unpack), the table says where
each library is in it. Takes the macOS one of each shader apart as Metal
would (the container, the hash of the bitcode in it), has llvm-dis read the
AIR and writes, for each function,

   f<n>.ll        the AIR as it is, with what it calls of Metal's defined
                  and a way in for mtlsim: sim_<n>(in, resources, out)
   air_native.c   what each function takes and gives, from the AIR's own
                  metadata, and which library it came in

clang then compiles both. Anything in the AIR this does not know fails
here, so mtlsim never guesses. Needs llvm-dis of an LLVM that still reads
bitcode of LLVM 3.5, as 18 does.
"""

import hashlib
import os
import re
import struct
import subprocess
import sys


def fail(why):
    sys.exit("air_native.py: " + why)


def tags(data):
    """A run of the container's tags: name, 16-bit length, data"""
    at, out = 0, {}
    while data[at:at + 4] != b"ENDT":
        name = data[at:at + 4]
        size = struct.unpack_from("<H", data, at + 4)[0]
        out[name] = data[at + 6:at + 6 + size]
        at += 6 + size
        if at >= len(data):
            fail("a tag list with no end")
    return out


def take_apart(lib, path):
    """(name, stage, bitcode) of the one function"""
    if lib[:4] != b"MTLB":
        fail(path + ": not a Metal library")
    size, entries, entries_size, public, public_size, private, private_size, \
        code, code_size = struct.unpack_from("<9Q", lib, 16)
    if size != len(lib) or code + code_size != size:
        fail(path + ": the library's sizes do not add up")
    if struct.unpack_from("<I", lib, entries)[0] != 1:
        fail(path + ": more than one function")
    length  = struct.unpack_from("<I", lib, entries + 4)[0]
    entry   = tags(lib[entries + 8:entries + 4 + length])
    offsets = struct.unpack("<3Q", entry[b"OFFT"])
    length  = struct.unpack("<Q", entry[b"MDSZ"])[0]
    bitcode = lib[code + offsets[2]:code + offsets[2] + length]
    if code + offsets[2] + length > size:
        fail(path + ": the bitcode runs past the library")
    if hashlib.sha256(bitcode).digest() != entry[b"HASH"]:
        fail(path + ": the bitcode is not what its hash says")
    return entry[b"NAME"].rstrip(b"\0").decode(), entry[b"TYPE"][0], bitcode


def split_args(text):
    """Top-level commas of an argument or operand list"""
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch in "<({[":
            depth += 1
        elif ch in ">)}]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def comps(kind):
    m = re.match(r"<(\d) x (float|i32)>", kind)
    return int(m.group(1)) if m else 1


LLVM_HAS = ("floor", "ceil", "rint", "trunc", "sqrt", "sin", "cos", "pow",
            "exp", "exp2", "log", "log2")


def spread(vector, kind, count, name):
    """the first three of a vector's elements, zeros behind it"""
    text, out = "", []
    for i in range(3):
        if i < count:
            text += "  %%%s%d = extractelement <%d x %s> %s, i32 %d\n" % (
                name, i, count, kind, vector, i)
            out.append("%s %%%s%d" % (kind, name, i))
        else:
            out.append("%s %s" % (kind, "0" if kind == "i32" else "0.0"))
    return text, ", ".join(out)


def define_air(name, result, args):
    """What a function of Metal's does, for the ones the shaders call"""
    names = ["%%a%d" % i for i in range(len(args))]
    head  = "define internal %s @%s(%s) {\n" % (
        result, name, ", ".join("%s %s" % a for a in zip(args, names)))
    m = re.match(r"air\.(\w+)\.((v\d)?f32)$", name)
    if m and m.group(1) in LLVM_HAS:
        llvm = "llvm.%s.%s" % (m.group(1), m.group(2))
        return (head + "  %%r = call %s @%s(%s)\n  ret %s %%r\n}\n"
                % (result, llvm, ", ".join("%s %s" % a for a in zip(args, names)), result)
                + "declare %s @%s(%s)\n" % (result, llvm, ", ".join(args)))
    if m and m.group(1) in ("fmin", "fmax"):
        # (with one of them no number, the other)
        n = comps(result)
        flags = "<%d x i1>" % n if n > 1 else "i1"
        return head + (
            "  %%c = fcmp %s %s %%a0, %%a1\n  %%n = fcmp uno %s %%a1, %%a1\n"
            "  %%o = or %s %%c, %%n\n"
            "  %%r = select %s %%o, %s %%a0, %s %%a1\n  ret %s %%r\n}\n" % (
                "olt" if m.group(1) == "fmin" else "ogt", result, result, flags,
                flags, result, result, result))
    if name == "air.atan2.f32":
        return head + ("  %r = call float @atan2f(float %a0, float %a1)\n"
                       "  ret float %r\n}\ndeclare float @atan2f(float, float)\n")
    m = re.match(r"air\.dfd([xy])\.v2f32$", name)
    if m:
        return head + (
            "  %%o = alloca [2 x float], align 16\n"
            "  %%x = extractelement <2 x float> %%a0, i32 0\n"
            "  %%y = extractelement <2 x float> %%a0, i32 1\n"
            "  call void @mtlsim_derivative(i32 %d, float %%x, float %%y, ptr %%o)\n"
            "  %%r = load <2 x float>, ptr %%o, align 4\n  ret <2 x float> %%r\n}\n"
            % (m.group(1) == "y"))
    m = re.match(r"air\.(sample|read|write)_texture_(2d|3d|2d_ms)\.(v4f32|u\.v4i32)$", name)
    if m:
        what, shape, tail = m.groups()
        n    = 3 if shape == "3d" else 2
        kind = "float" if tail == "v4f32" else "i32"
        out  = ("  %%r = load <4 x %s>, ptr %%o, align 4\n  ret <4 x %s> %%r\n}\n"
                % (kind, kind))
        if what == "sample":
            # texture, sampler, where, an offset?, the offset, a level?, level
            uv, uvs   = spread("%a2", "float", n, "u")
            off, offs = spread("%a4", "i32", n, "f")
            return head + ("  %%o = alloca [4 x float], align 16\n%s%s"
                "  %%has = zext i1 %%a5 to i32\n"
                "  call void @mtlsim_sample(ptr %%a0, ptr %%a1, %s, %s, i32 %%has, "
                "float %%a6, ptr %%o)\n%s" % (uv, off, uvs, offs, out))
        at, ats = spread("%a1", "i32", n, "p")
        if what == "read":
            level = "i32 0, i32 %a2" if shape == "2d_ms" else "i32 %a2, i32 0"
            return head + ("  %%o = alloca [4 x float], align 16\n%s"
                "  call void @mtlsim_read(ptr %%a0, %s, %s, ptr %%o)\n%s"
                % (at, ats, level, out))
        return head + ("  %%o = alloca [4 x float], align 16\n%s"
            "  store <4 x %s> %%a2, ptr %%o, align 4\n"
            "  call void @mtlsim_write(ptr %%a0, %s, i32 %%a3, ptr %%o)\n  ret void\n}\n"
            % (at, kind, ats))
    m = re.match(r"air\.get_(width|height|depth)_texture_(2d|3d|2d_ms)$", name)
    if m:
        return head + ("  %%r = call i32 @mtlsim_size(ptr %%a0, i32 %d, i32 %s)\n"
                       "  ret i32 %%r\n}\n" % (
            ("width", "height", "depth").index(m.group(1)),
            "%a1" if len(args) > 1 else "0"))
    if name == "air.discard_fragment":
        return head + "  call void @mtlsim_discard()\n  ret void\n}\n"
    if name == "air.wg.barrier":
        return head + "  call void @mtlsim_barrier()\n  ret void\n}\n"
    fail("the shaders call %s, which mtlsim does not have" % name)


ENTRY = ("!air.vertex", "!air.fragment", "!air.kernel")
SHAPES = {"texture2d": 0, "texture2d_ms": 1, "texture3d": 2}


def native(number, name, stage, bitcode, out):
    text = subprocess.run([os.environ.get("LLVM_DIS", "llvm-dis"), "-o", "-"], input=bitcode,
                          stdout=subprocess.PIPE, check=True).stdout.decode()
    if "air64-apple-macosx10.11.0" not in text:
        fail("%d: AIR for another system" % number)
    nodes = dict(re.findall(r"^(!\d+) = !\{(.*)\}$", text, re.M))
    named = dict(re.findall(r"^(!air\.\w+) = !\{(.*)\}$", text, re.M))
    root  = named.get(ENTRY[stage])
    if not root:
        fail(name + ": no entry point of its stage")
    fn, outs, ins = split_args(nodes[root])
    if not fn.endswith("@" + name):
        fail(name + ": the entry point is not the function the library names")
    define = re.search(r"^define (.*) @%s\((.*)\) (#\d+ )?\{$" % re.escape(name), text, re.M)
    result = define.group(1)
    declared = split_args(define.group(2))
    kinds  = [re.match(r"(<\d x \w+>|float|i32|ptr)", a).group(1) for a in declared]

    def strings(node):
        return re.findall(r'!"([^"]*)"', node)

    def ints(node):
        return [int(i) for i in re.findall(r"i32 (-?\d+)", node)]

    table_args, load, call = [], [], []
    nin = nptr = 0
    if len(kinds) != len(split_args(nodes[ins])):
        fail(name + ": the metadata has another number of arguments")
    for i, ref in enumerate(split_args(nodes[ins])):
        node, kind, words = nodes[ref], kinds[i], strings(nodes[ref])
        if ints(node)[0] != i:
            fail("%d: argument %d is said to be %d" % (number, i, ints(node)[0]))
        what = words[0]
        # what the value is said to be has to be what it is
        said = words[words.index("air.arg_type_name") + 1]
        if kind != "ptr":
            n, scalar = comps(kind), "float" if "float" in kind else "uint?|int"
            if not re.match("(%s)%s$" % (scalar, n if n > 1 else ""), said):
                fail("%d: a %s said to be a %s" % (number, kind, said))
            load.append("  %%p%d = getelementptr [4 x float], ptr %%in, i32 %d\n"
                        "  %%a%d = load %s, ptr %%p%d, align 4\n" % (i, nin, i, kind, i))
            nin += 1
        else:
            load.append("  %%p%d = getelementptr ptr, ptr %%res, i32 %d\n"
                        "  %%a%d = load ptr, ptr %%p%d\n" % (i, nptr, i, i))
            nptr += 1
        call.append("%s %%a%d" % (kind, i))
        uint = 0 if "float" in kind else 1
        space = re.search(r"addrspace\((\d)\)", declared[i])
        if what == "air.vertex_input":
            table_args.append(("MTLSIM_VERTEX_INPUT", ints(node)[1], comps(kind), uint, 0, ""))
        elif what == "air.fragment_input":
            flat = "air.flat" in words
            if uint and not flat:
                fail("%d: an integer interpolated" % number)
            table_args.append(("MTLSIM_VARYING", flat, comps(kind), uint, 0, words[1]))
        elif what in ("air.position", "air.vertex_id", "air.sample_id",
                      "air.threadgroup_position_in_grid", "air.thread_position_in_threadgroup",
                      "air.thread_position_in_grid", "air.thread_index_in_threadgroup"):
            table_args.append(("MTLSIM_" + what[4:].upper(), 0, comps(kind), uint, 0, ""))
        elif what == "air.buffer":
            written = "air.read_write" in words
            constant = space.group(1) == "2"
            if constant and written:
                fail("%d: a constant buffer that is written" % number)
            table_args.append(("MTLSIM_BUFFER", ints(node)[1], constant, written, 0, ""))
        elif what == "air.texture":
            m = re.match(r"(\w+)<(\w+), (\w+)>$", said)
            if "air." + m.group(3) not in words:
                fail("%d: a %s texture" % (number, said))
            table_args.append(("MTLSIM_TEXTURE", ints(node)[1], SHAPES[m.group(1)],
                               0 if m.group(2) == "float" else 1,
                               {"sample": 0, "read": 0, "write": 1}[m.group(3)], ""))
        elif what == "air.sampler":
            table_args.append(("MTLSIM_SAMPLER", ints(node)[1], 0, 0, 0, ""))
        else:
            fail("%d: an argument that is %s" % (number, what))

    table_outs, store = [], []
    refs = split_args(nodes[outs])
    plain = not result.startswith("<{")
    out_kinds = ([] if result == "void" else [result]) if plain else split_args(result[2:-2].strip())
    if len(refs) != len(out_kinds):
        fail("%d: the metadata has another number of results" % number)
    for i, ref in enumerate(refs):
        words = strings(nodes[ref])
        uint = 0 if "float" in out_kinds[i] else 1
        if words[0] == "air.position":
            table_outs.append(("MTLSIM_POSITION", 0, 4, 0, 0, ""))
        elif words[0] == "air.vertex_output":
            table_outs.append(("MTLSIM_VARYING", 0, comps(out_kinds[i]), uint, 0, words[1]))
        elif words[0] == "air.render_target":
            table_outs.append(("MTLSIM_TARGET", ints(nodes[ref])[0], comps(out_kinds[i]), uint, 0, ""))
        else:
            fail("%d: a result that is %s" % (number, words[0]))
        value = "%r"
        if not plain:
            store.append("  %%r%d = extractvalue %s %%r, %d\n" % (i, result, i))
            value = "%%r%d" % i
        store.append("  %%o%d = getelementptr [4 x float], ptr %%out, i32 %d\n"
                     "  store %s %s, ptr %%o%d, align 4\n" % (i, i, out_kinds[i], value, i))

    # the AIR, for this machine: no triple, no address spaces, and what it
    # declares of Metal's defined
    body = []
    for line in text.split("\n"):
        if line.startswith(("target ", "attributes ", "source_filename")):
            continue
        m = re.match(r"declare (.*) @(air\.[\w.]+)\((.*)\)", line)
        if m:
            types = [re.sub(r" (nocapture|readonly)", "", a)
                     for a in split_args(re.sub(r" addrspace\(\d\)", "", m.group(3)))]
            body.append(define_air(m.group(2), m.group(1), types))
            continue
        line = re.sub(r" addrspace\(\d\)", "", line)
        line = re.sub(r"\) #\d+( \{)?$", lambda g: ")" + (g.group(1) or ""), line)
        if line.startswith("define "):
            line = "define internal " + line[7:]
        body.append(line)
    body.append(
        "declare void @mtlsim_sample(ptr, ptr, float, float, float, i32, i32, i32, i32, float, ptr)\n"
        "declare void @mtlsim_read(ptr, i32, i32, i32, i32, i32, ptr)\n"
        "declare void @mtlsim_write(ptr, i32, i32, i32, i32, ptr)\n"
        "declare i32 @mtlsim_size(ptr, i32, i32)\n"
        "declare void @mtlsim_derivative(i32, float, float, ptr)\n"
        "declare void @mtlsim_barrier()\n"
        "declare void @mtlsim_discard()\n")
    body.append("define void @sim_%d(ptr %%in, ptr %%res, ptr %%out) {\n%s"
                "  %scall %s @%s(%s)\n%s  ret void\n}\n"
                % (number, "".join(load), "" if result == "void" else "%r = ", result, name,
                   ", ".join(call), "".join(store)))
    with open(os.path.join(out, "f%d.ll" % number), "w") as f:
        f.write("\n".join(body))
    return table_args, table_outs, "air.wg.barrier" in text


def main():
    if len(sys.argv) != 4:
        fail("usage: air_native.py <pack.bin> <metal_shaders.h> <out dir>")
    out = sys.argv[3]
    with open(sys.argv[1], "rb") as f:
        pack = f.read()
    with open(sys.argv[2]) as f:
        entries = re.findall(r"^   \{ \{ (\d+)u, \d+u \}, \{ (\d+)u, \d+u \}.*/\* (\S+) \*/$",
                             f.read(), re.M)
    table = ["/* made by air_native.py from rhi/shaders_metal/prebuilt */", '#include "mtlsim.h"', ""]
    rows  = []
    for number, (offset, size, module) in enumerate(entries):
        if size == "0":
            continue
        lib = pack[int(offset):int(offset) + int(size)]
        name, stage, bitcode = take_apart(lib, module)
        args, outs, barrier = native(number, name, stage, bitcode, out)
        fnv = 2166136261
        for b in lib:
            fnv = ((fnv ^ b) * 16777619) & 0xffffffff
        def rows_of(items):
            return ",\n".join('   { %s, %d, %d, %d, %d, "%s" }' % i for i in items) \
                or "   { 0, 0, 0, 0, 0, 0 }"
        table += ["void sim_%d(const float *in, void *const *res, float *out);" % number,
                  "static const mtlsim_arg_t f%d_args[] = {\n%s\n};" % (number, rows_of(args)),
                  "static const mtlsim_arg_t f%d_outs[] = {\n%s\n};" % (number, rows_of(outs)), ""]
        rows.append('   { "%s", "%s", %d, %du, %du, sim_%d, f%d_args, f%d_outs, %d, %d, %d }' % (
            module, name, stage, len(lib), fnv, number, number, number, len(args), len(outs), barrier))
    table += ["const mtlsim_function_t mtlsim_functions[] = {", ",\n".join(rows), "};",
              "const unsigned mtlsim_num_functions = %d;" % len(rows), ""]
    with open(os.path.join(out, "air_native.c"), "w") as f:
        f.write("\n".join(table))


main()
