/* Final Fantasy VII (SCUS-94163): the world map's pictures between ticks.
 *
 * The game keeps the console's own time; this code builds the pictures
 * between a world tick's as free work and hands them to the core's picture
 * slots (wm_build.c). In the core's patch memory (wm.ld). Each entry takes
 * the place of a jal of the game's: every register the game can see is as
 * the jal would have left it when the game's routine is entered and when
 * the game goes on. As in mg_fps.S. */
#include "ff_addr.h"

	.set noreorder
	.set noat

/* %hi of the kept registers' words (wm.ld checks) */
#define WM_HI 0x8085

	.section .text.entry,"ax",@progbits

/* the tick's wait: the jal VSync at 0x800A1664, its present's, after the
 * DrawSync(0) of the tick before ($s5 the entry of the frame's table
 * its DrawOTag starts at, $a0 the wait's argument) */
	.globl wm_entry_wait
wm_entry_wait:
	j	wm_wait_pre
	nop
/* the present's PutDrawEnv (0x800A167C, $a0 the frame's environment) and
 * PutDispEnv (0x800A168C): while a picture between is drawn, the first
 * takes this tick's environment and the second does nothing */
	.globl wm_entry_putdraw
wm_entry_putdraw:
	j	wm_putdraw
	nop
	.globl wm_entry_putdisp
wm_entry_putdisp:
	j	wm_putdisp
	nop
/* a model drawn: the jal 0x800c08a8 at 0x800B6218, $a0 the model */
	.globl wm_entry_model
wm_entry_model:
	j	wm_model
	lui	$ra, WM_HI
/* the Real type: the steps' count and the encounters' roll, the jal
 * 0x800b832c at 0x800A4CA4, once a tick (NTSC-U disc) */
	.globl wm_entry_steps
wm_entry_steps:
	j	wm_steps
	nop

	.text
#define VSYNC      FA_VSYNC
#define MODEL_DRAW FA_W_MODEL_DRAW
#define PUTDRAW    FA_PUTDRAWENV
#define PUTDISP    FA_PUTDISPENV

#define R(n) %lo(wm_regs + 4 * (n))($at)
#define R2(n) %lo(wm_regs2 + 4 * (n))($at)
#define HILO_SAVE(RR) mfhi $t0; sw $t0, RR(32); mflo $t0; sw $t0, RR(33)
#define HILO_LOAD(RR) lw $t0, RR(32); nop; mthi $t0; lw $t0, RR(33); nop; mtlo $t0
#define SAVE_REST(RR) \
	sw	$v0, RR(2); sw $v1, RR(3); sw $a0, RR(4); sw $a1, RR(5); \
	sw	$a2, RR(6); sw $a3, RR(7); sw $t0, RR(8); sw $t1, RR(9); \
	sw	$t2, RR(10); sw $t3, RR(11); sw $t4, RR(12); sw $t5, RR(13); \
	sw	$t6, RR(14); sw $t7, RR(15); sw $s0, RR(16); sw $s1, RR(17); \
	sw	$s2, RR(18); sw $s3, RR(19); sw $s4, RR(20); sw $s5, RR(21); \
	sw	$s6, RR(22); sw $s7, RR(23); sw $t8, RR(24); sw $t9, RR(25); \
	sw	$k0, RR(26); sw $k1, RR(27); \
	sw	$gp, RR(28); sw $sp, RR(29); sw $fp, RR(30); \
	HILO_SAVE(RR)
#define LOAD_ALL(BASE, RR) \
	lui	$at, %hi(BASE); \
	HILO_LOAD(RR); \
	lw	$v0, RR(2); lw $v1, RR(3); lw $a0, RR(4); lw $a1, RR(5); \
	lw	$a2, RR(6); lw $a3, RR(7); lw $t0, RR(8); lw $t1, RR(9); \
	lw	$t2, RR(10); lw $t3, RR(11); lw $t4, RR(12); lw $t5, RR(13); \
	lw	$t6, RR(14); lw $t7, RR(15); lw $s0, RR(16); lw $s1, RR(17); \
	lw	$s2, RR(18); lw $s3, RR(19); lw $s4, RR(20); lw $s5, RR(21); \
	lw	$s6, RR(22); lw $s7, RR(23); lw $t8, RR(24); lw $t9, RR(25); \
	lw	$k0, RR(26); lw $k1, RR(27); \
	lw	$gp, RR(28); lw $sp, RR(29); lw $fp, RR(30); lw $ra, RR(31)
/* back to the game: $at last, its load done before the jump */
#define LEAVE(RR, to) \
	lw	$at, RR(1); \
	nop; \
	j	to; \
	nop

/* the entry's first words: $at kept, $ra the return address */
#define ENTER(RR, ret) \
	sw	$at, %lo(wm_regs + 4)($ra); \
	lui	$at, ((ret) >> 16) & 0xffff; \
	ori	$at, $at, (ret) & 0xffff; \
	sw	$at, %lo(wm_regs + 4 * 31)($ra); \
	move	$at, $ra; \
	SAVE_REST(RR); \
	sw	$sp, %lo(wm_game_sp)($at)

