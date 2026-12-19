/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them (gen_ws.py checks it) */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

/* the game's loop's call of ClearOTag: its arguments as they were */
	.globl rr_ws_entry_clear
rr_ws_entry_clear:
	j	rr_ws_clear
	nop
/* DrawOTag's call of the GPU's driver (jalr $v0): the driver's argument
 * in $a0, the list in $a1, and 0 in $a2 (and in $a3 on the bonus disc's
 * newer library), set in the call's delay slot or before it. The list is
 * handed to rr_ws_list, and the driver called with what it gives back
 * and the rest as they were, returning where its call would have */
	.globl rr_ws_entry_otag
rr_ws_entry_otag:
	j	rr_ws_otag
	nop
/* the game played while it loads clears its frame's table: a picture
 * that is no race's */
	.globl rr_ws_entry_galclear
rr_ws_entry_galclear:
	j	rr_ws_galclear
	nop

	.text
rr_ws_otag:
	addiu	$sp, $sp, -40
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$v0, 24($sp)
	sw	$a2, 28($sp)
	sw	$a3, 32($sp)
	jal	rr_ws_list
	move	$a0, $a1
	move	$a1, $v0
	lw	$a0, 20($sp)
	lw	$t0, 24($sp)
	lw	$a2, 28($sp)
	lw	$a3, 32($sp)
	lw	$ra, 16($sp)
	jr	$t0
	addiu	$sp, $sp, 40
