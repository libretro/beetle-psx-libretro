/* The game's far and near edges of the depths it draws: at each, a depth
 * the GTE made is shifted down by the ordering table's shift (ctx +0x20,
 * 5) and kept where the place it gives is from 1 to 446 (0x1bf). The far
 * block of rr_gfx.c draws at half scale what lies past the game's edge:
 * there, while rr_gfx_far is not 0, a depth less than it (the game's edge
 * at half scale) gives place 0, which leaves it out, so nothing the game
 * draws itself is drawn twice. Otherwise the shift is the game's own.
 *
 * Each stub takes the place of the game's srav at site, after the word
 * after it (the jump's delay slot) has run with the depth not yet
 * shifted: the stub shifts, runs that word again and goes back. Where
 * that word wrote over the shift (from ctx +0x20) or the depth (the GTE's
 * OTZ), the stub reads it again. Nothing else is touched but $at. */
	.set noreorder
	.set noat
	.text

/* $at not 0 where the far block leaves the depth in rt out */
.macro FAR rt
	lui	$at, %hi(rr_gfx_far)
	lw	$at, %lo(rr_gfx_far)($at)
	nop
	sltu	$at, \rt, $at
.endm

/* the shift in rs */
.macro CULL site, rd, rt, rs, delay
	.globl	rr_gfx_cull_\site
rr_gfx_cull_\site:
	FAR	\rt
	bnez	$at, 1f
	nop
	b	2f
	srav	\rd, \rt, \rs
1:	addu	\rd, $zero, $zero
2:	.word	\delay
	j	0x\site + 8
	nop
.endm

/* the shift read again from ctx +0x20 */
.macro CULL_CTX site, rd, rt, ctx, delay
	.globl	rr_gfx_cull_\site
rr_gfx_cull_\site:
	FAR	\rt
	bnez	$at, 1f
	lw	$at, 0x20(\ctx)
	nop
	b	2f
	srav	\rd, \rt, $at
1:	addu	\rd, $zero, $zero
2:	.word	\delay
	j	0x\site + 8
	nop
.endm

/* the depth read again from the GTE's OTZ */
.macro CULL_OTZ site, rd, rt, rs, delay
	.globl	rr_gfx_cull_\site
rr_gfx_cull_\site:
	mfc2	\rt, $7
	nop
	FAR	\rt
	bnez	$at, 1f
	nop
	b	2f
	srav	\rd, \rt, \rs
1:	addu	\rd, $zero, $zero
2:	.word	\delay
	j	0x\site + 8
	nop
.endm

	/* the course's passes */
	CULL_CTX 800343b0, $s2, $s2, $s0, 0x2642ffff
	CULL_CTX 800347c0, $s2, $s2, $s0, 0x2642ffff
	CULL     80034980, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80034a90, $t1, $v1, $s1, 0x2522ffff
	CULL     80034bf8, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80034d08, $t1, $v1, $s1, 0x2522ffff
	CULL     80034e7c, $v0, $v0, $v1, 0xae22002c
	CULL     80035010, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80035134, $t1, $v1, $s1, 0x2522ffff
	CULL     800352b0, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 800353b0, $t1, $v1, $s1, 0x2522ffff
	CULL     80035524, $v0, $v0, $v1, 0xae22002c
	CULL     80035754, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80035a50, $s0, $s0, $s1, 0x2602ffff
	CULL     80035bb4, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80035cb4, $t0, $v1, $s1, 0x2502ffff
	CULL     80035e28, $v0, $v0, $v1, 0xae22002c
	CULL     80035fc8, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 800362b0, $s0, $s0, $s1, 0x2602ffff
	CULL     800363f4, $v0, $v0, $v1, 0xae22002c
	CULL_CTX 80036504, $t0, $v1, $s1, 0x2502ffff
	CULL     80036678, $v0, $v0, $v1, 0xae22002c
	CULL     8003690c, $v0, $v0, $v1, 0xae02002c
	CULL_CTX 80036c14, $s1, $s1, $s0, 0x2622ffff
	CULL     80036e50, $v0, $v0, $v1, 0xae02002c
	CULL_CTX 8003714c, $s1, $s1, $s0, 0x2622ffff
	CULL     80037340, $v0, $v0, $v1, 0xae22002c
	/* the library's models (cars, what flies) */
	CULL_OTZ 80046c1c, $v0, $v1, $v0, 0x2443ffff
	CULL_OTZ 80046e14, $v0, $v1, $v0, 0x2443ffff
	CULL_OTZ 80047598, $v0, $v1, $v0, 0x2443ffff
