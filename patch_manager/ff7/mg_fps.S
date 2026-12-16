/* Final Fantasy VII (SCUS-94163): the minigames' pictures between ticks.
 *
 * The game keeps the console's own time; this code builds the pictures
 * between a minigame's ticks as free work and hands them to the core's
 * picture slots (mg_gbike.c). In the core's patch memory (mg.ld). Each
 * entry takes the place of a jal of the game's: every register the game
 * can see is as the jal would have left it when the game's routine is
 * entered and when the game goes on. */
	.set noreorder
	.set noat

/* %hi of mg_regs and the words beside it (mg.ld checks) */
#define MG_HI 0x8087

	.section .text.entry,"ax",@progbits

/* Each site's jal leaves $ra the return address, which the game's own
 * jal leaves too: the entry uses $ra as its base and sets it back to
 * that address, so no other register and no word of the game's memory
 * is touched before every register is kept */
/* the motorcycle (MINI/HIGHWAY.BIN): its loop's jal 0x800ab738 at
 * 0x800A0278, the tick's last routine (it moves the view on after the
 * tick's drawing), $a0 its argument */
	.globl mg_entry_gb_last
mg_entry_gb_last:
	j	mg_gb_last
	lui	$ra, MG_HI
/* the motorcycle: its riders' parts' jal 0x800a2adc (the drawing of an
 * object) at 0x800A97E8, 0x800A9C34, 0x800A9DC8 */
	.globl mg_entry_gb_part1
mg_entry_gb_part1:
	j	mg_gb_part1
	lui	$ra, MG_HI
	.globl mg_entry_gb_part2
mg_entry_gb_part2:
	j	mg_gb_part2
	lui	$ra, MG_HI
	.globl mg_entry_gb_part3
mg_entry_gb_part3:
	j	mg_gb_part3
	lui	$ra, MG_HI
/* the motorcycle: its effects' jal 0x800a2adc at 0x800B0594 */
	.globl mg_entry_gb_part4
mg_entry_gb_part4:
	j	mg_gb_part4
	lui	$ra, MG_HI
/* the motorcycle: the bodies' jal 0x800b12b0 at 0x800AFE4C */
	.globl mg_entry_gb_model
mg_entry_gb_model:
	j	mg_gb_model
	lui	$ra, MG_HI
/* the motorcycle: its loop's jal VSync(2) at 0x800A0288, after its
 * DrawSync(0), $a0 = 2 */
	.globl mg_entry_gb_vsync
mg_entry_gb_vsync:
	j	mg_gb_vsync
	lui	$ra, MG_HI

/* the chocobo race (MINI/CHOCOBO.BIN): its loop's jal VSync(2) at
 * 0x800A0C80, the tick's wait, and the jal 0x800af11c (a model's bones)
 * at 0x800A07F0, 0x800A0824, 0x800A14A0 */
	.globl mg_entry_ch_wait
mg_entry_ch_wait:
	j	mg_ch_wait
	lui	$ra, MG_HI
	.globl mg_entry_ch_bones1
mg_entry_ch_bones1:
	j	mg_ch_bones1
	lui	$ra, MG_HI
	.globl mg_entry_ch_bones2
mg_entry_ch_bones2:
	j	mg_ch_bones2
	lui	$ra, MG_HI
	.globl mg_entry_ch_bones3
mg_entry_ch_bones3:
	j	mg_ch_bones3
	lui	$ra, MG_HI

/* the snowboard (MINI/SNOBO.BIN): its loop's jal 0x800aae98 (the queue's
 * drawing) at 0x800A04FC, and its present's jal VSync at 0x800A1710 */
	.globl mg_entry_sb_exec
mg_entry_sb_exec:
	j	mg_sb_exec
	lui	$ra, MG_HI
	.globl mg_entry_sb_vsync
mg_entry_sb_vsync:
	j	mg_sb_vsync
	lui	$ra, MG_HI

/* Fort Condor (MINI/CONDOR.BIN): the jal 0x800b9668 (the tick's drawing)
 * at 0x800B7EA0 and its present's jal VSync(0) at 0x800B7978 */
	.globl mg_entry_cd_exec
mg_entry_cd_exec:
	j	mg_cd_exec
	lui	$ra, MG_HI
	.globl mg_entry_cd_vsync
mg_entry_cd_vsync:
	j	mg_cd_vsync
	lui	$ra, MG_HI

