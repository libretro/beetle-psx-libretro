/* Final Fantasy VII (SCUS-94163): the field's pictures between ticks.
 *
 * The game keeps the console's own time (PATCH_MANAGER_STOCK_TIME); the
 * code here only builds pictures between ticks as free work at the end of
 * each field tick's logic, for the core's picture slots (ff_build.c). In
 * the core's patch memory; see build.sh. The entries take the place of the
 * game's own jal at each site and use only $at and the temporaries, which
 * the code at each site does not keep across it. */
#include "ff_addr.h"
	.set noreorder
	.set noat

/* the state (ff_fps.ld): ff[0] is the setting, the presents in two
 * fields, written by the core */
#define FF_N      0

	.section .text.entry,"ax",@progbits

/* the field's pictures between ticks (ff_build.c): in place of the jal to
 * the logic's last routine, 0x800a8304, at 0x800A297C */
	.globl ff_entry_logic
ff_entry_logic:
	j	ff_logic
	nop
/* in place of ModelsDraw's jal ModelDraw ($a0 the model): the game's
 * own, entered with every register but $at as the game's call leaves it;
 * while ff_build.c draws, ff_model (ff_hooks, which fb_hooks sets; never
 * the code itself: a recompiler drops all of a patch's code when a word
 * of it is written) */
	.globl ff_entry_model
ff_entry_model:
	j	ff_on_model
	nop
/* in place of the scene's jal LoadImage: likewise the game's own; while
 * ff_build.c draws, nothing (VRAM is not put back by the section; the
 * tick's own drawing uploads them) */
	.globl ff_entry_load
ff_entry_load:
	j	ff_on_load
	nop

/* the Real type (ff_real.c): the wait that ends a tick, the gates that
 * skip a call on a tick that is not a group's first, the pad's reading
 * that restores the actors first, and the movement pass */
	.globl ff_entry_rl_wait
ff_entry_rl_wait:
	j	ff_rl_wait
	nop
	.globl ff_entry_rl_script
ff_entry_rl_script:
	j	ff_rl_script
	nop
	.globl ff_entry_rl_pad
ff_entry_rl_pad:
	j	ff_rl_pad
	nop
	.globl ff_entry_rl_424c
ff_entry_rl_424c:
	j	ff_rl_424c
	nop
	.globl ff_entry_rl_4bec
ff_entry_rl_4bec:
	j	ff_rl_4bec
	nop
	.globl ff_entry_rl_14d8
ff_entry_rl_14d8:
	j	ff_rl_14d8
	nop
	.globl ff_entry_rl_pass
ff_entry_rl_pass:
	j	ff_rl_pass
	nop
	.globl ff_entry_rl_496c
ff_entry_rl_496c:
	j	ff_rl_496c
	nop
/* the way out of a scene (ff_blank.c): in place of the vertical blank
 * callback's jal to its step */
	.globl ff_entry_fade
ff_entry_fade:
	j	ff_fade_out
	nop
/* the swirl into a fight (ff_blank.c): jumped to from the first words of the
 * callback's part of it */
	.globl ff_entry_swirl
ff_entry_swirl:
	j	ff_swirl_on
	nop
/* a menu turning to its next picture (ff_blank.c): in place of the jals to
 * the kernel's PutDispEnv in the menus' loops */
	.globl ff_entry_menu
ff_entry_menu:
	j	ff_menu_on
	nop
/* the credits' next list going to the GPU (ff_blank.c): in place of the jal
 * to the kernel's DrawOTag in their loop */
	.globl ff_entry_list
ff_entry_list:
	j	ff_list_on
	nop

	.text
ff_on_model:
	lui	$at, %hi(ff_hooks)
	lw	$at, %lo(ff_hooks)($at)
	nop
	bnez	$at, 1f
	nop
	j	FA_F_MODELDRAW
	nop
1:	j	ff_model
	nop
ff_on_load:
	lui	$at, %hi(ff_hooks + 4)
	lw	$at, %lo(ff_hooks + 4)($at)
	nop
	bnez	$at, 1f
	nop
	j	FA_LOADIMAGE
	nop
1:	jr	$ra
	move	$v0, $zero

