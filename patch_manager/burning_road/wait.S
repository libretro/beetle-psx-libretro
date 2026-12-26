/* Burning Road: the branch back to the race's GetRCnt(1). Its delay
 * slot still prepares $a0. Leave the last line and the test against
 * 507 to the game. Only $v0 and $v1, both results of GetRCnt, are
 * scratch on the way back to the call. */
	.set noreorder
	.text
	.globl br_wait
br_wait:
	bnez	$v0, 1f
	nop
	j	BR_WAIT_BRANCH + 8
	nop
1:	lui	$v1, 0x1f80
2:	lhu	$v0, 0x1110($v1)
	nop
	sltiu	$v0, $v0, 506
	beqz	$v0, 3f
	nop
	b	2b
	sw	$zero, 0x2060($v1)	/* PATCH_MANAGER_IDLE_PORT */
3:	j	BR_WAIT_BRANCH - 12
	nop
	.size br_wait, . - br_wait
