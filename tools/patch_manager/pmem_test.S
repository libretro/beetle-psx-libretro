/* The Patch Manager test's BIOS program for patch memory (see
 * pmem_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL pmem_test.S -o p.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 p.o -o p.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text p.elf p.bin
 *
 * Words in RAM it leaves for the test:
 *   0x408 the count the routine in patch memory keeps there, copied
 *   0x40c 1 where a word written to patch memory reads back, 2 where not
 *   0x410 the routine's new increment, once the program has changed it
 *   0x414 the pixel at (0,0) after a GPU linked list in patch memory
 *   0x418 DICR after the DMAs (bit 15: bus error)
 *   0x41c the word the ordering-table DMA wrote at 0x8080300c
 *   0x420 1 once the loop runs
 *   0x424 nonzero where a byte, halfword or word written there read back
 *         different */
	.set noreorder
	.set noat
	.text
/* s0 patch memory (cached), s1 the same uncached, s2 RAM, s3 I/O */
start:
	lui	$s0, 0x8080
	lui	$s1, 0xa080
	lui	$s2, 0x8000
	lui	$s3, 0x1f80
/* a word written to patch memory reads back where it is there */
	lui	$t2, 0x1234
	ori	$t2, $t2, 0x5678
	sw	$t2, 0x1000($s1)
	lw	$t3, 0x1000($s1)
	ori	$t4, $zero, 2
	bne	$t3, $t2, probed
	nop
	ori	$t4, $zero, 1
probed:	sw	$t4, 0x40c($s2)
/* the routine into patch memory, the caller into RAM at 0x80001000 */
	bal	here
	nop
here:	or	$s4, $ra, $zero
	addiu	$a0, $s4, routine - here
	or	$a1, $s1, $zero
	jal	copy
	ori	$a2, $zero, (routine_end - routine) / 4
	addiu	$a0, $s4, caller - here
	lui	$a1, 0x8000
	ori	$a1, $a1, 0x1000
	jal	copy
	ori	$a2, $zero, (caller_end - caller) / 4
/* a GPU linked list at 0x80802000: one node, a 16x16 green fill at 0,0 */
	lui	$t0, 0x03ff
	ori	$t0, $t0, 0xffff
	sw	$t0, 0x2000($s1)
	lui	$t0, 0x0200
	ori	$t0, $t0, 0xff00
	sw	$t0, 0x2004($s1)
	sw	$zero, 0x2008($s1)
	lui	$t0, 0x0010
	ori	$t0, $t0, 0x0010
	sw	$t0, 0x200c($s1)
/* DPCR: channels 2 and 6 on */
	lui	$t0, 0x0f65
	ori	$t0, $t0, 0x4b21
	sw	$t0, 0x10f0($s3)
/* GP1(4): DMA to GP0 */
	lui	$t0, 0x0400
	ori	$t0, $t0, 2
	sw	$t0, 0x1814($s3)
/* channel 2 linked list from 0x00802000 */
	lui	$t0, 0x0080
	ori	$t0, $t0, 0x2000
	sw	$t0, 0x10a0($s3)
	sw	$zero, 0x10a4($s3)
	lui	$t0, 0x0100
	ori	$t0, $t0, 0x0401
	sw	$t0, 0x10a8($s3)
dma2:	lw	$t0, 0x10a8($s3)
	nop
	srl	$t0, $t0, 24
	andi	$t0, $t0, 1
	bnez	$t0, dma2
	nop
/* the pixel at (0,0), read back through GPUREAD */
	lui	$t0, 0x0400
	sw	$t0, 0x1814($s3)
	lui	$t0, 0xc000
	sw	$t0, 0x1810($s3)
	sw	$zero, 0x1810($s3)
	lui	$t0, 0x0001
	ori	$t0, $t0, 0x0001
	sw	$t0, 0x1810($s3)
	lw	$t0, 0x1810($s3)
	nop
	andi	$t0, $t0, 0xffff
	sw	$t0, 0x414($s2)
/* channel 6: an ordering table of 4 ending at 0x0080300c */
	lui	$t0, 0x0080
	ori	$t0, $t0, 0x300c
	sw	$t0, 0x10e0($s3)
	ori	$t0, $zero, 4
	sw	$t0, 0x10e4($s3)
	lui	$t0, 0x1100
	ori	$t0, $t0, 0x0002
	sw	$t0, 0x10e8($s3)
dma6:	lw	$t0, 0x10e8($s3)
	nop
	srl	$t0, $t0, 24
	andi	$t0, $t0, 1
	bnez	$t0, dma6
	nop
	lw	$t0, 0x300c($s1)
	nop
	sw	$t0, 0x41c($s2)
	lw	$t0, 0x10f4($s3)
	nop
	sw	$t0, 0x418($s2)
/* without patch memory: count the turns of an empty loop */
	lw	$t4, 0x40c($s2)
	ori	$t0, $zero, 1
	beq	$t4, $t0, run
	nop
spin:	lw	$t0, 0x400($s2)
	nop
	addiu	$t0, $t0, 1
	b	spin
	sw	$t0, 0x400($s2)
run:	ori	$t0, $zero, 1
	sw	$t0, 0x420($s2)
	lui	$t0, 0x8000
	ori	$t0, $t0, 0x1000
	jr	$t0
	nop

/* copy a2 words from a0 to a1 */
copy:	lw	$t0, 0($a0)
	addiu	$a0, $a0, 4
	addiu	$a2, $a2, -1
	sw	$t0, 0($a1)
	bnez	$a2, copy
	addiu	$a1, $a1, 4
	jr	$ra
	nop

/* at 0x80800000: count in patch memory, the count to RAM 0x408 */
routine:
	lui	$a0, 0x8080
	lw	$v0, 0x100($a0)
	nop
	addiu	$v0, $v0, 1
	sw	$v0, 0x100($a0)
	lui	$a1, 0x8000
/* bytes, halfwords and a negative offset there read back what was
 * written: any difference ORed into RAM 0x424 */
	sb	$v0, 0x104($a0)
	sh	$v0, 0x106($a0)
	addiu	$a2, $a0, 0x110
	sw	$v0, -8($a2)
	lbu	$t0, 0x104($a0)
	lhu	$t1, 0x106($a0)
	lw	$t2, -8($a2)
	andi	$t3, $v0, 0xff
	xor	$t0, $t0, $t3
	andi	$t3, $v0, 0xffff
	xor	$t1, $t1, $t3
	xor	$t2, $t2, $v0
	or	$t0, $t0, $t1
	or	$t0, $t0, $t2
	lw	$t1, 0x424($a1)
	nop
	or	$t0, $t0, $t1
	sw	$t0, 0x424($a1)
	jr	$ra
	sw	$v0, 0x408($a1)
routine_end:

/* at 0x80001000: the game's side. jal into patch memory until the count
 * there reaches 1000, then the routine's increment changed to 0x100 from
 * here, and the routine called uncached from then */
caller:
	.word	0x0c200000	/* jal 0x80800000 */
	nop
	lw	$t0, 0x100($s0)
	ori	$t1, $zero, 1000
	bne	$t0, $t1, caller
	nop
	lui	$t2, 0x2442
	ori	$t2, $t2, 0x0100
	sw	$t2, 12($s1)
	sw	$t2, 0x410($s2)
again:	jalr	$s1
	nop
	b	again
	nop
caller_end:
