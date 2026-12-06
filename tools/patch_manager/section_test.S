/* The Patch Manager test's BIOS program for what a free section opened
 * with 2 puts back, and for a state saved while one is open (see
 * section_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL section_test.S -o s.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start s.o -o s.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text s.elf s.bin
 * Waits for the word at 0x400, sets GTE control register 0, data register
 * 9 and the scratchpad's first word, stores 1 at 0x410 and waits for the
 * word at 0x408. Then, as many times as the word at 0x424 says, opens a
 * section with the word at 0x404 (1 or 2) and
 * in it clears the three, stores a word in each page from 0x100000 to the
 * address at 0x428 (at a place that moves through the page), a byte at 0x181001,
 * a half at 0x182002, the two halves of an unaligned word at 0x183001,
 * clears a 16-entry ordering table that ends at 0x190040 by DMA, and
 * stores 1 at 0x41c. If the word at 0x414 is set it then waits in the
 * section, by the idle port, for the word at 0x420. It closes the section,
 * and after the last stores GTE control register 0 at 0x500, data register
 * 9 at 0x504, the scratchpad's word at 0x508; 0x418 = 1. If the word at
 * 0x42c is set, it writes 3 to the port after its changes, reads GTE
 * control register 0, the scratchpad's word and the RAM word at 0x100000
 * as they are then (stored after the close at 0x510, 0x514, 0x518), and
 * changes the three again before it goes on. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	/* the GTE on */
	mfc0	$v0, $12
	lui	$at, 0x4000
	or	$v0, $v0, $at
	mtc0	$v0, $12
	nop
	move	$s0, $zero
	move	$s1, $zero
	move	$s2, $zero
	/* DPCR: the ordering table's channel on */
	lui	$v0, 0x0800
	sw	$v0, 0x10f0($t0)
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	lui	$v0, 0x1234
	ori	$v0, $v0, 0x5678
	ctc2	$v0, $0
	ori	$v1, $zero, 0x0abc
	mtc2	$v1, $9
	sw	$v0, 0($t0)
	ori	$v0, $zero, 1
	sw	$v0, 0x410($t2)
wait2:	lw	$v0, 0x408($t2)
	nop
	beqz	$v0, wait2
	nop
	lw	$t6, 0x404($t2)
	lw	$t8, 0x424($t2)
	lw	$t9, 0x428($t2)
again:	sw	$t6, 0x2068($t0)
	/* in the section */
	ctc2	$zero, $0
	mtc2	$zero, $9
	sw	$zero, 0($t0)
	lui	$t3, 0x8010
	lui	$t4, 0x8018
pages:	sw	$t3, 0($t3)
	addiu	$t3, $t3, 0x1004
	sltu	$v0, $t3, $t9
	bnez	$v0, pages
	nop
	ori	$v0, $zero, 0x5a
	sb	$v0, 0x1001($t4)
	ori	$v0, $zero, 0xa55a
	sh	$v0, 0x2002($t4)
	lui	$v0, 0xcafe
	ori	$v0, $v0, 0xf00d
	swl	$v0, 0x3004($t4)
	swr	$v0, 0x3001($t4)
	/* the ordering table by DMA */
	lui	$v0, 0x0019
	ori	$v0, $v0, 0x0040
	sw	$v0, 0x10e0($t0)
	ori	$v0, $zero, 16
	sw	$v0, 0x10e4($t0)
	lui	$v0, 0x1100
	ori	$v0, $v0, 2
	sw	$v0, 0x10e8($t0)
	ori	$v0, $zero, 1
	sw	$v0, 0x41c($t2)
	lw	$v0, 0x42c($t2)
	nop
	beqz	$v0, noback
	nop
	/* all back now, the section left open; then changed again */
	ori	$v0, $zero, 3
	sw	$v0, 0x2068($t0)
	cfc2	$s0, $0
	lw	$s1, 0($t0)
	lui	$v0, 0x8010
	lw	$s2, 0($v0)
	ctc2	$zero, $0
	sw	$zero, 0($t0)
	sw	$t0, 0($v0)
noback:	lw	$t7, 0x414($t2)
	nop
	beqz	$t7, close
	nop
inside:	sw	$zero, 0x2060($t0)
	lw	$v0, 0x420($t2)
	nop
	beqz	$v0, inside
	nop
close:	sw	$zero, 0x2068($t0)
	addiu	$t8, $t8, -1
	bgtz	$t8, again
	nop
	cfc2	$v0, $0
	mfc2	$v1, $9
	sw	$v0, 0x500($t2)
	sw	$v1, 0x504($t2)
	lw	$v0, 0($t0)
	nop
	sw	$v0, 0x508($t2)
	sw	$s0, 0x510($t2)
	sw	$s1, 0x514($t2)
	sw	$s2, 0x518($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop
