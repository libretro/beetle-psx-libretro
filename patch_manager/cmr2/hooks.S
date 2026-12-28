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

#define TOP     0x8083
#define ENTRY   cmr2_wide
#define WRAP    wrap_wide
#define TARGET  CMR2_GAME(DRAW_VIEW)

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
#endif
