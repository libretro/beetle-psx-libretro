/* The entry the game's loading routine is pointed at, in place of its
 * first word. Where the core brings the file in, the routine is not run
 * and its own answer, the file's length, goes back; else the routine as
 * ever, by the word that was written over and the one after it. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rr_fio_entry
rr_fio_entry:
	j	load
	nop

	.text

load:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rr_fio_load
	sw	$a1, 24($sp)
	lw	$a0, 20($sp)
	lw	$ra, 16($sp)
	bnez	$v0, 1f
	nop
	/* the game's own loading, by the word written over and the one
	 * after it */
	lw	$a1, 24($sp)
	lui	$t0, %hi(RRA_LOADFILE + 4)
	addiu	$t0, $t0, %lo(RRA_LOADFILE + 4)
	addiu	$sp, $sp, 32
	jr	$t0
	addiu	$sp, $sp, RR_LOADFILE_FRAME
	/* brought in: the length the routine gives back */
1:	lw	$v0, 4($a0)
	addiu	$sp, $sp, 32
	jr	$ra
	nop
