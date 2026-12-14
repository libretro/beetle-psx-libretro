/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them (gen_xram.py checks).
 *
 * read: in place of the first word of the game's read (0x80033E34, a0
 * the position on the disc, a1 the length, a2 where it goes, a3 what to
 * call when it is there). Where the module the read brings is kept, the
 * read is left undone and 0 goes back as the read's own 0; else the read
 * as ever, by the word that was written over and the one after it.
 *
 * unpack: in place of the first word of the game's unpack (0x80015CA0,
 * a0 the file, a1 where it goes). Where what it would write is kept, it
 * is copied there and cleared after as the unpack does; else the unpack
 * as ever, and what it wrote is kept. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl ff_xram_entry_read
ff_xram_entry_read:
	j	xr_read
	nop
	.globl ff_xram_entry_unpack
ff_xram_entry_unpack:
	j	xr_unpack
	nop

	.text

/* the word after the one written over, in each. A PAL disc's kernel has
 * the two of them elsewhere (ff7/README.md 4.12) */
#ifdef FF_XRAM_PAL
#define READ_NEXT   0x80033E40
#define UNPACK_NEXT 0x80015CC0
#else
#define READ_NEXT   0x80033E38
#define UNPACK_NEXT 0x80015CA4
#endif
/* the words that were written over */
#define READ_FRAME   -0x20
#define UNPACK_FRAME -0x28

xr_read:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	sw	$a2, 28($sp)
	sw	$a3, 12($sp)
	jal	ff_xram_read
	move	$a3, $a3
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lw	$a2, 28($sp)
	lw	$a3, 12($sp)
	bnez	$v0, 1f
	nop
	/* the read as ever */
	lui	$t0, %hi(READ_NEXT)
	addiu	$t0, $t0, %lo(READ_NEXT)
	addiu	$sp, $sp, 32
	jr	$t0
	addiu	$sp, $sp, READ_FRAME
	/* kept: the read left undone, 0 as the read gives back */
1:	addiu	$sp, $sp, 32
	jr	$ra
	move	$v0, $zero

xr_unpack:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	ff_xram_serve
	sw	$a1, 24($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 2f
	nop
	/* the unpack as ever, by the word that was written over and the
	 * one after it, then the module it wrote kept */
	lui	$t0, %hi(UNPACK_NEXT)
	addiu	$t0, $t0, %lo(UNPACK_NEXT)
	jalr	$t0
	addiu	$sp, $sp, UNPACK_FRAME
	lw	$a1, 24($sp)
	lw	$a0, 20($sp)
	jal	ff_xram_keep
	nop
	lw	$a0, 20($sp)
	nop
	/* the unpack gives back the file it was given */
2:	move	$v0, $a0
	lw	$ra, 16($sp)
	addiu	$sp, $sp, 32
	jr	$ra
	nop
