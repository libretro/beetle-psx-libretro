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

/* ---- Added after the second version (wo_gate, wo_keywait), whose words
 * stay where they are too. ---- */

/* The frame's wait, after every picture: the camera's parent's matrix
 * between two ticks (at_p) is not to be used until a picture between the
 * next two has made it anew. Where the view jumps (a cut of the demo's
 * or the intro's camera), the pictures between are left the game's own
 * view; at_p was the tick before's, and turned the new view by the old.
 * Offset in struct wo_fps: p_ok 0x4a0. */
	.globl wo_flipwait2
wo_flipwait2:
	lui	$at, %hi(wo + 0x4a0)
	j	wo_flipwait
	sw	$zero, %lo(wo + 0x4a0)($at)

/* The view's matrix and place in the world (0x8001e95c makes them from
 * its parent's and its own place there) are what the ships are drawn by,
 * and its place is some 80000 from the world's middle: brought between
 * two ticks each by itself, a unit of the matrix out is twenty of the
 * place, and the ships shake against the course. Here, before wo_mat, the
 * parent's matrix between the ticks (at_p) goes where the game reads it,
 * and the view's flag (+0x40) is set: the game makes the view's own anew
 * from it. The flip puts the view's back after each picture; the tick's
 * last picture leaves the parent's as the tick had it.
 * A view whose parent is not the tick before's (a cut) is the tick's in
 * every picture: its matrix and place in the world and its place, as the
 * tick left them, so that no picture has the old view's half and the new
 * one's other half (a jump of the place is left alone already, and the
 * parent's matrix is then not used: wo_flipwait2).
 * Registers as wo_mat: v0, a0, t0-t4 only. Offsets in struct wo_fps:
 * redraw 0x0c, regs[5] 0x30, cur[8] 0x1d4, world 0x22c, parent 0x438,
 * prev_parent 0x43c, at_p 0x480, p_ok 0x4a0 (checked in wo_fps.c). */
	.globl wo_mat2
wo_mat2:
	lui	$v0, %hi(wo)
	addiu	$v0, $v0, %lo(wo)
	lw	$t0, 0x0c($v0)
	lw	$t1, 0x438($v0)
	beq	$t0, $zero, 9f
	lw	$t2, 0x43c($v0)
	nop
	beq	$t1, $t2, 2f
	lw	$t0, 0x30($v0)
	/* a cut: the view as the tick left it */
	nop
	lw	$t0, 0x280($t0)
	addiu	$t1, $v0, 0x22c
	addiu	$t2, $t0, 0x20
	ori	$t3, $zero, 9
1:	lw	$t4, 0($t1)
	addiu	$t1, $t1, 4
	addiu	$t3, $t3, -1
	sw	$t4, 0($t2)
	bne	$t3, $zero, 1b
	addiu	$t2, $t2, 4
	lw	$t4, 0x1d4($v0)
	lw	$t1, 0x1d8($v0)
	lw	$t3, 0x1dc($v0)
	sw	$t4, 0x14($t0)
	sw	$t1, 0x18($t0)
	j	9f
	sw	$t3, 0x1c($t0)
2:	lw	$t1, 0x4a0($v0)
	lw	$t2, 0x438($v0)
	beq	$t1, $zero, 9f
	nop
	bne	$t2, $a0, 9f
	nop
	lw	$t0, 0x44($a0)
	move	$t1, $a0
	beq	$t0, $zero, 1f
	nop
	addiu	$t1, $a0, 0x20
1:	lw	$t0, 0x480($v0)
	lw	$t2, 0x484($v0)
	sw	$t0, 0($t1)
	sw	$t2, 4($t1)
	lw	$t0, 0x488($v0)
	lw	$t2, 0x48c($v0)
	sw	$t0, 8($t1)
	sw	$t2, 12($t1)
	lh	$t0, 0x490($v0)
	lw	$t2, 0x494($v0)
	sh	$t0, 16($t1)
	sw	$t2, 20($t1)
	lw	$t0, 0x498($v0)
	lw	$t2, 0x49c($v0)
	sw	$t0, 24($t1)
	sw	$t2, 28($t1)
	lw	$t0, 0x30($v0)
	ori	$t2, $zero, 1
	lw	$t0, 0x280($t0)
	nop
	sh	$t2, 0x40($t0)
9:	j	wo_mat
	nop

/* ---- Added after the third version ---- */

/* The race loop's flip: the weapons' and particles' slots (wo_preflip),
 * then the first version's flip with the loop's registers as they are */
	.globl wo_flip2
wo_flip2:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	jal	wo_preflip
	nop
	lw	$ra, 16($sp)
	j	wo_entry_flip
	addiu	$sp, $sp, 24

/* ClearOTag's return (0x80068108): in a picture between two ticks (wo_draw
 * clears its ordering table first), the picture's beginning told to the
 * core and the weapons and particles drawn into it first, as the game's logic drew them before its drawing. Its result
 * (v0) is kept. Offset in struct wo_fps: redraw 0x0c. */
	.globl wo_clrot
wo_clrot:
	lui	$at, %hi(wo + 0x0c)
	lw	$at, %lo(wo + 0x0c)($at)
	nop
	bne	$at, $zero, 1f
	nop
	jr	$ra
	nop
1:	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	jal	wo_picture
	sw	$v0, 20($sp)
	lw	$ra, 16($sp)
	lw	$v0, 20($sp)
	jr	$ra
	addiu	$sp, $sp, 24

/* The library's wait for the GPU and its queue of drawing (DrawSync and
 * what is queued behind another) looks at the count of vertical blanks
 * each turn, VSync(-1) at 0x8006a2d4, for when to give up. Nothing it waits
 * for comes before the console's next event: the core lets the time to it
 * pass (PATCH_MANAGER_IDLE_PORT of patch_manager.h), a turn an event. The
 * count is wo_vsync's: half the vertical blanks' for each of wo.n, all of
 * them below 2. Offset in struct wo_fps: n 0. */
	.globl wo_gpuwait
wo_gpuwait:
	lui	$at, 0x1f80
	sw	$zero, 0x2060($at)
	lui	$v1, %hi(wo)
	lw	$v1, %lo(wo)($v1)
	lui	$v0, 0x8008
	lw	$v0, -0x2fb4($v0)
	sltiu	$at, $v1, 2
	bne	$at, $zero, 1f
	sll	$a0, $v0, 1
	divu	$zero, $a0, $v1
	mflo	$v0
1:	jr	$ra
	nop
