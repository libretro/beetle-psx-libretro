/* The Patch Manager test's BIOS program for free GPU and DMA work (see
 * gpu_free_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL gpu_free_test.S -o g.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 g.o -o g.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text g.elf g.bin
 *
 * Waits for the word at 0x400, copies a routine (0x408: 0 the empty one,
 * 1 the one that draws) to the address at 0x40c, then times with root
 * counter 2 at the system clock the game's own work: a linked-list DMA of
 * the packet at 0x600 (a 320x240 fill) and, while it is going, a call of
 * the routine, in a free section when 0x404 is 1 (the routine where no
 * time passes otherwise) or in a free range (the patch's code). Then:
 *   0x500 the cycles to the DMA's end, 0x504 to the GPU's idle,
 *   0x508 DICR, 0x50c I_STAT, 0x510 the cycles to the next vertical
 *   blank's interrupt flag, 0x514 the pixel at (0,0), 0x518 at (0,256),
 *   0x51c at (64,256); 0x418 = 1.
 * The drawing routine fills (0,256) 64x16 through GP0, sends the packet
 * at 0x680 (a fill of (64,256)) by linked-list DMA, clears a 16-entry
 * ordering table at 0x700 by DMA, waits for the GPU as DrawSync does
 * (writing the idle port after each check that finds it busy, as a
 * patch's waits do), and acknowledges every DMA interrupt in DICR. */
	.set noreorder
	.set noat
	.text
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	lui	$sp, 0x801f
	/* DPCR: the GPU's channel and the ordering table's on; DICR: the
	 * GPU channel's interrupt on */
	lui	$v0, 0x0800
	ori	$v0, $v0, 0x0800
	sw	$v0, 0x10f0($t0)
	lui	$v0, 0x0084
	sw	$v0, 0x10f4($t0)
	/* DMA to the GPU */
	lui	$v0, 0x0400
	ori	$v0, $v0, 2
	sw	$v0, 0x1814($t0)
	sw	$zero, 0x1124($t0)
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	/* the routine: 64 words from the chosen one to *0x40c */
	lw	$v0, 0x408($t2)
	lw	$t1, 0x40c($t2)
	sll	$v0, $v0, 8
	la	$t3, empty
	addu	$t3, $t3, $v0
	ori	$t4, $zero, 64
	move	$t5, $t1
copy:	lw	$v0, 0($t3)
	addiu	$t3, $t3, 4
	sw	$v0, 0($t5)
	addiu	$t4, $t4, -1
	bnez	$t4, copy
	addiu	$t5, $t5, 4
	/* the section's word: 1 to open one, 0 (nothing) for the range */
	lw	$t6, 0x404($t2)
	/* acknowledge the interrupt flags */
	sw	$zero, 0x1070($t0)
	/* timed: the game's DMA, the call, the waits */
	lw	$s0, 0x1120($t0)
	ori	$v0, $zero, 0x600
	sw	$v0, 0x10a0($t0)
	sw	$zero, 0x10a4($t0)
	lui	$v0, 0x0100
	ori	$v0, $v0, 0x0401
	sw	$v0, 0x10a8($t0)
	sw	$t6, 0x2068($t0)
	jalr	$t1
	nop
	sw	$zero, 0x2068($t0)
pdma:	lw	$v0, 0x10a8($t0)
	nop
	srl	$v0, $v0, 24
	andi	$v0, $v0, 1
	bnez	$v0, pdma
	nop
	lw	$s1, 0x1120($t0)
pgpu:	lw	$v0, 0x1814($t0)
	nop
	srl	$v0, $v0, 26
	andi	$v0, $v0, 1
	beqz	$v0, pgpu
	nop
	lw	$s2, 0x1120($t0)
	lw	$v0, 0x10f4($t0)
	nop
	sw	$v0, 0x508($t2)
	lw	$v0, 0x1070($t0)
	nop
	sw	$v0, 0x50c($t2)
pvbl:	lw	$v0, 0x1070($t0)
	nop
	andi	$v0, $v0, 1
	beqz	$v0, pvbl
	nop
	lw	$s3, 0x1120($t0)
	subu	$s1, $s1, $s0
	sw	$s1, 0x500($t2)
	subu	$s2, $s2, $s0
	sw	$s2, 0x504($t2)
	subu	$s3, $s3, $s0
	sw	$s3, 0x510($t2)
	/* the pixels, read back with GP0(C0h) */
	move	$a0, $zero
	jal	pixel
	ori	$a1, $zero, 0x514
	lui	$a0, 0x0100
	jal	pixel
	ori	$a1, $zero, 0x518
	lui	$a0, 0x0100
	ori	$a0, $a0, 64
	jal	pixel
	ori	$a1, $zero, 0x51c
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop

/* the pixel at a0 (x | y << 16) into the word at a1 */
pixel:	lui	$v0, 0xc000
	sw	$v0, 0x1810($t0)
	sw	$a0, 0x1810($t0)
	lui	$v0, 1
	ori	$v0, $v0, 1
	sw	$v0, 0x1810($t0)
	lw	$v0, 0x1810($t0)
	or	$a1, $a1, $t2
	jr	$ra
	sw	$v0, 0($a1)

/* the routines, 64 words each (draw is empty + 256), run from where they
 * are copied to */
empty:	jr	$ra
	nop
	.space	256 - (. - empty)
draw:	lui	$a0, 0x1f80
	lui	$v0, 0x0200
	ori	$v0, $v0, 0x00f8
	sw	$v0, 0x1810($a0)
	lui	$v0, 0x0100
	sw	$v0, 0x1810($a0)
	lui	$v0, 0x0010
	ori	$v0, $v0, 0x0040
	sw	$v0, 0x1810($a0)
	/* the packet at 0x680 by linked list */
	ori	$v0, $zero, 0x680
	sw	$v0, 0x10a0($a0)
	sw	$zero, 0x10a4($a0)
	lui	$v0, 0x0100
	ori	$v0, $v0, 0x0401
	sw	$v0, 0x10a8($a0)
d1:	lw	$v0, 0x10a8($a0)
	nop
	srl	$v0, $v0, 24
	andi	$v0, $v0, 1
	beqz	$v0, 1f
	nop
	b	d1
	sw	$zero, 0x2060($a0)
1:
	/* the ordering table at 0x700..0x73c */
	ori	$v0, $zero, 0x73c
	sw	$v0, 0x10e0($a0)
	ori	$v0, $zero, 16
	sw	$v0, 0x10e4($a0)
	lui	$v0, 0x1100
	ori	$v0, $v0, 2
	sw	$v0, 0x10e8($a0)
d2:	lw	$v0, 0x10e8($a0)
	nop
	srl	$v0, $v0, 24
	andi	$v0, $v0, 1
	beqz	$v0, 1f
	nop
	b	d2
	sw	$zero, 0x2060($a0)
1:
	/* DrawSync */
d3:	lw	$v0, 0x1814($a0)
	nop
	srl	$v0, $v0, 26
	andi	$v0, $v0, 1
	bnez	$v0, 1f
	nop
	b	d3
	sw	$zero, 0x2060($a0)
1:
	/* every DMA interrupt flag acknowledged, the master enable off */
	lui	$v0, 0x7f00
	sw	$v0, 0x10f4($a0)
	jr	$ra
	nop
	.space	256 - (. - draw)
end:
