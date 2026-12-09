/* Wipeout (SCUS-94301), Graphics Enhancements: the entry points the core's
 * writes lead to, 8 bytes each in the order gen_gfx.py checks, and the
 * view at a half or a quarter of its scale (wo_gfx.c says how they are
 * used). */
	.set	noreorder
	.set	noat

	.section .text.entry, "ax"
	.globl	wo_gfx_entry_scene
	.globl	wo_gfx_entry_mid
	.globl	wo_gfx_entry_far
	.globl	wo_gfx_entry_ship
	.globl	wo_gfx_entry_rot
	.globl	wo_gfx_entry_trans
	.globl	wo_gfx_entry_obj
/* the scenery's end (0x80020648, lw v0, 0x48(gp)): from a jal */
wo_gfx_entry_scene:
	j	wo_gfx_scene_s
	nop
/* the track routines' middle and far drawer calls: the routines keep the
 * near drawer's third argument in s2 */
wo_gfx_entry_mid:
	j	wo_gfx_band_mid
	move	$a3, $s2
wo_gfx_entry_far:
	j	wo_gfx_band_far
	move	$a3, $s2
/* the ship drawer's model call: the ship is in s0 */
wo_gfx_entry_ship:
	j	wo_gfx_ship
	move	$a3, $s0
/* SetRotMatrix's first word (0x80065560), from a j whose delay slot is its
 * second (t1 loaded) */
wo_gfx_entry_rot:
	j	wo_gfx_rot_s
	nop
/* SetTransMatrix's first word (0x800655f0), likewise */
wo_gfx_entry_trans:
	j	wo_gfx_trans_s
	nop
/* the scenery's loop's object drawer calls (0x800205e8, 0x80020620): its
 * arguments as they are, the object's matrix set for its test */
wo_gfx_entry_obj:
	j	wo_gfx_scenery_obj
	nop

	.text
wo_gfx_scene_s:
	addiu	$sp, $sp, -24
	sw	$ra, 20($sp)
	move	$a0, $s5
	jal	wo_gfx_scene
	move	$a1, $s4
	lw	$ra, 20($sp)
	/* the word this took the place of */
	lw	$v0, 0x48($gp)
	jr	$ra
	addiu	$sp, $sp, 24

/* A pair of 16-bit values, each shifted right by t4 with its sign; t2 and
 * t3 spent. SetRotMatrix's callers keep values in every register but
 * t0-t4 */
.macro	SCALE r, c
	sra	$t2, \r, 16
	srav	$t2, $t2, $t4
	sll	$t2, $t2, 16
	sll	$t3, \r, 16
	sra	$t3, $t3, 16
	srav	$t3, $t3, $t4
	andi	$t3, $t3, 0xffff
	or	$t2, $t2, $t3
	ctc2	$t2, $\c
.endm

/* SetRotMatrix and SetTransMatrix, the matrix and the place shifted right
 * by wo_gfx_half (0: the game's). The core's writes take the place of
 * their first load (lw t0); the second (lw t1) is the jump's delay slot,
 * and the game's routines go on after both (0x80065568, 0x800655f8).
 * SetRotMatrix loads t4 itself after; SetTransMatrix's callers may keep
 * values in t3 and t4, so it keeps its shift in at */
wo_gfx_rot_s:
	lw	$t0, 0($a0)
	lui	$t4, %hi(wo_gfx_half)
	lw	$t4, %lo(wo_gfx_half)($t4)
	nop
	bne	$t4, $zero, 1f
	nop
	j	0x80065568
	nop
1:	SCALE	$t0, 0
	SCALE	$t1, 1
	lw	$t0, 8($a0)
	nop
	SCALE	$t0, 2
	lw	$t0, 12($a0)
	nop
	SCALE	$t0, 3
	lw	$t0, 16($a0)
	nop
	SCALE	$t0, 4
	jr	$ra
	nop

wo_gfx_trans_s:
	lw	$t0, 0x14($a0)
	lui	$at, %hi(wo_gfx_half)
	lw	$at, %lo(wo_gfx_half)($at)
	nop
	bne	$at, $zero, 1f
	nop
	j	0x800655f8
	nop
1:	lw	$t2, 0x1c($a0)
	srav	$t0, $t0, $at
	srav	$t1, $t1, $at
	srav	$t2, $t2, $at
	ctc2	$t0, $5
	ctc2	$t1, $6
	ctc2	$t2, $7
	jr	$ra
	nop
