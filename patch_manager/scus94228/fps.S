#ifndef SPYRO_DRAW
#include "regions.h"
#endif

/* Spyro and Spyro 2. Redraw before the ordinary draw starts.
 * At the dispatcher's call site only the saved registers are live.
 * Use patch memory for the stack across each restore of main RAM. */
	.set noreorder
	.set noat
	.section .entry,"ax",@progbits
	.globl spyro_fps
spyro_fps:
	lui	$t0, %hi(SPYRO_MODE)
	lw	$t0, %lo(SPYRO_MODE)($t0)
	lui	$t1, %hi(spyro_saved_sp)
#ifdef RIPTO_DIALOG_MODE
	/* Both normal play and a conversation draw a live world. */
	sltiu	$t0, $t0, RIPTO_DIALOG_MODE + 1
	bnez	$t0, enter
	 lw	$t0, %lo(spyro_valid)($t1)
#else
	beqz	$t0, enter
	 nop
	lw	$t0, %lo(spyro_valid)($t1)
#endif
	 nop
	beqz	$t0, other
	 nop
enter:
	sw	$sp, %lo(spyro_saved_sp)($t1)
	lui	$sp, %hi(spyro_stack)
	jal	spyro_between
	 addiu	$sp, $sp, %lo(spyro_stack)
	lui	$t1, %hi(spyro_saved_sp)
	lw	$sp, %lo(spyro_saved_sp)($t1)
	lui	$ra, ((SPYRO_DRAW_CALL + 8) >> 16)
	j	SPYRO_DRAW
	 ori	$ra, $ra, %lo(SPYRO_DRAW_CALL + 8)
other:
	j	SPYRO_DRAW
	 nop

/* DrawSync is followed by a VSync wait. Return with the game's
 * ordering table still open on the extra pass only. */
	.globl spyro_sync
spyro_sync:
	lui	$t0, %hi(spyro_extra)
	lw	$t0, %lo(spyro_extra)($t0)
	nop
	bnez	$t0, drawn
	 nop
	j	SPYRO_DRAW_SYNC
	 nop
drawn:
	j	SPYRO_DRAW_END
	 nop

/* PutDispEnv takes just a0. The scheduler returns it unchanged. */
	.globl spyro_flip
spyro_flip:
	lui	$t0, %hi(spyro_saved_sp)
	sw	$sp, %lo(spyro_saved_sp)($t0)
	lui	$sp, %hi(spyro_stack)
	jal	spyro_schedule
	 addiu	$sp, $sp, %lo(spyro_stack)
	lui	$t0, %hi(spyro_saved_sp)
	lw	$sp, %lo(spyro_saved_sp)($t0)
	lui	$ra, ((SPYRO_FLIP_CALL + 8) >> 16)
	ori	$ra, $ra, %lo(SPYRO_FLIP_CALL + 8)
	j	SPYRO_PUT_DISP
	 move	$a0, $v0
