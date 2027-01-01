/* The three battle loops call their normal view routine with one or
 * two camera pointers. Keep the game's stack separate from our caller
 * across each restoration of the console's RAM. */
	.set noreorder
	.section .text.entry,"ax",@progbits

	.macro view name, index
	.globl ac_\name
ac_\name:
	b	ac_entry
	li	$a2, \index
	.endm

	view scenario, 0
	view link, 1
	view split, 2

ac_entry:
	move	$t0, $sp
	la	$sp, ac_stack_top
	addiu	$sp, $sp, -32
	sw	$t0, 16($sp)
	sw	$ra, 20($sp)
	sw	$a0, 24($sp)
	sw	$a1, 28($sp)
	lui	$t1, 0x1f80
	li	$t2, 2
	sw	$t2, 0x2068($t1)
	jal	ac_build
	nop
	lui	$t1, 0x1f80
	sw	$zero, 0x2068($t1)
	lw	$a0, 24($sp)
	lw	$a1, 28($sp)
	lw	$ra, 20($sp)
	lw	$sp, 16($sp)
	jr	$v0
	nop

/* Render through the game's own ordering table builder, including
 * Widescreen's packet changes if installed. Return at the first sync
 * before the wait and buffer swap. The real pass runs through as usual. */
	.globl ac_render
ac_render:
	addiu	$sp, $sp, -64
	sw	$s0, 16($sp)
	sw	$s1, 20($sp)
	sw	$s2, 24($sp)
	sw	$s3, 28($sp)
	sw	$s4, 32($sp)
	sw	$s5, 36($sp)
	sw	$s6, 40($sp)
	sw	$s7, 44($sp)
	sw	$fp, 48($sp)
	sw	$gp, 52($sp)
	sw	$ra, 56($sp)
	lui	$t0, %hi(ac_resume)
	sw	$sp, %lo(ac_resume)($t0)
	la	$t0, ac_stack_top
	lw	$sp, -16($t0)
	jalr	$a2
	nop
	/* No submission on this path. Discard the picture. */
	lui	$t0, %hi(ac_resume)
	lw	$sp, %lo(ac_resume)($t0)
	b	ac_return
	move	$v0, $zero

	.globl ac_sync
ac_sync:
	lui	$t0, %hi(ac_resume)
	lw	$t1, %lo(ac_resume)($t0)
	nop
	bnez	$t1, ac_captured
	nop
	j	0x8002bfe8
	nop
ac_captured:
	move	$sp, $t1
	li	$v0, 1
ac_return:
	sw	$zero, %lo(ac_resume)($t0)
	lw	$s0, 16($sp)
	lw	$s1, 20($sp)
	lw	$s2, 24($sp)
	lw	$s3, 28($sp)
	lw	$s4, 32($sp)
	lw	$s5, 36($sp)
	lw	$s6, 40($sp)
	lw	$s7, 44($sp)
	lw	$fp, 48($sp)
	lw	$gp, 52($sp)
	lw	$ra, 56($sp)
	addiu	$sp, $sp, 64
	jr	$ra
	nop

/* Only the original pass may service sound or start a scripted voice.
 * CD commands wait for interrupts, which cannot arrive in a redraw. */
	.macro sound name, target
	.globl ac_sound_\name
ac_sound_\name:
	lui	$t0, %hi(ac_resume)
	lw	$t1, %lo(ac_resume)($t0)
	nop
	bnez	$t1, 1f
	nop
	j	\target
	nop
1:	jr	$ra
	nop
	.endm

	sound scenario, 0x8004dcf8
	sound link, 0x8004df14
	sound split, 0x8004ddf8
	sound voice, 0x8004db18

/* On a real tick jump straight to this overlay's hierarchy builder. */
	.macro pose name, target
	.globl ac_pose_\name
ac_pose_\name:
	lui	$t0, %hi(ac_resume)
	lw	$t1, %lo(ac_resume)($t0)
	lui	$a2, %hi(\target)
	bnez	$t1, ac_pose
	addiu	$a2, $a2, %lo(\target)
	jr	$a2
	nop
	.endm

	pose scenario, 0x8005460c
	pose link, 0x80054008
	pose split, 0x80053658
