/* The entry the routine's read is pointed at, in place of its call of
 * CdRead. The routine still runs in full: the game it plays while it
 * loads is drawn and stepped by it, and only the sectors come from the
 * core.
 *
 * CdRead(sectors, dest, mode) is called with the file the routine is
 * loading still in s1, holding the position the drive was just given.
 * Where the core will not bring the sectors in, the game's own CdRead
 * runs in its place, with the return address untouched so it returns
 * where it would have. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rr_fio_entry_read
rr_fio_entry_read:
	j	read
	nop
	/* in place of the routine's call of CdReadSync */
	.globl rr_fio_entry_sync
rr_fio_entry_sync:
	j	sync
	nop
	/* in place of the last loop's asking how long the game played
	 * while the disc loads has run */
	.globl rr_fio_entry_gal
rr_fio_entry_gal:
	j	rr_fio_gal
	nop
#ifdef RRA_GAL_WAIT_AFTER
	/* in place of the call that follows the last file, on a disc whose
	 * load has no last loop: that call, then rr_fio_wait, v0 the
	 * call's */
	.globl rr_fio_entry_wait
rr_fio_entry_wait:
	j	wait
	nop
#endif

	.text

read:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	jal	rr_fio_read
	move	$a2, $s1
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, done
	addiu	$sp, $sp, 32
	/* the core would not: the game's own read, which returns where
	 * this call would have */
	lui	$t0, %hi(RRA_CDREAD)
	addiu	$t0, $t0, %lo(RRA_CDREAD)
	jr	$t0
	li	$a2, 0x80

	/* in: CdRead's own answer for a read it started */
done:
	jr	$ra
	li	$v0, 1

	/* none to come after a read the core did; else the game's own
	 * CdReadSync, which returns where this call would have */
sync:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rr_fio_sync
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, synced
	addiu	$sp, $sp, 32
	lui	$t0, %hi(RRA_CDREADSYNC)
	addiu	$t0, $t0, %lo(RRA_CDREADSYNC)
	jr	$t0
	nop
synced:
	jr	$ra
	move	$v0, $zero

#ifdef RRA_GAL_WAIT_AFTER
wait:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	lui	$t0, %hi(RRA_GAL_WAIT_AFTER)
	addiu	$t0, $t0, %lo(RRA_GAL_WAIT_AFTER)
	jalr	$t0
	nop
	jal	rr_fio_wait
	sw	$v0, 20($sp)
	lw	$ra, 16($sp)
	lw	$v0, 20($sp)
	jr	$ra
	addiu	$sp, $sp, 32
#endif