/* the roller coaster (MINI/JET.BIN): its present's jal VSync(0) at
 * 0x800A0770, the things' draws' jal 0x800a0874 at 0x800A6A94 and jal
 * 0x800a0d78 at 0x800A6AB4, and the beams' jal 0x800a3e58 at 0x800A4728
 * (the same places on a PAL disc) */
	.globl mg_entry_jt_vsync
mg_entry_jt_vsync:
	j	mg_jt_vsync
	lui	$ra, MG_HI
	.globl mg_entry_jt_draw_a
mg_entry_jt_draw_a:
	j	mg_jt_draw_a
	lui	$ra, MG_HI
	.globl mg_entry_jt_draw_b
mg_entry_jt_draw_b:
	j	mg_jt_draw_b
	lui	$ra, MG_HI
	.globl mg_entry_jt_beams
mg_entry_jt_beams:
	j	mg_jt_beams
	lui	$ra, MG_HI

/* the submarine (MINI/SUBMAR.BIN): the jal 0x800a1be8 that starts its
 * drawing part at 0x800A06C4, and its loop's jal VSync(2) at 0x800A0B3C
 * (on the original Japanese release 0x800A0684 and 0x800A0AF4) */
	.globl mg_entry_sm_keep
mg_entry_sm_keep:
	j	mg_sm_keep_hook
	lui	$ra, MG_HI
	.globl mg_entry_sm_vsync
mg_entry_sm_vsync:
	j	mg_sm_vsync
	lui	$ra, MG_HI

	.text
#ifdef MG_JP
#define CD_DRAW   0x800b95b4
#define CD_EXEC_RET  0x800b7df4
#define CD_VSYNC_RET 0x800b78cc
#else
#define CD_DRAW   0x800b9668
#define CD_EXEC_RET  0x800b7ea8
#define CD_VSYNC_RET 0x800b7980
#endif
#if defined(MG_PAL)
#define SM_CAMERA 0x800a1bfc
#elif defined(MG_JP)
#define SM_CAMERA 0x800a1bc0
#define SM_KEEP_RET  0x800a068c
#define SM_VSYNC_RET 0x800a0afc
#else
#define SM_CAMERA 0x800a1be8
#endif
#ifndef SM_KEEP_RET
#define SM_KEEP_RET  0x800a06cc
#define SM_VSYNC_RET 0x800a0b44
#endif
#if defined(MG_PAL)
#define SB_EXEC   0x800a6578
#define SBP       8
#elif defined(MG_JP)
#define SB_EXEC   0x800aae8c
#define SBP       0
#else
#define SB_EXEC   0x800aae98
#define SBP       0
#endif
#if defined(MG_JP)
#define CH_BONES  0x800af16c
#define CH_WAIT_RET  0x800a0c8c
#define CH_BONES3_RET 0x800a14ac
#elif defined(MG_INT)
#define CH_BONES  0x800afad4
#else
#define CH_BONES  (0x800af11c + GBP)
#endif
#ifndef CH_WAIT_RET
#define CH_WAIT_RET  0x800a0c88
#define CH_BONES3_RET 0x800a14a8
#endif
#ifdef MG_PAL
#define GBP 0x14
#else
#define GBP 0
#endif
#define GB_LAST   (0x800ab738 + GBP)
#if defined(MG_PAL)
#define GB_VSYNC  (0x8003cedc - 0x134)
#elif defined(MG_JP)
#define GB_VSYNC  0x8003cc8c
#elif defined(MG_INT)
#define GB_VSYNC  0x8003cd14
#else
#define GB_VSYNC  0x8003cedc
#endif
#define GB_MODEL  (0x800b12b0 + GBP)
#define GB_OBJECT 0x800a2adc

/* every register but $zero/$ra kept at mg_regs (hi/lo after), $ra the
 * site's return address (mg_ret); $at is the base from here */
