#include "regions.h"

/* The call at 0x8001edd8 follows selection of the draw environment and
 * initialisation of its native packet and sprite cursors. Keep the two
 * alternating lifetimes and change only the storage the new frame uses.
 * The sprite records grow down from the top of the same arena. The old
 * packet addresses and the game's ordering tables stay live for DMA.
 * Widescreen alone uses this same entry, up to spyro_quad. */
	.set noreorder
	.set noat
	.equ	spyro_winding_max, 4096
	.equ	spyro_arena_first, 0x80820000
	.equ	spyro_arena_second, 0x80890000
	.equ	spyro_arena_size, 0x60000
	.text
	.globl spyro_frame
spyro_frame:
	lui	$t0, %hi(SPYRO_MODE)
	addiu	$t1, $t0, %lo(SPYRO_FIRST_ENV)
	subu	$t1, $a2, $t1
	beqz	$t1, select_arena
	 addiu	$t3, $zero, 0x84
	bne	$t1, $t3, camera
	 nop
select_arena:
	beqz	$t1, set_frame
	 lui	$t2, %hi(spyro_arena_first)
	lui	$t2, %hi(spyro_arena_second)
set_frame:
	lui	$t4, %hi(spyro_arena_size)
	addu	$t4, $t4, $t2
	sw	$t2, %lo(SPYRO_CURSOR)($t0)
	sw	$t4, %lo(SPYRO_LIMIT)($t0)
	sw	$t4, %lo(SPYRO_TOP)($t0)
	sw	$t4, %lo(SPYRO_SPRITES)($t0)
	/* Start a new frame's budget. The core also checks the gap between
	 * the game's packet cursor and its descending sprite records. */
	ori	$t2, $zero, spyro_winding_max
	lui	$t3, %hi(spyro_winding_budget)
	sw	$t2, %lo(spyro_winding_budget)($t3)
camera:
	j	SPYRO_CAMERA_FN
	 nop

/* Spyro subdivides nearby terrain for both affine mapping and higher
 * resolution textures. With perspective, keep the detail but decide
 * separately whether each piece needs its own sort depth. The game
 * has already sent faces reaching the near plane to its closer pass.
 * Repeat the face flag test and leave t3 as the old delay slot did.
 * The setting's bit 30 is PATCH_MANAGER_PARAM_PERSPECTIVE. */
	.macro	terrain name, split, whole
	.globl	\name
\name:
	andi	$t3, $t5, 0x40
	bgtz	$t3, \name\()_whole
	 lui	$t3, %hi(spyro_geometry_param)
	lw	$t3, %lo(spyro_geometry_param)($t3)
	nop
	sll	$t3, $t3, 1
	bltz	$t3, \name\()_order
	 andi	$t3, $t5, 0x38
\name\()_split:
	j	\split
	 andi	$t3, $t9, 1
\name\()_whole:
	j	\whole
	 andi	$t3, $t9, 1
	.endm

	terrain spyro_quad,     SPYRO_TERRAIN(0x80026d3c), SPYRO_TERRAIN(0x80026db8)
	terrain spyro_triangle, SPYRO_TERRAIN(0x8002728c), SPYRO_TERRAIN(0x80027310)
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

	centre spyro_centre, SPYRO_TERRAIN(0x80027b44), SPYRO_TERRAIN(0x80027bd0)
	centre spyro_centres, SPYRO_TERRAIN(0x80028d3c), SPYRO_TERRAIN(0x80028e48)
/* The main pass adds signed X to Y << 16. Negative X borrows one
 * from Y. Scaling before that addition makes the borrow 1/16 as
 * large, opening a crack. Match the main pass's reprojection at
 * 0x80026a74 by clearing both low nibbles. The game's jump delay
 * slot still sets a2. a0 is dead after the addition. */
	.macro	pack name, resume
	.globl	\name
