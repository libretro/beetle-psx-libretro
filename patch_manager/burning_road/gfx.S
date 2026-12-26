/* Burning Road, every version: Graphics Enhancements' entries, and the
 * helpers its copy of the track's block drawer calls (gfx.c says what is
 * drawn and how). Built by generate.py with each version's addresses
 * (BR_GFX_*), kept in patch memory. */
	.set noreorder
	.set noat

	.section .text.entry,"ax",@progbits
/* The race's loop, after the track's drawing: the jal of BR_GFX_NEXT at
 * BR_GFX_SITE. The far track is drawn (br_gfx_far, on a stack of its
 * own), then BR_GFX_NEXT runs as the jal would have run it: its
 * arguments, the game's $sp, $ra back after the site. */
	.globl br_gfx_entry_race
br_gfx_entry_race:
	j	br_gfx_race
	nop
/* FPS Unlock's pictures between ticks, after the track's drawing: a C
 * call, on a stack of its own */
	.globl br_gfx_entry_fps
br_gfx_entry_fps:
	j	br_gfx_fps
	nop

	.text
/* The whole of it in a free section, from the first word: no word of it
 * waits on the bus the console's DMA has. A write of the section port's
 * own address opens one (patch_manager.h: more than 3 is 1). Every
 * register but $zero and $ra kept at br_gfx_keep, through $ra, which is
 * the site's return and known; hi/lo after */
#define R(n) %lo(br_gfx_keep + 4 * (n))($ra)
br_gfx_race:
	lui	$ra, 0x1f80
	sw	$ra, 0x2068($ra)
	lui	$ra, %hi(br_gfx_keep)
	sw	$at, R(1)
	sw	$v0, R(2); sw $v1, R(3); sw $a0, R(4); sw $a1, R(5)
	sw	$a2, R(6); sw $a3, R(7); sw $t0, R(8); sw $t1, R(9)
	sw	$t2, R(10); sw $t3, R(11); sw $t4, R(12); sw $t5, R(13)
	sw	$t6, R(14); sw $t7, R(15); sw $s0, R(16); sw $s1, R(17)
	sw	$s2, R(18); sw $s3, R(19); sw $s4, R(20); sw $s5, R(21)
	sw	$s6, R(22); sw $s7, R(23); sw $t8, R(24); sw $t9, R(25)
	sw	$k0, R(26); sw $k1, R(27)
	sw	$gp, R(28); sw $sp, R(29); sw $fp, R(30)
	mfhi	$t0; sw $t0, R(32); mflo $t0; sw $t0, R(33)
	lui	$sp, %hi(br_gfx_stack_top)
	addiu	$sp, $sp, %lo(br_gfx_stack_top)
	jal	br_gfx_far
	move	$a0, $zero
	lui	$ra, %hi(br_gfx_keep)
	lw	$t0, R(32); nop; mthi $t0; lw $t0, R(33); nop; mtlo $t0
	lw	$v0, R(2); lw $v1, R(3); lw $a0, R(4); lw $a1, R(5)
	lw	$a2, R(6); lw $a3, R(7); lw $t0, R(8); lw $t1, R(9)
	lw	$t2, R(10); lw $t3, R(11); lw $t4, R(12); lw $t5, R(13)
	lw	$t6, R(14); lw $t7, R(15); lw $s0, R(16); lw $s1, R(17)
	lw	$s2, R(18); lw $s3, R(19); lw $s4, R(20); lw $s5, R(21)
	lw	$s6, R(22); lw $s7, R(23); lw $t8, R(24); lw $t9, R(25)
	lw	$k0, R(26); lw $k1, R(27)
	lw	$gp, R(28); lw $sp, R(29); lw $fp, R(30)
	lw	$at, R(1)
	lui	$ra, 0x1f80
	sw	$zero, 0x2068($ra)
	lui	$ra, %hi(BR_GFX_SITE + 8)
	j	BR_GFX_NEXT
	addiu	$ra, $ra, %lo(BR_GFX_SITE + 8)

br_gfx_fps:
	ori	$t1, $zero, 1
	lui	$t0, 0x1f80
	sw	$t1, 0x2068($t0)
	lui	$t0, %hi(br_gfx_keep)
	sw	$sp, %lo(br_gfx_keep + 136)($t0)
	sw	$ra, %lo(br_gfx_keep + 140)($t0)
	lui	$sp, %hi(br_gfx_stack_top)
	addiu	$sp, $sp, %lo(br_gfx_stack_top)
	jal	br_gfx_far
	ori	$a0, $zero, 1
	lui	$t0, %hi(br_gfx_keep)
	lw	$sp, %lo(br_gfx_keep + 136)($t0)
	lw	$ra, %lo(br_gfx_keep + 140)($t0)
	lui	$t0, 0x1f80
	jr	$ra
	sw	$zero, 0x2068($t0)

