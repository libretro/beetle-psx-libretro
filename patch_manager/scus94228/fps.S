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
	/* The rescue and the fairy have separate live draw routines. */
	beqz	$t0, enter
	 xori	$t2, $t0, SPYRO_RESCUE_MODE
	beqz	$t2, enter
	 xori	$t2, $t0, SPYRO_FAIRY_MODE
	beqz	$t2, enter
	 lw	$t0, %lo(spyro_valid)($t1)
#endif
	/* Retire the last batch once, then let the menu draw normally. */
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
#ifdef SPYRO_RESCUE_MODE
	 /* All three routines end with the same wait, flip and submit
	  * sequence. Skip it relative to the caller's return address. */
	 addiu	$t1, $ra, SPYRO_DRAW_END - SPYRO_SYNC_CALL - 8
#else
	 nop
#endif
	j	SPYRO_DRAW_SYNC
	 nop
drawn:
#ifdef SPYRO_RESCUE_MODE
	jr	$t1
#else
	j	SPYRO_DRAW_END
#endif
	 nop

/* PutDispEnv takes just a0. The scheduler returns it unchanged. */
	.globl spyro_flip
spyro_flip:
	lui	$t0, %hi(spyro_saved_sp)
	sw	$sp, %lo(spyro_saved_sp)($t0)
#ifdef SPYRO_RESCUE_MODE
	/* Keep the actual caller across the scheduling call. */
	lui	$sp, %hi(spyro_stack - 24)
	addiu	$sp, $sp, %lo(spyro_stack - 24)
	sw	$ra, 20($sp)
	jal	spyro_schedule
	 nop
	lw	$ra, 20($sp)
	lui	$t0, %hi(spyro_saved_sp)
	lw	$sp, %lo(spyro_saved_sp)($t0)
#else
	lui	$sp, %hi(spyro_stack)
	jal	spyro_schedule
	 addiu	$sp, $sp, %lo(spyro_stack)
	lui	$t0, %hi(spyro_saved_sp)
	lw	$sp, %lo(spyro_saved_sp)($t0)
	lui	$ra, ((SPYRO_FLIP_CALL + 8) >> 16)
	ori	$ra, $ra, %lo(SPYRO_FLIP_CALL + 8)
#endif
	j	SPYRO_PUT_DISP
	 move	$a0, $v0