\name:
	lui	$a0, 0xfff0
	ori	$a0, $a0, 0xfff0
	j	\resume
	 and	$v0, $v0, $a0
	.endm

	pack spyro_pack_0, SPYRO_TERRAIN(0x80027a4c)
	pack spyro_pack_1, SPYRO_TERRAIN(0x80027acc)
	pack spyro_pack_2, SPYRO_TERRAIN(0x80028168)
	pack spyro_pack_3, SPYRO_TERRAIN(0x800281e8)
	pack spyro_pack_4, SPYRO_TERRAIN(0x80028c3c)
	pack spyro_pack_5, SPYRO_TERRAIN(0x80028cbc)
	pack spyro_pack_6, SPYRO_TERRAIN(0x80029998)
	pack spyro_pack_7, SPYRO_TERRAIN(0x80029a18)

/* The GPU rejects a triangle if an edge spans 1024 pixels in X or
 * 512 in Y, even when only a sliver is on screen. Keep the game's
 * per-piece sorting for these splits. Subtract X in the low
 * half and extract Y separately so a borrow from X cannot change the result. */
	.macro	edge a, b, split
	subu	$t3, \a, \b
	sll	$t3, $t3, 16
	sra	$t3, $t3, 16
	addiu	$t3, $t3, 1023
	sltiu	$t3, $t3, 2047
	beqz	$t3, \split
	 sra	$t4, \a, 16
	sra	$t3, \b, 16
	subu	$t3, $t4, $t3
	addiu	$t3, $t3, 511
	sltiu	$t3, $t3, 1023
	beqz	$t3, \split
	 nop
	.endm

/* Keep the existing hook addresses for saved frames. t4 is dead on
 * both exits. If every component is in [0,511], all edges fit.
 * The quad packet is a1,a2,t0,a3. Its two triangles share a2-t0. */
	.macro	face_size name, quad
\name\()_size:
	/* In the movie draw, subdivision also sorts the floor around
	 * the actors' feet. One bucket can hide the lower leg. */
	lui	$t3, %hi(SPYRO_MODE)
	lw	$t3, %lo(SPYRO_MODE)($t3)
	nop
	addiu	$t3, $t3, -14
	beqz	$t3, \name\()_split
	 nop
	or	$t3, $a1, $a2
	or	$t3, $t3, $a3
	.if \quad
	or	$t3, $t3, $t0
	.endif
	ori	$t4, $t4, 0xfe00
	and	$t3, $t3, $t4
	beqz	$t3, \name\()_detail
	 nop
	edge	$a1, $a2, \name\()_split
	edge	$a2, $a3, \name\()_split
	.if \quad
	edge	$a1, $t0, \name\()_split
	edge	$a2, $t0, \name\()_split
	edge	$t0, $a3, \name\()_split
	.else
	edge	$a1, $a3, \name\()_split
	.endif
	b	\name\()_limits
	 nop
	.endm

	face_size spyro_quad, 1
	face_size spyro_triangle, 0

/* The solid portal sky is a screen rectangle clipped against each
 * edge of the opening. Its intersections round twice, enough to move
 * the sides of a distant arch by several pixels. Use the projected
 * corners directly while they fit the GPU. The game keeps X, Y
 * and depth at 0x80078dd8. Repacking the two halves preserves PGXP.
 *
 * The original prologue sets up the colour, packet cursor and ordering
 * bucket. s5 still points to the current portal. Let the GPU clip the
 * edges at the screen border. A centred 1024 x 512 guard keeps every
 * triangle within the GPU size limits. Check the entire opening before
 * emitting anything, including when it crosses the camera. */
	.macro	corner out, offset
	lhu	$v0, \offset($t8)
	lw	$v1, \offset+4($t8)
	nop
	sll	$v1, $v1, 16
	or	\out, $v0, $v1
	.endm

	.globl	spyro_portal
