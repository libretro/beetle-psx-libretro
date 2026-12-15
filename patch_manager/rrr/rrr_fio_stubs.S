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
/* Built a second time for the boot file (RRR_FIO_BOOT), whose one
 * routine loads the game's executable with the same two calls, its
 * CdlFILE at the same place on its stack: that build has the boot
 * file's CdRead and CdReadSync, and no screen. */
#ifdef RRR_FIO_BOOT
#define FIO_CDREAD     RRRA_BOOT_CDREAD
#define FIO_CDREADSYNC RRRA_BOOT_CDREADSYNC
#else
#define FIO_CDREAD     RRRA_CDREAD
#define FIO_CDREADSYNC RRRA_CDREADSYNC
#endif
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rrr_fio_entry_read
rrr_fio_entry_read:
	j	read
	nop
	/* in place of the routine's call of CdReadSync */
	.globl rrr_fio_entry_sync
rrr_fio_entry_sync:
	j	sync
	nop
#ifndef RRR_FIO_BOOT
	/* in place of the drawing of the screen before a race */
	.globl rrr_fio_entry_screen
rrr_fio_entry_screen:
	j	screen
	nop
	/* in place of the start-up's call of _bu_init */
	.globl rrr_fio_entry_card_start
rrr_fio_entry_card_start:
	j	card_start
	nop
	/* in place of a card routine's call of its first step */
	.globl rrr_fio_entry_card_use
rrr_fio_entry_card_use:
	j	card_use
	nop
#endif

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
	lui	$t0, %hi(FIO_CDREAD)
	addiu	$t0, $t0, %lo(FIO_CDREAD)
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
	jal	rrr_fio_sync
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, synced
	addiu	$sp, $sp, 32
	lui	$t0, %hi(FIO_CDREADSYNC)
	addiu	$t0, $t0, %lo(FIO_CDREADSYNC)
	jr	$t0
	nop
synced:
	jr	$ra
	move	$v0, $zero

#ifndef RRR_FIO_BOOT
	/* the race loaded at once where the core reads; else the game's
	 * own drawing of the screen, which returns where this call would
	 * have */
screen:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	jal	rrr_fio_screen
	nop
	lw	$ra, 16($sp)
	bnez	$v0, loaded
	addiu	$sp, $sp, 24
	lui	$t0, %hi(RRRA_LOADING_DRAW)
	addiu	$t0, $t0, %lo(RRRA_LOADING_DRAW)
	jr	$t0
	nop
loaded:
	jr	$ra
	nop

	/* kept for later where the core reads; else the BIOS's own, which
	 * returns where this call would have */
card_start:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	jal	rrr_fio_card_start
	nop
	lw	$ra, 16($sp)
	bnez	$v0, kept
	addiu	$sp, $sp, 24
	lui	$t0, %hi(RRRA_BU_INIT)
	addiu	$t0, $t0, %lo(RRRA_BU_INIT)
	jr	$t0
	nop
kept:
	jr	$ra
	nop

	/* the call kept above, made now, once; then the routine's own
	 * first step, which returns where this call would have */
card_use:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	rrr_fio_card_use
	sw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$t0, %hi(RRRA_BU_INIT)
	addiu	$t0, $t0, %lo(RRRA_BU_INIT)
	jalr	$t0
	nop
1:	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lui	$t0, %hi(RRRA_CARD_BEGIN)
	addiu	$t0, $t0, %lo(RRRA_CARD_BEGIN)
	jr	$t0
	addiu	$sp, $sp, 32
#endif
