/* The entry the two routines' reads are pointed at, in place of their
 * call of CdRead. Each routine still runs in full: what it draws and
 * waits for, the position it sets and the wait that follows are all its
 * own, and only the sectors come from the core.
 *
 * CdRead(sectors, dest, mode) is called with the routine's own stack in
 * place, so the CdlFILE it built is at 0x10 of that stack and holds the
 * position the drive was just given. Where the core will not bring the
 * sectors in, the game's own CdRead runs in its place, with the return
 * address untouched so it returns where it would have. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rrr_fio_entry_read
rrr_fio_entry_read:
	j	read
	nop

	.text

read:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	/* the routine's CdlFILE: its stack is 32 above ours, the file
	 * 0x10 into it */
	jal	rrr_fio_read
	addiu	$a2, $sp, 48
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, done
	addiu	$sp, $sp, 32
	/* the core would not: the game's own read, which returns where
	 * this call would have */
	lui	$t0, %hi(RRRA_CDREAD)
	addiu	$t0, $t0, %lo(RRRA_CDREAD)
	jr	$t0
	li	$a2, 0x80

	/* in: CdRead's own answer for a read it started */
done:
	jr	$ra
	li	$v0, 1
