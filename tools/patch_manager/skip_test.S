/* The Patch Manager test's BIOS program for drawing in 480i (see
 * skip_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL skip_test.S -o t.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start t.o -o t.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text t.elf t.bin
 * With no interrupt taken it clears VRAM's first rows, sets a 480i
 * display with drawing in the displayed field's rows off (E1 bit 10
 * clear), and as many lines after each vertical blank's interrupt flag as
 * the word at 0x404 says (counted by timer 1) draws a white rectangle one
 * pixel wide and two rows high at x = the field's number, y = 0: only the
 * row GPUSTAT bit 31 does not have is drawn. It reads the two
 * pixels back (the upper row in the low half) into the word at
 * 0x500 + 4 * number for the first 64 fields, and counts the fields at
 * 0x400. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	sw	$zero, 0x1074($t0)
	sw	$zero, 0x1814($t0)
	lui	$v0, 0x0200
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	lui	$v0, 0x0010
	ori	$v0, $v0, 0x0080
	sw	$v0, 0x1810($t0)
	lui	$v0, 0x0800
	ori	$v0, $v0, 0x0024
	sw	$v0, 0x1814($t0)
	lui	$v0, 0x0500
	sw	$v0, 0x1814($t0)
	lui	$v0, 0x0300
	sw	$v0, 0x1814($t0)
	lui	$v0, 0xe100
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe300
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe407
	ori	$v0, $v0, 0xffff
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe500
	sw	$v0, 0x1810($t0)
	move	$s4, $zero
wait:	lw	$v0, 0x1070($t0)
	nop
	andi	$v0, $v0, 1
	beqz	$v0, wait
	nop
	addiu	$v0, $zero, -2
	sw	$v0, 0x1070($t0)
	ori	$v0, $zero, 0x100
	sw	$v0, 0x1114($t0)
	lw	$t1, 0x404($t2)
lines:	lw	$v0, 0x1110($t0)
	nop
	sltu	$v0, $v0, $t1
	bnez	$v0, lines
	nop
	sltiu	$v0, $s4, 64
	beqz	$v0, count
	nop
	lui	$v0, 0x60ff
	ori	$v0, $v0, 0xffff
	sw	$v0, 0x1810($t0)
	sw	$s4, 0x1810($t0)
	lui	$a0, 0x0002
	ori	$a0, $a0, 0x0001
	sw	$a0, 0x1810($t0)
	lui	$v0, 0xc000
	sw	$v0, 0x1810($t0)
	sw	$s4, 0x1810($t0)
	sw	$a0, 0x1810($t0)
	lw	$v1, 0x1810($t0)
	sll	$v0, $s4, 2
	addu	$v0, $v0, $t2
	sw	$v1, 0x500($v0)
count:
	addiu	$s4, $s4, 1
	b	wait
	sw	$s4, 0x400($t2)