/* free work on a stack of its own: the RAM is as without it */
	.macro	BLANK_WORK routine
	lui	$t0, %hi(ff_blank_regs)
	sw	$sp, %lo(ff_blank_regs)($t0)
	sw	$ra, %lo(ff_blank_regs + 4)($t0)
	lui	$t2, 0x1f80
	ori	$t1, $zero, 1
	sw	$t1, 0x2068($t2)	/* PATCH_MANAGER_FREE_PORT: open */
	lui	$sp, %hi(ff_blank_stack)
	jal	\routine
	addiu	$sp, $sp, %lo(ff_blank_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	lui	$t0, %hi(ff_blank_regs)
	lw	$sp, %lo(ff_blank_regs)($t0)
	lw	$ra, %lo(ff_blank_regs + 4)($t0)
	.endm
/* then the callback's own step, as it is called */
ff_fade_out:
	BLANK_WORK ff_fade
	j	FA_FADE_STEP
	nop
/* then the two words the jump here is in place of, and on past them */
ff_swirl_on:
	BLANK_WORK ff_swirl
	lui	$v0, %hi(FA_SWIRL_FIELDS)
	lw	$v0, %lo(FA_SWIRL_FIELDS)($v0)
	j	FA_SWIRL + 8
	nop
/* then the routine, as it is called */
ff_menu_on:
	lui	$t0, %hi(ff_blank_regs)
	sw	$a0, %lo(ff_blank_regs + 8)($t0)
	move	$a1, $ra
	BLANK_WORK ff_menu
	lw	$a0, %lo(ff_blank_regs + 8)($t0)
	j	FA_PUTDISPENV
	nop
ff_list_on:
	lui	$t0, %hi(ff_blank_regs)
	sw	$a0, %lo(ff_blank_regs + 8)($t0)
	BLANK_WORK ff_list
	lw	$a0, %lo(ff_blank_regs + 8)($t0)
	j	FA_DRAWOTAG
	nop

	.text
/* the builder's first words (ff_build.c, struct ff_build) */
#define FB_MODE   0
#define FB_SP     4
#define FB_RA     8
#define FB_FN     12
#define FB_CSP    16
#define FB_CRA    20
#define FB_MRA    24
#define FB_MA0    28
#define FB_MSP    32
#define LOGIC_END FA_F_LOGIC_END
#define MODELDRAW FA_F_MODELDRAW
#define LOADIMAGE FA_LOADIMAGE
#define MOVIE_HI  %hi(FA_MOVIE)
#define MOVIE_LO  %lo(FA_MOVIE)

/* The logic's last routine, called as the game calls it, then the tick's
 * pictures between, built in a section that puts the RAM, the scratchpad
 * and the GTE back at its close, on a stack in patch memory; with a movie
 * playing or no picture slots the routine's call alone. Every register
 * but $ra is the game's own when the routine is entered, and every one is
 * put back as the routine left it before the game goes on (the kernel
 * keeps them where an interrupt is taken): the routine's own frame keeps
 * the return address the game's call leaves there (0x800a2984, in the
 * word below the game's $sp) */
#define GAME_RET_HI ((FA_F_GAME_RET >> 16) & 0xffff)
#define GAME_RET_LO (FA_F_GAME_RET & 0xffff)
#define FB_RHI 116
#define FB_RLO 120
ff_logic:
	jal	LOGIC_END
	nop
	sw	$t0, -4($sp)
	lui	$t0, %hi(fb_regs)
	sw	$at, %lo(fb_regs + 0)($t0)
	sw	$t1, %lo(fb_regs + 32)($t0)
	sw	$v0, %lo(fb_regs + 4)($t0)
	sw	$v1, %lo(fb_regs + 8)($t0)
	sw	$a0, %lo(fb_regs + 12)($t0)
	sw	$a1, %lo(fb_regs + 16)($t0)
	sw	$a2, %lo(fb_regs + 20)($t0)
	sw	$a3, %lo(fb_regs + 24)($t0)
	sw	$t2, %lo(fb_regs + 36)($t0)
	sw	$t3, %lo(fb_regs + 40)($t0)
	sw	$t4, %lo(fb_regs + 44)($t0)
	sw	$t5, %lo(fb_regs + 48)($t0)
	sw	$t6, %lo(fb_regs + 52)($t0)
	sw	$t7, %lo(fb_regs + 56)($t0)
	sw	$s0, %lo(fb_regs + 60)($t0)
	sw	$s1, %lo(fb_regs + 64)($t0)
	sw	$s2, %lo(fb_regs + 68)($t0)
	sw	$s3, %lo(fb_regs + 72)($t0)
	sw	$s4, %lo(fb_regs + 76)($t0)
	sw	$s5, %lo(fb_regs + 80)($t0)
	sw	$s6, %lo(fb_regs + 84)($t0)
	sw	$s7, %lo(fb_regs + 88)($t0)
	sw	$t8, %lo(fb_regs + 92)($t0)
	sw	$t9, %lo(fb_regs + 96)($t0)
	sw	$k0, %lo(fb_regs + 100)($t0)
	sw	$k1, %lo(fb_regs + 104)($t0)
	sw	$gp, %lo(fb_regs + 108)($t0)
	sw	$fp, %lo(fb_regs + 112)($t0)
	mfhi	$t1
	sw	$t1, %lo(fb_regs + FB_RHI)($t0)
	mflo	$t1
	sw	$t1, %lo(fb_regs + FB_RLO)($t0)
	lw	$t1, -4($sp)
	nop
	sw	$t1, %lo(fb_regs + 28)($t0)
	lui	$t1, GAME_RET_HI
	ori	$t1, $t1, GAME_RET_LO
	sw	$t1, -4($sp)
#ifdef FB_PROBE
	jal	ff_probe
	nop
#endif
	lui	$t0, %hi(ff)
	lw	$t1, %lo(ff + FF_N)($t0)
	lui	$t2, MOVIE_HI
	/* none with fewer than two presents in two fields (the Real type's
	 * tick of a field has its own picture made early, ff_build.c) */
	sltiu	$t1, $t1, 2
#ifdef FB_OFF
	ori	$t1, $zero, 1	/* test: the sites and the probe, no builder */
#endif
	bnez	$t1, 9f
	lhu	$t2, MOVIE_LO($t2)
	nop
	bnez	$t2, 9f
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)	/* PATCH_MANAGER_FREE_PORT: open, 2 */
	lui	$t0, %hi(fb)
	sw	$sp, %lo(fb + FB_SP)($t0)
	lui	$sp, %hi(fb_stack)
	jal	ff_build
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(fb)
	lw	$sp, %lo(fb + FB_SP)($t0)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)	/* close: the RAM as the logic left it */
