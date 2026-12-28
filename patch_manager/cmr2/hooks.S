/* The original stack is in the 1 KiB scratchpad and the car's
 * hierarchy uses almost all of it. Each hook gets a separate stack.
 * The FPS stack survives the rollback of each extra picture. */
#include "addresses.h"

	.section .text.entry,"ax"
	.set noreorder

#ifdef FPS
	.globl cmr2_fps
cmr2_fps:
	lui     $t0, 0x8084
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	addiu   $sp, $t0, -32
	move    $a0, $s6
	jal     between
	move    $a1, $s7
	lui     $t0, 0x8084
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	j       CMR2_GAME(GET_SCENE)       /* original scene getter */
	nop
#else

#ifdef WIDE
#define TOP     0x8083
#define ENTRY   cmr2_wide
#define WRAP    wrap_wide
#define TARGET  CMR2_GAME(DRAW_VIEW)
#else
#define TOP     0x8082
#define ENTRY   cmr2_distance
#define WRAP    wrap_distance
#define TARGET  CMR2_GAME(DRAW_TRACK)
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

#ifdef DISTANCE
	/* The camera pass can append one more sector after the walk
	 * reaches the limit. The map origin follows the last slot. */
	.org CMR2_CAMERA_ENTRY
	lui     $v0, %hi(CMR2_GAME(COUNT))
	lw      $v0, %lo(CMR2_GAME(COUNT))($v0)
	nop
	sltiu   $v0, $v0, CMR2_SECTOR_CAPACITY
	beqz    $v0, 1f
	nop
	j       CMR2_GAME(ADD_CAMERA)
	nop
1:
	jr      $ra
	nop

	/* The game's jump comes after it appends s2 to the list. Its
	 * delay slot marks the sector visible. Give the slot back for
	 * an empty sector, keeping the visibility bit. An older save
	 * can already have skipped the increment, so only undo an
	 * append of this sector. t0 still holds the high half
	 * of the count address. v0 and v1 are dead at the jump. */
	.org CMR2_COUNT_ENTRY
	lui     $v1, %hi(CMR2_PROJECT_FAR)
	lw      $v1, %lo(CMR2_PROJECT_FAR)($v1)
	lw      $v0, 8($s1)
	beqz    $v1, 2f
	lw      $v1, 12($s1)
	nop
	or      $v1, $v1, $v0
	bnez    $v1, 2f
	lw      $v0, %lo(CMR2_GAME(COUNT))($t0)
	nop
	addiu   $v1, $v0, -1
	sltiu   $v0, $v1, CMR2_SECTOR_CAPACITY
	beqz    $v0, 2f
	lui     $v0, %hi(CMR2_GAME(LIST))
	sll     $v1, $v1, 1
	addu    $v0, $v0, $v1
	lhu     $v0, %lo(CMR2_GAME(LIST))($v0)
	srl     $v1, $v1, 1
	bne     $v0, $s2, 2f
	nop
	sw      $v1, %lo(CMR2_GAME(COUNT))($t0)
2:
	j       CMR2_COUNT_RETURN(CMR2_REGION)
	nop
#endif
#endif
