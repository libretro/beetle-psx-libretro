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

	CULL 80053064
	CULL 800532bc
	CULL 80053508
	CULL 80053bcc
	CULL 80053f60
	CULL 80054144
	CULL 8005439c
	CULL 80054564
	CULL 8005488c
	CULL 80054b50
	CULL 80054d40
	CULL 80054fe4
	CULL 8005519c
	CULL 80055534
	CULL 80055798
	CULL 8005595c
	CULL 80055c94
	CULL 80055f44
