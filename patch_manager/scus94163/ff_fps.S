/* Final Fantasy VII (SCUS-94163): the field's pictures between ticks.
 *
 * The game keeps the console's own time (PATCH_MANAGER_STOCK_TIME); the
 * code here only builds pictures between ticks as free work at the end of
 * each field tick's logic, for the core's picture slots (ff_build.c). In
 * the core's patch memory; see build.sh. The entries take the place of the
 * game's own jal at each site and use only $at and the temporaries, which
 * the code at each site does not keep across it. */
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
 * own, entered with every register as the game's call leaves it; while
 * ff_build.c draws, ff_model (fb_hooks writes these words) */
	.globl ff_entry_model
ff_entry_model:
	j	0x800ae23c
	nop
/* in place of the scene's jal LoadImage: likewise the game's own; while
 * ff_build.c draws, nothing (VRAM is not put back by the section; the
 * tick's own drawing uploads them) */
	.globl ff_entry_load
ff_entry_load:
	j	0x80044000
	nop

	.text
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
#define LOGIC_END 0x800a8304
#define MODELDRAW 0x800ae23c
#define LOADIMAGE 0x80044000
#define MOVIE_HI  0x8011
#define MOVIE_LO  0x4488

/* The logic's last routine, called as the game calls it, then the tick's
 * pictures between, built in a section that puts the RAM, the scratchpad
 * and the GTE back at its close, on a stack in patch memory; with a movie
 * playing or no picture slots the routine's call alone. Every register
 * but $ra is the game's own when the routine is entered, and every one is
 * put back as the routine left it before the game goes on (the kernel
 * keeps them where an interrupt is taken): the routine's own frame keeps
 * the return address the game's call leaves there (0x800a2984, in the
 * word below the game's $sp) */
#define GAME_RET_HI 0x800a
#define GAME_RET_LO 0x2984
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