spyro_portal:
	lw	$v0, 0($s5)
	addu	$s3, $s3, $a0
	lw	$t0, 4($v0)
	lui	$t8, %hi(SPYRO_CORNERS)
	addiu	$t8, $t8, %lo(SPYRO_CORNERS)
	addiu	$v0, $t0, -3
	sltiu	$v0, $v0, 6
	beqz	$v0, portal_clip
	 move	$t9, $t8
	move	$a2, $t0
portal_check:
	lw	$v0, 0($t9)
	lw	$v1, 4($t9)
	lw	$a3, 8($t9)
	addiu	$v0, $v0, 256
	addiu	$v1, $v1, (256 - SPYRO_HEIGHT / 2)
	sltiu	$v0, $v0, 1024
	sltiu	$v1, $v1, 512
	blez	$a3, portal_clip
	 and	$v0, $v0, $v1
	beqz	$v0, portal_clip
	 addiu	$a2, $a2, -1
	bnez	$a2, portal_check
	 addiu	$t9, $t9, 12

	/* Reuse the game's flat triangle emitter and register restore. */
	corner	$t4, 0
	corner	$t5, 12
	addiu	$t0, $t0, -2
portal_triangle:
	corner	$t6, 24
	jal	SPYRO_SKY_PC(0x800501b8)
	 addiu	$t8, $t8, 12
	addiu	$t0, $t0, -1
	bnez	$t0, portal_triangle
	 move	$t5, $t6
	j	SPYRO_SKY_PC(0x800501f4)
	 nop
portal_clip:
	j	SPYRO_SKY_PC(0x8004ff34)
	 nop

/* Intersections for the detailed portal sky and the clipped fill.
 * The original converts the distance ratio to seven fractional bits
 * and adds half a step. A long edge moves several pixels. Divide in
 * the GTE's Q12 instead. At a crossing the signed distances have
 * opposite signs, so the numerator cannot exceed the denominator.
 * Divide the shorter distance before rounding, then complement
 * for the opposite direction. Both sides of a shared edge must
 * agree even at a half step. IR0 feeds position and colour. */
	.globl	spyro_intersect
spyro_intersect:
	bgez	$t0, positive
	 subu	$v1, $zero, $v1
	subu	$t0, $zero, $t0
	subu	$v1, $zero, $v1
positive:
	subu	$a0, $t0, $v1
	sltu	$a0, $a0, $v1
	beqz	$a0, normalize
	 nop
	subu	$v1, $t0, $v1
normalize:
	/* Temporarily use MAC1 for the starting X, freeing at for
	 * the normalization and rounding terms. */
	sll	$at, $at, 12
	addiu	$at, $at, 2048
	mtc2	$at, $25
1:
	srl	$at, $t0, 20
	beqz	$at, divide
	 nop
	srl	$t0, $t0, 1
	b	1b
	 srl	$v1, $v1, 1
divide:
	sll	$v1, $v1, 12
	srl	$at, $t0, 1
	addu	$v1, $v1, $at
	divu	$zero, $v1, $t0
	/* Accumulate in Q12 too. The original shifted GPL truncated both
	 * coordinates towards the top left at every successive clip. */
	sll	$v0, $v0, 12
	addiu	$v0, $v0, 2048
	mtc2	$v0, $26
	mflo	$v1
	beqz	$a0, 2f
	 addiu	$at, $zero, 4096
	subu	$v1, $at, $v1
2:
	mtc2	$v1, $8
	nop
	nop
	.word	0x4ba0003e	/* GPL, no shift */
	mfc2	$t0, $25
	mfc2	$v1, $26
	sra	$t0, $t0, 12
	j	SPYRO_SKY_PC(0x8004fe80)	/* DPCS, then pack XY */
	 sra	$v1, $v1, 12

/* Spyro sorts the whole portal by its mean depth. At close range
 * the stonework can fall in the same bucket, or up to two behind
 * it, as the camera turns. Terrain priorities advance in steps of
 * four buckets (0x80026dc0). Move the sky back by three to draw
 * it before the stonework. Preserve the visibility test
 * and the game's separate bias for distant portals. The original
 * delay slot sets at for the store at 0x8005163c. */
	.globl	spyro_portal_depth
