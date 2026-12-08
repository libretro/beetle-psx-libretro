/* Wipeout (SCUS-94301), Graphics Enhancements: the entry points the core's
 * writes lead to, 8 bytes each in the order gen_gfx.py checks, and the
 * view at half scale (wo_gfx.c says how they are used). */
	.set	noreorder
	.set	noat

	.section .text.entry, "ax"
	.globl	wo_gfx_entry_scene
	.globl	wo_gfx_entry_mid
	.globl	wo_gfx_entry_far
	.globl	wo_gfx_entry_ship
	.globl	wo_gfx_entry_rot
	.globl	wo_gfx_entry_trans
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

/* A pair of 16-bit values halved, each with its sign; t2 and t3 spent.
 * SetRotMatrix's callers keep values in every register but t0-t4 */
.macro	HALVE r, c
	sra	$t2, \r, 17
	sll	$t2, $t2, 16
	andi	$t3, \r, 0xfffe
	srl	$t3, $t3, 1
	or	$t2, $t2, $t3
	andi	$t3, \r, 0x8000
	or	$t2, $t2, $t3
	ctc2	$t2, $\c
.endm

wo_gfx_rot_s:
	lui	$t2, %hi(wo_gfx_half)
	lw	$t2, %lo(wo_gfx_half)($t2)
	lw	$t0, 0($a0)
	bne	$t2, $zero, 1f
	nop
	j	0x80065568
	nop
1:	HALVE	$t0, 0
	HALVE	$t1, 1
	lw	$t0, 8($a0)
	nop
	HALVE	$t0, 2
	lw	$t0, 12($a0)
	nop
	HALVE	$t0, 3
	lw	$t0, 16($a0)
	nop
	HALVE	$t0, 4
	jr	$ra
	nop

wo_gfx_trans_s:
	lui	$t2, %hi(wo_gfx_half)
	lw	$t2, %lo(wo_gfx_half)($t2)
	lw	$t0, 0x14($a0)
	bne	$t2, $zero, 1f
	nop
	j	0x800655f8
	nop
1:	lw	$t2, 0x1c($a0)
	sra	$t0, $t0, 1
	sra	$t1, $t1, 1
	sra	$t2, $t2, 1
	ctc2	$t0, $5
	ctc2	$t1, $6
	ctc2	$t2, $7
	jr	$ra
	nop
