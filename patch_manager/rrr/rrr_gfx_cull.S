/* The game's far and near edges of the depths it draws: at each, the
 * GTE's OTZ is shifted down by the ordering table's shift (the context's
 * +0x2c, 5) into v0, and the quad is kept where that place is from 1 to
 * 446 (0x1bf): addiu v1, v0, -1; sltiu v1, v1, 0x1bf; beqz v1, out. The
 * far block of rrr_gfx.c draws at half scale what lies past the game's
 * edge: there, while rrr_gfx_far is not 0, a depth less than it gives
 * place 0, which leaves it out. Otherwise all is the game's own.
 *
 * Each stub takes the place of the addiu after the game's srav (the srav
 * is often in a branch's delay slot, where no jump may go), after the
 * sltiu after it has run in the jump's delay slot on what v1 held: the
 * stub reads the depth from the GTE's OTZ, leaves the place in v0 or
 * makes it 0, does the addiu and the sltiu itself and goes on at the
 * branch. Nothing else is touched but $at. */
	.set noreorder
	.set noat
	.text

.macro CULL site
	.globl	rrr_gfx_cull_\site
rrr_gfx_cull_\site:
	mfc2	$v1, $7
	nop
	lui	$at, %hi(rrr_gfx_far)
	lw	$at, %lo(rrr_gfx_far)($at)
	nop
	sltu	$at, $v1, $at
	beqz	$at, 1f
	nop
	addu	$v0, $zero, $zero
1:	addiu	$v1, $v0, -1
	sltiu	$v1, $v1, 0x1bf
	/* the branch on v1 */
	j	0x\site + 8
	nop
.endm

	RRA_CULL_SITES

/* A car's model by its distance from the camera, in the race's routine
 * and the replays': the game draws the whole one to 0xd00 and the simple
 * one to 0x2500; the core's writes make that 0x1a00 and 0x4a00. What is
 * drawn past the game's own distances is the patch's, so it is drawn in
 * a free section (the core's FREE word): the game's time stays the
 * game's, and a frame with many cars near takes no longer than it does
 * without the patch. rrr_gfx_lod_open says the section is this code's,
 * to close where the two models' code meets again.
 *
 * full and simple take the place of the branch after each distance test,
 * after the word after it (the jump's delay slot, which the branch has as
 * its own) has run: $v0 is 1 where that model is drawn, the distance is
 * in $v1. done takes the place of the branch on register \reg (s6 or s7, by number: the header is C's too) where the two meet;
 * the word after it is a nop. Nothing else is touched but $at. */
#define RRR_GFX_FREE 0x2068

.macro LOD full, simple, done, reg
	.globl	rrr_gfx_lod_full_\full
rrr_gfx_lod_full_\full:
	beqz	$v0, 1f
	slti	$at, $v1, 0xd00
	bnez	$at, 2f
	lui	$at, 0x1f80
	sw	$v0, RRR_GFX_FREE($at)
	lui	$at, %hi(rrr_gfx_lod_open)
	sw	$v0, %lo(rrr_gfx_lod_open)($at)
2:	j	0x\full + 8
	nop
1:	j	0x\simple - 4
	nop

	.globl	rrr_gfx_lod_simple_\simple
rrr_gfx_lod_simple_\simple:
	beqz	$v0, 1f
	slti	$at, $v1, 0x2500
	bnez	$at, 2f
	lui	$at, 0x1f80
	sw	$v0, RRR_GFX_FREE($at)
	lui	$at, %hi(rrr_gfx_lod_open)
	sw	$v0, %lo(rrr_gfx_lod_open)($at)
2:	j	0x\simple + 8
	nop
1:	j	0x\done
	nop

	.globl	rrr_gfx_lod_done_\done
rrr_gfx_lod_done_\done:
	lui	$at, %hi(rrr_gfx_lod_open)
	lw	$at, %lo(rrr_gfx_lod_open)($at)
	nop
	beqz	$at, 1f
	lui	$at, %hi(rrr_gfx_lod_open)
	sw	$zero, %lo(rrr_gfx_lod_open)($at)
	lui	$at, 0x1f80
	sw	$zero, RRR_GFX_FREE($at)
1:	beqz	$\reg, 2f
	nop
	j	0x\done + 8
	nop
2:	j	0x\done + 16
	nop
.endm

	RRA_LOD_SITES