spyro_portal_depth:
	blez	$v1, 1f
	 slti	$v0, $v1, 0x100
	beqz	$v0, 1f
	 nop
	addiu	$v1, $v1, 3
1:
	j	SPYRO_SKY_PC(0x8005163c)
	 nop

/* The first priority step (bits 3..5) puts a face four buckets
 * farther away. Using one depth can put a raised platform behind
 * the floor below it. Keep local depths here. At other priorities,
 * use the original face depth unless clipping or a movie needs the
 * local depths. Keep the existing entry points in place for saves. */
	.macro	order name
\name\()_order:
	xori	$t3, $t3, 8
	bnez	$t3, \name\()_size
	 lui	$t4, 0xfe00
	b	\name\()_split
	 nop
	.endm

	order spyro_quad
	order spyro_triangle

	.macro	side_depth ptr
	lw	$t1, 0(\ptr)
	lw	\ptr, 8(\ptr)
	subu	$t1, $t1, $t4
	beqz	$t1, 1f
	 xor	$t1, $t1, $at
	bgez	$t1, 2f
	 nop
1:
	move	\ptr, $zero
2:
	.endm

/* The detailed sky normally grows by two pixels on each side to
 * hide rounding gaps. On an oblique opening the far pillar can sort
 * behind the sky. Keep the projected X on edges beyond the sky's
 * three-bucket margin. Moving the whole sky back instead can show
 * the rear of the opposite pillar.
 *
 * a1 is the current corner, a0 its byte offset and t4 the centre X
 * from the delay slot. Compare unrounded depths so the decision
 * doesn't alternate as the camera moves. No state between corners.
 * The original Y expansion and clipping still apply. */
	.globl	spyro_portal_side
spyro_portal_side:
	lw	$t0, 0($a2)
	lw	$v1, 0($a1)
	lw	$t0, 4($t0)
	subu	$t1, $a1, $a0
	addiu	$t2, $t0, -3
	sltiu	$t2, $t2, 6
	beqz	$t2, expand
	 move	$t2, $t0
	beq	$v1, $t4, expand
	 move	$t3, $zero
sum_depth:
	lw	$v0, 8($t1)
	addiu	$t1, $t1, 12
	blez	$v0, expand
	 addiu	$t2, $t2, -1
	bnez	$t2, sum_depth
	 addu	$t3, $t3, $v0

	/* Select the deeper neighbour on this side of the centre.
	 * Don't let the floor across the opening move either side. */
	bnez	$s2, 1f
	 addiu	$t2, $a1, -12
	addiu	$t2, $t1, -12
1:
	addiu	$v0, $a1, 12
	bne	$v0, $t1, 2f
	 nop
	subu	$v0, $a1, $a0
2:
	subu	$at, $v1, $t4
	side_depth $t2
	side_depth $v0
	slt	$t1, $t2, $v0
	beqz	$t1, 4f
	 nop
	move	$t2, $v0
4:
	beqz	$t2, expand
	 lw	$t1, 8($a1)
	sll	$t3, $t3, 1
	addu	$t1, $t1, $t2
	addiu	$t1, $t1, -768	/* two endpoints, three steps of 128 */
	mult	$t0, $t1
	mflo	$t1
	slt	$t1, $t3, $t1
	beqz	$t1, expand
	 nop
	j	SPYRO_SKY_PC(0x8005195c)
	 nop
expand:
	j	SPYRO_SKY_PC(0x80051940)
	 nop

