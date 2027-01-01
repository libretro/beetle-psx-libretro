#!/bin/sh
# The Direct3D 9 shader table in the tree is what its sources assemble
# to, and the assembler refuses what it does not take.
#   sh tools/d3d9_asm/check.sh
set -e
cd "$(dirname "$0")/../.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
sh tools/d3d9_asm/build.sh "$T/d3d9_shaders.inc"
cmp "$T/d3d9_shaders.inc" rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc ||
   { echo "d3d9_asm: rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc is not its sources' (sh tools/d3d9_asm/build.sh)"; exit 1; }
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -O1 -o "$T/d3d9_asm" tools/d3d9_asm/d3d9_asm.c
n=0
while IFS='|' read -r what text; do
   [ -n "$what" ] || continue
   printf '%b' "$text" > "$T/bad.asm"
   if "$T/d3d9_asm" "$T/bad.inc" "bad=$T/bad.asm" 2>"$T/bad.err"; then
      echo "d3d9_asm: took $what"; exit 1
   fi
   n=$((n + 1))
done <<'EOF'
an instruction it does not know|ps_3_0\nfoo r0, r1\n
a missing operand|ps_3_0\nadd r0, r1\n
a register that is not one|ps_3_0\nmov q0, r1\n
a swizzle of five|ps_3_0\nmov r0, r1.xyzwx\n
text before the version|mov r0, r1\nps_3_0\n
an .if left open|ps_3_0\n.if A\nmov r0, r1\n
a macro left open|ps_3_0\n.macro A\nmov r0, r1\n
a macro there is not|ps_3_0\n.use A\nmov r0, r1\n
a parameter not given|ps_3_0\n.macro A x\nmov r0, \\x\n.endmacro\n.use A\n
a parameter there is not|ps_3_0\n.macro A\nmov r0, \\x\n.endmacro\n.use A\n
a macro that uses itself|ps_3_0\n.macro A\n.use A\n.endmacro\n.use A\n
two constant registers in one instruction|ps_3_0\nmad r0, r1, c0, c1\n
two input registers in one instruction|ps_3_0\nadd r0, v0, v1\n
a power over its exponent|ps_3_0\npow r0.x, r1.x, r0.x\n
a reciprocal of four components|ps_3_0\nrcp r0, r1\n
a rep of a number that is not whole|ps_3_0\nrep c0\n
a def without its numbers|ps_3_0\ndef c0, 1, 2\n
EOF
# A def goes before the dcl it is written after, and a sub is an add of the
# second source with its sign turned, plain or taken without its sign.
printf 'ps_3_0\ndcl_2d s0\ndef c1, 1, 1, 1, 1\nsub r0, r1, c1\nsub r0, r1, r2_abs\n' > "$T/form.asm"
"$T/d3d9_asm" "$T/form.inc" "form=$T/form.asm"
form="$(grep -oE '0x[0-9a-f]{8}' "$T/form.inc" | tr '\n' ' ')"
case "$form" in
*"0xffff0300 0x05000051 0xa00f0001 0x3f800000 0x3f800000 0x3f800000 0x3f800000 0x0200001f 0x90000000 0xa00f0800 0x03000002 0x800f0000 0x80e40001 0xa1e40001 0x03000002 0x800f0000 0x80e40001 0x8ce40002 0x0000ffff"*) ;;
*) echo "d3d9_asm: not the words Windows takes: $form"; exit 1 ;;
esac
echo "d3d9_asm: $(grep -c '^static const DWORD' rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc) shaders are their sources'; $n malformed sources refused"
