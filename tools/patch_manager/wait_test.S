/* The Patch Manager test's BIOS program for polling loops (see
 * wait_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL wait_test.S -o w.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 w.o -o w.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text w.elf w.bin
 *
 * The test puts after it, in the image:
 *   0x800 the head of a listed loop that waits for a count of vertical
 *         blanks, 0x804 its words' number, 0x808 where its count is,
 *         0x80c the routine its give-up calls, 0x810 its words
 *   0xa00 the waits to make, two words each: the turns the loop is given
 *         before it gives up, and the interrupts let through (I_MASK);
 *         ended by turns of 0
 *
 * The program copies the loop to its place in RAM, plants a way back to
 * itself after the loop and at the give-up's routine, counts vertical
 * blanks as the game's library does (in an interrupt handler, at the
 * count's place) with a timer's interrupt coming in between, and makes
 * each wait: the loop is entered as its function enters it, with the
 * turns at 16(sp), the count to reach in a0 and -1 in v1. As a wait ends,
 * by the count or by the give-up, eight words are left for the test from
 * 0x1000 on: which end, root counters 0, 1 and 2, the turns left, the
 * count, v0 and the interrupts taken. 0x400 is 1 when all are made. */
	.set noreorder
	.set noat
	.text
start:
	j	main
	nop

/* the interrupt handler, where the reset state's vectors lead */
	.org	0x180
	lui	$k0, 0x1f80
	lw	$k1, 0x1070($k0)
	nop
	andi	$k1, $k1, 1
	beqz	$k1, 1f
	sw	$zero, 0x1070($k0)
	lui	$k1, 0xbfc0
	lw	$k1, 0x808($k1)
	nop
	lw	$k0, 0($k1)
	nop
	addiu	$k0, $k0, 1
	sw	$k0, 0($k1)
1:	lw	$k0, 0x404($zero)
	nop
	addiu	$k0, $k0, 1
	sw	$k0, 0x404($zero)
	mfc0	$k0, $14
	nop
	jr	$k0
	rfe

main:
	lui	$s3, 0x1f80
	lui	$s4, 0xbfc0
/* the instruction cache on, as the console's own BIOS leaves it */
	lui	$t0, 0x0001
	ori	$t0, $t0, 0xe988
	lui	$t1, 0xfffe
	sw	$t0, 0x0130($t1)
/* the loop to its place */
	lw	$s0, 0x800($s4)
	lw	$t2, 0x804($s4)
	addiu	$t0, $s4, 0x810
	or	$t1, $s0, $zero
1:	lw	$t3, 0($t0)
	addiu	$t0, $t0, 4
	addiu	$t2, $t2, -1
	sw	$t3, 0($t1)
	bnez	$t2, 1b
	addiu	$t1, $t1, 4
/* after it, the way back for a wait that ended by the count: t1 is there */
	bal	2f
	nop
2:	addiu	$t4, $ra, ended - 2b
	jal	plant
	ori	$t5, $zero, 0
/* and at the routine the give-up calls */
	lw	$t1, 0x80c($s4)
	bal	3f
	nop
3:	addiu	$t4, $ra, gaveup - 3b
	jal	plant
	ori	$t5, $zero, 0
/* root counter 0 counts the processor's clock, 1 lines, 2 an eighth of
 * the clock up to 1000 and interrupts there, again and again */
	sw	$zero, 0x1104($s3)
	ori	$t0, $zero, 0x0100
	sw	$t0, 0x1114($s3)
	ori	$t0, $zero, 1000
	sw	$t0, 0x1128($s3)
	ori	$t0, $zero, 0x0258
	sw	$t0, 0x1124($s3)
	sw	$zero, 0x1070($s3)
	sw	$zero, 0x1074($s3)
/* interrupts on, the vectors still the ROM's */
	lui	$t0, 0x0040
	ori	$t0, $t0, 0x0401
	mtc0	$t0, $12
	nop
	lui	$s5, 0x8000
	ori	$s5, $s5, 0x1000
	addiu	$s6, $s4, 0xa00
	lw	$s7, 0x808($s4)

next:
	lw	$t0, 0($s6)
	lw	$t1, 4($s6)
	beqz	$t0, done
	addiu	$s6, $s6, 8
	sw	$t1, 0x1074($s3)
	lui	$sp, 0x801f
	ori	$sp, $sp, 0xf000
	sw	$t0, 16($sp)
	lw	$a0, 0($s7)
	addiu	$v1, $zero, -1
	jr	$s0
	addiu	$a0, $a0, 1

ended:
	b	log
	ori	$t0, $zero, 0
gaveup:
	ori	$t0, $zero, 1
log:
	sw	$t0, 0($s5)
	lhu	$t0, 0x1100($s3)
	lhu	$t1, 0x1110($s3)
	lhu	$t2, 0x1120($s3)
	sw	$t0, 4($s5)
	sw	$t1, 8($s5)
	sw	$t2, 12($s5)
	lw	$t0, 16($sp)
	lw	$t1, 0($s7)
	sw	$t0, 16($s5)
	sw	$t1, 20($s5)
	sw	$v0, 24($s5)
	lw	$t0, 0x404($zero)
	nop
	sw	$t0, 28($s5)
	b	next
	addiu	$s5, $s5, 32

done:
	ori	$t0, $zero, 1
	sw	$t0, 0x400($zero)
4:	b	4b
	nop

/* at t1: lui t8, hi(t4); ori t8, t8, lo(t4); jr t8; nop */
plant:
	srl	$t6, $t4, 16
	lui	$t7, 0x3c18
	or	$t7, $t7, $t6
	sw	$t7, 0($t1)
	andi	$t6, $t4, 0xffff
	lui	$t7, 0x3718
	or	$t7, $t7, $t6
	sw	$t7, 4($t1)
	lui	$t7, 0x0300
	ori	$t7, $t7, 0x0008
	sw	$t7, 8($t1)
	jr	$ra
	sw	$zero, 12($t1)
