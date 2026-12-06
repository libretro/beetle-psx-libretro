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

/* ---- Added after the first version; that version's words above stay as
 * they are, where they are (a savestate is taken with the processor in
 * them), and these follow them in memory. ---- */
	.section .ext,"ax",@progbits

/* The race's end is in the routine that draws the HUD (0x80035380): at
 * 0x80036724 it sees the player's third lap done and the ship's flag
 * 0x40, gives the race's points, steps the championship to its next
 * track and hands the ship to the computer. A picture between two ticks
 * calls that routine again with what the tick's own call read, so the
 * race ended once more for each: the next track was the one after next,
 * or the last. From 0x80036728 (a nop), the game's own test in the delay
 * slot (v0 = lap < 4): a redraw has no race to end. */
	.globl wo_gate
wo_gate:
	lui	$at, %hi(wo + 0x0c)
	lw	$at, %lo(wo + 0x0c)($at)
	nop
	beq	$at, $zero, 1f
	nop
	ori	$v0, $zero, 1
1:	jr	$ra
	nop

/* The game's sound code keys voices on and off one at a time, a write to
 * the SPU's key register each (0x80070018/0x80070038), and the SPU takes
 * the register as it stands once a sample: the game's own code between
 * two writes takes about a sample's time on the console's processor, and
 * with the processor run faster, as this patch has it, several writes
 * fall in one sample and all but the last are lost. Leaving a race keys
 * fifteen voices off in a row (0x8003e098): the ones lost went on
 * sounding through the results and the next loading. After each such
 * write, from the j that ends it (its delay slot, v0 = 0, here too): two
 * steps of the counter of display lines, 64 to 128 microseconds, a
 * sample being 23. Should that counter not be running, so many turns
 * and no more. */
	.globl wo_keywait
wo_keywait:
	lui	$t0, 0x1f80
	lhu	$t1, 0x1110($t0)
	ori	$t3, $zero, 2
	ori	$t4, $zero, 0x4000
1:	lhu	$t2, 0x1110($t0)
	addiu	$t4, $t4, -1
	beq	$t2, $t1, 2f
	nop
	addiu	$t3, $t3, -1
	beq	$t3, $zero, 3f
	move	$t1, $t2
2:	bne	$t4, $zero, 1b
	nop
3:	j	0x8007028c
	move	$v0, $zero
