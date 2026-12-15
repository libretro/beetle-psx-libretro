/* Fast I/O for a game that calls CdRead from many places, each with the
 * file in a place of its own (RR60, the bonus disc's Turbo Mode): rr_fio.c
 * as rr_fio_stubs.S uses it, with an entry for every call. Each call of
 * CdRead is pointed at its own entry, which gives rr_fio_read the
 * position the call's routine has just given CdControl(CdlSetloc), from
 * its stack or a register (RRA_FIO_SITES); every call of CdReadSync after
 * one is pointed at the one entry that answers it, once, after a read the
 * core did. Where the core will not read, the game's own CdRead and
 * CdReadSync run in their place and return where the calls would have.
 *
 * Built for the R3000; see build.sh. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	/* in place of every call of CdReadSync */
	.globl rr_fio_entry_sync
rr_fio_entry_sync:
	j	sync
	nop

	/* one entry for each call of CdRead, eight bytes each, in the order
	 * of RRA_FIO_SITES: the position into a2, before the stack moves */
	.macro SITE_SP off
	j	read
	addiu	$a2, $sp, \off
	.endm
	.macro SITE_REG reg
	j	read
	move	$a2, \reg
	.endm
	.globl rr_fio_entry_sites
rr_fio_entry_sites:
	RRA_FIO_SITES

	.text

read:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rr_fio_read
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, done
	addiu	$sp, $sp, 32
	/* the core would not: the game's own read */
	lui	$t0, %hi(RRA_CDREAD)
	addiu	$t0, $t0, %lo(RRA_CDREAD)
	jr	$t0
	li	$a2, 0x80

	/* in: CdRead's own answer for a read it started */
done:
	jr	$ra
	li	$v0, 1

	/* none to come after a read the core did; else the game's own
	 * CdReadSync */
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
