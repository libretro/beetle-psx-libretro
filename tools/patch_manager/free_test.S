/* The Patch Manager test's BIOS program for free patch code (see
 * free_program in patch_manager_test.c, which holds it assembled and puts
 * the routine's address in words 8 and 9):
 *   mipsel-linux-gnu-as -mips1 -EL free_test.S -o f.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start f.o -o f.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text f.elf f.bin
 * Waits for the word at 0x400, puts "jr $ra; nop" at the routine's
 * address (the last two words of the patch's code), then times with root
 * counter 2 at the system clock 32 calls of it (to 0x500) and 32 of the
 * same instructions with each call made to the instruction after it
 * instead (to 0x504); 0x408 = 1. Thirty-two, so that a routine that took
 * the console's time would show even under a patch's CPU floor, where
 * the counter steps once in several of the CPU's clocks. */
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
	sw	$zero, 4($t1)
	sw	$zero, 4($t0)
	la	$t5, with
	la	$t8, after
	jr	$t5
	nop
with:	ori	$s2, $zero, 32
	lw	$s0, 0($t0)
1:	jalr	$t1
	nop
	addiu	$s2, $s2, -1
	bnez	$s2, 1b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x500($t3)
	la	$t5, without
	jr	$t5
	nop
without:
	ori	$s2, $zero, 32
	lw	$s0, 0($t0)
2:	jalr	$t8
	nop
after:	addiu	$s2, $s2, -1
	bnez	$s2, 2b
	nop
	lw	$s1, 0($t0)
	nop
	subu	$s1, $s1, $s0
	sw	$s1, 0x504($t3)
	ori	$t2, $zero, 1
	sw	$t2, 0x408($t3)
here:	b	here
	nop
