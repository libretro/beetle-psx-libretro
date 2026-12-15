/* Ridge Racer Revolution: the game played while the disc loads left out.
 *
 * Every step of the load draws a frame of that game and waits for the
 * frame's end; with the files in it goes on doing so until START is
 * down or the game has run its course, and then until the game has
 * played its end out. Each of those calls comes here instead: while the
 * core reads the image (PATCH_MANAGER_READ_PORT reads 1: a patch that
 * loads from it is on, and there is an image to read) the call does
 * nothing and takes no time, the load is told START is down when it
 * first asks, and that the game is over when it asks that, and the
 * screen is not turned on for the game's first frame. Where the
 * core does not read, each call is the game's own and the game is
 * played as ever.
 *
 * Built for the R3000; see build.sh. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	/* in place of a call of the frame */
	.globl rrr_skip_entry_frame
rrr_skip_entry_frame:
	j	frame
	nop
	/* in place of a call of the frame's end */
	.globl rrr_skip_entry_end
rrr_skip_entry_end:
	j	end
	nop
	/* in place of the load's first read of the pad once the files
	 * are in: v0 is the pad's word, with START down while the core
	 * reads */
	.globl rrr_skip_entry_pad
rrr_skip_entry_pad:
	j	pad
	nop
	/* in place of the load's read of the game's state as it waits
	 * for the end to be played out: v0 is the state, or the one it
	 * waits for while the core reads */
	.globl rrr_skip_entry_over
rrr_skip_entry_over:
	j	over
	nop

	/* in place of the game's start turning the screen on, with its
	 * first frame on it */
	.globl rrr_skip_entry_show
rrr_skip_entry_show:
	j	show
	nop

	.text

frame:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$t1, %hi(RRRA_GAL_FRAME)
	bnez	$t0, none
	addiu	$t1, $t1, %lo(RRRA_GAL_FRAME)
	jr	$t1
	nop

end:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$t1, %hi(RRRA_GAL_FRAME_END)
	bnez	$t0, none
	addiu	$t1, $t1, %lo(RRRA_GAL_FRAME_END)
	jr	$t1
	nop

none:
	jr	$ra
	nop

pad:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$v0, %hi(RRRA_GAL_PAD)
	lhu	$v0, %lo(RRRA_GAL_PAD)($v0)
	beqz	$t0, 1f
	nop
	ori	$v0, $v0, 0x800
1:	jr	$ra
	nop

over:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$v0, %hi(RRA_GAL_STATE)
	lw	$v0, %lo(RRA_GAL_STATE)($v0)
	beqz	$t0, 1f
	nop
	li	$v0, RRRA_GAL_OVER
1:	jr	$ra
	nop

show:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$t1, %hi(RRRA_SETDISPMASK)
	bnez	$t0, none
	addiu	$t1, $t1, %lo(RRRA_SETDISPMASK)
	jr	$t1
	nop
