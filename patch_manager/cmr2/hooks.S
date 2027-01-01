/* The original stack is in the 1 KiB scratchpad and the car's
 * hierarchy uses almost all of it. Each hook gets a separate stack.
 * The FPS stack survives the rollback of each extra picture. */
#include "addresses.h"
#ifdef CMR1
#include "../cmr1/addresses.h"
#define GAME(name) CMR1_##name
#else
#define GAME(name) CMR2_GAME(name)
#endif

	.section .text.entry,"ax"
	.set noreorder

#ifdef FPS
	.globl cmr2_fps
cmr2_fps:
	lui     $t0, 0x8084
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	addiu   $sp, $t0, -32
#ifdef CMR1
	move    $a0, $s5
	jal     between
	move    $a1, $s2
#else
	move    $a0, $s6
	jal     between
	move    $a1, $s7
#endif
	lui     $t0, 0x8084
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
#ifdef CMR1
	j       CMR1_MODE
#else
	j       GAME(GET_SCENE)       /* original scene getter */
#endif
	nop
#else

#ifdef WIDE
#define TOP     0x8083
#define ENTRY   cmr2_wide
#define WRAP    wrap_wide
#define TARGET  GAME(DRAW_VIEW)
#else
#define TOP     0x8082
#define ENTRY   cmr2_distance
#define WRAP    wrap_distance
#define TARGET  GAME(DRAW_TRACK)
#endif

	.globl ENTRY
ENTRY:
	lui     $t0, TOP
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	jal     WRAP
	addiu   $sp, $t0, -32
	lui     $t0, TOP
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	jr      $ra
	nop

	/* Give the renderer back its stack while the wrapper waits. */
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

#if defined(CMR1) && defined(WIDE)
	/* PutDispEnv presents the previous submission. A repeated
	 * presentation without a flip leaves the marker alone. */
	.org CMR1_FLIP_ENTRY
	lui     $t0, %hi(CMR1_WIDE_STATE)
	addiu   $t0, $t0, %lo(CMR1_WIDE_STATE)
	lw      $t1, CMR1_SUBMITTED($t0)
	lw      $t2, CMR1_DRAWN($t0)
	sw      $t1, CMR1_DISPLAYED($t0)
	sw      $t2, CMR1_SUBMITTED($t0)
	j       CMR1_PUT_DISP_ENV
	sw      $zero, CMR1_DRAWN($t0)
#endif

#ifdef DISTANCE
	/* The camera pass can append one more sector after the walk
	 * reaches the limit. The map origin follows the last slot. */
	.org CMR2_CAMERA_ENTRY
	lui     $v0, %hi(GAME(COUNT))
	lw      $v0, %lo(GAME(COUNT))($v0)
	nop
	sltiu   $v0, $v0, CMR2_SECTOR_CAPACITY
	beqz    $v0, 1f
	nop
	j       GAME(ADD_CAMERA)
	nop
1:
	jr      $ra
	nop

	/* The game's jump comes after it appends s2 to the list. Its
	 * delay slot marks the sector visible. Give the slot back for
	 * an empty sector, keeping the visibility bit.
	 * In the sequel t0 still holds the high
	 * half of the count address. The first game uses gp instead.
	 * v0 and v1 are dead at the jump. */
	.org CMR2_COUNT_ENTRY
#ifdef CMR1
#define SECTOR_COUNT (CMR1_COUNT - 0x800c5d90)($gp)
#else
#define SECTOR_COUNT %lo(GAME(COUNT))($t0)
#endif
	lui     $v1, %hi(CMR2_PROJECT_FAR)
	lw      $v1, %lo(CMR2_PROJECT_FAR)($v1)
	lw      $v0, 8($s1)
	beqz    $v1, 2f
	lw      $v1, 12($s1)
	nop
	or      $v1, $v1, $v0
	bnez    $v1, 2f
	lw      $v0, SECTOR_COUNT
	nop
	addiu   $v1, $v0, -1
	sltiu   $v0, $v1, CMR2_SECTOR_CAPACITY
	beqz    $v0, 2f
#ifndef CMR1
	/* An older CMR2 save can already have skipped the increment.
	 * Only undo an append of this sector. */
	lui     $v0, %hi(GAME(LIST))
	sll     $v1, $v1, 1
	addu    $v0, $v0, $v1
	lhu     $v0, %lo(GAME(LIST))($v0)
	srl     $v1, $v1, 1
	bne     $v0, $s2, 2f
#endif
	nop
	sw      $v1, SECTOR_COUNT
2:
	j       (GAME(COUNT_SITE) + 12)
	nop
#endif
#endif