#define R(n) %lo(mg_regs + 4 * (n))($at)
#define HILO_SAVE mfhi $t0; sw $t0, R(32); mflo $t0; sw $t0, R(33)
#define HILO_LOAD lw $t0, R(32); nop; mthi $t0; lw $t0, R(33); nop; mtlo $t0
#define SAVE_REST \
	sw	$v0, R(2); sw $v1, R(3); sw $a0, R(4); sw $a1, R(5); \
	sw	$a2, R(6); sw $a3, R(7); sw $t0, R(8); sw $t1, R(9); \
	sw	$t2, R(10); sw $t3, R(11); sw $t4, R(12); sw $t5, R(13); \
	sw	$t6, R(14); sw $t7, R(15); sw $s0, R(16); sw $s1, R(17); \
	sw	$s2, R(18); sw $s3, R(19); sw $s4, R(20); sw $s5, R(21); \
	sw	$s6, R(22); sw $s7, R(23); sw $t8, R(24); sw $t9, R(25); \
	sw	$k0, R(26); sw $k1, R(27); \
	sw	$gp, R(28); sw $sp, R(29); sw $fp, R(30); \
	HILO_SAVE
#define LOAD_ALL \
	lui	$at, %hi(mg_regs); \
	HILO_LOAD; \
	lw	$v0, R(2); lw $v1, R(3); lw $a0, R(4); lw $a1, R(5); \
	lw	$a2, R(6); lw $a3, R(7); lw $t0, R(8); lw $t1, R(9); \
	lw	$t2, R(10); lw $t3, R(11); lw $t4, R(12); lw $t5, R(13); \
	lw	$t6, R(14); lw $t7, R(15); lw $s0, R(16); lw $s1, R(17); \
	lw	$s2, R(18); lw $s3, R(19); lw $s4, R(20); lw $s5, R(21); \
	lw	$s6, R(22); lw $s7, R(23); lw $t8, R(24); lw $t9, R(25); \
	lw	$k0, R(26); lw $k1, R(27); \
	lw	$gp, R(28); lw $sp, R(29); lw $fp, R(30); lw $ra, R(31)
/* back to the game: $at last, its load done before the jump (a load in
 * the delay slot of the jump out of free code changes the game's timing
 * on the interpreter) */
#define LEAVE(to) \
	lw	$at, R(1); \
	nop; \
	j	to; \
	nop

/* the entry's first words: $at kept, $ra the return address */
#define ENTER(ret) \
	sw	$at, %lo(mg_regs + 4)($ra); \
	lui	$at, ((ret) >> 16) & 0xffff; \
	ori	$at, $at, (ret) & 0xffff; \
	sw	$at, %lo(mg_regs + 4 * 31)($ra); \
	move	$at, $ra; \
	SAVE_REST; \
	sw	$sp, %lo(mg_game_sp)($at)

/* The tick's drawing done: what it drew with kept (mg_gb_keep, free
 * code), then the game's routine as called */
mg_gb_last:
	ENTER(0x800a0280)
	lui	$sp, %hi(mg_stack)
	jal	mg_gb_keep
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(GB_LAST)

/* The GPU done with the tick before (DrawSync(0)): the pictures between
 * it and this tick (mg_gb_build, in a free section that puts RAM,
 * scratchpad and GTE back at its close), then the game's VSync(2) */
mg_gb_vsync:
	ENTER(0x800a0290)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)	/* free section: open, put back at close */
	lui	$sp, %hi(mg_stack)
	jal	mg_gb_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)	/* close */
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* The race's tick done and its wait begun: the pictures between the tick
 * before and this one (mg_ch_build, in a free section), then the game's
 * VSync(2) */
mg_ch_wait:
	ENTER(CH_WAIT_RET)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(mg_stack)
	jal	mg_ch_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* The snowboard's queue about to be drawn: the view and the queue kept
 * (mg_sb_keep, free code), then the game's routine as called */
mg_sb_exec:
	ENTER(0x800a0504)
	lui	$sp, %hi(mg_stack)
	jal	mg_sb_keep
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(SB_EXEC)

/* The snowboard's present, the GPU done with the tick before: the
 * pictures between it and this tick (mg_sb_build, in a free section),
 * then the game's VSync */
mg_sb_vsync:
	ENTER(0x800a1718 + SBP)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(mg_stack)
	jal	mg_sb_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* A model's bones set: its entry kept (mg_ch_bones, free code), then the
 * game's routine as called */
mg_ch_bones1:
	ENTER(0x800a07f8)
	b	mg_ch_bones
	nop
mg_ch_bones2:
	ENTER(0x800a082c)
	b	mg_ch_bones
	nop
mg_ch_bones3:
	ENTER(CH_BONES3_RET)
