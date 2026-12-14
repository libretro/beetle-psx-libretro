#!/bin/sh
# Builds linktest.exe, the PlayStation program tools/link_sio/run.sh runs on
# two consoles joined by the link cable. Needs a mipsel-linux-gnu GCC and
# binutils (Debian: gcc-mipsel-linux-gnu) and python3.
set -e
cd "$(dirname "$0")"
CC=${MIPS_CC:-mipsel-linux-gnu-gcc}
OBJCOPY=${MIPS_OBJCOPY:-mipsel-linux-gnu-objcopy}
OUT=${1:-linktest.exe}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/start.S" <<'EOF'
	.set noreorder
	.section .text.start
	.globl _start
_start:
	la	$sp, 0x801ffff0
	jal	linktest_main
	nop
1:	b	1b
	nop
EOF

cat > "$TMP/linktest.ld" <<'EOF'
ENTRY(_start)
SECTIONS
{
   . = 0x80010000;
   .text : { *(.text.start) *(.text*) *(.rodata*) *(.data*) *(.sdata*) *(.sbss*) *(.bss*) }
   /DISCARD/ : { *(.MIPS.*) *(.reginfo) *(.pdr) *(.comment) *(.gnu.*) *(.note*) }
}
EOF

FLAGS="-march=r3000 -mabi=32 -EL -mno-abicalls -fno-pic -msoft-float -G0 -O2 -nostdlib -ffreestanding -fno-builtin"
$CC $FLAGS -c "$TMP/start.S" -o "$TMP/start.o"
$CC $FLAGS -c linktest.c -o "$TMP/linktest.o"
$CC $FLAGS -T "$TMP/linktest.ld" "$TMP/start.o" "$TMP/linktest.o" -o "$TMP/linktest.elf"
$OBJCOPY -O binary -j .text "$TMP/linktest.elf" "$TMP/linktest.bin"

# The PS-X EXE header: entry 0x80010000, text loaded there, stack at
# 0x801ffff0, then the text padded to 2 KiB
python3 - "$TMP/linktest.bin" "$OUT" <<'EOF'
import struct, sys
text = open(sys.argv[1], 'rb').read()
text += b'\0' * (-len(text) % 2048)
head = bytearray(2048)
head[0:8] = b'PS-X EXE'
struct.pack_into('<IIIIIIIIIIII', head, 0x10,
      0x80010000, 0, 0x80010000, len(text), 0, 0, 0, 0, 0x801ffff0, 0, 0, 0)
head[0x4c:0x4c + 33] = b'Sony Computer Entertainment Inc. '[:33]
open(sys.argv[2], 'wb').write(bytes(head) + text)
EOF
