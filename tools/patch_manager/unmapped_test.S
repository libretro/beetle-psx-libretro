/* The Patch Manager test's BIOS program for loads and stores where
 * nothing is mapped (see unmapped_program in patch_manager_test.c, which
 * holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL unmapped_test.S -o u.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start u.o -o u.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text u.elf u.bin
 *
 * Stores to and loads from 0x1F810000, past the hardware registers,
 * 200000 times: long enough for a dynarec to have compiled the loop.
 * Words in RAM it leaves:
 *   0x400 the loads' sum
 *   0x404 the turns run (200000)
 *   0x408 1 once done */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$s0, 0x8000
	lui	$t0, 0xbf81
	lui	$t2, 0x3
	ori	$t2, $t2, 0x0d40
	or	$t3, $zero, $zero
	or	$t4, $zero, $zero
1:	sw	$t4, 0($t0)
	lw	$t1, 0($t0)
	addiu	$t4, $t4, 1
	addiu	$t2, $t2, -1
	bne	$t2, $zero, 1b
	addu	$t3, $t3, $t1
	sw	$t3, 0x400($s0)
	sw	$t4, 0x404($s0)
	ori	$t5, $zero, 1
	sw	$t5, 0x408($s0)
2:	b	2b
	nop
