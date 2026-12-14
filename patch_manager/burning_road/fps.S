/* Burning Road, every version: FPS Unlock's entry from the game.
 *
 * The race's loop calls DrawSync(0) after a tick's drawing and before its
 * 507-line wait (BR_SYNC_SITE). That jal is pointed here: the game's
 * DrawSync is run as the jal would have run it, with every register the
 * game can see, then the pictures between this tick and the one before
 * are built in a free section that puts RAM, the scratchpad and the GTE
 * back at its close (fps.c), and the game goes on after the site with the
 * registers DrawSync left. Built by generate.py with each version's
 * addresses (BR_*), kept in patch memory. */
	.set noreorder
	.set noat

	.section .text.entry,"ax",@progbits
	.globl br_entry_sync
br_entry_sync:
	j	br_sync
	nop
/* the countdown's digit (BR_COUNT_SITE): fps.c's br_count, a C call on
 * the game's stack with the game's $ra */
	.globl br_entry_count
br_entry_count:
	j	br_count
	nop
/* the race time's last two digits (BR_TIME_SITE_TENS, _ONES): fps.c's
 * br_time_tens and br_time_ones, C calls on the game's stack */
	.globl br_entry_time_tens
br_entry_time_tens:
	j	br_time_tens
	nop
	.globl br_entry_time_ones
br_entry_time_ones:
	j	br_time_ones
	nop

	.text
/* every register but $zero/$ra kept at br_regs (hi/lo after), $ra the
 * site's return address; $at is the base from here */
#define R(n) %lo(br_regs + 4 * (n))($at)
#define SAVE_REST \
	sw	$v0, R(2); sw $v1, R(3); sw $a0, R(4); sw $a1, R(5); \
	sw	$a2, R(6); sw $a3, R(7); sw $t0, R(8); sw $t1, R(9); \
	sw	$t2, R(10); sw $t3, R(11); sw $t4, R(12); sw $t5, R(13); \
	sw	$t6, R(14); sw $t7, R(15); sw $s0, R(16); sw $s1, R(17); \
	sw	$s2, R(18); sw $s3, R(19); sw $s4, R(20); sw $s5, R(21); \
	sw	$s6, R(22); sw $s7, R(23); sw $t8, R(24); sw $t9, R(25); \
	sw	$k0, R(26); sw $k1, R(27); \
	sw	$gp, R(28); sw $sp, R(29); sw $fp, R(30); \
	mfhi	$t0; sw $t0, R(32); mflo $t0; sw $t0, R(33)
#define LOAD_ALL \
	lui	$at, %hi(br_regs); \
	lw	$t0, R(32); nop; mthi $t0; lw $t0, R(33); nop; mtlo $t0; \
	lw	$v0, R(2); lw $v1, R(3); lw $a0, R(4); lw $a1, R(5); \
	lw	$a2, R(6); lw $a3, R(7); lw $t0, R(8); lw $t1, R(9); \
	lw	$t2, R(10); lw $t3, R(11); lw $t4, R(12); lw $t5, R(13); \
	lw	$t6, R(14); lw $t7, R(15); lw $s0, R(16); lw $s1, R(17); \
	lw	$s2, R(18); lw $s3, R(19); lw $s4, R(20); lw $s5, R(21); \
	lw	$s6, R(22); lw $s7, R(23); lw $t8, R(24); lw $t9, R(25); \
	lw	$k0, R(26); lw $k1, R(27); \
	lw	$gp, R(28); lw $sp, R(29); lw $fp, R(30)
/* $at kept through $ra (lui'd to br_regs' page), then everything else */
#define ENTER \
	sw	$at, %lo(br_regs + 4)($ra); \
	move	$at, $ra; \
	SAVE_REST; \
	sw	$sp, %lo(br_game_sp)($at)

br_sync:
	lui	$ra, %hi(br_regs)
	ENTER
	/* the game's DrawSync as its jal would run it: every register as at
	 * the site, $ra back here */
	LOAD_ALL
	lui	$ra, %hi(br_after_sync)
	addiu	$ra, $ra, %lo(br_after_sync)
	lw	$at, R(1)
	nop
	j	BR_DRAWSYNC
	nop
br_after_sync:
	lui	$ra, %hi(br_regs)
	ENTER
	/* the pictures, in a free section that puts RAM, scratchpad and GTE
	 * back at its close */
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(br_stack_top)
	jal	br_build
	addiu	$sp, $sp, %lo(br_stack_top)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	/* on after the site, with what DrawSync left */
	LOAD_ALL
	lui	$ra, %hi(BR_SYNC_RET)
	addiu	$ra, $ra, %lo(BR_SYNC_RET)
	lw	$at, R(1)
	nop
	jr	$ra
	nop

/* From C: the game's routine br_call_fn with $a0..$a3, on the game's own
 * stack (the tick's, in the scratchpad) */
	.globl br_game_call
br_game_call:
	lui	$t0, %hi(br_call_fn)
	sw	$ra, %lo(br_call_ra)($t0)
	sw	$sp, %lo(br_call_sp)($t0)
	lw	$t9, %lo(br_call_fn)($t0)
	lw	$sp, %lo(br_game_sp)($t0)
	jalr	$t9
	nop
	lui	$t0, %hi(br_call_fn)
	lw	$sp, %lo(br_call_sp)($t0)
	lw	$ra, %lo(br_call_ra)($t0)
	nop
	jr	$ra
	nop
