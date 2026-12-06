/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl wo_entry_vsync
wo_entry_vsync:
	j	wo_vsync
	nop
	.globl wo_entry_flipwait
wo_entry_flipwait:
	j	wo_flipwait
	nop
	.globl wo_entry_skip
wo_entry_skip:
	j	wo_skip
	nop
/* the race loop's flip: its live registers kept for the redraws */
	.globl wo_entry_flip
wo_entry_flip:
	j	wo_flip_regs
	nop
	.globl wo_entry_hudlogic
wo_entry_hudlogic:
	j	wo_hudlogic
	nop
	.globl wo_entry_hud
wo_entry_hud:
	j	wo_hud
	nop
	.globl wo_entry_setpos
wo_entry_setpos:
	j	wo_setpos
	nop
	.globl wo_entry_track_in
wo_entry_track_in:
	j	wo_track_in
	nop
	.globl wo_entry_track_out
wo_entry_track_out:
	j	wo_track_out
	nop
	.globl wo_entry_objects
wo_entry_objects:
	j	wo_objects
	nop
	.globl wo_entry_mat
wo_entry_mat:
	j	wo_mat
	nop

	.text
/* The drawing's calls that turn the view by an object's matrix in the
 * world (0x8001eadc), some of them from hand-written code that keeps
 * values in registers across the call: only what 0x8001eadc itself
 * changes for an object without a parent (v0, a0, t0-t4) may change.
 * For the camera's parent during a picture between two ticks, its
 * matrix between them, as the camera's own is; else 0x8001eadc.
 * Offsets in struct wo_fps: redraw 0x0c, parent 0x438, at_p 0x480,
 * p_ok 0x4a0 (checked in wo_fps.c). */
wo_mat:
	lui	$v0, %hi(wo + 0x0c)
	lw	$v0, %lo(wo + 0x0c)($v0)
	nop
	beq	$v0, $zero, 1f
	lui	$v0, %hi(wo + 0x4a0)
	lw	$v0, %lo(wo + 0x4a0)($v0)
	nop
	beq	$v0, $zero, 1f
	lui	$v0, %hi(wo + 0x438)
	lw	$v0, %lo(wo + 0x438)($v0)
	nop
	bne	$v0, $a0, 1f
	nop
	addiu	$sp, $sp, -0x18
	sw	$ra, 0x14($sp)
	lui	$a0, %hi(wo + 0x480)
	jal	0x800655f0
	addiu	$a0, $a0, %lo(wo + 0x480)
	lui	$a0, %hi(wo + 0x480)
	jal	0x80065560
	addiu	$a0, $a0, %lo(wo + 0x480)
	lw	$ra, 0x14($sp)
	nop
	jr	$ra
	addiu	$sp, $sp, 0x18
1:	j	0x8001eadc
	nop

wo_flip_regs:
	lui	$t0, %hi(wo)
	addiu	$t0, $t0, %lo(wo)
	sw	$s2, 28($t0)
	sw	$s3, 32($t0)
	sw	$s5, 36($t0)
	sw	$s7, 40($t0)
	sw	$fp, 44($t0)
	j	wo_flip
	sw	$sp, 48($t0)