/* The GTE clamps screen coordinates to [-1024,1023]. A clamped
 * corner can fold a quad over the grass even when every edge fits
 * the GPU. Keep local depths at either limit. Only faces
 * outside the [0,511] fast path need these checks. */
	.macro	unclamped xy, split
	addiu	$t3, \xy, 1023
	andi	$t3, $t3, 0xffff
	sltiu	$t3, $t3, 2046
	beqz	$t3, \split
	 sra	$t3, \xy, 16
	addiu	$t3, $t3, 1023
	sltiu	$t3, $t3, 2046
	beqz	$t3, \split
	 nop
	.endm

	.macro	limits name, quad
\name\()_limits:
	unclamped $a1, \name\()_split
	unclamped $a2, \name\()_split
	unclamped $a3, \name\()_split
	.if \quad
	unclamped $t0, \name\()_split
	.endif
	b	\name\()_detail
	 nop
	.endm

	limits spyro_quad, 1
	limits spyro_triangle, 0

/* A large ground face can sort in front of a rescue pedestal.
 * Use the crystal's usual offset (4) for the pedestal. Keep the
 * crystal one step ahead or the pedestal can cover its feet.
 * Higher offsets can put the pedestal in front of Spyro.
 *
 * The delay slot shifted the blend weight left by eight. On the
 * single-frame path a2 is dead until the game clears it. t3 holds
 * the rotation and signed offset. The game adds that offset to a0
 * later, so adjust only the difference in the draw record. */
	.macro	pedestal name, blend, single
	.globl	\name
\name:
	bnez	$a1, 1f
	 nop
	lhu	$a2, 0x36($sp)
	nop
	addiu	$a2, $a2, -250	/* crystal dragon */
	beqz	$a2, 3f
	 addiu	$a2, $a2, (250 - 331)
	sltiu	$a2, $a2, 3	/* pedestal models 331-333 */
	beqz	$a2, 2f
	 srl	$a2, $t3, 24
	bnez	$a2, 2f
	 lui	$a2, 4
	or	$a0, $a0, $a2
2:
	j	\single
	 nop
1:
	j	\blend
	 nop
3:
	/* Retail crystals have offset four or zero. Leave other values alone. */
	srl	$a2, $t3, 24
	beqz	$a2, 4f
	 addiu	$a2, $a2, -4
	bnez	$a2, 2b
	 lui	$a2, 1
	j	\single
	 or	$a0, $a0, $a2
4:
	lui	$a2, 5
	j	\single
	 or	$a0, $a0, $a2
	.endm

	pedestal spyro_pad, SPYRO_MODEL(0x8001f424), SPYRO_MODEL(0x8001f490)
	pedestal spyro_pad_alt, SPYRO_MODEL(0x80020bd0), SPYRO_MODEL(0x80020c3c)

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

	project spyro_project_0, SPYRO_TERRAIN(0x80027a6c)
	project spyro_project_1, SPYRO_TERRAIN(0x80028188)
	project spyro_project_2, SPYRO_TERRAIN(0x80028c5c)
	project spyro_project_3, SPYRO_TERRAIN(0x800299b8)

/* A step can end against an unconnected wall. The first priority
 * normally sorts a floor behind shadows by four buckets. On a split
 * step this can let the wall hide the tread, or the next riser cover
 * the trim. Use the pieces' own depths at an exposed step edge.
 *
 * The two packed face words each have two signed 12-bit neighbour
 * offsets. Use the first zero in face order. s3 points to the face, s4..s5
 * span this sector's packed vertices. Change only the flags in s1.
 * The delay slot set at for the texture lookup, which replaces v0,
 * v1, a0..a3, t4 and t6 before their next use. */
	.globl	spyro_split_order
spyro_split_order:
	andi	$v0, $s1, 0x38
	addiu	$v0, $v0, -8
	bnez	$v0, step_done
	 srl	$t5, $t5, 4
	srl	$v0, $s0, 20
	beqz	$v0, step_edge
	 addiu	$v1, $zero, 2
	sll	$v0, $s0, 12
	srl	$v0, $v0, 20
	beqz	$v0, step_edge
	 addiu	$v1, $zero, 1
	srl	$v0, $s1, 20
	beqz	$v0, step_edge
	 move	$v1, $zero
	sll	$v0, $s1, 12
	srl	$v0, $v0, 20
	bnez	$v0, step_done
	 addiu	$v1, $zero, 3

