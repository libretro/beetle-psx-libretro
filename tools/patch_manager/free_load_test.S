/* The Patch Manager test's BIOS program for loads in the delay slots that
 * lead into and out of a patch's code (see free_load_program in
 * patch_manager_test.c, which holds it assembled and puts the address of
 * the last four words of the patch's code in words 8 and 9):
 *   mipsel-linux-gnu-as -mips1 -EL free_load_test.S -o f.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start f.o -o f.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text f.elf f.bin
 * Waits for the word at 0x400, puts two routines in those words: the first
 * "jr $ra; lw $at, 0x400($t3)", the second "jr $ra; nop". Then times with
 * root counter 2 at the system clock 1024 calls of each through jalr with a
 * nop in the delay slot (the first, to 0x500), 1024 of the second with
 * "lw $at, 0x400($t3)" in the jalr's delay slot (to 0x508), and the same
 * instructions with each call made to the instruction after it instead
 * (to 0x504 and 0x50C); 0x408 = 1. After each call of the first the
 * game adds $at, which the routine's load sets to the word at 0x400 (1),
 * to $s3 (to 0x510); the instructions without the call set $at to 1 in
 * the jalr's delay slot (to 0x514). A load in the patch's code takes none
 * of the console's time and is done when the game goes on, and one the
 * game makes before it takes as much as without it: the pairs are the
 * same. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$sp, 0x801f
	lui	$t0, 0x1f80
	ori	$t0, $t0, 0x1120
	lui	$t3, 0x8000
wait:	lw	$t2, 0x400($t3)
	nop
	beqz	$t2, wait
	nop
	lui	$t1, 0
	ori	$t1, $t1, 0
	lui	$t2, 0x03e0
	ori	$t2, $t2, 8
	sw	$t2, 0($t1)
	lui	$t4, 0x8d61
	ori	$t4, $t4, 0x0400
	sw	$t4, 4($t1)
	sw	$t2, 8($t1)
	sw	$zero, 12($t1)
	addiu	$t7, $t1, 8
	sw	$zero, 4($t0)
	la	$t5, a_with
	jr	$t5
	nop
a_with:	ori	$s2, $zero, 1024
	move	$s3, $zero
	lw	$s0, 0($t0)
1:	jalr	$t1
	nop
	addu	$s3, $s3, $at
	addiu	$s2, $s2, -1
	bnez	$s2, 1b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x500($t3)
	sw	$s3, 0x510($t3)
	la	$t5, a_without
	la	$t8, a_after
	jr	$t5
	nop
a_without:
	ori	$s2, $zero, 1024
	move	$s3, $zero
	lw	$s0, 0($t0)
2:	jalr	$t8
	ori	$at, $zero, 1
a_after:
	addu	$s3, $s3, $at
	addiu	$s2, $s2, -1
	bnez	$s2, 2b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x504($t3)
	sw	$s3, 0x514($t3)
	la	$t5, b_with
	jr	$t5
	nop
b_with:	ori	$s2, $zero, 1024
	lw	$s0, 0($t0)
3:	jalr	$t7
	lw	$at, 0x400($t3)
	addiu	$s2, $s2, -1
	bnez	$s2, 3b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x508($t3)
	la	$t5, b_without
	la	$t8, b_after
	jr	$t5
	nop
b_without:
	ori	$s2, $zero, 1024
	lw	$s0, 0($t0)
4:	jalr	$t8
	lw	$at, 0x400($t3)
b_after:
	addiu	$s2, $s2, -1
	bnez	$s2, 4b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x50c($t3)
	ori	$t2, $zero, 1
	sw	$t2, 0x408($t3)
here:	b	here
	nop