9:	lui	$at, %hi(fb_regs)
	lw	$t0, %lo(fb_regs + FB_RHI)($at)
	nop
	mthi	$t0
	lw	$t0, %lo(fb_regs + FB_RLO)($at)
	nop
	mtlo	$t0
	lw	$t0, %lo(fb_regs + 28)($at)
	lw	$v0, %lo(fb_regs + 4)($at)
	lw	$v1, %lo(fb_regs + 8)($at)
	lw	$a0, %lo(fb_regs + 12)($at)
	lw	$a1, %lo(fb_regs + 16)($at)
	lw	$a2, %lo(fb_regs + 20)($at)
	lw	$a3, %lo(fb_regs + 24)($at)
	lw	$t1, %lo(fb_regs + 32)($at)
	lw	$t2, %lo(fb_regs + 36)($at)
	lw	$t3, %lo(fb_regs + 40)($at)
	lw	$t4, %lo(fb_regs + 44)($at)
	lw	$t5, %lo(fb_regs + 48)($at)
	lw	$t6, %lo(fb_regs + 52)($at)
	lw	$t7, %lo(fb_regs + 56)($at)
	lw	$s0, %lo(fb_regs + 60)($at)
	lw	$s1, %lo(fb_regs + 64)($at)
	lw	$s2, %lo(fb_regs + 68)($at)
	lw	$s3, %lo(fb_regs + 72)($at)
	lw	$s4, %lo(fb_regs + 76)($at)
	lw	$s5, %lo(fb_regs + 80)($at)
	lw	$s6, %lo(fb_regs + 84)($at)
	lw	$s7, %lo(fb_regs + 88)($at)
	lw	$t8, %lo(fb_regs + 92)($at)
	lw	$t9, %lo(fb_regs + 96)($at)
	lw	$k0, %lo(fb_regs + 100)($at)
	lw	$k1, %lo(fb_regs + 104)($at)
	lw	$gp, %lo(fb_regs + 108)($at)
	lw	$fp, %lo(fb_regs + 112)($at)
	lui	$ra, GAME_RET_HI
	ori	$ra, $ra, GAME_RET_LO
	jr	$ra
	lw	$at, %lo(fb_regs + 0)($at)

/* ModelDraw while ff_build.c draws: the model's bones kept or put between
 * ticks first (ff_model_bones, on a stack of patch memory's own), then the
 * game's ModelDraw from the game's own stack, as called */
	.globl ff_model
ff_model:
	lui	$t0, %hi(fb)
	sw	$ra, %lo(fb + FB_MRA)($t0)
	sw	$a0, %lo(fb + FB_MA0)($t0)
	sw	$sp, %lo(fb + FB_MSP)($t0)
	lui	$sp, %hi(fb_stack2)
	jal	ff_model_bones
	addiu	$sp, $sp, %lo(fb_stack2)
	lui	$t0, %hi(fb)
	lw	$sp, %lo(fb + FB_MSP)($t0)
	lw	$a0, %lo(fb + FB_MA0)($t0)
	lw	$ra, %lo(fb + FB_MRA)($t0)
	j	MODELDRAW
	nop

/* From ff_build.c: the game's routine fb.call_fn with $a0..$a3, on the
 * game's own stack as the hook found it */
	.globl ff_game_call
