/* The game draws on its scratchpad stack. Each wrapper has its own
 * stack in patch memory and gives the game back its stack to draw. */
#include "race.h"

	.section .text.entry,"ax"
	.set noreorder

#ifdef FPS
	.globl toca2_fps
toca2_fps:
	lui     $t0, 0x8084
	sw      $ra, -8($t0)
	jal     SET_FOV
	sw      $sp, -4($t0)
	lui     $t0, 0x8084
	addiu   $sp, $t0, -32
	move    $a0, $s3              /* camera */
	jal     between
	move    $a1, $s2              /* view number */
	lui     $t0, 0x8084
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	jr      $ra
	nop

	/* The checked draw target is the regular view or Widescreen. */
	.globl redraw
redraw:
	lui     $t0, 0x8084
	sw      $sp, -12($t0)
	sw      $ra, -16($t0)
	lw      $sp, -4($t0)
	jalr    $a3
	nop
	jal     rear_view
	nop
	lui     $t0, 0x8084
	lw      $ra, -16($t0)
	lw      $sp, -12($t0)
	jr      $ra
	nop

	/* PutDispEnv immediately follows the game's VSync. The view
	 * itself can begin on either side of a present boundary. */
	.org 0x80
	lui     $t0, 0x1f80
	lw      $t1, 0x2064($t0)
	lui     $t0, 0x8083
	j       0x800b7dac
	sw      $t1, -0x3fd8($t0)

	/* The sector passes share this translation on the game stack. */
	.org 0xa0
	lw      $a2, 0x40($sp)
	move    $a1, $s2
	j       track_origin
	addiu   $a0, $sp, 0x10

	j       fragment
	nop
	j       queue_triangle
	nop
	j       triangles
	nop
#else
#ifdef WIDE
#define TOP     0x8083
#define ENTRY   toca2_wide
#define TARGET  DRAW_VIEW
#else
#define TOP     0x8082
#define ENTRY   toca2_distance
#define TARGET  DRAW_TRACK
#endif

	.globl ENTRY
ENTRY:
	lui     $t0, TOP
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	jal     wrap
	addiu   $sp, $t0, -32
	lui     $t0, TOP
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	jr      $ra
	nop

	.globl original
original:
	lui     $t0, TOP
	sw      $sp, -12($t0)
	sw      $ra, -16($t0)
	lw      $sp, -4($t0)
	jal     TARGET
	nop
	lui     $t0, TOP
	lw      $ra, -16($t0)
	lw      $sp, -12($t0)
	jr      $ra
	nop

#ifdef WIDE
	/* The four pieces of a lens flare share a projected center.
	 * Scale only the integer radius, in Q16 for the game's multiply. */
	.org 0x80
	lui     $t0, %hi(rr_ws)
	lw      $t0, %lo(rr_ws)($t0)
	sra     $t1, $a0, 16
	beqz    $t0, 1f
	nop
	mult    $t1, $t0
	mflo    $a0
1:
	j       0x800cb334
	nop

	/* The net and upper sleeves use a private copy during this draw.
	 * Match its scale in the translation so X/Z and Y/Z stay intact
	 * in front of the divide limit. */
	.section .extra,"ax"
	.globl toca2_extra
toca2_extra:
	lw      $t0, 0($sp)          /* scene node */
	lui     $t1, %hi(rr_ws)
	lw      $t2, 0x14($t0)
	lw      $t1, %lo(rr_ws)($t1)
	addiu   $t3, $t2, -0x263     /* right window net */
	beqz    $t3, 1f
	andi    $t2, $t2, 0xfffe    /* left or right upper arm */
	addiu   $t2, $t2, -0x66
	bnez    $t2, 2f
	nop
1:
	beqz    $t1, 2f
	move    $t2, $t0

	/* Keep the helper stack below the private copy. */
	li      $t0, VIEW_MESH
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	sw      $a0, -12($t0)
	sw      $a1, -16($t0)
	sw      $a2, -20($t0)
	sw      $a3, -24($t0)
	move    $a1, $t2
	jal     cockpit_mesh
	addiu   $sp, $t0, -48
	lw      $a3, 24($sp)
	lw      $a2, 28($sp)
	lw      $a1, 32($sp)
	lw      $a0, 36($sp)
	lw      $ra, 40($sp)
	beqz    $v0, 2f
	lw      $sp, 44($sp)

	cfc2    $t2, $5
	lw      $t0, 0($sp)
	cfc2    $t3, $6
	lw      $t0, 0x14($t0)
	cfc2    $t4, $7
	cfc2    $t1, $29             /* AVSZ3 depth scale */
	addiu   $sp, $sp, -24
	sw      $t1, 16($sp)
	sw      $ra, 0($sp)
	sw      $t2, 4($sp)
	sw      $t3, 8($sp)
	sw      $t4, 12($sp)
	sll     $t5, $t2, 1
	sll     $t6, $t3, 1
	sll     $t7, $t4, 1
	addiu   $v0, $v0, -2
	li      $a0, VIEW_MESH
	beqz    $v0, 3f
	addiu   $t0, $t0, -0x263
	addu    $t5, $t5, $t2
	addu    $t6, $t6, $t3
	addu    $t7, $t7, $t4
	beqz    $t0, 3f
	nop

	/* Sort a tripled sleeve like a doubled one. Otherwise the
	 * near strap can share its bucket and overwrite the elbow. */
	sll     $t0, $t1, 1
	addiu   $t4, $zero, 3
	div     $zero, $t0, $t4
	mflo    $t0
	ctc2    $t0, $29
3:
	ctc2    $t5, $5
	ctc2    $t6, $6
	ctc2    $t7, $7
	jal     0x80012980
	nop
	lw      $t2, 4($sp)
	lw      $t3, 8($sp)
	lw      $t4, 12($sp)
	lw      $t1, 16($sp)
	lw      $ra, 0($sp)
	ctc2    $t1, $29
	ctc2    $t2, $5
	ctc2    $t3, $6
	ctc2    $t4, $7
	jr      $ra
	addiu   $sp, $sp, 24
2:
	j       0x80012980
	nop
#else
	.section .extra,"ax"
	.globl toca2_extra
toca2_extra:
	j       sector_visible
	nop
#endif
#endif