/* The tick's build done and its wait begun, the GPU done with the tick
 * before: the pictures between it and this tick (wm_build, in a free
 * section that puts RAM, scratchpad and GTE back at its close), then the
 * game's VSync */
/* In a picture between (its present is drawn here) the wait returns at
 * once, touching only $v0 and $v1, which the VSync it replaces leaves as
 * it likes; $ra is the jal's */
wm_wait_pre:
	lui	$v0, WM_HI
	lw	$v1, %lo(wm_redraw_flag)($v0)
	nop
	bnez	$v1, 1f
	nop
	j	wm_wait
	lui	$ra, WM_HI
1:	j	FA_W_WAIT_RET
	move	$v0, $zero

/* The game counts the ticks its actor moves, and at every sixteenth
 * rolls for an encounter (and counts steps at the eighth and sixteenth):
 * ticks, whatever their length. With ticks of a field the routine is run
 * every second one, so that as many fields go by to a roll as the game
 * has. $v0 and $v1 are the routine's to change */
wm_steps:
#ifdef FA_W_DT
	lui	$v0, %hi(FA_W_DT)
	lw	$v0, %lo(FA_W_DT)($v0)
	lui	$v1, WM_HI
	addiu	$v0, $v0, -1
	bnez	$v0, 1f
	lw	$v0, %lo(wm_step_odd)($v1)
	nop
	xori	$v0, $v0, 1
	sw	$v0, %lo(wm_step_odd)($v1)
	beqz	$v0, 1f
	nop
	jr	$ra
	nop
1:	j	FA_W_STEPS
	nop
#else
	jr	$ra
	nop
#endif

wm_putdraw:
	lui	$v0, WM_HI
	lw	$v1, %lo(wm_redraw_flag)($v0)
	nop
	beqz	$v1, 1f
	nop
	lw	$a0, %lo(wm_env_word)($v0)
1:	j	PUTDRAW
	nop
wm_putdisp:
	lui	$v0, WM_HI
	lw	$v1, %lo(wm_redraw_flag)($v0)
	nop
	beqz	$v1, 1f
	nop
	jr	$ra
	nop
1:	j	PUTDISP
	nop

wm_wait:
	ENTER(R, FA_W_WAIT_RET)
#ifdef FA_W_DT
	/* The Real type. The world's logic steps by the fields of a tick, a
	 * word the game sets to 2 when the world is entered and reads
	 * everywhere (1 is a tick a field long, which its code has the
	 * paths for). While the core has that type's word in (the 1 the
	 * entering would store, patch_manager.c) the ticks from the next
	 * one on are a field, and two fields again with it out */
	lui	$t0, %hi(FA_W_DT_SITE)
	lw	$t0, %lo(FA_W_DT_SITE)($t0)
	lui	$t1, 0x3402
	ori	$t1, $t1, 1
	xor	$t0, $t0, $t1
	sltu	$t0, $zero, $t0
	addiu	$t0, $t0, 1
	lui	$t2, %hi(FA_W_DT)
	lw	$t3, %lo(FA_W_DT)($t2)
	nop
	addiu	$t4, $t3, -1
	sltiu	$t4, $t4, 2
	beqz	$t4, 1f
	nop
	sw	$t0, %lo(FA_W_DT)($t2)
1:
#endif
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)	/* free section: open, put back at close */
	lui	$sp, %hi(wm_stack)
	jal	wm_build
	addiu	$sp, $sp, %lo(wm_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)	/* close */
	LOAD_ALL(wm_regs, R)
	LEAVE(R, VSYNC)

/* A model about to be drawn, by the game's build or by a picture's: its
 * bones kept or put between (wm_model_hook, free code on a stack of its
 * own: a picture's drawing runs inside the builder), then the game's
 * routine as called. The registers go to a block of their own for the same
 * reason; $at and $ra are kept with them */
wm_model:
	sw	$at, %lo(wm_regs2 + 4)($ra)
	lui	$at, ((FA_W_MODEL_RET) >> 16) & 0xffff
	ori	$at, $at, (FA_W_MODEL_RET) & 0xffff
	sw	$at, %lo(wm_regs2 + 4 * 31)($ra)
	move	$at, $ra
	SAVE_REST(R2)
	lui	$sp, %hi(wm_stack2)
	jal	wm_model_hook
	addiu	$sp, $sp, %lo(wm_stack2)
	LOAD_ALL(wm_regs2, R2)
	LEAVE(R2, MODEL_DRAW)

/* From C: the game's routine wm_call_fn with $a0..$a3 on the game's own
 * stack (its routines read words below it they did not write) */
	.globl wm_game_call
wm_game_call:
	lui	$t0, %hi(wm_call_fn)
	sw	$ra, %lo(wm_call_ra)($t0)
	sw	$sp, %lo(wm_call_sp)($t0)
	lw	$t9, %lo(wm_call_fn)($t0)
	lw	$sp, %lo(wm_game_sp)($t0)
	jalr	$t9
	nop
	lui	$t0, %hi(wm_call_fn)
	lw	$sp, %lo(wm_call_sp)($t0)
	lw	$ra, %lo(wm_call_ra)($t0)
	nop
	jr	$ra
	nop