mg_ch_bones:
	lui	$sp, %hi(mg_stack)
	jal	mg_ch_keep_entry
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(CH_BONES)

/* A rider's part drawn: kept (mg_gb_keep_part, free code) and drawn by
 * the game's routine as called */
mg_gb_part1:
	ENTER(0x800a97f0 + GBP)
	b	mg_gb_part
	nop
mg_gb_part2:
	ENTER(0x800a9c3c + GBP)
	b	mg_gb_part
	nop
mg_gb_part3:
	ENTER(0x800a9dd0 + GBP)
	b	mg_gb_part
	nop
mg_gb_part4:
	ENTER(0x800b059c + GBP)
mg_gb_part:
	lui	$sp, %hi(mg_stack)
	jal	mg_gb_keep_part
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(GB_OBJECT)

/* A body drawn: the GTE as the game draws it kept (mg_gb_keep_model, free
 * code), then the game's routine as called */
mg_gb_model:
	ENTER(0x800afe54 + GBP)
	lui	$sp, %hi(mg_stack)
	jal	mg_gb_keep_model
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(GB_MODEL)

/* mg_gte_get(u32 *to): the GTE's 32 data and 32 control registers;
 * mg_gte_put(const u32 *from) sets them back: the colour converted into
 * IR1..IR3 (28) before them, the leading-zero source (30) before its
 * count; SXYP (15, a push of SXY2), ORGB and LZCR (29, 31; read only) are
 * the others' */
#define G1(n) mfc2 $t0, $n; nop; sw $t0, 4 * (n)($a0)
#define C1(n) cfc2 $t0, $n; nop; sw $t0, 128 + 4 * (n)($a0)
#define G2(n) lw $t0, 4 * (n)($a0); nop; mtc2 $t0, $n
#define C2(n) lw $t0, 128 + 4 * (n)($a0); nop; ctc2 $t0, $n
#define ALL(M) M(0); M(1); M(2); M(3); M(4); M(5); M(6); M(7); M(8); M(9); \
	M(10); M(11); M(12); M(13); M(14); M(15); M(16); M(17); M(18); \
	M(19); M(20); M(21); M(22); M(23); M(24); M(25); M(26); M(27); \
	M(28); M(29); M(30); M(31)
	.globl mg_gte_get
mg_gte_get:
	ALL(G1)
	ALL(C1)
	jr	$ra
	nop
	.globl mg_gte_put
mg_gte_put:
	ALL(C2)
	G2(28); G2(30); G2(0); G2(1); G2(2); G2(3); G2(4); G2(5); G2(6); G2(7)
	G2(8); G2(9); G2(10); G2(11); G2(12); G2(13); G2(14); G2(16); G2(17)
	G2(18); G2(19); G2(20); G2(21); G2(22); G2(23); G2(24); G2(25); G2(26)
	G2(27)
	jr	$ra
	nop

/* From C: the game's routine mg_call_fn with $a0..$a3 on the game's own
 * stack (its routines read words below it they did not write) */
	.globl mg_game_call
mg_game_call:
	lui	$t0, %hi(mg_call_fn)
	sw	$ra, %lo(mg_call_ra)($t0)
	sw	$sp, %lo(mg_call_sp)($t0)
	lw	$t9, %lo(mg_call_fn)($t0)
	lw	$sp, %lo(mg_game_sp)($t0)
	jalr	$t9
	nop
	lui	$t0, %hi(mg_call_fn)
	lw	$sp, %lo(mg_call_sp)($t0)
	lw	$ra, %lo(mg_call_ra)($t0)
	nop
	jr	$ra
	nop

/* mg_scratch_call(fn): the game's routine fn on the scratchpad's stack,
 * as the race calls its drawing routines (the old stack kept at the
 * scratchpad's top word) */
	.globl mg_scratch_call
mg_scratch_call:
	lui	$t0, %hi(mg_call_fn)
	sw	$ra, %lo(mg_call_ra)($t0)
	sw	$sp, %lo(mg_call_sp)($t0)
	lui	$t1, 0x1f80
	sw	$sp, 0x3fc($t1)
	ori	$sp, $t1, 0x3f8
	jalr	$a0
	nop
	lui	$t0, %hi(mg_call_fn)
	lw	$sp, %lo(mg_call_sp)($t0)
	lw	$ra, %lo(mg_call_ra)($t0)
	nop
	jr	$ra
	nop