/* The copy's depth to a place in the ordering table (its six sites, the
 * game's sra of the depth before it is stored at 856($sp)). $v0 the
 * depth: a triangle's AVSZ3 (br_gfx_map3), half the game's bucket
 * number at quarter scale; a quad's sum of four SZ
 * (br_gfx_map4), shifted to that scale. Leave out faces below BR_GFX_NEAR
 * (0, which the copy's test passes over). The rest go in the far table
 * (br_gfx_cur_f, BR_GFX_BUCKETS buckets of 8 of the game's each), given as
 * the bucket the game's addPrim at $s5 + 4 * bucket reaches. Kept at
 * 856($sp) as the game keeps its bucket. Only $v0 and $at change. */
	.globl br_gfx_map4
br_gfx_map4:
	srl	$v0, $v0, 4
	.globl br_gfx_map3
br_gfx_map3:
	sltiu	$at, $v0, BR_GFX_NEAR
	bnez	$at, 1f
	addiu	$v0, $v0, -BR_GFX_NEAR
	srl	$v0, $v0, 2
	sltiu	$at, $v0, BR_GFX_BUCKETS
	beqz	$at, 1f
	sll	$v0, $v0, 2
	lui	$at, %hi(br_gfx_cur_f)
	lw	$at, %lo(br_gfx_cur_f)($at)
	nop
	addu	$v0, $v0, $at
	subu	$v0, $v0, $s5
	sra	$v0, $v0, 2
	jr	$ra
	sw	$v0, 856($sp)
1:	move	$v0, $zero
	jr	$ra
	sw	$zero, 856($sp)

/* The windmill drawer keeps its bucket at 52($sp). On the game's
 * table keep that bucket unchanged. On the distant table the same
 * computation gives a bucket at quarter depth. The word after the
 * copied model ($s3) gives the cut for this pass (draw_windmills). */
	.globl br_gfx_turn_depth
br_gfx_turn_depth:
	lui	$at, %hi(br_gfx_cur_f)
	lw	$at, %lo(br_gfx_cur_f)($at)
	nop
	bne	$s5, $at, 1f
	nop
	lw	$at, 112($s3)
	sll	$v0, $v0, 1
	sltu	$at, $v0, $at
	bnez	$at, 2f
	addiu	$v0, $v0, -BR_GFX_NEAR
	srl	$v0, $v0, 2
	sltiu	$at, $v0, BR_GFX_BUCKETS
	bnez	$at, 1f
	nop
2:	move	$v0, $zero
1:	jr	$ra
	nop

/* The GTE's registers into buf (64 words: data, control) and back. Back,
 * the data registers but SXYP (15, a push), IRGB and ORGB (28, 29, which
 * IR1..3 and LZCS give) */
#define MF(r) mfc2 $t0, $r; nop; sw $t0, 4 * (r)($a0)
#define CF(r) cfc2 $t0, $r; nop; sw $t0, 128 + 4 * (r)($a0)
#define MT(r) lw $t0, 4 * (r)($a0); nop; mtc2 $t0, $r
#define CT(r) lw $t0, 128 + 4 * (r)($a0); nop; ctc2 $t0, $r
	.globl br_gfx_gte_begin
br_gfx_gte_begin:
	MF(0); MF(1); MF(2); MF(3); MF(4); MF(5); MF(6); MF(7)
	MF(8); MF(9); MF(10); MF(11); MF(12); MF(13); MF(14); MF(15)
	MF(16); MF(17); MF(18); MF(19); MF(20); MF(21); MF(22); MF(23)
	MF(24); MF(25); MF(26); MF(27); MF(28); MF(29); MF(30); MF(31)
	CF(0); CF(1); CF(2); CF(3); CF(4); CF(5); CF(6); CF(7)
	CF(8); CF(9); CF(10); CF(11); CF(12); CF(13); CF(14); CF(15)
	CF(16); CF(17); CF(18); CF(19); CF(20); CF(21); CF(22); CF(23)
	CF(24); CF(25); CF(26); CF(27)
	/* CF(27) leaves the game's signed DQA in $t0. At quarter depth
	 * H/Z is four times as large. Quarter DQA, rounded, to keep
	 * the same depth cue (DQB + DQA * H/Z) on both passes. */
	addiu	$t0, $t0, 2
	sra	$t0, $t0, 2
	ctc2	$t0, $27
	CF(28); CF(29); CF(30); CF(31)
	jr	$ra
	nop

	.globl br_gfx_gte_load
