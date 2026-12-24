/* Final Fantasy VII: the world map's land drawn far out (wm_gfx.c). Each
 * entry takes the place of a jal of the game's; the C code runs on a stack
 * in the core's patch memory (wm_gfx.ld). */
#include "ff_addr.h"

	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

/* the land's drawing: the jal FA_W_TERRAIN in the frame's build */
	.globl wm_gfx_entry_land
wm_gfx_entry_land:
	j	wm_gfx_land
	nop
/* how far down the land's bend puts a model: the jals FA_W_BENT, $a0 and
 * $a1 the way to it. */
	.globl wm_gfx_entry_bent
wm_gfx_entry_bent:
	j	wm_gfx_model
	ori	$a2, $zero, 0
/* and of an effect, a quarter of it, the way in 16 bits */
	.globl wm_gfx_entry_effect
wm_gfx_entry_effect:
	j	wm_gfx_model
	ori	$a2, $zero, 1
/* the sky: the jal FA_W_SKY_TURN in its drawing, $a0 its argument, once
 * where it ends is kept at 0x50($sp) and in FA_W_SKY_END */
	.globl wm_gfx_entry_sky
wm_gfx_entry_sky:
	j	wm_gfx_sky
	lui	$t1, 0x1f80

/* A savestate can hold a return into this code while the game's own
 * drawing runs: the call stays where it is, here.
 *
 * In a picture of FPS Unlock's the game's own drawing is not run where
 * wm_gfx_skip says so: nothing of it is seen, and it is half the picture's
 * work. The tick's has been. */
wm_gfx_land:
	lui	$t0, %hi(wm_gfx_kept)
	sw	$ra, %lo(wm_gfx_kept)($t0)
	sw	$sp, %lo(wm_gfx_kept + 8)($t0)
	lui	$t1, %hi(wm_redraw_flag)
	lw	$t1, %lo(wm_redraw_flag)($t1)
	lui	$t2, %hi(FA_W_CURSOR)
	lw	$t2, %lo(FA_W_CURSOR)($t2)
	beqz	$t1, 1f
	sw	$t2, %lo(wm_gfx_kept + 4)($t0)
	sw	$a0, %lo(wm_gfx_kept + 24)($t0)
	sw	$a1, %lo(wm_gfx_kept + 28)($t0)
	sw	$a2, %lo(wm_gfx_kept + 32)($t0)
	sw	$a3, %lo(wm_gfx_kept + 36)($t0)
	move	$a0, $a1
	lui	$sp, %hi(wm_gfx_stack)
	jal	wm_gfx_skip
	addiu	$sp, $sp, %lo(wm_gfx_stack) - 32
	lui	$t0, %hi(wm_gfx_kept)
	bnez	$v0, 2f
	lw	$sp, %lo(wm_gfx_kept + 8)($t0)
	lw	$a0, %lo(wm_gfx_kept + 24)($t0)
	lw	$a1, %lo(wm_gfx_kept + 28)($t0)
	lw	$a2, %lo(wm_gfx_kept + 32)($t0)
	lw	$a3, %lo(wm_gfx_kept + 36)($t0)
1:	jal	FA_W_TERRAIN
	nop
	lui	$t0, %hi(wm_gfx_kept)
2:	lw	$a0, %lo(wm_gfx_kept + 4)($t0)
	lui	$sp, %hi(wm_gfx_stack)
	jal	wm_gfx_draw
	addiu	$sp, $sp, %lo(wm_gfx_stack) - 32
	lui	$t0, %hi(wm_gfx_kept)
	lw	$sp, %lo(wm_gfx_kept + 8)($t0)
	lw	$ra, %lo(wm_gfx_kept)($t0)
	nop
	jr	$ra
	nop

wm_gfx_model:
	lui	$t0, %hi(FA_W_MAP)
	lw	$t0, %lo(FA_W_MAP)($t0)
	lui	$t1, 0x1f80
	bnez	$t0, 1f
	nop
	lw	$t0, 0x2088($t1)	/* 0: no disc to read, the game's land */
	lui	$t1, %hi(wm_gfx_kept)
	beqz	$t0, 1f
	nop
	sw	$ra, %lo(wm_gfx_kept + 12)($t1)
	sw	$sp, %lo(wm_gfx_kept + 16)($t1)
	lui	$sp, %hi(wm_gfx_stack)
	jal	wm_gfx_bent
	addiu	$sp, $sp, %lo(wm_gfx_stack) - 32
	lui	$t1, %hi(wm_gfx_kept)
	lw	$ra, %lo(wm_gfx_kept + 12)($t1)
	lw	$sp, %lo(wm_gfx_kept + 16)($t1)
	jr	$ra
	nop
1:	j	FA_W_BENT
	nop

wm_gfx_sky:
	lui	$t0, %hi(FA_W_MAP)
	lw	$t0, %lo(FA_W_MAP)($t0)
	nop
	bnez	$t0, 2f
	nop
	lw	$t0, 0x2088($t1)
	lui	$t1, %hi(wm_gfx_kept)
	beqz	$t0, 2f
	nop
	sw	$ra, %lo(wm_gfx_kept + 12)($t1)
	sw	$sp, %lo(wm_gfx_kept + 16)($t1)
	sw	$a0, %lo(wm_gfx_kept + 20)($t1)
	lw	$a0, 0x50($sp)
	lui	$sp, %hi(wm_gfx_stack)
	jal	wm_gfx_sky_end
	addiu	$sp, $sp, %lo(wm_gfx_stack) - 32
	lui	$t1, %hi(wm_gfx_kept)
	lw	$ra, %lo(wm_gfx_kept + 12)($t1)
	lw	$sp, %lo(wm_gfx_kept + 16)($t1)
	lw	$a0, %lo(wm_gfx_kept + 20)($t1)
	sw	$v0, 0x50($sp)
	lui	$t0, %hi(FA_W_SKY_END)
	sw	$v0, %lo(FA_W_SKY_END)($t0)
2:	j	FA_W_SKY_TURN
	nop
