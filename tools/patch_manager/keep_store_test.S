/* The Patch Manager test's BIOS program for the stores of a free section
 * that keeps the console's RAM (see keep_store_program in
 * patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL keep_store_test.S -o k.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start k.o -o k.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text k.elf k.bin
 * Waits for the word at 0x400. 256 times over: a word in each of 14 pages
 * from 0x10000 is set, a section opened with 2, every kind of store made
 * to a page of its own, the RAM put back with 3, the stores made again,
 * the section closed. 0x500 gets a bit for each page not as it was at the
 * opening, 0x504 one for each page the stores did not reach, 0x508 a
 * count of the wrong values of registers set in two steps with a store
 * between them; 0x418 = 1. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	mfc0	$v0, $12
	lui	$at, 0x4000
	or	$v0, $v0, $at
	mtc0	$v0, $12
	lui	$v0, 0x0800
	sw	$v0, 0x10f0($t0)	/* DMA 6 on */
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	move	$s7, $v0
	lui	$s0, 0x8001		/* the pages */
	lui	$s1, 0x5a5a
	ori	$s1, $s1, 0xa5a5	/* what is in them */
	move	$s2, $zero		/* pages not put back */
	move	$s3, $zero		/* pages not reached */
	move	$s4, $zero		/* wrong registers */
	ori	$s5, $zero, 256
	addiu	$sp, $s0, 0x6000
	addiu	$gp, $s0, 0x7000
	lui	$s6, 0x8002

pass:	move	$a0, $s0
	ori	$a1, $zero, 14
fill:	sw	$s1, 0($a0)
	addiu	$a1, $a1, -1
	bnez	$a1, fill
	addiu	$a0, $a0, 0x1000

	ori	$v0, $zero, 2
	sw	$v0, 0x2068($t0)
	/* compiled with the loop at "wait", before they have run */
	bnez	$s7, p_1
	swl	$zero, -0x3ffd($s6)	/* page 12 */
	nop
p_1:	bnez	$s7, p_2
	swr	$zero, -0x3000($s6)	/* page 13 */
	nop
p_2:	bal	stores
	nop
	bal	differ
	nop
	xori	$v1, $v1, 0x3fff
	or	$s3, $s3, $v1
	ori	$v0, $zero, 3
	sw	$v0, 0x2068($t0)
	bal	differ
	nop
	or	$s2, $s2, $v1
	bal	stores
	nop
	sw	$zero, 0x2068($t0)
	bal	differ
	nop
	or	$s2, $s2, $v1
	addiu	$s5, $s5, -1
	bnez	$s5, pass
	nop
	sw	$s2, 0x500($t2)
	sw	$s3, 0x504($t2)
	sw	$s4, 0x508($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop

/* $v1 = a bit for each page whose word is not $s1 */
differ:	move	$a0, $s0
	move	$v1, $zero
	ori	$a1, $zero, 1
d_next:	lw	$v0, 0($a0)
	addiu	$a0, $a0, 0x1000
	beq	$v0, $s1, d_same
	nop
	or	$v1, $v1, $a1
d_same:	sll	$a1, $a1, 1
	sltiu	$v0, $a1, 0x4000
	bnez	$v0, d_next
	nop
	jr	$ra
	nop

stores:	lui	$t9, 0x8001
	mtc2	$zero, $9
	mtc2	$zero, $10
	ori	$t3, $zero, 0x8001
	/* a register set in two steps, a store between them */
	lui	$t4, 0x1234
	sw	$zero, 0x0000($t9)	/* page 0 */
	ori	$t4, $t4, 0x5678
	lui	$t5, 0x1235
	sh	$zero, 0x1000($t9)	/* page 1 */
	addiu	$t5, $t5, -1
	sll	$t6, $t3, 16
	sb	$zero, 0x2000($t9)	/* page 2 */
	sra	$t6, $t6, 16
	swl	$zero, 0x3003($t9)	/* page 3 */
	swr	$zero, 0x4000($t9)	/* page 4 */
	swc2	$9, 0x5000($t9)		/* page 5 */
	sw	$zero, 0($sp)		/* page 6 */
	sw	$zero, 0($gp)		/* page 7 */
	bnez	$t9, s_1
	sw	$zero, -0x8000($s6)	/* page 8 */
	nop
s_1:	bnez	$t9, s_2
	swc2	$10, -0x7000($s6)	/* page 9 */
	nop
s_2:	lui	$t7, 0x1234
	ori	$t7, $t7, 0x5678
	xor	$t4, $t4, $t7
	sltu	$t4, $zero, $t4
	addu	$s4, $s4, $t4
	lui	$t7, 0x1234
	ori	$t7, $t7, 0xffff
	xor	$t5, $t5, $t7
	sltu	$t5, $zero, $t5
	addu	$s4, $s4, $t5
	addiu	$t7, $zero, -0x7fff
	xor	$t6, $t6, $t7
	sltu	$t6, $zero, $t6
	addu	$s4, $s4, $t6
	/* page 10: DMA 6, two words down from its second */
	lui	$t7, 0x0001
	ori	$t7, $t7, 0xa004
	sw	$t7, 0x10e0($t0)
	ori	$t7, $zero, 2
	sw	$t7, 0x10e4($t0)
	lui	$t7, 0x1100
	ori	$t7, $t7, 0x0002
	sw	$t7, 0x10e8($t0)
s_dma:	lw	$t7, 0x10e8($t0)
	lui	$t8, 0x0100
	and	$t7, $t7, $t8
	bnez	$t7, s_dma
	nop
	/* page 11: through the uncached mirror */
	lui	$t7, 0xa001
	ori	$t7, $t7, 0xb000
	jr	$ra
	sw	$zero, 0($t7)
