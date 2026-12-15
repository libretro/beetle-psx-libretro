/* Ridge Racer: the game played while the disc loads left out.
 *
 * Every step of the load draws a frame of that game and waits for the
 * frame's end, and those waits are all the time the load takes once the
 * files come from the disc image at once. Each of those calls comes
 * here instead: while the core reads the image (PATCH_MANAGER_READ_PORT
 * reads 1: a patch that loads from it is on, and there is an image to
 * read) the call does nothing and takes no time, and the loop the load
 * ends in, which goes on until START is down, is told that it is. Where
 * the core does not read, each call is the game's own and the game is
 * played as ever.
 *
 * Built for the R3000; see build.sh. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	/* in place of a call of the frame */
	.globl rr_skip_entry_frame
rr_skip_entry_frame:
	j	frame
	nop
	/* in place of a call of the frame's end */
	.globl rr_skip_entry_end
rr_skip_entry_end:
	j	end
	nop
	/* in place of the last loop's read of the pad: v0 is the pad's
	 * word, with START down while the core reads */
	.globl rr_skip_entry_pad
rr_skip_entry_pad:
	j	pad
	nop

	.text

frame:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$t1, %hi(RRA_GAL_FRAME)
	bnez	$t0, none
	addiu	$t1, $t1, %lo(RRA_GAL_FRAME)
	jr	$t1
	nop

end:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$t1, %hi(RRA_GAL_FRAME_END)
	bnez	$t0, none
	addiu	$t1, $t1, %lo(RRA_GAL_FRAME_END)
	jr	$t1
	nop

none:
	jr	$ra
	nop

pad:
	lui	$t0, 0x1f80
	lw	$t0, 0x2078($t0)
	lui	$v0, %hi(RRA_GAL_PAD)
	lhu	$v0, %lo(RRA_GAL_PAD)($v0)
	beqz	$t0, 1f
	nop
	ori	$v0, $v0, 0x800
1:	jr	$ra
	nop
