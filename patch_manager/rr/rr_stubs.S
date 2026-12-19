/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them, and the call into the
 * handler's drawing of a paused race from the track on, which is the
 * handler's tail and returns through the handler's own frame. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rr_entry_vsync
rr_entry_vsync:
	j	rr_vsync
	nop
	.globl rr_entry_wait
rr_entry_wait:
	j	rr_wait
	nop
	.globl rr_entry_pad
rr_entry_pad:
	j	rr_pad
	nop
	.globl rr_entry_cd
rr_entry_cd:
	j	rr_cd
	nop
	.globl rr_entry_sound
rr_entry_sound:
	j	rr_sound
	nop
	.globl rr_entry_dispatch
rr_entry_dispatch:
	j	rr_dispatch
	move	$a0, $v0
/* The handler's calls of the routines that make the course's primitives
 * (0x800340cc, 0x800344e8: the next free primitive in, and out) and the
 * scenery's (0x80036778, 0x800158e8) */
	.globl rr_entry_track1
rr_entry_track1:
	j	rr_skip_prim
	ori	$t8, $zero, RRA_TRACK1_FN & 0xffff
	.globl rr_entry_track2
rr_entry_track2:
	j	rr_skip_prim
	ori	$t8, $zero, RRA_TRACK2_FN & 0xffff
	.globl rr_entry_scenery1
rr_entry_scenery1:
	j	rr_skip_call
	ori	$t8, $zero, RRA_SCENERY1_FN & 0xffff
	.globl rr_entry_scenery2
rr_entry_scenery2:
	j	rr_skip_call
	ori	$t8, $zero, RRA_SCENERY2_FN & 0xffff
	.globl rr_entry_spin
rr_entry_spin:
	j	rr_spin
	nop
	.globl rr_entry_swing
rr_entry_swing:
	j	rr_swing
	nop
	.globl rr_entry_window
rr_entry_window:
	j	rr_window
	nop
	.globl rr_entry_galaxian
rr_entry_galaxian:
	j	rr_galaxian
	nop
	.globl rr_entry_galrand
rr_entry_galrand:
	j	rr_gal_rand
	nop
	.globl rr_entry_stream
rr_entry_stream:
	j	rr_stream
	nop
	.globl rr_entry_rotor
rr_entry_rotor:
	j	rr_rotor
	nop
	.globl rr_entry_name_ring
rr_entry_name_ring:
	j	rr_name_ring
	nop
	.globl rr_entry_name_back
rr_entry_name_back:
	j	rr_name_back
	nop
	.globl rr_entry_name_view
rr_entry_name_view:
	j	rr_name_view
	nop
	.globl rr_entry_name_wave
rr_entry_name_wave:
	j	rr_name_wave
	nop
	.globl rr_entry_name_tilt
rr_entry_name_tilt:
	j	rr_name_tilt
	nop
	.globl rr_entry_roll
rr_entry_roll:
	j	rr_roll
	nop

	.text
/* $t8: the low half of the routine's address, in 0x8003xxxx or, for the
 * last, 0x8001xxxx */
rr_skip_prim:
	lui	$t9, RRA_TRACK1_FN >> 16
	b	rr_skip_or_call
	or	$t9, $t9, $t8
rr_skip_call:
	ori	$at, $zero, RRA_SCENERY2_FN & 0xffff
	beq	$t8, $at, 1f
	lui	$t9, RRA_SCENERY1_FN >> 16
	b	rr_skip_or_call
	or	$t9, $t9, $t8
1:	lui	$t9, RRA_SCENERY2_FN >> 16
	or	$t9, $t9, $t8
rr_skip_or_call:
	addiu	$sp, $sp, -0x28
	sw	$ra, 0x24($sp)
	sw	$a0, 0x10($sp)
	sw	$a1, 0x14($sp)
	sw	$a2, 0x18($sp)
	sw	$a3, 0x1c($sp)
	sw	$t9, 0x20($sp)
	jal	rr_skip
	nop
	lw	$ra, 0x24($sp)
	lw	$a0, 0x10($sp)
	lw	$a1, 0x14($sp)
	lw	$a2, 0x18($sp)
	lw	$a3, 0x1c($sp)
	lw	$t9, 0x20($sp)
	bnez	$v0, 2f
	addiu	$sp, $sp, 0x28
	jr	$t9
	nop
2:	jr	$ra
	move	$v0, $a0

	.globl rr_draw_scene
rr_draw_scene:
	addiu	$sp, $sp, -RRA_PAUSE_FRAME
	sw	$ra, RRA_PAUSE_FRAME - 0x04($sp)
	sw	$s4, RRA_PAUSE_FRAME - 0x08($sp)
	sw	$s3, RRA_PAUSE_FRAME - 0x0c($sp)
	sw	$s2, RRA_PAUSE_FRAME - 0x10($sp)
	sw	$s1, RRA_PAUSE_FRAME - 0x14($sp)
	sw	$s0, RRA_PAUSE_FRAME - 0x18($sp)
	lui	$s3, %hi(RRA_PLAYER)
	addiu	$s3, $s3, %lo(RRA_PLAYER)
	j	RRA_PAUSE_TRACK
	ori	$s0, $zero, 2