step_edge:
	addiu	$v0, $v1, 1
	andi	$v0, $v0, 3
	addu	$v1, $v1, $s3
	addu	$v0, $v0, $s3
	lbu	$v1, 0($v1)
	lbu	$v0, 0($v0)
	sll	$v1, $v1, 2
	sll	$v0, $v0, 2
	addu	$v1, $v1, $s4
	addu	$v0, $v0, $s4
	lw	$v1, 0($v1)
	lw	$v0, 0($v0)
	nop
	xor	$a0, $v0, $v1
	srl	$a1, $a0, 10
	beqz	$a0, step_done
	 andi	$a0, $a0, 1023
	beqz	$a1, step_order	/* vertical edge of a riser */
	 nop
	bnez	$a0, step_done
	 lui	$a0, %hi(SPYRO_PLAYER + 0xa0)

	/* Keep the ground under Spyro behind his shadow, even mid-jump.
	 * Compare the floor height from the player record with the edge
	 * height. t9 is camera Z minus the sector origin in quarter units.
	 * GTE control register 15 holds the same camera Z. */
	lw	$a0, %lo(SPYRO_PLAYER + 0xa0)($a0)
	cfc2	$a1, $15
	andi	$a2, $v0, 1023
	subu	$a1, $a1, $t9
	sll	$a2, $a2, 2
	addu	$a1, $a1, $a2
	sll	$a1, $a1, 2
	slt	$a1, $a0, $a1
	beqz	$a1, step_done
	 move	$a0, $s4

	/* A tread has a lower vertex at one end of its open edge
	 * and a higher one at the other. XY occupies the top 22 bits.
	 * Track below/above at the first end as bits 0/1, reversed
	 * at the other end. Ordinary flat ground keeps its offset. */
	srl	$t4, $v0, 10
	srl	$t6, $v1, 10
	move	$a3, $zero
step_scan:
	lw	$a1, 0($a0)
	addiu	$a0, $a0, 4
	srl	$a2, $a1, 10
	beq	$a2, $t4, step_first
	 nop
	bne	$a2, $t6, step_next
	 nop
	beq	$a1, $v1, step_next
	 sltu	$a2, $a1, $v1
	b	step_mark
	 addiu	$a2, $a2, 2
step_first:
	beq	$a1, $v0, step_next
	 sltu	$a2, $v0, $a1
step_mark:
	addiu	$a1, $zero, 1
	sllv	$a1, $a1, $a2
	or	$a3, $a3, $a1
	srl	$a2, $a3, 2
	and	$a2, $a2, $a3
	bnez	$a2, step_order
	 nop
step_next:
	sltu	$a2, $a0, $s5
	bnez	$a2, step_scan
	 nop
step_done:
	j	SPYRO_TERRAIN(0x80027bdc)
	 nop
step_order:
	j	SPYRO_TERRAIN(0x80027bdc)
	 xori	$s1, $s1, 8

/* Inserting the new pieces later, even at the same depth, can put a
 * wall over the stair in front of it. Reserve the original position
 * with an empty DMA tag. Each piece will be linked just before it.
 *
 * The game's face status table has 0x2000 bytes, one per face. Index
 * a pair of links by the same byte address in the gap between the two
 * packet arenas. Only the CPU uses these links. The GPU sees ordinary
 * packets in the current arena. */
	.equ	spyro_links, spyro_arena_first + spyro_arena_size - 0x80000000
	.if (spyro_links & 0xffff) || (spyro_links + 0x10000 > spyro_arena_second - 0x80000000)
	.error "Spyro face links need an aligned 64 KiB between arenas"
	.endif
	.macro	links out, status, tmp
	andi	\out, \status, 0x1fff
	lui	\tmp, %hi(spyro_links)
	sll	\out, \out, 3
	or	\out, \out, \tmp
	.endm

