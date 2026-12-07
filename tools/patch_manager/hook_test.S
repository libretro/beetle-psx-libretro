/* The Patch Manager test's BIOS program for interrupts at a patch's hook
 * (see hook_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL hook_test.S -o h.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start h.o -o h.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text h.elf h.bin
 * Copies a block of code to 0x80001F80 and to 0x80000F80: a loop that
 * calls the routine at its offset 0x40, eight nops and `jr $ra; nop` at
 * offset 0x60 - 0x80000FE0 in the second block, where the lane's hook
 * patch puts its jump. Waits for the word at 0x400, then runs the loop
 * 40000 times in the first block and then in the second, and all of that
 * again (what is logged is the second time's), each from root
 * counter 2 reset, with its interrupt at the system clock's target: 2003,
 * then 2003 + (count & 31) as each is taken, so the interrupts come at
 * every instruction of the loop in turn. The
 * interrupt logs EPC, CAUSE and root counter 2 as it is taken (the time
 * since the interrupt came), 16 bytes each, at 0x2000 for the first block
 * and at 0x3000 for the second, up to 255 of each; the counts are
 * at 0x410 and 0x414, and 0x40C = 1 at the end. */
	.set noreorder
	.set noat
	.text
	.globl start
start:	j	main
	nop
	.org 0x180
	lui	$k0, 0x8000
	lw	$k1, 0x404($k0)
	nop
	addiu	$k1, $k1, 1
	sw	$k1, 0x404($k0)
	addiu	$k1, $k1, -1
	sltiu	$k0, $k1, 255
	beqz	$k0, ack
	sll	$k1, $k1, 4
	lui	$k0, 0x8000
	lw	$k0, 0x408($k0)
	nop
	addu	$k1, $k1, $k0
	lui	$k0, 0x1f80
	lw	$k0, 0x1120($k0)
	nop
	sw	$k0, 8($k1)
	mfc0	$k0, $14
	nop
	sw	$k0, 0($k1)
	mfc0	$k0, $13
	nop
	sw	$k0, 4($k1)
ack:	lui	$k0, 0x8000
	lw	$k1, 0x404($k0)
	lui	$k0, 0x1f80
	andi	$k1, $k1, 31
	addiu	$k1, $k1, 2003
	sw	$k1, 0x1128($k0)
	addiu	$k1, $zero, -65
	sw	$k1, 0x1070($k0)
	mfc0	$k0, $14
	nop
	jr	$k0
	rfe

/* the block: offsets 0x00..0x67 */
blk:	jalr	$s3
	nop
	addiu	$s2, $s2, -1
	bnez	$s2, blk
	nop
	jr	$t9
	nop
	nop
	.word	0, 0, 0, 0, 0, 0, 0, 0
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	jr	$ra
	nop
blkend:

main:	lui	$sp, 0x801f
	la	$t0, blk
	lui	$t1, 0x8000
	ori	$t1, $t1, 0x0f80
	lui	$t2, 0x8000
	ori	$t2, $t2, 0x1f80
	li	$t3, (blkend - blk) / 4
cp:	lw	$t4, 0($t0)
	addiu	$t0, $t0, 4
	sw	$t4, 0($t1)
	sw	$t4, 0($t2)
	addiu	$t1, $t1, 4
	addiu	$t3, $t3, -1
	bnez	$t3, cp
	addiu	$t2, $t2, 4
	lui	$t3, 0x8000
w:	lw	$t4, 0x400($t3)
	nop
	beqz	$t4, w
	nop
	lui	$t0, 0x1f80
	li	$t4, 0x58
	sw	$t4, 0x1124($t0)
	li	$t4, 0x40
	sw	$t4, 0x1074($t0)
	/* twice: the first time, a dynarec makes its blocks */
	li	$s6, 2
twice:
	/* the first block */
	li	$t6, 0x80002000
	lui	$t5, 0x8000
	ori	$t5, $t5, 0x1f80
	bal	half
	nop
	sw	$t7, 0x410($t3)
	/* the second, with the hook */
	li	$t6, 0x80003000
	lui	$t5, 0x8000
	ori	$t5, $t5, 0x0f80
	bal	half
	nop
	sw	$t7, 0x414($t3)
	addiu	$s6, $s6, -1
	bnez	$s6, twice
	nop
	li	$t4, 1
	sw	$t4, 0x40c($t3)
here:	b	here
	nop

/* one block's run: $t5 the block, $t6 the log; $t7 the count after */
half:	move	$s7, $ra
	li	$t4, 0x00400000
	mtc0	$t4, $12
	sw	$zero, 0x404($t3)
	sw	$t6, 0x408($t3)
	addiu	$s3, $t5, 0x40
	li	$s2, 40000
	la	$t9, back
	li	$t4, 2003
	sw	$t4, 0x1128($t0)
	addiu	$t4, $zero, -65
	sw	$t4, 0x1070($t0)
	sw	$zero, 0x1120($t0)
	li	$t4, 0x00400401
	mtc0	$t4, $12
	nop
	jr	$t5
	nop
back:	li	$t4, 0x00400000
	mtc0	$t4, $12
	nop
	lw	$t7, 0x404($t3)
	jr	$s7
	nop
