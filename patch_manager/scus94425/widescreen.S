#include "game.h"

	.set noreorder
	.set noat
	.section .widescreen,"ax",@progbits

/* The camera builder constructs two matrices. Start the horizontal
 * axis at the selected Q12 scale so visibility and projection agree.
 * Keep t5 at one for the diagonal of the other two matrices. */
	.globl ripto_camera
ripto_camera:
	sh	$v0, 0xa($t6)
	lui	$v0, %hi(SPYRO_MODE)
	lw	$v0, %lo(SPYRO_MODE)($v0)
	lui	$a0, %hi(spyro_ws_param)
	/* Mode 3 can draw the incoming world or just a loading screen.
	 * Match the dispatch at 0x80014504 so the fade starts wide. */
	addiu	$a1, $v0, -3
	bnez	$a1, view
	 sltiu	$a1, $v0, 2
	lui	$a1, %hi(RIPTO_FADE_VIEW)
	lw	$a1, %lo(RIPTO_FADE_VIEW)($a1)
	nop
	andi	$a1, $a1, 0xfffd
	sltiu	$a1, $a1, 1
view:
	addiu	$a2, $v0, -4
	sltiu	$a2, $a2, 1
	or	$a1, $a1, $a2
	sw	$a1, %lo(ripto_drawing)($a0)
	sw	$zero, %lo(ripto_hud)($a0)
	sw	$zero, %lo(ripto_hud_end)($a0)
	sw	$zero, %lo(ripto_world_end)($a0)
	/* Keep the gameplay projection for both Guidebook captures.
	 * The title and file selector (mode 11) remain native. */
	sw	$zero, %lo(ripto_dialog_end)($a0)
	beqz	$a1, native
	 lw	$v0, %lo(spyro_ws_param)($a0)
	nop
	srl	$v0, $v0, 4
	j	0x8001c35c
	 sh	$v0, ($t6)
native:
	j	0x8001c35c
	 sh	$t5, ($t6)

/* A frame normally takes two fields. The game compares the VBlank
 * count against the previous flip, then repeats the comparison after
 * each wait. Publish the new view on the last field before the flip.
 * The first flip, with no previous count, still displays the splash.
 * The original delay slot has already subtracted v1 from v0. */
	.macro	present name, ptr, resume
	.globl	\name
\name:
	addu	$t0, $v0, $v1
	beqz	$v0, 1f
	 sw	$t0, (\ptr)
	beqz	$v1, 1f
	 lui	$t0, %hi(ripto_drawing)
	lw	$t1, %lo(ripto_drawing)($t0)
	nop
	sw	$t1, %lo(ripto_showing)($t0)
1:
	j	\resume
	 nop
	.endm
	present ripto_present, $a0, 0x80015930
	present ripto_wait, $s0, 0x80015958

/* The Guidebook bypasses the two-field wait. */
	.globl ripto_single
ripto_single:
	lui	$t0, %hi(ripto_drawing)
	lw	$t1, %lo(ripto_drawing)($t0)
	j	0x80058edc
	 sw	$t1, %lo(ripto_showing)($t0)

/* Foreground panels come after the world, dialogue before it,
 * and the counters between the models and sky. Record the allocator
 * boundaries where each producer runs, independent of draw depth. */
	.macro	cursor name
	lui	$t0, %hi(SPYRO_CURSOR)
	lw	$t0, %lo(SPYRO_CURSOR)($t0)
	lui	$t1, %hi(\name)
	sw	$t0, %lo(\name)($t1)
	.endm

	.globl ripto_dialog
ripto_dialog:
	cursor ripto_dialog_end
	j	0x800155a0
	 nop

	.globl ripto_counters
ripto_counters:
	cursor ripto_hud
	jal	0x80053e78
	 nop
	cursor ripto_hud_end
	j	0x80015664
	 nop

	.globl ripto_world
ripto_world:
	cursor ripto_world_end
	jr	$ra
	 nop

/* The join has now filled every link, including the tail. Pass its
 * result to the overlay and return directly to the original caller. */
	.globl ripto_join
ripto_join:
	lui	$t0, %hi(ripto_drawing)
	lw	$t1, %lo(ripto_drawing)($t0)
	/* Pause builds the captured background with sixteen private
	 * joins. Those packets are already in framebuffer coordinates. */
	lui	$t2, %hi(SPYRO_MODE)
	lw	$t2, %lo(SPYRO_MODE)($t2)
	move	$a0, $v0
	addiu	$t2, $t2, -4
	bnez	$t2, foreground
	 lui	$t2, 0x8001
	ori	$t2, $t2, 0x59ac
	bne	$ra, $t2, native_join
	 nop
foreground:
	beqz	$t1, native_join
	 lw	$a1, %lo(spyro_ws_param)($t0)
	j	ripto_overlay
	 nop
native_join:
	jr	$ra
	 nop

/* The sky has a separate cone test based on camera depth. Widen
 * only positive cutoffs. The horizon must never get narrower. */
	.globl ripto_sky
ripto_sky:
	lui	$t4, %hi(ripto_drawing)
	lw	$t5, %lo(ripto_drawing)($t4)
	blez	$v0, sky_test
	 lw	$t4, %lo(spyro_ws_param)($t4)
	beqz	$t5, sky_test
	 nop
	mult	$v0, $t4
	mflo	$v0
	srl	$v0, $v0, 16
sky_test:
	mfc2	$at, $11
	j	0x80029280
	 nop

/* The dialogue renderer animates a second pair of black strips
 * inside the active 216 lines. Keep the animation counter intact
 * and omit only its two masks while drawing a wide view. */
	.globl ripto_bars
ripto_bars:
	lui	$t0, %hi(ripto_drawing)
	beqz	$v0, no_bars
	 lw	$t0, %lo(ripto_drawing)($t0)
	nop
	bnez	$t0, no_bars
	 nop
	j	0x8004d684
	 nop
no_bars:
	j	0x8004d728
	 nop