spyro_quad_detail:
	b	queue_detail
	 move	$t4, $zero
spyro_triangle_detail:
	addiu	$t4, $zero, 2
queue_detail:
	/* Append the sector and face with the game's cull and shape bits. */
	andi	$t3, $t9, 1
	bnez	$t3, 1f
	 ori	$t9, $t9, 1
	srl	$t3, $t9, 2
	sw	$t3, 0($gp)
	addiu	$gp, $gp, 4
1:
	addiu	$t3, $s1, -16
	srl	$t1, $t1, 4
	or	$t3, $t3, $t1
	or	$t3, $t3, $t4
	sw	$t3, 0($gp)
	addiu	$gp, $gp, 4

	/* Insert at the whole face's depth and priority. Save the previous
	 * link (or the bucket head) and the tag's 24-bit DMA address. */
	andi	$t3, $t5, 0x38
	srl	$t3, $t3, 1
	srl	$t2, $t2, 7
	addu	$t3, $t3, $t2
	sll	$t3, $t3, 3
	addu	$t3, $t3, $s4
	lw	$t4, 0($t3)
	sw	$fp, 0($t3)
	beqz	$t4, 2f
	 sw	$zero, 0($fp)
	srl	$t2, $fp, 16
	sh	$fp, 0($t4)
	b	3f
	 sb	$t2, 2($t4)
2:
	addiu	$t4, $t3, 4
	sw	$fp, 0($t4)
3:
	addiu	$t3, $s6, -1
	links	$t3, $t3, $t2
	sll	$t2, $fp, 8
	srl	$t2, $t2, 8
	sw	$t4, 0($t3)
	sw	$t2, 4($t3)
	addiu	$fp, $fp, 4
	/* Neighbours see a normal split (bits 0..1). Bit 2 marks a
	 * reserved link only in this pass. The close pass is separate. */
	addiu	$t3, $zero, 6
	j	SPYRO_TERRAIN(0x80026b74)
	 sb	$t3, -1($s6)

/* t5 points at the current status byte. s3 is free after computing
 * that address. The delay slot set the texture record size in t4. */
	.macro	face_links name, resume
	.globl	\name
\name:
	lbu	$s3, 0($t5)
	andi	$t6, $s0, 0x7f
	xori	$s3, $s3, 6
	bnez	$s3, 1f
	 move	$s3, $zero
	links	$s3, $t5, $t3
1:
	j	\resume
	 nop
	.endm

	face_links spyro_quad_links, SPYRO_TERRAIN(0x80027c04)
	face_links spyro_triangle_links, SPYRO_TERRAIN(0x80028274)

/* The native append writes the packet address through the previous
 * link and advances the tail. Redirect it to our pair for detail
 * pieces, including edge triangles. The new packet must point to the
 * reserved tag. In older saves s3 may still hold a negative pointer. */
	.macro	piece name, bucket, tag, resume
	.globl	\name
\name:
	blez	$s3, 1f
	 nop
	lw	\bucket, 4($s3)
	nop
	or	\tag, \tag, \bucket
	move	\bucket, $s3
	j	\resume+4
	 sw	\tag, 0($fp)
1:
	j	\resume
	 sw	\tag, 0($fp)
	.endm

	piece spyro_quad_edge,      $t3, $v1, SPYRO_TERRAIN(0x80027d4c)
	piece spyro_quad_piece,     $t0, $v1, SPYRO_TERRAIN(0x80027ef8)
	piece spyro_triangle_edge,  $t3, $v1, SPYRO_TERRAIN(0x800283ac)
	piece spyro_triangle_piece, $a0, $v0, SPYRO_TERRAIN(0x8002854c)

spyro_frame_end:
