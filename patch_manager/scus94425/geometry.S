#include "game.h"
#include "../scus94228/terrain.inc"

/* Both the wider view and precise winding can add packets. Keep the
 * game's two buffer lifetimes and its scratch area at the high end.
 * The two native ordering tables stay where the game created them. */
	.set noreorder
	.set noat
	.text
	.globl ripto_frame
ripto_frame:
	lui	$t0, %hi(SPYRO_ENV)
	lw	$t1, %lo(SPYRO_ENV)($t0)
	li	$t2, SPYRO_FIRST_ENV
	subu	$t1, $t1, $t2
	beqz	$t1, select
	 addiu	$t2, $zero, SPYRO_ENV_STRIDE
	bne	$t1, $t2, camera
	 nop
select:
	beqz	$t1, arena
	 lui	$t2, 0x8082
	lui	$t2, 0x8089
arena:
	lui	$t3, 6
	addu	$t3, $t3, $t2
	sw	$t2, %lo(SPYRO_CURSOR)($t0)
	sw	$t3, %lo(SPYRO_LIMIT)($t0)
	ori	$t2, $zero, 4096
	lui	$t3, %hi(spyro_winding_budget)
	sw	$t2, %lo(spyro_winding_budget)($t3)
camera:
	j	SPYRO_CAMERA_FN
	 nop

	pack ripto_pack_0, 0x80026128
	pack ripto_pack_1, 0x800261a8
	pack ripto_pack_2, 0x8002687c
	pack ripto_pack_3, 0x800268fc
	pack ripto_pack_4, 0x800273b8
	pack ripto_pack_5, 0x80027438
	pack ripto_pack_6, 0x80027fe0
	pack ripto_pack_7, 0x80028060

/* Project the current subdivision vertex and prepare the next.
 * The game's delay slot keeps the current scale in a3. Each signed
 * halfword of the next point must be in [-256, 255] for 16x scale:
 * bias by 256 and test the three high parts together. The first
 * point still takes the game's own test and the pack hook above. */
	.macro project_next name, resume
	.globl \name
\name:
	beqz	$a2, 1f
	 lh	$at, ($t0)
	.word	0x4a1800c1	/* PATCH_MANAGER_RTPS_CLOSE_X16 */
	b	2f
	 lh	$v0, 2($t0)
1:
	.word	0x4a180081	/* PATCH_MANAGER_RTPS_TERRAIN */
	lh	$v0, 2($t0)
2:
	lh	$v1, 4($t0)
	addiu	$a0, $at, 256
	addiu	$a2, $v0, 256
	or	$a0, $a0, $a2
	addiu	$a2, $v1, 256
	or	$a0, $a0, $a2
	sltiu	$a2, $a0, 512
	sll	$v1, $v1, 16
	beqz	$a2, 3f
	 addu	$v0, $v0, $v1
	/* Match the signed X borrow in the main terrain projection. */
	sll	$at, $at, 4
	sll	$v0, $v0, 4
	lui	$a0, 0xfff0
	ori	$a0, $a0, 0xfff0
	and	$v0, $v0, $a0
3:
	j	\resume
	 nop
	.endm

	project_next ripto_project_0, 0x800261a8
	project_next ripto_project_1, 0x800268fc
	project_next ripto_project_2, 0x80027438
	project_next ripto_project_3, 0x80028060

	centre ripto_centre, 0x80026220, 0x800262ac
	centre ripto_centres, 0x800274b8, 0x800275c4

/* The far rim of Spyro's shadow can sort behind the floor when
 * a large tile crosses the fan. Limit those triangles to the
 * bucket in front of the centre to break ties with the floor.
 * Keep nearer triangles and the game's bias and rejection test.
 * a0 holds the centre's SZ3, t1 the bias in ordering buckets. */
	.globl ripto_shadow
ripto_shadow:
	srl	$t7, $a0, 7
	sltu	$t7, $t1, $t7
	beqz	$t7, 1f
	 srl	$t5, $t5, 9
	srl	$t7, $a0, 7
	sltu	$t7, $t5, $t7
	bnez	$t7, 1f
	 nop
	srl	$t5, $a0, 7
	addiu	$t5, $t5, -1
1:
	j	0x80049950
	 nop

	.globl ripto_geometry_end
ripto_geometry_end:
