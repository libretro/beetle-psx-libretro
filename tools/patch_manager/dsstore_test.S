/* The Patch Manager test's BIOS program for stores in branch delay slots
 * (see dsstore_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL dsstore_test.S -o d.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start d.o -o d.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text d.elf d.bin
 *
 * Puts a routine of five words at 0x80010000 that returns 1 + 2 and calls
 * it 600000 times, long enough for a dynarec to have compiled it. Then a
 * loop of lbu, bne and, in the bne's delay slot, sb, copies the word
 * `addiu $v1, $zero, 5` over the routine's second word, 3000 times, each
 * followed by a call of the routine. Words in RAM it leaves:
 *   0x400 the routine's result before the copy (3)
 *   0x404 its result after (6: the copy took effect)
 *   0x408 1 once done
 *   0x40C the bytes the loop copied (12000)
 *   0x410 the times a register did not hold its value across such a store (0)
 *   0x420-0x42C four words the loop reads before the store
 *   0x430-0x43C what the registers held after it */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$s0, 0x8000
	lui	$s1, 0x8001
	la	$t0, routine
	or	$t1, $s1, $zero
	ori	$t2, $zero, 5
1:	lw	$t3, 0($t0)
	addiu	$t0, $t0, 4
	sw	$t3, 0($t1)
	addiu	$t2, $t2, -1
	bne	$t2, $zero, 1b
	addiu	$t1, $t1, 4
	lui	$s2, 0x5b
	ori	$s2, $s2, 0x8d80
2:	jalr	$s1
	nop
	addiu	$s2, $s2, -1
	bne	$s2, $zero, 2b
	nop
	sw	$v0, 0x400($s0)
	ori	$s3, $zero, 3000
	or	$t3, $zero, $zero
4:	la	$t0, newword
	addiu	$t1, $s1, 4
	ori	$t2, $zero, 4
3:	lbu	$t4, 0($t0)
	addiu	$t0, $t0, 1
	addiu	$t1, $t1, 1
	addiu	$t3, $t3, 1
	addiu	$t2, $t2, -1
	bne	$t2, $zero, 3b
	sb	$t4, -1($t1)
	jalr	$s1
	nop
	addiu	$s3, $s3, -1
	bne	$s3, $zero, 4b
	nop
	sw	$v0, 0x404($s0)
	sw	$t3, 0x40c($s0)
	/* Values a register holds across such a store: the arm that does
	 * the store by the generic path must join the other one with the
	 * registers that one has. */
	lui	$t0, 0x1111
	ori	$t0, $t0, 0x2222
	sw	$t0, 0x420($s0)
	lui	$t0, 0x3333
	ori	$t0, $t0, 0x4444
	sw	$t0, 0x424($s0)
	lui	$t0, 0x5555
	ori	$t0, $t0, 0x6666
	sw	$t0, 0x428($s0)
	lui	$t0, 0x7777
	ori	$t0, $t0, 0x8888
	sw	$t0, 0x42c($s0)
	or	$s4, $zero, $zero
	ori	$s3, $zero, 3000
6:	lw	$a0, 0x420($s0)
	lw	$a1, 0x424($s0)
	lw	$a2, 0x428($s0)
	lw	$a3, 0x42c($s0)
	addiu	$a0, $a0, 1
	addiu	$a1, $a1, 1
	addiu	$a2, $a2, 1
	addiu	$a3, $a3, 1
	la	$t0, newword
	addiu	$t1, $s1, 4
	ori	$t2, $zero, 4
5:	lbu	$t4, 0($t0)
	addiu	$t0, $t0, 1
	addiu	$t1, $t1, 1
	addiu	$t2, $t2, -1
	bne	$t2, $zero, 5b
	sb	$t4, -1($t1)
	lui	$t7, 0x8000
	lw	$t7, 0x420($t7)
	sw	$a0, 0x430($s0)
	sw	$a1, 0x434($s0)
	sw	$a2, 0x438($s0)
	sw	$t7, 0x43c($s0)
	lw	$t6, 0x420($s0)
	nop
	bne	$t7, $t6, 7f
	nop
	lw	$t6, 0x420($s0)
	nop
	addiu	$t6, $t6, 1
	bne	$a0, $t6, 7f
	nop
	lw	$t6, 0x424($s0)
	nop
	addiu	$t6, $t6, 1
	bne	$a1, $t6, 7f
	nop
	lw	$t6, 0x428($s0)
	nop
	addiu	$t6, $t6, 1
	beq	$a2, $t6, 8f
	nop
7:	addiu	$s4, $s4, 1
8:	jalr	$s1
	nop
	addiu	$s3, $s3, -1
	bne	$s3, $zero, 6b
	nop
	sw	$s4, 0x410($s0)
	ori	$t5, $zero, 1
	sw	$t5, 0x408($s0)
done:	b	done
	nop
routine:
	addiu	$v0, $zero, 1
	addiu	$v1, $zero, 2
	addu	$v0, $v0, $v1
	jr	$ra
	nop
newword:
	.word	0x24030005
