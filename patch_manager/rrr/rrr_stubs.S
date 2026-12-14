/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them, and the way into rr_call for
 * the handlers' calls that draw: their four arguments and the caller's
 * stack, for a fifth and a sixth, handed on. */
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
	.globl rr_entry_music
rr_entry_music:
	j	rr_music
	nop
	.globl rr_entry_time
rr_entry_time:
	j	rr_time
	nop
	.globl rr_entry_dispatch
rr_entry_dispatch:
	j	rr_dispatch
	move	$a0, $v0
	.globl rr_entry_spin
rr_entry_spin:
	j	rr_spin
	nop
	.globl rr_entry_swing
rr_entry_swing:
	j	rr_swing
	nop
	.globl rr_entry_rotor
rr_entry_rotor:
	j	rr_rotor
	nop
	.globl rr_entry_stream
rr_entry_stream:
	j	rr_stream
	nop
/* The calls of rr_calls in rrr_fps.c, in its order */
	.globl rr_entry_calls
rr_entry_calls:
	j	rr_take
	ori	$t8, $zero, 0
	j	rr_take
	ori	$t8, $zero, 1
	j	rr_take
	ori	$t8, $zero, 2
	j	rr_take
	ori	$t8, $zero, 3
	j	rr_take
	ori	$t8, $zero, 4
	j	rr_take
	ori	$t8, $zero, 5
	j	rr_take
	ori	$t8, $zero, 6
	j	rr_take
	ori	$t8, $zero, 7
	j	rr_take
	ori	$t8, $zero, 8
	j	rr_take
	ori	$t8, $zero, 9
	j	rr_take
	ori	$t8, $zero, 10
	j	rr_take
	ori	$t8, $zero, 11
	j	rr_take
	ori	$t8, $zero, 12
	j	rr_take
	ori	$t8, $zero, 13
	j	rr_take
	ori	$t8, $zero, 14
	j	rr_take
	ori	$t8, $zero, 15
	j	rr_take
	ori	$t8, $zero, 16
	j	rr_take
	ori	$t8, $zero, 17
	j	rr_take
	ori	$t8, $zero, 18
	j	rr_take
	ori	$t8, $zero, 19
	j	rr_take
	ori	$t8, $zero, 20
	j	rr_take
	ori	$t8, $zero, 21
/* Galaxian's wait for the end of its frame */
	.globl rr_entry_galaxian
rr_entry_galaxian:
	j	rr_galaxian
	nop

	.text
/* $t8: the call's number. rr_call(which, &arguments, caller's stack) */
rr_take:
	addiu	$sp, $sp, -0x30
	sw	$ra, 0x2c($sp)
	sw	$a0, 0x18($sp)
	sw	$a1, 0x1c($sp)
	sw	$a2, 0x20($sp)
	sw	$a3, 0x24($sp)
	move	$a0, $t8
	addiu	$a1, $sp, 0x18
	jal	rr_call
	addiu	$a2, $sp, 0x30
	lw	$ra, 0x2c($sp)
	nop
	jr	$ra
	addiu	$sp, $sp, 0x30
