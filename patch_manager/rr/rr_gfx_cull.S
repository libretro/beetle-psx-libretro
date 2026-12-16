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

/* A car's model by its distance from the camera: the game draws the whole
 * one to 0xd00 and the simple one to 0x2500; the core's writes make that
 * 0x1a00 and 0x4a00. What is drawn past the game's own distances is the
 * patch's, so it is drawn in a free section (the core's FREE word): the
 * game's time stays the game's, and a frame with many cars near takes no
 * longer than it does without the patch. rr_gfx_lod_open says the section
 * is this code's, to close where the two models' code meets again.
 *
 * full and simple take the place of the branch after each distance test,
 * after the word after it (the jump's delay slot, which the branch has as
 * its own) has run: $v0 is 1 where that model is drawn, the distance is
 * in $v1. done takes the place of the branch where the two meet; the
 * word after it is a nop. Nothing else is touched but $at. */
#define RR_GFX_FREE 0x2068

.macro LOD full, simple, done
	.globl	rr_gfx_lod_full_\full
rr_gfx_lod_full_\full:
	beqz	$v0, 1f
	slti	$at, $v1, 0xd00
	bnez	$at, 2f
	lui	$at, 0x1f80
	sw	$v0, RR_GFX_FREE($at)
	lui	$at, %hi(rr_gfx_lod_open)
	sw	$v0, %lo(rr_gfx_lod_open)($at)
2:	j	0x\full + 8
	nop
1:	j	0x\simple - 4
	nop

	.globl	rr_gfx_lod_simple_\simple
rr_gfx_lod_simple_\simple:
	beqz	$v0, 1f
	slti	$at, $v1, 0x2500
	bnez	$at, 2f
	lui	$at, 0x1f80
	sw	$v0, RR_GFX_FREE($at)
	lui	$at, %hi(rr_gfx_lod_open)
	sw	$v0, %lo(rr_gfx_lod_open)($at)
2:	j	0x\simple + 8
	nop
1:	j	0x\done
	nop

	.globl	rr_gfx_lod_done_\done
rr_gfx_lod_done_\done:
	lui	$at, %hi(rr_gfx_lod_open)
	lw	$at, %lo(rr_gfx_lod_open)($at)
	nop
	beqz	$at, 1f
	lui	$at, %hi(rr_gfx_lod_open)
	sw	$zero, %lo(rr_gfx_lod_open)($at)
	lui	$at, 0x1f80
	sw	$zero, RR_GFX_FREE($at)
1:	beqz	$s6, 2f
	nop
	j	0x\done + 8
	nop
2:	j	0x\done + 16
	nop
.endm

	RRA_LOD_SITES
