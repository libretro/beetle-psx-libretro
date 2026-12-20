#include "regions.h"

/* Spyro the Dragon. The scale is (4:3 / aspect) in Q16.
 * Keep the camera entry at its original address for loaded states.
 * Set the first matrix entry in Q12 and continue into the original
 * cosine routine. Spyro also uses this matrix for its own clipping. */
	.set noreorder
	.set noat
	.section .widescreen,"ax",@progbits
	.globl spyro_camera
spyro_camera:
	lui	$v0, %hi(spyro_ws_param)
	lw	$v0, %lo(spyro_ws_param)($v0)
	nop
	srl	$v0, $v0, 4
	j	SPYRO_COSINE
	 sh	$v0, 0x10($sp)

/* Just before Spyro joins the depth buckets and appends the foreground
 * list, the latter still has its own head and tail. It contains the
 * screen-space models as well as the textured menu panels. These are
 * fresh packets for this frame. Leave the world and its ordering alone.
 * a0 is the bucket count, needed by the original routine.
 * t1 = current tag, t2 = scale, t3 = last tag, t5 = next free byte,
 * t7 = game mode, t9 = buffer start. The original tail link is stale
 * until the game appends its terminator. Stop at t3 without following it. */
	.globl spyro_overlay
spyro_overlay:
	lui	$t0, %hi(SPYRO_MODE)
	lw	$t1, %lo(SPYRO_FOREGROUND)($t0)
	lui	$t2, %hi(spyro_ws_param)
	lw	$t2, %lo(spyro_ws_param)($t2)
	lw	$t3, 0($t1)
	lw	$t1, 4($t1)
	beqz	$t3, done
	 lw	$t4, %lo(SPYRO_LIMIT)($t0)
	/* Follow only this frame's packets, in the native or expanded
	 * drawing buffer. A tag links to the low 24 bits of the next. */
	lw	$t5, %lo(SPYRO_CURSOR)($t0)
	lui	$t6, 0x8000
	lw	$t7, %lo(SPYRO_MODE)($t0)
	lui	$t8, 0x8080
	sltu	$t8, $t4, $t8
	beqz	$t8, bounds
	 lui	$t9, 6
	lui	$t9, 1
	ori	$t9, $t9, %lo(SPYRO_PACKET_BYTES)
bounds:
	subu	$t9, $t4, $t9
	sltu	$t8, $t4, $t5
	bnez	$t8, done
	 addiu	$a3, $zero, 4096
	lui	$a2, 0x00ff
	ori	$a2, $a2, 0xffff
packet:
	sltu	$t8, $t1, $t9
	bnez	$t8, done
	 andi	$t8, $t1, 3
	bnez	$t8, done
	 addiu	$v0, $t1, 4	/* first word after the tag */
	sltu	$t8, $t5, $v0
	bnez	$t8, done
	 nop
	lw	$a1, 0($t1)
	addiu	$a3, $a3, -1
	srl	$t8, $a1, 24
	beqz	$t8, next
	 sll	$t8, $t8, 2
	addu	$t8, $t8, $v0
	sltu	$v0, $t5, $t8
	bnez	$v0, done
	 nop

	/* Spyro emits a single primitive per tag. Only take a known
	 * layout with the right length. Keep the projected fan of
	 * translucent triangles (0x22) in world coordinates. */
	lbu	$v0, 7($t1)
	addiu	$v1, $t1, 8
	addiu	$at, $v0, -0x22
	beqz	$at, next
	 addiu	$at, $v0, -0x20
	sltiu	$t0, $at, 0x40
	beqz	$t0, next
	 srl	$at, $at, 2
	lui	$t0, %hi(lengths)
	addu	$t0, $t0, $at
	lbu	$t0, %lo(lengths)($t0)
	srl	$at, $a1, 24
	bne	$t0, $at, next
	 andi	$at, $v0, 4
	andi	$t0, $v0, 0x10
	srl	$t0, $t0, 2
	addu	$t0, $t0, $at
	addiu	$t0, $t0, 4

	/* Full-width fills and lines cover the entire picture. Pause,
	 * inventory and flight results replay the captured world in four
	 * 128-pixel strips from texture pages 0x88..0x8b. Identify the
	 * strips by their source, since the game can return to play mode
	 * before it stops drawing the results. Keep the panels centred. */
	addu	$at, $v1, $t0
	lh	$t4, ($at)
	lh	$at, ($v1)
	addiu	$v0, $v0, -0x2c
	subu	$t4, $t4, $at
	slti	$at, $t4, 512
	beqz	$at, next
	 addiu	$t4, $t4, -128
	or	$at, $t4, $v0
	bnez	$at, anchor
	 lhu	$t4, 10($t1)
	lhu	$at, 26($t1)
	lhu	$v0, 22($t1)	/* texture page in the second UV word */
	addiu	$t4, $t4, -SPYRO_MENU_TOP
	addiu	$at, $at, -SPYRO_MENU_BOTTOM
	or	$at, $at, $t4
	bnez	$at, anchor
	 addiu	$v0, $v0, -0x88
	sltiu	$v0, $v0, 4
	bnez	$v0, next
	 nop