ff_game_call:
	lui	$t0, %hi(fb)
	sw	$ra, %lo(fb + FB_CRA)($t0)
	sw	$sp, %lo(fb + FB_CSP)($t0)
	lw	$t9, %lo(fb + FB_FN)($t0)
	lw	$sp, %lo(fb + FB_SP)($t0)
	jalr	$t9
	nop
	lui	$t0, %hi(fb)
	lw	$sp, %lo(fb + FB_CSP)($t0)
	lw	$ra, %lo(fb + FB_CRA)($t0)
	nop
	jr	$ra
	nop

/* The state words ff_real.c keeps (ff[n]) */
#define RL_SUB_AT    12
#define RL_ACTIVE_AT 16
#define RL_RA_AT     24
#define RL_SP_AT     28
#define RL_A0_AT     36

/* A call the game's tick makes, left out on a tick that is not a group's
 * first: no stack, the game's own entered as the game's jal enters it */
#define RL_GATE(name, target) \
name: \
	lui	$t0, %hi(ff); \
	lw	$t1, %lo(ff + RL_SUB_AT)($t0); \
	nop; \
	beqz	$t1, 1f; \
	nop; \
	jr	$ra; \
	nop; \
1:	j	target; \
	nop

RL_GATE(ff_rl_script, FA_F_SCRIPT)
RL_GATE(ff_rl_424c, FA_F_424C)
RL_GATE(ff_rl_496c, FA_F_496C)
RL_GATE(ff_rl_14d8, FA_F_14D8)

/* The pad's reading: on a tick that is not a group's first, what it steps
 * as the first tick's pass found it first */
ff_rl_pad:
	lui	$t0, %hi(ff)
	lw	$t1, %lo(ff + RL_SUB_AT)($t0)
	nop
	beqz	$t1, 1f
	nop
	sw	$ra, %lo(ff + RL_RA_AT)($t0)
	sw	$sp, %lo(ff + RL_SP_AT)($t0)
	lui	$sp, %hi(fb_stack)
	jal	rl_restore
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	jal	FA_F_PAD
	nop
	lui	$t0, %hi(ff)
	lw	$ra, %lo(ff + RL_RA_AT)($t0)
	nop
	jr	$ra
	nop
1:	j	FA_F_PAD
	nop

/* The camera ($a0 the frame's): on every tick of a group, from the actors
 * as the tick before left them; what it steps itself in proportion */
ff_rl_4bec:
	lui	$t0, %hi(ff)
	lw	$t1, %lo(ff + RL_ACTIVE_AT)($t0)
	nop
	bnez	$t1, 1f
	nop
	j	FA_F_4BEC
	nop
1:	sw	$ra, %lo(ff + RL_RA_AT)($t0)
	sw	$sp, %lo(ff + RL_SP_AT)($t0)
	sw	$a0, %lo(ff + RL_A0_AT)($t0)
	lui	$sp, %hi(fb_stack)
	jal	rl_cam_pre
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	lw	$a0, %lo(ff + RL_A0_AT)($t0)
	jal	FA_F_4BEC
	nop
	lui	$t0, %hi(ff)
	lui	$sp, %hi(fb_stack)
	jal	rl_cam_post
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	lw	$ra, %lo(ff + RL_RA_AT)($t0)
	nop
	jr	$ra
	nop

/* The movement pass ($a0 the game's): the actors kept before it on a
 * group's first tick, their places in proportion after it */
ff_rl_pass:
	lui	$t0, %hi(ff)
	lw	$t1, %lo(ff + RL_ACTIVE_AT)($t0)
	nop
	bnez	$t1, 1f
	nop
	j	FA_F_PASS
	nop
1:	sw	$ra, %lo(ff + RL_RA_AT)($t0)
	sw	$sp, %lo(ff + RL_SP_AT)($t0)
	sw	$a0, %lo(ff + RL_A0_AT)($t0)
	lui	$sp, %hi(fb_stack)
	jal	rl_pre
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	lw	$a0, %lo(ff + RL_A0_AT)($t0)
	jal	FA_F_PASS
	nop
	lui	$t0, %hi(ff)
	lui	$sp, %hi(fb_stack)
	jal	rl_post
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	lw	$ra, %lo(ff + RL_RA_AT)($t0)
	nop
	jr	$ra
	nop

/* The wait that ends a tick (ff_real.c): its vertical blanks, then the
 * game's VSync */
ff_rl_wait:
	lui	$t0, %hi(ff)
	sw	$ra, %lo(ff + RL_RA_AT)($t0)
	sw	$sp, %lo(ff + RL_SP_AT)($t0)
	lui	$sp, %hi(fb_stack)
	jal	rl_wait
	addiu	$sp, $sp, %lo(fb_stack)
	lui	$t0, %hi(ff)
	lw	$sp, %lo(ff + RL_SP_AT)($t0)
	lw	$ra, %lo(ff + RL_RA_AT)($t0)
	move	$a0, $v0
	j	FA_VSYNC
	nop
