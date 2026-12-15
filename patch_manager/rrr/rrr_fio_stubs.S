/* The two entries the game's loading routines are pointed at, eight
 * bytes each in the order the core's table of writes has them
 * (gen_fio.py checks). Each is in place of its routine's first word.
 *
 * Where the core brings the file in, the routine is not run and its own
 * answer, the file's length, goes back; else the routine as ever, by the
 * word that was written over and the one after it. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rrr_fio_entry_one
rrr_fio_entry_one:
	j	one
	nop
	.globl rrr_fio_entry_two
rrr_fio_entry_two:
	j	two
	nop

	.text

one:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rrr_fio_load
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	bnez	$v0, done
	nop
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lui	$t0, %hi(RRRA_LOADFILE + 4)
	addiu	$t0, $t0, %lo(RRRA_LOADFILE + 4)
	addiu	$sp, $sp, 32
	jr	$t0
	addiu	$sp, $sp, RRR_LOADFILE_FRAME

two:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rrr_fio_load
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	bnez	$v0, done
	nop
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lui	$t0, %hi(RRRA_LOADFILE2 + 4)
	addiu	$t0, $t0, %lo(RRRA_LOADFILE2 + 4)
	addiu	$sp, $sp, 32
	jr	$t0
	addiu	$sp, $sp, RRR_LOADFILE_FRAME

	/* brought in: the length, as the routines give back */
done:
	addiu	$sp, $sp, 32
	jr	$ra
	nop