anchor:
	/* Keep whole menus centred. Gameplay and pause also have a
	 * top row of counters. In flight the targets fill the left
	 * half, where the usual HUD would have a middle counter. */
	andi	$at, $t7, 0xfffd	/* mode 0 or 2 */
	bnez	$at, centred
	 lh	$t4, 10($t1)
	lui	$at, %hi(SPYRO_MODE)
	slti	$t4, $t4, 56
	beqz	$t4, centred
	 lw	$t4, %lo(SPYRO_FLIGHT)($at)
	lh	$at, 8($t1)
	beqz	$t4, ordinary
	 addiu	$v0, $zero, 160
	addiu	$v0, $zero, 256
ordinary:
	slt	$t4, $at, $v0
	bnez	$t4, scale
	 move	$v0, $zero
	slti	$at, $at, 352
	beqz	$at, scale
	 addiu	$v0, $zero, 512
centred:
	addiu	$v0, $zero, 256
scale:
	/* Round down. The two mirrored save panels overlap at 255
	 * and 256. Nearest rounding loses that overlap at 32:9. */
	lh	$at, ($v1)
	addu	$t4, $v1, $t0
	subu	$at, $at, $v0
	mult	$at, $t2
	sltu	$at, $t4, $t8
	mflo	$t4
	sra	$t4, $t4, 16
	addu	$t4, $t4, $v0
	sh	$t4, ($v1)
	bnez	$at, scale
	 addu	$v1, $v1, $t0
next:
	beq	$t1, $t3, done
	 and	$t1, $a1, $a2
	bnez	$a3, packet
	 or	$t1, $t1, $t6
done:
	lui	$v0, %hi(SPYRO_MODE)
	j	movie
	 addiu	$v0, $v0, %lo(SPYRO_BUCKETS)

/* Packet lengths in words, indexed by bits 2..5 of GP0 minus 20h.
 * Zero skips polylines and other unsupported commands. */
lengths:
	.byte	4,7,5,9,6,9,8,12
	.byte	3,0,0,0,4,0,0,0
/* The movie camera is staged for 4:3. Draw the two side masks last
 * in the current foreground list, even on frames without titles.
 * The join below supplies the final link. Keep the same draw offset
 * and alternating buffer lifetime as the rest of the frame. */
movie:
	lui	$t0, %hi(SPYRO_MODE)
	lw	$t1, %lo(SPYRO_MODE)($t0)
	addiu	$t2, $zero, 14
	bne	$t1, $t2, join
	 lui	$t1, %hi(spyro_ws_param)
	lw	$t1, %lo(spyro_ws_param)($t1)
	lw	$t3, %lo(SPYRO_CURSOR)($t0)
	addiu	$t1, $t1, 128
	srl	$t1, $t1, 8
	addiu	$t2, $zero, 256
	subu	$t1, $t2, $t1
	blez	$t1, join
	 lw	$t4, %lo(SPYRO_SPRITES)($t0)
	addiu	$t5, $t3, 28
	sltu	$t4, $t4, $t5
	bnez	$t4, join
	 lui	$t6, 0x0600
	lw	$t7, %lo(SPYRO_FOREGROUND)($t0)
	sw	$t6, 0($t3)
	lui	$t6, 0x6000
	sw	$t6, 4($t3)
	sw	$zero, 8($t3)
	lui	$t4, SPYRO_HEIGHT
	or	$t4, $t4, $t1
	sw	$t4, 12($t3)
	sw	$t6, 16($t3)
	addiu	$t6, $zero, 512
	subu	$t6, $t6, $t1
	sw	$t6, 20($t3)
	sw	$t4, 24($t3)
	lw	$t4, 0($t7)
	sw	$t5, %lo(SPYRO_CURSOR)($t0)
	beqz	$t4, first
	 sw	$t3, 0($t7)
	sh	$t3, 0($t4)
	srl	$t3, $t3, 16
	b	join
	 sb	$t3, 2($t4)
first:
	sw	$t3, 4($t7)
join:
	j	(SPYRO_JOIN + 8)
	 nop
/* The sky passes test a sector's forward component against a
 * signed cutoff before projecting it. Widen the cone with the same
 * scale as the camera. A nonpositive cutoff already accepts the
 * whole front hemisphere. Never narrow it. The following comparison
 * consumes MAC3 and at, and the branch delay slot replaces a0. */
	.macro	sky name, resume
	.globl	\name
\name:
	mfc2	$v0, $27
	blez	$at, 1f
	 lui	$a0, %hi(spyro_ws_param)
	lw	$a0, %lo(spyro_ws_param)($a0)
	nop
	mult	$at, $a0
	mflo	$at
	sra	$at, $at, 16
1:
	j	\resume
	 nop
	.endm

	sky spyro_sky,        SPYRO_SKY_PC(0x8004ecc0)
	sky spyro_sky_fade,   SPYRO_SKY_PC(0x8004f0dc)
	sky spyro_sky_portal, SPYRO_SKY_PC(0x8004f584)
spyro_ws_end:
