/* Spyro moves the centres of subdivided faces towards the screen
 * average of two neighbours. With perspective this both moves a
 * correctly projected corner and discards its depth. Leave the
 * projection alone. The game's branch delay slot has already run.
 * a1 is dead on both paths. */
	.macro	centre name, blend, keep
	.globl	\name
\name:
	blez	$at, 1f
	 lui	$a1, %hi(spyro_geometry_param)
	lw	$a1, %lo(spyro_geometry_param)($a1)
	nop
	sll	$a1, $a1, 1
	bltz	$a1, 1f
	 nop
	j	\blend
	 nop
1:
	j	\keep
	 nop
	.endm

/* The main pass adds signed X to Y << 16. Negative X borrows one
 * from Y. Scaling before that addition makes the borrow 1/16 as
 * large, opening a crack. Match the main pass by clearing both low
 * nibbles. The game's jump delay slot still sets a2. a0 is
 * dead after the addition. */
	.macro	pack name, resume
	.globl	\name
\name:
	lui	$a0, 0xfff0
	ori	$a0, $a0, 0xfff0
	j	\resume
	 and	$v0, $v0, $a0
	.endm

/* Each close loop can mix ordinary and scaled inputs. Its delay slot
 * copies the scale flag from a2 to a3. Let the GTE see the matching
 * RTPS tag. The game already shifts the scaled depth back itself. */
	.macro	project name, resume
	.globl	\name
\name:
	beqz	$a2, 1f
	 nop
	j	\resume
	 .word	0x4a1800c1	/* PATCH_MANAGER_RTPS_CLOSE_X16 */
1:
	j	\resume
	 .word	0x4a180081	/* PATCH_MANAGER_RTPS_TERRAIN */
	.endm
