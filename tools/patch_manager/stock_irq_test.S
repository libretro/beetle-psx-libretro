/* The Patch Manager test's BIOS program for what a program sees of the
 * console's time between its fields (see stock_irq_program in
 * patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL stock_irq_test.S -o t.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start t.o -o t.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text t.elf t.bin
 * It takes the vertical blank's interrupt and root counter 2's (the
 * system clock in eighths, at its target), counting them at 0x400 and
 * 0x404. After each of the first 63 vertical blanks it sets root counter
 * 0 to one of four modes (system clock; dot clock; dot clock, reset at
 * the horizontal blank; dot clock, reset at and paused outside it),
 * sends the GPU two fills and counts the reads of GPUSTAT until it is
 * ready for a command again. The field's eight words, 32 bytes for each
 * vertical blank from 0x1000: the address the vertical blank's
 * interrupt came at and root counter 2 then; the reads until ready;
 * root counters 0, 1 (horizontal blanks) and 2 after them; the count of
 * root counter 2's interrupts; GPUSTAT.
 * With bit 2 of the word at 0x408 the drawing is a linked list of 64
 * fills sent by DMA, and the reads counted are first those of the
 * channel's control until the transfer is over.
 * With bit 0 of the word at 0x408 each turn of its wait for the next
 * vertical blank opens and closes a free section; with bit 1 too it
 * reads in the section a register of every device: the three root
 * counters, the SPU (16 and 32 bits), the CD (8 and 32), the interrupt
 * controller's two, the DMA's two, GPUSTAT, the MDEC's status, the pad's
 * and the serial port's. With bit 3 it loads words of patch memory
 * in the section and stores each back where it was (bytes, halfwords,
 * words, lwl/lwr; cached and uncached). With bit 4 root counter 2's
 * target is 0x30 (an interrupt every 384 clocks) and each turn of the
 * wait runs 192 instructions without a branch, a dynarec's block that it
 * stops at the end of only, and root counter 2's interrupts add the
 * address each came at to their count. */
	.set noreorder
	.set noat
	.text
	.globl start
start:	j	main
	nop
	.org 0x180
	lui	$k0, 0x1f80
	lw	$k1, 0x1070($k0)
	nop
	andi	$k1, $k1, 1
	beqz	$k1, timer
	nop
	lui	$k1, 0x8000
	lw	$k0, 0x400($k1)
	nop
	addiu	$k0, $k0, 1
	sw	$k0, 0x400($k1)
	sltiu	$k1, $k0, 64
	beqz	$k1, vack
	nop
	sll	$k0, $k0, 5
	lui	$k1, 0x8000
	addu	$k0, $k0, $k1
	mfc0	$k1, $14
	nop
	sw	$k1, 0x1000($k0)
	lui	$k1, 0x1f80
	lw	$k1, 0x1120($k1)
	nop
	sw	$k1, 0x1004($k0)
vack:	lui	$k0, 0x1f80
	addiu	$k1, $zero, -2
	b	back
	sw	$k1, 0x1070($k0)
timer:	lui	$k1, 0x8000
	lw	$k0, 0x404($k1)
	lw	$k1, 0x408($k1)
	addiu	$k0, $k0, 1
	andi	$k1, $k1, 16
	beqz	$k1, tcount
	nop
	mfc0	$k1, $14
	nop
	addu	$k0, $k0, $k1
tcount:	lui	$k1, 0x8000
	sw	$k0, 0x404($k1)
	lui	$k0, 0x1f80
	ori	$k1, $zero, 1
	sw	$k1, 0x1070($k0)
back:	mfc0	$k0, $14
	nop
	jr	$k0
	rfe

main:	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	sw	$zero, 0x1814($t0)
	li	$v0, 0x08000001
	sw	$v0, 0x1814($t0)
	li	$v0, 0x03000000
	sw	$v0, 0x1814($t0)
	ori	$v0, $zero, 0x3000
	lw	$v1, 0x408($t2)
	nop
	andi	$v1, $v1, 16
	beqz	$v1, slow
	nop
	ori	$v0, $zero, 0x30
slow:	sw	$v0, 0x1128($t0)
	ori	$v0, $zero, 0x0258
	sw	$v0, 0x1124($t0)
	ori	$v0, $zero, 0x0100
	sw	$v0, 0x1114($t0)
	sw	$zero, 0x1070($t0)
	ori	$v0, $zero, 0x41
	sw	$v0, 0x1074($t0)
	/* a list of 64 fills for the GPU's DMA, at 0x2000: long enough for
	 * its transfer to meet the GPU's events at their own times */
	li	$v0, 0x04000002
	sw	$v0, 0x1814($t0)
	li	$v0, 0x07654b21
	sw	$v0, 0x10f0($t0)
	ori	$a0, $t2, 0x2000
	ori	$a1, $zero, 64
	lui	$a2, 0x0300
	ori	$a3, $zero, 0x2010
list:	or	$v0, $a2, $a3
	sw	$v0, 0($a0)
	li	$v0, 0x02404040
	sw	$v0, 4($a0)
	ori	$v0, $zero, 0x200
	sw	$v0, 8($a0)
	li	$v0, 0x00400040
	sw	$v0, 12($a0)
	addiu	$a0, $a0, 16
	addiu	$a1, $a1, -1
	bnez	$a1, list
	addiu	$a3, $a3, 16
	li	$v0, 0x03ffffff
	sw	$v0, -16($a0)
	li	$v0, 0x00400401
	mtc0	$v0, $12
	move	$s7, $zero
loop:	lw	$a1, 0x408($t2)
	nop
	andi	$v0, $a1, 1
	beqz	$v0, nosec
	nop
	ori	$v0, $zero, 1
	sw	$v0, 0x2068($t0)
	andi	$v0, $a1, 2
	beqz	$v0, pmem
	nop
	lw	$v0, 0x1100($t0)
	lw	$v0, 0x1110($t0)
	lw	$v0, 0x1120($t0)
	lhu	$v0, 0x1daa($t0)
	lw	$v0, 0x1c00($t0)
	lbu	$v0, 0x1800($t0)
	lw	$v0, 0x1800($t0)
	lw	$v0, 0x1070($t0)
	lw	$v0, 0x1074($t0)
	lw	$v0, 0x10f0($t0)
	lw	$v0, 0x10f4($t0)
	lw	$v0, 0x1814($t0)
	lw	$v0, 0x1824($t0)
	lhu	$v0, 0x1044($t0)
	lhu	$v0, 0x1054($t0)
	nop
pmem:	andi	$v0, $a1, 8
	beqz	$v0, endsec
	lui	$v1, 0x808f
	lw	$v0, 0x100($v1)
	nop
	sw	$v0, 0x100($v1)
	lbu	$v0, 0x109($v1)
	nop
	sb	$v0, 0x109($v1)
	lhu	$v0, 0x10a($v1)
	nop
	sh	$v0, 0x10a($v1)
	lwl	$v0, 0x113($v1)
	lwr	$v0, 0x110($v1)
	nop
	lui	$v1, 0xa08f
	lw	$v0, 0x114($v1)
	nop
	sw	$v0, 0x114($v1)
	nop
endsec:	sw	$zero, 0x2068($t0)
nosec:	andi	$v0, $a1, 16
	beqz	$v0, nolong
	nop
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
	addiu	$v1, $v1, 1
nolong:	lw	$v0, 0x400($t2)
	nop
	beq	$v0, $s7, loop
	nop
	move	$s7, $v0
	sltiu	$v1, $s7, 64
	beqz	$v1, loop
	nop
	sll	$s6, $s7, 5
	addu	$s6, $s6, $t2
	andi	$v1, $s7, 3
	sll	$v1, $v1, 2
	la	$a0, modes
	addu	$a0, $a0, $v1
	lw	$v1, 0($a0)
	nop
	sw	$v1, 0x1104($t0)
	lw	$v0, 0x408($t2)
	move	$v1, $zero
	andi	$v0, $v0, 4
	beqz	$v0, fills
	nop
	/* the list by DMA, and the reads of its channel until it is done */
	ori	$v0, $zero, 0x2000
	sw	$v0, 0x10a0($t0)
	sw	$zero, 0x10a4($t0)
	li	$v0, 0x01000401
	sw	$v0, 0x10a8($t0)
dma:	lw	$v0, 0x10a8($t0)
	addiu	$v1, $v1, 1
	srl	$v0, $v0, 24
	andi	$v0, $v0, 1
	bnez	$v0, dma
	nop
	b	poll
	nop
fills:	li	$v0, 0x02000080
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	li	$v0, 0x00f00140
	sw	$v0, 0x1810($t0)
	li	$v0, 0x02008000
	sw	$v0, 0x1810($t0)
	ori	$v0, $zero, 0x200
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00400040
	sw	$v0, 0x1810($t0)
poll:	lw	$v0, 0x1814($t0)
	addiu	$v1, $v1, 1
	srl	$v0, $v0, 26
	andi	$v0, $v0, 1
	beqz	$v0, poll
	nop
	sw	$v1, 0x1008($s6)
	lw	$v0, 0x1100($t0)
	nop
	sw	$v0, 0x100c($s6)
	lw	$v0, 0x1110($t0)
	nop
	sw	$v0, 0x1010($s6)
	lw	$v0, 0x1120($t0)
	nop
	sw	$v0, 0x1014($s6)
	lw	$v0, 0x404($t2)
	nop
	sw	$v0, 0x1018($s6)
	lw	$v0, 0x1814($t0)
	nop
	sw	$v0, 0x101c($s6)
	b	loop
	nop
modes:	.word	0x0000, 0x0100, 0x0103, 0x0105