br_gfx_gte_load:
	CT(0); CT(1); CT(2); CT(3); CT(4); CT(5); CT(6); CT(7)
	CT(8); CT(9); CT(10); CT(11); CT(12); CT(13); CT(14); CT(15)
	CT(16); CT(17); CT(18); CT(19); CT(20); CT(21); CT(22); CT(23)
	CT(24); CT(25); CT(26); CT(27); CT(28); CT(29); CT(30); CT(31)
	MT(30)
	MT(0); MT(1); MT(2); MT(3); MT(4); MT(5); MT(6); MT(7)
	MT(8); MT(9); MT(10); MT(11); MT(12); MT(13); MT(14)
	MT(16); MT(17); MT(18); MT(19); MT(20); MT(21); MT(22); MT(23)
	MT(24); MT(25); MT(26); MT(27)
	jr	$ra
	nop

/* The car drawer walks the parts in $s1, keeping the ordering table
 * in $s7 for the whole chain. Restore its base on each part. On the
 * driver's car only, sort the four wheels (record +52..64) behind the
 * panels they intersect. One big tyre diameter covers the change in
 * face depth as it turns. No change to the projected vertices or to
 * the order of the faces of a wheel. Limit to the near car so even
 * the far edge stays well within the game's 6000 buckets. */
	.macro BR_WHEEL_ORDER
	lui	$t0, %hi(BR_GFX_OT_PTR)
	lw	$s7, %lo(BR_GFX_OT_PTR)($t0)
	sltiu	$at, $v1, 4096
	beqz	$at, 8f
	lui	$t0, %hi(BR_GFX_VIEW_CAR)
	lw	$t0, %lo(BR_GFX_VIEW_CAR)($t0)
	lui	$t1, %hi(BR_GFX_CARS)
	addiu	$t1, $t1, %lo(BR_GFX_CARS)
	bne	$t0, $t1, 8f
	nop
	lw	$t1, 52($t0)
	lw	$t2, 56($t0)
	beq	$s1, $t1, 7f
	nop
	beq	$s1, $t2, 7f
	lw	$t1, 60($t0)
	lw	$t2, 64($t0)
	beq	$s1, $t1, 7f
	nop
	bne	$s1, $t2, 8f
	nop
7:	addiu	$s7, $s7, 136	/* 34 buckets of eight units */
8:
	.endm

#include "gfx_models.h"

/* The distant copy's type 7 textured quad. $s0 is the face + 25,
 * $s3 the vertices and $t3 the primitive. Project the same four corners
 * in the same order as the drawer. After RTPS all four depths are in
 * SZ0..3: no need to store and reload them through the stack. */
	.globl br_gfx_quad
br_gfx_quad:
	lhu	$t4, 3($s0)
	lhu	$t5, 5($s0)
	lhu	$t6, 7($s0)
	lhu	$a0, 9($s0)
	sll	$t4, $t4, 3
	sll	$t5, $t5, 3
	sll	$t6, $t6, 3
	addu	$t4, $t4, $s3
	addu	$t5, $t5, $s3
	addu	$t6, $t6, $s3
	lwc2	$0, 0($t4)
	lwc2	$1, 4($t4)
	lwc2	$2, 0($t5)
	lwc2	$3, 4($t5)
	lwc2	$4, 0($t6)
	lwc2	$5, 4($t6)
	sll	$a0, $a0, 3
	addu	$a0, $a0, $s3
	.word	0x4a280030	/* RTPT */
	lw	$v0, -21($s0)
	lw	$v1, -13($s0)
	sw	$v0, 0($t3)
	sw	$v1, 12($t3)
	swc2	$12, 8($t3)
	swc2	$13, 16($t3)
	swc2	$14, 24($t3)
	lwc2	$0, 0($a0)
	lwc2	$1, 4($a0)
	lw	$v0, -9($s0)
	nop
	.word	0x4a180001	/* RTPS */
	sw	$v0, 20($t3)
	mfc2	$t4, $16
	mfc2	$t5, $17
	mfc2	$t6, $18
	mfc2	$v1, $19
	addu	$v0, $t4, $t5
	addu	$v0, $v0, $t6
	jal	br_gfx_map4
	addu	$v0, $v0, $v1
	beqz	$v0, 2f
	nop
	/* The distant drawer skips the near faces' screen-box test.
	 * Discard a quad only if all four corners miss the same side.
	 * Keep the edge column for subpixel correction. */
	lh	$t4, 8($t3)
	lh	$t5, 16($t3)
	sltiu	$at, $t4, 321
	bnez	$at, 1f
	lh	$t6, 24($t3)
	mfc2	$v1, $14
	bltz	$t4, 3f
	sll	$v1, $v1, 16
	sra	$v1, $v1, 16
	slti	$t5, $t5, 321
	slti	$t6, $t6, 321
	slti	$v1, $v1, 321
	or	$at, $t5, $t6
	or	$at, $at, $v1
	beqz	$at, 2f
	nop
1:	j	BR_GFX_KEEP_QUAD
	addiu	$v0, $t3, 32
3:	and	$at, $t5, $t6
	and	$at, $at, $v1
	bgez	$at, 1b
	nop
2:	j	BR_GFX_NEXT_QUAD
	nop
