/* Entry points the game's code is pointed at, in the order the core's
 * table of writes has them (gen_gfx.py checks it). The course's routine
 * runs on a stack in the scratchpad (0x800440cc keeps the game's at
 * 0x1f8003fc and 0x800440e8 puts it back); the patch's code runs on the
 * game's */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

/* the call of the routine that makes the list (0x80042f7c), its two
 * depths in a0 and a1: on the game's stack, below where it stood (above
 * the four words a called routine may keep its arguments in), and back
 * to the scratchpad's */
	.globl rrr_gfx_entry_cells
rrr_gfx_entry_cells:
	lui	$t0, 0x1f80
	move	$t1, $sp
	lw	$sp, 0x3fc($t0)
	nop
	addiu	$sp, $sp, -0x18
	sw	$t1, 0x10($sp)
	sw	$ra, 0x14($sp)
	jal	rrr_gfx_cells
	nop
	lw	$ra, 0x14($sp)
	lw	$sp, 0x10($sp)
	jr	$ra
	nop

/* the call of 0x800440e8: the game's stack back, as it does, then the
 * rest, which returns to the course's routine. (A load's value is there
 * an instruction after the next) */
	.globl rrr_gfx_entry_more
rrr_gfx_entry_more:
	lui	$t0, 0x1f80
	lw	$sp, 0x3fc($t0)
	j	rrr_gfx_more
	nop