/* mg_gte_rt_put(const u32 *from): the GTE's rotation and translation
 * (control registers 0 to 7) */
	.globl mg_gte_rt_put
mg_gte_rt_put:
	lw	$t0, 0($a0)
	lw	$t1, 4($a0)
	lw	$t2, 8($a0)
	lw	$t3, 12($a0)
	ctc2	$t0, $0
	ctc2	$t1, $1
	ctc2	$t2, $2
	ctc2	$t3, $3
	lw	$t0, 16($a0)
	lw	$t1, 20($a0)
	lw	$t2, 24($a0)
	lw	$t3, 28($a0)
	ctc2	$t0, $4
	ctc2	$t1, $5
	ctc2	$t2, $6
	jr	$ra
	ctc2	$t3, $7

/* u32 mg_scratch_call4(fn, a0, a1, a2): the game's routine fn(a0, a1, a2)
 * on the scratchpad's stack, its result returned */
	.globl mg_scratch_call4
mg_scratch_call4:
	lui	$t0, %hi(mg_call_fn)
	sw	$ra, %lo(mg_call_ra)($t0)
	sw	$sp, %lo(mg_call_sp)($t0)
	move	$t9, $a0
	move	$a0, $a1
	move	$a1, $a2
	move	$a2, $a3
	lui	$t1, 0x1f80
	sw	$sp, 0x3fc($t1)
	ori	$sp, $t1, 0x3f8
	jalr	$t9
	nop
	lui	$t0, %hi(mg_call_fn)
	lw	$sp, %lo(mg_call_sp)($t0)
	lw	$ra, %lo(mg_call_ra)($t0)
	nop
	jr	$ra
	nop

/* Fort Condor's drawing about to be called: the words it draws from kept
 * (mg_cd_keep, free code), then the game's routine as called */
mg_cd_exec:
	ENTER(CD_EXEC_RET)
	lui	$sp, %hi(mg_stack)
	jal	mg_cd_keep
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(CD_DRAW)

/* Fort Condor's present, the GPU done with the tick before: the pictures
 * between it and this tick (mg_cd_build, in a free section), then the
 * game's VSync(0) */
mg_cd_vsync:
	ENTER(CD_VSYNC_RET)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(mg_stack)
	jal	mg_cd_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* The coaster's draw of a thing or of the beams: what it draws from kept
 * (free code), then the game's routine as called */
mg_jt_draw_a:
	ENTER(0x800a6a9c)
	lui	$sp, %hi(mg_stack)
	jal	mg_jt_keep_a
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(0x800a0874)

mg_jt_draw_b:
	ENTER(0x800a6abc)
	lui	$sp, %hi(mg_stack)
	jal	mg_jt_keep_b
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(0x800a0d78)

mg_jt_beams:
	ENTER(0x800a4730)
	lui	$sp, %hi(mg_stack)
	jal	mg_jt_keep_beams
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(0x800a3e58)

/* The coaster's present, the GPU done with the tick before: the pictures
 * between it and this tick (mg_jt_build, in a free section), then the
 * game's VSync(0) */
mg_jt_vsync:
	ENTER(0x800a0778)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(mg_stack)
	jal	mg_jt_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* The submarine's drawing part about to start: the words it draws from
 * kept (mg_sm_keep, free code), then the game's routine as called */
mg_sm_keep_hook:
	ENTER(SM_KEEP_RET)
	lui	$sp, %hi(mg_stack)
	jal	mg_sm_keep
	addiu	$sp, $sp, %lo(mg_stack)
	LOAD_ALL
	LEAVE(SM_CAMERA)

/* The submarine's wait, the GPU done with the tick before: the pictures
 * between it and this tick (mg_sm_build, in a free section), then the
 * game's VSync(2) */
mg_sm_vsync:
	ENTER(SM_VSYNC_RET)
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)
	lui	$sp, %hi(mg_stack)
	jal	mg_sm_build
	addiu	$sp, $sp, %lo(mg_stack)
	lui	$t2, 0x1f80
	sw	$zero, 0x2068($t2)
	LOAD_ALL
	LEAVE(GB_VSYNC)

/* mg_gte_h_put(h): the GTE's projection distance (control register 26) */
	.globl mg_gte_h_put
mg_gte_h_put:
	ctc2	$a0, $26
	jr	$ra
	nop
