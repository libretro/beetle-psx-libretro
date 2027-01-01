/* The Patch Manager test's BIOS program for free work at the presents to
 * come (PATCH_MANAGER_LATER_PORT; see later_program in patch_manager_test.c,
 * which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL later_test.S -o l.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start l.o -o l.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text l.elf l.bin
 * Waits for the word at 0x400, leaves the routine below for the presents to
 * come if the word at 0x404 is not zero, and runs a loop of 300000 turns
 * that loads, multiplies, and uses the GTE, the scratchpad and the RAM.
 * What it comes to is at 0x500..0x510, and root counter 2's count over it
 * at 0x514; 0x418 = 1. The routine changes every register, and the memory
 * the loop uses, and counts its runs in patch memory at 0x80801000: no
 * more once they are the word at 0x80801004. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	/* the GTE on, and interrupts (none is unmasked) */
	lui	$v0, 0x4000
	ori	$v0, $v0, 1
	mtc0	$v0, $12
	nop
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	lui	$t3, 0xa080
	sw	$zero, 0x1000($t3)
	lw	$v0, 0x408($t2)
	nop
	sw	$v0, 0x1004($t3)
	lw	$v0, 0x404($t2)
	nop
	beqz	$v0, go
	nop
	ori	$v1, $zero, 1
	sw	$v1, 0x2068($t0)
	lui	$v1, %hi(later)
	addiu	$v1, $v1, %lo(later)
	sw	$v1, 0x2090($t0)
	sw	$zero, 0x2068($t0)
go:	lui	$s0, 4
	ori	$s0, $s0, 0x93e0
	move	$s1, $zero
	move	$s2, $zero
	move	$s3, $zero
	move	$s4, $zero
	sw	$zero, 0x1124($t0)
	sw	$zero, 0x1120($t0)
	ori	$v0, $zero, 7
	sw	$v0, 0x600($t2)
	sw	$v0, 0($t0)
	mtc2	$v0, $9
loop:	lw	$v0, 0x600($t2)
	xor	$s2, $s2, $s0
	addu	$s1, $s1, $v0
	multu	$s1, $s0
	mfhi	$v1
	addu	$s3, $s3, $v1
	lw	$t4, 0($t0)
	mfc2	$t5, $9
	addiu	$v0, $v0, 3
	sw	$v0, 0x600($t2)
	addu	$t4, $t4, $t5
	addu	$s4, $s4, $t4
	sw	$s0, 0($t0)
	addiu	$s0, $s0, -1
	bnez	$s0, loop
	mtc2	$s0, $9
	lw	$v0, 0x1120($t0)
	sw	$s1, 0x500($t2)
	sw	$s2, 0x504($t2)
	sw	$s3, 0x508($t2)
	sw	$s4, 0x50c($t2)
	lw	$v1, 0x600($t2)
	andi	$v0, $v0, 0xffff
	sw	$v1, 0x510($t2)
	sw	$v0, 0x514($t2)
	lw	$v0, 0x1000($t3)
	nop
	sw	$v0, 0x518($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop

later:	lui	$t0, 0x8000
	lui	$t1, 0x1f80
	ori	$v0, $zero, 0x5a5a
	sw	$v0, 0x600($t0)
	sw	$v0, 0($t1)
	mtc2	$v0, $9
	mult	$v0, $v0
	lui	$t2, 0xa080
	lw	$v1, 0x1000($t2)
	lw	$a0, 0x1004($t2)
	addiu	$v1, $v1, 1
	sw	$v1, 0x1000($t2)
	sltu	$a1, $v1, $a0
	li	$at, -1
	li	$a2, -1
	li	$a3, -1
	li	$t3, -1
	li	$t4, -1
	li	$t5, -1
	li	$t6, -1
	li	$t7, -1
	li	$s0, -1
	li	$s1, -1
	li	$s2, -1
	li	$s3, -1
	li	$s4, -1
	li	$s5, -1
	li	$s6, -1
	li	$s7, -1
	li	$t8, -1
	li	$t9, -1
	li	$gp, -1
	li	$sp, -1
	li	$fp, -1
	li	$ra, -1
	sw	$a1, 0x2090($t1)
stay:	b	stay
	nop
