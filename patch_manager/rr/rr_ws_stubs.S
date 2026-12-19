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
/* Wipeout: the track drawn from inside the ship asks which quarter the
 * view faces (rr_ws_facing; a no-op elsewhere) */
	.globl rr_ws_entry_facing
rr_ws_entry_facing:
	j	rr_ws_facing
	nop
/* Wipeout: the scenery's test of an object against the screen's sides,
 * in place of its 160 (addiu $v1,$s0,160; negu $v0,$v1): the half width
 * of a wider view, the object's radius in $s0. Only $v0 and $v1 are
 * written, as the game's two words would */
	.globl rr_ws_entry_cull
rr_ws_entry_cull:
	j	rr_ws_cull
	nop
/* Wipeout: a sprite's corners, as the object drawer works them out from
 * its size at the depth (the size times 160 over it) and its turn: the
 * offsets across ($t7 for the width's, $t5 for the height's) narrowed as
 * the GTE narrows the middle they are put about. The drawer's load in
 * the call's delay slot; only $v1, $a0, $t5, $t7 and HI/LO written, all
 * of them written by the drawer again before it reads them */
	.globl rr_ws_entry_sprite
rr_ws_entry_sprite:
	j	rr_ws_sprite
	nop
/* Wipeout: LoadImage of a whole-screen picture (rr_ws_picture, which
 * calls it) */
	.globl rr_ws_entry_picture
rr_ws_entry_picture:
	j	rr_ws_picture
	nop
#ifdef RRA_WS_PRIM
/* Burning Road: DrawPrim's calls, the primitive in $a0 (rr_ws_prim,
 * which calls it) */
	.globl rr_ws_entry_prim
rr_ws_entry_prim:
	j	rr_ws_prim
	nop
#endif

	.text
rr_ws_sprite:
	lui	$v1, %hi(rr_ws)
	lw	$v1, %lo(rr_ws)($v1)
	lui	$a0, %hi(rr_ws+16)
	beqz	$v1, 1f
	lw	$a0, %lo(rr_ws+16)($a0)
	nop
	mult	$t7, $a0
	mflo	$v1
	sra	$t7, $v1, 16
	nop
	mult	$t5, $a0
	mflo	$v1
	sra	$t5, $v1, 16
1:	jr	$ra
	nop

rr_ws_cull:
	lui	$v1, %hi(rr_ws+36)
	lw	$v1, %lo(rr_ws+36)($v1)
	nop
	bnez	$v1, 1f
	nop
	li	$v1, 160
1:	addu	$v1, $v1, $s0
	jr	$ra
	subu	$v0, $zero, $v1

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
