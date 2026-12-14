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

	/* the course's passes and the library's models (cars, what flies):
	 * the game's own sites, in the version's header */
	RRA_CULL_SITES
